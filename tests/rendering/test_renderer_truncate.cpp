// Truncado horizontal del contenido por columnas visuales.
// Prefijo de tests: rtrunc_
//
// Resumen:
//   Cuando el area de texto es mas angosta que la linea, el renderer recorta
//   por columnas visuales. Estos tests fijan la regla de corte y verifican
//   que nunca se parta un caracter UTF-8.
//
// Casos que cubre:
//   - texto ASCII recortado a un ancho menor;
//   - "cafe" justo antes y justo despues del acento;
//   - anchos alrededor de un em dash y de un emoji (3 y 4 bytes);
//   - barrido de TODOS los anchos posibles sobre lineas ASCII/2B/3B/4B.
//
// Invariantes:
//   - la salida del truncado es siempre UTF-8 valido;
//   - el ancho visible resultante nunca supera el ancho pedido;
//   - si un caracter no entra completo, se omite entero (no se parte);
//   - pedir un ancho mayor que la linea devuelve la linea intacta.

#include "test_framework.h"
#include "helpers/renderer_test_fixtures.h"

using namespace renderertest;

// "abcdef" recortado a 3 columnas.
TEST(rtrunc_line_to_ascii_width) {
    CHECK_EQ(textRow("abcdef", 3), "abc");
    CHECK(validUtf8(textRow("abcdef", 3)));
}

TEST(rtrunc_cafe_just_before_e) {
    // "café" con ancho 3: termina justo antes del acento. No debe dejar
    // un byte suelto del acento.
    CHECK_EQ(textRow("caf\xc3\xa9", 3), "caf");
    CHECK(validUtf8(textRow("caf\xc3\xa9", 3)));
}

TEST(rtrunc_cafe_includes_e) {
    // "café" con ancho 4: el acento entra completo, 2 bytes intactos.
    CHECK_EQ(textRow("caf\xc3\xa9", 4), "caf\xc3\xa9");
    CHECK(validUtf8(textRow("caf\xc3\xa9", 4)));
}

// "abc—def" con anchos alrededor del "—": 
// cols caben contiguos o el corte queda en limite de caracter, nunca partido.
TEST(rtrunc_dash_around_em_dash) {
    struct {
        int w;
        const char* expect;
    }
    
    cases[] = {
        {3, "abc"},
        {4, "abc\xe2\x80\x94" ""},   // justo despues del "—"
        {5, "abc\xe2\x80\x94" "d"},
        {6, "abc\xe2\x80\x94" "de"},
    };
    
    for (const auto& cs : cases) {
        CHECK(validUtf8(textRow("abc\xe2\x80\x94" "def", cs.w)));
        CHECK_EQ(textRow("abc\xe2\x80\x94" "def", cs.w), cs.expect);
    }
}

TEST(rtrunc_emoji_around) {
    struct { 
        int w;
        const char* expect;
    }
    
    cases[] = {
        {3, "abc"},
        {4, "abc\xf0\x9f\x98\x80" ""},
        {5, "abc\xf0\x9f\x98\x80" ""},
        {6, "abc\xf0\x9f\x98\x80" "d"},
    };
    
    for (const auto& cs : cases) {
        CHECK(validUtf8(textRow("abc\xf0\x9f\x98\x80" "def", cs.w)));
        CHECK_EQ(textRow("abc\xf0\x9f\x98\x80" "def", cs.w), cs.expect);
    }
}

// Invariante global: 
// para cualquier ancho, recortar la linea nunca
// produce UTF-8 invalido y el resultado respeta el limite de columnas.
TEST(rtrunc_never_splits_multibyte_any_width) {
    const std::string lines[] = {
        "abcdef",
        "caf\xc3\xa9",
        "abc\xe2\x80\x94" "def",
        "abc\xf0\x9f\x98\x80" "def",
    };
    
    for (const std::string& line : lines) {
        int col = 0;
        for (unsigned char c : line) if ((c & 0xC0) != 0x80) col++;
        const int total = col;
        for (int w = 1; w <= total + 3; ++w) {
            std::string row = textRow(line, w);
            CHECK(validUtf8(row));

            col = 0;
            for (unsigned char c : row) if ((c & 0xC0) != 0x80) col++;
            CHECK(col <= w);
        }
    }
}
