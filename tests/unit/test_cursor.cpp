#include <string>
#include <vector>

#include "test_framework.h"
#include "helpers/test_tty_renderer.h"

#include "app/Editor.h"
#include "document/Cursor.h"
#include "document/Document.h"
#include "layout/Viewport.h"
#include "rendering/Sink.h"

namespace {

// Sink capturador: retiene lo escrito para assertar el primer frame
// @TODO: esta funcion esta repetida
struct CaptureSink : public Sink {
    std::string data;
    bool writeStdout(const std::string& s) override {
        data += s;
        return true;
    };
};

// el cursor trabaja en BYTES, por lo tanto los movimientos del cursor 
// deben dejar el cursor siempre sobre el LEAD byte de un caracter o en el final de linea.
// NUNCA en un byte de continuacion (dentro de un caracter multibyte).
static void assertCursorValidUtf8(const Cursor& c, const Document& d) {
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
    const int len = d.lineLength(c.line);
    if (c.col == len) 
        return;                // final de linea: posicion valida

    const std::string& ln = d.lineAt(c.line);
    const unsigned char b = static_cast<unsigned char>(ln[c.col]);
    CHECK((b & 0xC0) != 0x80); // no debe caer dentro de un caracter multibyte
}

} // namespace

// ---------------------------------------------------------------------------
// MoveLeft
// ---------------------------------------------------------------------------

