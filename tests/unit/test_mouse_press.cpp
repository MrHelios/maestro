#include <chrono>

#include "test_framework.h"

#include "app/Editor.h"
#include "document/Document.h"
#include "layout/Layout.h"
#include "layout/ScreenToCursor.h"
#include "layout/Viewport.h"
#include "platform/CellPos.h"
#include "platform/InputEvent.h"
#include "platform/MouseEvent.h"
#include "platform/tty/Terminal.h"

// --- Parser SGR ---
// Select Graphic Rendition

TEST(mouse_sgr_right_press_basic) {
    InputEvent e;
    Terminal::parseMouseSgr("[<2;20;8M", e);

    CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MousePress));
    CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Right));
    CHECK_EQ(e.cell.col, 19);
    CHECK_EQ(e.cell.row, 7);
}

TEST(mouse_sgr_left_press_basic) {
    InputEvent e;
    Terminal::parseMouseSgr("[<0;10;5M", e);
    
    CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MousePress));
    CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Left));
    CHECK_EQ(e.cell.col, 9);
    CHECK_EQ(e.cell.row, 4);
}

// con Shift(4)/Alt(8)/Ctrl(16):
// los modificadores no alteran el press izquierdo
TEST(mouse_sgr_left_press_with_modifiers) {
    for (int cb : {4, 8, 16}) {
        InputEvent e;
        
        std::string seq = "[<" + std::to_string(cb) + ";10;5M";
        Terminal::parseMouseSgr(seq, e);
        
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MousePress));
        CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Left));
        CHECK_EQ(e.cell.col, 9);
        CHECK_EQ(e.cell.row, 4);
    }
}

// con Shift(4)/Alt(8)/Ctrl(16):
// los modificadores no alteran el press derecho
TEST(mouse_sgr_right_press_with_modifiers) {
    for (int mod : {4, 8, 16}) {
        InputEvent e;

        int cb = 2 + mod;
        std::string seq = "[<" + std::to_string(cb) + ";20;8M";
        Terminal::parseMouseSgr(seq, e);

        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MousePress));
        CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Right));
        CHECK_EQ(e.cell.col, 19);
        CHECK_EQ(e.cell.row, 7);
    }
}

TEST(mouse_sgr_release_left) {
    InputEvent e;
    Terminal::parseMouseSgr("[<3;10;5m", e);
    
    CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MouseRelease));
    CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Left));
    CHECK_EQ(e.cell.col, 9);
    CHECK_EQ(e.cell.row, 4);
}

TEST(mouse_sgr_release_right) {
    InputEvent e;
    Terminal::parseMouseSgr("[<2;20;8m", e);

    CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MouseRelease));
    CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Right));
    CHECK_EQ(e.cell.col, 19);
    CHECK_EQ(e.cell.row, 7);
}

TEST(mouse_sgr_left_drag_basic) {
    InputEvent e;
    Terminal::parseMouseSgr("[<32;10;5M", e);
    
    CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MouseDrag));
    CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Left));
    CHECK_EQ(e.cell.col, 9);
    CHECK_EQ(e.cell.row, 4);
}

TEST(mouse_sgr_right_drag_basic) {
    InputEvent e;
    Terminal::parseMouseSgr("[<34;20;8M", e);

    CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MouseDrag));
    CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Right));
    CHECK_EQ(e.cell.col, 19);
    CHECK_EQ(e.cell.row, 7);
}

// 32 + Shift(4)/Alt(8)/Ctrl(16) sigue siendo drag izquierdo.
TEST(mouse_sgr_left_drag_with_modifiers) {
    for (int cb : {36, 40, 48}) {
        InputEvent e;
        std::string seq = "[<" + std::to_string(cb) + ";10;5M";
        Terminal::parseMouseSgr(seq, e);
        
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MouseDrag));
        CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Left));
        CHECK_EQ(e.cell.col, 9);
        CHECK_EQ(e.cell.row, 4);
    }
}

// 32 + Right(2) + Shift(4)/Alt(8)/Ctrl(16) sigue siendo drag derecho.
// 38 = 32+2+4, 42 = 32+2+8, 50 = 32+2+16
TEST(mouse_sgr_right_drag_with_modifiers_loop) {
    for (int cb : {38, 42, 50}) {
        InputEvent e;
        std::string seq = "[<" + std::to_string(cb) + ";20;8M";
        Terminal::parseMouseSgr(seq, e);

        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MouseDrag));
        CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Right));
        CHECK_EQ(e.cell.col, 19);
        CHECK_EQ(e.cell.row, 7);
    }
}

// 3 + mods + 'm' sigue siendo release (7=3+Shift, 11=3+Alt, 19=3+Ctrl).
TEST(mouse_sgr_left_release_with_modifiers) {
    for (int cb : {7, 11, 19}) {
        InputEvent e;
        std::string seq = "[<" + std::to_string(cb) + ";10;5m";
        Terminal::parseMouseSgr(seq, e);
        
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MouseRelease));
        CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Left));
        CHECK_EQ(e.cell.col, 9);
        CHECK_EQ(e.cell.row, 4);
    }
}

// Release derecho + mods + 'm' sigue siendo release.
// 6 = 2+Shift, 10 = 2+Alt, 18 = 2+Ctrl
TEST(mouse_sgr_right_release_with_modifiers) {
    for (int cb : {6, 10, 18}) {
        InputEvent e;
        std::string seq = "[<" + std::to_string(cb) + ";20;8m";
        Terminal::parseMouseSgr(seq, e);

        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::MouseRelease));
        CHECK_EQ(static_cast<int>(e.button), static_cast<int>(MouseButton::Right));
        CHECK_EQ(e.cell.col, 19);
        CHECK_EQ(e.cell.row, 7);
    }
}

