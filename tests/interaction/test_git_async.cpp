// Integración real Editor + AsyncGitInspector (worker y eventfd reales).
// Prefijo de tests: gitasync_
//
// A diferencia de test_git_integration.cpp (InlineGitInspector), aquí la
// inspección ocurre en el thread del worker. Se comprueba el despertar por
// eventfd, el drenado/aplicación en Editor y forget() durante una inspección
// en curso, sin usar la CLI de Git.

#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <poll.h>
#include <string>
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

class AsyncGitNullSink : public Sink {
public:
    bool writeStdout(const std::string&) override { 
        return true;
    }
};

GitFileInfo trackedInfo() {
    GitFileInfo info;
    info.kind = GitKind::Tracked;
    info.root = "/repo";
    info.branch = "main";
    info.headOid = "oid-async";
    info.hasHeadCommit = true;
    info.inIndex = true;
    info.hasHeadBlob = true;
    info.marksSupported = true;
    info.headLines = std::make_shared<const std::vector<std::string>>(std::vector<std::string>{"one", "two"});
    return info;
}

class ImmediateGitService : public IGitService {
public:
    GitFileInfo inspect(const std::string&) override { 
        return trackedInfo();
    }

    void forget(const std::string&) override {}

    // Este fake no modela `git status` (la lista de cambios no se prueba acá).
    GitStatusInfo status(const std::string&) override {
        GitStatusInfo info;
        info.kind = GitStatusKind::Unavailable;
        info.error = "fake";
        return info;
    }
};

// Servicio cuya primera inspección queda bloqueada hasta que el test la libera.
// Registra el orden real de llamadas ejecutadas por el worker.
class ControlledGitService : public IGitService {
public:
    GitFileInfo inspect(const std::string& path) override {
        std::unique_lock<std::mutex> lock(mu_);
        calls_.push_back("inspect:" + path);
        started_ = true;
        cv_.notify_all();
        cv_.wait(lock, [this] { return released_; });
        return trackedInfo();
    }

    void forget(const std::string& path) override {
        std::lock_guard<std::mutex> lock(mu_);
        calls_.push_back("forget:" + path);
        ++forgetCount_;
        cv_.notify_all();
    }

    // Este fake no modela `git status` (la lista de cambios no se prueba acá).
    GitStatusInfo status(const std::string&) override {
        GitStatusInfo info;
        info.kind = GitStatusKind::Unavailable;
        info.error = "fake";
        return info;
    }

    bool waitStarted() {
        std::unique_lock<std::mutex> lock(mu_);
        return cv_.wait_for(lock, std::chrono::seconds(5), [this] { return started_; });
    }

    void releaseInspection() {
        std::lock_guard<std::mutex> lock(mu_);
        released_ = true;
        cv_.notify_all();
    }

    bool waitForgets(int count) {
        std::unique_lock<std::mutex> lock(mu_);
        return cv_.wait_for(lock, std::chrono::seconds(5), [this, count] { return forgetCount_ >= count; });
    }

    std::vector<std::string> calls() {
        std::lock_guard<std::mutex> lock(mu_);
        return calls_;
    }

private:
    std::mutex mu_;
    std::condition_variable cv_;
    std::vector<std::string> calls_;
    bool started_ = false;
    bool released_ = false;
    int forgetCount_ = 0;
};

bool waitFdReadable(int fd, int timeoutMs = 5000) {
    if (fd < 0) return false;
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
        const auto now = Clock::now();
        const int remaining = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
        if (remaining < 0) 
            return false;
        pollfd pfd{fd, POLLIN, 0};
        const int rc = ::poll(&pfd, 1, remaining);
        if (rc > 0) return (pfd.revents & POLLIN) != 0;
        if (rc == 0) return false;
        if (errno != EINTR) return false;
    }
}

} // namespace

TEST(gitasync_worker_wakes_eventfd_and_editor_applies_result) {
    TempFile tmp;
    tmp.write("one\nTWO\n");
    Editor ed{std::make_unique<FakeClipboard>(),std::make_unique<NullFileWatcher>()};
    ed.setGitInspectorForTesting(std::make_unique<AsyncGitInspector>(std::make_unique<ImmediateGitService>()));
    AsyncGitNullSink sink;
    ed.setSink(sink);
    // Crea el spy con make_unique, lo transfiere al Editor y devuelve una referencia prestada (borrow)
    // el Editor es el dueño, el test solo observa.
    // No volver a llamar a setRenderer mientras se use la referencia (quedaría colgante).
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& spy = *spyOwner;
    ed.setRenderer(std::move(spyOwner));
    CHECK(ed.loadIntoActiveBuffer(tmp.path));

    const int id = ed.active().id;
    const int fd = ed.gitEventFd();
    CHECK(fd >= 0);
    // No hay sleeps ni polling de estado: el eventfd del worker despierta 
    // al consumidor exactamente como en TtyRunLoop.
    CHECK(waitFdReadable(fd));
    CHECK(ed.nextTimeoutMs(Clock::now()) == 0); // hay resultado listo
    CHECK(ed.drainGitResults());
    CHECK(!waitFdReadable(fd, 0)); // takeCompleted drena también el eventfd

    auto it = ed.gitStates_.find(id);
    CHECK(it != ed.gitStates_.end());
    CHECK(it->second.tracked);
    CHECK(it->second.branch == "main");
    CHECK(it->second.hasChanges);
    CHECK_EQ(it->second.marks.lines.size(), static_cast<size_t>(2));
    if (it->second.marks.lines.size() == 2)
        CHECK(it->second.marks.lines[1] == GitLineMark::Modified);

    ed.renderFrame();
    CHECK(spy.lastChrome.branch == "main");
    CHECK(spy.lastHadGitMarks);
}

TEST(gitasync_forget_during_inspection_does_not_apply_to_closed_buffer) {
    TempFile tmp;
    tmp.write("one\n");
    Editor ed{std::make_unique<FakeClipboard>(), std::make_unique<NullFileWatcher>()};
    auto service = std::make_unique<ControlledGitService>();
    ControlledGitService* controlled = service.get();
    ed.setGitInspectorForTesting(std::make_unique<AsyncGitInspector>(std::move(service)));
    AsyncGitNullSink sink;
    ed.setSink(sink);
    CHECK(ed.loadIntoActiveBuffer(tmp.path));
    CHECK(controlled->waitStarted()); // inspect realmente en curso en el worker

    const int id = ed.active().id;
    // Cerrar encola forget(path), pero no cancela ni bloquea el inspect actual.
    ed.closeActiveBuffer(true);
    CHECK(ed.gitStates_.find(id) == ed.gitStates_.end());

    controlled->releaseInspection();
    const int fd = ed.gitEventFd();
    CHECK(waitFdReadable(fd));      // el resultado viejo igualmente se entrega
    CHECK(!ed.drainGitResults());   // pero no hay buffer/estado donde aplicarlo
    CHECK(ed.gitStates_.find(id) == ed.gitStates_.end());
    // forget se ejecuta en el worker, después del inspect en curso y sin
    // accesos concurrentes al servicio desde el hilo de UI.
    CHECK(controlled->waitForgets(1));

    const std::vector<std::string> calls = controlled->calls();
    CHECK_EQ(calls.size(), static_cast<size_t>(2));

    if (calls.size() == 2) {
        CHECK(calls[0] == "inspect:" + tmp.path);
        CHECK(calls[1] == "forget:" + tmp.path);
    }
}
