// Prefijo: softwrap_*

#include <string>
#include <vector>

#include "test_support.h"
#include "helpers/spy_screen_renderer.h"

#include "platform/gui/GuiKeymap.h"
#include "platform/tty/TtyKeymap.h"

namespace {

void setupWrapEditor(Editor& ed, const std::vector<std::string>& lines,int cols = 20) {
    ed.active().filename = "notes.md";
    ed.active().document.restore(lines);
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    ed.resize(10, cols);
}

// End en un .md debe llegar al final EXCLUSIVO de la línea (col ==
// lineLength), no a la última celda. El bug se manifestaba en el camino con
// soft-wrap, que solo se activa para .md: se comprueba el evento End tal como
// llega desde cada frontend (GUI por GuiKeymap, TUI por TtyKeymap).
//
// Dos casos:
// 1. Línea corta (sin wrap): la única fila visual es también la última.
// 2. Línea larga (con wrap): el cursor empieza en la última fila visual
//    y End debe alcanzar el final exclusivo de la línea (col 30).

void testEndOnLastVisualRow(Editor& ed, InputEventType endEvent) {
    // Línea de 30 'a': 3 filas visuales (12 + 12 + 6).
    // Posicionamos en la última fila visual (columna 24).
    (void)ed.wrapIndex();
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 24;
    press(ed, endEvent);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 30);
    CHECK_EQ(ed.active().cursor.col, ed.active().document.lineLength(0));
}

void testEndOnSingleRow(Editor& ed, InputEventType endEvent) {
    // Línea de 10 chars: una sola fila visual (no hay wrap real).
    ed.active().document.restore({"hola mundo"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    press(ed, endEvent);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 10);
    CHECK_EQ(ed.active().cursor.col, ed.active().document.lineLength(0));
}

static std::vector<std::string> wrappedLines(int count) {
    std::vector<std::string> lines;
    for (int i = 0; i < count; ++i) 
        lines.push_back(std::string(30, 'a'));
    return lines;
}

static bool samePosition(const Position& p, const Cursor& c) {
    return p.line == c.line && p.col == c.col;
}

} // namespace

// El test usa textWidth = 12 (20 columnas - gutter 8).
// Una linea de 30 caracteres ocupa tres filas visuales (12 + 12 + 6).
TEST(softwrap_vertical_keeps_preferred_column) {
    Editor ed;
    setupWrapEditor(ed, {
        std::string(30, 'a'),
        "short",
        std::string(30, 'b'),
    });

    ed.active().cursor.col = 20;         // fila visual 1, columna relativa 8
    // Down: debe llegar a la siguiente linea logica conservando la columna pref.
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 1);
    CHECK_EQ(ed.active().cursor.col, 5); // "short": fin de linea (pref 8 adaptada)

    // Down: continua hacia la siguiente linea logica.
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 2);
    CHECK_EQ(ed.active().cursor.col, 8); // pref 8 en la linea larga
}

TEST(softwrap_vertical_up_keeps_preferred_column) {
    Editor ed;
    setupWrapEditor(ed, {
        std::string(30, 'a'),
        "short",
        std::string(30, 'b'),
    });

    ed.active().cursor.line = 2;
    ed.active().cursor.col = 20; // fila visual 1 dentro de la línea 2
    // Up: debe retroceder a la línea lógica anterior conservando la columna pref.
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.active().cursor.line, 1);
    CHECK_EQ(ed.active().cursor.col, 5); // "short": fin de línea (pref 8 adaptada)

    // Up: continúa hacia la línea lógica anterior.
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 8); // pref 8 en la línea larga
}

TEST(softwrap_home_end_go_to_logical_line_bounds) {
    Editor ed;
    setupWrapEditor(ed, {std::string(30, 'a')}); // 3 filas visuales (12 + 12 + 6)

    // Fin desde la primera fila visual -> fin exclusivo de la LINEA LOGICA (col 30).
    ed.active().cursor.col = 5; // fila visual 0
    press(ed, InputEventType::MoveEnd);
    CHECK_EQ(ed.active().cursor.col, 30); // fin de la linea logica
    CHECK_EQ(ed.active().cursor.col, ed.active().document.lineLength(0));

    // Fin desde el límite entre filas (col 12) -> fin de la linea logica (col 30).
    ed.active().cursor.col = 12; // límite: fin fila 0 / inicio fila 1
    press(ed, InputEventType::MoveEnd);
    CHECK_EQ(ed.active().cursor.col, 30);

    // Fin desde una fila intermedia (continuacion) -> fin de la linea logica (col 30).
    ed.active().cursor.col = 18; // fila visual 1
    press(ed, InputEventType::MoveEnd);
    CHECK_EQ(ed.active().cursor.col, 30);

    // Inicio desde una fila intermedia (continuacion) -> inicio de la linea logica (col 0).
    press(ed, InputEventType::MoveHome);
    CHECK_EQ(ed.active().cursor.col, 0);

    // Fin desde el final -> no-op.
    press(ed, InputEventType::MoveEnd);
    CHECK_EQ(ed.active().cursor.col, 30);

    // Inicio desde cualquier fila -> col 0 (inicio de la linea logica).
    press(ed, InputEventType::MoveHome);
    CHECK_EQ(ed.active().cursor.col, 0);
}

