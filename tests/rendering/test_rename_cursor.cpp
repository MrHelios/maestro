// Renombrar archivo: dónde se dibuja el cursor
// Al renombrar un archivo, el cursor deja de estar en el documento y pasa a la barra de mensajes, 
// donde se escribe el nuevo nombre. Al cancelar o confirmar, el cursor vuelve al documento.
//
// Casos
// -----
// - rename_cursor_VisibleForMode_es_true:
//   Comprueba en qué modos se muestra el cursor y en cuáles se coloca dentro de la barra de mensajes.
// - rename_cursor_unico_en_messagebar:
//   Durante el renombrado solo hay un cursor visible
//   (parpadeante, al final del texto de la barra)
//   el cursor del documento no se pinta. En navegación normal el cursor sí sigue en el documento.
// - rename_cursor_esc_saca_prompt_y_cursor_vuelve_al_archivo:
//   Al pulsar Escape desaparece el prompt y el cursor vuelve al archivo.
// - rename_cursor_enter_saca_prompt_y_cursor_vuelve_al_archivo:
//   Al pulsar Enter se confirma el nombre: el archivo se renombra en disco,
//   el prompt desaparece y el cursor vuelve al archivo.
//
// Invariantes
// -----------
// 1. Durante el renombrado hay un único cursor visible: el de la barra de
//    mensajes, parpadeante y al final del texto.
// 2. El cursor del documento no se dibuja mientras el prompt de renombrado
//    está abierto.
// 3. Tras Enter o Escape el prompt desaparece y queda un único cursor en el
//    documento, con un único aviso de cursor visible.
// 4. Enter además aplica el cambio de nombre en disco y deja el editor en
//    estado de navegación.
// 5. En navegación normal el cursor permanece en el documento.

#include <cstdio>
#include <memory>
#include <string>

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

#define private public
#include "app/Editor.h"
#include "app/ChromePresentation.h"
#undef private

