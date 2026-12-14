#include "rendering/tty/TtyDiff.h"

#include <algorithm>
#include <cassert>
#include <cmath>

#include "rendering/Style.h"
#include "rendering/RenderUtil.h"
#include "rendering/tty/TtyScroll.h"

void TtyDiff::updateCacheState(const Viewport& viewport, const Cursor& cursor,
                               const Document& doc, int topOffset) {
    lastViewportTop_ = viewport.top;
    lastViewportTopOffset_ = topOffset;
    lastViewportLeft_ = viewport.left;
    lastCursorLine_ = cursor.line;
    lastCursorCol_ = cursor.col;
    lastVersion_ = doc.version();
    lastLineCount_ = doc.lineCount();
}

void TtyDiff::splitRows(const std::string& body,
                        std::vector<std::string_view>* rows) {
    rows->clear();
    std::size_t start = 0;
    while (start <= body.size()) {
        std::size_t sep = body.find("\r\n", start);
        if (sep == std::string::npos) {
            rows->emplace_back(body.data() + start, body.size() - start);
            break;
        }
        rows->emplace_back(body.data() + start, sep - start);
        start = sep + 2;
    }
}

void TtyDiff::emitCursor(std::string& out, CellPos pos,
                         FrameCursorShape shape, bool visible, bool endFrame) {
    // Contrato visual: `visible` ya combina modo (Búsqueda oculta, resuelto
    // por app/ en ChromeRequest) y viewport. Si es false se deja oculto
    // (hide de beginFrame).
    if (!visible) return;
    encoder_.moveCursorTo(out, pos);
    encoder_.setCursorStyle(out, shape);
    if (endFrame) encoder_.endFrame(out);
    else encoder_.showCursor(out);
}

void TtyDiff::placeCursor(std::string& out, const Document& doc,
                          const Cursor& cursor, const Viewport& viewport,
                          FrameCursorShape shape, bool visibleByMode,
                          bool endFrame) {
    CellPos pos;
    const bool inViewport =
        builder_.editorCursorPos(doc, cursor, viewport, pos);
    emitCursor(out, pos, shape, visibleByMode && inViewport, endFrame);
}

void TtyDiff::placeCursor(std::string& out, const Document& doc,
                          const Cursor& cursor, const Viewport& viewport,
                          const FrameBuilder::EditorGeometry& g,
                          FrameCursorShape shape, bool visibleByMode,
                          bool endFrame) {
    CellPos pos;
    const bool inViewport =
        builder_.editorCursorPos(doc, cursor, viewport, g, pos);
    emitCursor(out, pos, shape, visibleByMode && inViewport, endFrame);
}

void TtyDiff::emitCurrentCursor(std::string& out, const Document& doc,
                                const Cursor& cursor, const Viewport& viewport,
                                const FrameBuilder::EditorGeometry& g,
                                const ChromeRequest& chrome, bool endFrame) {
    if (chrome.cursorInMessageBar) {
        const CellPos mbar =
            chrome::messageBarCursorCell(g.layout.chrome, chrome.message);
        emitCursor(out, mbar, chrome.cursorShape,
                   mbar.valid() && chrome.cursorVisibleByMode, endFrame);
        return;
    }
    // Contrato visual: solo posicionar/mostrar si el cursor esta en viewport.
    // Si esta fuera (rueda con suppressScrollToCursor_) se deja oculto.
    placeCursor(out, doc, cursor, viewport, g, chrome.cursorShape,
                chrome.cursorVisibleByMode, endFrame);
}

bool TtyDiff::patchContentRow(
    std::string& out, const Document& doc, const Cursor& cursor,
    const Viewport& viewport, const std::optional<Normalized>& sel,
    const std::optional<Normalized>& searchSel,
    const std::optional<Normalized>& bracketOpen,
    const std::optional<Normalized>& bracketClose, int docLine,
    const GutterMetrics& gutter, int textWidth, int contentH,
    const GitMarks* gitMarks) {
    const int row = docLine - viewport.top;
    if (row < 0 || row >= contentH ||
        row >= static_cast<int>(rowCache_.size()))
        return false;
    std::string full = encoder_.encodeRow(builder_.buildContentRow(
        doc, cursor, viewport, sel, searchSel, bracketOpen, bracketClose,
        docLine, gutter, textWidth, gitMarks));
    // rowCache_ guarda la secuencia exacta usada para pintar cada fila,
    // incluido el CSI K inicial: la igualdad con `full` basta para saber
    // si la fila necesita repintado.
    if (rowCache_[static_cast<size_t>(row)] == full) return false;
    encoder_.moveCursorToRaw(out, row + 1, 1);
    out += encoder_.theme().reset;
    out += full;
    rowCache_[static_cast<size_t>(row)] = std::move(full);
    return true;
}

