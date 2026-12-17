#include "rendering/frame/FrameBuilder.h"

#include <algorithm>
#include <vector>

#include "base/utf8.h"
#include "diagnostics/Instrument.h"
#include "layout/Gutter.h"
#include "layout/SoftWrap.h"
#include "rendering/RenderUtil.h"
#include "syntax/SyntaxLanguage.h"

namespace {

// Arma el ChromeData desde la presentación ya resuelta. PURO: sin ANSI y
// sin app/; el accent de la etiqueta de estado (StatusBar) vive en
// Frame::statusAccent como StyleRole y lo resuelve el backend.
//   data.statusBar  -> StatusBar (fila superior fija)
//   data.message -> MessageBar (fila inferior, MessageBarData: texto+tipo)
ChromeData editorChromeData(const std::string& filename, bool modified,
                            const std::string& estado,
                            const std::string& branch,
                            const MessageBarData& message,
                            const Cursor& cursor, int totalLines) {
    ChromeData data;
    data.statusBar.name = chrome::baseName(filename);
    if (data.statusBar.name.empty()) data.statusBar.name = "[sin nombre]";
    data.statusBar.path = chrome::collapseHome(chrome::dirName(filename));
    if (data.statusBar.path == ".") data.statusBar.path = "";
    data.statusBar.branch = branch;
    data.statusBar.estado = estado;
    data.statusBar.modified = modified;
    data.message = message;
    data.statusBar.cursorLine = cursor.line;
    data.statusBar.cursorCol = cursor.col;
    data.statusBar.totalLines = totalLines;
    return data;
}

// Celda de número de línea agregada a `out` (sin temporaries): número
// centrado en el campo numérico + separador. Si el número no cabe en el
// campo (viewport muy angosto) se conserva la COLA, igual que el formato
// historico alineado a la derecha.
void appendGutterCell(std::string& out, int lineNumber1Based,
                      const GutterMetrics& gm) {
    if (gm.total <= 0) return;
    std::string numStr = std::to_string(lineNumber1Based); // SSO, sin heap
    if (gm.numberField > 0) {
        if (static_cast<int>(numStr.size()) > gm.numberField)
            numStr = numStr.substr(
                numStr.size() - static_cast<size_t>(gm.numberField));
        const int pad = std::max(0, gm.numberField - static_cast<int>(numStr.size()));
        out.append(static_cast<size_t>(pad), ' ');
        out += numStr;
    }
    if (gm.gap > 0) out.append(static_cast<size_t>(gm.gap), ' ');
}

// Referencia a un tramo ya agregado a la arena (offsets, no punteros: las
// agregaciones posteriores pueden realocar sin invalidarla).
struct SegRef {
    size_t start;
    size_t len;
    StyleRole role;
};

// Emisor de la fila: acumula SegRefs y los materializa como vistas sobre la
// arena final en el destructor (cubre todos los returns). Tras el commit la
// arena no vuelve a crecer, así que las vistas quedan estables.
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
        refs.push_back(SegRef{
            static_cast<size_t>(piece.data() - row.arena.data()),
            piece.size(), role});
    }
};

} // namespace

StyleRole FrameBuilder::syntaxRoleFor(SyntaxToken tok) {
    switch (tok) {
        case SyntaxToken::Keyword:      return StyleRole::SyntaxKeyword;
        case SyntaxToken::Type:         return StyleRole::SyntaxType;
        case SyntaxToken::Preprocessor: return StyleRole::SyntaxPreprocessor;
        case SyntaxToken::String:       return StyleRole::SyntaxString;
        case SyntaxToken::Character:    return StyleRole::SyntaxCharacter;
        case SyntaxToken::Number:       return StyleRole::SyntaxNumber;
        case SyntaxToken::Comment:      return StyleRole::SyntaxComment;
        case SyntaxToken::Heading:      return StyleRole::SyntaxHeading;
        case SyntaxToken::Bold:         return StyleRole::SyntaxBold;
        case SyntaxToken::Italic:       return StyleRole::SyntaxItalic;
        case SyntaxToken::Code:         return StyleRole::SyntaxCode;
        case SyntaxToken::CodeBlock:    return StyleRole::SyntaxCodeBlock;
        case SyntaxToken::Link:         return StyleRole::SyntaxLink;
        case SyntaxToken::LinkUrl:      return StyleRole::SyntaxLinkUrl;
        case SyntaxToken::Image:        return StyleRole::SyntaxImage;
        case SyntaxToken::BlockQuote:   return StyleRole::SyntaxBlockQuote;
        case SyntaxToken::HorizontalRule: return StyleRole::SyntaxHorizontalRule;
        case SyntaxToken::ListItem:     return StyleRole::SyntaxListItem;
    }
    return StyleRole::SyntaxKeyword;
}

