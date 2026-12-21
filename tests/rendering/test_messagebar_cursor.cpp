// Cursor en la barra de mensajes
// Al escribir en cualquiera de los cuatro campos de la barra 
// (Búsqueda, Ir a fila, Renombrar y Guardar como) 
// el único cursor visible está en la barra, parpadeante y en el punto donde se escribe, 
// no en el documento ni en la lista de archivos.
//
// Casos
// -----
// - messagebar_busqueda_render_cursor_en_messagebar:
//   Con el prompt de búsqueda abierto, el cursor de la barra aparece una sola vez y parpadea;
// - messagebar_irafila_render_cursor_en_messagebar:
//   Igual para el prompt de Ir a fila.
// - messagebar_renombrar_render_cursor_en_messagebar:
//   Igual para el prompt de Renombrar.
// - messagebar_saveas_render_cursor_en_messagebar_no_en_lista:
//   En Guardar como el cursor va a la barra con cualquier selección o scroll de la lista, 
//   nunca a la fila seleccionada de la lista.
// - messagebar_busqueda_editor_escribir_mueve_cursor:
//   Al escribir y borrar en la búsqueda, el cursor sigue en la barra y se mueve con el texto.
// - messagebar_busqueda_notfound_cursor_despues_de_query:
//   Con el aviso "not found", el cursor se queda tras lo escrito y no al final del aviso.
// - messagebar_busqueda_contador_cursor_despues_de_query:
//   Con el contador de coincidencias, el cursor se queda tras lo escrito y no al final del contador.
// - messagebar_irafila_editor_escribir_mueve_cursor:
//   En Ir a fila, escribir el número mantiene el cursor en la barra.
// - messagebar_renombrar_editor_cursor_no_en_documento:
//   Durante el renombrado real, el cursor no se dibuja en el documento.
// - messagebar_saveas_editor_cursor_no_en_lista:
//   Durante Guardar como el cursor se coloca tras el nombre escrito, no tras el texto de ayuda de la barra.
// - messagebar_utf8_wide_cursor_en_columnas_visuales_no_bytes:
//   Con caracteres anchos y acentuados, el cursor se coloca según las columnas visibles y no según los bytes del texto.
// - messagebar_utf8_wide_cursor_truncado_con_ancho_angosto:
//   Con el mismo texto y menos ancho, el cursor respeta el truncado.
// - messagebar_solo_etiqueta_en_negrita:
//   Solo la etiqueta del prompt va en negrita; lo escrito y los sufijos no.
// - messagebar_terminal_angosta_cursor_clampeado_a_ultima_celda:
//   En una terminal de una sola columna el cursor se recorta a la última celda pintable en vez de quedar fuera de la pantalla.
//
// Invariantes
// -----------
// 1. Mientras un campo de la barra está abierto hay un único cursor visible:
//    el de la barra, parpadeante.
// 2. El cursor del documento (o de la lista de archivos en Guardar como) no se
//    dibuja durante esos prompts.
// 3. El cursor se coloca donde se escribe, no al final de los sufijos
//    añadidos (aviso, contador, ayuda).
// 4. La posición se calcula en columnas visuales, no en bytes, y se recorta a
//    la última celda pintable cuando el texto no cabe.
// 5. Solo la etiqueta del prompt va en negrita; el texto escrito y los
//    sufijos van sin negrita.

#include <memory>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_tempfile.h"
#include "helpers/test_render_utils.h"

#include "base/utf8.h"
#include "layout/Gutter.h"
#include "layout/Layout.h"
#include "platform/InputEvent.h"
#include "rendering/RenderUtil.h"
#include "rendering/Sink.h"
#include "rendering/tty/TtyRenderer.h"
#include "rendering/tty/TtyChrome.h"

#define private public
#include "app/Editor.h"
#include "app/ChromePresentation.h"
#undef private