TEST(mouse_sgr_malformed_no_click) {
    InputEvent e;

    // Faltan campos: solo 2 en vez de 3 (Cb;Cx, sin Cy).
    Terminal::parseMouseSgr("[<0;10M", e);
    CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::None));

    // Sin campos: nada entre '<' y 'M'.
    Terminal::parseMouseSgr("[<M", e);
    CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::None));
}

TEST(mouse_sgr_malformed_variants) {
    // Campo no numérico: 'abc' no es un código de botón válido.
    {
        InputEvent e;
        Terminal::parseMouseSgr("[<abc;10;5M", e);
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::None));
    }
    // Campos de más: SGR define exactamente 3.
    {
        InputEvent e;
        Terminal::parseMouseSgr("[<0;10;5;7M", e);
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::None));
    }
    // Campo vacío en el medio: ';;' deja la columna sin valor.
    {
        InputEvent e;
        Terminal::parseMouseSgr("[<0;;5M", e);
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::None));
    }
    // Terminador inválido: SGR solo acepta 'M' (press) o 'm' (release).
    {
        InputEvent e;
        Terminal::parseMouseSgr("[<0;10;5X", e);
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::None));
    }
    // Sin terminador: la secuencia quedó cortada.
    {
        InputEvent e;
        Terminal::parseMouseSgr("[<0;10;5", e);
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::None));
    }
    // Falta el '<' que identifica el modo SGR.
    {
        InputEvent e;
        Terminal::parseMouseSgr("[0;10;5M", e);
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::None));
    }
    // Coordenada cero: el protocolo cuenta desde 1, así que 0 daría -1 tras la conversión.
    {
        InputEvent e;
        Terminal::parseMouseSgr("[<0;0;5M", e);
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::None));
    }
    // Número negativo.
    {
        InputEvent e;
        Terminal::parseMouseSgr("[<0;-3;5M", e);
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::None));
    }
    // Cadena vacía.
    {
        InputEvent e;
        Terminal::parseMouseSgr("", e);
        CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::None));
    }
}

// --- Mapper puro ---

// un click en una fila y columna validad
// hay que tener en cuenta el gutter
TEST(mouse_map_text_click) {
    Document d;
    d.restore({"hello", "world"});
    
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 20;
    Layout lo = computeLayout(vp.height + kChromeRows, vp.width);
    
    auto p = screenToCursor(CellPos{9, 0}, lo, vp, d);
    CHECK(p.has_value());
    CHECK_EQ(p->line, 0);
    CHECK_EQ(p->col, 1);
}

// un click dentro del gutter
// mueve el cursor a la posicion inicial
TEST(mouse_map_gutter_goes_to_start) {
    Document d;
    d.restore({"hello"});
    
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 20;
    Layout lo = computeLayout(vp.height + kChromeRows, vp.width);
    
    auto p = screenToCursor(CellPos{0, 0}, lo, vp, d);
    CHECK(p.has_value());
    CHECK_EQ(p->line, 0);
    CHECK_EQ(p->col, 0);
}

TEST(mouse_map_gutter_text_border) {
    Document d;
    d.restore({"hello"});
    
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 20;
    Layout lo = computeLayout(vp.height + kChromeRows, vp.width);
    
    // teniendo en cuenta que el gutter mide 8
    // el cursor quedara en posicion (0,0)
    for(int i=0; i<8; i++) {
        auto g = screenToCursor(CellPos{i, 0}, lo, vp, d);
        CHECK(g.has_value());
        CHECK_EQ(g->col, 0);
        CHECK_EQ(g->line, 0);
    }
}

// click a la derecha del último carácter lleva el cursor al final de la línea
TEST(mouse_map_past_eol_clamps) {
    Document d;
    d.restore({"hi"});

    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 20;
    Layout lo = computeLayout(vp.height + kChromeRows, vp.width);

    const int textStart = 8;               // ancho del gutter
    const int eol = textStart + 2;         // primera celda después de "hi"

    for (int c = eol; c < eol + 7; c++) {
        auto p = screenToCursor(CellPos{c, 0}, lo, vp, d);  // {col, fila}
        CHECK(p.has_value());
        CHECK_EQ(p->line, 0);
        CHECK_EQ(p->col, 2);   // posición justo después de 'i'
    }
}

// aca hacemos click en un emoji que ocupa dos posiciones
// pero la representacion real es una
TEST(mouse_map_wide_char_both_cells) {
    Document d;
    d.restore({"abc\xF0\x9F\x98\x80" "def"}); // abc😀def, emoji = 2 celdas
    
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 20;
    Layout lo = computeLayout(vp.height + kChromeRows, vp.width);
    
    // gutter=7: 'a'=7, 'b'=8, 'c'=9, 
    // emoji celdas=10,11, 
    // 'd'=12
    auto first = screenToCursor(CellPos{11, 0}, lo, vp, d);
    CHECK(first.has_value());
    CHECK_EQ(first->col, 3); // byte inicio del emoji
    
    auto second = screenToCursor(CellPos{12, 0}, lo, vp, d);
    CHECK(second.has_value());
    CHECK_EQ(second->col, 3);
}

// verificamos el caso del \t que debe ocupar 4 espacio
// pero visualmente 1
TEST(mouse_map_tab_cells) {
    Document d;
    d.restore({"\tx"});
    
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 20;
    Layout lo = computeLayout(vp.height + kChromeRows, vp.width);
    
    // TAB = 4 celdas visuales (relCol 8..11), 'x' en visual 4
    for (int c = 8; c <= 11; ++c) {
        auto p = screenToCursor(CellPos{c, 0}, lo, vp, d);
        CHECK(p.has_value());
        CHECK_EQ(p->col, 0); // dentro del tab => byte 0
    }
    
    auto x = screenToCursor(CellPos{12, 0}, lo, vp, d);
    CHECK(x.has_value());
    CHECK_EQ(x->col, 1);
}

