// Tests de la lista de cambios de Git (Ctrl+K g).
//
// La vista es un modal igual al selector de buffers (multibuffer) pero con
// los archivos que git status reporta como modificados (trackeados y
// untracked) del repo del archivo activo:
//   - Solo ↑/↓ mueven la selección (clamp en los extremos); todo lo demás
//     es no-op (modal puro).
//   - Enter abre el archivo en un buffer nuevo o redirige al buffer que ya
//     lo tenga abierto (openFileInBuffer).
//   - ESC cancela la vista y vuelve al modo anterior (priorState_).
//   - Si el archivo no está bajo ningún git (NotRepository), no se entra al
//     modo y se avisa "Este archivo no esta bajo ningun git.".
//
// El servicio Git se inyecta con un fake determinista (setGitStatusService-
// ForTesting): ningún test lanza procesos `git`. La parses real de la CLI se
// prueba en tests/unit/test_git_service.cpp (gitservice_status_*).
//
// Prefijo: git_status_*

#include <memory>
#include <string>
#include <vector>

#include "test_support.h"
#include "helpers/spy_screen_renderer.h"

namespace {

// IGitService fake: respuesta de `git status` canned, sin procesos Git.
class FakeGitStatusService : public IGitService {
public:
    GitStatusInfo info;            // resultado devuelto por status()
    std::string lastQueriedPath;   // ruta consultada la última vez
    int statusCalls = 0;

    GitFileInfo inspect(const std::string&) override {
        GitFileInfo i;
        i.kind = GitKind::Unavailable;
        i.error = "fake";
        return i;
    }
    void forget(const std::string&) override {}
    GitStatusInfo status(const std::string& path) override {
        ++statusCalls;
        lastQueriedPath = path;
        return info;
    }
};

// Inyecta el fake y devuelve la referencia prestada (el Editor es el dueño).
FakeGitStatusService& injectFake(Editor& ed) {
    auto fake = std::make_unique<FakeGitStatusService>();
    FakeGitStatusService& raw = *fake;
    ed.setGitStatusServiceForTesting(std::move(fake));
    return raw;
}

// Ctrl+K g.
void openGitStatus(Editor& ed) {
    press(ed, InputEventType::Prefix);
    pressEvent(ed, insert('g'));
}

// Repo con 3 cambios: 2 trackeados modificados + 1 untracked.
GitStatusInfo threeFileStatus() {
    GitStatusInfo info;
    info.kind = GitStatusKind::Ok;
    info.root = "/repo";
    info.files = {"a.txt", "sub/b.txt", "nuevo.txt"};
    return info;
}

// Crea `name` dentro de dir (con su propio nombre como contenido, igual que
// TempDir::file), lo abre en el buffer activo y lo deja listo.
std::string openTempFile(Editor& ed, TempDir& dir, const std::string& name) {
    const std::string p = dir.file(name);
    ed.loadIntoActiveBuffer(p);
    return p;
}

} // namespace

// ---------------------------------------------------------------------------
// Precondiciones: sin archivo / sin servicio / fuera de git
// ---------------------------------------------------------------------------

TEST(git_status_requires_saved_file) {
    Editor ed;
    auto& fake = injectFake(ed);
    // Buffer inicial sin nombre: no hay ruta de la que ascender buscando repo.
    openGitStatus(ed);
    CHECK(ed.getStateForTesting() == State::Navegacion);
    CHECK(ed.statusMessage_.text.find("no esta guardado") != std::string::npos);
    CHECK_EQ(fake.statusCalls, 0); // ni siquiera se consulta
}

TEST(git_status_without_service_reports_unavailable) {
    TempDir dir;
    Editor ed;
    // Sin enableGitIntegration() ni fake inyectado: gitStatusService_ es nulo.
    const std::string p = openTempFile(ed, dir, "a.txt");
    CHECK_EQ(ed.active().filename, p);
    openGitStatus(ed);
    CHECK(ed.getStateForTesting() == State::Navegacion);
    CHECK(ed.statusMessage_.text.find("Git no disponible") != std::string::npos);
}

