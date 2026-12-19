// El clipboard NO participa en Undo/Redo
// clipboard_ es estado de la UI ("lo que el usuario tiene en la mano"), no del documento. 
// No se guarda en un pushHistory ni se restaura con undo/redo.
// Prefijo: clipboard_*

#include "test_support.h"
#include "test_tempfile.h"

namespace {

// ---------------------------------------------------------------------------
// 'x' desde Seleccion: cortar
// ---------------------------------------------------------------------------
// Tras 'x' con seleccion:
// seleccion -> clipboard; seleccion -> deleteRange(); cursor -> inicio del rango; 
// estado -> Navegacion; modified_ = true; undo empujado.
static void assertCut(Editor& ed,
                      const std::vector<std::string>& expectedDoc,
                      int cursorLine, int cursorCol,
                      const std::vector<std::string>& expectedClipboard) {
    CHECK(!ed.hasSelection());
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
    CHECK(ed.active().document.snapshot() == expectedDoc);        // deleteRange aplicado
    CHECK_EQ(ed.active().cursor.line, cursorLine);                // cursor -> inicio
    CHECK_EQ(ed.active().cursor.col, cursorCol);
    CHECK(ed.getClipboardBlock() == expectedClipboard);           // seleccion -> clipboard
    CHECK(ed.active().modified == (ed.active().document.snapshot() != ed.active().originalSnapshot_));
}

// Documento directo (sin pasar por el teclado) para casos multilinea.
static void setupLines(Editor& ed, const std::vector<std::string>& lines) {
    ed.active().document.restore(lines);
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
}

static const std::string& utf8Block0() {
    static const std::string s = std::string("l\xC3\xADnea 1");
    return s;
}

static const std::string& utf8Block1() {
    static const std::string s = std::string("l\xC3\xADnea 2");
    return s;
}

static const std::string& utf8Block2() {
    static const std::string s = std::string("l\xC3\xADnea 3");
    return s;
}

static const std::vector<std::string>& utf8Block() {
    static const std::vector<std::string> v = {utf8Block0(), utf8Block1(), utf8Block2()};
    return v;
}

// Copia la linea completa actual (Home -> s -> End -> c)
// y deja el editor en Navegacion con la seleccion completada.
static void copyWholeLine(Editor& ed) {
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);
    press(ed, InputEventType::MoveEnd);
    copySelection(ed);
}

// Copia el bloque de 3 lineas completo (Home -> s -> End -> Down x2 -> c)
// desde un documento que CONTIENE el bloque UTF-8.
// Deja el clipboard con el bloque y el cursor al final de la ultima linea (2, 8) en Navegacion.
static void copyThreeLineUtf8Block(Editor& ed) {
    ed.active().document.restore(utf8Block());
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('s'));
    press(ed, InputEventType::MoveEnd);
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::MoveDown);
    copySelection(ed);
}

// Simula un guardado: marca el contenido actual como el estado persistido.
static void markSaved(Editor& ed) {
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    ed.active().modified = false;
}

// Guarda en disco de verdad (Ctrl+K s), como en test_editor.cpp.
static void saveForReal(Editor& ed) {
    press(ed, InputEventType::Prefix);
    InputEvent e;
    e.type = InputEventType::InsertChar; e.text = "s";
    ed.handleEvent(e);
}

// Corta el primer caracter de la linea (Home -> s -> Right -> x).
static void cutFirstChar(Editor& ed) {
    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('s'));
    press(ed, InputEventType::MoveRight);
    ed.handleEvent(insert('x'));
}

} // namespace

// Copiar con seleccion NO entra al historial: undoStack intacto.
TEST(clipboard_copy_does_not_push_undo) {
    Editor ed;
    type(ed, "abc");
    selectFirstChars(ed, 2);          // [ab]
    CHECK(ed.hasSelection());
    const size_t undoBefore = ed.active().undoStack.size();
    const size_t redoBefore = ed.active().redoStack.size();

    copySelection(ed);
    CHECK_EQ(ed.active().undoStack.size(), undoBefore); // sin pushHistory
    CHECK_EQ(ed.active().redoStack.size(), redoBefore); // tampoco crea redo
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"ab"}));
}

// Tras copiar no queda nada pendiente de rehacer.
TEST(clipboard_copy_does_not_create_redo) {
    Editor ed;
    type(ed, "abc");
    selectFirstChars(ed, 2);
    copySelection(ed);
    CHECK(ed.active().redoStack.empty());
    CHECK_EQ(ed.active().document.lineAt(0), "abc"); // copiar no edita
}

// Hacer edicion, copiar, luego Undo de la edicion:
// el buffer sigue conteniendo el rango copiado 
// (el undo restaura el DOCUMENTO, no el clipboard).
TEST(clipboard_undo_does_not_erase_buffer) {
    Editor ed;
    type(ed, "hola");                      // doc "hola", cursor (0,4)
    press(ed, InputEventType::Escape);     // -> Navegacion
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);  // [h]
    CHECK(ed.hasSelection());

    copySelection(ed);                     // buffer ["h"]
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"h"}));

    type(ed, "X");                         // edicion: doc "hXola" (el buffer no cambia)
    press(ed, InputEventType::Escape);     // -> Navegacion (undo tambien funciona en)
    press(ed, InputEventType::Undo);       // deshace la edicion
    CHECK_EQ(ed.active().document.lineAt(0), "hola");                 // doc restaurado
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"h"})); // buffer intacto
}

// Undo deja el buffer tal cual; Redo tampoco lo toca.
TEST(clipboard_redo_does_not_restore_buffer) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);  // [h]
    copySelection(ed);                     // buffer ["h"]
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"h"}));

    type(ed, "X");                         // edicion: doc "Xhola"
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::Undo);       // doc "hola", buffer ["h"]
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"h"}));

    press(ed, InputEventType::Redo);       // doc "hXola" otra vez
    CHECK_EQ(ed.active().document.lineAt(0), "hXola");
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"h"})); // sigue intacto
}

// Caso CENTRAL: 
// copiar A, hacer una edicion, Undo -> el clipboard sigue conteniendo A. 
// Es lo que un usuario espera: copiar, equivocarse y deshacer, para luego pegar lo copiado.
TEST(clipboard_survives_undo_of_edit_after_copy) {
    Editor ed;
    type(ed, "texto");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);
    press(ed, InputEventType::MoveRight);  // [te]
    CHECK(ed.hasSelection());

    copySelection(ed);                     // A = "te"
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"te"}));

    type(ed, "Z");                         // doc "Ztexto" (una sola edicion)
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::Undo);       // deshace la edicion
    CHECK_EQ(ed.active().document.lineAt(0), "texto");                 // doc restaurado
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"te"})); // A intacto
}

