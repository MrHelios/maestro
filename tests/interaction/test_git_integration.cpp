// Integración Editor + inspector Git (sin Async/CLI: Inline + servicio fake).
// Prefijo de tests: gitint_
//
// Cubre el contrato de estado por buffer: tracked limpio/modificado,
// untracked, archivo nuevo en índice, HEAD sin índice, error temporal,
// cambio de ruta, debounce, polling externo, cambio de rama, cierre y la
// apertura desde el explorador (que debe solicitar inspección por sí sola).

#include <chrono>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "test_support.h"
#include "test_tempfile.h"
#include "helpers/FakeClipboard.h"
#include "helpers/spy_screen_renderer.h"

#include "app/GitInspector.h"
#include "filesystem/GitService.h"
#include "filesystem/NullFileWatcher.h"
#include "rendering/Sink.h"

namespace {

using Clock = std::chrono::steady_clock;

class GitNullSink : public Sink {
public:
    bool writeStdout(const std::string&) override { return true; }
};

class FakeGitService : public IGitService {
public:
    std::unordered_map<std::string, GitFileInfo> byPath;
    GitFileInfo fallback; // Unavailable por defecto

    GitFileInfo inspect(const std::string& path) override {
        auto it = byPath.find(path);
        if (it != byPath.end()) return it->second;
        return fallback;
    }
    void forget(const std::string& path) override { byPath.erase(path); }
    // Este fake no modela `git status` (la lista de cambios no se prueba acá).
    GitStatusInfo status(const std::string&) override {
        GitStatusInfo info;
        info.kind = GitStatusKind::Unavailable;
        info.error = "fake";
        return info;
    }
};

// Inspector con resultados diferidos: registra cada solicitud
// (capturando el GitFileInfo del momento) y sólo los entrega cuando el test llama a complete(i)
// Permite simular resultados viejos que llegan tarde, incluso fuera de orden, sin hilos ni esperas.
class DeferredGitInspector : public IGitInspector {
public:
    explicit DeferredGitInspector(std::unique_ptr<IGitService> service):service_(std::move(service)) {}

    void request(int token, std::string path, uint64_t generation) override {
        Pending p;
        p.token = token;
        p.path = std::move(path);
        p.generation = generation;
        p.info = service_->inspect(p.path);
        pending_.push_back(std::move(p));
    }

    void forget(std::string path) override { service_->forget(path); }

    std::vector<GitInspectResult> takeCompleted() override {
        std::vector<GitInspectResult> out;
        out.swap(completed_);
        return out;
    }

    bool busy() const override { return false; }
    bool hasCompletedResults() const override { return !completed_.empty(); }

    size_t pendingCount() const { return pending_.size(); }

    void complete(size_t index) {
        const Pending& p = pending_.at(index);
        GitInspectResult r;
        r.token = p.token;
        r.path = p.path;
        r.generation = p.generation;
        r.info = p.info;
        completed_.push_back(std::move(r));
    }

private:
    struct Pending {
        int token = 0;
        std::string path;
        uint64_t generation = 0;
        GitFileInfo info;
    };

    std::unique_ptr<IGitService> service_;
    std::vector<Pending> pending_;
    std::vector<GitInspectResult> completed_;
};

std::shared_ptr<const std::vector<std::string>> linesOf(
    std::vector<std::string> lines) {
    return std::make_shared<const std::vector<std::string>>(std::move(lines));
}

GitFileInfo tracked(const std::string& branch,
                    std::vector<std::string> head,
                    bool inIndex = true, bool hasHeadBlob = true,
                    const std::string& oid = "oid-1") {
    GitFileInfo info;
    info.kind = GitKind::Tracked;
    info.root = "/repo";
    info.branch = branch;
    info.headOid = oid;
    info.hasHeadCommit = true;
    info.inIndex = inIndex;
    info.hasHeadBlob = hasHeadBlob;
    info.marksSupported = true;
    info.headLines = linesOf(std::move(head));
    return info;
}

GitFileInfo untracked(bool marksSupported = true, bool ignored = false) {
    GitFileInfo info;
    info.kind = GitKind::Untracked;
    info.root = "/repo";
    info.branch = "main";
    info.marksSupported = marksSupported;
    info.ignored = ignored;
    return info;
}

GitFileInfo unavailable() {
    GitFileInfo info;
    info.kind = GitKind::Unavailable;
    info.error = "git timeout";
    return info;
}

struct Fixture {
    TempDir dir;
    FakeGitService* fake = nullptr;
    Editor ed{std::make_unique<FakeClipboard>(),
              std::make_unique<NullFileWatcher>()};
    SpyScreenRenderer* spy = nullptr;
    GitNullSink sink;

    Fixture() {
        auto svc = std::make_unique<FakeGitService>();
        fake = svc.get();
        ed.setGitInspectorForTesting(
            std::make_unique<InlineGitInspector>(std::move(svc)));
        // Crea el spy con make_unique, lo transfiere al Editor y devuelve una referencia prestada (borrow)
        // el Editor es el dueño, el test solo observa.
        // No volver a llamar a setRenderer mientras se use la referencia (quedaría colgante).
        auto spyOwner = std::make_unique<SpyScreenRenderer>();
        SpyScreenRenderer& spyRef = *spyOwner;
        ed.setRenderer(std::move(spyOwner));
        spy = &spyRef;
        ed.setSink(sink);
    }