void TtyDiff::patchChrome(std::string& out, const Document& doc,
                             const Cursor& cursor, const std::string& filename,
                             bool modified, const ChromeRequest& chrome,
                             const Layout& layout, int contentH) {
    auto payload = builder_.buildChrome(filename, modified, cursor,
                                        doc.lineCount(), chrome);
    const ChromeData& data = payload.data;
    // El DTO solo lleva estado visual: == basta para saber si el chrome
    // repintaria identico (antes habia que ignorar `expiry` a proposito).
    if (hasLastChromeData_ && data == lastChromeData_) return;
    std::string chromeBody =
        encoder_.encodeChrome(layout.chrome, data, payload.statusAccent);
    if (chromeBody == chromeCache_) {
        lastChromeData_ = data;
        hasLastChromeData_ = true;
        return;
    }

    std::vector<std::string_view> oldRows, newRows;
    splitRows(chromeCache_, &oldRows);
    splitRows(chromeBody, &newRows);
    const size_t n = std::max(oldRows.size(), newRows.size());
    for (size_t i = 0; i < n; ++i) {
        std::string_view oldRow =
            i < oldRows.size() ? oldRows[i] : std::string_view{};
        std::string_view newRow =
            i < newRows.size() ? newRows[i] : std::string_view{};
        if (oldRow == newRow) continue;
        encoder_.moveCursorToRaw(out, contentH + static_cast<int>(i) + 1, 1);
        out += encoder_.theme().reset;
        out += "\x1b[K";
        out.append(newRow.data(), newRow.size());
    }
    chromeCache_ = std::move(chromeBody);
    lastChromeData_ = data;
    hasLastChromeData_ = true;
}

void TtyDiff::rebuildCache(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const softwrap::Index* wrapIndex, const Layout& layout,
    const GitMarks* gitMarks) {
    builder_.updateSyntaxLanguage(filename);
    const int markerCols =
        (gitMarks && gitMarks->markersVisible()) ? 1 : 0;
    const FrameBuilder::EditorGeometry g =
        builder_.editorGeometry(doc, layout, wrapIndex, markerCols);
    const int contentH = g.layout.content.height;
    const int gutterW = g.gutterW;
    const int textWidth = std::max(0, g.layout.content.width - gutterW);
    std::optional<Normalized> sel =
        selection.has_value() ? normalize(*selection) : std::nullopt;
    std::optional<Normalized> searchSel =
        searchHighlight.has_value() ? normalize(*searchHighlight)
                                    : std::nullopt;
    std::optional<Normalized> bracketOpen, bracketClose;
    FrameBuilder::normalizeBracketPair(bracketPair, bracketOpen, bracketClose);

    const softwrap::Index* idx = wrapIndex;
    bool wrap = idx && idx->enabled();

    if (wrap) {
        // `viewport.top` es la primera línea lógica visible; `topOffset` es
        // la fila visual dentro de esa línea desde la cual empieza el viewport.
        const int topLine = std::clamp(viewport.top, 0,
                                       std::max(0, doc.lineCount() - 1));
        int base = idx->firstRowOfViewport(topLine, viewport.topOffset);
        if (base < 0) base = 0;

        int maxDocLineNeeded = 0;
        for (int r = 0; r < contentH; ++r) {
            const int windowRow = base + r;
            if (windowRow >= idx->rowCount()) break;
            const softwrap::VisualRow& vr = idx->rowAt(windowRow);
            if (vr.docLine >= doc.lineCount()) continue;
            if (vr.docLine > maxDocLineNeeded) maxDocLineNeeded = vr.docLine;
        }
        {
            SyntaxCache& cache = builder_.activeCache();
            int need = maxDocLineNeeded + 1;
            if (need > 0 && !cache.isValidThrough(need))
                cache.ensureValid(doc, need);
        }

        rowCache_.clear();
        for (int r = 0; r < contentH; ++r) {
            const int windowRow = base + r;
            softwrap::VisualRow vr = idx->rowAt(windowRow);
            rowCache_.push_back(encoder_.encodeRow(builder_.buildContentRow(
                doc, cursor, viewport, sel, searchSel, bracketOpen, bracketClose,
                vr, g.gutter, textWidth, gitMarks)));
        }
    } else {
        {
            SyntaxCache& cache = builder_.activeCache();
            int need = viewport.top + contentH;
            if (need > doc.lineCount()) need = doc.lineCount();
            if (need > 0 && !cache.isValidThrough(need))
                cache.ensureValid(doc, need);
        }

        rowCache_.clear();
        for (int r = 0; r < contentH; ++r) {
            int dl = viewport.top + r;
            rowCache_.push_back(encoder_.encodeRow(builder_.buildContentRow(
                doc, cursor, viewport, sel, searchSel, bracketOpen, bracketClose,
                dl, g.gutter, textWidth, gitMarks)));
        }
    }

    auto payload = builder_.buildChrome(filename, modified, cursor,
                                        doc.lineCount(), chrome);
    chromeCache_ =
        encoder_.encodeChrome(g.layout.chrome, payload.data, payload.statusAccent);
    lastChromeData_ = payload.data;
    hasLastChromeData_ = true;

    hasCache_ = true;
    cachedContentH_ = contentH;
    cachedLayout_ = layout;
    lastVersion_ = doc.version();
    lastLineCount_ = doc.lineCount();
    lastGutterW_ = gutterW;
    lastGitEpoch_ = gitMarks ? gitMarks->epoch : 0;
    lastMarkerCols_ = markerCols;
    lastBracketPair_ = bracketPair;
    hasLastBracketPair_ = true;
}