namespace {

namespace Ansi {
    constexpr const char* CURSOR_SHOW   = "\x1b[?25h";
    constexpr const char* CURSOR_BLINK  = "\x1b[1 q";
    constexpr const char* CURSOR_STEADY = "\x1b[2 q";
}

std::string docSeq(const Document& doc, const Cursor& cur, const Viewport& vp) {
    int gutterW = gutterWidth(doc.lineCount(), vp.width);
    Layout layout = computeLayout(vp.height, vp.width);
    int absCol = utf8::columnOf(doc.lineAt(cur.line), cur.col);
    int visCol = absCol - vp.left;
    int outRow = cur.line - vp.top + 1;
    int outCol = gutterW + visCol + 1 + layout.content.col;
    return "\x1b[" + std::to_string(outRow) + ";" + std::to_string(outCol) + "H";
}

std::string mbarSeq(const MessageBarData& msg, const Viewport& vp) {
    Layout layout = computeLayout(vp.height + kChromeRows, vp.width);
    CellPos c = chrome::messageBarCursorCell(layout.chrome, msg);
    return "\x1b[" + std::to_string(c.row + 1) + ";" + std::to_string(c.col + 1) + "H";
}

int countOccurrences(const std::string& hay, const std::string& needle) {
    int n = 0;
    for (std::size_t p = 0; (p = hay.find(needle, p)) != std::string::npos; ++n, ++p) {}
    return n;
}

InputEvent insert(char c) {
    InputEvent e;
    e.type = InputEventType::InsertChar;
    e.text = std::string(1, c);
    return e;
}

void press(Editor& ed, InputEventType t) {
    InputEvent e;
    e.type = t;
    ed.handleEvent(e);
}

void typeBytes(Editor& ed, const std::string& s) {
    for (unsigned char c : s) ed.handleEvent(insert(c));
}

std::string fullFrame(Editor& ed, StringSink& sink) {
    ed.invalidateScreen();
    sink.buf.clear();
    ed.renderFrame();
    return sink.buf;
}

std::string expectedDocSeq(Editor& ed) {
    Buffer& b = ed.active();
    return docSeq(b.document, b.cursor, b.viewport);
}

}  // namespace

TEST(messagebar_busqueda_render_cursor_en_messagebar) {
    Document doc;
    doc.restore({"hola mundo"});
    Viewport vp;
    vp.top = 0; vp.left = 0; vp.height = 5; vp.width = 30;
    Cursor cur;
    cur.line = 0; cur.col = 0;
    TtyRenderer r;
    Message prompt{std::string("Find: ho"), MessageKind::Prompt, std::nullopt};

    ChromeRequest chrome = makeChromeRequest(prompt, State::Busqueda);
    std::string frame = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(frame.find("Find: ho") != std::string::npos);
    CHECK(!(frame.find(docSeq(doc, cur, vp)) != std::string::npos));
    CHECK_EQ(countOccurrences(frame, mbarSeq(chrome.message, vp)), 1);
    CHECK_EQ(countOccurrences(frame, Ansi::CURSOR_SHOW), 1);
    CHECK(frame.find(Ansi::CURSOR_BLINK) != std::string::npos);
    CHECK(!(frame.find(Ansi::CURSOR_STEADY) != std::string::npos));
}

TEST(messagebar_irafila_render_cursor_en_messagebar) {
    Document doc;
    doc.restore({"a", "b", "c"});
    Viewport vp;
    vp.top = 0; vp.left = 0; vp.height = 5; vp.width = 30;
    Cursor cur;
    cur.line = 0; cur.col = 0;
    TtyRenderer r;
    Message prompt{std::string("ir a fila: 12"), MessageKind::Prompt, std::nullopt};
    ChromeRequest chrome = makeChromeRequest(prompt, State::IrAFila);

    std::string frame = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(!(frame.find(docSeq(doc, cur, vp)) != std::string::npos));
    CHECK_EQ(countOccurrences(frame, mbarSeq(chrome.message, vp)), 1);
    CHECK_EQ(countOccurrences(frame, Ansi::CURSOR_SHOW), 1);
    CHECK(frame.find(Ansi::CURSOR_BLINK) != std::string::npos);
}

