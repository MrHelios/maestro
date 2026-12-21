// Tests de buffers: modelo multi-buffer del Editor
//
// Cada buffer encapsula su propio documento, cursor, viewport, seleccion, historial undo/redo y flag modified.
// El Editor mantiene una lista con exactamente un buffer activo y un historial MRU compartido
// el clipboard es global.
//
// Casos del plan:
//   - modelo base: buffer inicial unico y sin nombre; aislamiento por buffer nombre visible y clipboard global
//   - buffer nuevo (Ctrl+K n): crea y activa de inmediato, conserva el contenido al volver,
//     hereda el viewport real y nombres de sesion.
//   - selector (Ctrl+K t): abre en el anterior, navegacion con clamp, Enter/ESC, teclas ajenas no-op,
//     mensaje con un solo buffer y preservacion de seleccion/modo (mismo buffer y viaje de ida y vuelta)
//   - cerrar (Ctrl+K w / Ctrl+K Ctrl+W): vecino, buffer del medio, ultimo buffer se reinicia, modificado bloqueado
//     y cierre forzado que descarta
//   - cerrar desde el selector ('w' / Ctrl+W dentro de Ctrl+K t): cierra el buffer bajo el cursor,
//     bloquea si modificado ('w') o descarta (Ctrl+W); con un solo buffer restante se sale al unico
//     archivo abierto
//   - guardar como: filebrowser, input del nombre, basename sin separadores,
//     rechazo de "."/".."/carpetas, cancelacion, ruta relativa al cwd, prefills y cambio de directorio
//   - renderer de listas: fila seleccionada con fondo completo (padding de espacios),
//     unica barra unificada y marcador "*" en nombres modificados
//   - MRU: activo primero, sin duplicados, selector por id y cierre/reset
//   - actividad (Ctrl+K b): toggle, ultimo activado, historial tras cierre.
//   - salida del modal: rebuild total del frame
//
// Invariantes:
//   - buffers_.size() >= 1 y activeBuffer_ siempre dentro de rango
//   - cada buffer aisla su estado (documento, cursor, seleccion, viewport, undo/redo, modified)
//   - la MRU tiene la misma cardinalidad que buffers_, sin duplicados y con el buffer activo al frente
//   - el modo global se reconcilia con la seleccion del buffer activo
//   - en las filas renderizadas (listas) nunca se escribe fuera del ancho:
//     el relleno son espacios y cada fila mide a lo sumo `width` columnas.

#include <fstream>
#include <iterator>
#include <memory>

#include "test_support.h"
#include "test_tempfile.h"

#include "rendering/Sink.h"
#include "rendering/tty/TtyRenderer.h"

// ---------------------------------------------------------------------------
// Modelo de buffers
// ---------------------------------------------------------------------------

TEST(buffers_start_with_one_unnamed_buffer) {
    Editor ed;
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK_EQ(ed.active().unnamedName, "SinNombre");
    CHECK(ed.active().filename.empty());
    CHECK(!ed.active().modified);
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK(ed.active().undoStack.empty());
    CHECK(ed.active().redoStack.empty());
}

TEST(buffers_isolate_documents) {
    Editor ed;

    type(ed, "hola");
    newBuffer(ed);      // B1 activo
    type(ed, "mundo");

    ed.activateBuffer(0);
    CHECK_EQ(ed.active().document.lineAt(0), "hola");

    ed.activateBuffer(1);
    CHECK_EQ(ed.active().document.lineAt(0), "mundo");

    ed.activateBuffer(0);
    CHECK_EQ(ed.active().document.lineAt(0), "hola");
}

TEST(buffers_isolate_undo_history) {
    Editor ed;

    // B0: h,ho,hol,hola -> 4 entradas (cada caracter sella su entrada:
    // el agrupado por palabra las fusionaria en UNA)
    typeEachCharAsEntry(ed, "hola");
    press(ed, InputEventType::Escape);

    // B1 activo
    // B1 5 entrada
    newBuffer(ed);
    typeEachCharAsEntry(ed, "mundo");
    press(ed, InputEventType::Escape);

    CHECK_EQ(ed.buffers.buffers_[0].undoStack.size(), size_t(4));
    CHECK_EQ(ed.buffers.buffers_[1].undoStack.size(), size_t(5));

    // Undo en B1 no toca el historial de B0.
    ed.activateBuffer(1);
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "mund");
    CHECK_EQ(ed.buffers.buffers_[1].undoStack.size(), size_t(4));

    ed.activateBuffer(0);
    CHECK_EQ(ed.active().document.lineAt(0), "hola");
    CHECK_EQ(ed.buffers.buffers_[0].undoStack.size(), size_t(4));
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "hol");

    // Volver a B1: sigue en "mund" con su propia pila.
    ed.activateBuffer(1);
    CHECK_EQ(ed.active().document.lineAt(0), "mund");
    CHECK_EQ(ed.buffers.buffers_[1].undoStack.size(), size_t(4));
}

TEST(buffers_isolate_redo_history) {
    Editor ed;

    typeEachCharAsEntry(ed, "hola");   // 4 entradas (una por caracter)
    press(ed, InputEventType::Escape);

    newBuffer(ed);
    typeEachCharAsEntry(ed, "mundo");  // 5 entradas (una por caracter)
    press(ed, InputEventType::Escape);

    ed.activateBuffer(1);
    press(ed, InputEventType::Undo);
    press(ed, InputEventType::Undo);
    CHECK(!ed.buffers.buffers_[1].redoStack.empty());

    // B0 no tiene redo propio
    ed.activateBuffer(0);
    CHECK(ed.buffers.buffers_[0].redoStack.empty());
    press(ed, InputEventType::Redo);
    // no-op en B0
    CHECK_EQ(ed.active().document.lineAt(0), "hola");

    ed.activateBuffer(1);
    press(ed, InputEventType::Redo);
    CHECK_EQ(ed.active().document.lineAt(0), "mund");
    CHECK_EQ(ed.buffers.buffers_[0].document.lineAt(0), "hola");
}

TEST(buffers_isolate_cursor_and_preferred_col) {
    Editor ed;

    type(ed, "hola mundo");
    press(ed, InputEventType::MoveHome);
    press(ed, InputEventType::MoveRight);
    press(ed, InputEventType::MoveRight);   // B0 cursor col 2
    const int col0 = ed.active().cursor.col;
    CHECK_EQ(col0, 2);

    newBuffer(ed);
    type(ed, "xyz");
    press(ed, InputEventType::MoveEnd);     // B1 cursor col 3
    const int col1 = ed.active().cursor.col;
    CHECK_EQ(col1, 3);

    ed.activateBuffer(0);
    CHECK_EQ(ed.active().cursor.col, col0);
    ed.activateBuffer(1);
    CHECK_EQ(ed.active().cursor.col, col1);
    ed.activateBuffer(0);
    CHECK_EQ(ed.active().cursor.col, col0);

    // preferredCol_ tambien viaja con el buffer.
    const int pref1 = ed.buffers.buffers_[1].cursor.preferredCol_;  // valor real de B1
    ed.buffers.buffers_[0].cursor.preferredCol_ = 7;
    ed.activateBuffer(1);
    CHECK_EQ(ed.buffers.buffers_[1].cursor.preferredCol_, pref1);

    ed.activateBuffer(0);
    CHECK_EQ(ed.active().cursor.preferredCol_, 7);
}

TEST(buffers_isolate_selection) {
    Editor ed;

    type(ed, "abcdef");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    pressEvent(ed, insert('s'));            // modo seleccion
    press(ed, InputEventType::MoveRight);   // selecciona "a"
    CHECK(ed.hasSelection());
    CHECK(ed.buffers.buffers_[0].selection.has_value());

    // B1 sin seleccion
    newBuffer(ed);
    ed.activateBuffer(1);
    CHECK(!ed.hasSelection());
    CHECK(!ed.active().selection.has_value());

    // B0 recupera su seleccion
    ed.activateBuffer(0);
    CHECK(ed.hasSelection());
    CHECK(ed.state_ == State::Seleccion);
}

TEST(buffers_isolate_select_all) {
    Editor ed;

    type(ed, "abcdef");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    pressEvent(ed, insert('s'));
    pressEvent(ed, insert('a'));            // seleccion total en B0
    CHECK(ed.buffers.buffers_[0].selectAllActive);
    CHECK(ed.hasSelection());

    newBuffer(ed);                          // B1 sin seleccion
    ed.activateBuffer(1);
    CHECK(!ed.buffers.buffers_[1].selectAllActive);
    CHECK(!ed.hasSelection());
    CHECK(!ed.buffers.buffers_[1].selection.has_value());

    ed.activateBuffer(0);
    CHECK(ed.buffers.buffers_[0].selectAllActive);
    CHECK(ed.hasSelection());
}

TEST(buffers_isolate_modified) {
    Editor ed;

    // B0 modificado
    type(ed, "a");
    CHECK(ed.buffers.buffers_[0].modified);

    newBuffer(ed);
    CHECK(!ed.buffers.buffers_[1].modified);

    ed.activateBuffer(0);
    CHECK(ed.active().modified);

    ed.activateBuffer(1);
    CHECK(!ed.active().modified);
}

TEST(buffers_isolate_viewport) {
    Editor ed;
    ed.buffers.buffers_[0].viewport.top = 500;

    newBuffer(ed);
    CHECK_EQ(ed.buffers.buffers_[1].viewport.top, 0);

    ed.buffers.buffers_[1].viewport.top = 20;
    ed.activateBuffer(0);
    CHECK_EQ(ed.active().viewport.top, 500);

    ed.activateBuffer(1);
    CHECK_EQ(ed.active().viewport.top, 20);
}

TEST(buffers_isolate_filename) {
    TempFile f;
    f.write("contenido");

    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(f.path));   // B0 -> filename f.path

    newBuffer(ed);                            // B1 sin nombre
    CHECK(ed.active().filename.empty());
    CHECK_EQ(ed.active().unnamedName, "SinNombre1");

    ed.activateBuffer(0);
    CHECK_EQ(ed.active().filename, f.path);

    ed.activateBuffer(1);
    CHECK(ed.active().filename.empty());
}

TEST(buffers_display_name_uses_filename_when_present) {
    TempFile f;
    f.write("x");

    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(f.path));

    const std::string base = f.path.substr(f.path.find_last_of('/') + 1);
    CHECK_EQ(ed.active().displayName(), base);
    CHECK(ed.active().unnamedName == "SinNombre");
}

