#include <algorithm>

#include "base/utf8.h"
#include "diagnostics/Instrument.h"
#include "rendering/tty/TtyRenderer.h"
#include "rendering/ListLines.h"
#include "rendering/RenderUtil.h"

namespace {

// Helpers de filas para las pantallas de listas. Movidos tal cual del viejo
// Renderer sin cambios de bytes.
using namespace chrome;

void renderFilledRow(std::string& out, std::string_view text, int width,
                     const std::string& bgStyle, const std::string& reset) {
    instrument::ScopedTimer _t(instrument::renderFilledRowTimer());
    if (instrument::isEnabled()) instrument::onRenderFilledRow();
    if (bgStyle.empty()) {
        instrument::setTag(instrument::Utf8Tag::RangeFilled);
        std::string_view visible = utf8::range(text, 0, width);
        instrument::clearTag();
        out.append(visible.data(), visible.size());
        return;
    }
    instrument::setTag(instrument::Utf8Tag::TruncateFilled);
    std::string truncated = utf8::truncate(text, width);
    instrument::clearTag();
    out += bgStyle;
    out += truncated;
    instrument::setTag(instrument::Utf8Tag::ColumnOfFilled);
    int cc = colCount(truncated);
    instrument::clearTag();
    for (int c = cc; c < width; ++c) out += ' ';
    out += reset;
}

void renderEmptyMarkerRow(std::string& out, const TtyTheme& T, int width) {
    if (width <= 0) return;
    if (width <= 2) {
        out += utf8::truncate("  ", width);
        return;
    }
    out += "  ";
    out += T.marker;
    out += "~";
    out += T.reset;
}

} // namespace

TtyRenderer::TtyRenderer() : diff_(renderer_.frameBuilder(), encoder_) {}

void TtyRenderer::setTheme(const TtyTheme& t) {
    provider_.setTheme(t);
    encoder_.setTheme(t);
    diff_.invalidateCache();
}

void TtyRenderer::toggleTheme() {
    provider_.toggle();
    encoder_.setTheme(provider_.theme());
    diff_.invalidateCache();
}

std::string TtyRenderer::buildScreen(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const GitMarks* gitMarks) {
    Frame f = renderer_.frameBuilder().buildFrame(
        doc, cursor, viewport, filename, modified, chrome, selection,
        searchHighlight, bracketPair, wrapIndex_, gitMarks);
    std::string out;
    encoder_.appendFrame(out, f);
    return out;
}

void TtyRenderer::renderScreen(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    Sink& sink,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair) {
    std::string buffer = buildScreen(doc, cursor, viewport, filename, modified,
                                      chrome, selection,
                                      searchHighlight, bracketPair);
    sink.writeStdout(buffer);
}

void TtyRenderer::renderScreenDiff(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    Sink& sink,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair) {
    const std::string out =
        buildDiffFrame(doc, cursor, viewport, filename, modified, chrome,
                        selection, searchHighlight, bracketPair);
    if (!sink.writeStdout(out)) diff_.invalidateCache();
}

void TtyRenderer::renderScreenDiff(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    Sink& sink, const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair, const Layout& layout,
    const GitMarks* gitMarks) {
    // Layout ya resuelto (fuente unica: Editor -> computeLayout): se propaga
    // hasta FrameBuilder sin reconstruirlo desde viewport.height +
    // kChromeRows, preservando la geometria de chrome.
    Viewport v = viewport;
    v.height = layout.content.height;
    v.width = layout.content.width;
    const std::string out =
        buildDiffFrame(doc, cursor, v, filename, modified, chrome,
                        selection, searchHighlight, bracketPair, layout,
                        gitMarks);
    if (!sink.writeStdout(out)) diff_.invalidateCache();
}

void TtyRenderer::renderScreenDiff(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    Sink& sink, const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair, const Layout& layout) {
    renderScreenDiff(doc, cursor, viewport, filename, modified, chrome, sink,
                     selection, searchHighlight, bracketPair, layout, nullptr);
}

std::string TtyRenderer::buildDiffFrame(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const GitMarks* gitMarks) {
    return diff_.buildDiffFrame(doc, cursor, viewport, filename, modified, chrome,
                                 selection, searchHighlight, bracketPair, wrapIndex_,
                                 gitMarks);
}

std::string TtyRenderer::buildDiffFrame(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const Layout& layout, const GitMarks* gitMarks) {
    return diff_.buildDiffFrame(doc, cursor, viewport, filename, modified, chrome,
                                 selection, searchHighlight, bracketPair, wrapIndex_,
                                 layout, gitMarks);
}

