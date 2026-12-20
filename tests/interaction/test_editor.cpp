// Prefijo: editor_*

#include <filesystem>
#include <memory>
#include <string>

#include "test_framework.h"
#include "test_tempfile.h"
#include "test_support.h"

#include "rendering/Sink.h"
#include "rendering/tty/TtyTheme.h"
#include "rendering/tty/TtyRenderer.h"
#include "platform/InputEvent.h"
#include "app/Editor.h"


namespace {

InputEvent evOf(InputEventType t) {
    InputEvent e;
    e.type = t;
    return e;
}

InputEvent charEv(const std::string& s) {
    InputEvent e;
    e.type = InputEventType::InsertChar;
    e.text = s;
    return e;
}

}  // namespace

// ---------------------------------------------------------------------------
// Inicio del programa / Abrir archivo
// ---------------------------------------------------------------------------

TEST(editor_start_empty) {
    Editor ed;
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
    CHECK(!ed.active().modified);
}

// TempFile por defecto NO crea el archivo (write() es lo que lo crea),
// asi que esta ruta no existe en disco. loadIntoActiveBuffer() devuelve false.
TEST(editor_open_nonexistent) {
    TempFile f;
    Editor ed;
    CHECK(!ed.loadIntoActiveBuffer(f.path));
    CHECK(!ed.active().modified);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
    CHECK_EQ(ed.active().document.lineCount(), 1);
}

// El archivo existe pero esta vacio: loadIntoActiveBuffer() devuelve true
// (el false solo significa "no existia", no "vacio").
TEST(editor_open_existing_empty_file) {
    TempFile f;
    f.write("");
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(f.path));
    CHECK(!ed.active().modified);
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

TEST(editor_open_existing) {
    TempFile f;
    f.write("one\ntwo\n");
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(f.path));
    CHECK(!ed.active().modified);
    CHECK_EQ(ed.active().document.lineCount(), 2);
    CHECK_EQ(ed.active().document.lineAt(1), "two");
}

// La barra de estado muestra siempre ruta absoluta.
// Abrir con ruta relativa la resuelve contra cwd(). 
// El archivo no existe, asi que no se toca disco y el nombre queda resuelto.
TEST(editor_open_relative_resolves_absolute) {
    Editor ed;
    CHECK(!ed.loadIntoActiveBuffer("archivo_rel_zz_no_existe.txt"));

    char cwd[4096];
    CHECK(getcwd(cwd, sizeof cwd) != nullptr);
    CHECK_EQ(ed.active().filename, std::string(cwd) + "/archivo_rel_zz_no_existe.txt");
}

// Abrir "dir/sub/../a.txt" (con "..") debe guardar el filename NORMALIZADO "dir/a.txt", no la cadena cruda con "..".
// Asi dos  rutas que escriben el mismo archivo de forma distinta quedan iguales para el chequeo de duplicados de buffers.
TEST(editor_open_normalizes_dotdot) {
    TempDir dir;
    CHECK(!dir.path.empty());
    std::filesystem::create_directory(dir.path + "/sub");
    {
        std::ofstream(dir.path + "/a.txt", std::ios::binary) << "x";
    }

    Editor ed;
    // El OS resuelve "sub/.." para abrir el archivo real dir/a.txt.
    CHECK(ed.loadIntoActiveBuffer(dir.path + "/sub/../a.txt"));
    CHECK_EQ(ed.active().filename, dir.path + "/a.txt");
}

// Un "." dentro de la ruta tambien se reduce.
TEST(editor_open_normalizes_dot) {
    TempFile f;
    f.write("x");
    std::filesystem::path fp(f.path);
    const std::string parent = fp.parent_path().string(); // /tmp
    const std::string name = fp.filename().string();
    const std::string withDot = parent + "/./" + name;

    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(withDot));
    CHECK_EQ(ed.active().filename, parent + "/" + name);
}

// ---------------------------------------------------------------------------
// abrir por ruta absoluta; las carpetas se rechazan
// ---------------------------------------------------------------------------

TEST(is_directory_true_for_folder) {
    TempDir dir;
    CHECK(!dir.path.empty());
    CHECK(Editor::isDirectory(dir.path));
    CHECK(Editor::isDirectory("."));
}