// Contrato de enableGitIntegration(): cada dependencia tiene su propia
// condición de inicialización. Con un inspector ya inyectado (tests de la
// inspección asíncrona), el método no debe cortar antes de crear el servicio
// de `git status` (Ctrl+K g), ni reemplazar el inspector inyectado.
TEST(git_status_enable_integration_initializes_service_with_injected_inspector) {
    TempDir dir;
    Editor ed;
    auto inspector = std::make_unique<InlineGitInspector>(makeNullGitService());
    IGitInspector* injected = inspector.get();
    ed.setGitInspectorForTesting(std::move(inspector));

    ed.enableGitIntegration();

    // El inspector inyectado se conserva y el servicio de status existe.
    CHECK(ed.gitInspector_.get() == injected);
    CHECK(ed.gitStatusService_ != nullptr);

    // El servicio quedó funcional: un archivo fuera de cualquier repo
    // devuelve NotRepository sin entrar al modo. (findGitDir asciende sin
    // .git y no lanza ningún proceso git: el caso es determinístico.)
    const std::string p = openTempFile(ed, dir, "a.txt");
    openGitStatus(ed);
    CHECK(ed.getStateForTesting() == State::Navegacion);
    CHECK(ed.statusMessage_.text == "Este archivo no esta bajo ningun git.");
    CHECK_EQ(ed.active().filename, p);
}

TEST(git_status_not_repository_shows_message) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info.kind = GitStatusKind::NotRepository;
    const std::string p = openTempFile(ed, dir, "a.txt");

    openGitStatus(ed);

    CHECK(ed.getStateForTesting() == State::Navegacion); // no entra al modo
    CHECK(ed.statusMessage_.text == "Este archivo no esta bajo ningun git.");
    CHECK(ed.statusMessage_.kind == MessageKind::Warning);
    CHECK_EQ(fake.lastQueriedPath, p); // consultó la ruta del archivo activo
}

TEST(git_status_not_repository_returns_to_prior_state) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info.kind = GitStatusKind::NotRepository;
    openTempFile(ed, dir, "a.txt");

    // Se entra al prefijo desde Interacción: ESC/cancelar debe volver ahí.
    enterInteraccion(ed);
    CHECK(ed.getStateForTesting() == State::Interaccion);
    openGitStatus(ed);
    CHECK(ed.getStateForTesting() == State::Interaccion);
}

TEST(git_status_unavailable_reports_error) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info.kind = GitStatusKind::Unavailable;
    fake.info.error = "boom";
    openTempFile(ed, dir, "a.txt");

    openGitStatus(ed);

    CHECK(ed.getStateForTesting() == State::Navegacion);
    CHECK(ed.statusMessage_.text.find("Git no disponible") != std::string::npos);
    CHECK(ed.statusMessage_.kind == MessageKind::Error);
}

TEST(git_status_clean_repo_does_not_open) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info.kind = GitStatusKind::Ok; // repo válido, cero cambios
    openTempFile(ed, dir, "a.txt");

    openGitStatus(ed);

    // Mismo criterio que buffer.selector con un solo buffer: mensaje y se
    // vuelve al modo previo (la lista vacía no tendría nada que abrir).
    CHECK(ed.getStateForTesting() == State::Navegacion);
    CHECK(ed.statusMessage_.text.find("No hay archivos modificados") != std::string::npos);
}

// ---------------------------------------------------------------------------
// Entrada al modo y navegación
// ---------------------------------------------------------------------------

TEST(git_status_opens_list_with_relative_names_and_absolute_paths) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info = threeFileStatus();
    openTempFile(ed, dir, "a.txt");

    openGitStatus(ed);

    CHECK(ed.getStateForTesting() == State::GitStatusList);
    CHECK(ed.statusMessage_.text.find("Cambios de git") != std::string::npos);
    // Nombres para mostrar: relativos a la raíz, en el orden de git status.
    CHECK_EQ(ed.gitStatusNames_.size(), size_t(3));
    CHECK_EQ(ed.gitStatusNames_[0], "a.txt");
    CHECK_EQ(ed.gitStatusNames_[1], "sub/b.txt");
    CHECK_EQ(ed.gitStatusNames_[2], "nuevo.txt");
    // Rutas para abrir: absolutas (raíz + relativa).
    CHECK_EQ(ed.gitStatusFiles_[0], "/repo/a.txt");
    CHECK_EQ(ed.gitStatusFiles_[1], "/repo/sub/b.txt");
    CHECK_EQ(ed.gitStatusFiles_[2], "/repo/nuevo.txt");
    CHECK_EQ(ed.gitStatusRoot_, "/repo");
    CHECK_EQ(ed.gitStatusIndex_, 0);
    CHECK_EQ(ed.gitStatusScroll_, 0);
}

TEST(git_status_arrows_move_and_clamp) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info = threeFileStatus();
    openTempFile(ed, dir, "a.txt");
    openGitStatus(ed);

    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.gitStatusIndex_, 1);
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.gitStatusIndex_, 2);
    // Clamp al final.
    press(ed, InputEventType::MoveDown);
    CHECK_EQ(ed.gitStatusIndex_, 2);
    press(ed, InputEventType::MoveUp);
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.gitStatusIndex_, 0);
    // Clamp al inicio.
    press(ed, InputEventType::MoveUp);
    CHECK_EQ(ed.gitStatusIndex_, 0);
}