TEST(cursor_left_mid_line) {
    Document d;
    d.restore({"abc"});
    Cursor c;
    
    c.col = 1;
    c.moveLeft(d);
    CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_left_start_wraps_to_prev) {
    Document d;
    d.restore({"abcdef", "ghi"});
    Cursor c;
    
    c.line = 1;
    c.col = 0;
    c.moveLeft(d);
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 6);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_left_empty_doc) {
    Document d;
    Cursor c;
    
    c.moveLeft(d);
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_left_first_position_noop) {
    Document d;
    d.restore({"abc"});
    Cursor c;
    
    c.moveLeft(d);
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_left_wraps_from_empty_line) {
    Document d;
    d.restore({"abc", ""});
    Cursor c;

    c.line = 1;
    c.col = 0;
    c.moveLeft(d);
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 3);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_left_wraps_to_empty_line) {
    Document d;
    d.restore({"", "abc"});
    Cursor c;

    c.line = 1;
    c.col = 0;
    c.moveLeft(d);
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// ---------------------------------------------------------------------------
// MoveRight
// ---------------------------------------------------------------------------

TEST(cursor_right_mid_line) {
    Document d;
    d.restore({"abc"});
    Cursor c;
    
    c.col = 1;
    c.moveRight(d);
    CHECK_EQ(c.col, 2);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_right_end_wraps_to_next) {
    Document d;
    d.restore({"abc", "xyz"});
    Cursor c;
    
    c.line = 0;
    c.col = 3;
    c.moveRight(d);
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_right_wraps_to_empty_line) {
    Document d;
    d.restore({"abc", ""});
    Cursor c;

    c.line = 0;
    c.col = 3;
    c.moveRight(d);
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_right_wraps_from_empty_line) {
    Document d;
    d.restore({"", "abc"});
    Cursor c;

    c.line = 0;
    c.col = 0;
    c.moveRight(d);
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_right_empty_doc) {
    Document d;
    Cursor c;
    
    c.moveRight(d);
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_right_last_char_noop) {
    Document d;
    d.restore({"abc"});
    Cursor c;
    
    c.line = 0;
    c.col = 3;
    c.moveRight(d);
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 3);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// ---------------------------------------------------------------------------
// MoveUp / MoveDown
// ---------------------------------------------------------------------------

TEST(cursor_up_middle) {
    Document d;
    d.restore({"aaaa", "bb", "cccc"});
    Cursor c;
    
    c.line = 2;
    c.col = 3;
    c.moveUp(d);
    CHECK_EQ(c.line, 1);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_up_first_line_noop) {
    Document d;
    d.restore({"abc"});
    Cursor c;
    
    c.moveUp(d);
    CHECK_EQ(c.line, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_up_empty_doc) {
    Document d;
    Cursor c;
    
    c.moveUp(d);
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_up_shorter_line_clamps_and_remembers) {
    Document d;
    d.restore({"aaaaa", "bb", "aaaaa"});
    Cursor c;
    
    c.line = 2;
    for (int i = 0; i < 4; ++i)
        c.moveRight(d); // col y preferredCol pasan a 4
    CHECK_EQ(c.col, 4);
    
    c.moveUp(d); // -> linea 1, corta: se recorta a 2
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 2);
    
    c.moveUp(d); // -> linea 0, larga: recupera la columna preferida (4)
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 4);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_up_longer_line) {
    Document d;
    d.restore({"aaaa", "bb", "cccccc"});
    Cursor c;
    
    c.line = 2;
    c.moveRight(d); // preferredCol = 1
    c.moveUp(d);
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 1);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_down_middle) {
    Document d;
    d.restore({"aaaa", "bb", "cccc"});
    Cursor c;
    
    c.col = 1;
    c.moveDown(d);
    CHECK_EQ(c.line, 1);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_down_last_line_noop) {
    Document d;
    d.restore({"abc"});
    Cursor c;
    
    c.line = 0;
    c.moveDown(d);
    CHECK_EQ(c.line, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_down_empty_doc) {
    Document d;
    Cursor c;
    
    c.moveDown(d);
    CHECK_EQ(c.line, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// ---------------------------------------------------------------------------
// PreferredColumn
// ---------------------------------------------------------------------------

TEST(cursor_down_shorter_line_clamps_and_remembers) {
    Document d;
    d.restore({"aaaaa", "bb"});
    Cursor c;
    
    for (int i = 0; i < 4; ++i)
        c.moveRight(d); // preferredCol = 4
    c.moveDown(d); // -> linea 1 corta -> col 2
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 2);
    
    c.moveDown(d); // ya no hay mas
    CHECK_EQ(c.line, 1);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// Moverse horizontalmente debe actualizar la columna preferida, 
// de modo que la siguiente navegacion vertical 
// use la nueva posicion, no la anterior.
TEST(cursor_horizontal_move_updates_preferred_column) {
    Document d;
    d.restore({"aaaaa", "bb", "ccccc"});
    Cursor c;

    for (int i = 0; i < 4; ++i)
        c.moveRight(d); // preferredCol = col = 4
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 4);

    c.moveDown(d); // linea 1 corta, se clampa a col 2
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 2);

    c.moveLeft(d); // ahora la posicion deseada pasa a 1
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 1);

    c.moveDown(d); // linea 2 larga, usa la nueva preferredCol (1)
    CHECK_EQ(c.line, 2); CHECK_EQ(c.col, 1);

    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// Home actualiza la columna preferida a 0: el movimiento vertical
// siguiente apunta a principios de linea.
TEST(cursor_home_updates_preferred_column) {
    Document d;
    d.restore({"abcdef", "123456"});
    Cursor c;

    c.col = 5;
    c.moveHome();
    CHECK_EQ(c.col, 0);

    c.moveDown(d);
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 0);

    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// End lleva la columna preferida al final de linea: la navegacion
// vertical posterior busca ese final (clampandose si es mas corto).
TEST(cursor_end_updates_preferred_column) {
    Document d;
    d.restore({"abcdef", "12"});
    Cursor c;

    c.moveEnd(d);
    CHECK_EQ(c.col, 6);

    c.moveDown(d); // linea mas corta: clampa a 2
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 2);

    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// ---------------------------------------------------------------------------
// MoveHome
// ---------------------------------------------------------------------------

TEST(cursor_home_empty_line) {
    Document d;
    d.restore({"", "abc"});
    Cursor c;
    
    c.line = 1;
    c.col = 2;
    c.moveHome();
    CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_home_normal) {
    Document d;
    d.restore({"hola mundo"});
    Cursor c;
    
    c.col = 5;
    c.moveHome();
    CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_home_already_start) {
    Document d;
    d.restore({"abc"});
    Cursor c;
    
    c.moveHome();
    CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_home_at_end_line) {
    Document d;
    d.restore({"abc"});
    Cursor c;
    
    c.col = 3;
    c.moveHome();
    CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// ---------------------------------------------------------------------------
// MoveEnd
// ---------------------------------------------------------------------------

TEST(cursor_end_empty_line) {
    Document d;
    d.restore({"", "abc"});
    Cursor c;
    
    c.line = 1;
    c.col = 0;
    c.moveEnd(d);
    CHECK_EQ(c.col, 3);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_end_normal) {
    Document d;
    d.restore({"hola"});
    Cursor c;
    
    c.col = 2;
    c.moveEnd(d);
    CHECK_EQ(c.col, 4);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_end_from_start) {
    Document d;
    d.restore({"abcd"});
    Cursor c;
    
    c.moveEnd(d);
    CHECK_EQ(c.col, 4);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_end_already_end) {
    Document d;
    d.restore({"abcd"});
    Cursor c;
    
    c.col = 4;
    c.moveEnd(d);
    CHECK_EQ(c.col, 4);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// ---------------------------------------------------------------------------
// Consistencia tras muchas operaciones
// ---------------------------------------------------------------------------

TEST(cursor_consistent_after_navigation) {
    Document d;
    d.restore({"hola", "mundo", "cruel"});
    Cursor c;
    
    for (int i = 0; i < 200; ++i) {
        switch (i % 4) {
            case 0: c.moveLeft(d); break;
            case 1: c.moveRight(d); break;
            case 2: c.moveUp(d); break;
            case 3: c.moveDown(d); break;
        }
        CHECK(c.line >= 0);
        CHECK(c.col >= 0);
        CHECK(c.line < d.lineCount());
        CHECK(c.col <= d.lineLength(c.line));
    }
}

// Movimientos inversos deben devolver el cursor a la posicion original.
TEST(cursor_navigation_roundtrip) {
    Document d;
    d.restore({"abc", "def", "ghi"});
    Cursor c;

    c.col = 1;
    c.moveRight(d);
    c.moveRight(d);
    c.moveLeft(d);
    c.moveLeft(d);
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 1);

    c.moveDown(d);
    c.moveDown(d);
    c.moveUp(d);
    c.moveUp(d);
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 1);

    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// Simula el efecto de un backspace sobre el Document vía deleteCharAt directo (no vía Editor/Buffer)
// lo relevante es el clamp posterior.
TEST(cursor_clamp_after_backspace) {
    Document d;
    d.restore({"abcdef"});
    Cursor c;
    
    c.col = 6;
    c.clampToLine(d);
    CHECK_EQ(c.col, 6);
    
    d.deleteCharAt(0, 5);
    c.clampToLine(d);
    CHECK(c.col <= d.lineLength(0));
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// clampToLine solo corrige col dentro de la linea actual
// no toca line.
TEST(cursor_clamp_after_line_becomes_empty) {
    Document d;
    d.restore({"abc", "abcdef"});
    Cursor c;

    c.line = 1;
    c.col = 6;
    d.restore({"abc", ""});
    c.clampToLine(d);
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// clampToLine no modifica line, aunque la linea actual desaparezca:
// solo garantiza que col quede dentro de los limites de esa linea.
TEST(cursor_clamp_shorter_than_current_col) {
    Document d;
    d.restore({"abcdefgh"});
    Cursor c;

    c.line = 0;
    c.col = 7;
    d.restore({"ab"});
    c.clampToLine(d);
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 2);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// ---------------------------------------------------------------------------
// j/k: movimiento por bloques (palabras)
// ---------------------------------------------------------------------------

TEST(cursor_j_to_next_word_end) {
    Document d;
    d.restore({"uno dos tres"});
    Cursor c;
    
    c.line = 0;
    c.col = 0;              // inicio de "uno"
    c.moveToNextWord(d);    // fin de "uno" -> col 3
    CHECK_EQ(c.col, 3);
    
    c.moveToNextWord(d);    // fin de "dos"
    CHECK_EQ(c.col, 7);
    
    c.moveToNextWord(d);    // fin de "tres"
    CHECK_EQ(c.col, 12);
    
    c.moveToNextWord(d);    // ya no hay mas: se queda en EOF
    CHECK_EQ(c.col, 12);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_j_from_inside_word_to_its_end) {
    Document d;
    d.restore({"uno dos tres"});
    Cursor c;
    
    c.line = 0;
    c.col = 2;
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 3);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_j_from_separator_to_next_word_end) {
    Document d;
    d.restore({"uno dos tres"});
    Cursor c;
    
    c.line = 0;
    c.col = 3;
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 7);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_j_crosses_line_break) {
    Document d;
    d.restore({"uno dos", "tres cuatro"});
    Cursor c;
    
    c.line = 0;
    c.col = 3;              // el espacio tras "uno"
    c.moveToNextWord(d);    // fin de "dos" -> (0,7)
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 7);
    
    c.moveToNextWord(d);    // cruza el salto de linea -> fin de "tres" (1,4)
    CHECK_EQ(c.line, 1); CHECK_EQ(c.col, 4);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_j_empty_and_no_next_block) {
    Document d;
    d.restore({"abc"});
    Cursor c;
    
    c.line = 0;
    c.col = 3;              // EOF
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 3);
    
    c.col = 2;              // dentro del unico bloque
    c.moveToNextWord(d);    // fin de "abc" -> 3
    CHECK_EQ(c.col, 3);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_k_to_previous_word_start) {
    Document d;
    d.restore({"uno dos tres"});
    Cursor c;
    
    c.line = 0;
    c.col = 11;              // EOF, tras "tres"
    c.moveToPreviousWord(d); // inicio de "tres" -> col 8
    CHECK_EQ(c.col, 8);
    
    c.moveToPreviousWord(d); // inicio de "dos" -> col 4
    CHECK_EQ(c.col, 4);
    
    c.moveToPreviousWord(d); // inicio de "uno" -> col 0
    CHECK_EQ(c.col, 0);
    
    c.moveToPreviousWord(d); // no hay mas: se queda en 0
    CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_k_from_inside_word_to_its_start) {
    Document d;
    d.restore({"uno dos tres"});
    Cursor c;
    
    c.line = 0;
    c.col = 6;               // dentro de "dos"
    c.moveToPreviousWord(d); // inicio de "dos" -> col 4
    CHECK_EQ(c.col, 4);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_k_from_separator_to_previous_word_start) {
    Document d;
    d.restore({"uno dos tres"});
    Cursor c;
    
    c.line = 0;
    c.col = 4;               // el espacio tras "uno"
    c.moveToPreviousWord(d); // inicio de "uno" -> col 0
    CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_k_crosses_line_break) {
    Document d;
    d.restore({"uno dos", "tres cuatro"});
    Cursor c;
    
    c.line = 1;
    c.col = 0;               // inicio de linea 1, delante de "tres"
    c.moveToPreviousWord(d); // inicio de "dos" en la linea 0 -> (0,4)
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 4);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_k_empty_and_no_previous_block) {
    Document d;
    d.restore({"abc"});
    Cursor c;
    
    c.line = 0;
    c.col = 0;
    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 0);     // sin bloque anterior: se queda
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// Cruce de VARIAS lineas vacias
// j para adelante y k para atras deben atravesar los huecos sin quedarse clavados
// y sin aterrizar en una linea vacia.
TEST(cursor_j_crosses_empty_lines_forward) {
    Document d;
    d.restore({"uno", "", "", "dos"});
    Cursor c;
    
    c.line = 0;
    c.col = 3;              // fin de "uno"
    c.moveToNextWord(d);    // cruza 2 lineas vacias -> fin de "dos" (3,3)
    CHECK_EQ(c.line, 3); CHECK_EQ(c.col, 3);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_k_crosses_empty_lines_backward) {
    Document d;
    d.restore({"uno", "", "", "dos"});
    Cursor c;
    
    c.line = 3;
    c.col = 0;               // inicio de "dos"
    c.moveToPreviousWord(d); // cruza 2 lineas vacias -> inicio de "uno" (0,0)
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// Partir desde DENTRO de una linea vacia (bof === eof de esa linea): 
// no debe crashear y debe saltar al bloque adecuado de la linea vecina
TEST(cursor_j_from_inside_empty_line_forward) {
    Document d;
    d.restore({"uno", "", "dos"});
    Cursor c;
    
    c.line = 1;             // la linea vacia intermedia
    c.col = 0;
    c.moveToNextWord(d);    // -> fin de "dos" (2,3)
    CHECK_EQ(c.line, 2); CHECK_EQ(c.col, 3);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_k_from_inside_empty_line_backward) {
    Document d;
    d.restore({"uno", "", "dos"});
    Cursor c;
    
    c.line = 1;
    c.col = 0;
    c.moveToPreviousWord(d); // -> inicio de "uno" (0,0)
    CHECK_EQ(c.line, 0); CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_jk_utf8_no_split) {
    Document d;
    d.restore({"hola café mundo"});
    Cursor c;
    
    c.line = 0;
    c.col = 0;
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 4); // hola
    
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 10); // hola café
    
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 16); // hola café mundo

    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 11); // hola café (incluye el espacio posterior)
    
    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 5); // hola (incluye el espacio posterior)
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_jk_tab_is_separator) {
    Document d;
    d.restore({"uno\tdos"});
    Cursor c;
    
    c.line = 0;
    c.col = 0;
    c.moveToNextWord(d);    // fin de "uno" -> col 3 (antes del tab)
    CHECK_EQ(c.col, 3);
    
    c.moveToNextWord(d);    // fin de "dos" -> col 7
    CHECK_EQ(c.col, 7);
    
    c.moveToPreviousWord(d);// inicio de "dos" -> col 4
    CHECK_EQ(c.col, 4);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// ---------------------------------------------------------------------------
// j/k con GRUPOS de separadores (varios espacios entre palabras)
// ---------------------------------------------------------------------------

TEST(cursor_j_skips_groups_from_separator) {
    Document d;
    d.restore({"abc   def   ghi"});
    Cursor c;
    
    c.line = 0;
    c.col = 3;              // primer separador tras "abc"
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 9);     // fin de "def" -> cruzo el grupo 3-5
    
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 15);    // fin de "ghi" -> cruzo el grupo 9-11
    
    c.moveToNextWord(d);    // EOF: se queda
    CHECK_EQ(c.col, 15);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_j_skips_groups_from_word_start) {
    Document d;
    d.restore({"abc   def   ghi"});
    Cursor c;
    
    c.line = 0;
    c.col = 6;              // inicio de "def"
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 9);     // fin de "def"
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