TEST(buffers_clipboard_global_across_buffers) {
    Editor ed;

    type(ed, "abc");
    press(ed, InputEventType::Escape);

    press(ed, InputEventType::MoveHome);
    pressEvent(ed, insert('s'));
    press(ed, InputEventType::MoveRight);   // [a]
    pressEvent(ed, insert('c'));            // copia "a" -> Navegacion
    CHECK(ed.getClipboardBlock() == (std::vector<std::string>{"a"}));

    newBuffer(ed);
    pressEvent(ed, insert('p'));            // pega en B1
    CHECK_EQ(ed.active().document.lineAt(0), "a");
    CHECK(ed.active().modified);
}

// ---------------------------------------------------------------------------
// buffer nuevo
// ---------------------------------------------------------------------------

TEST(buffers_ctrl_k_n_creates_and_activates_immediately) {
    Editor ed;
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));

    newBuffer(ed);
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(2));
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().unnamedName, "SinNombre1");
    CHECK(ed.active().document.lineAt(0).empty());
    CHECK(!ed.active().modified);
    CHECK(ed.state_ == State::Navegacion);

    // editable de inmediato, sin otra accion
    type(ed, "zzz");
    CHECK_EQ(ed.active().document.lineAt(0), "zzz");
}

// A -> Ctrl+K n -> editar -> cambiar -> volver.
// El nuevo buffer B (creado, activado, vacio y con nombre SinNombre)
// conserva el contenido al volver.
TEST(buffers_ctrl_k_n_edit_switch_back_preserves_content) {
    Editor ed;
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));   // A = SinNombre

    newBuffer(ed);                                     // Ctrl+K n
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(2));   // crea B
    CHECK_EQ(ed.buffers.activeBuffer_, 1);             // y lo activa
    CHECK_EQ(ed.active().unnamedName, "SinNombre1");   // nombre auto
    CHECK(ed.active().document.lineAt(0).empty());     // B vacio
    CHECK(!ed.active().modified);

    type(ed, "hello");                                 // editar B
    CHECK_EQ(ed.active().document.lineAt(0), "hello");
    CHECK(ed.active().modified);

    ed.activateBuffer(0);                              // -> A
    CHECK_EQ(ed.active().unnamedName, "SinNombre");
    CHECK(ed.active().document.lineAt(0).empty());     // A sigue vacio
    CHECK_EQ(ed.buffers.activeBuffer_, 0);

    ed.activateBuffer(1);                              // -> B
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().document.lineAt(0), "hello"); // B conserva contenido
    CHECK(ed.active().modified);
}

// Un buffer creado a mitad de sesion debe tomar las dimensiones reales
// y no quedarse con el Viewport por defecto 24x80.
TEST(buffers_ctrl_k_n_new_buffer_viewport_matches_terminal) {
    Editor ed;
    ed.resize(30, 100);
    const int vpHeight = 28;  // 30 - 2 (status bar)
    const int vpWidth  = 100;

    newBuffer(ed);
    CHECK_EQ(ed.active().viewport.height, vpHeight);
    CHECK_EQ(ed.active().viewport.width, vpWidth);
}

// El mismo bug aplica al reinicio del ultimo buffer:
// al resetear debe conservar las dimensiones del último resize().
TEST(buffers_ctrl_k_w_last_buffer_reset_keeps_terminal_viewport) {
    Editor ed;
    ed.resize(30, 100);
    const int vpHeight = 28;
    const int vpWidth = 100;

    // unico buffer: se reinicia
    closeBuffer(ed);
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));
    CHECK_EQ(ed.active().viewport.height, vpHeight);
    CHECK_EQ(ed.active().viewport.width, vpWidth);
}

TEST(buffers_ctrl_k_n_names_are_session_global) {
    Editor ed;
    CHECK_EQ(ed.active().unnamedName, "SinNombre");

    newBuffer(ed);
    CHECK_EQ(ed.active().unnamedName, "SinNombre1");

    newBuffer(ed);
    CHECK_EQ(ed.active().unnamedName, "SinNombre2");

    // Cerrar el primero (SinNombre) via selector + w.
    // MRU = [SinNombre2, SinNombre1, SinNombre]:
    // el cursor arranca en SinNombre1 (pos 1) y baja una vez hasta SinNombre (pos 2).
    openSelector(ed);
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::InsertNewline);   // activar SinNombre
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    closeBuffer(ed);                            // cerrar SinNombre (sin modificar)
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(2));
    press(ed, InputEventType::Escape);          // salir del selector

    // El contador NO reutiliza nombres: el siguiente es SinNombre3.
    newBuffer(ed);
    CHECK_EQ(ed.active().unnamedName, "SinNombre3");
}

// ---------------------------------------------------------------------------
// Selector de buffers
// ---------------------------------------------------------------------------

TEST(buffers_ctrl_k_t_opens_selector_on_previous) {
    Editor ed;

    newBuffer(ed);
    // activo = 2; MRU = [2, 1, 0]
    newBuffer(ed);
    openSelector(ed);
    CHECK(ed.state_ == State::BufferSelector);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);  // anterior, no el activo
    CHECK_EQ(ed.buffers.activeBuffer_, 2); // el activo no cambia al abrir

    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.bufferSelectorIndex_, 2);

    // clamp abajo
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.bufferSelectorIndex_, 2);

    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);

    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.bufferSelectorIndex_, 0);

    // clamp arriba
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.bufferSelectorIndex_, 0);
}

TEST(buffers_ctrl_k_t_enter_switches_buffer) {
    Editor ed;

    // B0
    type(ed, "hola");

    // B1 activo, cursor en B0
    newBuffer(ed);
    type(ed, "mundo");

    // Enter: B0 (anterior)
    openSelector(ed);
    press(ed, InputEventType::InsertNewline);
    CHECK(ed.state_ == State::Navegacion);
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK_EQ(ed.active().document.lineAt(0), "hola");
}

TEST(buffers_ctrl_k_t_escape_returns_to_previous_buffer_and_mode) {
    Editor ed;

    type(ed, "hola");
    press(ed, InputEventType::Escape);

    // B1 activo en Interaccion
    newBuffer(ed);
    type(ed, "mundo");

    openSelector(ed);
    CHECK(ed.state_ == State::BufferSelector);

    press(ed, InputEventType::Escape);
    CHECK(ed.state_ == State::Interaccion); // vuelve al modo previo
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().document.lineAt(0), "mundo");
}

TEST(buffers_ctrl_k_t_other_keys_are_noop) {
    Editor ed;

    newBuffer(ed);
    newBuffer(ed);
    openSelector(ed);
    pressEvent(ed, insert('i'));
    pressEvent(ed, insert('s'));
    pressEvent(ed, insert('a'));
    pressEvent(ed, insert('c'));
    pressEvent(ed, insert('x'));
    pressEvent(ed, insert('p'));
    pressEvent(ed, insert('j'));
    press(ed, InputEventType::MoveRight);
    press(ed, InputEventType::Undo);
    press(ed, InputEventType::Redo);
    CHECK(ed.state_ == State::BufferSelector);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);  // posicion MRU del anterior
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(3));
    CHECK_EQ(ed.buffers.activeBuffer_, 2);
}

TEST(buffers_ctrl_k_t_already_in_selector_is_noop) {
    Editor ed;

    newBuffer(ed);
    openSelector(ed);
    CHECK(ed.state_ == State::BufferSelector);

    press(ed, InputEventType::Prefix);          // Ctrl+K dentro del selector
    CHECK(ed.state_ == State::BufferSelector);  // no hay segunda capa

    press(ed, InputEventType::Escape);
    CHECK(ed.state_ == State::Navegacion);
}

TEST(buffers_ctrl_k_t_single_buffer_message) {
    Editor ed;

    openSelector(ed);
    CHECK(ed.state_ == State::Navegacion);
    CHECK_EQ(ed.statusMessage_, "Solo hay un buffer.");
}

// Seleccion -> Ctrl+K t -> Enter sobre el MISMO buffer:
// la seleccion se conserva exactamente y el editor vuelve a Seleccion.
TEST(buffers_ctrl_k_t_return_same_buffer_preserves_selection) {
    Editor ed;

    type(ed, "abcdef");                       // B0 con contenido
    press(ed, InputEventType::Escape);

    newBuffer(ed);                            // B1 vacio activo
    ed.activateBuffer(0);                     // seleccion sobre B0
    press(ed, InputEventType::MoveHome);
    pressEvent(ed, insert('s'));              // modo seleccion
    press(ed, InputEventType::MoveRight);     // rango [0,0)-(0,1) sobre "abcdef"
    CHECK(ed.hasSelection());

    const auto anchor = ed.active().selection->anchor;
    const auto pos = ed.active().selection->position;
    CHECK(ed.state_ == State::Seleccion);

    openSelector(ed);                          // Ctrl+K t
    CHECK(ed.state_ == State::BufferSelector);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);      // cursor en el anterior (B1)
    press(ed, InputEventType::MoveUp);         // -> posicion 0: B0 activo
    press(ed, InputEventType::InsertNewline);  // Enter: mismo buffer

    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK_EQ(ed.active().document.lineAt(0), "abcdef");  // contenido intacto
    CHECK(ed.state_ == State::Seleccion);                // vuelve a Seleccion
    CHECK(ed.hasSelection());
    CHECK(ed.active().selection->anchor == anchor);      // seleccion intacta
    CHECK(ed.active().selection->position == pos);
}

// Seleccion -> Ctrl+K t -> ir a otro buffer y volver:
// la seleccion del buffer original sigue intacta
// (Enter reconcilia con la seleccion de B).
TEST(buffers_ctrl_k_t_switch_away_and_back_preserves_selection) {
    Editor ed;

    type(ed, "abcdef");                        // B0
    press(ed, InputEventType::Escape);

    newBuffer(ed);                             // B1 vacio activo
    ed.activateBuffer(0);                      // sobre B0 fijamos la seleccion
    press(ed, InputEventType::MoveHome);
    pressEvent(ed, insert('s'));               // seleccion en B0
    press(ed, InputEventType::MoveRight);
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK(ed.hasSelection());

    const auto anchor = ed.active().selection->anchor;
    const auto pos = ed.active().selection->position;

    // Ctrl+K t (activo = B0)
    openSelector(ed);
    // El cursor arranca en B1 (posicion 1), que es el buffer buscado.
    press(ed, InputEventType::InsertNewline);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK(ed.state_ == State::Navegacion);      // B1 sin seleccion

    // Ctrl+K t (activo = B1)
    openSelector(ed);
    // El cursor arranca en B0 (posicion 1), que es el buffer buscado.
    press(ed, InputEventType::InsertNewline);
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK(ed.state_ == State::Seleccion);       // B0 conserva su seleccion
    CHECK(ed.hasSelection());
    CHECK(ed.active().selection->anchor == anchor);
    CHECK(ed.active().selection->position == pos);
}