void TtyRenderer::renderEditorContent(
    std::string& out, const Document& doc, const Cursor& cursor,
    const Viewport& viewport, const std::optional<Normalized>& sel,
    const Rect& area, int gutterW) const {
    instrument::ScopedTimer _t(instrument::renderEditorContentTimer());
    if (instrument::isEnabled()) instrument::onRenderEditorContent();
    int textWidth = std::max(0, area.width - gutterW);

    const FrameBuilder& fb = renderer_.frameBuilder();
    bool wrap = fb.isWrapEnabled(wrapIndex_);

    if (wrap) {
        const softwrap::Index& idx = fb.wrapIndex(wrapIndex_);
        const int topLine = std::clamp(viewport.top, 0,
                                       std::max(0, doc.lineCount() - 1));
        int base = idx.firstRowOfViewport(topLine, viewport.topOffset);
        if (base < 0) base = 0;

        for (int row = 0; row < area.height; ++row) {
            int windowRow = base + row;
            softwrap::VisualRow vr = idx.rowAt(windowRow);
            encoder_.appendRow(out, fb.buildContentRow(
                doc, cursor, viewport, sel, std::nullopt, std::nullopt,
                std::nullopt, vr, gutterW, textWidth));
            out += "\r\n";
        }
    } else {
        for (int row = 0; row < area.height; ++row) {
            int docLine = viewport.top + row;
            encoder_.appendRow(out, fb.buildContentRow(
                doc, cursor, viewport, sel, std::nullopt, std::nullopt,
                std::nullopt, docLine, gutterW, textWidth));
            out += "\r\n";
        }
    }
}

void TtyRenderer::renderChrome(std::string& out, const Rect& area,
                                 const ChromeData& data,
                                 StyleRole accent) const {
    // Sin string intermedio: el encoder agrega directo sobre `out`
    // (el viejo `out += encodeChrome(...)` asignaba y copiaba por frame).
    encoder_.appendChrome(out, area, data, accent);
}

std::string TtyRenderer::buildListScreen(
    const std::vector<std::string>& names, int selected, int scroll, int width,
    int height, const std::string& listName, const char* estado,
    StyleRole accent, const MessageBarData& message,
    const std::string& listPath) {
    std::string out;
    encoder_.beginFrame(out);

    Layout layout = renderer_.frameBuilder().calculateLayout(height, width);

    // Normaliza el scroll una sola vez antes de pasarlo al renderizado.
    const int total = static_cast<int>(names.size());
    const int visible = std::max(0, height);
    const int maxScroll = std::max(0, total - visible);
    const int top = std::clamp(scroll, 0, maxScroll);

    renderBufferListContent(out, names, selected, top, layout.content);

    ChromeData data;
    data.statusBar.name = listName;
    data.statusBar.path = listPath;
    data.statusBar.estado = estado;
    data.statusBar.right = std::to_string(std::min(selected + 1, total)) + "/" +
                 std::to_string(total);
    data.message = message;
    renderChrome(out, layout.chrome, data, accent);

    // El cursor solo se coloca cuando la seleccion esta dentro del viewport
    // visible. Si el indice esta fuera (por scrollbar arrastrado), no se
    // muestra cursor, igual que en el renderer GUI.
    int rows = std::min(total - top, visible);
    if (rows > 0) {
        const int selectedRow = selected - top;
        if (selectedRow >= 0 && selectedRow < rows) {
            encoder_.moveCursorToRaw(out, selectedRow + 1, 1);
        }
    }

    encoder_.endFrame(out);
    return out;
}

std::string TtyRenderer::buildBufferListScreen(
    const std::vector<std::string>& names, int selected, int scroll, int width,
    int height) {
    // El selector de buffers no tiene MessageBar: message vacío (comportamiento
    // histórico; sus avisos se ven al salir del modo).
    return buildListScreen(names, selected, scroll, width, height, "Buffers",
                           "SELECCIONAR", StyleRole::AccentBuffers,
                           MessageBarData{});
}

std::string TtyRenderer::buildGitStatusListScreen(
    const std::vector<std::string>& names, int selected, int scroll,
    const std::string& root, const MessageBarData& message, int width,
    int height) {
    // El chrome muestra la raíz del repo componentida igual que el FileBrowser
    // muestra el directorio navegado: nombre = último componente (siempre completo),
    // ruta = padre con lo que sobra del ancho (ChromeLayout).
    // Sin raíz no hay nada que colapsar.
    const auto split = chrome::splitStatusPath(root);
    return buildListScreen(names, selected, scroll, width, height, split.first,
                           "GIT STATUS", StyleRole::AccentBuffers, message,
                           split.second);
}

void TtyRenderer::renderBufferListContent(
    std::string& out, const std::vector<std::string>& names, int selected,
    int scroll, const Rect& area) {
    const TtyTheme& T = encoder_.theme();
    // Normaliza scroll para evitar offsets negativos en absRow, que haria
    // que ninguna fila coincidiera con el indice seleccionado.
    int top = scroll;
    if (top < 0) top = 0;
    const std::vector<ListLine> lines =
        buildBufferListLines(names, area.height, top);
    for (size_t r = 0; r < lines.size(); ++r) {
        encoder_.appendClearLine(out);
        if (lines[r].filler) {
            renderEmptyMarkerRow(out, T, area.width);
        } else {
            const int absRow = top + static_cast<int>(r);
            const bool isSelected = (absRow == selected);
            renderFilledRow(out, lines[r].text, area.width,
                            isSelected ? T.listSelected : "", T.reset);
        }
        out += "\r\n";
    }
}