TEST(messagebar_renombrar_render_cursor_en_messagebar) {
    Document doc;
    doc.restore({"hola"});
    Viewport vp;
    vp.top = 0; vp.left = 0; vp.height = 5; vp.width = 30;
    Cursor cur;
    cur.line = 0; cur.col = 0;
    TtyRenderer r;
    Message prompt{std::string("Nombre del archivo: a.txt"), MessageKind::Prompt, std::nullopt};
    ChromeRequest chrome = makeChromeRequest(prompt, State::Renombrar);
    
    std::string frame = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(!(frame.find(docSeq(doc, cur, vp)) != std::string::npos));
    CHECK_EQ(countOccurrences(frame, mbarSeq(chrome.message, vp)), 1);
    CHECK_EQ(countOccurrences(frame, Ansi::CURSOR_SHOW), 1);
    CHECK(frame.find(Ansi::CURSOR_BLINK) != std::string::npos);
}

TEST(messagebar_saveas_render_cursor_en_messagebar_no_en_lista) {
    TtyRenderer r;
    std::vector<FileListItem> items = {{"a.txt", false}, {"b.txt", false},
                                       {"c.txt", false}, {"dir", true},
                                       {"e.txt", false}};

    // Input "nuevo.txt" (9) tras "Nombre del Archivo: " (20): 
    // el cursor va al final del nombre (offset 29), no al final de la línea 
    // (54 visibles truncadas a 36 con width=40). 
    // CUP fijo "\x1b[12;31H"; el del final sería "\x1b[12;38H".
    MessageBarData msg{std::string("Nombre del Archivo: nuevo.txt (Control+S para Guardar)"),MessageKind::Prompt};
    msg.cursor = 20 + 9;
    const std::string mbarSeq = "\x1b[12;31H";
    const std::string endSeq  = "\x1b[12;38H";
    CHECK(mbarSeq != endSeq);
    
    // Contrato general: 
    // sea cual sea el seleccionado/scroll, el cursor va al MessageBar
    // NUNCA a la fila de la lista (antes: CUP selected-scroll+1,1).
    const struct Case { 
        int selected;
        int scroll;
    }
    cases[] = {{0, 0}, {1, 0}, {4, 1},};
    
    for (const auto& c : cases) {
        std::string frame = r.buildSaveAsFileListScreen(items, c.selected, c.scroll, "/tmp", msg, 40, 10);
        const std::string listSeq = "\x1b[" + std::to_string(c.selected - c.scroll + 1) + ";1H";
        CHECK(listSeq != mbarSeq);
        CHECK_EQ(countOccurrences(frame, mbarSeq), 1);
        CHECK(!(frame.find(listSeq) != std::string::npos));
        CHECK(!(frame.find(endSeq) != std::string::npos));
        CHECK_EQ(countOccurrences(frame, Ansi::CURSOR_SHOW), 1);
        CHECK(frame.find(Ansi::CURSOR_BLINK) != std::string::npos);
    }
}

TEST(messagebar_busqueda_editor_escribir_mueve_cursor) {
    Editor ed;
    StringSink sink;
    
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para afirmar bytes ANSI
    ed.setSink(sink);
    ed.active().document.restore({"hola mundo hola"});
    ed.executeCommand("navegacion.buscar");
    CHECK(ed.getStateForTesting() == State::Busqueda);
    
    std::string f0 = fullFrame(ed, sink);
    const std::string doc0 = expectedDocSeq(ed);
    CHECK(!(f0.find(doc0) != std::string::npos));
    CHECK(f0.find(Ansi::CURSOR_BLINK) != std::string::npos);
    
    typeBytes(ed, "ho");
    std::string f1 = fullFrame(ed, sink);
    // Con boldPrefix solo la etiqueta va en negrita: 
    // hay un reset ANSI entre "Find: " y la query, asi que no son contiguos en el frame.
    CHECK(f1.find("Find: ") != std::string::npos);
    CHECK(f1.find("ho") != std::string::npos);
    CHECK(!(f1.find(expectedDocSeq(ed)) != std::string::npos));
    CHECK_EQ(countOccurrences(f1, Ansi::CURSOR_SHOW), 1);
    
    press(ed, InputEventType::Backspace);
    std::string f2 = fullFrame(ed, sink);
    CHECK(f2.find("Find: ") != std::string::npos);
    CHECK(f2.find("h") != std::string::npos);
    CHECK(!(f2.find(expectedDocSeq(ed)) != std::string::npos));
    CHECK_EQ(countOccurrences(f2, Ansi::CURSOR_SHOW), 1);
}