// Copiar A -> editar -> Undo -> Redo: 
// el buffer nunca cambia durante todo el ciclo, y el documento recorre su historia normal.
TEST(clipboard_after_copy_then_edit_then_full_undo_redo_cycle) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);  // [h]
    copySelection(ed);                     // A = "h"
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"h"}));

    type(ed, "AB");                        // doc "hABola" (dos ediciones)
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::Undo);       // doc "hAola"
    press(ed, InputEventType::Undo);       // doc "hola"
    press(ed, InputEventType::Redo);       // doc "hAola"
    press(ed, InputEventType::Redo);       // doc "hABola"
    CHECK_EQ(ed.active().document.lineAt(0), "hABola");
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"h"})); // buffer intacto
}

// CASO CLAVE: 
// copiar A -> pegar A -> copiar B -> Undo -> Redo.
// El historial restaura SOLO el documento/estado; 
// el clipboard queda siendo B (el ultimo copiado), aunque el Undo viaje a una operacion anterior
// Valida que clipboard_ NO esta en HistoryState.
TEST(clipboard_change_then_undo_redo_keeps_latest_buffer) {
    Editor ed;
    type(ed, "hola");                          // doc "hola"
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);      // [h]
    press(ed, InputEventType::MoveRight);      // [ho] = A
    copySelection(ed);                         // clipboard A = ["ho"]
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"ho"}));
    CHECK_EQ(ed.active().document.lineAt(0), "hola");

    ed.handleEvent(insert('p'));               // pega A en (0,2): doc "hohola"
    CHECK_EQ(ed.active().document.lineAt(0), "hohola");
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"ho"}));

    enterSeleccion(ed);                        // nueva seleccion para copiar B
    press(ed, InputEventType::MoveRight);      // (0,5)
    press(ed, InputEventType::MoveRight);      // (0,6): [la] = B
    CHECK(ed.hasSelection());

    copySelection(ed);                         // clipboard B = ["la"]
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"la"}));

    press(ed, InputEventType::Undo);           // deshace el pegado de A
    // El documento vuelve al estado previo al pegado...
    CHECK_EQ(ed.active().document.lineAt(0), "hola");
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 2);       // donde estaba antes de pegar
    // ...pero el clipboard es B, no A (no participa del historial).
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"la"}));

    press(ed, InputEventType::Redo);           // reaplica el pegado de A
    CHECK_EQ(ed.active().document.lineAt(0), "hohola");
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 6);       // final del bloque pegado
    // El clipboard sigue siendo B durante todo el ciclo.
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"la"}));
}

// s -> x sin texto marcado: 
// no corta nada, informa, y no toca doc, undo, redo, clipboard ni modified_.
TEST(clipboard_selection_x_without_selection_noop) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    ed.active().modified = false;           // simula estado guardado
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);                     // s
    CHECK(!ed.hasSelection());

    const auto docBefore = ed.active().document.snapshot();
    const size_t undoBefore = ed.active().undoStack.size();
    const size_t redoBefore = ed.active().redoStack.size();
    ed.setClipboardBlock(std::vector<std::string>{"previo"});
    ed.handleEvent(insert('x'));
    CHECK_EQ(ed.statusMessage_, "Nada seleccionado.");
    CHECK(ed.active().document.snapshot() == docBefore);                 // no modifica documento
    CHECK_EQ(ed.active().undoStack.size(), undoBefore);                  // no crea undo
    CHECK_EQ(ed.active().redoStack.size(), redoBefore);                  // tampoco toca redo
    CHECK(ed.getClipboardBlock() == std::vector<std::string>{"previo"}); // no altera clipboard
    CHECK(!ed.active().modified);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
}

// Hermano de selection_x_without_selection_noop:
// 'c' sin texto marcado tampoco copia nada; no toca doc, undo, redo, clipboard ni modified_.
TEST(clipboard_selection_c_without_selection_noop) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    ed.active().modified = false;               // simula estado guardado
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);                         // s
    CHECK(!ed.hasSelection());

    const auto docBefore = ed.active().document.snapshot();
    const size_t undoBefore = ed.active().undoStack.size();
    const size_t redoBefore = ed.active().redoStack.size();
    ed.setClipboardBlock(std::vector<std::string>{"previo"});
    ed.handleEvent(insert('c'));
    CHECK_EQ(ed.statusMessage_, "Nada seleccionado.");
    CHECK(ed.active().document.snapshot() == docBefore);   // no modifica documento
    CHECK_EQ(ed.active().undoStack.size(), undoBefore);    // no crea undo
    CHECK_EQ(ed.active().redoStack.size(), redoBefore);    // tampoco toca redo
    CHECK(ed.getClipboardBlock() == std::vector<std::string>{"previo"}); // no altera clipboard
    CHECK(!ed.active().modified);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
}

// 'p' dentro de Seleccion PERO sin rango marcado pega en el cursor 
// (el clipboard reemplaza una seleccion vacia: no hay nada que reemplazar). 
// Termina la seleccion y vuelve a Navegacion.
TEST(clipboard_selection_p_empty_range_pastes_at_cursor) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    ed.active().modified = false;                  // simula estado guardado
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    ed.setClipboardBlock(std::vector<std::string>{"XYZ"});

    enterSeleccion(ed);                            // s, sin rango
    const size_t undoBefore = ed.active().undoStack.size();

    // El cursor esta en (0,4) tras escribir "hola" 
    // (TAB no hay; cada letra avanza la columna), 
    // asi que pegar "XYZ" ahi da "holaXYZ".
    ed.handleEvent(insert('p'));                   // pega "XYZ" en el cursor
    CHECK_EQ(ed.active().document.lineAt(0), "holaXYZ");
    CHECK(!ed.hasSelection());
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
    CHECK(ed.active().modified);
    // Pegar es una edicion: agrega historial.
    CHECK_EQ(ed.active().undoStack.size(), undoBefore + 1);
}

