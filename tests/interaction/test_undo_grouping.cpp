// Historial de undo agrupado por palabra.
//
// Reglas:
//  1. Caracteres contiguos que forman una palabra => UNA entrada de historial:
//     un undo deshace la corrida completa, no caracter por caracter.
//  2. Separados por espacio => cada palabra y cada espacio son una entrada propia.
//  3. Solo ' ' y '\t' separan: numeros y puntuacion se agrupan igual que las letras
//     ((),.-_ etc. forman parte de la corrida).
//  4. Caracteres sueltos (el cursor se movio en medio) 
//     cada uno es una entrada propia: 
//     cualquier evento que no sea un InsertChar consecutivo en Interaccion sella el grupo.
//
// El grupo de reemplazo de seleccion (coalescingTyping_) sigue teniendo
// prioridad: "reemplazo + tecleo" se deshace en UNA sola operacion.

#include "test_support.h"

namespace {

size_t undoCount(Editor& ed) { return ed.active().undoStack.size(); }

} // namespace

// ---------------------------------------------------------------------------
// caracteres contiguos => una sola entrada.
// ---------------------------------------------------------------------------

TEST(undo_grouping_palabra_contigua_es_una_entrada) {
    Editor ed;
    // Texto ya existente "ho"; se agregan "la" contiguos.
    ed.active().document.restore({"ho"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 2;
    enterInteraccion(ed);
    ed.handleEvent(insert('l'));
    ed.handleEvent(insert('a'));

    CHECK_EQ(ed.active().document.lineAt(0), "hola");
    // Antes serian dos entradas ("l" y "a"): ahora es UNA ("la").
    CHECK_EQ(undoCount(ed), 1u);
    CHECK_EQ(ed.active().undoStack.back().edits.size(), 2u);

    // Un solo undo borra la palabra completa escrita y restaura el cursor.
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "ho");
    CHECK_EQ(ed.active().cursor.col, 2);
}

TEST(undo_grouping_palabra_desde_cero_es_una_entrada) {
    Editor ed;
    type(ed, "hola");
    CHECK_EQ(ed.active().document.lineAt(0), "hola");
    CHECK_EQ(undoCount(ed), 1u);

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

// ---------------------------------------------------------------------------
// separados por espacio => palabra y espacio por aparte.
// ---------------------------------------------------------------------------

TEST(undo_grouping_separados_por_espacio) {
    Editor ed;
    type(ed, "hola que tal");
    CHECK_EQ(ed.active().document.lineAt(0), "hola que tal");
    // "hola" | " " | "que" | " " | "tal"
    CHECK_EQ(undoCount(ed), 5u);

    // El undo recorre el historial de atras para adelante.
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "hola que ");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "hola que");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "hola ");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "hola");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

// ---------------------------------------------------------------------------
// (nota de la especificacion): numeros y puntuacion se agrupan.
// ---------------------------------------------------------------------------

TEST(undo_grouping_puntuacion_se_agrupa) {
    Editor ed;
    type(ed, "(),.-_");
    CHECK_EQ(ed.active().document.lineAt(0), "(),.-_");
    CHECK_EQ(undoCount(ed), 1u);

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

TEST(undo_grouping_numeros_se_agrupan) {
    Editor ed;
    type(ed, "12345");
    CHECK_EQ(undoCount(ed), 1u);

    // Letras y numeros contiguos siguen la misma corrida.
    Editor ed2;
    type(ed2, "a1b2");
    CHECK_EQ(ed2.active().document.lineAt(0), "a1b2");
    CHECK_EQ(undoCount(ed2), 1u);
}

TEST(undo_grouping_puntuacion_entre_palabras) {
    Editor ed;
    // "hola," | " " | "mundo": la puntuacion pega a la palabra anterior.
    type(ed, "hola, mundo");
    CHECK_EQ(ed.active().document.lineAt(0), "hola, mundo");
    CHECK_EQ(undoCount(ed), 3u);

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "hola, ");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "hola,");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