TEST(mouse_map_moving_viewport) {
    Document d;
    d.restore({"l0", "l1", "l2", "l3", "l4", "l5", "l6", "l7", "l8", "l9", "abcdefghij"});

    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 20;
    // movemos el viewport, no sale de (0,0)
    vp.top = 10;   // la fila de pantalla 0 muestra la línea 10 del documento
    vp.left = 2;   // scroll horizontal: la primera columna visible es el byte 2
    Layout lo = computeLayout(vp.height + kChromeRows, vp.width);

    // CellPos{8, 0}: fila 0 de pantalla, y col 7 = primera celda de texto
    // (después del gutter de 7 columnas, si computeLayout lo define así).
    // Equivale a SGR (Cx=8, Cy=1) tras restar 1.
    auto p = screenToCursor(CellPos{8, 0}, lo, vp, d);
    CHECK(p.has_value());
    CHECK_EQ(p->line, 10);  // vp.top + fila 0
    CHECK_EQ(p->col, 2);    // visual 0 + vp.left → 'c'
}

TEST(mouse_map_first_last_visible_row) {
    Document d;
    d.restore({"a", "b", "c", "d", "e"});
    
    // movemos el viewport a la posicion 4, 20
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 4;
    vp.width = 20;
    Layout lo = computeLayout(vp.height + kChromeRows, vp.width);
    
    auto first = screenToCursor(CellPos{8, 0}, lo, vp, d);
    CHECK(first.has_value());
    CHECK_EQ(first->line, 0);
    
    auto last = screenToCursor(CellPos{8, 3}, lo, vp, d);
    CHECK(last.has_value());
    CHECK_EQ(last->line, 3);
}

TEST(mouse_map_outside_content_returns_nullopt) {
    Document d;
    d.restore({"a", "b"});
    
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 20;
    Layout lo = computeLayout(vp.height + kChromeRows, vp.width);
    
    // fila visible 2 = docLine 2 >= lineCount => nullopt (fila `~`)
    auto below = screenToCursor(CellPos{9, 2}, lo, vp, d);
    CHECK(!below.has_value());
    
    // status bar (primera fila fuera de content): nullopt. 
    auto bar = screenToCursor(CellPos{9, 10}, lo, vp, d);
    CHECK(!bar.has_value());
    
    // mensaje del chrome: nullopt tambien.
    auto msg = screenToCursor(CellPos{9, 11}, lo, vp, d);
    CHECK(!msg.has_value());
    
    // Fuera de todo el chrome (relRow >= content.height + chrome.height) sigue siendo nullopt
    auto out = screenToCursor(CellPos{9, 12}, lo, vp, d);
    CHECK(!out.has_value());
}

// Verifica que screenToCursor rechace cualquier fila fuera de layout.content
TEST(mouse_map_chrome_with_content_row_nonzero) {
    Document d;
    d.restore({"l0", "l1", "l2", "l3", "l4", "l5", "l6", "l7", "l8", "l9"});
    
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 20;
    Layout lo = computeLayout(vp.height + kChromeRows, vp.width);  // content = Rect{0,0,20,10}, chrome = Rect{10,0,20,2}
    lo.content.row = 5;                  // contenido empieza en la fila 5
    lo.chrome.row = 15;                  // chrome empieza en la fila 15 (5 + 10)
    lo.chrome.height = 2;

    // Fila anterior al contenido (cell.row = 4 < content.row = 5): nullopt.
    auto before = screenToCursor(CellPos{5, 4}, lo, vp, d);
    CHECK(!before.has_value());

    // Primera fila de contenido (cell.row = 5 == content.row): válido.
    auto first = screenToCursor(CellPos{5, 5}, lo, vp, d);
    CHECK(first.has_value());
    CHECK_EQ(first->line, 0);

    // StatusBar (cell.row = 15 == chrome.row): nullopt (fuera de content).
    auto status = screenToCursor(CellPos{5, 15}, lo, vp, d);
    CHECK(!status.has_value());

    // MessageBar (cell.row = 16 == chrome.row + 1): nullopt (fuera de content).
    auto message = screenToCursor(CellPos{5, 16}, lo, vp, d);
    CHECK(!message.has_value());

    // Última fila de contenido (cell.row = 14 == content.row + height - 1): válido.
    auto last = screenToCursor(CellPos{5, 14}, lo, vp, d);
    CHECK(last.has_value());
    CHECK_EQ(last->line, 9);

    // Fila posterior al chrome (cell.row = 17 >= chrome.row + chrome.height): nullopt.
    auto after = screenToCursor(CellPos{5, 17}, lo, vp, d);
    CHECK(!after.has_value());
}

// --- Editor ---

TEST(mouse_editor_navegacion_moves) {
    Editor ed;
    
    Buffer& b = ed.getActiveBufferForTesting();
    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{9, 1})); // fila 1, visual 1
    CHECK_EQ(b.cursor.line, 1);
    CHECK_EQ(b.cursor.col, 1);
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),static_cast<int>(State::Navegacion));
}