TEST(is_directory_false_for_file_and_missing) {
    TempFile f;
    f.write("x");
    CHECK(!Editor::isDirectory(f.path));
    CHECK(!Editor::isDirectory("/no/such/dir_or_file_xyz_edit"));
}

// ./edit /tmp/.../nota.txt : 
// carga el contenido y deja filename_ igual a la ruta absoluta 
// (sin prefijar cwd).
TEST(editor_open_absolute_existing_file) {
    TempFile f;
    f.write("desde absoluta");
    CHECK(f.path.front() == '/');

    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(f.path));
    CHECK_EQ(ed.active().filename, f.path);
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().document.lineAt(0), "desde absoluta");
    CHECK(!ed.active().modified);
}

// Un archivo que no esta en cwd se abre por su ruta absoluta.
TEST(editor_open_absolute_file_in_other_directory) {
    TempDir dir;
    CHECK(!dir.path.empty());
    const std::string file = dir.path + "/nota.txt";
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        CHECK(out.good());
        out << "hola desde otra carpeta";
        CHECK(out.good());
    }

    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(file));
    CHECK_EQ(ed.active().filename, file);
    CHECK_EQ(ed.active().document.lineAt(0), "hola desde otra carpeta");
    CHECK(!ed.active().modified);

    std::remove(file.c_str());
}

// Ruta absoluta que no existe: se trata como archivo nuevo.
TEST(editor_open_absolute_new_file) {
    TempFile f;
    CHECK(f.path.front() == '/');

    Editor ed;
    CHECK(!ed.loadIntoActiveBuffer(f.path));
    CHECK_EQ(ed.active().filename, f.path);
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().document.lineAt(0), "");
    CHECK(!ed.active().modified);
}

// Una carpeta no se abre ni se toma como archivo nuevo:
// el editor queda como estaba (filename_ vacio, documento de una linea).
TEST(editor_open_directory_rejected) {
    TempDir dir;
    CHECK(!dir.path.empty());

    Editor ed;
    const std::string before = ed.active().filename;
    CHECK(!ed.loadIntoActiveBuffer(dir.path));
    CHECK_EQ(ed.active().filename, before);
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().document.lineAt(0), "");
    CHECK(!ed.active().modified);
    CHECK_EQ(ed.statusMessage_, std::string("No se pueden abrir carpetas."));
}

TEST(editor_open_relative_directory_rejected) {
    Editor ed;
    const std::string before = ed.active().filename;
    CHECK(Editor::isDirectory("."));
    CHECK(!ed.loadIntoActiveBuffer("."));
    CHECK_EQ(ed.active().filename, before);
    CHECK_EQ(ed.active().document.lineCount(), 1);
}

// ---------------------------------------------------------------------------
// Navegacion del cursor a nivel Editor (via eventos)
// ---------------------------------------------------------------------------

TEST(editor_move_left) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::MoveLeft);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 2);
}

TEST(editor_move_right) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::MoveLeft);
    press(ed, InputEventType::MoveRight);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 3);
}

TEST(editor_move_left_at_start_noop) {
    Editor ed;
    press(ed, InputEventType::MoveLeft);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
}

TEST(editor_move_right_at_end_noop) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::MoveRight);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 3);
}

TEST(editor_move_left_wraps_to_previous_line) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::InsertNewline); // cursor en (1,0)
    press(ed, InputEventType::MoveLeft);      // salta al final de la linea anterior
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 3);
}

TEST(editor_move_right_wraps_to_next_line) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::InsertNewline); // cursor en (1,0)
    press(ed, InputEventType::MoveLeft);      // -> (0,3)
    press(ed, InputEventType::MoveRight);     // -> (1,0)
    CHECK_EQ(ed.active().cursor.line, 1);
    CHECK_EQ(ed.active().cursor.col, 0);
}

TEST(editor_move_up_at_top_noop) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.active().cursor.line, 0);
}

TEST(editor_move_down_at_bottom_noop) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::InsertNewline); // dos lineas, cursor en (1,0)
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 1);
}

TEST(editor_move_up_changes_line) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::InsertNewline); // cursor en (1,0)
    press(ed, InputEventType::MoveUp);        // -> (0,0)
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
}