    std::string write(const std::string& name, const std::string& content) {
        const std::string p = dir.path + "/" + name;
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
        return p;
    }

    void settle(Clock::time_point now) {
        ed.tick(now);
        ed.renderFrame();
    }

    Editor::GitBufferState& state(int id) { return ed.gitStates_[id]; }
};

} // namespace

TEST(gitint_tracked_clean_shows_branch_with_reserved_blank_marker_column) {
    Fixture f;
    const std::string p = f.write("clean.txt", "one\ntwo\nthree\n");
    f.fake->byPath[p] = tracked("main", {"one", "two", "three"});

    CHECK(f.ed.loadIntoActiveBuffer(p));
    f.settle(Clock::now());

    CHECK(f.spy->lastChrome.branch == "main");
    CHECK(!f.spy->lastHadGitMarks);
    const auto& st = f.state(f.ed.active().id);
    CHECK(st.tracked);
    CHECK(!st.hasChanges);
    CHECK_EQ(f.ed.activeGitMarkerCols(), 1);
    CHECK_EQ(f.ed.activeGutterMetrics(80).total, 8);
}

TEST(gitint_marker_column_stays_reserved_when_switching_buffers) {
    Fixture f;
    const std::string clean = f.write("stable-clean.txt", "one\ntwo\n");
    const std::string dirty = f.write("stable-dirty.txt", "one\nTWO\n");
    f.fake->byPath[clean] = tracked("main", {"one", "two"});
    f.fake->byPath[dirty] = tracked("main", {"one", "two"});

    f.ed.openFileInBuffer(clean);
    f.settle(Clock::now());
    const GutterMetrics cleanMetrics = f.ed.activeGutterMetrics(80);
    CHECK(!f.spy->lastHadGitMarks);

    f.ed.openFileInBuffer(dirty);
    f.settle(Clock::now());
    const GutterMetrics dirtyMetrics = f.ed.activeGutterMetrics(80);
    CHECK(f.spy->lastHadGitMarks);

    f.ed.openFileInBuffer(clean);
    f.settle(Clock::now());
    const GutterMetrics cleanAgainMetrics = f.ed.activeGutterMetrics(80);
    CHECK(!f.spy->lastHadGitMarks);

    CHECK_EQ(cleanMetrics.markerField, 1);
    CHECK_EQ(cleanMetrics.total, 8);
    CHECK_EQ(dirtyMetrics.markerField, cleanMetrics.markerField);
    CHECK_EQ(dirtyMetrics.total, cleanMetrics.total);
    CHECK_EQ(cleanAgainMetrics.markerField, cleanMetrics.markerField);
    CHECK_EQ(cleanAgainMetrics.total, cleanMetrics.total);
}

TEST(gitint_tracked_modified_shows_branch_and_marks) {
    Fixture f;
    const std::string p = f.write("mod.txt", "one\nTWO\nthree\nfour\n");
    f.fake->byPath[p] = tracked("main", {"one", "two", "three"});
    CHECK(f.ed.loadIntoActiveBuffer(p));

    f.settle(Clock::now());
    CHECK(f.spy->lastChrome.branch == "main");
    CHECK(f.spy->lastHadGitMarks);

    const auto& st = f.state(f.ed.active().id);
    CHECK(st.tracked && st.hasChanges);
    CHECK_EQ(static_cast<int>(st.marks.lines.size()), 4);
    CHECK(st.marks.lines[0] == GitLineMark::None);
    CHECK(st.marks.lines[1] == GitLineMark::Modified);
    CHECK(st.marks.lines[3] == GitLineMark::Added);
}

// El blob de HEAD existe (`hasHeadBlob`) pero el servicio no pudo leerlo
// (`headLines` nulo). Eso NO significa "archivo nuevo": no se debe pintar
// todo como agregado. La rama se conserva y las marcas quedan vacías.
TEST(gitint_tracked_unreadable_blob_does_not_mark_added) {
    Fixture f;
    const std::string p = f.write("unreadable.txt", "one\ntwo\n");
    GitFileInfo info;
    info.kind = GitKind::Tracked;
    info.root = "/repo";
    info.branch = "main";
    info.headOid = "oid-1";
    info.hasHeadCommit = true;
    info.inIndex = true;
    info.hasHeadBlob = true;
    info.marksSupported = true;
    // headLines queda nulo: fallo al leer el blob.
    f.fake->byPath[p] = info;
    CHECK(f.ed.loadIntoActiveBuffer(p));

    f.settle(Clock::now());
    CHECK(f.spy->lastChrome.branch == "main");
    CHECK(!f.spy->lastHadGitMarks);

    const auto& st = f.state(f.ed.active().id);
    CHECK(st.tracked);
    CHECK(st.hasHeadBlob);
    CHECK(!st.hasChanges);
    CHECK(st.marks.lines.empty());
    CHECK_EQ(f.ed.activeGitMarkerCols(), 1);
}