// este test prueba que si estas en seleccion y haces click, se rompe
TEST(mouse_editor_seleccion_cancels_and_moves) {
    Editor ed;
    InputEvent e;
    
    Buffer& b = ed.getActiveBufferForTesting();
    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    
    e.type = InputEventType::InsertChar;
    e.text = "s";
    ed.processEventForTesting(e); // entra a Seleccion
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),static_cast<int>(State::Seleccion));
    CHECK_EQ(b.cursor.line, 0);
    CHECK_EQ(b.cursor.col, 0);
    CHECK(b.selection.has_value());
    CHECK(!b.selectAllActive);
             
    // Press en Seleccion: cancela el highlight EN EL PRESS
    ed.processEventForTesting(makeMousePressEvent(CellPos{9, 1}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),static_cast<int>(State::Navegacion));
    CHECK_EQ(b.cursor.line, 1);
    CHECK_EQ(b.cursor.col, 1);
    CHECK(!b.selection.has_value());
    CHECK(!b.selectAllActive);
    
    // Release sin drag: no-op, sigue en Navegacion sin rango.
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{9, 1}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),static_cast<int>(State::Navegacion));
    CHECK(!b.selection.has_value());
    CHECK(!b.selectAllActive);
    CHECK_EQ(b.cursor.line, 1);
    CHECK_EQ(b.cursor.col, 1);
}

TEST(mouse_editor_modal_ignored) {
    Editor ed;
    InputEvent prefix;
    
    Buffer& b = ed.getActiveBufferForTesting();
    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    
    prefix.type = InputEventType::Prefix;
    ed.processEventForTesting(prefix);
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Prefix));
             
    ed.processEventForTesting(makeMousePressEvent(CellPos{9, 1}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Prefix));
    CHECK_EQ(b.cursor.line, 0);
    CHECK_EQ(b.cursor.col, 0);
}

// --- Gesto press/drag/release ---

TEST(mouse_press_arms_without_mode_change) {
    Editor ed;
    
    Buffer& b = ed.getActiveBufferForTesting();
    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{9, 1}));
    CHECK_EQ(b.cursor.line, 1);
    CHECK_EQ(b.cursor.col, 1);
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Navegacion));
    CHECK(!b.selection.has_value());
    CHECK(!ed.hasSelection());
}

// Seleccion por drag y luego click en OTRA parte del codigo (distinta
// linea/col del anchor): debe limpiar y mover el cursor al click.
TEST(mouse_click_after_mouse_drag_clears_on_other_text) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"hello world", "second line", "third line"});
    b.viewport.height = 10;
    b.viewport.width = 40;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));        // anchor (0,0)
    ed.processEventForTesting(makeMouseDragEvent(CellPos{12, 1}));        // (1,4)
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{12, 1}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Seleccion));
    CHECK(ed.hasSelection());
    CHECK(b.selection.has_value());
    
    // Click en otra parte: linea 2, visual 5 -> (2,5).
    ed.processEventForTesting(makeMousePressEvent(CellPos{13, 2}));
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{13, 2}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Navegacion));
    CHECK(!b.selection.has_value());
    CHECK(!ed.hasSelection());
    CHECK_EQ(b.cursor.line, 2);
    CHECK_EQ(b.cursor.col, 5);
}

// Click simple en Navegacion, sigue en Navegacion.
TEST(mouse_click_navegacion_preserves_historic_behavior) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{9, 1}));      // fila 1, visual 1
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{9, 1}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK_EQ(b.cursor.line, 1);
    CHECK_EQ(b.cursor.col, 1);
    CHECK(!b.selection.has_value());
    CHECK(!ed.hasSelection());
}

// Umbral de activacion: 
// un drag de UNA sola posicion (misma fila) no debe
// iniciar seleccion; se trata como click y conserva el modo.
TEST(mouse_drag_one_column_does_not_start_selection) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();

    b.document.restore({"hello world"});
    b.viewport.height = 10;
    b.viewport.width = 40;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;

    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));   // (0,0)
    ed.processEventForTesting(makeMouseDragEvent(CellPos{9, 0}));    // (0,1): una posicion
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{9, 0}));

    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK(!b.selection.has_value());
    CHECK(!ed.hasSelection());
    // Click: el cursor queda en la posicion del press, no en el drag.
    CHECK_EQ(b.cursor.line, 0);
    CHECK_EQ(b.cursor.col, 0);
}

// Dos posiciones en la misma fila SI inician la seleccion.
TEST(mouse_drag_two_columns_starts_selection) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();

    b.document.restore({"hello world"});
    b.viewport.height = 10;
    b.viewport.width = 40;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;

    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));   // (0,0)
    ed.processEventForTesting(makeMouseDragEvent(CellPos{10, 0}));   // (0,2): dos posiciones
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{10, 0}));

    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    CHECK(b.selection.has_value());
    CHECK_EQ(b.selection->anchor.line, 0);
    CHECK_EQ(b.selection->anchor.col, 0);
    CHECK_EQ(b.selection->position.line, 0);
    CHECK_EQ(b.selection->position.col, 2);
    CHECK_EQ(b.cursor.line, 0);
    CHECK_EQ(b.cursor.col, 2);
}

// Un drag de dos celdas que no mueve la posicion de texto (gutter o mas
// alla del fin de linea) tampoco activa la seleccion ni cambia el modo.
TEST(mouse_drag_past_eol_does_not_start_selection) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();

    b.document.restore({"hello"});
    b.viewport.height = 10;
    b.viewport.width = 40;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;

    // gutter 7 + 5 chars: celdas 17 y 19 quedan mas alla del EOL.
    ed.processEventForTesting(makeMousePressEvent(CellPos{16, 0}));  // (0,5)
    ed.processEventForTesting(makeMouseDragEvent(CellPos{18, 0}));   // sigue en (0,5)
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{18, 0}));

    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK(!b.selection.has_value());
    CHECK(!ed.hasSelection());
    CHECK_EQ(b.cursor.line, 0);
    CHECK_EQ(b.cursor.col, 5);
}