void FrameBuilder::normalizeBracketPair(const std::optional<BracketPair>& pair,
                                        std::optional<Normalized>& outOpen,
                                        std::optional<Normalized>& outClose) {
    outOpen = std::nullopt;
    outClose = std::nullopt;
    if (!pair) return;
    Selection so{pair->open, {pair->open.line, pair->open.col + 1}};
    Selection sc{pair->close, {pair->close.line, pair->close.col + 1}};
    outOpen = normalize(so);
    outClose = normalize(sc);
}

SyntaxState FrameBuilder::syntaxStateAt(const Document& doc, int targetLine) const {
    if (targetLine <= 0) return SyntaxState{};
    int t = std::min(targetLine, doc.lineCount());
    auto& cache = activeCache();
    const_cast<SyntaxCache&>(cache).ensureValid(doc, t);
    return cache.stateBefore(t);
}

bool FrameBuilder::updateSyntaxLanguage(const std::string& filename) const {
    auto lang = languageFromFilename(filename);
    bool changed = false;
    if (lang != syntaxHighlighter_.language()) {
        syntaxHighlighter_.setLanguage(lang);
        changed = true;
    }
    auto& cache = activeCache();
    if (cache.language() != lang) {
        const_cast<SyntaxCache&>(cache).setLanguage(lang);
    }
    if (externalCache_ && syntaxCache_.language() != lang) {
        syntaxCache_.setLanguage(lang);
    }
    return changed;
}

Layout FrameBuilder::calculateLayout(int contentRows, int width) const {
    return computeLayout(contentRows + kChromeRows, width);
}

FrameBuilder::EditorGeometry FrameBuilder::editorGeometry(
    const Document& doc, const Viewport& viewport,
    const softwrap::Index* wrapIndex, int markerCols) const {
    EditorGeometry g;
    g.layout = calculateLayout(viewport.height, viewport.width);
    g.gutter = gutterMetrics(doc.lineCount(), viewport.width, markerCols);
    g.gutterW = g.gutter.total;
    g.wrapIndex = wrapIndex;
    g.wrapEnabled = wrapIndex && wrapIndex->enabled();
    return g;
}

FrameBuilder::EditorGeometry FrameBuilder::editorGeometry(
    const Document& doc, const Layout& layout,
    const softwrap::Index* wrapIndex, int markerCols) const {
    // Usa el layout completo pasado directamente (no lo recalcula desde
    // viewport.height + kChromeRows). Para fast paths de GuiRenderer que
    // ya recibieron el layout completo del Editor.
    EditorGeometry g;
    g.layout = layout;
    g.gutter = gutterMetrics(doc.lineCount(), layout.content.width, markerCols);
    g.gutterW = g.gutter.total;
    g.wrapIndex = wrapIndex;
    g.wrapEnabled = wrapIndex && wrapIndex->enabled();
    return g;
}

bool FrameBuilder::editorCursorPos(const Document& doc,
                                    const Cursor& cursor,
                                    const Viewport& viewport,
                                    CellPos& out,
                                    const softwrap::Index* wrapIndex) const {
    const EditorGeometry g = editorGeometry(doc, viewport, wrapIndex);
    return editorCursorPos(doc, cursor, viewport, g, out);
}