// 'p' con rango marcado REEMPLAZA el texto seleccionado por el clipboard
// La seleccion desaparece y el editor vuelve a Navegacion.
// Un Undo posterior restaurara el rango (ver interaction).
TEST(clipboard_selection_p_range_replaces_selection) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    ed.active().modified = false;                       // simula estado guardado
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);               // [h]
    press(ed, InputEventType::MoveRight);               // [ho]
    CHECK(ed.hasSelection());
    ed.setClipboardBlock(std::vector<std::string>{"XYZ"});

    ed.handleEvent(insert('p'));                        // reemplaza [ho] por XYZ
    CHECK(!ed.hasSelection());                          // seleccion reemplazada
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
    CHECK_EQ(ed.active().document.lineAt(0), "XYZla");
    CHECK(ed.active().modified);
}

// 'p' con rango marcado REEMPLAZA el texto seleccionado por el clipboard.
// La seleccion desaparece, se vuelve a Navegacion, y
// un Undo posterior restaura documento, cursor y el rango original.
TEST(clipboard_selection_p_on_range_replaces_selection) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    ed.active().modified = false;                       // simula estado guardado
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);               // [h]
    press(ed, InputEventType::MoveRight);               // [ho]
    CHECK(ed.hasSelection());

    ed.setClipboardBlock(std::vector<std::string>{"XYZ"});
    ed.handleEvent(insert('p'));                        // reemplaza [ho] por XYZ
    CHECK(!ed.hasSelection());
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
    CHECK_EQ(ed.active().document.lineAt(0), "XYZla");
    CHECK(ed.active().modified);

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "hola");    // texto restaurado
    CHECK(ed.hasSelection());                            // rango restaurado
    CHECK((ed.active().selection->anchor == Position{0, 0}));
    CHECK((ed.active().selection->position == Position{0, 2}));
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Seleccion));
    CHECK(!ed.active().modified);                        // volvio al guardado
}

TEST(clipboard_selection_x_cuts_single_char) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);  // [a]
    CHECK(ed.hasSelection());

    ed.handleEvent(insert('x'));
    assertCut(ed, {"bc"}, 0, 0, {"a"});
}

TEST(clipboard_selection_x_cuts_word) {
    Editor ed;
    type(ed, "hola mundo");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);      // cursor (0,0)
    enterSeleccion(ed);
    for (int i = 0; i < 4; ++i)
        press(ed, InputEventType::MoveRight); // [hola]
    CHECK(ed.hasSelection());

    ed.handleEvent(insert('x'));
    assertCut(ed, {" mundo"}, 0, 0, {"hola"});
}

TEST(clipboard_selection_x_cuts_part_of_line) {
    Editor ed;
    type(ed, "abcdefgh");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    press(ed, InputEventType::MoveRight);  // (0,1)
    press(ed, InputEventType::MoveRight);  // (0,2)
    enterSeleccion(ed);                    // anchor (0,2)
    press(ed, InputEventType::MoveRight);  // (0,3)
    press(ed, InputEventType::MoveRight);  // (0,4): [cd]
    CHECK(ed.hasSelection());

    ed.handleEvent(insert('x'));
    assertCut(ed, {"abefgh"}, 0, 2, {"cd"});
}

TEST(clipboard_selection_x_cuts_full_line) {
    Editor ed;
    type(ed, "abc");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);   // (0,0)
    enterSeleccion(ed);
    press(ed, InputEventType::MoveEnd);    // [abc] entera
    CHECK(ed.hasSelection());
    CHECK_EQ(ed.selection()->start.col, 0);
    CHECK_EQ(ed.selection()->end.col, 3);

    ed.handleEvent(insert('x'));
    // Corta toda la linea: queda una linea vacia.
    assertCut(ed, {""}, 0, 0, {"abc"});
}

TEST(clipboard_selection_x_cuts_multiline) {
    Editor ed;
    setupLines(ed, {"aaa", "bbb", "ccc"});
    enterSeleccion(ed);                    // anchor (0,0)
    press(ed, InputEventType::MoveDown);   // (1,0)
    press(ed, InputEventType::MoveDown);   // (2,0)
    press(ed, InputEventType::MoveEnd);    // (2,3)
    CHECK(ed.hasSelection());

    ed.handleEvent(insert('x'));
    assertCut(ed, {""}, 0, 0, {"aaa", "bbb", "ccc"});
}

TEST(clipboard_selection_x_cuts_entire_document) {
    Editor ed;
    setupLines(ed, {"linea1", "linea2", "linea3"});
    enterSeleccion(ed);
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::MoveHome);
    press(ed, InputEventType::MoveEnd);    // todo el documento
    CHECK(ed.hasSelection());

    ed.handleEvent(insert('x'));
    assertCut(ed, {""}, 0, 0, {"linea1", "linea2", "linea3"});
}

// Seleccion forward (anchor antes que cursor):
// el cursor queda al inicio del rango (sel->start), no donde estaba el cursor.
TEST(clipboard_selection_x_cuts_forward_selection) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);   // (0,0) anchor
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);  // (0,1)
    press(ed, InputEventType::MoveRight);  // (0,2): [ho]
    CHECK(ed.hasSelection());

    ed.handleEvent(insert('x'));
    assertCut(ed, {"la"}, 0, 0, {"ho"});
}

// Seleccion reverse (cursor antes que anchor): el cursor va al inicio del rango normalizado (sel->start), 
// es decir la posicion mas pequeña.
TEST(clipboard_selection_x_cuts_reverse_selection) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveEnd);    // (0,4) anchor
    enterSeleccion(ed);
    press(ed, InputEventType::MoveLeft);   // (0,3)
    press(ed, InputEventType::MoveLeft);   // (0,2): [la]
    CHECK(ed.hasSelection());

    auto sel = ed.selection();
    CHECK_EQ(sel->start.col, 2);
    CHECK_EQ(sel->end.col, 4);

    ed.handleEvent(insert('x'));
    assertCut(ed, {"ho"}, 0, 2, {"la"});
}

// ---------------------------------------------------------------------------
// 'x' ES una sola operacion de Undo
// ---------------------------------------------------------------------------

// Cortar 8 caracteres agrega UNA sola entrada,
// no ocho undo Stack debe crecer exactamente en 1.
TEST(clipboard_selection_x_cut_is_one_undo_entry) {
    Editor ed;
    type(ed, "abcdefgh");                                   // 8 chars -> 8 entradas de undo
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);
    for (int i = 0; i < 8; ++i)
        press(ed, InputEventType::MoveRight);               // selecciona toda la linea
    CHECK(ed.hasSelection());

    const size_t undoBefore = ed.active().undoStack.size();
    ed.handleEvent(insert('x'));
    CHECK_EQ(ed.active().undoStack.size(), undoBefore + 1); // una sola entrada
    assertCut(ed, {""}, 0, 0, {"abcdefgh"});
}