// El presupuesto de bytes se aplica antes de copiar las líneas del documento:
// una línea enorme no puede colarse por maxLines/maxCells ni convertirse en un
// archivo nuevo completamente verde por desbordar memoria.
TEST(gitint_oversized_document_never_generates_marks) {
    Fixture f;
    Document doc;
    doc.restore({std::string(2 * 1024 * 1024, 'x')}); // + separador > 2 MiB
    Editor::GitBufferState trackedState;
    trackedState.tracked = true;
    trackedState.hasHeadBlob = true;
    trackedState.marksSupported = true;
    trackedState.headLines = linesOf({"baseline"});
    f.ed.recomputeGitMarks(trackedState, doc);
    CHECK(!trackedState.hasChanges);
    CHECK(!trackedState.marks.markersVisible());

    Editor::GitBufferState newFileState;
    newFileState.tracked = false;
    newFileState.marksSupported = true;
    f.ed.recomputeGitMarks(newFileState, doc);
    CHECK(!newFileState.hasChanges);
    CHECK(!newFileState.marks.markersVisible());
}

TEST(gitint_untracked_new_file_marked_green) {
    Fixture f;
    const std::string p = f.write("u.txt", "hola\nmundo\n");
    f.fake->byPath[p] = untracked();
    CHECK(f.ed.loadIntoActiveBuffer(p));

    f.settle(Clock::now());
    // Archivo nuevo guardado pero todavía no trackeado: se muestra la rama y
    // todas las líneas en verde (Added) para que el usuario sepa que existe
    // y que no está en Git.
    CHECK(f.spy->lastChrome.branch == "main");
    CHECK(f.spy->lastHadGitMarks);

    const auto& st = f.state(f.ed.active().id);
    CHECK(!st.tracked);  // honesto: no está ni en el índice ni en HEAD
    CHECK(st.hasChanges);
    CHECK(st.marks.markersVisible());
    CHECK_EQ(static_cast<int>(st.marks.lines.size()), 2);
    CHECK(st.marks.lines[0] == GitLineMark::Added);
    CHECK(st.marks.lines[1] == GitLineMark::Added);
    // La geometría del Editor debe reservar la columna igual que el render;
    // de lo contrario el cursor/clicks quedan corridos una celda.
    CHECK_EQ(f.ed.activeGitMarkerCols(), 1);
}

TEST(gitint_untracked_ignored_not_marked) {
    Fixture f;
    const std::string p = f.write("build.log", "x\n");
    f.fake->byPath[p] = untracked(/*marksSupported=*/true, /*ignored=*/true);
    CHECK(f.ed.loadIntoActiveBuffer(p));

    f.settle(Clock::now());
    CHECK(f.spy->lastChrome.branch.empty());
    CHECK(!f.spy->lastHadGitMarks);

    const auto& st = f.state(f.ed.active().id);
    CHECK(!st.tracked);
    CHECK(!st.hasChanges);
    CHECK(!st.marks.markersVisible());
    CHECK_EQ(f.ed.activeGitMarkerCols(), 1);
}

TEST(gitint_ignored_untracked_becomes_tracked_shows_branch) {
    Fixture f;
    const std::string p = f.write("build.log", "x\n");
    f.fake->byPath[p] = untracked(/*marksSupported=*/true, /*ignored=*/true);
    CHECK(f.ed.loadIntoActiveBuffer(p));

    const auto t0 = Clock::now();
    f.settle(t0);
    CHECK(f.state(f.ed.active().id).ignored);
    CHECK(f.spy->lastChrome.branch.empty());

    // git add -f: el próximo resultado ya es Tracked y debe limpiar `ignored`;
    // de lo contrario la rama seguiría oculta aunque el archivo esté en Git.
    f.fake->byPath[p] = tracked("main", {"x"});
    f.settle(t0 + std::chrono::milliseconds(3001));
    f.settle(t0 + std::chrono::milliseconds(3002));

    const auto& st = f.state(f.ed.active().id);
    CHECK(st.tracked);
    CHECK(!st.ignored);
    CHECK(!st.hasChanges);
    CHECK(f.spy->lastChrome.branch == "main");
}

// `ignored` es estado render-visible por sí mismo: aunque tracked, rama, OID y
// marcas sean idénticos, su cambio debe invalidar el render (y el epoch).
TEST(gitint_ignored_change_invalidates_render_without_other_changes) {
    Fixture f;
    const std::string p = f.write("clean-ignored.txt", "x\n");
    f.fake->byPath[p] = tracked("main", {"x"});
    CHECK(f.ed.loadIntoActiveBuffer(p));

    f.settle(Clock::now());
    const int id = f.ed.active().id;
    GitInspectResult result;
    result.token = id;
    result.path = p;
    result.generation = f.state(id).requestedGeneration;
    result.info = tracked("main", {"x"});
    result.info.ignored = true;
    int invalidations = f.spy->invalidateCount;
    CHECK(f.ed.applyGitResult(result));
    CHECK(f.state(id).ignored);
    CHECK_EQ(f.spy->invalidateCount, invalidations + 1);

    result.info.ignored = false;
    invalidations = f.spy->invalidateCount;
    CHECK(f.ed.applyGitResult(result));
    CHECK(!f.state(id).ignored);
    CHECK_EQ(f.spy->invalidateCount, invalidations + 1);
}

