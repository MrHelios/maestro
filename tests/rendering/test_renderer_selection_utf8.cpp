// Seleccion con UTF-8: offsets de bytes traducidos a columnas visuales.
// Prefijo de tests: rutf8_
//
// Resumen:
//   Integra seleccion y UTF-8. Los offsets del Selection son de bytes, pero
//   el bloque invertido debe empezar en el byte lead de un caracter y
//   terminar en una frontera de caracter. Cubre una linea, varias lineas y
//   la posicion final del cursor.
//
// Casos que cubre:
//   - seleccion de "cafe" (acento 2B), em dash (3B) y emoji (4B);
//   - rangos parciales y direccion inversa;
//   - seleccion multilinea con lineas intermedias completas;
//   - seleccion que empieza y termina a mitad de linea;
//   - cursor sobre el byte de continuacion de un acento;
//   - cursor tras cada caracter de una mezcla 3B+4B.
//
// Invariantes:
//   - el bloque invertido empieza en un byte lead y nunca deja un byte de
//     continuacion suelto;
//   - adelante y atras producen exactamente el mismo frame;
//   - fuera del tramo invertido, la fila del cursor conserva su estilo;
//   - el cursor en un byte de continuacion se clampa al final de la celda.

#include "test_framework.h"
#include "helpers/renderer_test_fixtures.h"

using namespace renderertest;

TEST(rutf8_cafe_c) {
    std::string out = frame({cafe}, selAt({0, 0}, {0, 1}));
    CHECK(contains(out, ANSI_INV "c" ANSI_RESET));
    // El resto ("afé") queda sin invertir.
    CHECK(!contains(out, ANSI_INV "f"));
}

TEST(rutf8_cafe_e) {
    std::string out = frame({cafe}, selAt({0, 3}, {0, 5}));
    CHECK(contains(out, ANSI_INV "\xc3\xa9" ANSI_RESET));
    CHECK(!contains(out, ANSI_INV "a"));
}

TEST(rutf8_cafe_fe) {
    std::string out = frame({cafe}, selAt({0, 2}, {0, 5}));
    CHECK(contains(out, ANSI_INV "f\xc3\xa9" ANSI_RESET));
    CHECK(!contains(out, ANSI_INV "a\xc3\xa9"));
}

TEST(rutf8_cafe_all) {
    std::string out = frame({cafe}, selAt({0, 0}, {0, 5}));
    CHECK(contains(out, ANSI_INV "caf\xc3\xa9" ANSI_RESET));
}

TEST(rutf8_dash_only) {
    // Solo el "—" (bytes 3..5, una columna visual 3).
    std::string out = frame({dash}, selAt({0, 3}, {0, 6}));
    CHECK(contains(out, ANSI_INV "\xe2\x80\x94" ANSI_RESET));
    CHECK(!contains(out, ANSI_INV "c\xe2\x80\x94"));
}

TEST(rutf8_dash_cdashd) {
    // "c—d": empieza en 'c' (byte 2, col 2) y termina tras 'd' (byte 7, col 5).
    std::string out = frame({dash}, selAt({0, 2}, {0, 7}));
    CHECK(contains(out, ANSI_INV "c\xe2\x80\x94" "d" ANSI_RESET));
}

TEST(rutf8_dash_across) {
    // Desde antes del "—" hasta despues: empieza al inicio (byte 0) y
    // termina tras el "—" (byte 6, col 4).
    std::string out = frame({dash}, selAt({0, 0}, {0, 6}));
    CHECK(contains(out, ANSI_INV "abc\xe2\x80\x94" ANSI_RESET));
}

TEST(rutf8_emoji_only) {
    // Solamente el "😀" (bytes 3..6, una columna visual 3).
    std::string out = frame({emoji}, selAt({0, 3}, {0, 7}));
    CHECK(contains(out, ANSI_INV "\xf0\x9f\x98\x80" ANSI_RESET));
    CHECK(!contains(out, ANSI_INV "c\xf0\x9f\x98\x80"));
}

TEST(rutf8_reverse_same_as_forward) {
    // Hacia adelante: anchor=byte 3 (tras 'c'), position=byte 7 (fin).
    std::string fwd = frame({abcedef}, selAt({0, 3}, {0, 7}));
    // Hacia atras: misma seleccion, cursor a la izquierda del anchor.
    std::string rev = frame({abcedef}, selAt({0, 7}, {0, 3}));

    // Ambos deben invertir exactamente "éde".
    CHECK(contains(fwd, ANSI_INV "\xc3\xa9" "de" ANSI_RESET));
    CHECK(contains(rev, ANSI_INV "\xc3\xa9" "de" ANSI_RESET));
    // Y el resultado visual completo debe ser identico.
    CHECK_EQ(fwd, rev);
}