TEST(cursor_k_skips_groups_of_separators) {
    Document d;
    d.restore({"abc   def   ghi"});
    Cursor c;
    
    c.line = 0;
    c.col = 15;
    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 12);    // inicio de "ghi" -> cruzo el grupo 9-11
    
    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 6);     // inicio de "def" -> cruzo el grupo 3-5
    
    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 0);     // inicio de "abc"
    
    c.moveToPreviousWord(d); // no hay previo: se queda
    CHECK_EQ(c.col, 0);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// j hacia delante y k hacia atras atraviesan los mismos grupos de
// separadores de forma simetrica. 
// Desde el FIN de un bloque, k va al COMIENZO de ese mismo bloque 
// desde el COMIENZO, k al bloque anterior.
TEST(cursor_jk_groups_of_separators_jk_roundtrip) {    
    Document d;
    d.restore({"abc   def   ghi"});
    Cursor c;
    
    c.line = 0;
    c.col = 3;               // primer separador tras "abc"
    c.moveToNextWord(d);     // fin de "def" (9)
    CHECK_EQ(c.col, 9);
    
    c.moveToPreviousWord(d); // inicio de "def" (6)
    CHECK_EQ(c.col, 6);
    
    c.moveToPreviousWord(d); // inicio de "abc" (0)
    CHECK_EQ(c.col, 0);
    
    c.moveToNextWord(d);     // fin de "abc" (3)
    CHECK_EQ(c.col, 3);
    
    c.moveToNextWord(d);     // fin de "def" (9)
    CHECK_EQ(c.col, 9);
    
    CHECK(c.line >= 0);
    CHECK(c.col >= 0);
    CHECK(c.line < d.lineCount());
    CHECK(c.col <= d.lineLength(c.line));
}