TEST(gitint_new_in_index_all_lines_added) {
    Fixture f;
    const std::string p = f.write("new.txt", "uno\ndos\n");
    GitFileInfo info = tracked("main", {}, /*inIndex=*/true, /*hasHeadBlob=*/false);
    info.headLines = std::make_shared<const std::vector<std::string>>();
    f.fake->byPath[p] = info;
    CHECK(f.ed.loadIntoActiveBuffer(p));

    f.settle(Clock::now());
    const auto& st = f.state(f.ed.active().id);
    CHECK(st.tracked);
    CHECK(st.hasChanges);
    CHECK_EQ(static_cast<int>(st.marks.lines.size()), 2);
    CHECK(st.marks.lines[0] == GitLineMark::Added);
    CHECK(st.marks.lines[1] == GitLineMark::Added);
}

TEST(gitint_head_blob_without_index_still_tracked) {
    Fixture f;
    const std::string p = f.write("head.txt", "a\nb\n");
    f.fake->byPath[p] = tracked("main", {"a", "b"}, /*inIndex=*/false, /*hasHeadBlob=*/true);
    CHECK(f.ed.loadIntoActiveBuffer(p));

    f.settle(Clock::now());
    const auto& st = f.state(f.ed.active().id);
    CHECK(st.tracked);
    CHECK(st.hasHeadBlob);
    CHECK(!st.inIndex);
}

TEST(gitint_unavailable_preserves_last_valid_state_for_same_path) {
    Fixture f;
    const std::string p = f.write("t.txt", "one\nTWO\n");
    f.fake->byPath[p] = tracked("main", {"one", "two"});
    CHECK(f.ed.loadIntoActiveBuffer(p));

    const auto t0 = Clock::now();
    f.settle(t0);
    CHECK(f.state(f.ed.active().id).hasChanges);

    // Error temporal en la misma ruta: no se debe borrar rama ni marcas.
    f.fake->byPath[p] = unavailable();
    f.settle(t0 + std::chrono::milliseconds(3001));
    f.settle(t0 + std::chrono::milliseconds(3002));
    CHECK(f.spy->lastChrome.branch == "main");
    CHECK(f.spy->lastHadGitMarks);

    const auto& st = f.state(f.ed.active().id);
    CHECK(st.tracked);
    CHECK(st.hasChanges);
}

TEST(gitint_path_change_with_unavailable_drops_previous_marks) {
    Fixture f;
    const std::string pa = f.write("a.txt", "one\nTWO\n");
    const std::string pb = f.write("b.txt", "x\ny\n");
    f.fake->byPath[pa] = tracked("main", {"one", "two"});
    // pb queda con el fallback Unavailable.
    CHECK(f.ed.loadIntoActiveBuffer(pa));

    const auto t0 = Clock::now();
    f.settle(t0);
    CHECK(f.spy->lastHadGitMarks);

    f.ed.openFileInBuffer(pb);
    f.settle(t0 + std::chrono::milliseconds(10));
    CHECK(f.spy->lastChrome.branch.empty());
    CHECK(!f.spy->lastHadGitMarks);

    const auto& st = f.state(f.ed.active().id);
    CHECK(!st.tracked);
    CHECK(!st.hasChanges);
}

// Defensa incluso si filename cambió antes de pedir la nueva inspección:
// ni el renderer ni la geometría pueden consumir el estado de la ruta anterior,
// y el debounce no debe diffear el documento nuevo contra su baseline viejo.
TEST(gitint_path_mismatch_hides_state_and_skips_debounce_recompute) {
    Fixture f;
    const std::string p = f.write("old-path.txt", "one\nTWO\n");
    f.fake->byPath[p] = tracked("main", {"one", "two"});
    CHECK(f.ed.loadIntoActiveBuffer(p));

    f.settle(Clock::now());
    const int id = f.ed.active().id;
    CHECK(f.state(id).hasChanges);

    const std::vector<GitLineMark> oldMarks = f.state(id).marks.lines;
    // Simula el punto intermedio de un cambio de ruta antes de requestInspection.
    f.ed.active().filename = f.dir.path + "/new-path.txt";
    f.ed.renderFrame();
    CHECK(f.spy->lastChrome.branch.empty());
    CHECK(!f.spy->lastHadGitMarks);
    CHECK_EQ(f.ed.activeGitMarkerCols(), 1);

    f.ed.active().document.insertText(0, 0, "X");
    const auto t0 = Clock::now();
    f.ed.tick(t0);
    f.ed.tick(t0 + std::chrono::milliseconds(1000));
    // Sin el guard, esta edición se diffearía contra {"one", "two"}.
    CHECK(f.state(id).marks.lines == oldMarks);
    CHECK(f.state(id).inspectedPath == p);
}