// Fuente en cada modo -> Ctrl+K t -> Enter sobre el MISMO buffer:
// contrato de modo reconcilado con el buffer activado (tabla de interaccion).
TEST(buffers_ctrl_k_t_mode_table_per_source_mode) {
    // Navegacion (sin rango) -> Enter -> Navegacion.
    {
        Editor ed;
        newBuffer(ed);
        CHECK(ed.state_ == State::Navegacion);
        openSelector(ed);
        press(ed, InputEventType::MoveUp);          // posicion 0: B1 activo
        press(ed, InputEventType::InsertNewline);   // mismo buffer (B1)
        CHECK(ed.state_ == State::Navegacion);
        CHECK_EQ(ed.buffers.activeBuffer_, 1);
    }

    // Interaccion (sin rango) -> Enter -> Navegacion.
    {
        Editor ed;
        newBuffer(ed);                   // 2 buffers para poder abrir selector
        type(ed, "hola");
        openSelector(ed);                // priorState_ = Interaccion
        press(ed, InputEventType::MoveUp);          // posicion 0: B1 activo
        press(ed, InputEventType::InsertNewline);   // mismo buffer (B1)
        CHECK(ed.state_ == State::Navegacion); // reconcile, no priorState_
        CHECK_EQ(ed.active().document.lineAt(0), "hola");  // contenido intacto
    }

    // Seleccion (con rango) -> Enter -> Seleccion, rango intacto.
    {
        Editor ed;
        type(ed, "abc");
        press(ed, InputEventType::Escape);
        press(ed, InputEventType::MoveHome);
        pressEvent(ed, insert('s'));
        press(ed, InputEventType::MoveRight);
        openSelector(ed);
        press(ed, InputEventType::InsertNewline);
        CHECK(ed.state_ == State::Seleccion);
        CHECK(ed.hasSelection());
    }
}

// Seleccion -> Ctrl+K t -> ESC
// cancela el selector SIN tocar la seleccion y restaurando el modo previo (Seleccion),
// a diferencia del Enter que lo reconcilia con el buffer.
TEST(buffers_ctrl_k_t_escape_from_selection_keeps_selection) {
    Editor ed;
    type(ed, "abcdef");                         // B0
    press(ed, InputEventType::Escape);
    newBuffer(ed);                              // B1 vacio activo
    ed.activateBuffer(0);                       // seleccion sobre B0
    press(ed, InputEventType::MoveHome);
    pressEvent(ed, insert('s'));
    press(ed, InputEventType::MoveRight);
    CHECK(ed.state_ == State::Seleccion);

    openSelector(ed);
    CHECK(ed.state_ == State::BufferSelector);
    press(ed, InputEventType::Escape);          // cancelar

    CHECK(ed.state_ == State::Seleccion);       // restaura priorState_
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK(ed.hasSelection());                   // seleccion intacta
    CHECK_EQ(ed.active().document.lineAt(0), "abcdef");
}

// Seleccion -> Ctrl+K t -> B -> volver A.
// A CONSERVA la seleccion:
// el span seleccionado sigue siendo exactamente el mismo texto ("world").
TEST(buffers_ctrl_k_t_buffer_switch_returns_preserves_named_selection) {
    Editor ed;

    // A = B0
    type(ed, "hello world");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome); // col 0

    // col 6
    for (int i = 0; i < 6; ++i) press(ed, InputEventType::MoveRight);
    // seleccion: anchor (0,6)
    pressEvent(ed, insert('s'));
    // -> (0,11)
    for (int i = 0; i < 5; ++i) press(ed, InputEventType::MoveRight);
    CHECK(ed.state_ == State::Seleccion);

    // texto seleccionado (una linea)
    auto span = [&] {
        auto s = ed.selection();
        CHECK(s.has_value());
        return ed.active().document.lineAt(s->start.line).substr(s->start.col, s->end.col - s->start.col);
    };
    CHECK_EQ(span(), "world");

    // Ctrl+K n -> B1 vacio activo
    newBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK(ed.state_ == State::Navegacion);
    CHECK(!ed.hasSelection());
    CHECK_EQ(ed.active().document.lineAt(0), "");

    // Ctrl+K t: cursor en A (B0, pos 1)
    openSelector(ed);
    press(ed, InputEventType::InsertNewline);
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK(ed.state_ == State::Seleccion);      // vuelve a seleccion...
    CHECK(ed.hasSelection());
    CHECK_EQ(span(), "world");                 // ...con "world" aun seleccionado
}

// ---------------------------------------------------------------------------
// Ctrl+K w : cerrar buffer
// ---------------------------------------------------------------------------

TEST(buffers_ctrl_k_w_closes_active_and_activates_neighbor) {
    Editor ed;

    newBuffer(ed);                         // B1 activo
    newBuffer(ed);                         // B2 activo
    closeBuffer(ed);                       // cierra B2 (SinNombre2, el ultimo)
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(2));
    CHECK_EQ(ed.buffers.buffers_[0].unnamedName, "SinNombre");
    CHECK_EQ(ed.buffers.buffers_[1].unnamedName, "SinNombre1");

    // No abre el selector: activa el vecino que hereda la ranura
    // (clamp al final, aqui indice 1).
    CHECK(ed.state_ == State::Navegacion);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().unnamedName, "SinNombre1");
}

TEST(buffers_ctrl_k_w_close_middle_buffer_preserves_others) {
    Editor ed;

    type(ed, "AAA");
    press(ed, InputEventType::Escape);

    newBuffer(ed);
    type(ed, "BBB");
    press(ed, InputEventType::Escape);

    newBuffer(ed);
    type(ed, "CCC");
    press(ed, InputEventType::Escape);

    // activar el buffer del medio (B1)
    ed.activateBuffer(1);
    ed.buffers.buffers_[1].modified = false; // limpio para cerrar
    ed.buffers.buffers_[1].originalSnapshot_ = ed.buffers.buffers_[1].document.snapshot();
    closeBuffer(ed);
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(2));
    CHECK_EQ(ed.active().document.lineAt(0), "CCC"); // hereda la ranura 1
    CHECK_EQ(ed.buffers.buffers_[0].document.lineAt(0), "AAA");
    CHECK(ed.state_ == State::Navegacion);
}

TEST(buffers_ctrl_k_w_last_buffer_resets_not_removes) {
    Editor ed;

    type(ed, "contenido");
    press(ed, InputEventType::Escape);
    ed.active().modified = false; // limpio para cerrar
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    closeBuffer(ed);
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK_EQ(ed.active().document.lineCount(), 1);
    CHECK_EQ(ed.active().document.lineAt(0), "");
    CHECK(ed.active().filename.empty());
    CHECK(!ed.active().modified);
    CHECK(ed.state_ == State::Navegacion);

    // El nombre nuevo es generico y distinto del anterior.
    CHECK_EQ(ed.active().unnamedName, "SinNombre1");
}

TEST(buffers_ctrl_k_w_modified_buffer_blocked) {
    Editor ed;

    type(ed, "x"); // modificado
    CHECK(ed.active().modified);
    closeBuffer(ed);
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1)); // no se cerro
    CHECK(ed.active().modified);
    CHECK_EQ(ed.active().document.lineAt(0), "x");
    CHECK(ed.state_ == State::Interaccion);  // vuelve al modo previo
    CHECK_EQ(ed.statusMessage_,"Buffer modificado: guarda con Ctrl+K s o restaura.");
}

TEST(buffers_ctrl_k_w_modified_blocked_until_save) {
    TempFile f;
    Editor ed;

    ed.loadIntoActiveBuffer(f.path);
    type(ed, "x");
    press(ed, InputEventType::Escape);
    closeBuffer(ed); // bloqueado
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));
    CHECK(ed.active().modified);

    save(ed);
    CHECK(!ed.active().modified);

    closeBuffer(ed); // ahora si (ultimo buffer -> reset)
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));
    CHECK_EQ(ed.active().document.lineAt(0), "");
    CHECK(ed.state_ == State::Navegacion);
}

// Ctrl+K Ctrl+W sobre un archivo SIN cambios
// cierra el buffer activo igual que Ctrl+K w y deja la sesion en condiciones de salir
TEST(buffers_ctrl_k_ctrl_w_clean_file_closes_and_can_quit) {
    Editor ed;
    TempFile f;
    f.write("original");

    CHECK(ed.loadIntoActiveBuffer(f.path));   // B0 limpio con nombre
    newBuffer(ed);                            // B1 activo, para que B0 se elimine
    ed.activateBuffer(0);
    CHECK(!ed.active().modified);
    CHECK_EQ(ed.buffers.count(), 2);

    forceCloseBuffer(ed);
    CHECK_EQ(ed.buffers.count(), 1);
    CHECK_EQ(ed.active().filename, "");       // queda el buffer nuevo
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
    CHECK(ed.isRunning());

    safeQuit(ed);                             // nada modificado: sale
    CHECK(!ed.isRunning());
}

// Ctrl+K Ctrl+W con cambios sin guardar:
// descarta los cambios, cierra el buffer y permite salir sin bloquear por el flag modified.
// El archivo en disco conserva su contenido original.
TEST(buffers_ctrl_k_ctrl_w_modified_file_discards_and_can_quit) {
    Editor ed;
    TempFile f;
    f.write("original");

    CHECK(ed.loadIntoActiveBuffer(f.path));
    newBuffer(ed);
    ed.activateBuffer(0);                      // B0 con nombre, activo
    type(ed, "cambio");                        // lo deja modificado
    press(ed, InputEventType::Escape);
    CHECK(ed.active().modified);

    forceCloseBuffer(ed);
    CHECK_EQ(ed.buffers.count(), 1);           // se cerro pese a estar modificado
    CHECK_EQ(fileContent(f.path), "original"); // los cambios NO se guardaron
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
    CHECK(ed.isRunning());

    safeQuit(ed);                              // ya no hay modificados: sale
    CHECK(!ed.isRunning());
}