bool FrameBuilder::editorCursorPos(const Document& doc,
                                    const Cursor& cursor,
                                    const Viewport& viewport,
                                    const EditorGeometry& g,
                                    CellPos& out) const {
    if (g.wrapEnabled) {
        const softwrap::Index* idx = g.wrapIndex;
        if (!idx) return false;
        // `viewport.top` es una línea lógica. Si el cursor quedó fuera de la
        // ventana del índice, no hay posición visual válida que pintar.
        const int lineCount = doc.lineCount();
        const int topLine = std::clamp(viewport.top, 0,
                                       std::max(0, lineCount - 1));
        if (!idx->coversLine(cursor.line)) {
            out = CellPos{};
            return false;
        }
        int vr = idx->visualRowOf({cursor.line, cursor.col});
        int base = idx->firstRowOfViewport(topLine, viewport.topOffset);
        if (vr < 0 || base < 0) {
            out = CellPos{};
            return false;
        }
        int row = g.layout.content.row + (vr - base);
        int vc = idx->visualColumnOf(doc, {cursor.line, cursor.col});
        int col = g.gutterW + vc + g.layout.content.col;
        const int rowLo = g.layout.content.row;
        const int rowHi = rowLo + g.layout.content.height - 1;
        const int colLo = g.layout.content.col;
        const int colHi = colLo + std::max(1, g.layout.content.width) - 1;
        if (row < rowLo || row > rowHi || col < colLo || col > colHi) {
            out = CellPos{};
            return false;
        }
        out = CellPos(col, row);
        return true;
    }
    // Todo 0-based (celdas, no CUP): el +1 a terminal vive en el borde TTY.
    const int row = cursor.line - viewport.top;
    const int absoluteCol = cursor.visualColumn(doc);
    const int col = g.gutterW + (absoluteCol - viewport.left) + g.layout.content.col;
    const int rowLo = g.layout.content.row;
    const int rowHi = rowLo + g.layout.content.height - 1;
    const int colLo = g.layout.content.col;
    const int colHi = colLo + std::max(1, g.layout.content.width) - 1;
    // Sin clamp silencioso: fuera del viewport => false e inválida para
    // diagnóstico, pero el llamador NO debe pintarla.
    if (row < rowLo || row > rowHi || col < colLo || col > colHi) {
        out = CellPos{};
        return false;
    }
    out = CellPos(col, row);
    return true;
}

StyledRow FrameBuilder::buildContentRow(
    const Document& doc,
    const Cursor& cursor,
    const Viewport& viewport,
    const std::optional<Normalized>& sel,
    const std::optional<Normalized>& searchSel,
    const std::optional<Normalized>& bracketOpen,
    const std::optional<Normalized>& bracketClose,
    int docLine,
    int gutterW,
    int textWidth) const {
    // Wrapper para compatibilidad: crea VisualRow con el rango correcto
    // basado en viewport.left (comportamiento original sin wrap).
    int absStart = viewport.left;
    int absEnd = absStart + textWidth;
    softwrap::VisualRow vr{docLine, 0, 0, absStart, absEnd, true, true};
    return buildContentRow(doc, cursor, viewport, sel, searchSel, bracketOpen,
                           bracketClose, vr, gutterW, textWidth);
}

StyledRow FrameBuilder::buildContentRow(
    const Document& doc,
    const Cursor& cursor,
    const Viewport& viewport,
    const std::optional<Normalized>& sel,
    const std::optional<Normalized>& searchSel,
    const std::optional<Normalized>& bracketOpen,
    const std::optional<Normalized>& bracketClose,
    const softwrap::VisualRow& vrow,
    int gutterW,
    int textWidth) const {
    return buildContentRow(doc, cursor, viewport, sel, searchSel, bracketOpen,
                           bracketClose, vrow,
                           gutterMetrics(doc.lineCount(), gutterW), textWidth,
                           nullptr);
}

// Wrapper con geometría explícita para una línea lógica (sin wrap).
StyledRow FrameBuilder::buildContentRow(
    const Document& doc,
    const Cursor& cursor,
    const Viewport& viewport,
    const std::optional<Normalized>& sel,
    const std::optional<Normalized>& searchSel,
    const std::optional<Normalized>& bracketOpen,
    const std::optional<Normalized>& bracketClose,
    int docLine,
    const GutterMetrics& gutter,
    int textWidth,
    const GitMarks* gitMarks) const {
    int absStart = viewport.left;
    int absEnd = absStart + textWidth;
    softwrap::VisualRow vr{docLine, 0, 0, absStart, absEnd, true, true};
    return buildContentRow(doc, cursor, viewport, sel, searchSel, bracketOpen,
                           bracketClose, vr, gutter, textWidth, gitMarks);
}