// SaveAs/Rename/reapertura: requestInspection invalida inmediatamente el estado de la ruta vieja. 
// La nueva ruta queda sin rama ni marcas hasta que el worker entrega su propio resultado; 
// no se muestra nada heredado entretanto.
TEST(gitint_path_change_request_clears_state_until_async_result) {
    auto svc = std::make_unique<FakeGitService>();
    FakeGitService* fake = svc.get();
    Fixture f;
    auto deferred = std::make_unique<DeferredGitInspector>(std::move(svc));
    DeferredGitInspector* insp = deferred.get();
    f.ed.setGitInspectorForTesting(std::move(deferred));
    const std::string pa = f.write("before.txt", "one\nTWO\n");
    fake->byPath[pa] = tracked("main", {"one", "two"});
    CHECK(f.ed.loadIntoActiveBuffer(pa));

    insp->complete(0);
    CHECK(f.ed.drainGitResults());

    f.ed.renderFrame();
    const int id = f.ed.active().id;
    CHECK(f.spy->lastHadGitMarks);
    CHECK(f.spy->lastChrome.branch == "main");

    const std::string pb = f.write("after.txt", "new\nfile\n");
    fake->byPath[pb] = untracked();
    const auto t0 = Clock::now();
    CHECK(f.ed.loadIntoActiveBuffer(pb));
    CHECK_EQ(insp->pendingCount(), static_cast<size_t>(2));

    const auto& pending = f.state(id);
    CHECK(pending.inspectedPath.empty());
    CHECK(pending.branch.empty());
    CHECK(pending.headLines == nullptr);
    CHECK(!pending.marks.markersVisible());

    f.ed.renderFrame();
    CHECK(f.spy->lastChrome.branch.empty());
    CHECK(!f.spy->lastHadGitMarks);
    CHECK_EQ(f.ed.activeGitMarkerCols(), 1);

    // Ni siquiera un debounce vencido puede resucitar el baseline anterior.
    f.ed.active().document.insertText(0, 0, "X");
    f.ed.tick(t0);
    f.ed.tick(t0 + std::chrono::milliseconds(1000));
    CHECK(f.state(id).headLines == nullptr);
    CHECK(!f.state(id).marks.markersVisible());

    insp->complete(1);
    CHECK(f.ed.drainGitResults());

    f.ed.renderFrame();
    CHECK(f.state(id).inspectedPath == pb);
    CHECK(f.state(id).marks.markersVisible());
    CHECK(f.spy->lastChrome.branch == "main");
    CHECK(f.spy->lastHadGitMarks);
}

TEST(gitint_external_commit_clears_marks_on_next_poll) {
    Fixture f;
    const std::string p = f.write("c.txt", "one\nTWO\n");
    f.fake->byPath[p] = tracked("main", {"one", "two"});
    CHECK(f.ed.loadIntoActiveBuffer(p));

    const auto t0 = Clock::now();
    f.settle(t0);
    CHECK(f.spy->lastHadGitMarks);

    // Baseline externo = contenido actual (commit externo).
    f.fake->byPath[p] = tracked("main", {"one", "TWO"});
    f.settle(t0 + std::chrono::milliseconds(3001)); // solicita
    f.settle(t0 + std::chrono::milliseconds(3002)); // aplica
    CHECK(!f.spy->lastHadGitMarks);
    CHECK(f.spy->lastChrome.branch == "main");
    CHECK(!f.state(f.ed.active().id).hasChanges);
}

TEST(gitint_focus_refresh_applies_external_commit_without_waiting_for_poll) {
    Fixture f;
    const std::string p = f.write("focus-commit.txt", "one\nTWO\n");
    f.fake->byPath[p] = tracked("main", {"one", "two"}, true, true, "oid-before");
    CHECK(f.ed.loadIntoActiveBuffer(p));

    const auto t0 = Clock::now();
    f.settle(t0);
    const int id = f.ed.active().id;
    CHECK(f.state(id).hasChanges);
    const uint64_t previousGeneration = f.state(id).requestedGeneration;

    // Commit externo: el documento no cambia y el watcher no recibe ningún
    // evento. Recuperar el foco debe pedir el nuevo HEAD de inmediato, sin
    // adelantar manualmente el reloj hasta el próximo polling.
    f.fake->byPath[p] = tracked("main", {"one", "TWO"}, true, true, "oid-after");
    f.ed.refreshGitOnFocus();
    CHECK(f.state(id).requestedGeneration > previousGeneration);
    CHECK(f.ed.drainGitResults());
    f.ed.renderFrame();

    CHECK(f.state(id).headOid == "oid-after");
    CHECK(!f.state(id).hasChanges);
    CHECK(!f.state(id).marks.markersVisible());
    CHECK(!f.spy->lastHadGitMarks);
    CHECK(f.spy->lastChrome.branch == "main");
}

TEST(gitint_branch_change_with_same_oid_updates_branch) {
    Fixture f;
    const std::string p = f.write("b.txt", "one\n");
    f.fake->byPath[p] = tracked("main", {"one"}, true, true, "same-oid");
    CHECK(f.ed.loadIntoActiveBuffer(p));

    const auto t0 = Clock::now();
    f.settle(t0);
    CHECK(f.spy->lastChrome.branch == "main");

    f.fake->byPath[p] = tracked("feature", {"one"}, true, true, "same-oid");
    f.settle(t0 + std::chrono::milliseconds(3001));
    f.settle(t0 + std::chrono::milliseconds(3002));
    CHECK(f.spy->lastChrome.branch == "feature");
}

