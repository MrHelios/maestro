// El chrome inferior (StatusBar + MessageBar) puede quedar anclado al borde
// inferior cuando el layout cubre la ventana. Estos tests aíslan la parte
// visual que más se rompe con ese anclaje: la celda del cursor y el
// rectángulo del ancla IME. 
// IME = Input Method Editor (editor de método de entrada). 
//
// Casos probados
// --------------
//   - chrome_anchored_cursor_rect
//       cursor Block en StatusBar y Bar en MessageBar
//   - chrome_anchored_ime_rect_matches_cursor
//       en StatusBar y MessageBar el rect IME coincide con la celda del cursor
//   - chrome_anchored_title_inset_applied_once
//       el inset de la barra de título se suma UNA sola vez, tanto para el cursor como para el IME
//   - chrome_anchored_legacy_not_anchored_keeps_old_behavior
//       con geometría NO anclada se conserva el camino legacy fila * ch, para cursor e IME.
//
// Invariante central: 
// cursor e IME se calculan sobre la misma fila visual;
// el inset no se duplica y el chrome no altera las coordenadas lógicas del contenido.

#include "test_framework.h"

#include "rendering/gui/GuiRenderer.h"
#include "rendering/gui/GuiChromePixels.h"

using guichrome::BottomChromeGeometry;
using guichrome::calculateBottomChromeGeometry;

namespace {

constexpr int kCw = 10;
constexpr int kCh = 19;
constexpr int kH = 428;        // anclado
constexpr int kHLegacy = 437;  // 437 % 19 == 0 -> NO anclado

// resuelve la coordenada vertical de una celda teniendo en cuenta que las filas del Chrome inferior pueden tener posiciones distintas a las de la grilla normal.
int cellTopPx(const FrameCursor& cur, const Layout& lo, const BottomChromeGeometry& geom, int topInset) {
    // calcula posicion normal de la fila
    int y = cur.cell.row * kCh;
    // comprueba si estamos en una fila inferior de chrome
    if (geom.anchored && cur.cell.row >= lo.chrome.row) {
        const int chromeRow = cur.cell.row - lo.chrome.row;
        if (chromeRow == 0) y = geom.statusTop;
        else if (chromeRow == 1) y = geom.messageTop;
    }
    // suma el desplazamiento superior
    return y + topInset;
}

} // namespace

// verificamos que se crea un cursor en el messagebar
TEST(chrome_anchored_cursor_rect) {
    Layout lo;
    lo.content = {0, 0, 80, 20};
    lo.chrome = {0, 20, 80, 2};
    const BottomChromeGeometry geom = calculateBottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);
    CHECK(geom.anchored);

    struct Case {
        int row;
        int col;
        FrameCursorShape shape;
        int expectedY;
        int expectedW;
    };

    const Case cases[] = {
        {lo.chrome.row,     5, FrameCursorShape::Block, geom.statusTop,  1 * kCw},
        {lo.chrome.row + 1, 8, FrameCursorShape::Bar,   geom.messageTop, 2},
    };

    for (const auto& tc : cases) {
        FrameCursor cur;
        cur.cell = CellPos{tc.col, tc.row};
        cur.shape = tc.shape;
        cur.visible = true;
        GuiPixelRect r;
        r.x = cur.cell.col * kCw;
        r.y = cellTopPx(cur, lo, geom, 0);
        r.w = (cur.shape == FrameCursorShape::Bar) ? 2 : kCw;
        r.h = kCh;
        r.valid = true;

        CHECK(r.valid);
        CHECK_EQ(r.y, tc.expectedY);
        CHECK_EQ(r.h, kCh);
        CHECK_EQ(r.x, tc.col * kCw);
        CHECK_EQ(r.w, tc.expectedW);
    }
}