// Inicio/Fin en modo Seleccion con soft-wrap: operan sobre los extremos de la LINEA LOGICA,
// no de la fila visual. El ancla de seleccion se mantiene.
TEST(softwrap_home_end_selection_logical_line_bounds) {
    Editor ed;
    setupWrapEditor(ed, {std::string(30, 'a')}); // 3 filas visuales
    // Cursor en fila intermedia (continuacion) de la linea logica.
    ed.active().cursor.col = 18;                 // fila visual 1
    // Entrar en Seleccion: el ancla queda en (0, 18).
    selectPress(ed, InputEventType::MoveHome);
    // Inicio -> inicio de la linea logica (col 0), ancla se mantiene en 18.
    CHECK(ed.hasSelection());
    CHECK_EQ(ed.active().cursor.col, 0);
    CHECK_EQ(ed.active().selection->anchor.col, 18);
    CHECK_EQ(ed.active().selection->position.col, 0);

    // Fin -> fin exclusivo de la linea logica (col 30), ancla se mantiene.
    press(ed, InputEventType::MoveEnd);
    CHECK(ed.hasSelection());
    CHECK_EQ(ed.active().cursor.col, 30);
    CHECK_EQ(ed.active().selection->anchor.col, 18);
    CHECK_EQ(ed.active().selection->position.col, 30);
    CHECK_EQ(ed.active().selection->position.col, ed.active().document.lineLength(0));
}

TEST(softwrap_markdown_end_gui_reaches_line_end) {
    Editor ed;
    setupWrapEditor(ed, {std::string(30, 'a')});
    GuiKeyPress key;
    key.sym = GuiKeySym::End;
    GuiKeymap keymap;
    const auto type = keymap.mapKey(key);
    CHECK(type.has_value());

    if (type) {
        testEndOnLastVisualRow(ed, *type);
        testEndOnSingleRow(ed, *type);
    }
}

TEST(softwrap_markdown_end_tui_reaches_line_end) {
    Editor ed;
    setupWrapEditor(ed, {std::string(30, 'a')});
    TtyKeymap keymap;
    const auto type = keymap.sequence("[F");
    CHECK(type.has_value());

    if (type) {
        testEndOnLastVisualRow(ed, *type);
        testEndOnSingleRow(ed, *type);
    }
}

TEST(softwrap_home_at_continuation_boundary_goes_to_line_start) {
    Editor ed;
    setupWrapEditor(ed, {std::string(30, 'a')});
    ed.active().cursor.col = 12; // límite: fin fila 0 / inicio fila 1 (misma linea logica)

    // Inicio -> inicio de la LINEA LOGICA (col 0), 
    // no se queda en el inicio de la fila visual 1 (col 12).
    press(ed, InputEventType::MoveHome);
    CHECK_EQ(ed.active().cursor.col, 0); // inicio de la linea logica
}

TEST(softwrap_zero_text_width_uses_identity_navigation) {
    Editor ed;
    // width 2 == gutter 2: no queda ancho útil para texto.
    setupWrapEditor(ed, {std::string(30, 'a'), "abcdef"}, 2);
    for (int i = 0; i < 3; ++i) press(ed, InputEventType::MoveRight);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 3);

    // Navegación y render deben usar el mismo modo identidad:
    // bajar una línea lógica conserva la columna, no la colapsa a 0.
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 1);
    CHECK_EQ(ed.active().cursor.col, 3);
}

// Click en la última celda visual de una línea .md corta (una sola fila visual)
// debe colocar el cursor en el final exclusivo (col == lineLength).
TEST(softwrap_mouse_click_at_line_end_places_cursor_at_exclusive_end) {
    Editor ed;
    ed.active().filename = "notes.md";
    ed.active().document.restore({"hola mundo"}); // 10 chars, 1 visual row
    ed.resize(7, 20); // gutter 8, content width 12
    ed.active().viewport.top = 0;
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    // Click en la celda después del último carácter (columna visual 10 = gutter + 10).
    // gutter=8, text cols 0..9 ocupan celdas 8..17.
    // Click en celda 18 -> visualColInRow=10.
    InputEvent press;
    press.type = InputEventType::MousePress;
    press.cell = CellPos{18, 0}; // gutter 8 + textWidth 10 = 18
    ed.handleEvent(press);
    InputEvent release;
    release.type = InputEventType::MouseRelease;
    release.cell = CellPos{18, 0};
    ed.handleEvent(release);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 10); // final exclusivo
    CHECK_EQ(ed.active().cursor.col, ed.active().document.lineLength(0));
    CHECK(!ed.hasSelection());
}