namespace {

namespace Ansi {
    constexpr const char* CURSOR_SHOW  = "\x1b[?25h";
    constexpr const char* CURSOR_BLINK = "\x1b[1 q";
}

std::string cursorMoveSeq(const Document& doc, const Cursor& cur, const Viewport& vp) {
    int gutterW = gutterWidth(doc.lineCount(), vp.width);
    Layout layout = computeLayout(vp.height, vp.width);
    int absCol = utf8::columnOf(doc.lineAt(cur.line), cur.col);
    int visCol = absCol - vp.left;
    int outRow = cur.line - vp.top + 1;
    int outCol = gutterW + visCol + 1 + layout.content.col;
    return "\x1b[" + std::to_string(outRow) + ";" + std::to_string(outCol) + "H";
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

void pressEvent(Editor& ed, const InputEvent& e)
{
    ed.handleEvent(e);
}

void typeBytes(Editor& ed, const std::string& s) {
    for (unsigned char c : s) ed.handleEvent(insert(c));
}

void openRename(Editor& ed) {
    press(ed, InputEventType::Prefix);
    pressEvent(ed, insert('r'));
}

void clearRename(Editor& ed) {
    while (!ed.renameQuery_.empty()) press(ed, InputEventType::Backspace);
}

// Frame completo del Editor (invalidate + renderFrame)
// para no depender del fast path del diff entre capturas.
std::string fullFrame(Editor& ed, StringSink& sink) {
    ed.invalidateScreen();
    sink.buf.clear();
    ed.renderFrame();
    return sink.buf;
}

std::string expectedCursorSeq(Editor& ed) {
    Buffer& b = ed.active();
    return cursorMoveSeq(b.document, b.cursor, b.viewport);
}

}  // namespace

TEST(rename_cursor_VisibleForMode_es_true) {
    CHECK(cursorVisibleForMode(State::Renombrar));
    CHECK(cursorVisibleForMode(State::Busqueda));
    CHECK(cursorVisibleForMode(State::Navegacion));
    CHECK(cursorVisibleForMode(State::IrAFila));
    CHECK(cursorInMessageBarFor(State::Renombrar));
    CHECK(cursorInMessageBarFor(State::Busqueda));
    CHECK(cursorInMessageBarFor(State::IrAFila));
    CHECK(cursorInMessageBarFor(State::SaveAsFileBrowser));
    CHECK(!cursorInMessageBarFor(State::Navegacion));
}

TEST(rename_cursor_unico_en_messagebar) {
    Document doc;
    doc.restore({"hola mundo"});
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 5;
    vp.width = 30;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;
    TtyRenderer r;
    Message prompt{std::string("Nombre del archivo: orig.txt"), MessageKind::Prompt, std::nullopt};
    ChromeRequest chrome = makeChromeRequest(prompt, State::Renombrar);
    std::string frame = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(frame.find("Nombre del archivo:") != std::string::npos);

    Layout layout = computeLayout(vp.height + kChromeRows, vp.width);
    CellPos mbar = chrome::messageBarCursorCell(layout.chrome, chrome.message);
    CHECK(mbar.valid());

    const std::string mbarSeq = "\x1b[" + std::to_string(mbar.row + 1) + ";" + std::to_string(mbar.col + 1) + "H";
    const std::string docSeq = cursorMoveSeq(doc, cur, vp);
    CHECK(!(frame.find(docSeq) != std::string::npos));
    CHECK_EQ(countOccurrences(frame, mbarSeq), 1);
    CHECK_EQ(countOccurrences(frame, Ansi::CURSOR_SHOW), 1);
    CHECK(frame.find(Ansi::CURSOR_BLINK) != std::string::npos);

    // Contraste: Navegacion sigue en el documento.
    chrome = makeChromeRequest("", State::Navegacion);
    std::string fNav = r.buildScreen(doc, cur, vp, "t", false, chrome,std::nullopt, std::nullopt);
    CHECK(fNav.find(docSeq) != std::string::npos);
}

TEST(rename_cursor_esc_saca_prompt_y_cursor_vuelve_al_archivo) {
    testfw::TempFile f;
    f.write("hola mundo");
    Editor ed;
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para afirmar bytes ANSI
    StringSink sink;
    ed.setSink(sink);
    CHECK(ed.loadIntoActiveBuffer(f.path));

    openRename(ed);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::Renombrar));

    const std::string docSeq = expectedCursorSeq(ed);
    std::string during = fullFrame(ed, sink);
    CHECK(during.find("Nombre del Archivo: ") != std::string::npos);
    // Durante el prompt el cursor del documento se desactiva.
    CHECK(!(during.find(docSeq) != std::string::npos));
    CHECK_EQ(countOccurrences(during, Ansi::CURSOR_SHOW), 1);
    CHECK(during.find(Ansi::CURSOR_BLINK) != std::string::npos);

    press(ed, InputEventType::Escape);
    std::string after = fullFrame(ed, sink);
    CHECK(!(after.find("Nombre del archivo:") != std::string::npos));
    CHECK_EQ(countOccurrences(after, docSeq), 1);
    CHECK_EQ(countOccurrences(after, Ansi::CURSOR_SHOW), 1);
}

TEST(rename_cursor_enter_saca_prompt_y_cursor_vuelve_al_archivo) {
    testfw::TempFile fOrig;
    fOrig.write("hola mundo");
    const std::string newBase = std::filesystem::path(testfw::tmpPath()).filename().string();
    const std::string newAbs = (std::filesystem::path(fOrig.path).parent_path() / newBase).string();
    std::remove(newAbs.c_str());

    Editor ed;
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para afirmar bytes ANSI
    StringSink sink;
    ed.setSink(sink);
    CHECK(ed.loadIntoActiveBuffer(fOrig.path));

    openRename(ed);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::Renombrar));

    clearRename(ed);
    typeBytes(ed, newBase);
    press(ed, InputEventType::InsertNewline);
    CHECK(static_cast<int>(ed.state_) == static_cast<int>(State::Navegacion));
    CHECK_EQ(ed.active().filename, newAbs);
    CHECK(std::filesystem::exists(newAbs));

    const std::string seq = expectedCursorSeq(ed);
    std::string after = fullFrame(ed, sink);
    CHECK(!(after.find("Nombre del archivo:") != std::string::npos));
    CHECK_EQ(countOccurrences(after, seq), 1);
    CHECK_EQ(countOccurrences(after, Ansi::CURSOR_SHOW), 1);

    std::remove(newAbs.c_str());
}