TEST(editor_move_down_changes_line) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::InsertNewline); // cursor en (1,0)
    press(ed, InputEventType::MoveUp);        // -> (0,0)
    press(ed, InputEventType::MoveDown);      // -> (1,0)
    CHECK_EQ(ed.active().cursor.line, 1);
    CHECK_EQ(ed.active().cursor.col, 0);
}

TEST(editor_move_home) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::MoveEnd);
    press(ed, InputEventType::MoveHome);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
}

TEST(editor_move_end) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::MoveHome);
    press(ed, InputEventType::MoveEnd);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 3);
}

TEST(editor_move_up_down) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::InsertNewline);
    type(ed, "def");
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.active().cursor.line, 0);

    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 1);
}

// "abcdef" / "xy": 
// bajar desde col 5 debe aterrizar en col 2 (fin de "xy").
TEST(editor_vertical_clamps_to_shorter_line) {
    Editor ed;
    ed.active().filename = "test.cpp";        // sin soft-wrap: semantica vertical clasica
    type(ed, "abcdef");
    press(ed, InputEventType::InsertNewline); // (1,0), line0 sigue "abcdef"
    type(ed, "xy");                           // line1="xy", cursor (1,2)
    press(ed, InputEventType::MoveUp);        // -> (0,0)
    for (int i = 0; i < 5; ++i)
        press(ed, InputEventType::MoveRight); // -> (0,5), preferredCol=5
    press(ed, InputEventType::MoveDown);      // -> (1,2): col se clampa a 2
    CHECK_EQ(ed.active().cursor.line, 1);
    CHECK_EQ(ed.active().cursor.col, 2);
}

TEST(editor_vertical_remembers_preferred_column) {
    Editor ed;
    ed.active().filename = "test.cpp";        // sin soft-wrap: semantica vertical clasica
    type(ed, "abcdef");
    press(ed, InputEventType::InsertNewline); // line0 sigue "abcdef"
    type(ed, "xy");                           // line1="xy", cursor (1,2)
    press(ed, InputEventType::MoveUp);        // -> (0,0)
    for (int i = 0; i < 5; ++i)
        press(ed, InputEventType::MoveRight); // -> (0,5), preferredCol=5
    press(ed, InputEventType::MoveDown);      // -> (1,2), preferredCol sigue 5
    press(ed, InputEventType::MoveUp);        // -> (0,5): recupera la columna deseada
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 5);
}

// ---------------------------------------------------------------------------
// Insercion de caracteres (contrato via handleEvent)
// ---------------------------------------------------------------------------

TEST(editor_insert_character) {
    Editor ed;
    ed.handleEvent(insert('i'));  // entrar a Interaccion
    ed.handleEvent(insert('A'));
    ed.handleEvent(insert('B'));
    CHECK_EQ(ed.active().document.lineAt(0), "AB");
    CHECK_EQ(ed.active().cursor.col, 2);
    CHECK(ed.active().modified);
}

TEST(editor_insert_inserts_at_cursor_position) {
    Editor ed;
    type(ed, "ac");
    press(ed, InputEventType::MoveLeft);       // cursor en col 1
    ed.handleEvent(insert('b'));               // inserta en medio
    CHECK_EQ(ed.active().document.lineAt(0), "abc");
    CHECK_EQ(ed.active().cursor.col, 2);
    CHECK(ed.active().modified);
}

TEST(editor_insert_marks_modified) {
    Editor ed;
    CHECK(!ed.active().modified);
    type(ed, "x");
    CHECK(ed.active().modified);
}

// ---------------------------------------------------------------------------
// Backspace / Delete
// ---------------------------------------------------------------------------

TEST(editor_backspace) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::Backspace);
    CHECK_EQ(ed.active().document.lineAt(0), "ab");
    CHECK_EQ(ed.active().cursor.col, 2);
    CHECK(ed.active().modified);
}

// "abc" / "def" -> backspace al inicio de "def" une las lineas.
TEST(editor_backspace_at_line_start_joins) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::InsertNewline);
    type(ed, "def");
    press(ed, InputEventType::MoveHome);       // cursor al inicio de "def" (1,0)
    press(ed, InputEventType::Backspace);      // une las dos lineas
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().document.lineAt(0), "abcdef");
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 3);       // justo donde terminaba "abc"
    CHECK(ed.active().modified);
}