// Con un solo buffer,
// Ctrl+K Ctrl+W conserva el comportamiento de Ctrl+K w:
// el buffer no desaparece, se reinicia vacio y sin nombre.
TEST(buffers_ctrl_k_ctrl_w_single_buffer_same_as_ctrl_k_w) {
    Editor forzado;
    type(forzado, "cambios");
    press(forzado, InputEventType::Escape);
    CHECK(forzado.active().modified);
    forceCloseBuffer(forzado);

    // Referencia: Ctrl+K w sobre un unico buffer limpio (ResetLast).
    Editor normal;
    closeBuffer(normal);

    for (Editor* ed : {&forzado, &normal}) {
        CHECK_EQ(ed->buffers.count(), 1);
        CHECK_EQ(ed->buffers.activeIndex(), 0);
        CHECK_EQ(ed->active().document.lineCount(), 1);
        CHECK_EQ(ed->active().document.lineAt(0), "");
        CHECK(ed->active().filename.empty());
        CHECK(!ed->active().modified);
        CHECK_EQ(static_cast<int>(ed->state_), static_cast<int>(State::Navegacion));
        CHECK_EQ(ed->active().unnamedName, "SinNombre1");
    }
}

// Regresión: el reset del último buffer reemplaza el Document
// (move assignment mueve callbacks) y debe reenganchar el callback de dirty y
// limpiar el SyntaxCache. Sin rebind, las ediciones posteriores no marcan
// dirty y el coloreado queda stale con el tiempo.
TEST(buffers_reset_last_buffer_rebinds_syntax_cache_callback) {
    Editor ed;
    Buffer& before = ed.active();
    before.document.restore({"int a;", "int b;"});
    before.syntaxCache.setLanguage(SyntaxLanguage::Cpp);
    before.syntaxCache.ensureValid(before.document, before.document.lineCount());
    CHECK(before.syntaxCache.dirtyFrom() == INT_MAX);

    closeBuffer(ed); // Ctrl+K w sobre el único buffer -> ResetLast
    CHECK_EQ(ed.buffers.count(), 1);

    Buffer& after = ed.active();
    CHECK_EQ(after.document.lineCount(), 1);
    // Un documento de una sola línea invalida full en cada edición
    // (a==0 && b==lineCount-1); para observar el dirty incremental por
    // callback hace falta más de una línea y editar una del medio.
    after.document.restore({"l0", "l1", "l2", "l3"});
    after.syntaxCache.setLanguage(SyntaxLanguage::Cpp);
    after.syntaxCache.ensureValid(after.document, after.document.lineCount());
    CHECK(after.syntaxCache.dirtyFrom() == INT_MAX);

    after.document.insertText(2, 0, "x");
    CHECK_EQ(after.syntaxCache.dirtyFrom(), 2);
    CHECK_EQ(after.syntaxCache.dirtyMax(), 2);
}

TEST(buffers_ctrl_k_w_modified_multi_buffer_blocked) {
    Editor ed;

    type(ed, "x");                         // B0 modificado
    newBuffer(ed);                         // B1 activo, sin modificar
    closeBuffer(ed);                       // cierra B1 -> B0 hereda la ranura
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));
    CHECK(ed.state_ == State::Navegacion); // sin modal al cerrar
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK(ed.active().modified);

    closeBuffer(ed);                       // B0 modificado -> bloqueado
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));
    CHECK(ed.active().modified);
    CHECK_EQ(ed.active().document.lineAt(0), "x");
    CHECK(ed.state_ == State::Navegacion);
}

// ---------------------------------------------------------------------------
// Cierre desde el selector: 'w' / Ctrl+W (dentro de Ctrl+K t)
// ---------------------------------------------------------------------------

// 'w' cierra el buffer CORRECTO: con multiples buffers abiertos se navega
// a una entrada que no es la activa y 'w' cierra esa (un buffer menos);
// el activo no cambia, el selector sigue abierto y el cursor queda
// ajustado a la lista nueva.
TEST(buffers_selector_w_closes_buffer_under_cursor) {
    Editor ed;
    TempFile fa;
    TempFile fb;
    TempFile fc;
    fa.write("AAA");
    fb.write("BBB");
    fc.write("CCC");

    CHECK(ed.loadIntoActiveBuffer(fa.path));   // B0 = AAA (Navegacion)
    newBuffer(ed);                             // B1
    CHECK(ed.loadIntoActiveBuffer(fb.path));   // B1 = BBB
    newBuffer(ed);                             // B2
    CHECK(ed.loadIntoActiveBuffer(fc.path));   // B2 = CCC (activo)
    CHECK_EQ(ed.buffers.count(), 3);

    openSelector(ed);
    CHECK(ed.state_ == State::BufferSelector);
    // MRU = [B2, B1, B0]; el cursor arranca en la posicion 1 (B1 = BBB).
    CHECK_EQ(ed.bufferSelectorIndex_, 1);
    press(ed, InputEventType::MoveDown);       // posicion 2: B0 = AAA
    CHECK_EQ(ed.bufferSelectorIndex_, 2);

    pressEvent(ed, insert('w'));               // cierra el buffer del cursor (B0)

    // Un buffer menos, y es el del cursor: B0 = AAA.
    CHECK_EQ(ed.buffers.count(), 2);
    CHECK_EQ(ed.buffers.buffers_[0].filename, fb.path);
    CHECK_EQ(ed.buffers.buffers_[1].filename, fc.path);
    // El cerrado no era el activo: B2 = CCC sigue activo.
    CHECK_EQ(ed.active().filename, fc.path);
    // El selector queda abierto (quedan 2) y el cursor se ajusta.
    CHECK(ed.state_ == State::BufferSelector);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);
}

// 'w' sobre el buffer activo (cursor en posicion 0) cuando quedan dos:
// el frente MRU siguiente pasa a activo y el selector sigue abierto.
TEST(buffers_selector_w_close_active_stays_with_two_buffers) {
    Editor ed;
    TempFile fa;
    TempFile fb;
    TempFile fc;
    fa.write("AAA");
    fb.write("BBB");
    fc.write("CCC");

    CHECK(ed.loadIntoActiveBuffer(fa.path));
    newBuffer(ed);
    CHECK(ed.loadIntoActiveBuffer(fb.path));
    newBuffer(ed);
    CHECK(ed.loadIntoActiveBuffer(fc.path));

    openSelector(ed);
    press(ed, InputEventType::MoveUp);         // posicion 0: B2 = CCC (activo)
    CHECK_EQ(ed.bufferSelectorIndex_, 0);

    pressEvent(ed, insert('w'));

    CHECK_EQ(ed.buffers.count(), 2);
    CHECK(ed.state_ == State::BufferSelector); // quedan 2: se sigue en el selector
    // El cerrado era el activo: B1 = BBB pasa a activo.
    CHECK_EQ(ed.active().filename, fb.path);
    CHECK_EQ(ed.bufferSelectorIndex_, 0);      // cursor sobre el nuevo activo
}

// Regresion: al cerrar el buffer activo desde el selector cuando quedan
// dos o mas, el nuevo activo puede tener seleccion. priorState_ debe
// reconciliarse con ella: ESC sale del selector en un modo consistente
// con la seleccion (Seleccion si hay rango), no en el modo viejo con el
// que se habia entrado al selector.
TEST(buffers_selector_close_active_reconciles_prior_state_for_escape) {
    Editor ed;
    TempFile fa;
    TempFile fb;
    TempFile fc;
    fa.write("AAA");
    fb.write("BBB");
    fc.write("CCC");

    CHECK(ed.loadIntoActiveBuffer(fa.path));   // B0 = AAA
    newBuffer(ed);
    CHECK(ed.loadIntoActiveBuffer(fb.path));   // B1 = BBB
    newBuffer(ed);
    CHECK(ed.loadIntoActiveBuffer(fc.path));   // B2 = CCC (activo)

    // B0 con una seleccion real (no degenerada).
    ed.activateBuffer(0);
    press(ed, InputEventType::MoveHome);
    pressEvent(ed, insert('s'));               // modo Seleccion
    press(ed, InputEventType::MoveRight);      // selecciona "A"
    CHECK(ed.hasSelection());
    CHECK(ed.state_ == State::Seleccion);

    // Volver a B2 (sin seleccion): el modo reconcilia a Navegacion.
    ed.activateBuffer(2);
    CHECK(ed.state_ == State::Navegacion);
    CHECK(!ed.hasSelection());

    // Selector desde Navegacion: priorState_ = Navegacion.
    openSelector(ed);
    CHECK(ed.state_ == State::BufferSelector);
    // MRU = [B2, B0, B1]; subir el cursor a la posicion 0: B2 = CCC (activo).
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.bufferSelectorIndex_, 0);

    pressEvent(ed, insert('w'));               // cierra el activo; pasa B0

    CHECK_EQ(ed.buffers.count(), 2);
    CHECK(ed.state_ == State::BufferSelector); // el selector sigue abierto
    CHECK_EQ(ed.active().filename, fa.path);   // B0 = AAA con seleccion
    CHECK(ed.hasSelection());
    assertBuffersConsistent(ed);

    // ESC: vuelve a un modo consistente con la seleccion de B0.
    press(ed, InputEventType::Escape);
    CHECK(ed.state_ == State::Seleccion);
    CHECK(ed.hasSelection());
    assertBuffersConsistent(ed);
}

// Dos buffers, se cierra uno desde el selector: transicion al unico
// archivo abierto (se sale del selector; con un solo buffer el selector
// ni siquiera se abre).
TEST(buffers_selector_close_one_of_two_transitions_to_only_file) {
    Editor ed;
    TempFile fa;
    TempFile fb;
    fa.write("AAA");
    fb.write("BBB");

    CHECK(ed.loadIntoActiveBuffer(fa.path));   // B0
    newBuffer(ed);
    CHECK(ed.loadIntoActiveBuffer(fb.path));   // B1 activo
    CHECK_EQ(ed.buffers.count(), 2);

    openSelector(ed);
    CHECK(ed.state_ == State::BufferSelector);
    // MRU = [B1, B0]; cursor en posicion 1: B0 = AAA (segundo plano).
    pressEvent(ed, insert('w'));               // cierra B0

    CHECK_EQ(ed.buffers.count(), 1);
    CHECK(ed.state_ == State::Navegacion);     // sale del selector
    CHECK_EQ(ed.active().filename, fb.path);   // el unico archivo abierto
    CHECK_EQ(ed.buffers.activeIndex(), 0);
}