std::string TtyDiff::buildCursorMoveFrame(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const Layout& layout, const GitMarks* gitMarks) {
    builder_.updateSyntaxLanguage(filename);
    const int markerCols =
        (gitMarks && gitMarks->markersVisible()) ? 1 : 0;
    const uint64_t epoch = gitMarks ? gitMarks->epoch : 0;
    // Sin el mismo epoch/geometría no se reutilizan filas: el rebuild total
    // es el único camino seguro.
    if (markerCols != lastMarkerCols_ || epoch != lastGitEpoch_) return "";
    // Usa el layout completo recibido directamente, no reconstruye desde
    // viewport.height + kChromeRows, preservando la geometria de chrome.
    const FrameBuilder::EditorGeometry g =
        builder_.editorGeometry(doc, layout, nullptr, markerCols);
    const int contentH = layout.content.height;
    if (contentH <= 0 || static_cast<int>(rowCache_.size()) != contentH)
        return "";

    const int gutterW = g.gutterW;
    const int textWidth = std::max(0, layout.content.width - gutterW);
    const std::optional<Normalized> sel = std::nullopt;
    const std::optional<Normalized> searchSel = std::nullopt;
    const std::optional<Normalized> bracketOpen = std::nullopt;
    const std::optional<Normalized> bracketClose = std::nullopt;

    std::string out;
    encoder_.hideCursor(out);
    if (lastCursorLine_ == cursor.line) {
        patchContentRow(out, doc, cursor, viewport, sel, searchSel, bracketOpen,
                        bracketClose, cursor.line, g.gutter, textWidth, contentH,
                        gitMarks);
    } else {
        patchContentRow(out, doc, cursor, viewport, sel, searchSel, bracketOpen,
                        bracketClose, lastCursorLine_, g.gutter, textWidth,
                        contentH, gitMarks);
        patchContentRow(out, doc, cursor, viewport, sel, searchSel, bracketOpen,
                        bracketClose, cursor.line, g.gutter, textWidth, contentH,
                        gitMarks);
    }
    // La edición pudo propagar estado multilínea (/*, raw string) más allá
    // de la fila del cursor: el patch de una sola fila deja el viewport con
    // spans stale. Si el viewport sigue sin validez, completarlo (acotado
    // por viewport, nunca n) y recalcular/comparar todas las filas del
    // viewport, emitiendo al terminal solamente las que cambiaron
    // (patchContentRow compara contra rowCache_). Caso neutro/edit de una
    // línea: ya está válido y se conserva el O(1) sin entrar al loop.
    {
        SyntaxCache& cache = builder_.activeCache();
        int need = viewport.top + contentH;
        if (need > doc.lineCount()) need = doc.lineCount();
        if (need > 0 && !cache.isValidThrough(need)) {
            cache.ensureValid(doc, need);
            for (int r = 0; r < contentH; ++r) {
                int dl = viewport.top + r;
                patchContentRow(out, doc, cursor, viewport, sel, searchSel,
                                bracketOpen, bracketClose, dl, g.gutter,
                                textWidth, contentH, gitMarks);
            }
        }
    }
    patchChrome(out, doc, cursor, filename, modified, chrome, layout,
                   contentH);

    emitCurrentCursor(out, doc, cursor, viewport, g, chrome,
                      /*endFrame=*/false);
    lastCursorLine_ = cursor.line;
    lastCursorCol_ = cursor.col;
    lastVersion_ = doc.version();
    lastLineCount_ = doc.lineCount();
    return out;
}