TEST(softwrap_mouse_drag_beyond_eof_selects_last_char) {
    Editor ed;
    ed.active().filename = "notes.md";
    ed.active().document.restore({"abc", "def", "ghi"});
    ed.resize(7, 20);           // contentH 5; las 3 líneas caben y sobran filas ~
    ed.active().viewport.top = 0;
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    InputEvent press;
    press.type = InputEventType::MousePress;
    press.cell = CellPos{8, 0}; // gutter 8, primera celda de texto -> línea 0, col 0
    ed.handleEvent(press);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);

    InputEvent drag;
    drag.type = InputEventType::MouseDrag;
    drag.cell = CellPos{8, 3};  // primera fila ~ después del EOF
    ed.handleEvent(drag);
    CHECK(ed.hasSelection());
    CHECK(ed.active().selection.has_value());
    CHECK((ed.active().selection->anchor == Position{0, 0}));
    // EOF lógico de la selección: después de 'i',
    // no el inicio de la última celda ('i') que devolvería positionAt para un cursor.
    CHECK((ed.active().selection->position == Position{2, 3}));
    CHECK((Position{ed.active().cursor.line, ed.active().cursor.col} == Position{2, 3}));
}

TEST(softwrap_mouse_drag_below_content_at_bottom_selects_eof) {
    Editor ed;
    ed.active().filename = "notes.md";
    ed.active().document.restore({"abc", "def", "ghi"});
    ed.resize(7, 20);             // contentH 5 == totalVisualRows + 2
    ed.active().viewport.top = 0; // maxTop
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    InputEvent press;
    press.type = InputEventType::MousePress;
    press.cell = CellPos{8, 0};
    ed.handleEvent(press);
    InputEvent drag;
    drag.type = InputEventType::MouseDrag;
    drag.cell = CellPos{20, 5};   // chrome inferior, a la derecha del texto
    ed.handleEvent(drag);
    CHECK(ed.hasSelection());
    CHECK(ed.active().selection.has_value());
    CHECK((ed.active().selection->position == Position{2, 3}));
}

TEST(softwrap_renderer_uses_effective_wrap_mode) {
    Editor ed;
    // Crea el spy con make_unique, lo transfiere al Editor y devuelve una referencia prestada (borrow)
    // el Editor es el dueño, el test solo observa.
    // No volver a llamar a setRenderer mientras se use la referencia (quedaría colgante).
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& spy = *spyOwner;
    ed.setRenderer(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);
    setupWrapEditor(ed, {std::string(30, 'a')});
    ed.renderFrame();
    CHECK(spy.lastWrapIndex != nullptr);
    CHECK(spy.lastWrapIndex->enabled());

    // Sin ancho útil el editor deja de usar wrap y el renderer debe recibir
    // el mismo modo identidad (nullptr), nunca un índice deshabilitado.
    ed.resize(10, 2);
    ed.renderFrame();
    CHECK(spy.lastWrapIndex == nullptr);
}

// Softwrap se extiende a buffers SIN extension 
// (category None: buffer nuevo con filename vacio / "SinNombre1" o archivo sin sufijo). 
// Antes solo los archivos ".md" habilitaban el wrap; 
// ahora esos buffers tambien deben ver las filas completas sin scroll horizontal.
TEST(softwrap_nameless_buffer_applies_softwrap) {
    Editor ed;
    // Crea el spy con make_unique, lo transfiere al Editor y devuelve una referencia prestada (borrow)
    // el Editor es el dueño, el test solo observa.
    // No volver a llamar a setRenderer mientras se use la referencia (quedaría colgante).
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& spy = *spyOwner;
    ed.setRenderer(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);
    const std::vector<std::string> lines = {std::string(30, 'a')}; // 3 filas visuales (12 + 12 + 6)
    // Nombres candidatos: archivo sin extension ("notas") y buffers nuevos
    // (filename vacio -> "SinNombre1", "SinNombre2", ...).
    const std::vector<std::string> names = {"notas", "", "SinNombre1"};
    for (const std::string& fname : names) {
        ed.active().filename = fname;
        ed.active().document.restore(lines);
        ed.resize(10, 20); // gutter 8, content width 12
        ed.active().viewport.top = 0;
        ed.active().cursor.line = 0;
        ed.active().cursor.col = 0;
        ed.renderFrame();
        // El renderer recibe el wrap index habilitado (antes: nullptr para
        // cualquier buffer que no sea .md).
        CHECK(spy.lastWrapIndex != nullptr);
        CHECK(spy.lastWrapIndex->enabled());
        // 30 chars con textWidth 12 -> 3 filas visuales (12 + 12 + 6).
        CHECK_EQ(spy.lastWrapIndex->rowCount(), 3);
        // El wrap activo debe estar en el indice: el limite entre filas
        // (col 12) resuelve a la fila visual 1, no a la linea logica 0.
        CHECK_EQ(ed.wrapIndex().visualRowOf({0, 12}), 1);
    }
}