TEST(git_status_wheel_moves_like_arrows) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info = threeFileStatus();
    openTempFile(ed, dir, "a.txt");
    openGitStatus(ed);

    // Rueda del mouse: mismo efecto que las flechas (igual que en el
    // selector de buffers).
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.gitStatusIndex_, 1);
    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.gitStatusIndex_, 0);
}

TEST(git_status_other_keys_are_noop) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info = threeFileStatus();
    openTempFile(ed, dir, "a.txt");
    openGitStatus(ed);

    // Modal puro: letras, Ctrl+K, Backspace, etc. no hacen nada ni filtran.
    pressEvent(ed, insert('i'));
    pressEvent(ed, insert('x'));
    press(ed, InputEventType::Prefix);
    press(ed, InputEventType::Backspace);
    press(ed, InputEventType::Delete);
    press(ed, InputEventType::PageDown);
    CHECK(ed.getStateForTesting() == State::GitStatusList);
    CHECK_EQ(ed.gitStatusIndex_, 0);
    // El documento del buffer activo no se tocó.
    CHECK_EQ(ed.active().document.lineAt(0), "a.txt");
}

// ---------------------------------------------------------------------------
// Enter: abrir / redirigir
// ---------------------------------------------------------------------------

TEST(git_status_enter_opens_file_in_new_buffer) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    openTempFile(ed, dir, "a.txt");
    // La lista reporta un archivo real del TempDir (root + relativa).
    const std::string target = dir.file("nuevo.txt");
    fake.info.kind = GitStatusKind::Ok;
    fake.info.root = dir.path;
    fake.info.files = {"nuevo.txt"};
    openGitStatus(ed);

    const int before = ed.buffers.count();
    press(ed, InputEventType::InsertNewline);

    // Buffer nuevo con el archivo abierto y vuelta al modo de edición.
    CHECK_EQ(ed.buffers.count(), before + 1);
    CHECK_EQ(ed.active().filename, target);
    CHECK(ed.getStateForTesting() == State::Navegacion);
}

TEST(git_status_enter_redirects_to_already_open_buffer) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    // Buffer 0 = a.txt (desde el que se consulta git status);
    // buffer 1 = b.txt (ya abierto; la lista lo reporta también).
    const std::string pA = dir.file("a.txt");
    ed.loadIntoActiveBuffer(pA);
    newBuffer(ed);
    const std::string pB = dir.file("b.txt");
    ed.loadIntoActiveBuffer(pB);
    ed.activateBuffer(0); // activo: a.txt
    CHECK_EQ(ed.active().filename, pA);

    fake.info.kind = GitStatusKind::Ok;
    fake.info.root = dir.path;
    fake.info.files = {"b.txt"};
    openGitStatus(ed);
    CHECK(ed.getStateForTesting() == State::GitStatusList);

    const int before = ed.buffers.count();
    press(ed, InputEventType::InsertNewline);

    // Redirige al buffer que ya tenía b.txt: no se duplica.
    CHECK_EQ(ed.buffers.count(), before);
    CHECK_EQ(ed.active().filename, pB);
    CHECK(ed.getStateForTesting() == State::Navegacion);
}

TEST(git_status_enter_on_deleted_file_does_not_create_buffer) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    openTempFile(ed, dir, "a.txt");
    // Ruta inexistente: git status la lista como eliminada (" D"). El fake
    // la reporta como un archivo más de la lista.
    const std::string deleted = dir.path + "/borrado.txt";
    fake.info.kind = GitStatusKind::Ok;
    fake.info.root = dir.path;
    fake.info.files = {"borrado.txt"};
    openGitStatus(ed);
    CHECK(ed.getStateForTesting() == State::GitStatusList);

    const int before = ed.buffers.count();
    press(ed, InputEventType::InsertNewline);

    // No se crea un buffer para la ruta inexistente (openFileInBuffer la
    // trataría como "archivo nuevo"): se avisa y se sigue en la lista.
    CHECK_EQ(ed.buffers.count(), before);
    CHECK(ed.getStateForTesting() == State::GitStatusList);
    CHECK(ed.statusMessage_.text.find("ya no existe") != std::string::npos);
    CHECK(ed.statusMessage_.kind == MessageKind::Warning);
    // El buffer activo sigue siendo el original.
    CHECK_EQ(ed.active().filename, dir.path + "/a.txt");

    // La lista sigue usable: Esc cancela y vuelve al modo previo.
    press(ed, InputEventType::Escape);
    CHECK(ed.getStateForTesting() == State::Navegacion);
}

