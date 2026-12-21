// Resaltado de la fila actual.
// Prefijo de tests: rline_
//
// Resumen:
//   La fila del cursor se resalta a lo ancho completo del area de texto,
//   pero la seleccion siempre tiene prioridad. Las filas sin cursor y las
//   filas "~" nunca se resaltan.
//
// Casos que cubre:
//   - fila del cursor sin seleccion (incluido el relleno posterior);
//   - seleccion completa de la fila: gana sobre el estilo de fila;
//   - seleccion parcial: el tramo no seleccionado conserva el estilo;
//   - fila sin cursor;
//   - fila "~" fuera del documento.
//
// Invariantes:
//   - solo la fila del cursor lleva el estilo de fila actual;
//   - el relleno hasta el ancho del area de texto tambien lo lleva;
//   - el tramo seleccionado no queda con el estilo de fila superpuesto;
//   - las filas "~" jamas llevan resaltado.

#include "test_framework.h"
#include "helpers/renderer_test_fixtures.h"

using namespace renderertest;

TEST(rline_no_selection_full_width) {
    // Fila del cursor sin seleccion: todo el ancho lleva el estilo de fila actual,
    // incluido el relleno tras el texto (hasta width).
    std::string out = curRowFrame("hello", 20, 0);
    CHECK(out.find(std::string("\x1b[38;2;212;212;212m\x1b[48;2;58;58;58m") + "hello") != std::string::npos);
    // El relleno llega al ancho completo del AREA DE TEXTO (20 - gutter de
    // 8 = 12) con el estilo aplicado.
    CHECK_EQ(rowText(out, 1), "hello" + std::string(7, ' '));
}

TEST(rline_selection_wins_over_row_style) {
    // Seleccion completa de la fila del cursor: la seleccion gana, el bloque
    // seleccionado se ve en video inverso "limpio", sin el estilo de fila actual
    // superpuesto al tramo seleccionado.
    std::string out = frame({"hello"}, selAt({0, 0}, {0, 5}));
    CHECK(out.find(ANSI_INV "hello" ANSI_RESET) != std::string::npos);
    // El estilo de fila no debe quedar pegado al bloque invertido.
    CHECK(!(out.find(std::string("\x1b[38;2;212;212;212m\x1b[48;2;58;58;58m") + ANSI_INV) != std::string::npos));
}

TEST(rline_partial_selection_unselected_keeps_style) {
    // Seleccion parcial ("world" de "hello world") sobre la fila del cursor:
    // el tramo NO seleccionado de esa misma fila ("hello " y el relleno)
    // lleva el estilo de fila actual.
    std::string out = curRowFrame("hello world", 20, 0, selAt({0, 6}, {0, 11}));
    CHECK(out.find(std::string("\x1b[38;2;212;212;212m\x1b[48;2;58;58;58m") + "hello ") != std::string::npos);
    CHECK(out.find(ANSI_INV "world" ANSI_RESET) != std::string::npos);
    // "world" son 5 cols; la fila se rellena hasta el area de texto (12).
    CHECK_EQ(rowText(out, 1), "hello world" + std::string(1, ' '));
}

TEST(rline_line_without_cursor_unaffected) {
    // Fila sin cursor: sin estilo de fila ni relleno. El cursor en la linea
    // 1 de un documento de 1 linea mantiene la fila 0 fuera del resaltado.
    std::string out = curRowFrame("hello", 20, 1);
    CHECK(!(out.find("\x1b[38;2;212;212;212m\x1b[48;2;58;58;58m") != std::string::npos));
    CHECK_EQ(rowText(out, 1), "hello");
}

TEST(rline_tilde_row_never_highlighted) {
    // Una fila "~" (fuera del documento) nunca lleva el resaltado de fila.
    Document doc; doc.restore({"hello"});
    Viewport vp; vp.top = 0; vp.height = 3; vp.width = 20;
    Cursor cur; cur.line = 0; cur.col = 0;
    TtyRenderer r;
    
    std::string out = r.buildScreen(doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion), std::nullopt);
    CHECK(out.find(std::string("\x1b[38;2;212;212;212m\x1b[48;2;58;58;58m") + "hello") != std::string::npos);
    // Las filas 1 y 2 son "~" de relleno: jamas llevan el estilo de fila.
    CHECK(!(out.find(std::string("\x1b[38;2;212;212;212m\x1b[48;2;58;58;58m") + "~") != std::string::npos));
}
