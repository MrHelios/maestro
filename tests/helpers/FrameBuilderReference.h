#pragma once

// ===========================================================================
// Implementacion de referencia SOLO PARA TESTS.
//
// Es la version previa a VisibleRowLayout: resuelve la fila completa con los recorridos heredados 
// (utf8::range / utf8::columnOf) en un unico barrido logico.
// Vive fuera de FrameBuilder para no exponer una segunda implementacion de filas como API productiva.
// ===========================================================================

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/SmallVec.h"
#include "base/utf8.h"
#include "diagnostics/Instrument.h"
#include "document/Cursor.h"
#include "document/Document.h"
#include "document/Selection.h"
#include "layout/Gutter.h"
#include "layout/SoftWrap.h"
#include "layout/Viewport.h"
#include "rendering/RenderUtil.h"
#include "rendering/frame/Frame.h"
#include "rendering/frame/FrameBuilder.h"
#include "syntax/SyntaxSpan.h"
#include "syntax/SyntaxToken.h"

namespace test_support {
namespace {

// Celda de numero de linea agregada a `out` (sin temporaries):
// numero centrado en el campo numerico + separador. Si el numero no cabe en el
// campo se conserva la cola, igual que el formato historico alineado a la derecha.
void appendGutterCell(std::string& out, int lineNumber1Based, const GutterMetrics& gm) {
    if (gm.total <= 0) 
        return;

    std::string numStr = std::to_string(lineNumber1Based); // SSO, sin heap
    if (gm.numberField > 0) {
        if (static_cast<int>(numStr.size()) > gm.numberField)
            numStr = numStr.substr(numStr.size() - static_cast<size_t>(gm.numberField));
        const int pad = std::max(0, gm.numberField - static_cast<int>(numStr.size()));
        out.append(static_cast<size_t>(pad), ' ');
        out += numStr;
    }

    if (gm.gap > 0)
        out.append(static_cast<size_t>(gm.gap), ' ');
}

// Referencia a un tramo ya agregado a la arena (offsets, no punteros).
struct SegRef {
    size_t start;
    size_t len;
    StyleRole role;
};

struct RowEmit {
    StyledRow& row;
    SmallVec<SegRef, 8> refs;

    explicit RowEmit(StyledRow& r) : row(r) {}

    ~RowEmit() {
        for (const auto& ref : refs)
            row.segs.push_back(FrameSegment{
                std::string_view(row.arena.data() + ref.start, ref.len),
                ref.role});
    }

    void emitAt(size_t start, StyleRole role) {
        refs.push_back(SegRef{start, row.arena.size() - start, role});
    }