TEST(git_status_enter_on_deleted_file_in_middle_of_list) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    openTempFile(ed, dir, "a.txt");
    // Lista mixta: existente, eliminado (ruta inexistente), existente.
    const std::string target = dir.file("vivo.txt");
    fake.info.kind = GitStatusKind::Ok;
    fake.info.root = dir.path;
    fake.info.files = {"borrado.txt", "vivo.txt"};
    openGitStatus(ed);

    // Enter sobre el eliminado: aviso, sin buffer nuevo, sigue en la lista.
    const int before = ed.buffers.count();
    press(ed, InputEventType::InsertNewline);
    CHECK_EQ(ed.buffers.count(), before);
    CHECK(ed.getStateForTesting() == State::GitStatusList);

    // Bajar al existente y Enter: sí abre (la selección no se perdió).
    press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::InsertNewline);
    CHECK_EQ(ed.buffers.count(), before + 1);
    CHECK_EQ(ed.active().filename, target);
    CHECK(ed.getStateForTesting() == State::Navegacion);
}

// ---------------------------------------------------------------------------
// ESC: cancelar y volver
// ---------------------------------------------------------------------------

TEST(git_status_escape_returns_to_prior_state) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info = threeFileStatus();
    openTempFile(ed, dir, "a.txt");
    openGitStatus(ed);

    press(ed, InputEventType::Escape);

    CHECK(ed.getStateForTesting() == State::Navegacion);
    CHECK(ed.statusMessage_.text.empty());
}

TEST(git_status_escape_from_interaccion_returns_there) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info = threeFileStatus();
    openTempFile(ed, dir, "a.txt");
    enterInteraccion(ed);
    openGitStatus(ed);
    CHECK(ed.getStateForTesting() == State::GitStatusList);

    press(ed, InputEventType::Escape);

    CHECK(ed.getStateForTesting() == State::Interaccion);
}

// ---------------------------------------------------------------------------
// Freshness: la lista se reconstruye en cada entrada al modo
// ---------------------------------------------------------------------------

TEST(git_status_requeries_on_each_open) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info = threeFileStatus();
    openTempFile(ed, dir, "a.txt");

    openGitStatus(ed);
    CHECK_EQ(ed.gitStatusFiles_.size(), size_t(3));
    press(ed, InputEventType::Escape);

    // Entre medias el repo cambió (otro archivo modificado).
    fake.info.files.push_back("extra.txt");
    openGitStatus(ed);
    CHECK_EQ(ed.gitStatusFiles_.size(), size_t(4));
    CHECK_EQ(ed.gitStatusNames_[3], "extra.txt");
    CHECK_EQ(fake.statusCalls, 2);
}

// ---------------------------------------------------------------------------
// Scrollbar: la fuente del scroll es la lista (igual que BufferSelector)
// ---------------------------------------------------------------------------

TEST(git_status_scroll_info_uses_list_scroll) {
    TempDir dir;
    Editor ed;
    auto& fake = injectFake(ed);
    fake.info = threeFileStatus();
    openTempFile(ed, dir, "a.txt");
    openGitStatus(ed);

    ed.gitStatusScroll_ = 1;
    const Editor::ScrollInfo si = ed.scrollInfoForCurrentState();
    CHECK_EQ(si.top, 1);
    CHECK_EQ(si.total, 3);
    CHECK(ed.isScrollableListState(ed.getStateForTesting()));

    // setViewportTop (drag del scrollbar) mueve gitStatusScroll_.
    ed.setViewportTop(0);
    CHECK_EQ(ed.gitStatusScroll_, 0);
}

// ---------------------------------------------------------------------------
// Render: la vista se pinta como lista (spy) con chrome propio
// ---------------------------------------------------------------------------

TEST(git_status_renders_list_through_renderer) {
    TempDir dir;
    Editor ed;
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& spy = *spyOwner;
    ed.setRenderer(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);

    auto& fake = injectFake(ed);
    fake.info = threeFileStatus();
    openTempFile(ed, dir, "a.txt");

    const int base = spy.renderGitStatusListCount;
    openGitStatus(ed);
    ed.renderFrame();

    CHECK_EQ(spy.renderGitStatusListCount, base + 1);
    CHECK_EQ(spy.renderBufferListCount, 0); // no es la lista de buffers
    CHECK(spy.lastGitStatusNames == ed.gitStatusNames_);
    CHECK_EQ(spy.lastGitStatusRoot, "/repo");
    CHECK_EQ(spy.lastGitStatusListSelected, ed.gitStatusIndex_);
    // La ayuda de entrada viaja en el MessageBar de la vista (sin MessageBar
    // el aviso de "archivo eliminado" sería invisible dentro del modo).
    CHECK(spy.lastChrome.message.text.find("Cambios de git") != std::string::npos);
}