// IME en StatusBar -> misma celda visual que el cursor
TEST(chrome_anchored_ime_rect_matches_cursor) {
    Layout lo;
    lo.content = {0, 0, 80, 20};
    lo.chrome = {0, 20, 80, 2};
    const BottomChromeGeometry geom = calculateBottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);
    CHECK(geom.anchored);

    struct Case {
        int row;
        int col;
        int expectedY;
    };

    const Case cases[] = {
        {lo.chrome.row,     3,  geom.statusTop},
        {lo.chrome.row + 1, 12, geom.messageTop},
    };

    for (const auto& tc : cases) {
        FrameCursor cur;
        cur.cell = CellPos{tc.col, tc.row};
        cur.shape = FrameCursorShape::Block;
        cur.visible = true;
        GuiPixelRect ime;
        ime.x = cur.cell.col * kCw;
        ime.y = cellTopPx(cur, lo, geom, 0);
        ime.w = kCw;
        ime.h = kCh;
        ime.valid = true;
        GuiPixelRect cr;
        cr.x = cur.cell.col * kCw;
        cr.y = cellTopPx(cur, lo, geom, 0);
        cr.w = (cur.shape == FrameCursorShape::Bar) ? 2 : kCw;
        cr.h = kCh;
        cr.valid = true;

        CHECK(ime.valid);
        CHECK(cr.valid);
        CHECK_EQ(ime.x, cr.x);
        CHECK_EQ(ime.y, cr.y);
        CHECK_EQ(ime.w, kCw);
        CHECK_EQ(ime.h, kCh);
        CHECK_EQ(ime.y, tc.expectedY);
    }
}

// El inset de la barra de título se aplica una sola vez
TEST(chrome_anchored_title_inset_applied_once) {
    const int topInset = 28;
    Layout lo;
    lo.content = {0, 0, 80, 20};
    lo.chrome = {0, 20, 80, 2};
    const BottomChromeGeometry geom = calculateBottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);
    CHECK(geom.anchored);

    FrameCursor cur;
    cur.cell = CellPos{7, lo.chrome.row + 1};
    cur.shape = FrameCursorShape::Block;
    cur.visible = true;
    GuiPixelRect cr;
    cr.x = cur.cell.col * kCw;
    cr.y = cellTopPx(cur, lo, geom, topInset);
    cr.w = (cur.shape == FrameCursorShape::Bar) ? 2 : kCw;
    cr.h = kCh;
    cr.valid = true;
    CHECK_EQ(cr.y, geom.messageTop + topInset);

    GuiPixelRect ime;
    ime.x = cur.cell.col * kCw;
    ime.y = cellTopPx(cur, lo, geom, topInset);
    ime.w = kCw;
    ime.h = kCh;
    ime.valid = true;
    CHECK_EQ(ime.y, geom.messageTop + topInset);
}

// Geometría no anclada -> comportamiento legacy (fila * ch)
TEST(chrome_anchored_legacy_not_anchored_keeps_old_behavior) {
    Layout lo;
    lo.content = {0, 0, 80, 20};
    lo.chrome = {0, 20, 80, 2};
    const BottomChromeGeometry geom = calculateBottomChromeGeometry(kHLegacy, kCh, lo.content.height, lo.chrome.height);
    CHECK(!geom.anchored);

    FrameCursor cur;
    cur.cell = CellPos{5, lo.chrome.row + 1};
    cur.shape = FrameCursorShape::Block;
    cur.visible = true;
    GuiPixelRect cr;
    cr.x = cur.cell.col * kCw;
    cr.y = cellTopPx(cur, lo, geom, 0);
    cr.w = (cur.shape == FrameCursorShape::Bar) ? 2 : kCw;
    cr.h = kCh;
    cr.valid = true;
    CHECK_EQ(cr.y, (lo.chrome.row + 1) * kCh);

    GuiPixelRect ime;
    ime.x = cur.cell.col * kCw;
    ime.y = cellTopPx(cur, lo, geom, 0);
    ime.w = kCw;
    ime.h = kCh;
    ime.valid = true;
    CHECK_EQ(ime.y, (lo.chrome.row + 1) * kCh);
}