// Undo tras un corte restaura todo el contenido,
// la posicion del cursor y el estado correspondiente 
// (la seleccion que existia).
TEST(clipboard_selection_x_undo_restores_everything) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);   // (0,0)
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);  // (0,1)
    press(ed, InputEventType::MoveRight);  // (0,2): [ho]
    CHECK(ed.hasSelection());
    CHECK_EQ(ed.selection()->start.col, 0);
    CHECK_EQ(ed.selection()->end.col, 2);

    ed.handleEvent(insert('x'));           // corta [ho]: doc "la", cursor (0,0)
    assertCut(ed, {"la"}, 0, 0, {"ho"});

    press(ed, InputEventType::Undo);
    // Todo el contenido restaurado.
    CHECK_EQ(ed.active().document.lineAt(0), "hola");
    CHECK_EQ(ed.active().document.lineCount(), 1);
    // Posicion del cursor restaurada 
    // (la que tenia al momento del corte: el final de la seleccion).
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 2);
    // Estado correspondiente: la seleccion que habia vuelve a estar vigente.
    CHECK(ed.hasSelection());
    CHECK_EQ(ed.selection()->start.col, 0);
    CHECK_EQ(ed.selection()->end.col, 2);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Seleccion));
    // El clipboard NO se deshace
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"ho"}));
}

// Tras Undo, Redo vuelve a aplicar el corte exacto:
// contenido, cursor al inicio del rango, Navegacion y clipboard intacto.
TEST(clipboard_selection_x_redo_reapplies_cut) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);
    press(ed, InputEventType::MoveRight);  // [ho]
    ed.handleEvent(insert('x'));           // corta -> "la"

    press(ed, InputEventType::Undo);       // -> "hola"
    CHECK_EQ(ed.active().document.lineAt(0), "hola");

    press(ed, InputEventType::Redo);       // vuelve a cortar
    assertCut(ed, {"la"}, 0, 0, {"ho"});
    CHECK(ed.active().redoStack.empty());  // el redo se consumio
}

// Corte multilinea: 
// undo restaura TODAS las lineas, el cursor y el estado;
// redo reaplica el corte. Todo con una sola entrada de undo.
TEST(clipboard_selection_x_multiline_cut_undo_redo_cycle) {
    Editor ed;
    setupLines(ed, {"aaa", "bbb", "ccc"});
    enterSeleccion(ed);                    // anchor (0,0)
    press(ed, InputEventType::MoveDown);   // (1,0)
    press(ed, InputEventType::MoveDown);   // (2,0)
    press(ed, InputEventType::MoveEnd);    // (2,3): todo el documento
    CHECK(ed.hasSelection());
    const size_t undoBefore = ed.active().undoStack.size();

    ed.handleEvent(insert('x'));
    assertCut(ed, {""}, 0, 0, {"aaa", "bbb", "ccc"});
    CHECK_EQ(ed.active().undoStack.size(), undoBefore + 1); // una entrada, no 3 lineas

    press(ed, InputEventType::Undo);
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{"aaa", "bbb", "ccc"}));
    CHECK_EQ(ed.active().cursor.line, 2);   // final del rango al momento del corte
    CHECK_EQ(ed.active().cursor.col, 3);
    CHECK(ed.hasSelection());
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Seleccion));

    press(ed, InputEventType::Redo);
    // El corte se reaplica: doc {""}, cursor (0,0), Navegacion, sin seleccion.
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{""}));
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
    CHECK(!ed.hasSelection());
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"aaa", "bbb", "ccc"}));
    // modified_ recoge que el contenido restaurado ({""}) coincide con el ultimo guardado
    // Es el comportamiento correcto: modified_ se deriva de la comparacion.
    CHECK(!ed.active().modified);
    CHECK(ed.active().redoStack.empty());
}

// ---------------------------------------------------------------------------
// Copiar -> seleccionar otra cosa -> ESC -> pegar
// ---------------------------------------------------------------------------
TEST(clipboard_clipboard_copy_then_select_other_esc_then_paste) {
    Editor ed;
    type(ed, "ABCDEF");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);   // (0,0)
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);  // (0,1)
    press(ed, InputEventType::MoveRight);  // (0,2): [AB]
    copySelection(ed);                     // clipboard = ["AB"]
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"AB"}));

    enterSeleccion(ed);                    // nueva seleccion
    press(ed, InputEventType::MoveRight);  // (0,3)
    press(ed, InputEventType::MoveRight);  // (0,4): [DE]
    CHECK(ed.hasSelection());

    ed.handleEvent(escapeEvent());         // ESC sale de seleccion -> Navegacion
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
    CHECK(!ed.hasSelection());
    // Seleccionar DE NO toco el clipboard: sigue siendo AB.
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"AB"}));

    ed.handleEvent(insert('p'));           // pega AB en (0,4)
    CHECK_EQ(ed.active().document.lineAt(0), "ABCDABEF");
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 6);   // final del bloque pegado (4+2)
    // El clipboard se conserva: lo que se pega es AB, no DE.
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"AB"}));
}

// ---------------------------------------------------------------------------
// Cortar -> copiar otra cosa
// ---------------------------------------------------------------------------
TEST(clipboard_cut_then_copy_other_replaces_buffer) {
    Editor ed;
    type(ed, "ABCDEF");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);   // (0,0)
    enterSeleccion(ed);
    press(ed, InputEventType::MoveRight);  // (0,1)
    press(ed, InputEventType::MoveRight);  // (0,2): [AB]
    ed.handleEvent(insert('x'));           // corta AB
    CHECK_EQ(ed.active().document.lineAt(0), "CDEF");
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"AB"}));

    const size_t undoAfterCut = ed.active().undoStack.size();
    enterSeleccion(ed);                    // nueva seleccion
    press(ed, InputEventType::MoveRight);  // (0,1)
    press(ed, InputEventType::MoveRight);  // (0,2): [CD]
    CHECK(ed.hasSelection());

    copySelection(ed);                     // copia CD -> sobreescribe el buffer
    // El clipboard termina conteniendo CD.
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"CD"}));
    // El documento refleja solamente el corte de AB (copiar no edita).
    CHECK_EQ(ed.active().document.lineAt(0), "CDEF");
    // Copiar no empuja historial: undo intacto tras el corte.
    CHECK_EQ(ed.active().undoStack.size(), undoAfterCut);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
}