// Un drag vertical de una sola fila si cuenta como gesto 
// (no es micro-movimiento horizontal).
TEST(mouse_drag_one_row_starts_selection) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();

    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 40;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;

    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));   // (0,0)
    ed.processEventForTesting(makeMouseDragEvent(CellPos{8, 1}));    // (1,0): una fila

    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    CHECK(b.selection.has_value());
    CHECK_EQ(b.selection->anchor.line, 0);
    CHECK_EQ(b.selection->position.line, 1);
}

// Click en Interaccion conserva el modo (no vuelve a Navegacion).
TEST(mouse_click_interaccion_preserves_mode) {
    Editor ed;
    InputEvent e;
    Buffer& b = ed.getActiveBufferForTesting();

    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 40;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    
    // Navegacion -> Interaccion
    e.type = InputEventType::InsertChar;
    e.text = "i";
    ed.processEventForTesting(e);      
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Interaccion));

    ed.processEventForTesting(makeMousePressEvent(CellPos{9, 1}));   // fila 1, visual 1
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{9, 1}));

    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Interaccion));
    CHECK_EQ(b.cursor.line, 1);
    CHECK_EQ(b.cursor.col, 1);
    CHECK(!b.selection.has_value());
}

// Drag por debajo del umbral en Interaccion tambien se trata como click.
TEST(mouse_drag_one_column_interaccion_preserves_mode) {
    Editor ed;
    InputEvent e;
    Buffer& b = ed.getActiveBufferForTesting();

    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 40;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    
    // Navegacion -> Interaccion
    e.type = InputEventType::InsertChar;
    e.text = "i";
    ed.processEventForTesting(e);      
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Interaccion));

    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));   // (0,0)
    ed.processEventForTesting(makeMouseDragEvent(CellPos{9, 0}));    // una posicion
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{9, 0}));

    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Interaccion));
    CHECK(!b.selection.has_value());
    CHECK(!ed.hasSelection());
}

// En Seleccion el click mantiene la conducta historica: 
// cancela el rango y vuelve a Navegacion. 
// Un drag por debajo del umbral no reabre el rango.
TEST(mouse_subthreshold_drag_in_seleccion_keeps_click_behavior) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();

    b.document.restore({"hello world", "second line"});
    b.viewport.height = 10;
    b.viewport.width = 40;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;

    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));   // (0,0)
    ed.processEventForTesting(makeMouseDragEvent(CellPos{12, 1}));   // (1,4)
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{12, 1}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));

    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));   // cancela en el press
    ed.processEventForTesting(makeMouseDragEvent(CellPos{9, 0}));    // una posicion: no reabre
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{9, 0}));

    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK(!b.selection.has_value());
    CHECK(!ed.hasSelection());
    CHECK_EQ(b.cursor.line, 0);
    CHECK_EQ(b.cursor.col, 0);
}

TEST(mouse_drag_from_navegacion_enters_seleccion) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
         static_cast<int>(State::Navegacion));
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));     // fila 0, visual 0
    ed.processEventForTesting(makeMouseDragEvent(CellPos{10, 1}));     // fila 1, visual 2
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Seleccion));
    CHECK(b.selection.has_value());
    CHECK_EQ(b.selection->anchor.line, 0);
    CHECK_EQ(b.selection->anchor.col, 0);
    CHECK_EQ(b.cursor.line, 1);
    CHECK_EQ(b.cursor.col, 2);
    CHECK(ed.hasSelection());
}

TEST(mouse_drag_upwards_selects) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"hello", "world", "test"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 2;
    b.cursor.col = 0;
    
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
        static_cast<int>(State::Navegacion));
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 2})); // fila 2
    ed.processEventForTesting(makeMouseDragEvent(CellPos{8, 0}));  // fila 0 (hacia arriba)
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
        static_cast<int>(State::Seleccion));
    auto sel = ed.selection();
    CHECK(sel.has_value());
    CHECK_EQ(sel->start.line, 0);
    CHECK_EQ(sel->end.line, 2);
}

TEST(mouse_drag_resets_existing_selection) {
    Editor ed;
    InputEvent e;
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"hello", "world", "test"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    
    e.type = InputEventType::InsertChar;
    e.text = "s";
    ed.processEventForTesting(e);           // modo Seleccion
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));
    ed.processEventForTesting(makeMouseDragEvent(CellPos{10, 0}));
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{10, 0}));     // primera seleccion
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Seleccion));
    CHECK(b.selection.has_value());
    
    // el press cancela el rango anterior de inmediato
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 2}));        // fila 2
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Navegacion));
    CHECK(!b.selection.has_value());
    CHECK_EQ(b.cursor.line, 2);
    CHECK_EQ(b.cursor.col, 0);
    
    ed.processEventForTesting(makeMouseDragEvent(CellPos{10, 2}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Seleccion));
    CHECK_EQ(b.selection->anchor.line, 2);
    CHECK_EQ(b.selection->anchor.col, 0);
    CHECK_EQ(b.cursor.line, 2);
    CHECK_EQ(b.cursor.col, 2);
}

TEST(mouse_release_after_drag_stays_in_seleccion) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));
    ed.processEventForTesting(makeMouseDragEvent(CellPos{10, 1}));
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{10, 1}));
    
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Seleccion));
    CHECK(b.selection.has_value());
    CHECK(ed.hasSelection());
}

TEST(mouse_drag_without_press_ignored) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    
    ed.processEventForTesting(makeMouseDragEvent(CellPos{10, 1}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Navegacion));
    CHECK(!b.selection.has_value());
    CHECK_EQ(b.cursor.line, 0);
    CHECK_EQ(b.cursor.col, 0);
}