    void emitPiece(std::string_view piece, StyleRole role) {
        refs.push_back(SegRef{static_cast<size_t>(piece.data() - row.arena.data()), piece.size(), role});
    }
};

} // namespace

inline StyledRow buildContentRowReference(
    const Document& doc,
    const Cursor& cursor,
    const Viewport& viewport,
    const std::optional<Normalized>& sel,
    const std::optional<Normalized>& searchSel,
    const std::optional<Normalized>& bracketOpen,
    const std::optional<Normalized>& bracketClose,
    const softwrap::VisualRow& vrow,
    int gutterW,
    int textWidth,
    const std::vector<SyntaxSpan>& spans) 
{
    (void)viewport;
    instrument::ScopedTimer _t(instrument::renderEditorRowTimer());
    if (instrument::isEnabled()) 
        instrument::onRenderEditorRow();

    StyledRow row;
    const bool isCurrentLine = (vrow.docLine == cursor.line);
    row.isCurrentLine = isCurrentLine && vrow.docLine < doc.lineCount();

    // Una sola reserva por fila (1 alloc): 
    // gutter + bytes visibles (UTF-8 y tabs expanden más allá de las columnas) + pad.
    // Los segmentos se registran como offsets y RowEmit los vuelve vistas al final.
    row.arena.reserve(static_cast<size_t>(std::max(0, gutterW) + (std::max(0, textWidth) + 16) * 4 + 32));
    RowEmit emit(row);

    if (vrow.docLine >= doc.lineCount()) {
        size_t s = row.arena.size();
        row.arena.append(static_cast<size_t>(std::max(0, gutterW)), ' ');
        emit.emitAt(s, StyleRole::GutterBlank);
        if (textWidth > 0) {
            s = row.arena.size();
            row.arena += '~';
            emit.emitAt(s, StyleRole::Marker);
        }
        return row;
    }

    const std::string& line = doc.lineAt(vrow.docLine);
    std::pair<int, int> intervals[2];
    int intervalCount = 0;
    bool lineBreakSelected = false;
    auto addInterval = [&](const std::optional<Normalized>& nrm) {
        if (!nrm.has_value()) return;
        if (vrow.docLine < nrm->start.line || vrow.docLine > nrm->end.line) return;
        if (nrm->start.line == nrm->end.line) {
            intervals[intervalCount++] = {nrm->start.col, nrm->end.col};
        } else if (vrow.docLine == nrm->start.line) {
            intervals[intervalCount++] = {nrm->start.col, static_cast<int>(line.size())};
        } else if (vrow.docLine == nrm->end.line) {
            intervals[intervalCount++] = {0, nrm->end.col};
        } else {
            intervals[intervalCount++] = {0, static_cast<int>(line.size())};
        }
    };
    addInterval(sel);
    addInterval(searchSel);

    std::pair<int, int> bracketIntervals[2];
    int bracketCount = 0;
    auto addBracket = [&](const std::optional<Normalized>& nrm) {
        if (!nrm.has_value()) return;
        if (vrow.docLine < nrm->start.line || vrow.docLine > nrm->end.line) return;
        if (nrm->start.line == nrm->end.line) {
            bracketIntervals[bracketCount++] = {nrm->start.col, nrm->end.col};
        }
    };
    addBracket(bracketOpen);
    addBracket(bracketClose);

    auto isLineBreak = [&](const std::optional<Normalized>& nrm) -> bool {
        if (!nrm.has_value() || !line.empty()) return false;
        if (vrow.docLine < nrm->start.line || vrow.docLine > nrm->end.line) return false;

        bool singleLine = (nrm->start.line == nrm->end.line);
        bool endsAtStart = (vrow.docLine == nrm->end.line && nrm->end.col == 0);
        return !singleLine && !endsAtStart;
    };

    if (isLineBreak(sel) || isLineBreak(searchSel)) 
        lineBreakSelected = true;

    const StyleRole gutterRole = isCurrentLine ? StyleRole::GutterCurrent : StyleRole::Gutter;
    const GutterMetrics gutter = gutterMetrics(doc.lineCount(), gutterW);

    if (line.empty() && lineBreakSelected) {
        size_t s = row.arena.size();
        if (gutter.markerField > 0) {
            row.arena.append(static_cast<size_t>(gutter.markerField), ' ');
            emit.emitAt(s, isCurrentLine ? StyleRole::CurrentLine
                                         : StyleRole::GutterBlank);
            s = row.arena.size();
        }
        appendGutterCell(row.arena, vrow.docLine + 1, gutter);
        emit.emitAt(s, gutterRole);
        s = row.arena.size();
        row.arena.append(static_cast<size_t>(std::max(0, textWidth)), ' ');
        emit.emitAt(s, StyleRole::Selection);
        return row;
    }

    if (intervalCount == 2 && intervals[0] > intervals[1])
        std::swap(intervals[0], intervals[1]);

    std::pair<int, int> merged[2];
    int mergedCount = 0;
    for (int i = 0; i < intervalCount; ++i) {
        auto p = intervals[i];
        if (p.first >= p.second) continue;
        if (mergedCount == 0 || p.first > merged[mergedCount - 1].second)
            merged[mergedCount++] = p;
        else
            merged[mergedCount - 1].second = std::max(merged[mergedCount - 1].second, p.second);
    }

    // Gutter: marcador reservado + número solo en la primera fila visual.
    {
        size_t s = row.arena.size();
        if (gutter.markerField > 0) {
            row.arena.append(static_cast<size_t>(gutter.markerField), ' ');
            emit.emitAt(s, isCurrentLine ? StyleRole::CurrentLine
                                         : StyleRole::GutterBlank);
        }
        s = row.arena.size();
        if (vrow.firstOfLine) {
            appendGutterCell(row.arena, vrow.docLine + 1, gutter);
        } else {
            row.arena.append(
                static_cast<size_t>(std::max(0, gutter.numberField) +
                                    std::max(0, gutter.gap)), ' ');
        }
        emit.emitAt(s, gutterRole);
    }

    // Para wrap: viewport.left = 0, rango visual es la fila visual completa
    int absoluteVisStart = vrow.columnBegin;
    int absoluteVisEnd = vrow.columnEnd;
    if (absoluteVisEnd <= absoluteVisStart) 
        absoluteVisEnd = absoluteVisStart + textWidth;

    instrument::setTag(instrument::Utf8Tag::RangeVisibleRaw);
    std::string_view visibleRaw = utf8::range(line, absoluteVisStart, absoluteVisEnd);
    instrument::clearTag();
    instrument::setTag(instrument::Utf8Tag::ExpandTabs);
    const size_t vstart = row.arena.size();
    utf8::expandTabsInto(row.arena, visibleRaw, absoluteVisStart);
    instrument::clearTag();
    const std::string_view visible(row.arena.data() + vstart, row.arena.size() - vstart);

    std::pair<int, int> visibleSel[2];
    int visibleSelCount = 0;
    for (int i = 0; i < mergedCount; ++i) {
        auto p = merged[i];
        instrument::setTag(instrument::Utf8Tag::ColumnOfSelection);
        int absoluteSc = utf8::columnOf(line, p.first);
        int absoluteEc = utf8::columnOf(line, p.second);
        instrument::clearTag();
        if (absoluteEc <= absoluteVisStart || absoluteSc >= absoluteVisEnd) continue;
        int visibleSc = std::max(absoluteSc, absoluteVisStart) - absoluteVisStart;
        int visibleEc = std::min(absoluteEc, absoluteVisEnd) - absoluteVisStart;
        if (visibleSc < visibleEc)
            visibleSel[visibleSelCount++] = {visibleSc, visibleEc};
    }

    std::pair<int, int> visibleBracket[2];
    int visibleBracketCount = 0;
    for (int i = 0; i < bracketCount; ++i) {
        auto p = bracketIntervals[i];
        instrument::setTag(instrument::Utf8Tag::ColumnOfBracket);
        int absoluteSc = utf8::columnOf(line, p.first);
        int absoluteEc = utf8::columnOf(line, p.second);
        instrument::clearTag();
        if (absoluteEc <= absoluteVisStart || absoluteSc >= absoluteVisEnd) 
            continue;

        int visibleSc = std::max(absoluteSc, absoluteVisStart) - absoluteVisStart;
        int visibleEc = std::min(absoluteEc, absoluteVisEnd) - absoluteVisStart;
        if (visibleSc < visibleEc)
            visibleBracket[visibleBracketCount++] = {visibleSc, visibleEc};
    }

    struct SynVis {
        int s;
        int e;
        SyntaxToken tok;
    };

    std::vector<SynVis> synVis;
    synVis.reserve(spans.size());
    for (auto& sp : spans) {
        instrument::setTag(instrument::Utf8Tag::ColumnOfSyntax);
        int aSc = utf8::columnOf(line, static_cast<int>(sp.begin));
        int aEc = utf8::columnOf(line, static_cast<int>(sp.end));
        instrument::clearTag();
        if (aEc <= absoluteVisStart || aSc >= absoluteVisEnd) 
            continue;

        int vs = std::max(aSc, absoluteVisStart) - absoluteVisStart;
        int ve = std::min(aEc, absoluteVisEnd) - absoluteVisStart;
        if (vs < ve) 
            synVis.push_back({vs, ve, sp.token});
    }

    if (visibleSelCount == 0 && visibleBracketCount == 0 && synVis.empty()) {
        if (isCurrentLine) {
            instrument::setTag(instrument::Utf8Tag::TruncateFilled);
            std::string truncated = utf8::truncate(visible, textWidth);
            instrument::clearTag();
            instrument::setTag(instrument::Utf8Tag::ColumnOfFilled);
            int cc = chrome::colCount(truncated);
            instrument::clearTag();
            size_t s = row.arena.size();
            row.arena.append(truncated);
            for (int c = cc; c < textWidth; ++c) 
                row.arena += ' ';
            emit.emitAt(s, StyleRole::CurrentLine);
        } else {
            instrument::setTag(instrument::Utf8Tag::RangeFilled);
            std::string_view v = utf8::range(visible, 0, textWidth);
            instrument::clearTag();
            emit.emitPiece(v, StyleRole::Default);
        }
        return row;
    }

    std::vector<int> bounds;
    bounds.reserve(2 + visibleSelCount * 2 + visibleBracketCount * 2 + synVis.size() * 2 + 2);
    bounds.push_back(0);
    bounds.push_back(textWidth);
    for (int i = 0; i < visibleSelCount; ++i) {
        bounds.push_back(visibleSel[i].first);
        bounds.push_back(visibleSel[i].second);
    }
    for (int i = 0; i < visibleBracketCount; ++i) {
        bounds.push_back(visibleBracket[i].first);
        bounds.push_back(visibleBracket[i].second);
    }
    for (auto& sv : synVis) {
        bounds.push_back(sv.s);
        bounds.push_back(sv.e);
    }
    std::sort(bounds.begin(), bounds.end());
    bounds.erase(std::unique(bounds.begin(), bounds.end()), bounds.end());
    std::vector<int> clipped;
    clipped.reserve(bounds.size());
    for (int v : bounds)
        if (v >= 0 && v <= textWidth) clipped.push_back(v);
    bounds.swap(clipped);
    if (bounds.empty()) {
        bounds.push_back(0);
        bounds.push_back(textWidth);
    }

    int used = 0;
    for (size_t i = 0; i + 1 < bounds.size(); ++i) {
        int segS = bounds[i];
        int segE = bounds[i + 1];
        if (segS >= segE) continue;
        if (segS >= textWidth) break;
        if (segE > textWidth) segE = textWidth;
        bool inSel = false;
        for (int k = 0; k < visibleSelCount; ++k)
            if (segS >= visibleSel[k].first && segS < visibleSel[k].second) {
                inSel = true;
                break;
            }
        bool inBracket = false;
        if (!inSel)
            for (int k = 0; k < visibleBracketCount; ++k)
                if (segS >= visibleBracket[k].first &&
                    segS < visibleBracket[k].second) {
                    inBracket = true;
                    break;
                }
        instrument::setTag(instrument::Utf8Tag::RangeSegments);
        std::string_view seg = utf8::range(visible, segS, segE);
        instrument::clearTag();
        instrument::setTag(instrument::Utf8Tag::ColumnOfFilled);
        bool beyondContent = seg.empty() && segS >= chrome::colCount(visible);
        instrument::clearTag();
        if (beyondContent) continue;
        if (seg.empty()) continue;
        if (inSel) {
            emit.emitPiece(seg, StyleRole::Selection);
            instrument::setTag(instrument::Utf8Tag::ColumnOfFilled);
            used += chrome::colCount(seg);
            instrument::clearTag();
        } else if (inBracket) {
            emit.emitPiece(seg, StyleRole::BracketMatch);
            instrument::setTag(instrument::Utf8Tag::ColumnOfFilled);
            used += chrome::colCount(seg);
            instrument::clearTag();
        } else {
            SyntaxToken tok = SyntaxToken::Keyword;
            bool hasSyn = false;
            int bestLen = 0;
            for (auto& sv : synVis) {
                if (segS >= sv.s && segS < sv.e) {
                    int len = sv.e - sv.s;
                    if (!hasSyn || len < bestLen) {
                        hasSyn = true;
                        bestLen = len;
                        tok = sv.tok;
                    }
                }
            }
            if (hasSyn) {
                emit.emitPiece(seg, FrameBuilder::syntaxRoleFor(tok));
            } else {
                emit.emitPiece(seg, isCurrentLine ? StyleRole::CurrentLine : StyleRole::Default);
            }
            instrument::setTag(instrument::Utf8Tag::ColumnOfFilled);
            used += chrome::colCount(seg);
            instrument::clearTag();
        }
    }
    instrument::setTag(instrument::Utf8Tag::ColumnOfFilled);
    int visW = chrome::colCount(visible);
    instrument::clearTag();
    if (used < visW) used = visW;
    if (isCurrentLine && used < textWidth) {
        size_t s = row.arena.size();
        row.arena.append(static_cast<size_t>(textWidth - used), ' ');
        emit.emitAt(s, StyleRole::CurrentLine);
    }
    return row;
} // buildContentRowReference

} // namespace test_support