// El cursor se queda donde se escribe (tras la query)
// aunque el mensaje siga con " - not found": "Find: xyz" son 9 cols -> CUP col 11; 
// el final del texto (21 cols) sería col 23.
TEST(messagebar_busqueda_notfound_cursor_despues_de_query) {
    Editor ed;
    StringSink sink;
    
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para afirmar bytes ANSI
    ed.setSink(sink);
    ed.active().document.restore({"hola mundo"});
    ed.executeCommand("navegacion.buscar");
    typeBytes(ed, "xyz");
    Viewport vp = ed.active().viewport;
    const std::string row = std::to_string(vp.height + 2);
    std::string f = fullFrame(ed, sink);
    
    // Etiqueta en negrita + resto sin negrita: no contiguos por el reset.
    CHECK(f.find("Find: ") != std::string::npos);
    CHECK(f.find("xyz - not found") != std::string::npos);
    CHECK_EQ(countOccurrences(f, "\x1b[" + row + ";11H"), 1);
    CHECK(!(f.find("\x1b[" + row + ";23H") != std::string::npos));
    CHECK_EQ(countOccurrences(f, Ansi::CURSOR_SHOW), 1);
    CHECK(f.find(Ansi::CURSOR_BLINK) != std::string::npos);
}

// Idem con contador de matches: "Find: ho (1/2)", cursor tras "ho"
// (8 cols -> CUP col 10); 
// el final (13 cols) sería col 15.
TEST(messagebar_busqueda_contador_cursor_despues_de_query) {
    Editor ed;
    StringSink sink;
    
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para afirmar bytes ANSI
    ed.setSink(sink);
    ed.active().document.restore({"hola mundo hola"});
    ed.executeCommand("navegacion.buscar");
    typeBytes(ed, "ho");
    Viewport vp = ed.active().viewport;
    const std::string row = std::to_string(vp.height + 2);
    std::string f = fullFrame(ed, sink);
    
    CHECK(f.find("Find: ") != std::string::npos);
    CHECK(f.find("ho (1/2)") != std::string::npos);
    CHECK_EQ(countOccurrences(f, "\x1b[" + row + ";10H"), 1);
    CHECK(!(f.find("\x1b[" + row + ";15H") != std::string::npos));
    CHECK_EQ(countOccurrences(f, Ansi::CURSOR_SHOW), 1);
    CHECK(f.find(Ansi::CURSOR_BLINK) != std::string::npos);
}

TEST(messagebar_irafila_editor_escribir_mueve_cursor) {
    Editor ed;
    StringSink sink;
    
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para afirmar bytes ANSI
    ed.setSink(sink);
    ed.active().document.restore({"a", "b", "c", "d"});
    ed.executeCommand("navegacion.ir_a_fila");
    CHECK(ed.getStateForTesting() == State::IrAFila);
    
    typeBytes(ed, "2");
    std::string f1 = fullFrame(ed, sink);
    // Solo la etiqueta va en negrita (reset entre etiqueta y query).
    CHECK(f1.find("ir a fila: ") != std::string::npos);
    CHECK(ed.getGoToLineQueryForTesting() == "2");
    CHECK(!(f1.find(expectedDocSeq(ed)) != std::string::npos));
    CHECK_EQ(countOccurrences(f1, Ansi::CURSOR_SHOW), 1);
    CHECK(f1.find(Ansi::CURSOR_BLINK) != std::string::npos);
}