TEST(editor_backspace_join_then_undo_restores) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::InsertNewline);
    type(ed, "def");
    press(ed, InputEventType::MoveHome);
    press(ed, InputEventType::Backspace);      // une: "abcdef"
    press(ed, InputEventType::Undo);           // restaura la division
    CHECK_EQ(ed.active().document.lineCount(), 2);
    CHECK_EQ(ed.active().document.lineAt(0), "abc");
    CHECK_EQ(ed.active().document.lineAt(1), "def");
}

TEST(editor_backspace_at_absolute_start_noop) {
    Editor ed;
    press(ed, InputEventType::Backspace);
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().document.lineAt(0), "");
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
    CHECK(!ed.active().modified);
}

TEST(editor_delete) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::MoveLeft);       // cursor en col 2
    press(ed, InputEventType::Delete);         // borra la "c"
    CHECK_EQ(ed.active().document.lineAt(0), "ab");
    CHECK_EQ(ed.active().cursor.col, 2);
    CHECK(ed.active().modified);
}

TEST(editor_delete_at_line_end_joins_next) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::InsertNewline);
    type(ed, "def");
    press(ed, InputEventType::MoveUp);         // -> renglón 0
    press(ed, InputEventType::MoveEnd);        // cursor al final de "abc" (0,3)
    press(ed, InputEventType::Delete);         // une la línea siguiente
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().document.lineAt(0), "abcdef");
    // Delete no mueve el cursor: queda en la union (donde empezaba "def").
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 3);
    CHECK(ed.active().modified);
}

TEST(editor_delete_at_end_of_document_noop) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::MoveEnd);
    press(ed, InputEventType::Delete);
    CHECK_EQ(ed.active().document.lineAt(0), "abc");
}

// ---------------------------------------------------------------------------
// Undo
// ---------------------------------------------------------------------------

TEST(editor_undo_insertion) {
    Editor ed;
    type(ed, "x");
    CHECK_EQ(ed.active().document.lineAt(0), "x");

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
    CHECK_EQ(ed.active().cursor.col, 0);
}

TEST(editor_undo_backspace) {
    Editor ed;
    type(ed, "a");
    CHECK_EQ(ed.active().document.lineAt(0), "a");

    press(ed, InputEventType::Backspace);          // borra "a"
    CHECK_EQ(ed.active().document.lineAt(0), "");
    CHECK(!ed.active().modified);

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "a");
}

TEST(editor_undo_delete) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::MoveLeft);    // cursor en col 2
    press(ed, InputEventType::Delete);      // borra el 'c'
    CHECK_EQ(ed.active().document.lineAt(0), "ab");

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "abc");
}

TEST(editor_undo_newline) {
    Editor ed;
    type(ed, "a");
    press(ed, InputEventType::InsertNewline);
    CHECK_EQ(ed.active().document.lineCount(), 2);

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().document.lineAt(0), "a");
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 1);
}

// Contrato del caso base: cada corrida continua de tipeo genera UNA
// entrada (agrupado por palabra); el Enter genera la suya propia.
// "abc" + Enter + "def" => 3 entradas, deshagas en 3 pasos.
TEST(editor_undo_mixed_operations) {
    Editor ed;
    type(ed, "abc");                            // 1 entrada
    press(ed, InputEventType::InsertNewline);   // 1 entrada
    type(ed, "def");                            // 1 entrada
    CHECK_EQ(ed.active().document.lineCount(), 2);
    CHECK_EQ(ed.active().document.lineAt(1), "def");
    CHECK_EQ(ed.active().undoStack.size(), size_t(3));

    press(ed, InputEventType::Undo);            // deshace "def"
    CHECK_EQ(ed.active().document.lineAt(1), "");

    press(ed, InputEventType::Undo);            // deshace el Enter
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().document.lineAt(0), "abc");

    press(ed, InputEventType::Undo);            // deshace "abc"
    CHECK_EQ(ed.active().document.lineAt(0), "");

    press(ed, InputEventType::Undo);            // ya no hay nada que deshacer
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

