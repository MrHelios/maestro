// Stress UTF-8: barridos exhaustivos y casos limite.
// Prefijo de tests: rstress_
//
// Resumen:
//   Barridos que recorren todas las posiciones y anchos posibles sobre
//   caracteres multibyte consecutivos, una mezcla extrema de anchos 1/2/3/4 y
//   los casos limite de linea vacia o de un solo caracter.
//
// Casos que cubre:
//   - caracteres consecutivos: "eeee", emoji x3, em dash x3;
//   - seleccion caracter por caracter, truncado en cada ancho y cursor al
//     final sobre esas cadenas;
//   - mezcla "a e - emoji b e - emoji c" (21 bytes / 9 columnas) en cada
//     posicion de cursor y en cada ancho de truncado;
//   - linea vacia, un unico caracter ASCII/2B/3B/4B y linea solo UTF-8.
//
// Invariantes:
//   - cada seleccion individual invierte exactamente su caracter (sin
//     mezclar al vecino);
//   - el truncado y el cursor respetan el limite de columnas en todo el
//     barrido;
//   - toda salida es UTF-8 valido;
//   - nunca se confunde "bytes" con "columnas".

#include "test_framework.h"
#include "helpers/renderer_test_fixtures.h"

using namespace renderertest;

// Seleccionar CADA caracter individual produce exactamente ese caracter invertido (y nunca mezcla el vecino). 
// col (byte offset) del caracter i es [i*nbytes, (i+1)*nbytes).
TEST(rstress_consecutive_selection_char_by_char) {
    for (const Consecutive& c : kConsecutive) {
        const std::string line = repeatChar(c, c.nchars);
        for (int i = 0; i < c.nchars; ++i) {
            const int from = i * c.nbytes;
            const int to = (i + 1) * c.nbytes;
            std::string out = frame({line}, selAt({0, from}, {0, to}));
            // El bloque invertido es exactamente el caracter i.
            CHECK(out.find(std::string(ANSI_INV) + c.utf8 + ANSI_RESET) != std::string::npos);
        }
    }
}

TEST(rstress_consecutive_truncate_each_position) {
    for (const Consecutive& c : kConsecutive) {
        const std::string line = repeatChar(c, c.nchars);
        int charW = (c.nbytes == 4 ? 2 : 1);
        int totalCols = c.nchars * charW;
        for (int w = 1; w <= totalCols; ++w) {
            std::string expect;
            int col = 0;
            for (int i = 0; i < c.nchars; ++i) {
                if (col + charW > w) break;
                expect += c.utf8;
                col += charW;
            }
            std::string row = utf8::truncate(line, w);
            CHECK_EQ(row, expect);
            CHECK(validUtf8(row));
            CHECK(utf8::columnOf(row, static_cast<int>(row.size())) <= w);
        }
    }
}

TEST(rstress_consecutive_cursor_at_end) {
    for (const Consecutive& c : kConsecutive) {
        const std::string line = repeatChar(c, c.nchars);
        int totalCols = utf8::columnOf(line, static_cast<int>(line.size()));
        CHECK_EQ(cursorVisibleCol(curFrame(line, static_cast<int>(line.size()))),
                 totalCols + 1);
    }
}

TEST(rstress_mixed_extreme_cursor_each_position) {
    struct Pos {
        int byteCol;
        int screenCol;
    }

    pos[] = {
        {0, 1},
        {1, 2},
        {3, 3},
        {6, 4},
        {10, 6},
        {11, 7},
        {13, 8},
        {16, 9},
        {20, 11},
        {21, 12},
    };

    for (const Pos& p : pos)
        CHECK_EQ(cursorVisibleCol(curFrame(kMix, p.byteCol)), p.screenCol);
}

TEST(rstress_mixed_extreme_truncate_each_width) {
    struct Tr { 
        int w;
        const char* expect;
    }
    
    tr[] = {
        {1, "a"},
        {2, "a\xc3\xa9"},
        {3, "a\xc3\xa9\xe2\x80\x94"},
        {4, "a\xc3\xa9\xe2\x80\x94"},
        {5, "a\xc3\xa9\xe2\x80\x94\xf0\x9f\x98\x80"},
        {6, "a\xc3\xa9\xe2\x80\x94\xf0\x9f\x98\x80" "b"},
        {7, "a\xc3\xa9\xe2\x80\x94\xf0\x9f\x98\x80" "b\xc3\xa9"},
        {8, "a\xc3\xa9\xe2\x80\x94\xf0\x9f\x98\x80" "b\xc3\xa9\xe2\x80\x94"},
        {10, "a\xc3\xa9\xe2\x80\x94\xf0\x9f\x98\x80" "b\xc3\xa9\xe2\x80\x94\xf0\x9f\x98\x80"},
        {11, kMix},
    };
    
    for (const Tr& t : tr) {
        std::string row = utf8::truncate(kMix, t.w);
        CHECK_EQ(row, t.expect);
        CHECK(validUtf8(row));
        CHECK(utf8::columnOf(row, static_cast<int>(row.size())) <= t.w);
    }
}