// La ultima fila visible es seleccion exacta, no intencion de scroll
TEST(mouse_drag_last_visible_row_is_exact_no_scroll) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    b.filename = "test.cpp";  // sin soft-wrap: el test mide semantica sin wrap
    b.document.restore({"l0", "l1", "l2", "l3", "l4", "l5", "l6", "l7"});
    b.viewport.height = 4;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    ed.resize(6, 20);
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0})); // fila 0
    CHECK_EQ(b.viewport.top, 0);
    
    ed.processEventForTesting(makeMouseDragEvent(CellPos{8, 3})); // ultima fila visible
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Seleccion));
    CHECK_EQ(b.viewport.top, 0); // sin scroll: endpoint exacto
    CHECK_EQ(b.cursor.line, 3);
    
    // Continuidad del gesto: empujar al chrome si scrollea.
    ed.processEventForTesting(makeMouseDragEvent(CellPos{8, 4})); // statusbar (relRow=4)
    CHECK_EQ(b.viewport.top, 1);
    CHECK_EQ(b.cursor.line, 4);
}

TEST(mouse_drag_autoscroll_up) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"l0", "l1", "l2", "l3", "l4", "l5", "l6", "l7"});
    b.viewport.height = 4;
    b.viewport.width = 20;
    b.viewport.top = 4;
    b.viewport.left = 0;
    b.cursor.line = 7;
    b.cursor.col = 0;
    ed.resize(6, 20);

    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 3}));  // fila doc 7
    CHECK_EQ(b.viewport.top, 4);
    
    ed.processEventForTesting(makeMouseDragEvent(CellPos{8, 0}));   // primera fila visible
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Seleccion));
    CHECK_EQ(b.viewport.top, 3);                  // scrolleo 1 linea hacia arriba
    CHECK_EQ(b.cursor.line, 3);
}

TEST(mouse_drag_autoscroll_horizontal) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    b.filename = "test.cpp";  // sin soft-wrap: el test mide semantica sin wrap
    b.document.restore({"0123456789ABCDEFGHIJ0123456789"});
    b.viewport.height = 10;
    b.viewport.width = 17; // gutter 8 + 9 de texto
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    ed.resize(12, 17);
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0})); // visual 0
    
    const int lastCol = 17; // ultima celda visible (1-based)
    ed.processEventForTesting(makeMouseDragEvent(CellPos{lastCol - 1, 0}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Seleccion));
    CHECK_EQ(b.viewport.left, 1); // 1 celda de scroll horizontal
    
    // visTarget = left(1) + (relCol(16) - gutter(8)) = 9, linea ASCII.
    CHECK_EQ(b.cursor.line, 0);
    CHECK_EQ(b.cursor.col, 9);
    CHECK(b.selection.has_value());
    CHECK_EQ(b.selection->anchor.line, 0);
    CHECK_EQ(b.selection->anchor.col, 0);
    CHECK_EQ(b.selection->position.line, 0);
    CHECK_EQ(b.selection->position.col, 9);
    CHECK(ed.hasSelection());
}

// mover el mouse con click and drag hasta el chrome
// verificar seleccion y scroll
TEST(mouse_drag_chrome_scrolls_down) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    b.filename = "test.cpp";  // sin soft-wrap: el test mide semantica sin wrap
    b.document.restore({"l0", "l1", "l2", "l3", "l4", "l5", "l6", "l7"});
    b.viewport.height = 4;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    ed.resize(6, 20);
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));         // fila doc 0
    ed.processEventForTesting(makeMouseDragEvent(CellPos{8, 4}));          // statusbar (relRow=4)
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    CHECK_EQ(b.viewport.top, 1);                         // hubo scroll, no se ignoro
    CHECK_EQ(b.cursor.line, 4);                          // borde inferior revelado (1+3)
    CHECK(b.selection.has_value());
    CHECK(ed.hasSelection());
}

// cursor en ultima linea
// click and drag, activa seleccion
// pero no se hace scroll
TEST(mouse_drag_chrome_at_maxTop_clamps_to_edge) {
    Editor ed;
    ed.getActiveBufferForTesting().filename = "test.txt";  // no-wrap: camino identidad
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"l0", "l1", "l2", "l3", "l4", "l5", "l6", "l7"});
    b.viewport.height = 4;
    b.viewport.width = 20;
    b.viewport.top = 4; // maxTop: lineas 4..7 visibles
    b.viewport.left = 0;
    b.cursor.line = 7;
    b.cursor.col = 0;
    ed.resize(6, 20);
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 3}));           // fila doc 7, arma
    ed.processEventForTesting(makeMouseDragEvent(CellPos{8, 2}));            // fila doc 6, inicia rango
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    CHECK_EQ(b.cursor.line, 6);
    
    ed.processEventForTesting(makeMouseDragEvent(CellPos{8, 4}));            // chrome: clamp al borde
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    CHECK_EQ(b.viewport.top, 4);                           // sin scroll: ya en el limite
    CHECK_EQ(b.cursor.line, 7);                            // marca la ultima fila
    CHECK_EQ(b.cursor.col, 0);
    CHECK(b.selection.has_value());
    CHECK_EQ(b.selection->anchor.line, 7);
    CHECK_EQ(b.selection->anchor.col, 0);
    CHECK_EQ(b.selection->position.line, 7);
    CHECK_EQ(b.selection->position.col, 0);
}