// Precondition: rowCache_[i] corresponds to document line viewport.top + i
// and rowCache_.size() == contentH. This function preserves that invariant
// while scrolling by one or more rows.
std::string TtyDiff::buildScrollFrame(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair, int deltaTop,
    const Layout& layout, const GitMarks* gitMarks) {
    builder_.updateSyntaxLanguage(filename);
    const int markerCols =
        (gitMarks && gitMarks->markersVisible()) ? 1 : 0;
    const uint64_t epoch = gitMarks ? gitMarks->epoch : 0;
    if (markerCols != lastMarkerCols_ || epoch != lastGitEpoch_) return "";
    // Usa el layout completo recibido directamente, no reconstruye desde
    // viewport.height + kChromeRows, preservando la geometria de chrome.
    const FrameBuilder::EditorGeometry g =
        builder_.editorGeometry(doc, layout, nullptr, markerCols);
    const int contentH = layout.content.height;
    const TtyScrollOp scrollOp = scrollOpFor(contentH, deltaTop);
    const int absDelta = scrollOp.absDelta;
    if (!scrollOp.useRegion) return "";
    assert(static_cast<int>(rowCache_.size()) == contentH);
    if (static_cast<int>(rowCache_.size()) != contentH) return "";

    const int gutterW = g.gutterW;
    const int textWidth = std::max(0, layout.content.width - gutterW);
    // El ancho del gutter cambio: las filas ya cacheadas conservan el ancho
    // viejo y la region de scroll las desplazaria sin repintarlas. Declinar
    // para que buildDiffFrame haga el rebuild total (gate de lastGutterW_).
    if (gutterW != lastGutterW_) return "";
    std::optional<Normalized> sel =
        selection.has_value() ? normalize(*selection) : std::nullopt;
    std::optional<Normalized> searchSel =
        searchHighlight.has_value() ? normalize(*searchHighlight)
                                    : std::nullopt;
    std::optional<Normalized> bracketOpen, bracketClose;
    FrameBuilder::normalizeBracketPair(bracketPair, bracketOpen, bracketClose);

    auto encodeEnteringRow = [&](int docLine) {
        return encoder_.encodeRow(builder_.buildContentRow(
            doc, cursor, viewport, sel, searchSel, bracketOpen, bracketClose,
            docLine, g.gutter, textWidth, gitMarks));
    };

    std::string out;
    encoder_.hideCursor(out);
    out += scrollRegionPrefix(contentH, scrollOp);

    if (deltaTop > 0) {
        for (int i = 0; i < absDelta; ++i) rowCache_.pop_front();
        for (int i = 0; i < absDelta; ++i) {
            const int docLine = viewport.top + contentH - absDelta + i;
            rowCache_.push_back(encodeEnteringRow(docLine));
        }
        for (int i = 0; i < absDelta; ++i) {
            const int row = contentH - absDelta + i;
            encoder_.moveCursorToRaw(out, row + 1, 1);
            out += encoder_.theme().reset;
            out += rowCache_[static_cast<size_t>(row)];
        }
    } else {
        for (int i = 0; i < absDelta; ++i) rowCache_.pop_back();
        for (int i = 0; i < absDelta; ++i) {
            const int docLine = viewport.top + absDelta - 1 - i;
            rowCache_.push_front(encodeEnteringRow(docLine));
        }
        for (int i = 0; i < absDelta; ++i) {
            encoder_.moveCursorToRaw(out, i + 1, 1);
            out += encoder_.theme().reset;
            out += rowCache_[static_cast<size_t>(i)];
        }
    }

    if (lastCursorLine_ == cursor.line) {
        patchContentRow(out, doc, cursor, viewport, sel, searchSel, bracketOpen,
                        bracketClose, cursor.line, g.gutter, textWidth, contentH,
                        gitMarks);
    } else {
        patchContentRow(out, doc, cursor, viewport, sel, searchSel, bracketOpen,
                        bracketClose, lastCursorLine_, g.gutter, textWidth,
                        contentH, gitMarks);
        patchContentRow(out, doc, cursor, viewport, sel, searchSel, bracketOpen,
                        bracketClose, cursor.line, g.gutter, textWidth, contentH,
                        gitMarks);
    }
    patchChrome(out, doc, cursor, filename, modified, chrome,
                   g.layout, contentH);

    emitCurrentCursor(out, doc, cursor, viewport, g, chrome,
                      /*endFrame=*/false);

    updateCacheState(viewport, cursor, doc, 0);
    return out;
}

