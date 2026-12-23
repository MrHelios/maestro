// Tests de integración mouse + chrome anclado (Editor real).
// Todos los tests llevan el prefijo `chrome_anchored_` para poder filtrarlos.
// Prefijo: chrome_anchored_*

#include <string>
#include <vector>
#include <algorithm>

#include "test_framework.h"
#define private public
#include "app/Editor.h"
#undef private

#include "platform/InputEvent.h"
#include "platform/CellPos.h"
#include "platform/gui/GuiSdlMapper.h"
#include "rendering/gui/GuiChromePixels.h"

namespace {

using guichrome::BottomChromeGeometry;
using guichrome::calculateBottomChromeGeometry;

constexpr int kCw   = 10;
constexpr int kCh   = 19;
constexpr int kCols = 80;
constexpr int kH    = 428;  // 428 % 19 = 10 -> residuo de 10px, chrome anclado

// Editor con N líneas y viewport de 20x80 (deja espacio para chrome + residuo)
void setupEditor(Editor& ed, int nLines, int top, int cursorLine) {
    std::vector<std::string> lines;
    for (int i = 0; i < nLines; ++i) lines.push_back("linea " + std::to_string(i));
    ed.active().document.restore(lines);
    ed.active().viewport.height = 20;
    ed.active().viewport.width = 80;
    ed.active().viewport.top = top;
    ed.active().cursor.line = cursorLine;
    ed.active().cursor.col = 5;
    ed.resize(22, 80);
}

InputEvent mouse(InputEventType type, CellPos cell) {
    InputEvent e;
    e.type = type;
    e.cell = cell;
    return e;
}

// Layout típico: contenido + 2 filas de chrome
Layout makeLayout(int contentH, int chromeH = 2) {
    Layout lo;
    lo.content = {0, 0, kCols, contentH};
    lo.chrome = {0, contentH, kCols, chromeH};
    return lo;
}

// Replica de los tres caminos de GuiRunLoop::mouseCell():
// contenido normal, espacio residual y chrome anclado.
// la fila de chrome usa layout.chrome.row (no layout.content.height).
CellPos anchoredMouseCell(int px, int py, const Layout& lo, const BottomChromeGeometry& geom, bool gapAsBottom) {
    const int rows = kH / kCh;
    if (!geom.anchored) 
        return guiCellFromPixelsBounded(px, py, kCw, kCh, kCols, rows);

    const int col = std::clamp(px / kCw, 0, kCols - 1);
    if (py < geom.contentBottom)
        return CellPos{col, py / kCh};                      // contenido normal

    // espacio residual
    if (py < geom.chromeTop)
        return gapAsBottom ? CellPos{col, lo.content.height} : CellPos{};

    const int chromeRow = (py - geom.chromeTop) / kCh;      // chrome anclado
    return CellPos{col, lo.chrome.row + chromeRow};
}

} // namespace

// Press en StatusBar 
// (fila lógica = content.height): es un no-op, no modifica ningún estado del editor.
TEST(chrome_anchored_e2e_press_statusbar_is_noop) {
    Editor ed;
    setupEditor(ed, 25, 0, 10);

    const int cursorLineBefore = ed.active().cursor.line;
    const int cursorColBefore = ed.active().cursor.col;

    ed.handleEvent(mouse(InputEventType::MousePress, CellPos{10, 20}));
    CHECK(!ed.mouseGestureActive_);
    CHECK(!ed.mouseDragStarted_);
    CHECK_EQ(ed.active().cursor.line, cursorLineBefore);
    CHECK_EQ(ed.active().cursor.col, cursorColBefore);
}

// Press en MessageBar (fila lógica = content.height + 1): 
// es un no-op, no modifica ningún estado del editor.
TEST(chrome_anchored_e2e_press_messagebar_is_noop) {
    Editor ed;
    setupEditor(ed, 25, 0, 10);

    const int cursorLineBefore = ed.active().cursor.line;
    const int cursorColBefore = ed.active().cursor.col;

    ed.handleEvent(mouse(InputEventType::MousePress, CellPos{15, 21}));
    CHECK(!ed.mouseGestureActive_);
    CHECK(!ed.mouseDragStarted_);
    CHECK_EQ(ed.active().cursor.line, cursorLineBefore);
    CHECK_EQ(ed.active().cursor.col, cursorColBefore);
}

// Arrastre hacia el espacio residual (gapAsBottom -> fila content.height)
// mantiene el autoscroll hacia abajo
TEST(chrome_anchored_e2e_drag_into_gap_continues_autoscroll_down) {
    Editor ed;
    setupEditor(ed, 30, 5, 15);

    ed.handleEvent(mouse(InputEventType::MousePress, CellPos{10, 10}));
    ed.handleEvent(mouse(InputEventType::MouseDrag, CellPos{10, 20}));
    CHECK(ed.mouseAutoscrollActive());
    CHECK(ed.mouseAutoscrollDirection_ == Editor::MouseAutoscrollDirection::Down);
}

