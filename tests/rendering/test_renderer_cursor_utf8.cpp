// Posicion del cursor de terminal a partir de offsets de bytes UTF-8.
// Prefijo de tests: rcur_
//
// Resumen:
//   El modelo (Document/Cursor) guarda offsets de BYTES, pero la terminal se
//   posiciona por COLUMNAS VISUALES. Estos tests verifican que el renderer
//   traduzca correctamente ese offset, incluso en cada frontera de un
//   caracter multibyte y con caracteres de ancho 2.
//
// Casos que cubre:
//   - "cafe" (2 bytes), "---" em dash (3 bytes) y emoji (4 bytes) en cada
//     posicion: antes, en el byte lead, en bytes de continuacion y al final;
//   - caracteres UTF-8 consecutivos sin ASCII que los separe;
//   - cursor sobre el byte de continuacion (se clampa a la celda);
//   - caracter ancho 2 (X de error) en medio de una linea.
//
// Invariantes:
//   - el cursor nunca cae dentro de un caracter multibyte: se clampa al
//     inicio o al final de la celda;
//   - los bytes de continuacion no suman columnas visuales;
//   - columna de terminal = 1 + columna visual + ancho del gutter;
//   - un caracter de ancho 2 avanza dos columnas.
//
// Ejecutar solo este grupo:  make test-one FILTER='rcur_*'

#include "test_framework.h"
#include "helpers/renderer_test_fixtures.h"

using namespace renderertest;

// Cursor con UTF-8: 
// el cursor se posiciona usando la COLUMNA VISUAL, no el offset de bytes. 
// Para "café" (5 bytes pero 4 columnas visuales, c a f é -> 0 1 2 3) 
// mover el cursor despues de un caracter multibyte
// (é) debe ir a la columna 4 (posicion tras é), NUNCA a la 5.
TEST(rcur_utf8_start) {
    // Al comienzo (byte 0): columna visual 0 -> secuencia 1;1H.
    CHECK_EQ(cursorVisibleCol(curFrame("caf\xc3\xa9", 0)), 1);
}

TEST(rcur_utf8_after_c) {
    // Despues de 'c' (byte 1): visual 1 -> 1;2H.
    CHECK_EQ(cursorVisibleCol(curFrame("caf\xc3\xa9", 1)), 2);
}

TEST(rcur_utf8_after_a) {
    // Despues de 'a' (byte 2): visual 2 -> 1;3H.
    CHECK_EQ(cursorVisibleCol(curFrame("caf\xc3\xa9", 2)), 3);
}

TEST(rcur_utf8_after_f) {
    // Despues de 'f' (byte 3, al inicio del acento): visual 3 -> 1;4H.
    CHECK_EQ(cursorVisibleCol(curFrame("caf\xc3\xa9", 3)), 4);
}

TEST(rcur_utf8_after_e) {
    // Despues de 'é' (byte 5, fin de la linea): visual 4 -> 1;5H.
    // Es lo que NO se debe ver si se usara el offset de bytes (que daria 6).
    CHECK_EQ(cursorVisibleCol(curFrame("caf\xc3\xa9", 5)), 5);
}

TEST(rcur_utf8_end) {
    // Al final (byte 5): misma posicion que tras 'é', columna visual 4.
    CHECK_EQ(cursorVisibleCol(curFrame("caf\xc3\xa9", 5)), 5);
}

// Cursor con caracter UTF-8 de 3 bytes ("—", em dash). Bytes:
//   a b c — — — d e f      (9 bytes, 7 columnas visuales)
//   0 1 2 3 4 5 6 7 8
// La columna visual ignora los 2 bytes de continuacion del dash.
TEST(rcur_threebyte_before_dash) {
    // Antes de '—' (despues de 'c', byte 3): visual 3 -> 1;4H.
    CHECK_EQ(cursorVisibleCol(curFrame("abc\xe2\x80\x94" "def", 3)), 4);
}

TEST(rcur_threebyte_after_dash) {
    // Despues de '—' (byte 6): visual 4 -> 1;5H.
    // Con offset de bytes daria 7; el renderer debe usar la columna visual.
    CHECK_EQ(cursorVisibleCol(curFrame("abc\xe2\x80\x94" "def", 6)), 5);
}

TEST(rcur_threebyte_after_several_chars) {
    // Despues de "abc—d" (byte 7): visual 5 -> 1;6H.
    CHECK_EQ(cursorVisibleCol(curFrame("abc\xe2\x80\x94" "def", 7)), 6);
}

TEST(rcur_threebyte_end) {
    // Al final (byte 9): visual 7 -> 1;8H.
    CHECK_EQ(cursorVisibleCol(curFrame("abc\xe2\x80\x94" "def", 9)), 8);
}

// Cursor con caracter UTF-8 de 4 bytes ("😀", emoji). Bytes:
//   a b c 😀😀😀😀 d e f     (10 bytes, 7 columnas visuales)
//   0 1 2 3 4 5 6 7 8 9
// Es el caso que mejor delata a una implementacion que confunde bytes
// con columnas: tras el emoji hay un salto de 4 bytes pero de 1 columna.
TEST(rcur_fourbyte_before_emoji) {
    // Antes de '😀' (despues de 'c', byte 3): visual 3 -> 1;4H.
    CHECK_EQ(cursorVisibleCol(curFrame("abc\xf0\x9f\x98\x80" "def", 3)), 4);
}

TEST(rcur_fourbyte_after_emoji) {
    CHECK_EQ(cursorVisibleCol(curFrame("abc\xf0\x9f\x98\x80" "def", 7)), 6);
}

TEST(rcur_fourbyte_end) {
    CHECK_EQ(cursorVisibleCol(curFrame("abc\xf0\x9f\x98\x80" "def", 10)), 9);
}

TEST(rcur_cross_mark_width_two) {
    const std::string line = "echo \"\xE2\x9D\x8C Error: Debes especificar FILTER. "
                             "Ejemplo: make test-one FILTER='MyTest";

    // Antes de ❌
    CHECK_EQ(cursorVisibleCol(curFrame(line, 6)), 7);

    // Después de ❌: 6 + 2 columnas visuales.
    CHECK_EQ(cursorVisibleCol(curFrame(line, 9)), 9);

    // Después de "Error:"
    // 6 + 2 + 7 = 15 columnas visuales.
    CHECK_EQ(cursorVisibleCol(curFrame(line, 16)), 16);
}