TEST(gitint_debounce_resets_with_each_document_version) {
    Fixture f;
    const std::string p = f.write("d.txt", "one\ntwo\n");
    f.fake->byPath[p] = tracked("main", {"one", "two"});
    CHECK(f.ed.loadIntoActiveBuffer(p));

    const auto t0 = Clock::now();
    f.settle(t0);
    CHECK(!f.state(f.ed.active().id).hasChanges);

    // Editar sin esperar al debounce: la marca no se recalcula todavía.
    f.ed.active().document.insertText(0, 0, "X");
    f.settle(t0 + std::chrono::milliseconds(50));
    CHECK(!f.state(f.ed.active().id).hasChanges);

    // Nueva edición: el plazo se reinicia.
    f.ed.active().document.insertText(1, 0, "Y");
    f.settle(t0 + std::chrono::milliseconds(200));
    CHECK(!f.state(f.ed.active().id).hasChanges);

    // Pasado el debounce desde la última versión, sí se recalcula.
    f.settle(t0 + std::chrono::milliseconds(450));
    const auto& st = f.state(f.ed.active().id);
    CHECK(st.hasChanges);
    CHECK(st.marks.lines[0] == GitLineMark::Modified);
    CHECK(st.marks.lines[1] == GitLineMark::Modified);
}

TEST(gitint_open_from_file_browser_requests_inspection) {
    Fixture f;
    const std::string p = f.write("fb.txt", "one\nTWO\n");
    f.fake->byPath[p] = tracked("main", {"one", "two"});
    // openFileInBuffer es el camino del explorador: debe solicitar inspección
    // por sí solo (sin depender de un tick previo).
    f.ed.openFileInBuffer(p);
    CHECK(f.ed.nextTimeoutMs(Clock::now()) == 0);

    f.settle(Clock::now());
    CHECK(f.spy->lastChrome.branch == "main");
    CHECK(f.spy->lastHadGitMarks);
}

TEST(gitint_close_buffer_erases_state) {
    Fixture f;
    const std::string p = f.write("close.txt", "one\n");
    f.fake->byPath[p] = tracked("main", {"one"});
    CHECK(f.ed.loadIntoActiveBuffer(p));

    f.settle(Clock::now());
    const int id = f.ed.active().id;
    CHECK(f.ed.gitStates_.find(id) != f.ed.gitStates_.end());

    f.ed.closeActiveBuffer(true);
    CHECK(f.ed.gitStates_.find(id) == f.ed.gitStates_.end());
    // El cierre libera el cache del servicio para esa ruta.
    CHECK(f.fake->byPath.find(p) == f.fake->byPath.end());
}

// tick() debe seguir al buffer activo real (indice variable en BufferManager),
// no al indice fisico 0. Si el primer buffer es el "SinNombre" inicial, el
// debounce/polling del archivo activo se perdia y sus marcas no se recalculaban.
TEST(gitint_tick_tracks_actual_active_buffer_not_physical_first) {
    Fixture f;
    const std::string p = f.write("active.txt", "one\ntwo\n");
    f.fake->byPath[p] = tracked("main", {"one", "two"});

    // El buffer inicial (SinNombre, indice fisico 0) no tiene ruta.
    // El archivo se abre como buffer fisico 1 y queda activo.
    f.ed.openFileInBuffer(p);
    const int id = f.ed.active().id;
    CHECK_EQ(f.ed.buffers.activeIndex(), 1);

    const auto t0 = Clock::now();
    f.settle(t0);
    CHECK(!f.state(id).hasChanges);
    // Aislar el debounce del polling.
    f.state(id).nextPoll = t0 + std::chrono::hours(1);

    f.ed.active().document.insertText(0, 0, "X");
    f.ed.tick(t0 + std::chrono::milliseconds(100));
    CHECK(!f.state(id).hasChanges);
    // Pasado el debounce (200 ms desde la ultima version), recalcula.
    f.ed.tick(t0 + std::chrono::milliseconds(350));
    CHECK(f.state(id).hasChanges);
    CHECK(f.state(id).marks.lines[0] == GitLineMark::Modified);
}