// Test de INTEGRACION CENTRAL cortar -> pegar -> Undo/Redo
// Flujo completo:
//   "ABC DEF" -> seleccionar DEF -> x (corta) -> p (pega)
//   Undo deshace SOLO el pegado; 
//   otro Undo deshace el corte; 
//   Redo+Redo reconstruye todo. 
//   El clipboard permanece {"DEF"} durante todo el ciclo.
// Nota: tras el corte queda "ABC " (el espacio sobrevive);
TEST(clipboard_cut_paste_full_undo_redo_cycle) {
    Editor ed;
    type(ed, "ABC DEF");                       // doc "ABC DEF"
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);       // (0,0)
    press(ed, InputEventType::MoveRight);      // (0,1)
    press(ed, InputEventType::MoveRight);      // (0,2)
    press(ed, InputEventType::MoveRight);      // (0,3)
    press(ed, InputEventType::MoveRight);      // (0,4)
    enterSeleccion(ed);                        // anchor (0,4)
    press(ed, InputEventType::MoveRight);      // (0,5)
    press(ed, InputEventType::MoveRight);      // (0,6)
    press(ed, InputEventType::MoveRight);      // (0,7): selecciona "DEF"
    CHECK(ed.hasSelection());

    ed.handleEvent(insert('x'));                        // corta "DEF" -> doc "ABC ", buffer ["DEF"]
    CHECK_EQ(ed.active().document.lineAt(0), "ABC ");   // el espacio sobrevive
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"DEF"}));
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 4);                // inicio del rango
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));

    ed.handleEvent(insert('p'));                // pega en (0,4): doc "ABC DEF"
    CHECK_EQ(ed.active().document.lineAt(0), "ABC DEF");
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 7);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"DEF"}));

    press(ed, InputEventType::Undo);                    // deshace SOLO el pegado
    CHECK_EQ(ed.active().document.lineAt(0), "ABC ");   // vuelve al estado post-corte
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 4);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"DEF"})); // buffer intacto

    press(ed, InputEventType::Undo);                     // deshace el CORTE
    CHECK_EQ(ed.active().document.lineAt(0), "ABC DEF"); // doc original restaurado
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 7);                 // donde estaba al cortar (final del rango)
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"DEF"})); // sigue intacto

    press(ed, InputEventType::Redo);                     // reaplica el corte
    CHECK_EQ(ed.active().document.lineAt(0), "ABC ");    // cortado otra vez
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"DEF"}));

    press(ed, InputEventType::Redo);                     // reaplica el pegado
    CHECK_EQ(ed.active().document.lineAt(0), "ABC DEF"); // reconstruido completo
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 7);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"DEF"}));
    CHECK(ed.active().redoStack.empty());
}

// Otra variante con bloque multilinea (2 lineas) cortado y pegado.
TEST(clipboard_cut_paste_multiline_undo_redo_cycle) {
    Editor ed;
    setupLines(ed, {"aaaa", "bbbb", "cccc"});
    enterSeleccion(ed);                        // anchor (0,0)
    press(ed, InputEventType::MoveDown);       // (1,0)
    press(ed, InputEventType::MoveEnd);        // (1,4): selecciona lineas 0-1
    CHECK(ed.hasSelection());

    ed.handleEvent(insert('x'));               // corta -> doc {"", "cccc"}
    // deleteRange multilinea deja una linea vacia al inicio
    // (la cola vacia de la ultima linea del rango): {"", "cccc"}.
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{"", "cccc"}));
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"aaaa", "bbbb"}));

    press(ed, InputEventType::MoveHome);       // (0,0)
    ed.handleEvent(insert('p'));               // pega -> {"aaaa","bbbb","cccc"}
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{"aaaa", "bbbb", "cccc"}));
    CHECK_EQ(ed.active().cursor.line, 1);
    CHECK_EQ(ed.active().cursor.col, 4);

    press(ed, InputEventType::Undo);           // deshace solo el pegado
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{"", "cccc"}));
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"aaaa", "bbbb"}));

    press(ed, InputEventType::Undo);           // deshace el corte
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{"aaaa", "bbbb", "cccc"}));
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"aaaa", "bbbb"}));

    press(ed, InputEventType::Redo);           // reaplica el corte
    press(ed, InputEventType::Redo);           // reaplica el pegado
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{"aaaa", "bbbb", "cccc"}));
    CHECK_EQ(ed.active().cursor.line, 1);
    CHECK_EQ(ed.active().cursor.col, 4);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"aaaa", "bbbb"}));
    CHECK(ed.active().redoStack.empty());
}

// ---------------------------------------------------------------------------
// UTF-8 + clipboard: suite propia
// ---------------------------------------------------------------------------

// "café" = 5 bytes (c,a,f + é de 2 bytes).
// Copiar la linea completa y pegarla al final debe dar "cafécafé" sin partir el "é".
TEST(clipboard_utf8_copy_paste_cafe) {
    Editor ed;
    ed.active().document.restore({std::string("caf\xC3\xA9")});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    copyWholeLine(ed);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{std::string("caf\xC3\xA9")}));
    CHECK_EQ(ed.active().document.lineAt(0), std::string("caf\xC3\xA9"));

    press(ed, InputEventType::MoveEnd);           // cursor al final (byte 5)
    ed.handleEvent(insert('p'));
    CHECK_EQ(ed.active().document.lineAt(0), std::string("caf\xC3\xA9") + "caf\xC3\xA9");
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 10);         // 5 + 5 bytes
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{std::string("caf\xC3\xA9")}));
}

// "—" (em dash) = 3 bytes (0xE2 0x80 0x94).
TEST(clipboard_utf8_copy_paste_em_dash) {
    Editor ed;
    ed.active().document.restore({std::string("\xE2\x80\x94")});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    copyWholeLine(ed);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{std::string("\xE2\x80\x94")}));

    press(ed, InputEventType::MoveEnd);           // cursor al final (byte 3)
    ed.handleEvent(insert('p'));
    CHECK_EQ(ed.active().document.lineAt(0), std::string("\xE2\x80\x94\xE2\x80\x94"));
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 6);          // 3 + 3 bytes
}