// Deshacer todo el tecleo mixto debe dejar el documento exactamente como
// estaba al principio (una línea vacía, cursor 0,0).
TEST(editor_undo_back_to_start_of_mixed) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::InsertNewline);
    type(ed, "def");
    press(ed, InputEventType::MoveHome);
    press(ed, InputEventType::Backspace);       // une: "abcdef"
    for (int i = 0; i < 20; ++i)
        press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().document.lineAt(0), "");
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
}

TEST(editor_undo_multiple) {
    Editor ed;
    typeEachCharAsEntry(ed, "abc");             // 3 entradas: undo las recorre
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "ab");

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "a");

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

TEST(editor_undo_empty_noop) {
    Editor ed;
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

TEST(editor_undo_everything) {
    Editor ed;
    type(ed, "hello");
    for (int i = 0; i < 6; ++i)
        press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
}

// ---------------------------------------------------------------------------
// Redo
// ---------------------------------------------------------------------------

TEST(editor_redo_after_undo) {
    Editor ed;
    type(ed, "x");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");

    press(ed, InputEventType::Redo);
    CHECK_EQ(ed.active().document.lineAt(0), "x");
}

TEST(editor_redo_several) {
    Editor ed;
    typeEachCharAsEntry(ed, "abc");             // 3 entradas: undo x2 + redo x2
    press(ed, InputEventType::Undo);
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "a");

    press(ed, InputEventType::Redo);
    CHECK_EQ(ed.active().document.lineAt(0), "ab");

    press(ed, InputEventType::Redo);
    CHECK_EQ(ed.active().document.lineAt(0), "abc");
}

TEST(editor_redo_invalidated_by_new_change) {
    Editor ed;
    type(ed, "a");
    press(ed, InputEventType::Undo);
    type(ed, "Z");
    press(ed, InputEventType::Redo);
    CHECK_EQ(ed.active().document.lineAt(0), "Z");
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 1);

    // Un Redo adicional no recupera la rama descartada: sigue en "Z".
    press(ed, InputEventType::Redo);
    CHECK_EQ(ed.active().document.lineAt(0), "Z");
    CHECK_EQ(ed.active().cursor.col, 1);
}