// 'w' sobre un buffer guardado (sin cambios sin guardar): cierra.
TEST(buffers_selector_w_closes_saved_buffer) {
    Editor ed;
    TempFile fa;
    TempFile fb;
    fa.write("AAA");
    fb.write("BBB");

    CHECK(ed.loadIntoActiveBuffer(fa.path));
    newBuffer(ed);
    CHECK(ed.loadIntoActiveBuffer(fb.path));   // B1 activo
    press(ed, InputEventType::MoveEnd);
    type(ed, "!");                             // cambios sin guardar
    save(ed);                                  // Ctrl+K s: guardado
    CHECK(!ed.active().modified);
    CHECK_EQ(fileContent(fb.path), "BBB!");

    openSelector(ed);
    press(ed, InputEventType::MoveUp);         // cursor sobre B1 (guardado)
    CHECK_EQ(ed.bufferSelectorIndex_, 0);
    pressEvent(ed, insert('w'));

    CHECK_EQ(ed.buffers.count(), 1);
    CHECK(ed.state_ == State::Navegacion);
    CHECK_EQ(ed.active().filename, fa.path);   // transicion al unico
}

// Igual con Ctrl+W sobre un buffer guardado: cierra.
TEST(buffers_selector_ctrl_w_closes_saved_buffer) {
    Editor ed;
    TempFile fa;
    TempFile fb;
    fa.write("AAA");
    fb.write("BBB");

    CHECK(ed.loadIntoActiveBuffer(fa.path));
    newBuffer(ed);
    CHECK(ed.loadIntoActiveBuffer(fb.path));
    press(ed, InputEventType::MoveEnd);
    type(ed, "!");
    save(ed);
    CHECK(!ed.active().modified);

    openSelector(ed);
    press(ed, InputEventType::MoveUp);         // cursor sobre B1 (guardado)
    press(ed, InputEventType::ForceCloseBuffer);

    CHECK_EQ(ed.buffers.count(), 1);
    CHECK(ed.state_ == State::Navegacion);
    CHECK_EQ(ed.active().filename, fa.path);
}

// 'w' con cambios sin guardar NO cierra: bloquea con aviso, se sigue en
// el selector y el buffer con su contenido quedan intactos.
TEST(buffers_selector_w_modified_buffer_blocked) {
    Editor ed;
    TempFile fa;
    TempFile fb;
    fa.write("AAA");
    fb.write("BBB");

    CHECK(ed.loadIntoActiveBuffer(fa.path));
    newBuffer(ed);
    CHECK(ed.loadIntoActiveBuffer(fb.path));
    press(ed, InputEventType::MoveEnd);
    type(ed, "!");                             // B1 con cambios
    CHECK(ed.active().modified);

    openSelector(ed);
    press(ed, InputEventType::MoveUp);         // cursor sobre B1 (modificado)
    CHECK_EQ(ed.bufferSelectorIndex_, 0);

    pressEvent(ed, insert('w'));

    CHECK_EQ(ed.buffers.count(), 2);           // no se cerro
    CHECK(ed.state_ == State::BufferSelector); // sigue en el selector
    CHECK(ed.buffers.at(1).modified);          // B1 intacto
    CHECK_EQ(ed.active().filename, fb.path);   // el activo no cambia
    CHECK_EQ(ed.statusMessage_, "Buffer modificado: guarda con Ctrl+K s o restaura.");
}

// Ctrl+W con cambios sin guardar cierra: descarta los cambios (el archivo
// en disco conserva su contenido original) y transiciona al unico archivo
// abierto.
TEST(buffers_selector_ctrl_w_modified_buffer_discards_and_closes) {
    Editor ed;
    TempFile fa;
    TempFile fb;
    fa.write("AAA");
    fb.write("BBB");

    CHECK(ed.loadIntoActiveBuffer(fa.path));
    newBuffer(ed);
    CHECK(ed.loadIntoActiveBuffer(fb.path));
    press(ed, InputEventType::MoveEnd);
    type(ed, "!");                             // B1 con cambios
    CHECK(ed.active().modified);

    openSelector(ed);
    press(ed, InputEventType::MoveUp);         // cursor sobre B1 (modificado)
    press(ed, InputEventType::ForceCloseBuffer);

    CHECK_EQ(ed.buffers.count(), 1);           // se cerro pese a estar modificado
    CHECK_EQ(fileContent(fb.path), "BBB");     // los cambios NO se guardaron
    CHECK(ed.state_ == State::Navegacion);     // transicion al unico
    CHECK_EQ(ed.active().filename, fa.path);
}

TEST(buffers_save_unnamed_buffer_opens_save_as_filebrowser) {
    Editor ed;

    type(ed, "hola");
    press(ed, InputEventType::Escape);
    openSaveAs(ed);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));

    // saveAsFileName_ se prefill con "" para buffer sin nombre
    CHECK_EQ(ed.saveAsFileName_, "");
    CHECK(ed.active().modified);
    CHECK(ed.active().filename.empty());
    CHECK_EQ(ed.active().document.lineAt(0), "hola");
}

TEST(buffers_save_as_filebrowser_collects_typed_filename) {
    Editor ed;

    type(ed, "hola");
    press(ed, InputEventType::Escape);
    openSaveAs(ed);
    clearPrompt(ed);
    typePrompt(ed, "nuevo.txt");
    CHECK_EQ(ed.saveAsFileName_, "nuevo.txt");
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));
    CHECK(ed.active().filename.empty());
    CHECK(ed.active().modified);
}

TEST(buffers_save_as_filebrowser_backspace_removes_characters) {
    Editor ed;

    openSaveAs(ed);
    clearPrompt(ed);
    typePrompt(ed, "abc");
    press(ed, InputEventType::Backspace);
    CHECK_EQ(ed.saveAsFileName_, "ab");

    press(ed, InputEventType::Backspace);
    press(ed, InputEventType::Backspace);
    CHECK_EQ(ed.saveAsFileName_, "");
}

TEST(buffers_save_as_filebrowser_backspace_on_empty_is_noop) {
    Editor ed;
    openSaveAs(ed);
    clearPrompt(ed);
    press(ed, InputEventType::Backspace);
    CHECK_EQ(ed.saveAsFileName_, "");
}

TEST(buffers_save_as_filebrowser_ignores_other_keys) {
    Editor ed;

    openSaveAs(ed);
    clearPrompt(ed);
    typePrompt(ed, "abc");
    press(ed, InputEventType::MoveRight);  // no-op en SaveAsFileBrowser
    CHECK_EQ(ed.saveAsFileName_, "abc");
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));

    // Prefix (Ctrl+K) cancela el modal
    press(ed, InputEventType::Prefix);
    CHECK(static_cast<int>(ed.state_) != static_cast<int>(State::SaveAsFileBrowser));
}

// Contrato basename:
// '/' y '\' se filtran del input
// (el directorio solo cambia navegando carpetas con Enter, nunca editando el nombre).
TEST(buffers_save_as_filebrowser_rejects_slashes_in_filename) {
    Editor ed;

    openSaveAs(ed);
    clearPrompt(ed);
    typePrompt(ed, "a/b\\c");
    CHECK_EQ(ed.saveAsFileName_, "abc");
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));
    CHECK(ed.statusMessage_.text.find("carpeta") != std::string::npos);
}

// Contrato basename:
// "." y ".." no se confirman
// (escaparian del directorio seleccionado).
// El modal se queda, no se escribe nada y el input se conserva para corregir.
TEST(buffers_save_as_filebrowser_dot_names_rejected_on_commit) {
    Editor ed;
    TempDir t;
    CwdGuard g;
    g.enter(t.path);

    type(ed, "x");
    press(ed, InputEventType::Escape);
    openSaveAs(ed);
    const int countBefore = ed.buffers.count();
    const std::string pathBefore = ed.fileBrowser.path_;

    clearPrompt(ed);
    typePrompt(ed, "..");
    saveAsConfirm(ed);  // Ctrl+S: debe rechazar
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));
    CHECK_EQ(ed.saveAsFileName_, "..");
    CHECK(ed.active().filename.empty());
    CHECK_EQ(ed.buffers.count(), countBefore);
    CHECK_EQ(ed.fileBrowser.path_, pathBefore);  // no escapo del directorio
    CHECK(ed.statusMessage_.text.find("invalido") != std::string::npos);

    clearPrompt(ed);
    typePrompt(ed, ".");
    saveAsConfirm(ed);  // Ctrl+S: debe rechazar
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));
    CHECK(ed.active().filename.empty());
    CHECK_EQ(ed.buffers.count(), countBefore);
    CHECK_EQ(ed.fileBrowser.path_, pathBefore);
}

// Directorio aislado:
// el browser arranca en cwd y el nombre se resuelve contra el
// (sin rutas fijas en /tmp que colisionen entre corridas).
TEST(buffers_save_as_ctrl_s_saves_file) {
    Editor ed;
    TempDir t;
    CwdGuard g;
    g.enter(t.path);

    type(ed, "hola");
    press(ed, InputEventType::Escape);
    openSaveAs(ed);
    clearPrompt(ed);
    typePrompt(ed, "nuevo.txt");
    saveAsConfirm(ed);  // Ctrl+S
    CHECK(!ed.active().modified);

    const std::string expected = t.path + "/nuevo.txt";
    CHECK_EQ(ed.active().filename, expected);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::Navegacion));
    CHECK(ed.statusMessage_.text.find("Guardado") != std::string::npos);
    CHECK_EQ(fileContent(expected), "hola");

    type(ed, "!");
    press(ed, InputEventType::Escape);
    save(ed);
    CHECK(!ed.active().modified);
    CHECK_EQ(ed.statusMessage_, "Guardado.");
}

// Ctrl+K n -> escribir -> Ctrl+K Save As -> guardar.
// Al confirmar: filename actualizado, SinNombre deja de mostrarse, modified == false.
// Luego Ctrl+K Ctrl+S guarda de nuevo en el mismo path (sin prompt).
TEST(buffers_save_as_on_new_buffer_updates_name_and_display) {
    Editor ed;
    TempFile f;
    CwdGuard g;
    g.enter(std::filesystem::path(f.path).parent_path().string());

    newBuffer(ed);
    CHECK_EQ(ed.active().unnamedName, "SinNombre1");

    type(ed, "hello");
    press(ed, InputEventType::Escape);
    CHECK(ed.active().filename.empty());
    CHECK_EQ(ed.active().displayName(), "SinNombre1");

    openSaveAs(ed);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));
    clearPrompt(ed);
    typePrompt(ed, std::filesystem::path(f.path).filename().string());
    saveAsConfirm(ed);
    CHECK(!ed.active().filename.empty());
    CHECK_EQ(ed.active().filename, f.path);

    const std::string base = f.path.substr(f.path.find_last_of('/') + 1);
    CHECK_EQ(ed.active().displayName(), base);
    CHECK(!ed.active().modified);

    type(ed, "!");
    press(ed, InputEventType::Escape);
    CHECK(ed.active().modified);
    save(ed);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::Navegacion));
    CHECK(!ed.active().modified);

    std::ifstream in(f.path);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "hello!");
}