// press + varios drags (incluye cambio de direccion) + release. 
// El anchor permanece fijo en el press y position sigue al ultimo drag.
// Seleccion no se recrea en cada evento.
TEST(mouse_drag_multiple_anchor_fixed_position_follows) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"hello world foo", "second line here", "third line here"});
    b.viewport.height = 10;
    b.viewport.width = 40;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    ed.resize(12, 40);
    
    // gutter=7: celda col = 7 + visual (0-based).
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0})); // anchor (0,0)
    ed.processEventForTesting(makeMouseDragEvent(CellPos{10, 1}));  // (1,2)
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    CHECK_EQ(b.selection->anchor.line, 0);
    CHECK_EQ(b.selection->anchor.col, 0);
    CHECK_EQ(b.selection->position.line, 1);
    CHECK_EQ(b.selection->position.col, 2);
    
    ed.processEventForTesting(makeMouseDragEvent(CellPos{12, 2})); // (2,4)
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    CHECK_EQ(b.selection->anchor.line, 0);
    CHECK_EQ(b.selection->anchor.col, 0);
    CHECK_EQ(b.selection->position.line, 2);
    CHECK_EQ(b.selection->position.col, 4);
    
    auto sel = ed.selection();
    CHECK(sel.has_value());
    CHECK_EQ(sel->start.line, 0);
    CHECK_EQ(sel->start.col, 0);
    CHECK_EQ(sel->end.line, 2);
    CHECK_EQ(sel->end.col, 4);
    
    ed.processEventForTesting(makeMouseDragEvent(CellPos{9, 0})); // vuelta a (0,1)
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    CHECK_EQ(b.selection->anchor.line, 0);
    CHECK_EQ(b.selection->anchor.col, 0);
    CHECK_EQ(b.selection->position.line, 0);
    CHECK_EQ(b.selection->position.col, 1);
    CHECK_EQ(b.cursor.line, 0);
    CHECK_EQ(b.cursor.col, 1);
    
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{9, 0}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    CHECK_EQ(b.selection->anchor.line, 0);
    CHECK_EQ(b.selection->anchor.col, 0);
    CHECK_EQ(b.selection->position.line, 0);
    CHECK_EQ(b.selection->position.col, 1);
    CHECK(ed.hasSelection());
}

// Caso base: 
// seleccion por drag y luego click en otro texto valido.
TEST(mouse_click_after_mouse_drag_clears_on_text) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));      // (0,0)
    ed.processEventForTesting(makeMouseDragEvent(CellPos{10, 1}));      // (1,2)
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{10, 1}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    CHECK(ed.hasSelection());
    
    // Click en otro texto valido: debe limpiar y volver a Navegacion.
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{8, 0}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK(!b.selection.has_value());
    CHECK(!ed.hasSelection());
}

// Click en cualquier zona del chrome es un no-op:
// no mueve el cursor, no modifica la selección,
// no cambia el estado ni arma un nuevo gesto de mouse.
TEST(mouse_click_on_chrome_does_not_change_selection_or_state) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();

    b.document.restore({"hello", "world"});
    b.viewport.height = 10;
    b.viewport.width = 20;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    ed.resize(12, 20);

    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));
    ed.processEventForTesting(makeMouseDragEvent(CellPos{10, 1}));
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{10, 1}));

    CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
             static_cast<int>(State::Seleccion));
    CHECK(ed.hasSelection());

    // StatusBar (fila 11) y MessageBar (fila 12).
    for (int row : {11, 12}) {
        ed.processEventForTesting(makeMousePressEvent(CellPos{13, row - 1}));
        ed.processEventForTesting(makeMouseReleaseEvent(CellPos{13, row - 1}));

        CHECK_EQ(static_cast<int>(ed.getStateForTesting()),
                 static_cast<int>(State::Seleccion));
        CHECK(b.selection.has_value());
        CHECK(ed.hasSelection());
        CHECK_EQ(b.cursor.line, 1);
        CHECK_EQ(b.cursor.col, 2);
    }
}