// Release en espacio residual (CellPos{} inválido)
// cierra el gesto sin dejar estado inconsistente y conserva la selección
TEST(chrome_anchored_e2e_release_in_gap_ends_gesture_cleanly) {
    Editor ed;
    setupEditor(ed, 25, 0, 10);

    ed.handleEvent(mouse(InputEventType::MousePress, CellPos{10, 5}));
    ed.handleEvent(mouse(InputEventType::MouseDrag, CellPos{12, 8}));
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::Seleccion));

    ed.handleEvent(mouse(InputEventType::MouseRelease, CellPos{}));
    CHECK(!ed.mouseGestureActive_);
    CHECK(!ed.mouseAutoscrollActive());
    CHECK(ed.hasSelection());
}

// --------------
// MOUSE
// --------------

// Tests de mouse con chrome anclado (gapAsBottom).
// Todos los tests llevan el prefijo `chrome_anchored_` para poder filtrarlos.

// Clic en el centro del StatusBar -> fila lógica = layout.chrome.row
TEST(chrome_anchored_mouse_click_statusbar_center) {
    const Layout lo = makeLayout(20);
    const BottomChromeGeometry geom = calculateBottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);
    CHECK(geom.anchored);

    const CellPos cell = anchoredMouseCell(40 * kCw, geom.statusTop + kCh / 2, lo, geom, false);
    CHECK(cell.valid());
    CHECK_EQ(cell.row, lo.chrome.row);
    CHECK_EQ(cell.col, 40);
}

// Clic en el centro del MessageBar -> fila lógica = layout.chrome.row + 1
TEST(chrome_anchored_mouse_click_messagebar_center) {
    const Layout lo = makeLayout(20);
    const BottomChromeGeometry geom = calculateBottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);
    CHECK(geom.anchored);

    const CellPos cell = anchoredMouseCell(40 * kCw, geom.messageTop + kCh / 2, lo, geom, false);
    CHECK(cell.valid());
    CHECK_EQ(cell.row, lo.chrome.row + 1);
    CHECK_EQ(cell.col, 40);
}

// Clic en el espacio residual -> CellPos{} inválido (no es chrome)
TEST(chrome_anchored_mouse_click_gap_residual_invalid) {
    const Layout lo = makeLayout(20);
    const BottomChromeGeometry geom = calculateBottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);
    CHECK(geom.anchored);
    CHECK(geom.gapPx > 0);

    const CellPos cell = anchoredMouseCell(40 * kCw, geom.gapTop + geom.gapPx / 2, lo, geom, false);
    CHECK(!cell.valid());
}

// Arrastre dentro del espacio residual -> gapAsBottom devuelve la fila
// inmediatamente debajo del contenido (permite autoscroll)
TEST(chrome_anchored_mouse_drag_gap_as_bottom_autoscroll) {
    const Layout lo = makeLayout(20);
    const BottomChromeGeometry geom = calculateBottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);
    CHECK(geom.anchored);
    CHECK(geom.gapPx > 0);

    const CellPos cell = anchoredMouseCell(40 * kCw, geom.gapTop + geom.gapPx / 2, lo, geom, true);
    CHECK(cell.valid());
    CHECK_EQ(cell.row, lo.content.height);
    CHECK_EQ(cell.col, 40);
}

// Soltar en el espacio residual -> release usa gapAsBottom=false -> inválido
TEST(chrome_anchored_mouse_release_gap_invalid) {
    const Layout lo = makeLayout(20);
    const BottomChromeGeometry geom = calculateBottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);
    CHECK(geom.anchored);
    CHECK(geom.gapPx > 0);

    const CellPos cell = anchoredMouseCell(40 * kCw, geom.gapTop + geom.gapPx / 2, lo, geom, false);
    CHECK(!cell.valid());
}

// Si chrome.row difiere de content.height, la fila sale de layout.chrome.row
TEST(chrome_anchored_mouse_chrome_row_uses_layout_chrome_row) {
    Layout lo = makeLayout(20);
    lo.chrome.row = 22;         // hipotético: chrome desacoplado de content.height
    const BottomChromeGeometry geom = calculateBottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);
    CHECK(geom.anchored);

    const CellPos cell = anchoredMouseCell(40 * kCw, geom.statusTop + kCh / 2, lo, geom, false);
    CHECK(cell.valid());
    CHECK_EQ(cell.row, 22);
}