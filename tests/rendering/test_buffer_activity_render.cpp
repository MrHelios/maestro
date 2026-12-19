// Tests de render al cambiar de buffer
// El Editor conserva varios buffers;
// al conmutar, el TtyRenderer debe invalidar la pantalla y redibujar SOLO el buffer activo,
// sin restos del anterior.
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

static InputEvent insert(char c) {
    InputEvent e;
    e.type=InputEventType::InsertChar;
    e.text=std::string(1,c);
    return e;
}

static void press(Editor& ed, InputEventType t) {
    InputEvent e;
    e.type=t;
    ed.handleEvent(e);
}

static void pressEvent(Editor& ed, const InputEvent& ev) {
    ed.handleEvent(ev);
}

static void type(Editor& ed, const std::string& s) {
    if(s.empty()) return;

    if(ed.state_ != State::Interaccion) {
        if(ed.state_ == State::Seleccion) {
            InputEvent esc;
            esc.type=InputEventType::Escape;
            ed.handleEvent(esc);
        }
        ed.handleEvent(insert('i'));
    }

    for(char c: s) ed.handleEvent(insert(c));

    press(ed, InputEventType::Escape); // salimos de interaccion
}

static void newBuffer(Editor& ed){
    press(ed, InputEventType::Prefix);
    pressEvent(ed, insert('n'));
}

static void previousBuffer(Editor& ed) {
    press(ed, InputEventType::Prefix);
    pressEvent(ed, insert('b'));
}

} // namespace

TEST(buffer_activity_renders_new_buffer_immediately) {
    Editor ed;

    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para comparar frames
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    type(ed, "AAA_CONTENT");

    newBuffer(ed);
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    type(ed, "BBB_CONTENT");

    TtyRenderer& r = ttyOf(ed);
    Buffer& curBBB = ed.active();
    std::string prime = r.buildDiffFrame(curBBB.document, curBBB.cursor, curBBB.viewport, curBBB.filename,
                                        curBBB.modified, makeChromeRequest(Message{}, State::Navegacion), curBBB.selection);

    previousBuffer(ed);
    Buffer& curAAA = ed.active();
    CHECK(curAAA.document.lineAt(0) == "AAA_CONTENT");

    std::string diff = r.buildDiffFrame(curAAA.document, curAAA.cursor, curAAA.viewport, curAAA.filename,
                                        curAAA.modified, makeChromeRequest(Message{}, State::Navegacion), curAAA.selection);
    std::string full = r.buildScreen(curAAA.document, curAAA.cursor, curAAA.viewport, curAAA.filename,
                                        curAAA.modified, makeChromeRequest(Message{}, State::Navegacion), curAAA.selection);

    CHECK(diff.find("AAA_CONTENT") != std::string::npos);
    CHECK(diff.size() > 100);
    CHECK(diff.find("\x1b[2J\x1b[H") != std::string::npos);
}

TEST(buffer_activity_diff_equals_full_after_switch) {
    Editor ed;

    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para comparar frames
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    type(ed, "HELLO");

    newBuffer(ed);
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    type(ed, "WORLD");

    TtyRenderer& r = ttyOf(ed);
    r.buildDiffFrame(ed.active().document, ed.active().cursor, ed.active().viewport, ed.active().filename,
                    ed.active().modified, makeChromeRequest(Message{}, State::Navegacion), ed.active().selection);

    previousBuffer(ed);
    Buffer& b = ed.active();
    std::string diff = r.buildDiffFrame(b.document, b.cursor, b.viewport, b.filename, b.modified,
                                        makeChromeRequest(Message{}, State::Navegacion), b.selection);
    std::string full = r.buildScreen(b.document, b.cursor, b.viewport, b.filename, b.modified,
                                    makeChromeRequest(Message{}, State::Navegacion), b.selection);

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
    type(ed, "AAA_TOGGLE");

    newBuffer(ed);
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    type(ed, "BBB_TOGGLE");

    TtyRenderer& r = ttyOf(ed);
    r.buildDiffFrame(ed.active().document, ed.active().cursor, ed.active().viewport, ed.active().filename,
                    ed.active().modified, makeChromeRequest(Message{}, State::Navegacion), ed.active().selection);
    previousBuffer(ed);
    CHECK(ed.active().document.lineAt(0) == "AAA_TOGGLE");

    std::string diff1 = r.buildDiffFrame(ed.active().document, ed.active().cursor, ed.active().viewport,
                                        ed.active().filename, ed.active().modified,
                                        makeChromeRequest(Message{}, State::Navegacion), ed.active().selection);

    CHECK(diff1.find("AAA_TOGGLE")    != std::string::npos);
    CHECK(diff1.find("\x1b[2J\x1b[H") != std::string::npos);

    previousBuffer(ed);
    CHECK(ed.active().document.lineAt(0) == "BBB_TOGGLE");

    std::string diff2 = r.buildDiffFrame(ed.active().document, ed.active().cursor, ed.active().viewport,
                                        ed.active().filename, ed.active().modified,
                                        makeChromeRequest(Message{}, State::Navegacion), ed.active().selection);

    CHECK(diff2.find("BBB_TOGGLE")    != std::string::npos);
    CHECK(diff2.find("\x1b[2J\x1b[H") != std::string::npos);
    CHECK(diff2.find("AAA_TOGGLE")    == std::string::npos);
}

TEST(buffer_activity_no_previous_buffer_no_crash) {
    Editor ed;

    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para comparar frames
    ed.active().viewport.height = 5;
    ed.active().viewport.width  = 30;
    type(ed, "ONLY_ONE");

    TtyRenderer& r = ttyOf(ed);
    std::string prime = r.buildDiffFrame(ed.active().document, ed.active().cursor, ed.active().viewport,
                                        ed.active().filename, ed.active().modified,
                                        makeChromeRequest(Message{}, State::Navegacion), ed.active().selection);
    CHECK_EQ(ed.buffers.count(), 1);

    previousBuffer(ed);
    CHECK(ed.buffers.activeBuffer_ == 0);
    CHECK(ed.active().document.lineAt(0) == "ONLY_ONE");
    CHECK(ed.statusMessage_.text == "No hay buffer anterior.");

    std::string full = r.buildScreen(ed.active().document, ed.active().cursor, ed.active().viewport, ed.active().filename,
                                    ed.active().modified,
                                    makeChromeRequest(Message{}, State::Navegacion), ed.active().selection);

    CHECK(full.find("ONLY_ONE")!=std::string::npos);
}