// La pagina conserva la columna visual preferida aunque las lineas tengan
// varias filas visuales: el indice reutilizado no debe resetearla ni cambiarla
// por la columna logica.
TEST(softwrap_page_preserves_preferred_visual_column) {
    Editor ed;
    // textWidth=12: cada linea de 30 chars ocupa 3 filas visuales.
    setupWrapEditor(ed, wrappedLines(40));
    ed.active().cursor.line = 6;
    ed.active().cursor.col = 17;       // fila visual 1 de la linea 6 (col relativa 5)
    ed.active().viewport.top = 6;
    ed.active().viewport.topOffset = 0;
    CHECK(!ed.preferredVisualCol_.has_value());

    press(ed, InputEventType::PageDown);
    CHECK(ed.preferredVisualCol_.has_value());
    CHECK_EQ(*ed.preferredVisualCol_, 5);
    CHECK_EQ(ed.active().viewport.top, 8);
    CHECK_EQ(ed.active().viewport.topOffset, 2);
    CHECK_EQ(ed.active().cursor.line, 9);
    CHECK_EQ(ed.active().cursor.col, 5); // columna relativa 5 en la fila visual 0

    press(ed, InputEventType::PageUp);
    CHECK(ed.preferredVisualCol_.has_value());
    CHECK_EQ(*ed.preferredVisualCol_, 5);
    CHECK_EQ(ed.active().viewport.top, 6);
    CHECK_EQ(ed.active().viewport.topOffset, 0);
    CHECK_EQ(ed.active().cursor.line, 6);
    CHECK_EQ(ed.active().cursor.col, 17); // columna relativa 5 en la fila visual 1
}

TEST(softwrap_page_down_selection_tracks_cursor) {
    Editor ed;
    setupWrapEditor(ed, wrappedLines(20));
    ed.active().viewport.top = 0;
    enterSeleccion(ed);
    press(ed, InputEventType::PageDown);
    CHECK(ed.active().selection.has_value());
    CHECK((ed.active().selection->anchor == Position{0, 0}));
    CHECK(samePosition(ed.active().selection->position, ed.active().cursor));
    // Una página = 8 filas visuales (3 por línea): fila 8 = línea 2,
    // fila visual 2, cuya columna absoluta inicial es 24.
    CHECK_EQ(ed.active().cursor.line, 2);
    CHECK_EQ(ed.active().cursor.col, 24);

    press(ed, InputEventType::PageDown);
    CHECK((ed.active().selection->anchor == Position{0, 0}));
    CHECK(samePosition(ed.active().selection->position, ed.active().cursor));
    // Otra página de 8 filas: fila 16 = línea 5, fila visual 1 (col 12).
    CHECK_EQ(ed.active().cursor.line, 5);
    CHECK_EQ(ed.active().cursor.col, 12);
}

TEST(softwrap_page_up_selection_tracks_cursor_and_top_limit) {
    Editor ed;
    setupWrapEditor(ed, wrappedLines(20));
    ed.active().cursor.line = 5;
    ed.active().cursor.col = 12; // fila visual 1 de la línea 5
    ed.active().viewport.top = 3;
    ed.active().viewport.topOffset = 0;
    enterSeleccion(ed);
    // Una página de filas visuales (8) hacia arriba: fila 16 -> fila 8 = linea 2
    // fila visual 2 (columna absoluta 24).
    press(ed, InputEventType::PageUp);
    CHECK((ed.active().selection->anchor == Position{5, 12}));
    CHECK(samePosition(ed.active().selection->position, ed.active().cursor));
    CHECK_EQ(ed.active().cursor.line, 2);
    CHECK_EQ(ed.active().cursor.col, 24);

    // La vista ya llegó al tope: solo queda una fila visual por subir.
    press(ed, InputEventType::PageUp);
    CHECK((ed.active().selection->anchor == Position{5, 12}));
    CHECK(samePosition(ed.active().selection->position, ed.active().cursor));
    CHECK_EQ(ed.active().cursor.line, 2);
    CHECK_EQ(ed.active().cursor.col, 12);

    // Sin scroll posible: acceso rápido al inicio, con la selección
    // sincronizada.
    press(ed, InputEventType::PageUp);
    CHECK((ed.active().selection->anchor == Position{5, 12}));
    CHECK(samePosition(ed.active().selection->position, ed.active().cursor));
    CHECK((Position{ed.active().cursor.line, ed.active().cursor.col} == Position{0, 0}));
    CHECK(ed.hasSelection());
}

TEST(softwrap_page_down_selection_at_bottom_limit) {
    Editor ed;
    setupWrapEditor(ed, wrappedLines(20));
    ed.active().cursor.line = 19;       // fila visual 57, primera de la última línea
    ed.active().cursor.col = 0;
    ed.active().viewport.top = 17;
    ed.active().viewport.topOffset = 1; // última página visual del documento
    enterSeleccion(ed);

    // Sin scroll posible, pero aún quedan dos filas visuales dentro de la
    // última línea lógica: AvPág debe llegar a la última fila visual
    // (fila 59, columna absoluta 24), no quedarse en la 57.
    press(ed, InputEventType::PageDown);
    CHECK(ed.active().selection.has_value());
    CHECK((ed.active().selection->anchor == Position{19, 0}));
    CHECK(samePosition(ed.active().selection->position, ed.active().cursor));
    CHECK((Position{ed.active().cursor.line, ed.active().cursor.col} == Position{19, 24}));
}