// Ctrl+K n -> escribir -> Ctrl+K Save As -> Esc:
// se cancela sin perder nada.
// El buffer sigue sin nombre (SinNombre),
// el contenido esta intacto y el estado sigue marcado como modificado.
TEST(buffers_save_as_cancel_keeps_new_buffer_untouched) {
    TempFile f;
    Editor ed;

    newBuffer(ed);
    type(ed, "hello");
    press(ed, InputEventType::Escape);
    CHECK_EQ(ed.active().document.lineAt(0), "hello");
    CHECK(ed.active().modified);

    const size_t undoSize = ed.active().undoStack.size();
    openSaveAs(ed);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));

    clearPrompt(ed);
    typePrompt(ed, std::filesystem::path(f.path).filename().string());
    press(ed, InputEventType::Escape);
    CHECK_EQ(ed.active().filename, std::string());
    CHECK_EQ(ed.active().unnamedName, "SinNombre1");
    CHECK_EQ(ed.active().displayName(), "SinNombre1");
    CHECK_EQ(ed.active().document.lineAt(0), "hello");
    CHECK(ed.active().modified);
    CHECK_EQ(ed.active().undoStack.size(), undoSize);
    CHECK(!std::ifstream(f.path).good());
}

TEST(buffers_save_as_cancel_with_escape) {
    TempFile f;
    Editor ed;

    type(ed, "hola");
    press(ed, InputEventType::Escape);
    openSaveAs(ed);
    clearPrompt(ed);
    typePrompt(ed, std::filesystem::path(f.path).filename().string());
    press(ed, InputEventType::Escape);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::Navegacion));
    CHECK(ed.active().filename.empty());
    CHECK(ed.active().modified);
    CHECK_EQ(ed.statusMessage_, "Guardado cancelado.");

    std::ifstream in(f.path);
    CHECK(!in.is_open());
}

// Abierto desde Interaccion, ESC devuelve a Interaccion.
TEST(buffers_save_as_cancel_returns_to_prior_mode) {
    Editor ed;

    type(ed, "hola");                       // Interaccion
    openSaveAs(ed);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));

    press(ed, InputEventType::Escape);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::Interaccion));
}

TEST(buffers_save_as_empty_filename_stays_in_filebrowser) {
    Editor ed;

    openSaveAs(ed);
    clearPrompt(ed);
    saveAsConfirm(ed);  // Ctrl+S con nombre vacío
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));
    CHECK(ed.active().filename.empty());
    CHECK(ed.statusMessage_.text.find("vacio") != std::string::npos);
}

// Una carpeta existente no puede convertirse en destino de archivo:
// el nombre se trata como basename y el commit rechaza lo que resuelve
// a un directorio (rama isDirectory de commitSaveAsFileBrowser).
TEST(buffers_save_as_directory_rejected) {
    Editor ed;
    TempDir t;
    CwdGuard g;
    g.enter(t.path);
    std::filesystem::create_directories(t.path + "/sub");

    type(ed, "hola");
    press(ed, InputEventType::Escape);
    openSaveAs(ed);
    clearPrompt(ed);
    typePrompt(ed, "sub");
    saveAsConfirm(ed);  // Ctrl+S: debe rechazar, no guardar
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));
    CHECK(ed.statusMessage_.text.find("Es una carpeta") != std::string::npos);
    CHECK_EQ(ed.saveAsFileName_, "sub");  // input conservado para corregir
    CHECK(ed.active().filename.empty());
    CHECK(ed.active().modified);
    CHECK_EQ(ed.buffers.count(), 1);
    CHECK(std::filesystem::is_directory(t.path + "/sub"));  // sigue siendo dir
}

TEST(buffers_save_as_resolves_relative_path_against_cwd) {
    Editor ed;
    TempDir t;
    CwdGuard g;
    g.enter(t.path);

    type(ed, "rel");
    press(ed, InputEventType::Escape);
    openSaveAs(ed);
    clearPrompt(ed);
    typePrompt(ed, "notas.txt");
    saveAsConfirm(ed);  // Ctrl+S
    CHECK(!ed.active().modified);
    CHECK_EQ(ed.active().filename, t.path + "/notas.txt");
    CHECK_EQ(fileContent(t.path + "/notas.txt"), "rel");
}

// saveAsFileName_ está vacío para buffer sin nombre
TEST(buffers_save_as_unnamed_prefills_empty_filename) {
    Editor ed;
    openSaveAs(ed);
    CHECK_EQ(ed.saveAsFileName_, "");
}

TEST(buffers_save_as_unnamed_editable_filename) {
    Editor ed;
    TempFile f;
    // El browser arranca en cwd: entrar al directorio del destino.
    CwdGuard g;
    g.enter(std::filesystem::path(f.path).parent_path().string());
    type(ed, "hi");
    press(ed, InputEventType::Escape);
    openSaveAs(ed);
    // saveAsFileName_ está vacío inicialmente
    CHECK_EQ(ed.saveAsFileName_, "");

    clearPrompt(ed);
    typePrompt(ed, std::filesystem::path(f.path).filename().string());
    saveAsConfirm(ed);  // Ctrl+S
    CHECK_EQ(ed.active().filename, f.path);
    CHECK(!ed.active().modified);
}

TEST(buffers_save_as_copy_prefills_current_filename) {
    TempFile f;
    f.write("x");
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(f.path));

    openSaveAs(ed);
    // saveAsFileName_ se prefill con el nombre del archivo actual
    CHECK_EQ(ed.saveAsFileName_, std::filesystem::path(f.path).filename().string());
}

// Núcleo del UX SaveAs, verificado a la vez:
// buffer con nombre en <dir>/foo/bar.txt -> el browser arranca en <dir>/foo
// (directorio del archivo, no cwd) Y el input se prellena con "bar.txt".
TEST(buffers_save_as_starts_in_file_directory_with_prefilled_name) {
    TempDir t;
    std::filesystem::create_directories(t.path + "/foo");
    const std::string orig = t.path + "/foo/bar.txt";
    {
        std::ofstream f(orig, std::ios::binary);
        f << "x";
    }

    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(orig));

    openSaveAs(ed);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));
    CHECK_EQ(ed.fileBrowser.path_, t.path + "/foo");
    CHECK_EQ(ed.saveAsFileName_, "bar.txt");
}

// Fuente dentro del dir aislado:
// el browser arranca en el dir del archivo abierto, asi el nombre editado cae tambien ahi.
TEST(buffers_save_as_copy_allows_editing_filename) {
    Editor ed;
    TempDir t;
    const std::string orig = t.path + "/orig.txt";
    {
        std::ofstream f(orig, std::ios::binary);
        f << "x";
    }
    CwdGuard g;
    g.enter(t.path);
    CHECK(ed.loadIntoActiveBuffer(orig));

    openSaveAs(ed);
    // saveAsFileName_ tiene el nombre del archivo original
    CHECK_EQ(ed.saveAsFileName_, "orig.txt");

    clearPrompt(ed);
    typePrompt(ed, "copia.txt");
    saveAsConfirm(ed);  // Ctrl+S
    CHECK_EQ(ed.active().filename, t.path + "/copia.txt");
    CHECK(!ed.active().modified);
    CHECK_EQ(fileContent(t.path + "/copia.txt"), "x");
    CHECK_EQ(fileContent(orig), "x");  // el original intacto
}

// Flujo real de cambio de directorio por navegacion:
// crear temp/sub/, abrir Save As en temp, seleccionar sub/,
// Enter, escribir copia.txt,
// Ctrl+S => temp/sub/copia.txt.
TEST(buffers_save_as_unnamed_user_can_change_directory) {
    Editor ed;
    TempDir t;
    CwdGuard g;
    g.enter(t.path);
    std::filesystem::create_directories(t.path + "/sub");

    type(ed, "data");
    press(ed, InputEventType::Escape);
    openSaveAs(ed);
    CHECK_EQ(ed.fileBrowser.path_, t.path);

    int dirIdx = -1;
    for (int i = 0; i < static_cast<int>(ed.fileBrowser.entries_.size()); ++i) {
        const auto& e = ed.fileBrowser.entries_[static_cast<size_t>(i)];
        if (e.isDirectory && e.name == "sub") { dirIdx = i; break; }
    }
    CHECK(dirIdx >= 0);

    while (ed.fileBrowser.index_ < dirIdx) press(ed, InputEventType::MoveDown);
    while (ed.fileBrowser.index_ > dirIdx) press(ed, InputEventType::MoveUp);
    press(ed, InputEventType::MoveRight);  // Flecha derecha: entra a sub
    CHECK_EQ(ed.fileBrowser.path_, t.path + "/sub");
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::SaveAsFileBrowser));

    clearPrompt(ed);
    typePrompt(ed, "copia.txt");
    press(ed, InputEventType::InsertNewline);  // Enter: confirma guardado
    CHECK_EQ(ed.active().filename, t.path + "/sub/copia.txt");
    CHECK(!ed.active().modified);
    CHECK_EQ(fileContent(t.path + "/sub/copia.txt"), "data");
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::Navegacion));
}

TEST(buffers_invariants_always_at_least_one_buffer) {
    Editor ed;
    newBuffer(ed);
    newBuffer(ed);
    closeBuffer(ed);
    press(ed, InputEventType::Escape);
    closeBuffer(ed);
    press(ed, InputEventType::Escape);
    closeBuffer(ed);
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));

    assertBuffersConsistent(ed);
    // El editor sigue operable tras "cerrar todo".
    type(ed, "sigo vivo");
    CHECK_EQ(ed.active().document.lineAt(0), "sigo vivo");
}

// Escenario del punto 13: seleccionar todo en A, cambiar a B y la seleccion no puede aparecer en B.
TEST(buffers_invariants_switch_never_mixes_selection) {
    Editor ed;
    type(ed, "aaaaaaaa");
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    pressEvent(ed, insert('s'));
    pressEvent(ed, insert('a'));            // seleccion total en B0
    CHECK(ed.hasSelection());

    newBuffer(ed);
    CHECK(!ed.hasSelection());         // B1 sin seleccion
    CHECK(!ed.active().selection.has_value());

    ed.activateBuffer(0);
    CHECK(ed.hasSelection());          // B0 la conserva
}

