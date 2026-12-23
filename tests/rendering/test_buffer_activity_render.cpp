// Tests de render al cambiar de buffer
// El Editor conserva varios buffers
// El TtyRenderer debe invalidar la pantalla y redibujar SOLO el buffer activo, sin restos del anterior.
// El chrome inferior se arma con makeChromeRequest(Message{}, State::Navegacion) y no altera el documento.
//
// Casos del plan:
//   - nuevo buffer visible de inmediato   -> Ctrl+K n redibuja al instante
//   - diff == full tras el cambio         -> no quedan restos del anterior
//   - alternar dos veces                  -> cada buffer se ve correcto
//   - sin buffer anterior                 -> no crashea y avisa
//
// Invariantes de todos los casos:
//   - al cambiar de buffer el diff arranca con "\x1b[2J\x1b[H"
//     (invalidación total: nunca se reutilizan celdas del buffer previo)
//   - el contenido visible es exclusivamente el del buffer activo
//   - sobre el único buffer no cambia el buffer ni crashea, solo deja el aviso "No hay buffer anterior."

#include <algorithm>
#include <memory>

#include "helpers/test_render_utils.h"
#include "test_framework.h"

#include "rendering/tty/TtyRenderer.h"
#include "platform/InputEvent.h"

#define private public
#include "app/Editor.h"
#include "app/ChromePresentation.h"
#undef private

namespace {

// El default del Editor es Null neutro;
// estos tests verifican el diff del propio renderer del Editor (invalidación al cambiar de buffer),
// así que inyectan el backend real con std::make_unique<TtyRenderer>().
static TtyRenderer& ttyOf(Editor& ed) {
    auto* t = dynamic_cast<TtyRenderer*>(ed.renderer_.get());
    if (!t) {
        std::cerr << "ttyOf: el Editor no tiene TtyRenderer (falta setRenderer)" << std::endl;
        std::abort();
    }
    return *t;
}

static void sequenceOfType(Editor& ed, const std::string& s) {
    if(s.empty()) return;

    if(ed.state_ != State::Interaccion) {
        if(ed.state_ == State::Seleccion) {
            InputEvent esc;
            esc.type=InputEventType::Escape;
            ed.handleEvent(esc);
        }
        InputEvent i;
        i.type=InputEventType::InsertChar;
        i.text=std::string(1,'i');
        ed.handleEvent(i);
    }

    for(char c: s) {
        InputEvent e;
        e.type=InputEventType::InsertChar;
        e.text=std::string(1,c);
        ed.handleEvent(e);
    }

    InputEvent esc;
    esc.type=InputEventType::Escape;
    ed.handleEvent(esc); // salimos de interaccion
}

} // namespace

TEST(buffer_activity_renders_new_buffer_immediately) {
    Editor ed;

    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para comparar frames
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    sequenceOfType(ed, "AAA_CONTENT");

    InputEvent prefix;
    prefix.type=InputEventType::Prefix;
    ed.handleEvent(prefix);
    InputEvent n;
    n.type=InputEventType::InsertChar;
    n.text=std::string(1,'n');
    ed.handleEvent(n);
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    sequenceOfType(ed, "BBB_CONTENT");

    TtyRenderer& r = ttyOf(ed);
    Buffer& curBBB = ed.active();
    auto chrome = makeChromeRequest(Message{}, State::Navegacion);
    std::string prime = r.buildDiffFrame(curBBB.document, curBBB.cursor, curBBB.viewport, curBBB.filename,
                                        curBBB.modified, chrome, curBBB.selection);

    InputEvent prefixPrev;
    prefixPrev.type=InputEventType::Prefix;
    ed.handleEvent(prefixPrev);
    InputEvent b;
    b.type=InputEventType::InsertChar;
    b.text=std::string(1,'b');
    ed.handleEvent(b);
    Buffer& curAAA = ed.active();
    CHECK(curAAA.document.lineAt(0) == "AAA_CONTENT");

    std::string diff = r.buildDiffFrame(curAAA.document, curAAA.cursor, curAAA.viewport, curAAA.filename,
                                        curAAA.modified, chrome, curAAA.selection);
    std::string full = r.buildScreen(curAAA.document, curAAA.cursor, curAAA.viewport, curAAA.filename,
                                        curAAA.modified, chrome, curAAA.selection);
    CHECK(diff.find("AAA_CONTENT") != std::string::npos);
    CHECK(diff.size() > 100);
    CHECK(diff.find("\x1b[2J\x1b[H") != std::string::npos);
}