TEST(softwrap_page_selection_when_document_fits_viewport) {
    Editor ed;
    setupWrapEditor(ed, {std::string(30, 'a')}); // 3 filas < viewport (8)
    enterSeleccion(ed);

    // Aunque el documento cabe entero, la página se mide en filas visuales:
    // AvPág llega a la última fila visual (fila 2, columna 24) y RePág vuelve al inicio
    press(ed, InputEventType::PageDown);
    CHECK(ed.active().selection.has_value());
    CHECK(samePosition(ed.active().selection->position, ed.active().cursor));
    CHECK((Position{ed.active().cursor.line, ed.active().cursor.col} == Position{0, 24}));

    press(ed, InputEventType::PageUp);
    CHECK(samePosition(ed.active().selection->position, ed.active().cursor));
    CHECK((Position{ed.active().cursor.line, ed.active().cursor.col} == Position{0, 0}));
}

// ---------------------------------------------------------------------------
// Navegacion vertical con soft-wrap (flechas Arriba/Abajo) en .md.
// Una linea logica larga con textWidth=5 ocupa varias filas visuales
// ("abcdefghijklmno" -> filas [0,5) [5,10) [10,15)). 
// Down debe llegar a la SIGUIENTE linea logica y Up a la anterior: 
// la cantidad de filas visuales de la linea origen no altera la linea logica alcanzada.
// ---------------------------------------------------------------------------

// Down debe avanzar a la siguiente linea logica (no permanecer en la misma).
TEST(softwrap_editor_arrow_down_moves_to_next_logical_line) {
    Editor ed;
    setupWrapEditor(ed, {"abcdefghijklmno", "12345"}, 13); // textWidth = 5
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;           // fila visual 0, col relativa 0
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 1); // down: siguiente linea logica
}

// Down al terminar las filas de la linea actual cruza a la primera fila de la siguiente linea logica
TEST(softwrap_editor_arrow_down_crosses_logical_line) {
    Editor ed;
    setupWrapEditor(ed, {"abcdefghijklmno", "12345", "ABCDEFGHIJKLMNO"}, 13);
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 15;          // ultima fila visual de la linea 0 (fin exclusivo)
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 1); // cruzo a la linea logica 1
    CHECK_EQ(ed.active().cursor.col, 5);  // col preferida (5) aplicada en "12345"
}

// Up debe retroceder a la linea logica anterior (no permanecer en la misma).
TEST(softwrap_editor_arrow_up_moves_to_previous_logical_line) {
    Editor ed;
    setupWrapEditor(ed, {"abcdefghijklmno", "12345"}, 13); // textWidth = 5
    ed.active().cursor.line = 1;
    ed.active().cursor.col = 0;           // unica fila de la linea corta
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.active().cursor.line, 0); // up: linea logica anterior
}

// Arriba al empezar de una linea cruza a la ultima fila visual de la linea anterior
// (preservando la columna preferida).
TEST(softwrap_editor_arrow_up_crosses_logical_line) {
    Editor ed;
    setupWrapEditor(ed, {"abcdefghijklmno", "12345"}, 13); // textWidth = 5
    ed.active().cursor.line = 1;
    ed.active().cursor.col = 0;           // unica fila de la linea corta
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.active().cursor.line, 0); // cruzo a la linea logica 0
    CHECK_EQ(ed.active().cursor.col, 0);  // pref 0 en la linea logica 0
}

// En una posicion exactamente en el limite del wrap (col 5 == fin fila 0 == inicio fila 1),
// la fila visual debe resolverse con VisualAffinity::Start
// (pertenece a la fila siguiente) y el movimiento debe respetarlo.
// Con el nuevo criterio, Down desde el limite debe intentar la siguiente linea logica.
TEST(softwrap_editor_vertical_wrap_boundary) {
    Editor ed;
    setupWrapEditor(ed, {"abcdefghijklmno", "12345"}, 13); // textWidth = 5
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 5; // limite: fin fila 0 / inicio fila 1 (misma linea)
    // El primer MoveDown ejecuta el comando -> wrapFor() -> ensure()
    // habilita el indice; 
    // a partir de ahi visualRowOf() responde con el wrap activo.
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.wrapIndex().visualRowOf({0, 5}), 1);
    CHECK_EQ(ed.active().cursor.line, 1); // down: siguiente linea logica
}