std::string TtyDiff::buildDiffFrame(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const softwrap::Index* wrapIndex, const GitMarks* gitMarks) {
    // Adaptador: deriva el layout historico y delega a la implementacion
    // unica con Layout. Usa content.height + kChromeRows para
    // reconstruir la geometria que el codigo anterior esperaba.
    const Layout layout =
        computeLayout(viewport.height + kChromeRows, viewport.width);
    return buildDiffFrame(doc, cursor, viewport, filename, modified, chrome,
                          selection, searchHighlight, bracketPair, wrapIndex,
                          layout, gitMarks);
}

std::string TtyDiff::buildDiffFrame(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const softwrap::Index* wrapIndex, const Layout& layout,
    const GitMarks* gitMarks) {
    const bool langChanged = builder_.updateSyntaxLanguage(filename);
    const int markerCols =
        (gitMarks && gitMarks->markersVisible()) ? 1 : 0;
    const uint64_t gitEpoch = gitMarks ? gitMarks->epoch : 0;
    const FrameBuilder::EditorGeometry geom =
        builder_.editorGeometry(doc, layout, wrapIndex, markerCols);
    const int contentH = layout.content.height;

    const bool wrapEnabled = wrapIndex && wrapIndex->enabled();

    // En wrap, topOffset desplaza la primera fila visual aunque top sea igual.
    // En no-wrap no participa en el layout visual.
    const int effTopOffset = wrapEnabled ? viewport.topOffset : 0;

    bool bracketChanged = false;
    if (!hasLastBracketPair_) bracketChanged = true;
    else if (lastBracketPair_ != bracketPair) bracketChanged = true;
    if (!hasCache_ || langChanged || viewport.width != lastViewportW_ ||
        viewport.height != lastViewportH_ || cachedContentH_ != contentH ||
        !sameLayout(cachedLayout_, layout) ||
        geom.gutterW != lastGutterW_ || bracketChanged ||
        wrapEnabled != lastWrapEnabled_ ||
        markerCols != lastMarkerCols_ || gitEpoch != lastGitEpoch_ ||
        effTopOffset != lastViewportTopOffset_) {   // ← nuevo
        rebuildCache(doc, cursor, viewport, filename, modified, chrome,
                     selection, searchHighlight, bracketPair, wrapIndex, layout,
                     gitMarks);
        lastViewportW_ = viewport.width;
        lastViewportH_ = viewport.height;
        lastGutterW_ = geom.gutterW;
        lastWrapEnabled_ = wrapEnabled;
        lastViewportTopOffset_ = effTopOffset;   // ← nuevo
        updateCacheState(viewport, cursor, doc, effTopOffset);
        std::string out;
        encoder_.beginFrame(out);
        for (auto& row : rowCache_) {
            out += row;
            out += "\r\n";
        }
        out += chromeCache_;
        if (!chrome.cursorVisibleByMode) return out;
        {
            // Misma geometría (incluida la columna del marcador) que el
            // contenido recién reconstruido: si `markerCols` difiere, el
            // cursor quedaría una celda corrido.
            const FrameBuilder::EditorGeometry g =
                builder_.editorGeometry(doc, layout, wrapIndex, markerCols);
            emitCurrentCursor(out, doc, cursor, viewport, g, chrome,
                              /*endFrame=*/true);
        }
        return out;
    }

    const int deltaTop = viewport.top - lastViewportTop_;
    const int deltaLeft = viewport.left - lastViewportLeft_;
    const bool noHighlight = !selection.has_value() &&
                             !searchHighlight.has_value() &&
                             !bracketPair.has_value();

    if (!wrapEnabled && (deltaTop == 1 || deltaTop == -1) && deltaLeft == 0 && noHighlight) {
        const std::string scrollFrame = buildScrollFrame(
            doc, cursor, viewport, filename, modified, chrome,
            selection, searchHighlight, bracketPair, deltaTop, layout,
            gitMarks);
        if (!scrollFrame.empty()) return scrollFrame;
    }

    if (!wrapEnabled && deltaTop == 0 && deltaLeft == 0 && noHighlight) {
        const bool sameLineEdit =
            doc.version() != lastVersion_ && cursor.line == lastCursorLine_ &&
            cursor.col != lastCursorCol_ && doc.lineCount() == lastLineCount_;
        const bool pureCursorMove =
            doc.version() == lastVersion_ &&
            (cursor.line != lastCursorLine_ || cursor.col != lastCursorCol_);
        if (sameLineEdit || pureCursorMove) {
            const std::string moveFrame = buildCursorMoveFrame(
                doc, cursor, viewport, filename, modified, chrome, layout,
                gitMarks);
            if (!moveFrame.empty()) return moveFrame;
        }
    }

    // Camino lento: usa el layout completo del Editor para construir el
    // Frame, preservando la geometria de chrome.
    Frame fresh = builder_.buildFrame(doc, cursor, viewport, filename, modified,
                                      chrome, selection,
                                      searchHighlight, bracketPair, wrapIndex,
                                      layout, gitMarks);
    std::vector<std::string> newRows;
    newRows.reserve(fresh.contentRows.size() + 2);
    for (const auto& r : fresh.contentRows)
        newRows.push_back(encoder_.encodeRow(r));
    const std::string freshChrome = encoder_.encodeChrome(
        fresh.layout.chrome, fresh.chrome, fresh.statusAccent);
    std::vector<std::string_view> newChromeRows;
    splitRows(freshChrome, &newChromeRows);
    for (const auto& sr : newChromeRows)
        newRows.emplace_back(sr.data(), sr.size());

    std::vector<std::string_view> oldChromeRows;
    splitRows(chromeCache_, &oldChromeRows);
    std::string out;
    encoder_.hideCursor(out);
    for (size_t i = 0; i < newRows.size(); ++i) {
        std::string_view oldRow;
        if (i < static_cast<size_t>(contentH)) {
            if (i < rowCache_.size()) oldRow = rowCache_[i];
        } else if (i - static_cast<size_t>(contentH) < oldChromeRows.size()) {
            oldRow = oldChromeRows[i - static_cast<size_t>(contentH)];
        }
        if (oldRow == newRows[i]) continue;
        encoder_.moveCursorToRaw(out, static_cast<int>(i) + 1, 1);
        out += encoder_.theme().reset;
        out += "\x1b[K";
        out += newRows[i];
    }

    rowCache_.clear();
    for (int i = 0; i < contentH && static_cast<size_t>(i) < newRows.size(); ++i)
        rowCache_.emplace_back(newRows[static_cast<size_t>(i)]);
    chromeCache_.clear();
    for (size_t i = static_cast<size_t>(contentH); i < newRows.size(); ++i) {
        if (i > static_cast<size_t>(contentH)) chromeCache_ += "\r\n";
        chromeCache_ += newRows[i];
    }
    lastChromeData_ = fresh.chrome;
    hasLastChromeData_ = true;
    lastBracketPair_ = bracketPair;
    hasLastBracketPair_ = true;
    lastGutterW_ = fresh.gutterW;
    lastGitEpoch_ = gitEpoch;
    lastMarkerCols_ = markerCols;

    if (!chrome.cursorVisibleByMode) {
        updateCacheState(viewport, cursor, doc, effTopOffset);
        return out;
    }
    {
        // Cursor sobre la misma geometría que el frame (markerCols incluido).
        const FrameBuilder::EditorGeometry g =
            builder_.editorGeometry(doc, layout, wrapIndex, markerCols);
        emitCurrentCursor(out, doc, cursor, viewport, g, chrome,
                          /*endFrame=*/false);
    }

    updateCacheState(viewport, cursor, doc, effTopOffset);
    return out;
}