TEST(undo_grouping_tab_es_separador) {
    Editor ed;
    type(ed, "a\tb");
    CHECK_EQ(ed.active().document.lineAt(0), "a\tb");
    // "a" | "\t" | "b": el tab separa igual que el espacio.
    CHECK_EQ(undoCount(ed), 3u);

    // El undo deshace cada entrada por separado: el tab se elimina como
    // caracter propio, sin quedar incorporado a ninguna palabra.
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "a\t");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "a");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

TEST(undo_grouping_espacios_consecutivos_entradas_independientes) {
    Editor ed;
    type(ed, "a  b");
    // "a" | " " | " " | "b": los espacios consecutivos NO se agrupan en
    // una sola entrada; cada uno es independiente.
    CHECK_EQ(undoCount(ed), 4u);

    // Cada undo quita exactamente una cosa: si los dos espacios fueran
    // UNA entrada agrupada, el segundo undo dejaria "a" en vez de "a ".
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "a  ");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "a ");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "a");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

TEST(undo_grouping_utf8_multibyte_se_agrupa) {
    Editor ed;
    type(ed, "café");
    CHECK_EQ(ed.active().document.lineAt(0), "café");
    CHECK_EQ(undoCount(ed), 1u);

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "");
}

// ---------------------------------------------------------------------------
// caracteres sueltos => entradas sueltas.
// ---------------------------------------------------------------------------

TEST(undo_grouping_caracteres_sueltos) {
    Editor ed;
    ed.active().document.restore({"junto no vamos"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 5;    // final de "junto"
    enterInteraccion(ed);

    ed.handleEvent(insert('s'));   // "juntos no vamos", cursor (0,6)
    CHECK_EQ(undoCount(ed), 1u);

    // El movimiento sella el grupo: la otra 's' es una entrada propia.
    // Desde (0,6) hasta el final de "no" en "juntos no vamos" hay 3 celdas.
    press(ed, InputEventType::MoveRight);
    press(ed, InputEventType::MoveRight);
    press(ed, InputEventType::MoveRight);
    ed.handleEvent(insert('s'));   // "juntos nos vamos"
    CHECK_EQ(ed.active().document.lineAt(0), "juntos nos vamos");
    CHECK_EQ(undoCount(ed), 2u);   // "s" y "s": dos entradas

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "juntos no vamos");
    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "junto no vamos");
}

// ---------------------------------------------------------------------------
// Sellados: cualquier evento intermedio corta la corrida.
// ---------------------------------------------------------------------------

TEST(undo_grouping_movimiento_sella_grupo) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::MoveRight);   // no-op al final, pero sella
    type(ed, "!");
    CHECK_EQ(ed.active().document.lineAt(0), "hola!");
    CHECK_EQ(undoCount(ed), 2u);
}

TEST(undo_grouping_cambio_de_modo_sella_grupo) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::Escape);      // -> Navegacion
    type(ed, "mundo");                      // re-ingresa: entrada nueva
    CHECK_EQ(ed.active().document.lineAt(0), "holamundo");
    CHECK_EQ(undoCount(ed), 2u);
}

TEST(undo_grouping_enter_sella_grupo) {
    Editor ed;
    type(ed, "hola");
    press(ed, InputEventType::InsertNewline);
    type(ed, "mundo");
    CHECK_EQ(ed.active().document.lineCount(), 2);
    // "hola" | split | "mundo"
    CHECK_EQ(undoCount(ed), 3u);
}

TEST(undo_grouping_backspace_sella_grupo) {
    Editor ed;
    type(ed, "hola");                       // 1 entrada "hola"
    press(ed, InputEventType::Backspace);   // borra 'a': entrada propia
    CHECK_EQ(ed.active().document.lineAt(0), "hol");
    CHECK_EQ(undoCount(ed), 2u);

    press(ed, InputEventType::Undo);        // deshace el backspace
    CHECK_EQ(ed.active().document.lineAt(0), "hola");
}

// ---------------------------------------------------------------------------
// Redo de una entrada agrupada.
// ---------------------------------------------------------------------------