// La seleccion debe extenderse usando el MISMO destino visual que el
// movimiento normal de flechas (hasta la siguiente linea logica).
TEST(softwrap_editor_vertical_selection) {
    Editor ed;
    setupWrapEditor(ed, {"abcdefghijklmno", "12345"}, 13); // textWidth = 5
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 2;
    enterSeleccion(ed);
    CHECK(ed.active().selection.has_value());

    press(ed, InputEventType::MoveDown);
    CHECK(ed.active().selection.has_value());
    CHECK((ed.active().selection->anchor == Position{0, 2}));
    CHECK(samePosition(ed.active().selection->position, ed.active().cursor));
    CHECK_EQ(ed.active().cursor.line, 1); // down: siguiente linea logica
    CHECK_EQ(ed.active().cursor.col, 2);  // pref col 2 adaptada a la linea destino
}

// Navegacion vertical conservando la columna visual preferida durante varios
// movimientos (cruce de lineas y vuelta).
TEST(softwrap_editor_vertical_preserves_preferred_column) {
    Editor ed;
    setupWrapEditor(ed, {"abcdefghijklmno", "12345", "ABCDEFGHIJKLMNO"}, 13);
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 2;

    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 1);
    CHECK_EQ(ed.active().cursor.col, 2); // pref col 2 adaptada a la linea destino

    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 2);
    CHECK_EQ(ed.active().cursor.col, 2); // pref col 2 en la linea larga

    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.active().cursor.line, 1);
    CHECK_EQ(ed.active().cursor.col, 2); // pref col 2 conservada al retroceder
}

// Navegacion en lineas cortas: bajar desde una linea corta hacia una larga
// (con wrap) conserva la columna y no pierde la fila correcta.
TEST(softwrap_editor_vertical_short_line) {
    Editor ed;
    setupWrapEditor(ed, {"short", "abcdefghijklmno"}, 13); // textWidth = 5
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 3; // linea corta: una sola fila

    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 1); // cruzo a la linea larga
    CHECK_EQ(ed.active().cursor.col, 3);  // primera fila de la linea larga, col pref 3

    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.active().cursor.line, 0); // up: linea logica anterior
    CHECK_EQ(ed.active().cursor.col, 3);  // pref col 3
}

// Limites del documento: Up desde la linea logica 0 y Down desde la ultima
// linea logica no deben mover el cursor (no-op en ambos extremos).
TEST(softwrap_editor_vertical_at_document_limits) {
    Editor ed;
    setupWrapEditor(ed, {"abcdefghijklmno", "12345", "ABCDEFGHIJKLMNO"}, 13); // textWidth = 5
    ed.active().cursor.line = 2;
    ed.active().cursor.col = 0;

    // Down: ya en la ultima linea logica -> no-op.
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 2);
    CHECK_EQ(ed.active().cursor.col, 0);

    // Up: linea 2 -> linea 1 -> linea 0.
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.active().cursor.line, 1);

    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.active().cursor.line, 0);

    // Up: desde la linea logica 0 -> no-op.
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.active().cursor.line, 0);
}

// Columna preferida sobre destino largo: con textWidth=5 y linea destino de
// 15 chars, el Down debe aterrizar en la PRIMERA fila visual de la linea destino
// (col 4), no en una fila de continuación.
TEST(softwrap_editor_vertical_dest_long_pref_column) {
    Editor ed;
    setupWrapEditor(ed, {"abcdefghijklmno", "ABCDEFGHIJKLMNO"}, 13); // textWidth = 5
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 4; // pref 4 (< ancho util 5)
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.active().cursor.line, 1); // primera linea larga
    CHECK_EQ(ed.active().cursor.col, 4);  // primera fila visual de la linea destino
}

// ---------------------------------------------------------------------------
// RepPag / AvPag (PageUp/PageDown) con soft-wrap: navegan una PÁGINA DE FILAS
// VISUALES (viewport.height filas), como el scroll vertical y el modo sin wrap.
// Con líneas que ocupan varias filas visuales, saltar `h` líneas lógicas
// equivalía a varias pantallas: por eso el destino se resuelve por filas.
// ---------------------------------------------------------------------------

// AvPag avanza 8 filas visuales desde la fila 0. Con textWidth=12 y líneas de
// 30 chars (3 filas cada una), la fila 8 es la línea 2, fila visual 2, cuya columna absoluta inicial es 24.
TEST(softwrap_page_down_moves_one_visual_page) {
    Editor ed;
    setupWrapEditor(ed, wrappedLines(20));
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    press(ed, InputEventType::PageDown);
    CHECK_EQ(ed.active().cursor.line, 2);
    CHECK_EQ(ed.active().cursor.col, 24);
}