// Commit externo con varios buffers: al cerrar el activo, el nuevo buffer
// visible debe reinspeccionarse de inmediato aunque su ultimo estado sea
// reciente y el polling periodico este lejos. Si no, conserva las marcas del
// HEAD viejo como si el commit no hubiera ocurrido.
TEST(gitint_close_active_refreshes_new_active_after_commit) {
    Fixture f;
    const std::string pa = f.write("a-commit.txt", "one\nTWO\n");
    const std::string pb = f.write("b-commit.txt", "uno\nDOS\n");
    f.fake->byPath[pa] = tracked("main", {"one", "two"}, true, true, "oid-before");
    f.fake->byPath[pb] = tracked("main", {"uno", "dos"}, true, true, "oid-before");

    const auto t0 = Clock::now();
    f.ed.openFileInBuffer(pa);
    const int idA = f.ed.active().id;
    f.settle(t0);
    f.ed.openFileInBuffer(pb);
    const int idB = f.ed.active().id;
    f.settle(t0);

    CHECK(f.state(idA).hasChanges);
    CHECK(f.state(idB).hasChanges);

    // Commit externo: ambos archivos pasan a coincidir con el nuevo HEAD.
    f.fake->byPath[pa] = tracked("main", {"one", "TWO"}, true, true, "oid-after");
    f.fake->byPath[pb] = tracked("main", {"uno", "DOS"}, true, true, "oid-after");

    // Recuperar el foco refresca solo el activo (B).
    f.ed.refreshGitOnFocus();
    CHECK(f.ed.drainGitResults());
    f.ed.renderFrame();
    CHECK(!f.state(idB).hasChanges);
    CHECK(f.state(idA).hasChanges);

    // A esta con estado recien aplicado y polling lejano: el cierre de B
    // igualmente debe pedir la inspeccion del nuevo activo.
    f.state(idA).lastApplied = Clock::now();
    f.state(idA).nextPoll = Clock::now() + std::chrono::hours(1);

    f.ed.closeActiveBuffer(true);
    CHECK_EQ(f.ed.active().id, idA);
    CHECK(f.ed.drainGitResults());
    f.ed.renderFrame();

    CHECK(f.state(idA).headOid == "oid-after");
    CHECK(!f.state(idA).hasChanges);
    CHECK(!f.state(idA).marks.markersVisible());
    CHECK(!f.spy->lastHadGitMarks);
}

// nextTimeoutMs() debe calcular el proximo despertar a partir del estado Git
// del buffer ACTIVO (frente de la MRU), aunque ese buffer este en un indice
// fisico distinto de 0. Aqui el activo es el indice 1 y el indice 0 es el
// "SinNombre" inicial (sin archivo, sin estado Git): si el timeout se
// calculara desde el indice 0 no habria plazo Git y el resultado seria -1.
TEST(gitint_next_timeout_uses_active_buffer_git_state) {
    Fixture f;
    const std::string p = f.write("next-timeout.txt", "one\ntwo\n");
    f.fake->byPath[p] = tracked("main", {"one", "two"});

    f.ed.openFileInBuffer(p);                 // buffer fisico 1, queda activo
    CHECK_EQ(f.ed.buffers.activeIndex(), 1);
    CHECK(f.ed.buffers.at(0).filename.empty()); // indice 0 = SinNombre, sin ruta

    const auto t0 = Clock::now();
    f.settle(t0);
    // Dejar sin resultados pendientes para que el plazo venga solo del estado.
    f.ed.drainGitResults();

    const int id = f.ed.active().id;
    auto& st = f.state(id);
    // El proximo poll del buffer ACTIVO vence en 1500 ms; sin debounce activo.
    st.debounceActive = false;
    st.nextPoll = t0 + std::chrono::milliseconds(1500);

    // Con el fix el timeout refleja el poll del buffer activo (~1500 ms).
    // Con el codigo viejo (indice fisico 0, sin archivo) seria -1.
    const int ms = f.ed.nextTimeoutMs(t0);
    CHECK(ms >= 1400 && ms <= 1500);
}

// Inspecciones concurrentes: si el buffer que va a quedar activo ya tiene una
// inspeccion anterior PENDIENTE (en vuelo) cuando el cierre solicita el
// refresco forzado, la respuesta antigua NO debe aplicarse despues de la
// nueva y restaurar las marcas obsoletas. La generacion global monotonia de
// requestInspection() debe descartar el resultado viejo.
TEST(gitint_close_refresh_supersedes_pending_inspection) {
    auto svc = std::make_unique<FakeGitService>();
    FakeGitService* fake = svc.get();
    Fixture f;
    auto deferred = std::make_unique<DeferredGitInspector>(std::move(svc));
    DeferredGitInspector* insp = deferred.get();
    f.ed.setGitInspectorForTesting(std::move(deferred));

    const std::string pa = f.write("sup-pa.txt", "one\nTWO\n");
    const std::string pb = f.write("sup-pb.txt", "uno\nDOS\n");
    fake->byPath[pa] = tracked("main", {"one", "two"}, true, true, "oid-before");
    fake->byPath[pb] = tracked("main", {"uno", "DOS"}, true, true, "oid-before");

    // Abrir A y B; B queda activo.
    f.ed.openFileInBuffer(pa);                 // pending[0]: A
    const int idA = f.ed.active().id;
    insp->complete(0);
    CHECK(f.ed.drainGitResults());
    CHECK(f.state(idA).hasChanges);            // A marcado contra oid-before
    CHECK(f.state(idA).headOid == "oid-before");

    // A (activo) recibe una inspeccion que dejamos EN VUELO (pending[1]).
    // Snapshot actual: oid-before (el commit externo aun no ocurrio).
    f.ed.refreshGitOnFocus();
    CHECK_EQ(insp->pendingCount(), static_cast<size_t>(2));

    f.ed.openFileInBuffer(pb);                 // pending[2]: B; B pasa a activo
    const int idB = f.ed.active().id;
    insp->complete(2);
    CHECK(f.ed.drainGitResults());

    // Commit externo: ambos archivos pasan a coincidir con el nuevo HEAD.
    fake->byPath[pa] = tracked("main", {"one", "TWO"}, true, true, "oid-after");
    fake->byPath[pb] = tracked("main", {"uno", "DOS"}, true, true, "oid-after");

    // Cerrar B: A queda activo y el cierre fuerza su reinspeccion
    // (pending[3], snapshot ya con oid-after). requestedGeneration de A avanza.
    f.ed.closeActiveBuffer(true);
    CHECK_EQ(f.ed.active().id, idA);
    CHECK_EQ(insp->pendingCount(), static_cast<size_t>(4));

    // Llega primero la inspeccion NUEVA (pending[3]): se aplica y limpia.
    insp->complete(3);
    CHECK(f.ed.drainGitResults());
    f.ed.renderFrame();
    CHECK(f.state(idA).headOid == "oid-after");
    CHECK(!f.state(idA).hasChanges);

    // Ahora llega TARDE la inspeccion ANTIGUA en vuelo (pending[1], generacion
    // anterior): debe descartarse y NO restaurar las marcas obsoletas.
    insp->complete(1);
    CHECK(!f.ed.drainGitResults());            // no se aplica nada
    f.ed.renderFrame();
    CHECK(f.state(idA).headOid == "oid-after");
    CHECK(!f.state(idA).hasChanges);
    CHECK(!f.state(idA).marks.markersVisible());
    CHECK(!f.spy->lastHadGitMarks);
    // Sanity: el buffer B cerro y su estado ya no existe.
    CHECK(f.ed.gitStates_.find(idB) == f.ed.gitStates_.end());
}