TEST(buffers_buffer_stress_mixed_operations) {
    Editor ed;
    type(ed, "hola");
    newBuffer(ed);
    type(ed, "mundo");
    newBuffer(ed);
    type(ed, "x");
    press(ed, InputEventType::Escape);
    assertBuffersConsistent(ed);

    unsigned long seed = 4242;
    auto rnd = [&seed]() {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<int>((seed >> 33) & 0xFFFFFFFF);
    };

    for (int step = 0; step < 1000; ++step) {
        const int k = rnd() % 10;
        InputEvent e;
        switch (k) {
            case 0:
            case 1:
            case 8:
                e.type = InputEventType::InsertChar;
                e.text = std::string(1, static_cast<char>('a' + (rnd() % 26)));
                break;
            case 2:
                e.type = static_cast<InputEventType>(
                    static_cast<int>(InputEventType::MoveLeft) + (rnd() % 6));
                break;
            case 3:
                e.type = InputEventType::Escape;
                break;
            case 4:
                e.type = (rnd() % 2) ? InputEventType::Undo : InputEventType::Redo;
                break;
            case 5:
                e.type = InputEventType::Prefix;
                break;
            case 6:
                e.type = (rnd() % 2) ? InputEventType::MoveUp : InputEventType::MoveDown;
                break;
            case 7:
                e.type = InputEventType::InsertNewline;
                break;
            default:
                e.type = InputEventType::None;
                break;
        }
        ed.handleEvent(e);
        assertBuffersConsistent(ed);
    }
}

TEST(buffers_renderer_buffer_list_marks_selected) {
    TtyRenderer tr;
    std::string out = tr.buildBufferListScreen({"a.txt", "b.txt", "SinNombre"}, 1, 0, 80, 10);
    // El item activo de la lista lleva el mismo gris que la fila del cursor
    // (listSelected == currentLine: lenguaje ACTIVO unificado)
    // El fondo debe cubrir TODO el ancho de la fila, no solo el texto
    // en vez de asumir el ancho exacto del area de contenido
    // se verifica la FORMA: estilo, texto, padding de espacios, y recien despues el reset.
    std::string styledText = std::string("\x1b[38;2;255;255;255m\x1b[48;2;58;58;58m") + "  b.txt";
    size_t stylePos = out.find(styledText);
    CHECK(stylePos != std::string::npos);

    size_t textEnd = stylePos + styledText.size();
    // El reset no debe estar pegado inmediatamente al texto:
    // tiene que haber padding (espacios) entre medio,
    // prueba de que el fondo cubre el resto de la fila.
    CHECK(out.compare(textEnd, tr.theme().reset.size(), tr.theme().reset) != 0);

    size_t resetPos = out.find(tr.theme().reset, textEnd);
    CHECK(resetPos != std::string::npos);
    CHECK(resetPos > textEnd); // hay espacios de relleno entre medio

    // Todo lo que hay entre el texto y el reset debe ser padding (espacios).
    std::string between = out.substr(textEnd, resetPos - textEnd);
    CHECK(between.find_first_not_of(' ') == std::string::npos);

    CHECK(contains(out, "  a.txt"));
    CHECK(contains(out, "  SinNombre"));
    CHECK(contains(out, "Buffers"));
    CHECK(contains(out, "SELECCIONAR"));
    CHECK(contains(out, "2/3"));
}

TEST(buffers_renderer_buffer_list_first_selected) {
    TtyRenderer tr;

    std::string out = tr.buildBufferListScreen({"a.txt", "b.txt"}, 0, 0, 80, 10);
    std::string styledText = std::string("\x1b[38;2;255;255;255m\x1b[48;2;58;58;58m") + "  a.txt";
    size_t stylePos = out.find(styledText);
    CHECK(stylePos != std::string::npos);

    size_t textEnd = stylePos + styledText.size();
    // Mismo criterio: reset no pegado, hay padding antes.
    CHECK(out.compare(textEnd, tr.theme().reset.size(), tr.theme().reset) != 0);

    size_t resetPos = out.find(tr.theme().reset, textEnd);
    CHECK(resetPos != std::string::npos && resetPos > textEnd);
    CHECK(!contains(out, std::string("\x1b[38;2;255;255;255m\x1b[48;2;58;58;58m") + "  b.txt"));
}

// El selector mantiene el aspecto del editor:
// filas vacias con "~". Ya no dibuja su propia barra en video inverso (MULTIBUFFER):
// produce datos (Buffers | SELECCIONAR | n/total) y se los entrega al chrome comun.
TEST(buffers_renderer_buffer_list_only_unified_bar) {
    TtyRenderer tr;
    std::string out = tr.buildBufferListScreen({"a.txt", "b.txt"}, 1, 0, 80, 10);

    // Filas vacias con el marcador del editor, alineado con las entradas
    // (misma indentacion de 2 espacios) y sin el texto "BUFFERS".
    CHECK(contains(out, "\x1b[K  " + std::string("\x1b[38;2;95;135;95m") + "~" + std::string(tr.theme().reset) + "\r\n"));
    CHECK(!contains(out, "~ BUFFERS"));

    // Ya no hay barra en video inverso MULTIBUFFER:
    // la barra es la del chrome comun con Buffers/SELECCIONAR
    // contador estilo editor, sin Linea/Col ni la ruta del buffer.
    CHECK(!contains(out, "\x1b[7mMULTIBUFFER"));
    CHECK(contains(out, "\x1b[38;2;140;140;140m\x1b[48;2;25;26;27m"));
    CHECK(contains(out, "Buffers"));
    CHECK(contains(out, "SELECCIONAR"));
    CHECK(contains(out, "2/2"));
    CHECK(!contains(out, "Linea:"));
    CHECK(!contains(out, "Col:"));
    CHECK(!contains(out, "a.txt - "));
}

TEST(buffers_buffer_names_include_modified_marker) {
    Editor ed;
    type(ed, "x"); // B0 modificado
    newBuffer(ed); // B1 limpio
    std::vector<std::string> names = ed.bufferNames();
    CHECK_EQ(names.size(), size_t(2));
    // Orden MRU: el activo (B1) primero y el anterior (B0) despues.
    CHECK_EQ(names[0], "SinNombre1");
    CHECK_EQ(names[1], "SinNombre *");
}

// ---------------------------------------------------------------------------
// Orden MRU compartido: activo primero, anterior segundo.
// ---------------------------------------------------------------------------

TEST(buffers_mru_order_follows_activation_history) {
    Editor ed;
    ed.active().unnamedName = "a";
    newBuffer(ed); ed.active().unnamedName = "d";
    newBuffer(ed); ed.active().unnamedName = "c";
    newBuffer(ed); ed.active().unnamedName = "b";
    // a activo
    ed.activateBuffer(0);
    CHECK(ed.bufferNames() == (std::vector<std::string>{"a", "b", "c", "d"}));

    // Abrir d: pasa al frente.
    int dIdx = -1;
    for (int i = 0; i < ed.buffers.count(); ++i)
        if (ed.buffers.at(i).unnamedName == "d") dIdx = i;
    CHECK(dIdx >= 0);
    ed.activateBuffer(dIdx);
    CHECK(ed.bufferNames() == (std::vector<std::string>{"d", "a", "b", "c"}));

    // Abrir a: pasa al frente.
    ed.activateBuffer(0);
    CHECK(ed.bufferNames() == (std::vector<std::string>{"a", "d", "b", "c"}));

    // El selector arranca en el anterior (d) y Enter lo activa.
    openSelector(ed);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);
    CHECK_EQ(ed.active().unnamedName, "a");

    press(ed, InputEventType::InsertNewline);
    CHECK_EQ(ed.active().unnamedName, "d");
    CHECK(ed.bufferNames().front() == "d");
    assertBuffersConsistent(ed);
}

TEST(buffers_mru_new_buffer_goes_to_front_and_active_reopen_is_noop) {
    Editor ed;

    ed.active().unnamedName = "a";
    newBuffer(ed);
    ed.active().unnamedName = "b";
    CHECK(ed.bufferNames() == (std::vector<std::string>{"b", "a"}));

    ed.activateBuffer(0);
    CHECK(ed.bufferNames() == (std::vector<std::string>{"a", "b"}));

    // Reactivar el activo no reordena ni cambia el frente.
    const std::vector<int> before = ed.buffers.mru_;
    ed.activateBuffer(0);
    CHECK(ed.buffers.mru_ == before);
    assertBuffersConsistent(ed);
}

TEST(buffers_mru_open_existing_file_moves_to_front_without_duplicate) {
    TempDir t;
    const std::string a = t.file("a.txt");
    const std::string b = t.file("b.txt");
    Editor ed;

    ed.openFileInBuffer(a);               // crea buffer
    ed.openFileInBuffer(b);               // crea buffer
    CHECK_EQ(ed.buffers.count(), 3);      // SinNombre + a + b

    ed.openFileInBuffer(a);               // reusa el de a
    CHECK_EQ(ed.buffers.count(), 3);      // no duplica
    CHECK_EQ(ed.active().filename, a);
    CHECK_EQ(ed.bufferNames()[0], "a.txt");
    CHECK_EQ(ed.bufferNames()[1], "b.txt");
    assertBuffersConsistent(ed);
}

TEST(buffers_mru_selector_uses_id_not_display_name) {
    TempDir t;
    const std::string d1 = t.dir("uno");
    const std::string d2 = t.dir("dos");
    const std::string p1 = d1 + "/same.txt";
    const std::string p2 = d2 + "/same.txt";
    {
        std::ofstream(p1) << "uno";
        std::ofstream(p2) << "dos";
    }

    Editor ed;
    ed.openFileInBuffer(p1);              // activo p1
    ed.openFileInBuffer(p2);              // activo p2
    CHECK_EQ(ed.active().displayName(), "same.txt");
    CHECK_EQ(ed.active().filename, p2);
    CHECK(ed.bufferNames() == (std::vector<std::string>{p2, p1, "SinNombre"}));

    // Aunque el basename coincida, las rutas distinguen las entradas y el
    // selector sigue activando por ID/posicion, no por texto.
    openSelector(ed);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);

    press(ed, InputEventType::InsertNewline);
    CHECK_EQ(ed.active().filename, p1);

    assertBuffersConsistent(ed);
}

TEST(buffers_duplicate_names_collapse_home_in_paths) {
    const char* rawHome = std::getenv("HOME");
    CHECK(rawHome != nullptr && *rawHome != '\0');
    if (!rawHome || !*rawHome) return;
    const std::string home(rawHome);

    Editor ed;
    ed.active().filename = home + "/docs/data.txt";
    newBuffer(ed);
    ed.active().filename = home + "/work/data.txt";

    CHECK(ed.bufferNames() == (std::vector<std::string>{
        "~/work/data.txt", "~/docs/data.txt"}));
}