// "😀" = 4 bytes (0xF0 0x9F 0x98 0x80).
TEST(clipboard_utf8_copy_paste_emoji) {
    Editor ed;
    ed.active().document.restore({std::string("\xF0\x9F\x98\x80")});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    copyWholeLine(ed);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{std::string("\xF0\x9F\x98\x80")}));

    press(ed, InputEventType::MoveEnd);           // cursor al final (byte 4)
    ed.handleEvent(insert('p'));
    CHECK_EQ(ed.active().document.lineAt(0), std::string("\xF0\x9F\x98\x80\xF0\x9F\x98\x80"));
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 8);          // 4 + 4 bytes
}

// "café — 😀" = c,a,f(3) + é(2) + " "(1) + —(3) + " "(1) + 😀(4) = 14 bytes.
// Ningun caracter se corta: el clipboard y el pegado son byte a bytes identicos
// y el cursor termina tras el bloque completo
TEST(clipboard_utf8_copy_paste_mixed) {
    const std::string mixto = std::string("caf\xC3\xA9 \xE2\x80\x94 \xF0\x9F\x98\x80");
    Editor ed;
    ed.active().document.restore({mixto});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    copyWholeLine(ed);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{mixto}));
    CHECK_EQ(ed.active().document.lineAt(0), mixto);

    press(ed, InputEventType::MoveEnd);           // cursor al final (byte 14)
    ed.handleEvent(insert('p'));
    CHECK_EQ(ed.active().document.lineAt(0), mixto + mixto);
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 28);         // 14 + 14 bytes
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{mixto}));
}

// Copiar SOLO "é " (bytes 3..6 de "café — 😀")
// el rango no debe caer dentro de un caracter multibyte y el bloque debe salir entero.
// El ancla se coloca en (0,3) moviendo antes de entrar en seleccion.
TEST(clipboard_utf8_cut_paste_partial_range) {
    const std::string mixto = std::string("caf\xC3\xA9 \xE2\x80\x94 \xF0\x9F\x98\x80");
    Editor ed;
    ed.active().document.restore({mixto});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    press(ed, InputEventType::MoveHome);
    // Mover el cursor a (0,3) tras "caf" SIN seleccionar todavia.
    press(ed, InputEventType::MoveRight);      // (0,1)
    press(ed, InputEventType::MoveRight);      // (0,2)
    press(ed, InputEventType::MoveRight);      // (0,3)
    enterSeleccion(ed);                        // ancla en (0,3)
    // Un MoveRight cruza "é" (2 bytes) hasta (0,5); otro cruza el espacio.
    press(ed, InputEventType::MoveRight);      // (0,5) tras "é"
    press(ed, InputEventType::MoveRight);      // (0,6) tras el espacio
    CHECK(ed.hasSelection());

    copySelection(ed);
    // El bloque es "é " (bytes 3..6).
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{std::string("\xC3\xA9 ")}));

    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('p'));
    CHECK_EQ(ed.active().document.lineAt(0), std::string("\xC3\xA9 ") + mixto);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 3);        // 0 + largo("é ") = 3 bytes
}

// ---------------------------------------------------------------------------
// UTF-8 + cortar: regresion de deleteCharBefore/deleteCharAt
// ---------------------------------------------------------------------------

// "é" = 2 bytes. Cortar deja la linea vacia; Undo la restaura completa.
TEST(clipboard_utf8_cut_undo_cafe) {
    Editor ed;
    ed.active().document.restore({std::string("\xC3\xA9")});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    cutFirstChar(ed);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{std::string("\xC3\xA9")}));
    CHECK(ed.active().document.lineAt(0).empty());
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
    CHECK(ed.state_ == State::Navegacion);

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), std::string("\xC3\xA9"));
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 2);          // final de la seleccion restaurada
    CHECK(ed.state_ == State::Seleccion);
}

// "—" = 3 bytes.
TEST(clipboard_utf8_cut_undo_em_dash) {
    Editor ed;
    ed.active().document.restore({std::string("\xE2\x80\x94")});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    cutFirstChar(ed);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{std::string("\xE2\x80\x94")}));
    CHECK(ed.active().document.lineAt(0).empty());

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), std::string("\xE2\x80\x94"));
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 3);          // final de la seleccion restaurada
    CHECK(ed.state_ == State::Seleccion);
}

// "😀" = 4 bytes.
TEST(clipboard_utf8_cut_undo_emoji) {
    Editor ed;
    ed.active().document.restore({std::string("\xF0\x9F\x98\x80")});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    cutFirstChar(ed);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{std::string("\xF0\x9F\x98\x80")}));
    CHECK(ed.active().document.lineAt(0).empty());

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), std::string("\xF0\x9F\x98\x80"));
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 4);          // final de la seleccion restaurada
    CHECK(ed.state_ == State::Seleccion);
}

// "aé—😀" = a(1) + é(2) + —(3) + 😀(4) = 10 bytes.
// Cortar el primer caracter (a) y Undo: 
// el resto no se toca y el 'a' vuelve entero.
TEST(clipboard_utf8_cut_undo_mixed) {
    const std::string mixto = std::string("a\xC3\xA9\xE2\x80\x94\xF0\x9F\x98\x80");
    Editor ed;
    ed.active().document.restore({mixto});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    cutFirstChar(ed);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{std::string("a")}));
    CHECK_EQ(ed.active().document.lineAt(0), std::string("\xC3\xA9\xE2\x80\x94\xF0\x9F\x98\x80"));
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), mixto);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 1);          // final de la seleccion restaurada
    CHECK(ed.state_ == State::Seleccion);
}

// ---------------------------------------------------------------------------
// Multilinea + clipboard: suite propia
// ---------------------------------------------------------------------------

// Bloque de 3 lineas en un doc de 3 lineas "AAAA/BBBB/CCCC"; 
// pegar en (0,0) debe partir la primera linea en col 0: 
// izquierda vacia, la primera linea del bloque la reemplaza y la ultima se funde con "AAAA".
TEST(clipboard_multiline_utf8_paste_at_start) {
    Editor ed;
    copyThreeLineUtf8Block(ed);
    CHECK(ed.getClipboardBlock() == utf8Block());

    ed.active().document.restore({"AAAA", "BBBB", "CCCC"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    press(ed, InputEventType::MoveHome);            // (0,0) real (col solo)
    press(ed, InputEventType::MoveUp);              // no debe salir de linea 0
    ed.handleEvent(insert('p'));
    CHECK_EQ(ed.active().document.lineCount(), 5);
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{
        utf8Block0(), utf8Block1(), utf8Block2() + "AAAA", "BBBB", "CCCC"}));
    CHECK_EQ(ed.active().cursor.line, 2);
    CHECK_EQ(ed.active().cursor.col, 8);            // final de "línea 3"
}