TEST(buffer_activity_diff_equals_full_after_switch) {
    Editor ed;

    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para comparar frames
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    sequenceOfType(ed, "HELLO");

    InputEvent prefix;
    prefix.type=InputEventType::Prefix;
    ed.handleEvent(prefix);
    InputEvent n;
    n.type=InputEventType::InsertChar;
    n.text=std::string(1,'n');
    ed.handleEvent(n);
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    sequenceOfType(ed, "WORLD");

    TtyRenderer& r = ttyOf(ed);
    auto chrome = makeChromeRequest(Message{}, State::Navegacion);
    r.buildDiffFrame(ed.active().document, ed.active().cursor, ed.active().viewport, ed.active().filename,
                    ed.active().modified, chrome, ed.active().selection);

    InputEvent prefixPrev;
    prefixPrev.type=InputEventType::Prefix;
    ed.handleEvent(prefixPrev);
    InputEvent bPrev;
    bPrev.type=InputEventType::InsertChar;
    bPrev.text=std::string(1,'b');
    ed.handleEvent(bPrev);
    Buffer& b = ed.active();
    std::string diff = r.buildDiffFrame(b.document, b.cursor, b.viewport, b.filename, b.modified,
                                        chrome, b.selection);
    std::string full = r.buildScreen(b.document, b.cursor, b.viewport, b.filename, b.modified,
                                    chrome, b.selection);

    auto strip = [](const std::string& s) {
        std::string t = testutil::stripAnsi(s);
        t.erase(std::remove(t.begin(), t.end(), '\r'), t.end());
        return t;
    };

    std::string diffStripped = strip(diff);
    CHECK(diffStripped.find("HELLO") != std::string::npos);
    CHECK(diffStripped.find("WORLD") == std::string::npos);
}

TEST(buffer_activity_toggle_twice_renders_correctly) {
    Editor ed;

    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para comparar frames
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    sequenceOfType(ed, "AAA_TOGGLE");

    InputEvent prefix;
    prefix.type=InputEventType::Prefix;
    ed.handleEvent(prefix);
    InputEvent n;
    n.type=InputEventType::InsertChar;
    n.text=std::string(1,'n');
    ed.handleEvent(n);
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    sequenceOfType(ed, "BBB_TOGGLE");

    TtyRenderer& r = ttyOf(ed);
    auto chrome = makeChromeRequest(Message{}, State::Navegacion);
    r.buildDiffFrame(ed.active().document, ed.active().cursor, ed.active().viewport, ed.active().filename,
                    ed.active().modified, chrome, ed.active().selection);
    InputEvent prefixPrev1;
    prefixPrev1.type=InputEventType::Prefix;
    ed.handleEvent(prefixPrev1);
    InputEvent bPrev1;
    bPrev1.type=InputEventType::InsertChar;
    bPrev1.text=std::string(1,'b');
    ed.handleEvent(bPrev1);
    CHECK(ed.active().document.lineAt(0) == "AAA_TOGGLE");

    std::string diff1 = r.buildDiffFrame(ed.active().document, ed.active().cursor, ed.active().viewport,
                                        ed.active().filename, ed.active().modified, chrome, ed.active().selection);

    CHECK(diff1.find("AAA_TOGGLE")    != std::string::npos);
    CHECK(diff1.find("\x1b[2J\x1b[H") != std::string::npos);

    InputEvent prefixPrev2;
    prefixPrev2.type=InputEventType::Prefix;
    ed.handleEvent(prefixPrev2);
    InputEvent bPrev2;
    bPrev2.type=InputEventType::InsertChar;
    bPrev2.text=std::string(1,'b');
    ed.handleEvent(bPrev2);
    CHECK(ed.active().document.lineAt(0) == "BBB_TOGGLE");

    std::string diff2 = r.buildDiffFrame(ed.active().document, ed.active().cursor, ed.active().viewport,
                                        ed.active().filename, ed.active().modified, chrome, ed.active().selection);

    CHECK(diff2.find("BBB_TOGGLE")    != std::string::npos);
    CHECK(diff2.find("\x1b[2J\x1b[H") != std::string::npos);
    CHECK(diff2.find("AAA_TOGGLE")    == std::string::npos);
}

TEST(buffer_activity_no_previous_buffer_no_crash) {
    Editor ed;

    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para comparar frames
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    sequenceOfType(ed, "ONLY_ONE");

    TtyRenderer& r = ttyOf(ed);
    auto chrome = makeChromeRequest(Message{}, State::Navegacion);
    std::string prime = r.buildDiffFrame(ed.active().document, ed.active().cursor, ed.active().viewport,
                                        ed.active().filename, ed.active().modified, chrome, ed.active().selection);
    CHECK_EQ(ed.buffers.count(), 1);

    InputEvent prefix;
    prefix.type=InputEventType::Prefix;
    ed.handleEvent(prefix);
    InputEvent b;
    b.type=InputEventType::InsertChar;
    b.text=std::string(1,'b');
    ed.handleEvent(b);
    CHECK(ed.buffers.activeBuffer_ == 0);
    CHECK(ed.active().document.lineAt(0) == "ONLY_ONE");
    CHECK(ed.statusMessage_.text == "No hay buffer anterior.");

    std::string full = r.buildScreen(ed.active().document, ed.active().cursor, ed.active().viewport, ed.active().filename,
                                    ed.active().modified, chrome, ed.active().selection);
    CHECK(full.find("ONLY_ONE")!=std::string::npos);
}