TEST(editor_redo_empty_noop) {
    Editor ed;
    press(ed, InputEventType::Redo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

// ---------------------------------------------------------------------------
// Guardado (nivel Editor / modified_)
// ---------------------------------------------------------------------------

TEST(editor_save_new_document) {
    TempFile f;
    Editor ed;
    ed.loadIntoActiveBuffer(f.path);
    type(ed, "Hi");
    CHECK(ed.active().modified);

    save(ed);
    CHECK(!ed.active().modified);
    CHECK_EQ(fileContent(f.path), "Hi");
}

TEST(editor_save_empty_document) {
    TempFile f;
    Editor ed;
    ed.loadIntoActiveBuffer(f.path);
    save(ed);
    CHECK(fileContent(f.path).empty());
}

// Guardar reemplaza el contenido anterior: no append, no mezcla.
TEST(editor_save_overwrites_content) {
    TempFile f;
    f.write("old");

    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(f.path));

    // El cursor abre en (0,0): 
    // muevo al final, entro en Interaccion para poder borrar "old" y luego escribo "new".
    press(ed, InputEventType::MoveEnd);
    enterInteraccion(ed);
    for (int i = 0; i < 3; ++i)
        press(ed, InputEventType::Backspace);
    type(ed, "new");
    save(ed);
    CHECK(!ed.active().modified);
    CHECK_EQ(fileContent(f.path), "new");

    Editor reloaded;
    CHECK(reloaded.loadIntoActiveBuffer(f.path));
    CHECK_EQ(reloaded.active().document.lineCount(), 1);
    CHECK_EQ(reloaded.active().document.lineAt(0), "new");
}

TEST(editor_save_error_path) {
    Editor ed;
    ed.loadIntoActiveBuffer("/no/such/dir/file.txt");
    type(ed, "a");
    CHECK(ed.active().modified);

    save(ed);
    CHECK(ed.active().modified);
}

// modified_ debe reflejar "difiere del ultimo guardado", no "se toco alguna vez".
//   abrir:   ""   modified=false
//   editar  "a"   modified=true  -> guardar -> modified=false
//   editar  "ab"  modified=true
//   undo    "a"   modified=false (vuelve al contenido guardado)
TEST(editor_modified_after_change_after_save) {
    TempFile f;
    Editor ed;
    ed.loadIntoActiveBuffer(f.path);

    type(ed, "a");
    save(ed);
    CHECK(!ed.active().modified);

    type(ed, "b");
    CHECK(ed.active().modified);

    press(ed, InputEventType::Undo);
    CHECK(!ed.active().modified);
}

// Redo también afecta modified_: rehacer un cambio que difiere del
// último guardado vuelve a marcarlo.
//   insert "a"; save -> ""            modified=false
//   insert "b"         -> "ab"        modified=true
//   undo               -> "a"         modified=false
//   redo               -> "ab"        modified=true
TEST(editor_modified_undo_redo) {
    TempFile f;
    Editor ed;
    ed.loadIntoActiveBuffer(f.path);

    type(ed, "a");
    save(ed);
    CHECK(!ed.active().modified);

    type(ed, "b");
    CHECK(ed.active().modified);

    press(ed, InputEventType::Undo);
    CHECK(!ed.active().modified);

    press(ed, InputEventType::Redo);
    CHECK(ed.active().modified);
}

TEST(editor_modified_until_undo_then_redo) {
    Editor ed;
    type(ed, "x");
    CHECK(ed.active().modified);

    // Undo vuelve al estado inicial (igual al guardado): modified_ se limpia.
    press(ed, InputEventType::Undo);
    CHECK(!ed.active().modified);

    press(ed, InputEventType::Redo);
    CHECK(ed.active().modified);
}

// ---------------------------------------------------------------------------
// Quit
// ---------------------------------------------------------------------------

// un Quit suelto (sin Ctrl+K antes)
// NO sale del editor. Debe pasarse por el prefijo (Ctrl+K -> Ctrl+Q).
TEST(editor_quit_illegals_without_prefix) {
    Editor ed;
    CHECK(ed.running_);

    press(ed, InputEventType::Quit);
    CHECK(ed.running_);
}

TEST(editor_quit_after_save_via_prefix) {
    TempFile f;
    Editor ed;
    ed.loadIntoActiveBuffer(f.path);
    type(ed, "a");
    save(ed);
    // Quit suelto no sale...
    press(ed, InputEventType::Quit);
    CHECK(ed.running_);

    // ...pero con el prefijo (Ctrl+K -> Ctrl+Q) si.
    press(ed, InputEventType::Prefix);
    press(ed, InputEventType::Quit);
    CHECK(!ed.running_);
}

// Quit no sale suelto; sale solo via prefijo.
// Sigue sin preguntar por cambios sin guardar. 
// Si algun dia se agrega un aviso, este test debe cambiar.
TEST(editor_quit_with_unsaved_changes_via_prefix) {
    Editor ed;
    type(ed, "a");
    CHECK(ed.active().modified);

    press(ed, InputEventType::Quit);
    CHECK(ed.running_);

    press(ed, InputEventType::Prefix);
    press(ed, InputEventType::Quit);
    CHECK(!ed.running_);
}

// Cursor desplazandose por caracteres UTF-8 CONSECUTIVOS ("éééé", "😀😀😀", "———"). 
// moveLeft/moveRight debe saltar los bytes de continuacion
// y caer SIEMPRE en el lead byte del caracter siguiente/anterior
// (nunca "dentro" de uno). 
// En diesen casos no hay ASCII que enmascare un byte-step.
TEST(editor_cursor_moves_char_by_char_consecutive_utf8) {
    struct Case { const char* line; int nbytes; } cases[] = {
        {"\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", 2},                 // éééé
        {"\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80", 4}, // 😀😀😀
        {"\xe2\x80\x94\xe2\x80\x94\xe2\x80\x94", 3},             // ———
    };

    for (const Case& cs : cases) {
        Editor ed;
        ed.active().document.restore({cs.line});
        ed.active().cursor.line = 0;
        ed.active().cursor.col = 0;

        const int nchars = static_cast<int>(std::string(cs.line).size()) / cs.nbytes;

        // Avanzar de a un caracter: 0 -> nbytes -> 2*nbytes -> ... -> fin.
        for (int i = 1; i <= nchars; ++i) {
            press(ed, InputEventType::MoveRight);
            CHECK_EQ(ed.active().cursor.col, cs.nbytes * i);
        }
        // Al final, mover derecha no pasa del largo (no "entra" en nul).
        const int endByte = static_cast<int>(std::string(cs.line).size());
        press(ed, InputEventType::MoveRight);
        CHECK_EQ(ed.active().cursor.col, endByte);

        // Volver: fin -> ... -> 2*nbytes -> nbytes -> 0.
        for (int i = nchars - 1; i >= 1; --i) {
            press(ed, InputEventType::MoveLeft);
            CHECK_EQ(ed.active().cursor.col, cs.nbytes * i);
        }
        press(ed, InputEventType::MoveLeft);
        CHECK_EQ(ed.active().cursor.col, 0);
    }
}

// Escribir caracteres acentuados/multibyte ("á", "ñ") via el teclado.
// Histórico: Terminal descartaba todo byte >= 0x80 como None, asi que no se
// podia tipear acentos. Ahora cada caracter UTF-8 entra como UN InsertChar.
TEST(editor_type_accented_multibyte) {
    Editor ed;
    // Tipear "ñ" (0xC3 0xB1) y "á" (0xC3 0xA1) como un solo evento cada uno.
    enterInteraccion(ed);
    ed.handleEvent(insertBytes("\xc3\xb1"));
    CHECK_EQ(ed.active().document.lineAt(0), "\xc3\xb1");
    CHECK_EQ(ed.active().cursor.col, 2); // avanza los 2 bytes del caracter

    ed.handleEvent(insertBytes("\xc3\xa1"));
    CHECK_EQ(ed.active().document.lineAt(0), "\xc3\xb1\xc3\xa1"); // "ñá"
    CHECK_EQ(ed.active().cursor.col, 4);

    // El render de la linea es UTF-8 valido y el cursor se dibuja en la
    // columna visual 2 (los 2 caracteres), no en la 4 (los bytes).
    CHECK_EQ(cursorScreenCol(ed.active().document.lineAt(0), ed.active().cursor.col), 3);
}

// El helper type() agrupa los bytes por caracter: 
// escribir "ño" en dos pasos produce dos caracteres completos, no cuatro bytes sueltos.
TEST(editor_type_helper_groups_multibyte) {
    Editor ed;
    type(ed, "\xc3\xb1o");
    CHECK_EQ(ed.active().document.lineAt(0), "\xc3\xb1o");
    CHECK_EQ(ed.active().cursor.col, 3);    // 2 bytes de "ñ" + 1 de 'o'
}

TEST(editor_document_insert_text_keeps_whole_char) {
    Document doc;
    doc.restore({""});
    doc.insertText(0, 0, "\xc3\xa1");            // "á" de 2 bytes, una sola operacion
    CHECK_EQ(doc.lineAt(0), "\xc3\xa1");

    doc.insertText(0, 2, "\xc3\xa9");            // "é" despues de "á" (limite de caracter)
    CHECK_EQ(doc.lineAt(0), "\xc3\xa1\xc3\xa9"); // "áé"

    doc.insertChar(0, 0, 'X');                   // un ASCII normal igual funciona
    CHECK_EQ(doc.lineAt(0), "X\xc3\xa1\xc3\xa9");
}

// Backspace sobre un caracter multibyte debe borrarlo COMPLETO y dejar
// el cursor en un limite de caracter (nunca un byte de continuacion).
TEST(editor_backspace_removes_whole_multibyte) {
    Editor ed;
    ed.active().document.restore({"\xc3\xb1\xc3\xa1"});   // "ñá"
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 4;                           // tras "á"
    enterInteraccion(ed);                                 // Backspace solo actua en Interaccion (v0.5)
    press(ed, InputEventType::Backspace);
    CHECK_EQ(ed.active().document.lineAt(0), "\xc3\xb1"); // queda "ñ"
    CHECK_EQ(ed.active().cursor.col, 2);                  // limite tras "ñ", no un byte suelto

    press(ed, InputEventType::Backspace);
    CHECK_EQ(ed.active().document.lineAt(0), "");
    CHECK_EQ(ed.active().cursor.col, 0);
}

// renderer_ es la única fuente del tema; lists_ lo sigue.
// Cubre la sincronización inicial (ctor) y el toggle (único fan-out).
TEST(editor_toggle_theme_changes_lists_bytes) {
    Editor ed;
    // El default del Editor es Null neutro: 
    // se inyecta el backend real y se observa su API propia (theme()/build*) vía downcast. 
    // El camino bajo test (executeCommand -> renderer_->toggleTheme()) es neutro.
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para observar bytes ANSI
    auto& tty = ttyOf(ed);
    // Estado inicial: oscuro (id 0).
    CHECK(tty.isDarkTheme());
    CHECK_EQ(tty.theme().id, darkTheme().id);

    const std::string before = tty.buildBufferListScreen({"a.txt"}, 0, 0, 80, 5);
    // Toggle por el camino público: 
    // cambia a claro y las listas pintan
    // con un color concreto del tema nuevo, no con el anterior.
    ed.executeCommand("theme.toggle");
    CHECK(!tty.isDarkTheme());

    const TtyTheme light = lightTheme();
    CHECK_EQ(tty.theme().id, light.id);

    const std::string after = tty.buildBufferListScreen({"a.txt"}, 0, 0, 80, 5);
    CHECK(after.find(light.accentBuffers) != std::string::npos);
    CHECK(after != before);
}

// ---------------------------------------------------------------------------
// Petición de suspensión (Ctrl+Z -> InputEventType::Suspend).
// ---------------------------------------------------------------------------

TEST(editor_suspend_request_navegacion) {
    Editor ed;
    CHECK(!ed.consumeSuspendRequest());
    ed.processEventForTesting(evOf(InputEventType::Suspend));
    CHECK(ed.consumeSuspendRequest());
    CHECK(!ed.consumeSuspendRequest());  // una sola vez
}

TEST(editor_suspend_request_interaccion) {
    Editor ed;
    ed.processEventForTesting(charEv("i"));  // Navegacion -> Interaccion
    CHECK(!ed.consumeSuspendRequest());
    ed.processEventForTesting(evOf(InputEventType::Suspend));
    CHECK(ed.consumeSuspendRequest());
    CHECK(!ed.consumeSuspendRequest());
}

TEST(editor_suspend_request_desde_prefijo) {
    Editor ed;
    ed.processEventForTesting(evOf(InputEventType::Prefix));  // modo modal
    CHECK(!ed.consumeSuspendRequest());

    // Suspend escapa al modal: marca la petición en vez de cancelarlo.
    ed.processEventForTesting(evOf(InputEventType::Suspend));
    CHECK(ed.consumeSuspendRequest());
    CHECK(!ed.consumeSuspendRequest());
}

TEST(editor_suspend_no_muta_estado) {
    Editor ed;
    // La petición no cambia el modo ni produce mensajes: solo el flag.
    ed.processEventForTesting(evOf(InputEventType::Suspend));
    CHECK(ed.getStateForTesting() == State::Navegacion);
    CHECK(ed.consumeSuspendRequest());
}

// ---------------------------------------------------------------------------
// Invalidación total de pantalla (vuelta de SIGCONT).
// ---------------------------------------------------------------------------

// Contrato: tras invalidateScreen(), el próximo renderFrame emite el
// frame completo aunque nada haya cambiado (el diff parte de cero).
// Sin invalidar, el segundo render sale (casi) vacío por el fast path.
TEST(editor_invalidate_screen_repaints_full_frame) {
    Editor ed;
    // Bytes ANSI: el default del Editor es Null neutro, se inyecta el real.
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para observar bytes ANSI
    StringSink sink;
    ed.setSink(sink);

    ed.renderFrame();
    const size_t full = sink.buf.size();
    CHECK(full > 1000);  // frame 24x80 completo, no vacío

    // Sin cambios: el diff no emite casi nada (fast path).
    sink.buf.clear();
    ed.renderFrame();
    const size_t diff = sink.buf.size();
    CHECK(diff < full);

    // Tras invalidar: frame completo otra vez, idéntico al primero.
    ed.invalidateScreen();
    sink.buf.clear();
    ed.renderFrame();
    CHECK_EQ(sink.buf.size(), full);
}