// Doc de 4 lineas "aaaa/bbbb/cccc/dddd"; 
// pegar al inicio de la linea 2 parte esa linea en col 0: 
// "línea 3" se funde con "cccc" y "dddd" queda despues del bloque.
TEST(clipboard_multiline_utf8_paste_in_middle) {
    Editor ed;
    copyThreeLineUtf8Block(ed);
    ed.active().document.restore({"aaaa", "bbbb", "cccc", "dddd"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    press(ed, InputEventType::MoveHome);
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::MoveDown);         // (2,0)
    ed.handleEvent(insert('p'));
    CHECK_EQ(ed.active().document.lineCount(), 6);
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{
        "aaaa", "bbbb", utf8Block0(), utf8Block1(), utf8Block2() + "cccc", "dddd"}));
    CHECK_EQ(ed.active().cursor.line, 4);
    CHECK_EQ(ed.active().cursor.col, 8);
}

// Doc de 3 lineas "aaaa/bbbb/cccc"; 
// pegar al final de la ultima linea (col 4): 
// la cola derecha esta vacia, asi que "línea 3" no se fusiona
// con nada y el bloque simplemente se cierra.
TEST(clipboard_multiline_utf8_paste_at_end) {
    Editor ed;
    copyThreeLineUtf8Block(ed);
    ed.active().document.restore({"aaaa", "bbbb", "cccc"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    press(ed, InputEventType::MoveHome);
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::MoveEnd);          // (2,4)
    ed.handleEvent(insert('p'));
    CHECK_EQ(ed.active().document.lineCount(), 5);
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{
        "aaaa", "bbbb", "cccc" + utf8Block0(), utf8Block1(), utf8Block2()}));
    CHECK_EQ(ed.active().cursor.line, 4);
    CHECK_EQ(ed.active().cursor.col, 8);
}

// Pegar dentro de una linea ("wxyz" en col 2): 
// parte "wxyz" en "wx"|"yz", inserta el bloque y funde la ultima linea con "yz".
TEST(clipboard_multiline_utf8_paste_inside_line) {
    Editor ed;
    copyThreeLineUtf8Block(ed);
    ed.active().document.restore({"wxyz"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    press(ed, InputEventType::MoveHome);
    press(ed, InputEventType::MoveRight);
    press(ed, InputEventType::MoveRight);        // (0,2)
    ed.handleEvent(insert('p'));
    CHECK_EQ(ed.active().document.lineCount(), 3);
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{
        "wx" + utf8Block0(), utf8Block1(), utf8Block2() + "yz"}));
    CHECK_EQ(ed.active().cursor.line, 2);
    CHECK_EQ(ed.active().cursor.col, 8);
}

// ---------------------------------------------------------------------------
// Seleccion completa + cortar
// ---------------------------------------------------------------------------

TEST(clipboard_select_all_cut_paste_restores_document) {
    Editor ed;
    ed.active().document.restore({"hola", "mundo", "cafe"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    // Seleccionar todo el documento: Home, s, End, Down x2, End.
    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('s'));
    press(ed, InputEventType::MoveEnd);
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::MoveEnd);
    CHECK(ed.hasSelection());

    ed.handleEvent(insert('x'));
    // Documento vacio valido: 1 linea vacia.
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK(ed.active().document.lineAt(0).empty());
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"hola", "mundo", "cafe"}));
    CHECK(ed.state_ == State::Navegacion);
    CHECK_EQ(ed.active().undoStack.size(), size_t{1});

    // Pegar reconstruye el contenido.
    ed.handleEvent(insert('p'));
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{"hola", "mundo", "cafe"}));
    CHECK_EQ(ed.active().cursor.line, 2);
    CHECK_EQ(ed.active().cursor.col, 4);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"hola", "mundo", "cafe"}));
}

// ---------------------------------------------------------------------------
// Seleccion completa + copiar + pegar
// ---------------------------------------------------------------------------

TEST(clipboard_select_all_copy_is_side_effect_free) {
    Editor ed;
    ed.active().document.restore({"hola", "mundo", "cafe"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    // Seleccionar todo el documento: Home, s, End, Down x2, End.
    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('s'));
    press(ed, InputEventType::MoveEnd);
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::MoveEnd);
    CHECK(ed.hasSelection());

    ed.handleEvent(insert('c'));
    // Copiar no debe tocar nada del documento ni del historial.
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"hola", "mundo", "cafe"}));
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{"hola", "mundo", "cafe"}));
    CHECK_EQ(ed.active().document.lineCount(), 3);
    CHECK(ed.active().undoStack.empty());
    CHECK(ed.active().redoStack.empty());
    CHECK_EQ(ed.active().modified, false);

    // Pegar en otra posicion: inicio de la linea 2 (2,0).
    // insertBlock multilinea parte "cafe" en col 0 y funde la ultima linea del bloque
    // con la cola derecha -> "cafecafe".
    press(ed, InputEventType::MoveEnd);          // (2,4)
    press(ed, InputEventType::MoveHome);         // (2,0)
    ed.handleEvent(insert('p'));
    CHECK_EQ(ed.active().document.lineCount(), 5);
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{
        "hola", "mundo", "hola", "mundo", "cafecafe"}));
    CHECK_EQ(ed.active().cursor.line, 4);
    CHECK_EQ(ed.active().cursor.col, 4);          // final de "cafecafe"
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"hola", "mundo", "cafe"}));
    CHECK_EQ(ed.active().undoStack.size(), size_t{1});
}