// Igual que el caso ASCII pero con caracteres anchos UTF-8
// (cada uno ocupa 2 columnas y 3 bytes): 30 ideogramas = 5 filas visuales.
// Avanzar 8 filas aterriza en la línea 1, fila visual 3 (columna 36 -> byte 54).
TEST(softwrap_page_down_utf8_wide_chars_uses_visual_rows) {
    Editor ed;
    std::string cjk;
    for (int i = 0; i < 30; ++i) cjk += "\xe6\x97\xa5"; // 日 (3 bytes, 2 columnas)
    setupWrapEditor(ed, std::vector<std::string>(20, cjk));
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    press(ed, InputEventType::PageDown);
    CHECK_EQ(ed.active().cursor.line, 1);
    CHECK_EQ(ed.active().cursor.col, 54);

    const int cursorRow = ed.wrapIndex().visualRowOf({ed.active().cursor.line, ed.active().cursor.col});
    const int baseRow = ed.wrapIndex().firstRowOfViewport(ed.active().viewport.top, ed.active().viewport.topOffset);
    CHECK(baseRow >= 0);
    CHECK(cursorRow >= baseRow);
    CHECK(cursorRow < baseRow + ed.active().viewport.height);
}

// RePag retrocede 8 filas visuales. Cursor en la fila visual 16 (línea 5,
// (linea 5, fila 1) y viewport mostrando desde la fila 9: 
// al subir una página queda en la fila 8, línea 2, fila visual 2 (columna absoluta 24).
TEST(softwrap_page_up_moves_one_visual_page) {
    Editor ed;
    setupWrapEditor(ed, wrappedLines(20));
    ed.active().cursor.line = 5;
    ed.active().cursor.col = 12; // fila visual 1 de la línea 5
    ed.active().viewport.top = 3;
    press(ed, InputEventType::PageUp);
    CHECK_EQ(ed.active().cursor.line, 2);
    CHECK_EQ(ed.active().cursor.col, 24);
}

// Salto real de una página visual sin tocar los bordes: desde la fila visual
// 36 (línea 12, fila 0) y viewport desde la fila 30, RePag aterriza en la fila
// 28 (línea 9, fila visual 1) conservando la columna preferida (5 -> abs 17).
TEST(softwrap_page_up_moves_one_visual_page_from_middle) {
    Editor ed;
    setupWrapEditor(ed, wrappedLines(24));
    ed.active().cursor.line = 12;
    ed.active().cursor.col = 5;
    ed.active().viewport.top = 10;
    press(ed, InputEventType::PageUp);
    CHECK_EQ(ed.active().cursor.line, 9);
    CHECK_EQ(ed.active().cursor.col, 17);
}

// AvPag con la vista en la última página visual y el cursor YA en la última
// fila visual del documento: no hay scroll ni fila a la que avanzar.
TEST(softwrap_page_down_at_document_end_stays) {
    Editor ed;
    setupWrapEditor(ed, wrappedLines(20));
    ed.active().cursor.line = 19;
    ed.active().cursor.col = 24;        // última fila visual (fila 59) de la línea 19
    ed.active().viewport.top = 17;
    ed.active().viewport.topOffset = 1; // última página visual del documento
    press(ed, InputEventType::PageDown);
    CHECK_EQ(ed.active().cursor.line, 19);
    CHECK_EQ(ed.active().cursor.col, 24);
}

// PageDown desde la PRIMERA fila visual de la última línea lógica (fila 57)
// con la vista ya en el límite inferior: debe avanzar dentro de la misma línea
// hasta la última fila visual (fila 59), no quedarse en la 57.
TEST(softwrap_page_down_last_line_reaches_last_visual_row) {
    Editor ed;
    setupWrapEditor(ed, wrappedLines(20));
    ed.active().cursor.line = 19;
    ed.active().cursor.col = 0;           // fila visual 57
    ed.active().viewport.top = 17;
    ed.active().viewport.topOffset = 1;   // límite inferior
    press(ed, InputEventType::PageDown);
    CHECK_EQ(ed.active().cursor.line, 19);
    CHECK_EQ(ed.active().cursor.col, 24); // fila visual 59
}

// Caso B: el cursor está en una línea lógica anterior pero el viewport ya tocó
// el límite inferior. El fallback debe aterrizar en la última fila VISUAL del
// documento (línea 19, fila 59, col 24), no en la primera fila de la línea 19.
TEST(softwrap_page_down_from_previous_line_reaches_last_visual_row) {
    Editor ed;
    setupWrapEditor(ed, wrappedLines(20));
    ed.active().cursor.line = 18;
    ed.active().cursor.col = 0;
    ed.active().viewport.top = 17;
    ed.active().viewport.topOffset = 1; // límite inferior
    press(ed, InputEventType::PageDown);
    CHECK_EQ(ed.active().cursor.line, 19);
    CHECK_EQ(ed.active().cursor.col, 24);
}

// Simétrico en el tope: RePag desde una fila de continuación de la primera
// línea lógica debe llegar a la fila visual 0, no quedarse por línea.
TEST(softwrap_page_up_within_first_line_reaches_document_start) {
    Editor ed;
    setupWrapEditor(ed, wrappedLines(20));
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 12; // fila visual 1 de la línea 0
    ed.active().viewport.top = 0;
    ed.active().viewport.topOffset = 0;
    press(ed, InputEventType::PageUp);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
}