// El cierre puede ser rechazado (buffer modificado, sin `force`)
// En ese caso el buffer sigue abierto y debe conservar su rama y sus marcas:
// borrar el estado Git lo dejaría "huérfano" hasta la próxima inspección.
TEST(gitint_blocked_close_keeps_state_and_marks) {
    Fixture f;
    const std::string p = f.write("blocked.txt", "one\ntwo\n");
    f.fake->byPath[p] = tracked("main", {"one", "two"});
    CHECK(f.ed.loadIntoActiveBuffer(p));

    f.settle(Clock::now());
    const int id = f.ed.active().id;
    CHECK(f.state(id).tracked);
    CHECK(f.state(id).branch == "main");

    // Modificado y cierre normal (sin force): BufferManager lo bloquea.
    f.ed.active().modified = true;
    f.ed.closeActiveBuffer();
    CHECK(f.ed.active().id == id);        // el buffer sigue abierto
    CHECK(f.ed.active().filename == p);

    auto it = f.ed.gitStates_.find(id);   // y conserva su estado Git
    CHECK(it != f.ed.gitStates_.end());
    CHECK(it->second.tracked);
    CHECK(it->second.branch == "main");
    // Tampoco se liberó el cache del servicio para la ruta todavía abierta.
    CHECK(f.fake->byPath.find(p) != f.fake->byPath.end());
}

// ABA por reutilización de token+ruta: al cerrar se borra el estado (y con la
// generación por buffer volvería a 0). Si se reabre la misma ruta en el mismo
// buffer (ResetLast conserva el id) y todavía queda un resultado de la
// inspección anterior, éste no debe ser aceptado: cada solicitud usa una
// generación global monotónica del Editor.
TEST(gitint_stale_result_rejected_after_reset_same_id_and_path) {
    auto svc = std::make_unique<FakeGitService>();
    FakeGitService* fake = svc.get();
    Fixture f;
    auto deferred = std::make_unique<DeferredGitInspector>(std::move(svc));
    DeferredGitInspector* insp = deferred.get();
    f.ed.setGitInspectorForTesting(std::move(deferred));
    const std::string p = f.write("aba.txt", "one\n");
    fake->byPath[p] = tracked("main", {"one"});
    CHECK(f.ed.loadIntoActiveBuffer(p));
    CHECK_EQ(insp->pendingCount(), static_cast<size_t>(1)); // inspección vieja

    const int id = f.ed.active().id;
    // Cerrar el único buffer: ResetLast conserva el id y borra el estado.
    f.ed.closeActiveBuffer(true);
    CHECK(f.ed.gitStates_.find(id) == f.ed.gitStates_.end());

    // El repo cambia y se reabre la misma ruta en el mismo token.
    fake->byPath[p] = tracked("dev", {"one"});
    CHECK(f.ed.loadIntoActiveBuffer(p));
    CHECK_EQ(insp->pendingCount(), static_cast<size_t>(2)); // inspección nueva
    CHECK_EQ(f.ed.active().id, id);

    // La inspección nueva llega primero y se aplica.
    insp->complete(1);
    f.ed.drainGitResults();
    CHECK(f.ed.gitStates_[id].branch == "dev");

    // La vieja llega tarde: mismo token y path, pero generación anterior.
    // Debe descartarse en vez de pisar el estado válido.
    insp->complete(0);
    f.ed.drainGitResults();
    CHECK(f.ed.gitStates_[id].branch == "dev");
    CHECK(f.ed.gitStates_[id].tracked);
}