TEST(rstress_edge_empty_line) {
    const std::string line = "";
    // Una linea vacia: 0 columnas, cursor en la columna visual 0 -> 1;1H.
    CHECK_EQ(cursorVisibleCol(curFrame(line, 0)), 1);
    // Truncar una linea vacia a cualquier ancho deja vacio.
    CHECK_EQ(renderRow(line, 0), "");
    CHECK_EQ(renderRow(line, 5), "");
    CHECK(validUtf8(renderRow(line, 5)));
}

TEST(rstress_edge_single_ascii) {
    const std::string line = "a";
    CHECK_EQ(cursorVisibleCol(curFrame(line, 1)), 2);       // fin -> col visual 1
    CHECK_EQ(renderRow(line, 0), "");
    CHECK_EQ(renderRow(line, 1), "a");                      // exactamente al final
    CHECK_EQ(renderRow(line, 5), "a");                      // mayor que el string
    CHECK(validUtf8(renderRow(line, 1)));
}

TEST(rstress_edge_single_two_byte) {
    const std::string line = "\xc3\xa9";                    // é
    CHECK_EQ(cursorVisibleCol(curFrame(line, 2)), 2);       // fin -> col visual 1
    CHECK_EQ(cursorVisibleCol(curFrame(line, 0)), 1);
    CHECK_EQ(renderRow(line, 0), "");
    CHECK_EQ(renderRow(line, 1), "\xc3\xa9");               // el char entero en 1 col
    CHECK_EQ(renderRow(line, 2), "\xc3\xa9");               // exactamente al final
    CHECK_EQ(renderRow(line, 9), "\xc3\xa9");               // mayor que el string
    CHECK(validUtf8(renderRow(line, 1)));
}

TEST(rstress_edge_single_three_byte) {
    const std::string line = "\xe2\x80\x94";                // —
    CHECK_EQ(cursorVisibleCol(curFrame(line, 3)), 2);
    CHECK_EQ(renderRow(line, 0), "");
    CHECK_EQ(renderRow(line, 1), "\xe2\x80\x94");           // 1 col, 3 bytes intactos
    CHECK_EQ(renderRow(line, 3), "\xe2\x80\x94");
    CHECK_EQ(renderRow(line, 7), "\xe2\x80\x94");
    CHECK(validUtf8(renderRow(line, 1)));
}

TEST(rstress_edge_single_four_byte) {
    const std::string line = "\xf0\x9f\x98\x80";
    CHECK_EQ(cursorVisibleCol(curFrame(line, 4)), 3);
    CHECK_EQ(renderRow(line, 0), "");
    CHECK_EQ(renderRow(line, 1), "\xf0\x9f\x98\x80");
    CHECK_EQ(renderRow(line, 2), "\xf0\x9f\x98\x80");
    CHECK_EQ(renderRow(line, 4), "\xf0\x9f\x98\x80");
    CHECK_EQ(renderRow(line, 6), "\xf0\x9f\x98\x80");
    CHECK(validUtf8(renderRow(line, 1)));
}

TEST(rstress_edge_all_utf8_only) {
    const std::string line = "\xe2\x80\x94\xc3\xa9\xf0\x9f\x98\x80";
    CHECK_EQ(utf8::columnOf(line, static_cast<int>(line.size())), 4);
    CHECK_EQ(cursorVisibleCol(curFrame(line, 9)), 5);
    CHECK_EQ(renderRow(line, 2), "\xe2\x80\x94\xc3\xa9");
    CHECK_EQ(renderRow(line, 1), "\xe2\x80\x94");
    CHECK_EQ(renderRow(line, 3), "\xe2\x80\x94\xc3\xa9\xf0\x9f\x98\x80");
    CHECK_EQ(renderRow(line, 4), line);
    CHECK_EQ(renderRow(line, 99), line);
    CHECK(validUtf8(renderRow(line, 2)));
}