TEST(messagebar_renombrar_editor_cursor_no_en_documento) {
    testfw::TempFile f;
    f.write("hola");
    Editor ed;
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para afirmar bytes ANSI
    StringSink sink;
    ed.setSink(sink);
    CHECK(ed.loadIntoActiveBuffer(f.path));
    
    press(ed, InputEventType::Prefix);
    ed.handleEvent(insert('r'));
    CHECK(ed.getStateForTesting() == State::Renombrar);
    
    std::string during = fullFrame(ed, sink);
    CHECK(during.find("Nombre del Archivo: ") != std::string::npos);
    CHECK(!(during.find(expectedDocSeq(ed)) != std::string::npos));
    CHECK_EQ(countOccurrences(during, Ansi::CURSOR_SHOW), 1);
    CHECK(during.find(Ansi::CURSOR_BLINK) != std::string::npos);
}

TEST(messagebar_saveas_editor_cursor_no_en_lista) {
    testfw::TempFile f;
    f.write("hola");
    Editor ed;
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para afirmar bytes ANSI
    StringSink sink;
    ed.setSink(sink);
    CHECK(ed.loadIntoActiveBuffer(f.path));
    
    press(ed, InputEventType::Prefix);
    press(ed, InputEventType::Save);
    CHECK(ed.getStateForTesting() == State::SaveAsFileBrowser);
    
    // Nombre conocido para fijar el CUP: se borra el precargado y se escribe.
    for (int i = 0; i < 500 && !ed.saveAsFileName_.empty(); ++i)
        press(ed, InputEventType::Backspace);
    CHECK(ed.saveAsFileName_.empty());
    
    typeBytes(ed, "nuevo.txt");
    Viewport vp = ed.active().viewport;
    const std::string row = std::to_string(vp.height + 2);
    std::string after = fullFrame(ed, sink);
    // Cursor al final del nombre (20+9=29 cols -> CUP col 31), no al final
    // de " (Control+S para Guardar)" (54 cols -> CUP col 56).
    CHECK_EQ(countOccurrences(after, "\x1b[" + row + ";31H"), 1);
    CHECK(!(after.find("\x1b[" + row + ";56H") != std::string::npos));
    CHECK_EQ(countOccurrences(after, Ansi::CURSOR_SHOW), 1);
    CHECK(after.find(Ansi::CURSOR_BLINK) != std::string::npos);
}

// El CUP del MessageBar se calcula en columnas visuales, no en bytes:
// "Nombre del archivo: " 
// (20 ASCII) + á (U+00E1: 2 bytes, 1 col) + (U+4E2D: 3 bytes, 2 cols) + ".txt" (4) 
// = 29 bytes pero 27 columnas.
// Con width=40 no hay truncado (avail 36): col 0-based = 0+1+27 = 28,
// CUP "\x1b[7;29H". 
// Un cálculo por bytes daría "\x1b[7;31H".
TEST(messagebar_utf8_wide_cursor_en_columnas_visuales_no_bytes) {
    Document doc;
    doc.restore({"hola"});
    Viewport vp;
    vp.top = 0; vp.left = 0; vp.height = 5; vp.width = 40;
    Cursor cur;
    cur.line = 0; cur.col = 0;
    TtyRenderer r;
    Message prompt{std::string("Nombre del archivo: á中.txt"), MessageKind::Prompt, std::nullopt};
    
    ChromeRequest chrome = makeChromeRequest(prompt, State::Renombrar);
    std::string frame = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    
    CHECK(!(frame.find(docSeq(doc, cur, vp)) != std::string::npos));
    CHECK_EQ(countOccurrences(frame, "\x1b[7;29H"), 1);
    CHECK(!(frame.find("\x1b[7;31H") != std::string::npos));
    CHECK_EQ(countOccurrences(frame, Ansi::CURSOR_SHOW), 1);
    CHECK(frame.find(Ansi::CURSOR_BLINK) != std::string::npos);
}

