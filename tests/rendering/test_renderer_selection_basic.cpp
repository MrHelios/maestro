// Seleccion de texto en el frame ANSI (buildScreen puro).
// Prefijo de tests: rsel_
//
// Resumen:
//   Verifica como el renderer pinta la seleccion con video inverso y como
//   normaliza los rangos antes de dibujar. Cubre seleccion ASCII de una y
//   varias lineas, direccion inversa, seleccion vacia, bordes parciales,
//   clamp al fin de linea y filas vacias atravesadas.
//
// Casos que cubre:
//   - sin seleccion / seleccion de una linea / seleccion multilinea;
//   - seleccion hacia atras (cursor < anchor);
//   - anchor == position y seleccion fuera del largo de la linea;
//   - filas vacias cruzadas (marca del salto, inicio, fin y colapsada).
//
// Invariantes:
//   - el tramo invertido es exactamente el rango solicitado (ni un caracter
//     de mas ni de menos);
//   - adelante y atras producen la MISMA secuencia ANSI;
//   - una seleccion vacia no invierte nada;
//   - una fila vacia atravesada se marca completa (espacios invertidos) y sin
//     simbolos visibles;
//   - el gutter no forma parte de la seleccion.

#include "test_framework.h"
#include "helpers/renderer_test_fixtures.h"

using namespace renderertest;

// renderizado visual de la seleccion
// El renderer marca el texto seleccionado con video inverso (\x1b[7m ... \x1b[0m). 
// La direccion de la seleccion (hacia adelante o hacia atras)
// NO debe alterar el resultado visual.
TEST(rsel_no_selection) {
    std::string out = frame({"hello world"}, std::nullopt);

    // Sin seleccion no debe haber video inverso envolviendo al texto
    // del documento. (La barra de estado siempre usa video inverso,
    // por eso comprobamos que el texto en si no este "invertido".)
    CHECK(!(out.find(ANSI_INV "hello") != std::string::npos));
    CHECK(out.find("hello world") != std::string::npos);
}

// Seleccion [0,5) de "hello world" -> "hello" en video inverso.
TEST(rsel_single_line_selection) {
    std::string out = frame({"hello world"}, selAt({0, 0}, {0, 5}));
    CHECK(out.find(ANSI_INV "hello" ANSI_RESET) != std::string::npos);
    CHECK(out.find(" world") != std::string::npos);
}

// Seleccion desde (0,0) hasta (2,2) sobre:
//   hello
//   world
//   foo
// Debe invertir "hello", "world" y "fo".
TEST(rsel_multiline_selection) {
    std::string out = frame({"hello", "world", "foo"}, selAt({0, 0}, {2, 2}));
    CHECK(out.find(ANSI_INV "hello" ANSI_RESET) != std::string::npos);
    CHECK(out.find(ANSI_INV "world" ANSI_RESET) != std::string::npos);
    CHECK(out.find(ANSI_INV "fo" ANSI_RESET) != std::string::npos);
    CHECK(out.find("o\r\n") != std::string::npos); // el resto de "foo" sin invertir
}

// Mismo rango pero seleccionado "hacia atras" (cursor < anchor).
TEST(rsel_reverse_direction) {
    std::string out = frame({"hello world"}, selAt({0, 5}, {0, 0}));
    // El resultado visual debe ser identico al de una seleccion hacia
    // delante: el renderer normaliza antes de dibujar.
    CHECK(out.find(ANSI_INV "hello" ANSI_RESET) != std::string::npos);
    CHECK(out.find(" world") != std::string::npos);
}

// anchor == position: no hay texto seleccionado.
TEST(rsel_empty_selection) {
    std::string out = frame({"hello world"}, selAt({0, 2}, {0, 2}));
    CHECK(!(out.find(ANSI_INV "hello") != std::string::npos));
    CHECK(out.find("hello world") != std::string::npos);
}

// Seleccion dentro de una linea: solo la parte media queda invertida.
TEST(rsel_partial_line_edges) {
    std::string out = frame({"hello world"}, selAt({0, 6}, {0, 9}));
    CHECK(!(out.find(ANSI_INV "hello") != std::string::npos));
    CHECK(out.find(ANSI_INV "wor" ANSI_RESET) != std::string::npos);
    CHECK(out.find("hello ") != std::string::npos);
    CHECK(out.find("ld") != std::string::npos);
}

// Seleccion que termina mas alla del largo de la linea: se achica
// al final real de la linea sin corromper el render.
TEST(rsel_clamps_to_line_end) {
    std::string out = frame({"abc"}, selAt({0, 1}, {0, 99}));
    CHECK(out.find(ANSI_INV "bc" ANSI_RESET) != std::string::npos);
    CHECK(out.find("a") != std::string::npos);
}

TEST(rsel_empty_line_marks_crossed_line_break) {
    // Atravesar una fila VACIA con la seleccion la marca sin ningun
    // simbolo: la fila completa se pinta en video inverso (espacios).
    std::string out = frame({"a", "", "b"}, selAt({0, 0}, {2, 1}));
    CHECK(out.find(std::string(ANSI_INV) + " ") != std::string::npos);
    CHECK(!(out.find(ANSI_INV + std::string("\xc2\xb6")) != std::string::npos));
    CHECK_EQ(plainRow(out, 1).substr(0, 8), "     2  ");
    // Las filas con texto se seleccionan como siempre.
    CHECK(out.find(std::string(ANSI_INV) + "a" + ANSI_RESET) != std::string::npos);
    CHECK(out.find(std::string(ANSI_INV) + "b" + ANSI_RESET) != std::string::npos);
}

TEST(rsel_empty_line_not_in_selection_no_mark) {
    // La fila vacia no cae dentro de la seleccion: sin marca alguna.
    std::string out = frame({"a", "", "b"}, selAt({0, 0}, {0, 1}));
    CHECK(!(out.find(std::string(ANSI_INV) + " ") != std::string::npos));
    CHECK_EQ(plainRow(out, 1), "     2  ");
}

TEST(rsel_empty_line_collapsed_no_mark) {
    // anchor == position en la fila vacia: nada seleccionado, sin marca y
    // la fila queda limpia.
    std::string out = frame({"a", "", "b"}, selAt({1, 0}, {1, 0}));
    CHECK(!(out.find(std::string(ANSI_INV) + " ") != std::string::npos));
    CHECK_EQ(plainRow(out, 1), "     2  ");
}

TEST(rsel_empty_line_as_end_no_mark) {
    // La seleccion termina en el INICIO de la fila vacia: su salto no quedo
    // incluido, asi que no se marca.
    std::string out = frame({"a", "", "b"}, selAt({0, 1}, {1, 0}));
    CHECK(!(out.find(std::string(ANSI_INV) + " ") != std::string::npos));
    CHECK_EQ(plainRow(out, 1), "     2  ");
}

TEST(rsel_empty_line_as_start_marks) {
    // La seleccion ARRANCA en la fila vacia y cruza hacia abajo: su salto
    // queda incluido y se marca en video inverso, sin simbolo.
    std::string out = frame({"a", "", "b"}, selAt({1, 0}, {2, 1}));
    CHECK(out.find(std::string(ANSI_INV) + " ") != std::string::npos);
    CHECK(!(out.find(ANSI_INV + std::string("\xc2\xb6")) != std::string::npos));
    CHECK_EQ(plainRow(out, 1).substr(0, 8), "     2  ");
}