void TtyRenderer::renderBufferList(const std::vector<std::string>& names,
                                   int selected, int scroll, int width,
                                   int height, Sink& sink) {
    std::string buffer = buildBufferListScreen(names, selected, scroll, width,
                                               height);
    sink.writeStdout(buffer);
}

void TtyRenderer::renderGitStatusList(const std::vector<std::string>& names,
                                      int selected, int scroll,
                                      const std::string& root,
                                      const MessageBarData& message, int width,
                                      int height, Sink& sink) {
    std::string buffer = buildGitStatusListScreen(names, selected, scroll, root,
                                                  message, width, height);
    sink.writeStdout(buffer);
}

std::string TtyRenderer::buildFileListFrame(
    const std::vector<FileListItem>& items, int selected, int scroll,
    const std::string& path, const MessageBarData& message, int width, int height,
    const char* estado, StyleRole accent, bool cursorInMessageBar) {
    std::string out;
    encoder_.beginFrame(out);

    Layout layout = renderer_.frameBuilder().calculateLayout(height, width);
    renderFileListContent(out, items, selected, scroll, layout.content);

    ChromeData data;
    // El directorio navegado se compone igual que en el editor:
    // nombre = último componente (siempre completo), ruta = padre con lo que sobra
    // del ancho (ChromeLayout la trunca desde el frente si excede). Antes la
    // ruta entera iba al slot del nombre y se truncaba desde el FINAL a un
    // tope fijo, perdiendo el componente más profundo.
    const auto split = chrome::splitStatusPath(path);
    data.statusBar.name = split.first;
    data.statusBar.path = split.second;
    data.statusBar.estado = estado;
    const int total = static_cast<int>(items.size());
    data.statusBar.right = total == 0 ? "0/0"
                            : std::to_string(selected - scroll + 1) + "/" +
                                  std::to_string(total);
    data.message = message;
    renderChrome(out, layout.chrome, data, accent);

    if (cursorInMessageBar) {
        // Input del nombre en el MessageBar: cursor parpadeante al final del
        // texto visible (nunca en la lista).
        const CellPos mbar = chrome::messageBarCursorCell(layout.chrome, message);
        if (mbar.valid()) {
            encoder_.moveCursorTo(out, mbar);
            encoder_.setCursorStyle(out, FrameCursorShape::Bar);
        }
    } else {
        int rows = std::min(static_cast<int>(items.size()) - scroll, height);
        if (rows > 0) {
            int cursorRow = selected - scroll + 1;
            encoder_.moveCursorToRaw(out, cursorRow, 1);
        }
    }

    encoder_.endFrame(out);
    return out;
}

std::string TtyRenderer::buildFileListScreen(
    const std::vector<FileListItem>& items, int selected, int scroll,
    const std::string& path, const MessageBarData& message, int width, int height) {
    return buildFileListFrame(items, selected, scroll, path, message, width,
                              height, "ABRIR ARCHIVO", StyleRole::AccentAbrir);
}

void TtyRenderer::renderFileListContent(
    std::string& out, const std::vector<FileListItem>& items, int selected,
    int scroll, const Rect& area) {
    const TtyTheme& T = encoder_.theme();
    // Idem buffer: composición compartida, ANSI solo acá.
    const std::vector<ListLine> lines =
        buildFileListLines(items, scroll, area.height);
    for (size_t r = 0; r < lines.size(); ++r) {
        encoder_.appendClearLine(out);
        if (lines[r].filler) {
            renderEmptyMarkerRow(out, T, area.width);
        } else {
            const bool isSelected =
                (scroll + static_cast<int>(r) == selected);
            renderFilledRow(out, lines[r].text, area.width,
                            isSelected ? T.listSelected : "", T.reset);
        }
        out += "\r\n";
    }
}

void TtyRenderer::renderFileList(const std::vector<FileListItem>& items,
                                 int selected, int scroll,
                                 const std::string& path,
                                 const MessageBarData& message, int width, int height,
                                 Sink& sink) {
    std::string buffer =
        buildFileListScreen(items, selected, scroll, path, message, width, height);
    sink.writeStdout(buffer);
}

std::string TtyRenderer::buildSaveAsFileListScreen(
    const std::vector<FileListItem>& items, int selected, int scroll,
    const std::string& path, const MessageBarData& message, int width, int height) {
    // El input del nombre llega ya compuesto en `message` (lo arma el
    // Editor en el MessageBar, debajo del StatusBar). Solo cambian
    // etiqueta y accent respecto de abrir, más el cursor al MessageBar.
    return buildFileListFrame(items, selected, scroll, path, message, width,
                              height, "GUARDAR COMO", StyleRole::AccentGuardar,
                              /*cursorInMessageBar=*/true);
}

void TtyRenderer::renderSaveAsFileList(const std::vector<FileListItem>& items,
                                       int selected, int scroll,
                                       const std::string& path,
                                       const MessageBarData& message, int width, int height,
                                       Sink& sink) {
    std::string buffer =
        buildSaveAsFileListScreen(items, selected, scroll, path, message, width, height);
    sink.writeStdout(buffer);
}