// RePag con el cursor en una línea lógica POSTERIOR pero la vista ya en el
// tope superior: no hay scroll, pero el cursor debe ir a la primera fila
// visual del documento (no quedarse por estar en `line > 0`).
TEST(softwrap_page_up_from_later_line_reaches_first_visual_row) {
    Editor ed;
    setupWrapEditor(ed, wrappedLines(20));
    ed.active().cursor.line = 5;
    ed.active().cursor.col = 0;
    ed.active().viewport.top = 0;
    ed.active().viewport.topOffset = 0; // límite superior
    press(ed, InputEventType::PageUp);
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK_EQ(ed.active().cursor.col, 0);
}

// Con lineas cortas y viewport de 48 filas, la pagina se resuelve en una sola
// pasada: la ventana del indice se reconstruye una vez en el destino y no en
// cada avance parcial (antes hasta 8 veces por pagina).
TEST(softwrap_page_short_lines_rebuilds_window_once_at_destination) {
    Editor ed;
    // Crea el spy con make_unique, lo transfiere al Editor y devuelve una referencia prestada (borrow)
    // el Editor es el dueño, el test solo observa.
    // No volver a llamar a setRenderer mientras se use la referencia (quedaría colgante).
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& spy = *spyOwner;
    ed.setRenderer(std::move(spyOwner));
    (void)spy;
    NullSink sink;
    ed.setSink(sink);
    setupWrapEditor(ed, std::vector<std::string>(200, "linea"), 120);
    ed.resize(50, 120); // content height = 48
    CHECK_EQ(ed.active().viewport.height, 48);
    ed.active().viewport.top = 0;
    ed.active().viewport.topOffset = 0;
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    ed.renderFrame();

    unsigned long long before = ed.wrapIndex().windowRebuilds();
    press(ed, InputEventType::PageDown);
    unsigned long long afterEvent = ed.wrapIndex().windowRebuilds();
    ed.renderFrame();
    CHECK_EQ(afterEvent - before, 1ULL);
    CHECK_EQ(ed.wrapIndex().windowRebuilds() - before, 1ULL);
    CHECK_EQ(ed.active().viewport.top, 48);
    CHECK_EQ(ed.active().viewport.topOffset, 0);
    CHECK_EQ(ed.active().cursor.line, 48);
    CHECK_EQ(ed.active().cursor.col, 0);

    before = ed.wrapIndex().windowRebuilds();
    press(ed, InputEventType::PageDown);
    afterEvent = ed.wrapIndex().windowRebuilds();
    ed.renderFrame();
    CHECK_EQ(afterEvent - before, 1ULL);
    CHECK_EQ(ed.wrapIndex().windowRebuilds() - before, 1ULL);
    CHECK_EQ(ed.active().viewport.top, 96);
    CHECK_EQ(ed.active().cursor.line, 96);

    before = ed.wrapIndex().windowRebuilds();
    press(ed, InputEventType::PageUp);
    afterEvent = ed.wrapIndex().windowRebuilds();
    ed.renderFrame();
    CHECK_EQ(afterEvent - before, 1ULL);
    CHECK_EQ(ed.wrapIndex().windowRebuilds() - before, 1ULL);
    CHECK_EQ(ed.active().viewport.top, 48);
    CHECK_EQ(ed.active().cursor.line, 48);
}

// AvPag con destino en una linea logica larga: el viewport baja una pagina
// pero el destino puede quedar por encima del area visible (top + height).
// El cursor movido debe quedar dentro del viewport [top, top + height).
// Repro: viewport.height = 8, cursor en la linea logica 15 (viewport.top = 15)
// y AvPag que aterriza en la linea logica 18 (primera fila visual 18; ultima
// linea del documento construido: 18 lineas cortas + 1 larga). Antes el top
// quedaba por encima del destino y el cursor quedo por encima del viewport
// (fuera de pantalla).
TEST(softwrap_page_down_cursor_stays_in_viewport) {
    Editor ed;
    std::vector<std::string> lines;
    for (int i = 0; i < 18; ++i) 
        lines.push_back(std::string(12, 'a')); // 1 fila visual cada una
    lines.push_back(std::string(130, 'b'));    // ultima linea: muchas filas visuales
    setupWrapEditor(ed, lines);
    ed.active().cursor.line = 15;
    ed.active().cursor.col = 0;
    ed.active().viewport.top = 15;
    press(ed, InputEventType::PageDown);
    // El PageDown debe llegar a la ultima linea logica del documento...
    CHECK_EQ(ed.active().cursor.line, 18);

    // ...y su fila visual debe seguir dentro del viewport [top, top + height).
    const int cursorRow = ed.wrapIndex().visualRowOf({ed.active().cursor.line, ed.active().cursor.col});
    const int baseRow = ed.wrapIndex().firstRowOfLine(ed.active().viewport.top);
    CHECK(baseRow >= 0);
    CHECK(cursorRow >= baseRow);
    CHECK(cursorRow < baseRow + ed.active().viewport.height);
}