// s / movimiento / ESC / c / p vacio / c sin sel / x sin sel: no tocan.
TEST(clipboard_modified_matrix_non_mutating_ops) {
    Editor ed;
    ed.active().document.restore({"hola"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    markSaved(ed);
    CHECK(!ed.active().modified);

    ed.handleEvent(insert('s'));            // s: entra a seleccion
    CHECK(!ed.active().modified);

    press(ed, InputEventType::MoveRight);   // movimiento
    CHECK(!ed.active().modified);

    press(ed, InputEventType::Escape);      // ESC cancela
    CHECK(!ed.active().modified);

    ed.handleEvent(insert('c'));            // c fuera de modo Seleccion: no-op
    CHECK(!ed.active().modified);

    ed.handleEvent(insert('x'));            // x fuera de modo Seleccion: no-op
    CHECK(!ed.active().modified);

    ed.handleEvent(insert('p'));            // p con clipboard vacio: no-op
    CHECK(!ed.active().modified);
}

// Copiar una seleccion real NO modifica (extractRange es read-only).
TEST(clipboard_modified_matrix_copy_keeps_clean) {
    Editor ed;
    ed.active().document.restore({"hola"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    markSaved(ed);

    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('s'));
    press(ed, InputEventType::MoveEnd);
    ed.handleEvent(insert('c'));
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"hola"}));
    CHECK(!ed.active().modified);
    CHECK(ed.active().undoStack.empty());
}

TEST(clipboard_modified_matrix_cut_marks_modified) {
    Editor ed;
    ed.active().document.restore({"hola"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    markSaved(ed);

    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('s'));
    press(ed, InputEventType::MoveEnd);
    ed.handleEvent(insert('x'));
    CHECK(ed.active().modified);
    CHECK(ed.active().document.lineAt(0).empty());
}

TEST(clipboard_modified_matrix_paste_content_marks_modified) {
    Editor ed;
    ed.active().document.restore({"hola"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    markSaved(ed);

    ed.handleEvent(insert('c'));            // no-op
    ed.handleEvent(insert('p'));            // vacio: no-op

    CHECK(!ed.active().modified);

    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('s'));
    press(ed, InputEventType::MoveEnd);
    ed.handleEvent(insert('c'));            // copia "hola"
    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('p'));            // pega con contenido
    CHECK(ed.active().modified);
}

// 'p' en Interaccion es texto literal, no comando de pegado.
TEST(clipboard_modified_matrix_paste_in_interaccion_marks_modified) {
    Editor ed;
    ed.active().document.restore({"hola"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    markSaved(ed);

    ed.handleEvent(insert('i'));
    press(ed, InputEventType::MoveEnd);
    ed.handleEvent(insert('p'));
    CHECK(ed.active().modified);
    CHECK_EQ(ed.active().document.lineAt(0), "holap");
}

// Undo de un corte restaura el documento guardado -> modified_ false.
TEST(clipboard_modified_undo_after_cut_returns_to_saved) {
    Editor ed;
    ed.active().document.restore({"hola"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    markSaved(ed);

    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('s'));
    press(ed, InputEventType::MoveEnd);
    ed.handleEvent(insert('x'));
    CHECK(ed.active().modified);

    press(ed, InputEventType::Undo);
    CHECK(!ed.active().modified);
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{"hola"}));
}

// Undo de un pegado restaura el documento guardado -> modified_ false.
TEST(clipboard_modified_undo_after_paste_returns_to_saved) {
    Editor ed;
    ed.active().document.restore({"hola"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    markSaved(ed);

    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('s'));
    press(ed, InputEventType::MoveEnd);
    ed.handleEvent(insert('c'));
    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('p'));
    CHECK(ed.active().modified);

    press(ed, InputEventType::Undo);
    CHECK(!ed.active().modified);
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{"hola"}));
}

// guardar -> copiar -> pegar -> undo: debe volver a modified_ == false.
TEST(clipboard_modified_save_copy_paste_undo_returns_clean) {
    TempFile f;
    f.write("hola");
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(f.path));
    CHECK(!ed.active().modified);

    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('s'));
    press(ed, InputEventType::MoveEnd);
    ed.handleEvent(insert('c'));
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"hola"}));
    CHECK(!ed.active().modified);

    saveForReal(ed);                        // guardar -> modified_ false
    CHECK(!ed.active().modified);

    press(ed, InputEventType::MoveHome);
    ed.handleEvent(insert('p'));            // pegar "hola" -> modified_ true
    CHECK(ed.active().modified);
    CHECK_EQ(ed.active().document.lineAt(0), "holahola");

    press(ed, InputEventType::Undo);        // deshacer pegado -> vuelve al guardado
    CHECK(!ed.active().modified);
    CHECK_EQ(ed.active().document.lineAt(0), "hola");
}

// ---------------------------------------------------------------------------
// Undo/Redo NO debe restaurar el clipboard
// ---------------------------------------------------------------------------

// Copiar A, hacer una edicion B, copiar C, Undo y Redo.
// El clipboard debe permanecer C en todos los casos
// (es estado de la UI, no parte del historial: HistoryState no lo incluye).
TEST(clipboard_undo_redo_never_restores_clipboard) {
    Editor ed;
    ed.active().document.restore({"abcd"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    // Copiar A = "ab" (seleccion de las 2 primeras letras).
    selectFirstChars(ed, 2);
    copySelection(ed);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"ab"}));

    // Edicion B: escribir "XYZ" al final (Interaccion, 3 entradas undo).
    press(ed, InputEventType::MoveEnd);
    ed.handleEvent(insert('i'));
    ed.handleEvent(insert('X'));
    ed.handleEvent(insert('Y'));
    ed.handleEvent(insert('Z'));
    press(ed, InputEventType::Escape);
    CHECK_EQ(ed.active().document.lineAt(0), "abcdXYZ");
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"ab"}));   // sigue A

    // Copiar C = "cd" (seleccion de las ultimas 2 letras, posicion 2..4).
    press(ed, InputEventType::MoveHome);
    press(ed, InputEventType::MoveRight);
    press(ed, InputEventType::MoveRight);        // (0,2)
    ed.handleEvent(insert('s'));
    press(ed, InputEventType::MoveRight);
    press(ed, InputEventType::MoveRight);        // (0,4): rango [2,4) = "cd"
    copySelection(ed);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"cd"}));   // ahora C

    // Undo: deshace la 'Z'. El clipboard NO debe volver a A.
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "abcdXY");
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"cd"}));

    // Redo: reaplica la 'Z'. El clipboard sigue en C.
    press(ed, InputEventType::Redo);
    CHECK_EQ(ed.active().document.lineAt(0), "abcdXYZ");
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"cd"}));

    // Un ciclo mas de Undo/Redo sobre otra entrada: sigue C.
    press(ed, InputEventType::Undo);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"cd"}));

    press(ed, InputEventType::Redo);
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"cd"}));
}