// ---------------------------------------------------------------------------
// UTF-8 en j/k: el cursor nunca cae dentro de un caracter multibyte
// ---------------------------------------------------------------------------

TEST(cursor_jk_utf8_em_dash) {
    Document d;
    d.restore({"uno — dos"});
    Cursor c;
    
    c.line = 0;
    c.col = 0;
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 3); // "uno"
    assertCursorValidUtf8(c, d);
    
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 7); // "uno —"
    assertCursorValidUtf8(c, d);
    
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 11); // "uno — dos"
    assertCursorValidUtf8(c, d);

    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 8); // "uno — "
    assertCursorValidUtf8(c, d);
    
    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 4); // "uno "
    assertCursorValidUtf8(c, d);
    
    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 0);
    assertCursorValidUtf8(c, d);
}

// "áéíóú": todo es multibyte y no hay separadores -> un unico bloque.
TEST(cursor_jk_utf8_all_multibyte_single_block) {
    Document d;
    d.restore({"áéíóú"});
    Cursor c;
    
    c.line = 0;
    c.col = 0;
    const int len = 10; // "áéíóú"
    c.moveToNextWord(d);
    CHECK_EQ(c.col, len);
    assertCursorValidUtf8(c, d);
    
    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 0);
    assertCursorValidUtf8(c, d);
    
    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 0);
    assertCursorValidUtf8(c, d);
}