// Implementación con geometría explícita (marker/number/gap) y marcas Git.
StyledRow FrameBuilder::buildContentRow(
    const Document& doc,
    const Cursor& cursor,
    const Viewport& viewport,
    const std::optional<Normalized>& sel,
    const std::optional<Normalized>& searchSel,
    const std::optional<Normalized>& bracketOpen,
    const std::optional<Normalized>& bracketClose,
    const softwrap::VisualRow& vrow,
    const GutterMetrics& gutter,
    int textWidth,
    const GitMarks* gitMarks) const {
    (void)viewport;
    instrument::ScopedTimer _t(instrument::renderEditorRowTimer());
    if (instrument::isEnabled()) instrument::onRenderEditorRow();
    StyledRow row;
    const bool isCurrentLine = (vrow.docLine == cursor.line);
    row.isCurrentLine = isCurrentLine && vrow.docLine < doc.lineCount();
    const int gutterW = gutter.total;
    // Una sola reserva por fila (1 alloc): gutter + bytes visibles (UTF-8 y
    // tabs expanden más allá de las columnas) + pad. Los segmentos se
    // registran como offsets y RowEmit los vuelve vistas al final.
    row.arena.reserve(static_cast<size_t>(
        std::max(0, gutterW) + (std::max(0, textWidth) + 16) * 4 + 32));
    RowEmit emit(row);

    const bool marksVisible = gitMarks && gitMarks->markersVisible();
    const int lineCount = doc.lineCount();
    GitLineMark lineMark = GitLineMark::None;
    bool deletedAbove = false;
    bool deletedBelow = false;
    if (marksVisible && vrow.docLine >= 0 && vrow.docLine < lineCount) {
        if (static_cast<size_t>(vrow.docLine) < gitMarks->lines.size())
            lineMark = gitMarks->lines[static_cast<size_t>(vrow.docLine)];
        if (vrow.firstOfLine &&
            static_cast<size_t>(vrow.docLine) < gitMarks->deletionBefore.size())
            deletedAbove =
                gitMarks->deletionBefore[static_cast<size_t>(vrow.docLine)] != 0;
        if (vrow.lastOfLine && vrow.docLine == lineCount - 1 &&
            static_cast<size_t>(lineCount) < gitMarks->deletionBefore.size())
            deletedBelow =
                gitMarks->deletionBefore[static_cast<size_t>(lineCount)] != 0;
    }
    if (vrow.firstOfLine && lineMark != GitLineMark::None)
        row.gitMark = lineMark;
    row.gitDeletedAbove = deletedAbove;
    row.gitDeletedBelow = deletedBelow;

    if (vrow.docLine >= lineCount) {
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

    auto& cache = activeCache();
    if (!cache.isValidThrough(vrow.docLine + 1))
        const_cast<SyntaxCache&>(cache).ensureValid(doc, vrow.docLine + 1);
    const auto& spans = cache.spansFor(vrow.docLine);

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
    if (isLineBreak(sel) || isLineBreak(searchSel)) lineBreakSelected = true;

    const StyleRole gutterRole =
        isCurrentLine ? StyleRole::GutterCurrent : StyleRole::Gutter;

    auto emitMarker = [&]() {
        if (gutter.markerField <= 0) return;
        size_t s = row.arena.size();
        row.arena.append(static_cast<size_t>(gutter.markerField), ' ');
        // La reserva vacía forma parte del fondo de la fila actual. Las marcas
        // Git conservan su rol y se dibujan encima en ambos backends.
        StyleRole role = isCurrentLine ? StyleRole::CurrentLine
                                       : StyleRole::GutterBlank;
        if (deletedAbove || deletedBelow) {
            // TTY prioriza el triángulo de borrado sobre la marca de línea.
            // La GUI conserva ambos vía los flags del StyledRow.
            role = StyleRole::GitDeleted;
        } else if (vrow.firstOfLine && lineMark == GitLineMark::Added) {
            role = StyleRole::GitAdded;
        } else if (vrow.firstOfLine && lineMark == GitLineMark::Modified) {
            role = StyleRole::GitModified;
        }
        emit.emitAt(s, role);
    };

    if (line.empty() && lineBreakSelected) {
        emitMarker();
        size_t s = row.arena.size();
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
            merged[mergedCount - 1].second =
                std::max(merged[mergedCount - 1].second, p.second);
    }

    // Gutter: número de línea solo en primera fila visual de la línea
    {
        emitMarker();
        size_t s = row.arena.size();
        if (vrow.firstOfLine) {
            appendGutterCell(row.arena, vrow.docLine + 1, gutter);
        } else {
            row.arena.append(
                static_cast<size_t>(std::max(0, gutter.numberField) +
                                    std::max(0, gutter.gap)),
                ' ');
        }
        emit.emitAt(s, gutterRole);
    }

    // Rango visible de esta fila
    // Con soft-wrap lo aporta el indice (byteBegin/byteEnd)
    // sin wrap se deriva UNA sola vez de las columnas visibles (scroll horizontal incluido)
    // y se reutiliza para el texto y para descartar overlays/spans por interseccion de bytes.
    int absoluteVisStart = vrow.columnBegin;
    int absoluteVisEnd = vrow.columnEnd;
    if (absoluteVisEnd <= absoluteVisStart) absoluteVisEnd = absoluteVisStart + textWidth;

    const int lineSize = static_cast<int>(line.size());
    // Convencion de VisualRow:
    // un rango no vacio indica que SoftWrap::Index aporto los offsets
    // sin wrap ambos campos quedan en cero.
    const bool hasRowBytes = vrow.byteEnd > vrow.byteBegin;
    const bool needsColumnMap = mergedCount > 0 || bracketCount > 0 || !spans.empty();
    int visibleByteBegin = 0;
    int visibleByteEnd = 0;
    bool exactByteBegin = false;

    instrument::setTag(instrument::Utf8Tag::RangeVisibleRaw);
    if (hasRowBytes) {
        // El indice ya calculo los bytes de la fila:
        // usarlos directamente evita volver a resolver el rango por columnas.
        // Solo se construye la tabla byte->columna si hay overlays o spans que la necesiten.
        visibleByteBegin = std::clamp(vrow.byteBegin, 0, lineSize);
        visibleByteEnd = std::clamp(vrow.byteEnd, visibleByteBegin, lineSize);
        exactByteBegin = true;
        if (needsColumnMap)
            layout_.build(line, absoluteVisStart, absoluteVisEnd, visibleByteBegin, vrow.columnBegin);
    } else {
        // Sin wrap: 
        // un unico barrido hasta absoluteVisEnd resuelve el rango visible de bytes 
        // (incluido el caso de una celda ancha que cruza el borde izq)
        // y deja la tabla lista para los overlays.
        layout_.build(line, absoluteVisStart, absoluteVisEnd);
        const auto [vb, ve] = layout_.byteRange(absoluteVisStart, absoluteVisEnd);
        visibleByteBegin = vb;
        visibleByteEnd = ve;
        exactByteBegin = visibleByteBegin == lineSize ||
                         layout_.clampedColumnOfByte(visibleByteBegin) == absoluteVisStart;
    }
    instrument::clearTag();

    const bool useByteFilter = visibleByteBegin < visibleByteEnd;
    const std::string_view visibleRaw(
        line.data() + visibleByteBegin,
        static_cast<size_t>(visibleByteEnd - visibleByteBegin));
    instrument::setTag(instrument::Utf8Tag::ExpandTabs);
    const size_t vstart = row.arena.size();
    utf8::expandTabsInto(row.arena, visibleRaw, absoluteVisStart);
    instrument::clearTag();
    const std::string_view visible(row.arena.data() + vstart, row.arena.size() - vstart);

    std::pair<int, int> visibleSel[2];
    int visibleSelCount = 0;
    for (int i = 0; i < mergedCount; ++i) {
        auto p = merged[i];
        // Interseccion por bytes antes de convertir a columnas.
        if (useByteFilter && ((exactByteBegin && p.second <= visibleByteBegin) || p.first >= visibleByteEnd))
            continue;
        instrument::setTag(instrument::Utf8Tag::ColumnOfSelection);
        int absoluteSc = layout_.clampedColumnOfByte(p.first);
        int absoluteEc = layout_.clampedColumnOfByte(p.second);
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
        if (useByteFilter && ((exactByteBegin && p.second <= visibleByteBegin) || p.first >= visibleByteEnd))
            continue;
        instrument::setTag(instrument::Utf8Tag::ColumnOfBracket);
        int absoluteSc = layout_.clampedColumnOfByte(p.first);
        int absoluteEc = layout_.clampedColumnOfByte(p.second);
        instrument::clearTag();
        if (absoluteEc <= absoluteVisStart || absoluteSc >= absoluteVisEnd) continue;
        int visibleSc = std::max(absoluteSc, absoluteVisStart) - absoluteVisStart;
        int visibleEc = std::min(absoluteEc, absoluteVisEnd) - absoluteVisStart;
        if (visibleSc < visibleEc)
            visibleBracket[visibleBracketCount++] = {visibleSc, visibleEc};
    }

    synVis_.clear();
    synVis_.reserve(spans.size());
    for (auto& sp : spans) {
        const int sb = static_cast<int>(sp.begin);
        const int se = static_cast<int>(sp.end);
        // Interseccion por bytes: 
        // descarta los spans fuera de la fila antes de convertirlos a columnas. 
        // Con rango visible vacio se conserva el camino por columnas 
        // (un span puede cruzar la ventana por una celda ancha y el resultado no debe cambiar).
        if (useByteFilter && ((exactByteBegin && se <= visibleByteBegin) || sb >= visibleByteEnd))
            continue;
        instrument::setTag(instrument::Utf8Tag::ColumnOfSyntax);
        if (layout_.beyondWindow(sb)) { instrument::clearTag(); continue; }
        int aSc = layout_.clampedColumnOfByte(sb);
        int aEc = layout_.clampedColumnOfByte(se);
        instrument::clearTag();
        if (aEc <= absoluteVisStart || aSc >= absoluteVisEnd) continue;
        int vs = std::max(aSc, absoluteVisStart) - absoluteVisStart;
        int ve2 = std::min(aEc, absoluteVisEnd) - absoluteVisStart;
        if (vs < ve2) synVis_.push_back({vs, ve2, sp.token});
    }

    if (visibleSelCount == 0 && visibleBracketCount == 0 && synVis_.empty()) {
        if (isCurrentLine) {
            instrument::setTag(instrument::Utf8Tag::TruncateFilled);
            std::string truncated = utf8::truncate(visible, textWidth);
            instrument::clearTag();
            instrument::setTag(instrument::Utf8Tag::ColumnOfFilled);
            int cc = chrome::colCount(truncated);
            instrument::clearTag();
            size_t s = row.arena.size();
            row.arena.append(truncated);
            for (int c = cc; c < textWidth; ++c) row.arena += ' ';
            emit.emitAt(s, StyleRole::CurrentLine);
        } else {
            instrument::setTag(instrument::Utf8Tag::RangeFilled);
            std::string_view v = utf8::range(visible, 0, textWidth);
            instrument::clearTag();
            emit.emitPiece(v, StyleRole::Default);
        }
        return row;
    }

    bounds_.clear();
    // Cota superior: los extremos fuera de [0, textWidth] se descartan en
    // addBound, pero reservar de mas evita realocaciones durante el warm-up.
    bounds_.reserve(2 + visibleSelCount * 2 + visibleBracketCount * 2 +
                    synVis_.size() * 2);

    auto addBound = [&](int v) {
        if (v >= 0 && v <= textWidth)
            bounds_.push_back(v);
    };

    addBound(0);
    addBound(textWidth);

    for (int i = 0; i < visibleSelCount; ++i) {
        addBound(visibleSel[i].first);
        addBound(visibleSel[i].second);
    }

    for (int i = 0; i < visibleBracketCount; ++i) {
        addBound(visibleBracket[i].first);
        addBound(visibleBracket[i].second);
    }

    for (const auto& sv : synVis_) {
        addBound(sv.s);
        addBound(sv.e);
    }

    std::sort(bounds_.begin(), bounds_.end());
    bounds_.erase(
        std::unique(bounds_.begin(), bounds_.end()),
        bounds_.end()
    );

    int used = 0;
    const int vn = static_cast<int>(visible.size());
    int cpos = 0, ccol = 0;          // cursor monótono sobre `visible`
    for (size_t i = 0; i + 1 < bounds_.size(); ++i) {
        int segS = bounds_[i];
        int segE = bounds_[i + 1];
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
        while (cpos < vn && ccol < segS) {
            ccol += utf8::cellWidth(visible, cpos, vn);
            cpos += utf8::cellLen(visible, cpos, vn);
        }
        const int sb = cpos;
        const int colBefore = ccol;
        while (cpos < vn && ccol < segE) {
            ccol += utf8::cellWidth(visible, cpos, vn);
            cpos += utf8::cellLen(visible, cpos, vn);
        }
        instrument::clearTag();
        if (cpos == sb) continue;    // cubre seg.empty() y beyondContent
        const std::string_view seg =
            visible.substr(static_cast<size_t>(sb), static_cast<size_t>(cpos - sb));

        if (inSel) {
            emit.emitPiece(seg, StyleRole::Selection);
        } else if (inBracket) {
            emit.emitPiece(seg, StyleRole::BracketMatch);
        } else {
            SyntaxToken tok = SyntaxToken::Keyword;
            bool hasSyn = false;
            int bestLen = 0;
            // Complejidad actual: O(segmentos * synVis_)
            // porque cada segmento recorre todos los spans visibles.
            // bounds_ incluye los extremos de seleccion, brackets y sintaxis, y synVis_ se llena en el orden de `spans`
            // (los highlighter actuales emiten por inicio creciente, aunque ese invariante no se valida aqui).
            for (auto& sv : synVis_) {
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
                emit.emitPiece(seg, syntaxRoleFor(tok));
            } else {
                emit.emitPiece(seg, isCurrentLine ? StyleRole::CurrentLine
                                                 : StyleRole::Default);
            }
        }
        instrument::setTag(instrument::Utf8Tag::ColumnOfFilled);
        used += ccol - colBefore;
        instrument::clearTag();
    }
    instrument::setTag(instrument::Utf8Tag::ColumnOfFilled);
    const int visW = chrome::colCount(visible);
    instrument::clearTag();
    if (used < visW) used = visW;
    if (isCurrentLine && used < textWidth) {
        size_t s = row.arena.size();
        row.arena.append(static_cast<size_t>(textWidth - used), ' ');
        emit.emitAt(s, StyleRole::CurrentLine);
    }
    return row;
}

FrameBuilder::ChromePayload FrameBuilder::buildChrome(
    const std::string& filename, bool modified, const Cursor& cursor,
    int totalLines, const ChromeRequest& chrome) const {
    ChromePayload p;
    p.data = editorChromeData(filename, modified, chrome.estado, chrome.branch,
                              chrome.message, cursor, totalLines);
    p.statusAccent = chrome.accent;
    return p;
}

Frame FrameBuilder::buildFrame(const Document& doc,
    const Cursor& cursor,
    const Viewport& viewport,
    const std::string& filename,
    bool modified,
    const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const softwrap::Index* wrapIndex,
    const GitMarks* gitMarks) const {
    // Adaptador: deriva el layout desde viewport.height/width (comportamiento
    // historico: content + kChromeRows) y delega al cuerpo unico con layout.
    const Layout layout = calculateLayout(viewport.height, viewport.width);
    return buildFrame(doc, cursor, viewport, filename, modified, chrome,
                      selection, searchHighlight, bracketPair, wrapIndex,
                      layout, gitMarks);
}

Frame FrameBuilder::buildFrame(const Document& doc,
    const Cursor& cursor,
    const Viewport& viewport,
    const std::string& filename,
    bool modified,
    const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const softwrap::Index* wrapIndex,
    const Layout& layout,
    const GitMarks* gitMarks) const {
    const int markerCols = kGutterGitMarkerCols;
    // Layout desde dimensiones logicas completas (fuente unica: Editor).
    const EditorGeometry g =
        editorGeometry(doc, layout, wrapIndex, markerCols);

    if (instrument::isEnabled()) {
        instrument::resetFrame();
        instrument::onBuildScreen();
    }
    instrument::ScopedTimer _t_buildScreen(instrument::buildScreenTimer());
    instrument::ScopedTimer _t_body(instrument::buildEditorBodyTimer());
    if (instrument::isEnabled()) instrument::onBuildEditorBody();

    updateSyntaxLanguage(filename);

    std::optional<Normalized> sel =
        selection.has_value() ? normalize(*selection) : std::nullopt;
    std::optional<Normalized> searchSel =
        searchHighlight.has_value() ? normalize(*searchHighlight) : std::nullopt;
    std::optional<Normalized> bracketOpen, bracketClose;
    normalizeBracketPair(bracketPair, bracketOpen, bracketClose);

    const int contentH = g.layout.content.height;
    const int gutterW = g.gutterW;
    const int textWidth = std::max(0, g.layout.content.width - gutterW);

    Frame f;
    f.layout = g.layout;
    f.gutter = g.gutter;
    f.gutterW = gutterW;

    const softwrap::Index* idx = g.wrapIndex;
    bool wrap = g.wrapEnabled;

    if (wrap) {
        // `viewport.top` es la primera LÍNEA LÓGICA visible; `topOffset` es
        // la fila visual dentro de esa línea desde la cual empieza el viewport.
        const int topLine = std::clamp(viewport.top, 0,
                                       std::max(0, doc.lineCount() - 1));
        int base = idx->firstRowOfViewport(topLine, viewport.topOffset);
        if (base < 0) base = 0;

        int maxDocLineNeeded = 0;
        for (int r = 0; r < contentH; ++r) {
            int windowRow = base + r;
            if (windowRow >= idx->rowCount()) break;
            const softwrap::VisualRow& vr = idx->rowAt(windowRow);
            if (vr.docLine >= doc.lineCount()) continue;
            if (vr.docLine > maxDocLineNeeded) maxDocLineNeeded = vr.docLine;
        }
        {
            auto& cache = activeCache();
            int need = maxDocLineNeeded + 1;
            if (need > 0 && !cache.isValidThrough(need))
                const_cast<SyntaxCache&>(cache).ensureValid(doc, need);
        }

        f.contentRows.reserve(static_cast<size_t>(std::max(0, contentH)));
        for (int r = 0; r < contentH; ++r) {
            int windowRow = base + r;
            softwrap::VisualRow vr = idx->rowAt(windowRow);
            f.contentRows.push_back(buildContentRow(doc, cursor, viewport, sel,
                                                    searchSel, bracketOpen,
                                                    bracketClose, vr, g.gutter,
                                                    textWidth, gitMarks));
        }
    } else {
        // Sin wrap: una fila por línea de documento
        f.contentRows.reserve(static_cast<size_t>(std::max(0, contentH)));
        for (int r = 0; r < contentH; ++r) {
            int docLine = viewport.top + r;
            f.contentRows.push_back(buildContentRow(doc, cursor, viewport, sel,
                                                    searchSel, bracketOpen,
                                                    bracketClose, docLine,
                                                    g.gutter, textWidth,
                                                    gitMarks));
        }
    }

    auto payload = buildChrome(filename, modified, cursor,
                               doc.lineCount(), chrome);
    f.chrome = std::move(payload.data);
    f.statusAccent = payload.statusAccent;
    f.cursor.shape = chrome.cursorShape;
    // Prompts con input en el MessageBar: se desactiva el cursor del
    // contenido y se posiciona al final del texto visible del MessageBar.
    if (chrome.cursorInMessageBar) {
        const CellPos mbar = chrome::messageBarCursorCell(g.layout.chrome, chrome.message);
        if (mbar.valid() && chrome.cursorVisibleByMode) {
            f.cursor.visible = true;
            f.cursor.cell = mbar;
        } else {
            f.cursor.visible = false;
            f.cursor.cell = CellPos{};
        }
        return f;
    }
    // Contrato visual explicito: visible solo si el modo lo permite Y el
    // cursor logico esta dentro del viewport. Cuando la rueda mueve el
    // viewport con suppressScrollToCursor_ (cursor off-screen), visible=false
    // y cell queda invalida a proposito para que ningun backend la pinte.
    // La politica por modo ya viene resuelta en chrome.cursorVisibleByMode;
    // el DTO solo lleva el resultado (AND con el viewport).
    CellPos pos;
    const bool inViewport = editorCursorPos(doc, cursor, viewport, g, pos);
    const bool visible = chrome.cursorVisibleByMode && inViewport;
    f.cursor.visible = visible;
    if (visible)
        f.cursor.cell = pos;  // ya 0-based, sin restar
    else
        f.cursor.cell = CellPos{};  // invalida: no usar (ver FrameCursor)
    return f;
}