// Seleccionar hacia atras "éde" completo no debe partir el acento:
// el bloque invertido empieza en el lead byte y lleva el "é" entero.
TEST(rutf8_reverse_inverts_whole_multibyte) {
    std::string rev = frame({abcedef}, selAt({0, 7}, {0, 3}));
    // El bloque invertido es exactamente "éde" (los 2 bytes del "é" y "de").
    CHECK(contains(rev, ANSI_INV "\xc3\xa9" "de" ANSI_RESET));
    // No debe invertir un byte suelto del "é" (p.ej. solo el continuacion).
    CHECK(!contains(rev, ANSI_INV "\xa9" "de" ANSI_RESET));
}

// Seleccion MULTILINEA con UTF-8. Documento de 3 lineas:
//   l0: "hola café"
//   l1: "mañana — test"     (ñ y — son UTF-8)
//   l2: "😀 mundo"          (😀 es UTF-8 de 4 bytes)
TEST(rutf8_within_one_line) {
    // Seleccion dentro de una sola linea: solo "café" en l0 queda invertido.
    std::vector<std::string> lines = {"hola café","mañana — test","😀 mundo"};
    std::string out = frame(lines, selAt({0, 5}, {0, 10}));
    CHECK(contains(out, ANSI_INV "café" ANSI_RESET));
    // "hola " queda sin invertir.
    CHECK(!contains(out, ANSI_INV "hola "));
}

// Desde el inicio de l0 (ASCII) hasta "mañana —" en l1 
// (termina en el guion UTF-8). 
// l0 entera queda invertida; l1 hasta el "—".
TEST(rutf8_from_ascii_to_utf8) {
    std::vector<std::string> lines = {"hola café","mañana — test","unused"};
    std::string out = frame(lines, selAt({0, 0}, {1, 10}));
    CHECK(contains(out, ANSI_INV "hola café" ANSI_RESET));
    CHECK(contains(out, ANSI_INV "mañana —" ANSI_RESET));
}

// Desde "café" (l0) pasando por toda l1 hasta "😀" (l2)
// atraviesa café, ñ, — y 😀 en varias lineas.
TEST(rutf8_line_to_another) {
    std::vector<std::string> lines = {"hola café","mañana — test","😀 mundo"};
    std::string out = frame(lines, selAt({0, 5}, {2, 4}));
    // l0: desde "café" al final.
    CHECK(contains(out, ANSI_INV "café" ANSI_RESET));
    // l1: linea intermedia, entera.
    CHECK(contains(out, ANSI_INV "mañana — test" ANSI_RESET));
    // l2: solo "😀", dejando " mundo" sin invertir.
    CHECK(contains(out, ANSI_INV "😀" ANSI_RESET));
    CHECK(!contains(out, ANSI_INV "😀 mundo"));
}

// Seleccion MULTILINEA que empieza en MITAD de la primera linea y termina en MITAD de la tercera.
// Es el caso mas propenso a errores de offset byte/columna:
// los cortes de cada linea estan pegados a caracteres UTF-8 (é, ñ, —). 
// Documento:
//   l0: "café"      (é = \xc3\xa9, 5 bytes / 4 cols)
//   l1: "mañana"    (ñ = \xc3\xb1, 6 bytes / 5 cols)
//   l2: "— mundo"   (— = \xe2\x80\x94, 9 bytes / 7 cols)
// Seleccion de (l0,byte 1) a (l2,byte 5): empieza tras la 'c' de "café" y
// termina tras "m" de "mundo" (a medio camino de la tercera linea).
//   bytes:  c a f é         -> [1,5) = "afé"
//   mañana                  -> linea intermedia, completa
//   — m u n d o             -> [0,5) = "— m"
TEST(rutf8_mid_first_to_mid_third) {
    const std::vector<std::string> lines = {"café","mañana","— mundo"};
    std::string out = frame(lines, selAt({0, 1}, {2, 5}));

    // l0: la 'c' queda sin invertir 
    // (pero con el estilo de "fila actual", que se cierra con reset antes del bloque invertido), 
    // "afé" (bytes 1..5, incl. é) invertido.
    CHECK(contains(out, "c" ANSI_RESET ANSI_INV "afé" ANSI_RESET));
    CHECK(!contains(out, ANSI_INV "café"));
    // l1: linea intermedia invertida entera.
    CHECK(contains(out, ANSI_INV "mañana" ANSI_RESET));
    // l2: "— m" (bytes 0..4, incl. — de 3 bytes) invertido, "undo" no.
    CHECK(contains(out, ANSI_INV "— m" ANSI_RESET));
    CHECK(contains(out, "undo"));
    CHECK(!contains(out, ANSI_INV "— mundo"));
}