TEST(undo_grouping_redo_restaura_la_palabra) {
    Editor ed;
    type(ed, "hola mundo");                 // "hola" | " " | "mundo"
    CHECK_EQ(undoCount(ed), 3u);

    press(ed, InputEventType::Undo);        // deshace "mundo"
    CHECK_EQ(ed.active().document.lineAt(0), "hola ");
    press(ed, InputEventType::Undo);        // deshace " "
    CHECK_EQ(ed.active().document.lineAt(0), "hola");

    press(ed, InputEventType::Redo);        // rehace " "
    CHECK_EQ(ed.active().document.lineAt(0), "hola ");
    press(ed, InputEventType::Redo);        // rehace "mundo"
    CHECK_EQ(ed.active().document.lineAt(0), "hola mundo");
}

// ---------------------------------------------------------------------------
// Rutas directas que NO pasan por handleEvent(): deben sellar igual.
// ---------------------------------------------------------------------------

TEST(undo_grouping_comando_directo_gui_sella_grupo) {
    Editor ed;
    ed.active().document.restore({"hola mundo"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;
    enterInteraccion(ed);

    ed.handleEvent(insert('X'));
    ed.handleEvent(insert('Y'));              // "XYhola mundo": 1 entrada,
    CHECK_EQ(undoCount(ed), 1u);              // grupo de palabra abierto

    // La GUI puede ejecutar comandos directamente (executeCommand), sin
    // sintetizar eventos: el movimiento NO pasa por handleEvent(), asi
    // que el sello tiene que vivir en executeCommand().
    ed.executeCommand("cursor.mover.fin");
    CHECK_EQ(ed.active().cursor.col, 12);    // final de "XYhola mundo"

    ed.handleEvent(insert('!'));              // corrida nueva: entrada propia
    CHECK_EQ(ed.active().document.lineAt(0), "XYhola mundo!");
    CHECK_EQ(undoCount(ed), 2u);

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "XYhola mundo");
}

TEST(undo_grouping_resize_directo_sella_grupo) {
    Editor ed;
    type(ed, "hola");                         // grupo abierto
    ed.resize(30, 100);                       // ruta directa de los run loops
    type(ed, "mundo");                        // corrida nueva: entrada propia
    CHECK_EQ(ed.active().document.lineAt(0), "holamundo");
    CHECK_EQ(undoCount(ed), 2u);
}

// ---------------------------------------------------------------------------
// Interaccion con los casos que NO cambian.
// ---------------------------------------------------------------------------

TEST(undo_grouping_reemplazo_manda_sobre_el_grupado) {
    Editor ed;
    ed.active().document.restore({"hola mundo"});
    ed.active().selection = Selection{{0, 5}, {0, 10}};   // "mundo"
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 10;
    ed.state_ = State::Seleccion;

    // El primer caracter reemplaza el rango y abre el grupo coalescente;
    // el resto se absorbe en la MISMA entrada (comportamiento que no
    // cambia con el agrupado por palabra).
    ed.handleEvent(insert('M'));
    for (char c : std::string("undo"))
        ed.handleEvent(insert(c));

    CHECK_EQ(ed.active().document.lineAt(0), "hola Mundo");
    CHECK_EQ(undoCount(ed), 1u);

    press(ed, InputEventType::Undo);
    CHECK_EQ(ed.active().document.lineAt(0), "hola mundo");
}

TEST(undo_grouping_cambio_de_buffer_no_absorbe_en_otro) {
    Editor ed;
    ed.active().document.restore({"aa"});
    ed.active().cursor.col = 2;
    type(ed, "bb");                          // A = "aabb": 1 entrada
    CHECK_EQ(undoCount(ed), 1u);

    // El cambio de buffer sella el grupo de A: la escritura en B crea
    // una entrada propia (nunca se absorbe en el historial de otro).
    ed.createBuffer();
    ed.active().document.restore({"x"});
    ed.active().cursor.col = 1;
    ed.handleEvent(insert('y'));             // B = "xy"
    CHECK_EQ(ed.active().document.lineAt(0), "xy");
    CHECK_EQ(undoCount(ed), 1u);

    press(ed, InputEventType::Undo);         // undo solo de B
    CHECK_EQ(ed.active().document.lineAt(0), "x");

    ed.activateBuffer(0);                    // A intacto
    CHECK_EQ(ed.active().document.lineAt(0), "aabb");
    CHECK_EQ(undoCount(ed), 1u);
    press(ed, InputEventType::Undo);         // deshace "bb" completo
    CHECK_EQ(ed.active().document.lineAt(0), "aa");
}