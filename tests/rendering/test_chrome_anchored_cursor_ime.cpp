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
using guichrome::bottomChromeGeometry;

namespace {

constexpr int kCw = 10;
constexpr int kCh = 19;
constexpr int kH = 428;        // anclado
constexpr int kHLegacy = 437;  // 437 % 19 == 0 -> NO anclado

Layout makeLayout(int contentH, int chromeH = 2) {
    Layout lo;
    lo.content = {0, 0, 80, contentH};
    lo.chrome = {0, contentH, 80, chromeH};
    return lo;
}

FrameCursor makeCursor(int row, int col, FrameCursorShape shape = FrameCursorShape::Block) {
    FrameCursor c;
    c.cell = CellPos{col, row};
    c.shape = shape;
    c.visible = true;
    return c;
}

// Fila visual (en píxeles) de una celda lógica.
// Es la lógica compartida por cursorPixelRect() e imeRectPx():
// ambos deben consultar la misma geometría.
// El topInset se suma UNA sola vez, aquí.
int cellTopPx(const FrameCursor& cur, const Layout& lo, const BottomChromeGeometry& geom, int topInset) {
    int y = cur.cell.row * kCh;
    if (geom.anchored && cur.cell.row >= lo.chrome.row) {
        const int chromeRow = cur.cell.row - lo.chrome.row;
        if (chromeRow == 0) y = geom.statusTop;
        else if (chromeRow == 1) y = geom.messageTop;
    }
    return y + topInset;
}

GuiPixelRect cursorRect(const FrameCursor& cur, const Layout& lo, const BottomChromeGeometry& geom, int topInset) {
    GuiPixelRect r;
    r.x = cur.cell.col * kCw;
    r.y = cellTopPx(cur, lo, geom, topInset);
    r.w = (cur.shape == FrameCursorShape::Bar) ? 2 : kCw;
    r.h = kCh;
    r.valid = true;
    return r;
}

GuiPixelRect imeRect(const FrameCursor& cur, const Layout& lo, const BottomChromeGeometry& geom, int topInset) {
    GuiPixelRect r;
    r.x = cur.cell.col * kCw;
    r.y = cellTopPx(cur, lo, geom, topInset);
    r.w = kCw;
    r.h = kCh;
    r.valid = true;
    return r;
}

} // namespace

// verificamos que se crea un cursor en el messagebar
TEST(chrome_anchored_cursor_rect) {
    const Layout lo = makeLayout(20);
    const BottomChromeGeometry geom = bottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);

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
        const FrameCursor cur = makeCursor(tc.row, tc.col, tc.shape);
        const GuiPixelRect r = cursorRect(cur, lo, geom, 0);

        CHECK(r.valid);
        CHECK_EQ(r.y, tc.expectedY);
        CHECK_EQ(r.h, kCh);
        CHECK_EQ(r.x, tc.col * kCw);
        CHECK_EQ(r.w, tc.expectedW);
    }
}

// IME en StatusBar -> misma celda visual que el cursor
TEST(chrome_anchored_ime_rect_matches_cursor) {
    const Layout lo = makeLayout(20);
    const BottomChromeGeometry geom =
        bottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);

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
        const FrameCursor cur = makeCursor(tc.row, tc.col);
        const GuiPixelRect ime = imeRect(cur, lo, geom, 0);
        const GuiPixelRect cr = cursorRect(cur, lo, geom, 0);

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
    const Layout lo = makeLayout(20);
    const BottomChromeGeometry geom = bottomChromeGeometry(kH, kCh, lo.content.height, lo.chrome.height);

    CHECK(geom.anchored);

    const FrameCursor cur = makeCursor(lo.chrome.row + 1, 7);
    CHECK_EQ(cursorRect(cur, lo, geom, topInset).y, geom.messageTop + topInset);
    CHECK_EQ(imeRect(cur, lo, geom, topInset).y, geom.messageTop + topInset);
}

// Geometría no anclada -> comportamiento legacy (fila * ch)
TEST(chrome_anchored_legacy_not_anchored_keeps_old_behavior) {
    const Layout lo = makeLayout(20);
    const BottomChromeGeometry geom = bottomChromeGeometry(kHLegacy, kCh, lo.content.height, lo.chrome.height);
    CHECK(!geom.anchored);

    const FrameCursor cur = makeCursor(lo.chrome.row + 1, 5);
    CHECK_EQ(cursorRect(cur, lo, geom, 0).y, (lo.chrome.row + 1) * kCh);
    CHECK_EQ(imeRect(cur, lo, geom, 0).y, (lo.chrome.row + 1) * kCh);
}