TEST(buffers_mru_close_active_activates_previous) {
    Editor ed;
    ed.active().unnamedName = "a";
    newBuffer(ed); ed.active().unnamedName = "b";
    newBuffer(ed); ed.active().unnamedName = "c";
    CHECK(ed.bufferNames() == (std::vector<std::string>{"c", "b", "a"}));

    ed.active().modified = false;
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    closeBuffer(ed);
    CHECK(ed.bufferNames() == (std::vector<std::string>{"b", "a"}));
    CHECK_EQ(ed.active().unnamedName, "b");
    assertBuffersConsistent(ed);
}

TEST(buffers_mru_reset_last_buffer_keeps_id_and_single_mru) {
    Editor ed;
    const int id = ed.active().id;
    closeBuffer(ed);
    CHECK_EQ(ed.buffers.count(), 1);
    CHECK_EQ(ed.active().id, id);
    CHECK_EQ(ed.buffers.mru_.size(), size_t(1));
    CHECK_EQ(ed.buffers.mru_.front(), id);
    assertBuffersConsistent(ed);
}

TEST(buffers_activity_single_buffer_no_change) {
    Editor ed;
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));

    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK(ed.state_ == State::Navegacion);
    // Mensaje de advertencia
    CHECK(ed.statusMessage_ == "No hay buffer anterior.");
}

TEST(buffers_activity_two_buffers_toggle) {
    Editor ed;
    type(ed, "A");                       // B0
    press(ed, InputEventType::Escape);
    newBuffer(ed);                       // B1 activo
    type(ed, "B");
    press(ed, InputEventType::Escape);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().document.lineAt(0), "B");

    previousBuffer(ed);                  // Ctrl+K b -> B0
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK_EQ(ed.active().document.lineAt(0), "A");

    previousBuffer(ed);                  // Ctrl+K b -> B1 (toggle)
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().document.lineAt(0), "B");
}

TEST(buffers_activity_three_buffers_last_activated) {
    Editor ed;
    type(ed, "A");                       // B0
    press(ed, InputEventType::Escape);
    newBuffer(ed);                       // B1
    type(ed, "B");
    press(ed, InputEventType::Escape);
    newBuffer(ed);                       // B2 activo
    type(ed, "C");
    press(ed, InputEventType::Escape);

    previousBuffer(ed);                  // Ctrl+K b -> B1 (ultimo activado)
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().document.lineAt(0), "B");
}

TEST(buffers_activity_via_selector_updates_history) {
    Editor ed;
    type(ed, "A");                       // B0
    press(ed, InputEventType::Escape);
    newBuffer(ed);                       // B1
    type(ed, "B");
    press(ed, InputEventType::Escape);
    newBuffer(ed);                       // B2 activo
    type(ed, "C");
    press(ed, InputEventType::Escape);

    // Via selector: ir a B1 (el cursor ya arranca en el anterior, B1)
    openSelector(ed);
    press(ed, InputEventType::InsertNewline);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);

    // Ctrl+K b -> B2 (el buffer anterior era B2)
    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 2);
    CHECK_EQ(ed.active().document.lineAt(0), "C");

    // Toggle -> B1
    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().document.lineAt(0), "B");
}

TEST(buffers_activity_previous_buffer_closed) {
    Editor ed;
    type(ed, "A");                       // B0
    press(ed, InputEventType::Escape);
    newBuffer(ed);                       // B1 activo
    type(ed, "B");
    press(ed, InputEventType::Escape);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);

    // Cerrar B0 (el anterior) - necesita estar sin modificar
    ed.activateBuffer(0);
    ed.active().modified = false;
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    closeBuffer(ed);                     // B0 cerrado
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(1));
    CHECK_EQ(ed.buffers.activeBuffer_, 0); // B1 hereda ranura 0

    // Ctrl+K b: ya no queda otro buffer.
    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 0); // se queda en B1
    CHECK_EQ(ed.statusMessage_, "No hay buffer anterior.");
}

TEST(buffers_activity_previous_buffer_closed_falls_back_to_next_mru) {
    Editor ed;
    type(ed, "A");                       // B0
    press(ed, InputEventType::Escape);
    newBuffer(ed);                       // B1
    type(ed, "B");
    press(ed, InputEventType::Escape);
    newBuffer(ed);                       // B2 activo
    type(ed, "C");
    press(ed, InputEventType::Escape);

    // Ir a B1 via selector (ya arranca en B1, la posicion 1).
    openSelector(ed);
    press(ed, InputEventType::InsertNewline);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);

    // Cerrar B2 (el "anterior") - necesita estar sin modificar
    ed.activateBuffer(2);
    ed.active().modified = false;
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    closeBuffer(ed);                     // cierra B2
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(2));
    // Activo ahora es B1 (indice 1, que era B1 antes)
    CHECK_EQ(ed.buffers.activeBuffer_, 1);

    // Ctrl+K b: el anterior era B2, pero la MRU ya lo elimino; pasa a A.
    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK_EQ(ed.active().document.lineAt(0), "A");
}

TEST(buffers_activity_three_new_buffers_toggle_via_b) {
    Editor ed;
    type(ed, "A");
    press(ed, InputEventType::Escape);
    newBuffer(ed);
    type(ed, "B");
    press(ed, InputEventType::Escape);
    newBuffer(ed);
    type(ed, "C");
    press(ed, InputEventType::Escape);
    CHECK_EQ(ed.buffers.activeBuffer_, 2);
    CHECK_EQ(ed.active().document.lineAt(0), "C");

    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().document.lineAt(0), "B");

    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 2);
    CHECK_EQ(ed.active().document.lineAt(0), "C");

    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().document.lineAt(0), "B");
}

TEST(buffers_activity_selector_open_without_selection_preserves_history) {
    Editor ed;
    type(ed, "A");
    press(ed, InputEventType::Escape);
    newBuffer(ed);
    type(ed, "B");
    press(ed, InputEventType::Escape);
    newBuffer(ed);
    type(ed, "C");
    press(ed, InputEventType::Escape);
    CHECK_EQ(ed.buffers.activeBuffer_, 2);

    const int prevIdBefore = ed.buffers.mru_[1];
    CHECK(prevIdBefore != -1);

    openSelector(ed);
    CHECK(ed.state_ == State::BufferSelector);

    press(ed, InputEventType::Escape);
    CHECK(ed.state_ == State::Navegacion);
    CHECK_EQ(ed.buffers.activeBuffer_, 2);
    CHECK_EQ(ed.buffers.mru_[1], prevIdBefore);

    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().document.lineAt(0), "B");
}

TEST(buffers_activity_after_close_active_uses_new_previous) {
    Editor ed;
    type(ed, "A");
    press(ed, InputEventType::Escape);
    newBuffer(ed);
    type(ed, "B");
    press(ed, InputEventType::Escape);
    newBuffer(ed);
    type(ed, "C");
    press(ed, InputEventType::Escape);
    CHECK_EQ(ed.buffers.activeBuffer_, 2);

    ed.active().modified = false;
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    closeBuffer(ed);
    CHECK_EQ(ed.buffers.buffers_.size(), size_t(2));
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().document.lineAt(0), "B");

    // El anterior ahora es A: Ctrl+K b alterna B <-> A.
    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK_EQ(ed.active().document.lineAt(0), "A");

    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK_EQ(ed.active().document.lineAt(0), "B");
}

// ---------------------------------------------------------------------------
// mode reconciliation with buffer state
// ---------------------------------------------------------------------------

TEST(buffers_activity_reconciles_mode_selection) {
    Editor ed;
    type(ed, "hello world");             // B0
    press(ed, InputEventType::Escape);
    press(ed, InputEventType::MoveHome);
    for (int i = 0; i < 6; ++i) press(ed, InputEventType::MoveRight); // col 6
    pressEvent(ed, insert('s'));         // modo seleccion en B0
    for (int i = 0; i < 5; ++i) press(ed, InputEventType::MoveRight); // seleccion "world"
    CHECK(ed.state_ == State::Seleccion);
    CHECK(ed.hasSelection());

    // B1 activo, sin seleccion
    newBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK(ed.state_ == State::Navegacion);
    CHECK(!ed.hasSelection());

    // Ctrl+K b -> B0, modo se reconcilia a Seleccion
    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK(ed.state_ == State::Seleccion);
    CHECK(ed.hasSelection());

    // seleccion intacta
    auto sel = ed.selection();
    CHECK(sel.has_value());
    CHECK_EQ(ed.active().document.lineAt(sel->start.line).substr(sel->start.col, sel->end.col - sel->start.col),"world");
}

TEST(buffers_activity_reconciles_mode_interaction) {
    Editor ed;
    type(ed, "hello");                       // B0 en Interaccion
    CHECK(ed.state_ == State::Interaccion);
    CHECK_EQ(ed.active().document.lineAt(0), "hello");

    newBuffer(ed);                            // B1
    type(ed, "xyz");                          // B1 con contenido
    press(ed, InputEventType::Escape);        // -> Navegacion, cursor al final
    press(ed, InputEventType::MoveLeft);      // cursor a 'z'
    pressEvent(ed, insert('s'));              // B1 en Seleccion, anchor en 'z'
    press(ed, InputEventType::MoveRight);     // extiende seleccion
    CHECK_EQ(ed.buffers.activeBuffer_, 1);
    CHECK(ed.state_ == State::Seleccion);
    CHECK(ed.hasSelection());

    // Ctrl+K b -> B0, modo se reconcilia a Navegacion (sin seleccion)
    previousBuffer(ed);
    CHECK_EQ(ed.buffers.activeBuffer_, 0);
    CHECK(ed.state_ == State::Navegacion);  // sin seleccion = Navegacion
    CHECK_EQ(ed.active().document.lineAt(0), "hello");
    CHECK(!ed.hasSelection());
}

// la vuelta del modal al editor es rebuild total,
// por la invalidación en la transición
// (no por invalidar en cada frame modal).
TEST(buffers_editor_modal_exit_rebuilds_full_frame) {
    Editor ed;
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para capturar el frame completo
    newBuffer(ed);     // 2 buffers: el selector abre (con 1 es no-op)
    StringSink sink;
    ed.setSink(sink);
    ed.renderFrame();  // editor: prima el diff
    openSelector(ed);  // Ctrl+K t -> BufferSelector
    CHECK(ed.state_ == State::BufferSelector);

    ed.renderFrame();  // modal (transición de entrada: invalida)
    ed.renderFrame();  // modal (sin invalidación extra)
    press(ed, InputEventType::Escape);  // sale del modal
    sink.buf.clear();
    ed.renderFrame();  // editor: rebuild total por transición de salida
    CHECK(sink.buf.find("\x1b[2J") != std::string::npos);
}