TEST(cursor_jk_utf8_mixed_character_moves) {
    Document d;
    d.restore({"hola café mundo"});
    Cursor c;
    
    c.line = 0;
    c.col = 0;
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 4); // "hola"
    assertCursorValidUtf8(c, d);

    c.moveLeft(d);
    CHECK_EQ(c.col, 3); // "hol"
    assertCursorValidUtf8(c, d);
    
    c.moveRight(d);
    CHECK_EQ(c.col, 4); // "hola"
    assertCursorValidUtf8(c, d);

    c.moveToNextWord(d);
    CHECK_EQ(c.col, 10); // "hola café"
    assertCursorValidUtf8(c, d);

    c.moveRight(d);
    CHECK_EQ(c.col, 11); // "hola café "
    assertCursorValidUtf8(c, d);

    c.moveToPreviousWord(d);
    CHECK_EQ(c.col, 5); // "hola "
    assertCursorValidUtf8(c, d);
    c.moveToNextWord(d);
    CHECK_EQ(c.col, 10); // "hola café"
    
    assertCursorValidUtf8(c, d);
}

// Creamos un documento con varias linea, dejamos viewport en posicion (0,0)
// movemsos cursor a ultima linea
// verificamos que el viewport cambio via scroll
TEST(cursor_fase_c_first_render_scrolls_cursor_into_view) {
    Editor ed;
    CaptureSink cap;
    std::vector<std::string> lines;
    
    ed.setRenderer(makeTtyTestRenderer());
    ed.setSink(cap);
    ed.resize(30, 100); // contenido: 28 filas
    
    for (int i = 0; i < 60; ++i) 
        lines.push_back("l" + std::to_string(i));
    
    ed.getActiveBufferForTesting().document.restore(lines); // actualizamos el documento
    ed.getActiveBufferForTesting().cursor.line = 59;
    ed.getActiveBufferForTesting().cursor.col = 0;
    ed.getActiveBufferForTesting().viewport.top = 0; // el viewport esta al inicio
    ed.renderFrame();
    
    CHECK_EQ(ed.getActiveBufferForTesting().viewport.top, 60 - 28); // el viewport hizo el scroll
    CHECK_EQ(ed.getActiveBufferForTesting().cursor.line, 59);
    CHECK(!cap.data.empty());
    CHECK(cap.data.find("\x1b[2J") != std::string::npos);
    CHECK(ed.isRunning());
}