// Misma seleccion "hacia atras" (cursor < anchor): 
// el render normaliza y el resultado visual es identico al de la direccion adelante.
TEST(rutf8_mid_first_to_mid_third_reverse) {
    const std::vector<std::string> lines = {"café","mañana","— mundo"};
    std::string fwd = frame(lines, selAt({0, 1}, {2, 5}));
    std::string rev = frame(lines, selAt({2, 5}, {0, 1}));
    CHECK_EQ(fwd, rev);
}

TEST(rutf8_cafe_accent) {
    // "café" = c,a,f,é (bytes 3..5). Seleccionar solo [é] (3..5).
    // Visualmente: "caf" sin invertir + "é" invertido; cursor tras "é"
    // (byte 5) en la columna visual 4 -> col terminal 5.
    std::string out = selCurFrame("caf\xc3\xa9", 5, selAt({0, 3}, {0, 5}));

    // No corta bytes: el bloque es el "é" completo, no un byte suelto.
    CHECK(contains(out, ANSI_INV "\xc3\xa9" ANSI_RESET));
    // Empieza DESPUES de "caf" (que no esta invertido; lleva el estilo de
    // "fila actual", cerrado con reset antes del bloque invertido).
    CHECK(contains(out, "caf" ANSI_RESET ANSI_INV));
    CHECK(!contains(out, ANSI_INV "caf"));
    // Columna final del cursor: tras é (visual 4) -> 1;5H.
    CHECK_EQ(cursorVisibleCol(out), 5);
}

TEST(rutf8_cafe_accent_cursor_break_pos) {
    // Cursor en el byte de continuación del é. El renderer no debe
    // dibujarlo dentro de la celda UTF-8: lo clampa al final de la celda.
    std::string out = selCurFrame("caf\xc3\xa9", 4, std::nullopt);
    CHECK_EQ(cursorVisibleCol(out), 4);
}

TEST(rutf8_mixed_em_dash_emoji) {
    // "abc—😀def": a,b,c (0..3), — (3..6, 3 bytes), 😀 (6..10, 4 bytes),
    // d,e,f (10..13). Seleccionar [3..10) = "—😀" completo.
    // Columnas visuales: abcd=0,1,2,3 ; —=4 ; 😀=5 ; def=6,7,8.
    const std::string line = "abc\xe2\x80\x94\xf0\x9f\x98\x80" "def";
    std::string out = selCurFrame(line, 10, selAt({0, 3}, {0, 10}));
    CHECK(contains(out, ANSI_INV "\xe2\x80\x94\xf0\x9f\x98\x80" ANSI_RESET));
    CHECK(contains(out, "abc" ANSI_RESET ANSI_INV));
    CHECK(contains(out, std::string(ANSI_RESET) + kCurrentLineStyle + "def"));
    CHECK(!contains(out, ANSI_INV "abc"));
    CHECK(!contains(out, ANSI_INV "def"));
    CHECK_EQ(cursorVisibleCol(out), 7);
}

TEST(rutf8_mixed_start_only) {
    // Seleccionar solo el em dash [3..6): "—" invertido, emoji sin tocar.
    const std::string line = "abc\xe2\x80\x94\xf0\x9f\x98\x80" "def";
    std::string out = selCurFrame(line, 6, selAt({0, 3}, {0, 6}));

    CHECK(contains(out, ANSI_INV "\xe2\x80\x94" ANSI_RESET));
    CHECK(!contains(out, ANSI_INV "\xe2\x80\x94\xf0\x9f\x98\x80"));
    CHECK(!contains(out, ANSI_INV "\xf0\x9f\x98\x80"));  // emoji no invertido
    CHECK_EQ(cursorVisibleCol(out), 5);   // tras — (visual 4) -> 1;5H
}

TEST(rutf8_mixed_reverse_direction) {
    // Misma seleccion "—😀" pero "hacia atras": visual identica.
    const std::string line = "abc\xe2\x80\x94\xf0\x9f\x98\x80" "def";
    std::string out = selCurFrame(line, 3, selAt({0, 10}, {0, 3}));

    CHECK(contains(out, ANSI_INV "\xe2\x80\x94\xf0\x9f\x98\x80" ANSI_RESET));
    CHECK(contains(out, "abc" ANSI_RESET ANSI_INV));
    CHECK(contains(out, std::string(ANSI_RESET) + kCurrentLineStyle + "def"));
    CHECK_EQ(cursorVisibleCol(out), 4);   // cursor en el anchor (byte 3)
}

TEST(rutf8_cursor_after_each_char) {
    const std::string line = "abc\xe2\x80\x94\xf0\x9f\x98\x80" "def";
    struct Case { int byte; int termCol; };
    Case cases[] = {{0, 1}, {2, 3}, {3, 4}, {6, 5}, {10, 7}, {12, 9}};
    for (const auto& c : cases) {
        std::string out = selCurFrame(line, c.byte, std::nullopt);
        CHECK_EQ(cursorVisibleCol(out), c.termCol);
    }
}