// abrir archivo con contenido, seleccionar arrastrando, soltar
// luego hacer click en otra parte del codigo para ir a otra posicion. 
// El highlight debe borrarse EN EL PRESS, sin esperar al release.
TEST(mouse_press_after_mouse_drag_clears_highlight_immediately) {
    Editor ed;
    Buffer& b = ed.getActiveBufferForTesting();
    
    b.document.restore({"hello world", "second line", "third line"});
    b.viewport.height = 10;
    b.viewport.width = 40;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    ed.resize(12, 40);
    
    ed.processEventForTesting(makeMousePressEvent(CellPos{8, 0}));    // anchor (0,0)
    ed.processEventForTesting(makeMouseDragEvent(CellPos{12, 1}));    // (1,4)
    ed.processEventForTesting(makeMouseReleaseEvent(CellPos{12, 1}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    CHECK(ed.hasSelection());
    
    // Click en otra posicion: 
    // solo el press, todavia sin release.
    ed.processEventForTesting(makeMousePressEvent(CellPos{13, 2}));   // (2,5)
    CHECK_EQ(b.cursor.line, 2);
    CHECK_EQ(b.cursor.col, 5);
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK(!b.selection.has_value());
    CHECK(!ed.hasSelection());
}

// ScreenToCursor posicion validas y posicion invalidas
TEST(mouse_screen_to_cursor_cellpos) {
    Document doc;
    Layout layout = computeLayout(24, 80);
    Viewport vp;
    
    doc.restore({"hello", "world"});
    vp.top = 0;
    vp.left = 0;
    vp.width = 80;
    vp.height = 22;
    
    // primera celda de texto
    // (col=7, row=0)
    auto p = screenToCursor(CellPos{8, 0}, layout, vp, doc);
    CHECK(p.has_value());
    CHECK_EQ(p->line, 0);
    CHECK_EQ(p->col, 0);
    
    // ultima fila
    p = screenToCursor(CellPos{8, 1}, layout, vp, doc);
    CHECK(p.has_value());
    CHECK_EQ(p->line, 1);
    CHECK_EQ(p->col, 0);
    
    // primera fila con ~
    p = screenToCursor(CellPos{8, 2}, layout, vp, doc);
    CHECK(!p.has_value());
    
    // Fuera del contenido: nullopt.
    CHECK(!screenToCursor(CellPos{1000, 1000}, layout, vp, doc).has_value());
}

// si no hay click and drag
// no mueve cursor ni viewport, no crea selección, no detiene el loop.
TEST(mouse_fase_c_tick_without_gesture_is_noop) {
    Editor ed;
    const int lineBefore = ed.getActiveBufferForTesting().cursor.line;
    const int colBefore = ed.getActiveBufferForTesting().cursor.col;
    const int topBefore = ed.getActiveBufferForTesting().viewport.top;
    const auto t = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    
    ed.tick(t); // fake timeout
    
    CHECK_EQ(ed.getActiveBufferForTesting().cursor.line, lineBefore);
    CHECK_EQ(ed.getActiveBufferForTesting().cursor.col, colBefore);
    CHECK_EQ(ed.getActiveBufferForTesting().viewport.top, topBefore);
    CHECK(!ed.hasSelection());
    CHECK(ed.isRunning());
    
    // El bombeo externo sin fuentes listas también es no-op.
    ed.pollExternalEvents();
    CHECK_EQ(ed.getActiveBufferForTesting().cursor.line, lineBefore);
    CHECK_EQ(ed.getActiveBufferForTesting().cursor.col, colBefore);
    CHECK_EQ(ed.getActiveBufferForTesting().viewport.top, topBefore);
    CHECK(!ed.hasSelection());
    CHECK(ed.isRunning());
}

// verifica que cuando hacemos cick y drag (hasta fuera del contenido)
// se activa el autoscroll
TEST(mouse_autoscroll_with_click_and_drag) {
    Editor ed;
    InputEvent press, drag;
    std::vector<std::string> lines;
    
    for (int i = 0; i < 20; ++i) 
        lines.push_back("l" + std::to_string(i));
    
    ed.getActiveBufferForTesting().document.restore(lines);
    ed.getActiveBufferForTesting().viewport.height = 4;
    ed.getActiveBufferForTesting().viewport.width = 20;
    ed.getActiveBufferForTesting().viewport.top = 10;
    ed.getActiveBufferForTesting().viewport.left = 0;
    ed.getActiveBufferForTesting().cursor.line = 11;
    ed.getActiveBufferForTesting().cursor.col = 0;
    ed.resize(6, 20);

    press.type = InputEventType::MousePress;
    press.cell = CellPos{8, 1}; // línea 11, arma gesto
    ed.handleEvent(press);

    drag.type = InputEventType::MouseDrag;
    drag.cell = CellPos{8, 4}; // chrome: fuera por abajo
    ed.handleEvent(drag);
    
    CHECK(ed.getStateForTesting() == State::Seleccion);
    CHECK_EQ(ed.getActiveBufferForTesting().viewport.top, 11); // paso del evento
    CHECK(ed.hasSelection());

    int oracleCalls = 0;
    ed.setMouseButtonPressedQuery([&] { 
        ++oracleCalls; return true; 
    });
    
    const int topBefore = ed.getActiveBufferForTesting().viewport.top;
    const int lineBefore = ed.getActiveBufferForTesting().cursor.line;
    const auto now = std::chrono::steady_clock::now();

    ed.clearExpiredMessages(now);
    CHECK_EQ(oracleCalls, 0);
    CHECK_EQ(ed.getActiveBufferForTesting().viewport.top, topBefore);
    CHECK_EQ(ed.getActiveBufferForTesting().cursor.line, lineBefore);
    CHECK(ed.hasSelection());
    CHECK(ed.getStateForTesting() == State::Seleccion);
    CHECK(ed.isRunning());

    // El timeout sí avanza: un paso, con consulta al oráculo.
    ed.tick(std::chrono::steady_clock::now() + std::chrono::seconds(10));
    CHECK(oracleCalls > 0);
    CHECK_EQ(ed.getActiveBufferForTesting().viewport.top, topBefore + 1);
}

// El píxel fuera de métrica da CellPos inválida
// el Editor la trata como fuera de contenido
// cancela selección si la había
TEST(mouse_gui_celda_invalida_no_arma_gesto_headless) {
    InputEvent pressInv = makeMousePressEvent(CellPos{});
    CHECK(!pressInv.cell.valid());
    CHECK_EQ(static_cast<int>(pressInv.type), static_cast<int>(InputEventType::MousePress));
    
    // Editor: press inválido desde Navegación no mueve el cursor ni arma.
    Editor ed;
    ed.getActiveBufferForTesting().document.restore({"hola", "mundo"});
    InputEvent press = makeMousePressEvent(CellPos{});
    ed.handleEvent(press);
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK_EQ(ed.getActiveBufferForTesting().cursor.line, 0);
    CHECK_EQ(ed.getActiveBufferForTesting().cursor.col, 0);
    
    // Drag sin press previo: ignorado (sin selección, sin crash).
    InputEvent drag = makeMouseDragEvent(CellPos{5, 0});
    ed.handleEvent(drag);
    CHECK(!ed.hasSelection());
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Navegacion));
}

// Editor: press inválido desde Selección cancela a Navegación
// (igual que click en el chrome)
TEST(mouse_gui_celda_invalida_chrome_cancela_seleccion) {
    InputEvent pressInv = makeMousePressEvent(CellPos{});
    CHECK(!pressInv.cell.valid());
    CHECK_EQ(static_cast<int>(pressInv.type), static_cast<int>(InputEventType::MousePress));
    
    Editor ed;
    InputEvent s;
    ed.getActiveBufferForTesting().document.restore({"hola mundo"});
    s.type = InputEventType::InsertChar;
    s.text = "s";
    ed.handleEvent(s);
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Seleccion));
    
    ed.handleEvent(makeMousePressEvent(CellPos{}));
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK(!ed.hasSelection());
    
    ed.handleEvent(makeMouseDragEvent(CellPos{5, 0}));
    CHECK(!ed.hasSelection());
}