// Mismo texto con width=30: 
// avail = 26, se trunca la 't' final (col 27) y el CUP queda en col 0-based = 0+1+26 = 27 
// -> "\x1b[7;28H". Por bytes + clamp daría "\x1b[7;30H".
TEST(messagebar_utf8_wide_cursor_truncado_con_ancho_angosto) {
    Document doc;
    doc.restore({"hola"});
    Viewport vp;
    vp.top = 0; vp.left = 0; vp.height = 5; vp.width = 30;
    Cursor cur;
    cur.line = 0; cur.col = 0;
    TtyRenderer r;
    Message prompt{std::string("Nombre del archivo: á中.txt"), MessageKind::Prompt, std::nullopt};
    
    ChromeRequest chrome = makeChromeRequest(prompt, State::Renombrar);
    std::string frame = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    
    CHECK(!(frame.find(docSeq(doc, cur, vp)) != std::string::npos));
    CHECK_EQ(countOccurrences(frame, "\x1b[7;28H"), 1);
    CHECK(!(frame.find("\x1b[7;30H") != std::string::npos));
    CHECK_EQ(countOccurrences(frame, Ansi::CURSOR_SHOW), 1);
    CHECK(frame.find(Ansi::CURSOR_BLINK) != std::string::npos);
}

// Solo la etiqueta del prompt va en negrita: 
// el input del usuario y los sufijos decorativos van sin negrita 
// (reset entre ambos tramos).
TEST(messagebar_solo_etiqueta_en_negrita) {
    TtyChrome chrome;
    const TtyTheme& T = chrome.theme();
    MessageBarData msg{std::string("ir a fila: 85"), MessageKind::Prompt};
    msg.boldPrefix = 11;
    const std::string row = chrome.renderMessageBar(40, msg);
    
    // Estructura exacta prefix/reset/suffix: 
    // la etiqueta sale en negrita y la query aparece justo tras el reset, 
    // fuera del modo bold (el estilo del sufijo en Prompt es T.message, sin negrita). 
    // Esto demuestra que el input salió del bold, no solo que el texto está presente.
    CHECK(row.find(T.prompt + "ir a fila: " + T.reset + T.message + "85") != std::string::npos);
    // El mensaje completo NO va en un solo tramo en negrita.
    CHECK(!(row.find(T.prompt + "ir a fila: 85") != std::string::npos));
    // Sin prefijo: comportamiento anterior (todo con el estilo del kind).
    MessageBarData legacy{std::string("ir a fila: 85"), MessageKind::Prompt};
    CHECK(chrome.renderMessageBar(40, legacy).find(T.prompt + "ir a fila: 85") != std::string::npos);
}

// Terminal degeneradamente angosta (width=1): 
// padL consume la única columna, avail=0, nada del texto cabe 
// (ni siquiera una celda multibyte parcial) 
// y el cálculo crudo daría col 0-based = 1, fuera de la terminal.
// Semantica explícita: con el texto ocupando todo el espacio disponible,
// el cursor va SOBRE la última celda pintable (col 0 -> CUP "\x1b[7;1H"),
// no despues del texto (sin el clamp sería "\x1b[7;2H", inválido en 1 columna).
TEST(messagebar_terminal_angosta_cursor_clampeado_a_ultima_celda) {
    Document doc;
    doc.restore({"hola"});
    Viewport vp;
    vp.top = 0; vp.left = 0; vp.height = 5; vp.width = 1;
    Cursor cur;
    cur.line = 0; cur.col = 0;
    TtyRenderer r;
    Message prompt{std::string("Nombre del archivo: á中.txt"), MessageKind::Prompt, std::nullopt};
    
    ChromeRequest chrome = makeChromeRequest(prompt, State::Renombrar);
    std::string frame = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    
    CHECK(!(frame.find(docSeq(doc, cur, vp)) != std::string::npos));
    CHECK_EQ(countOccurrences(frame, "\x1b[7;1H"), 1);
    CHECK(!(frame.find("\x1b[7;2H") != std::string::npos));
    CHECK_EQ(countOccurrences(frame, Ansi::CURSOR_SHOW), 1);
    CHECK(frame.find(Ansi::CURSOR_BLINK) != std::string::npos);
}
