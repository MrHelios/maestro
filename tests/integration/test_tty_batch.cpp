// Prefijo: tty_batch_*
//
// varios eventos ya disponibles en stdin se drenan antes de
// renderizar; el lote completo produce un único frame con el estado final.
// Se ejercita el TtyRunLoop real sobre pipes (stdin/stdout no son TTY, así que
// enableRawMode es no-op y el loop usa el tamaño de fallback 24x80), con un
// renderer observacional que escribe una marca por cada renderScreenDiff.

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <poll.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "test_framework.h"
#include "test_tempfile.h"

#include "app/Editor.h"
#include "filesystem/FileWatcher.h"
#include "helpers/FakeClipboard.h"
#include "platform/tty/TtyRunLoop.h"
#include "rendering/NullScreenRenderer.h"
#include "rendering/Sink.h"

namespace {

struct FrameRecord {
    int marker = 0;  // siempre 1: identifica un frame completo
    int cursorLine = 0;
    int top = 0;
    int height = 0;
};

struct FrameCountingNullRenderer : public NullScreenRenderer {
    explicit FrameCountingNullRenderer(int fd) : fd_(fd) {}

    void renderScreenDiff(const Document&, const Cursor& cursor,
                          const Viewport& viewport, const std::string&, bool,
                          const ChromeRequest&, Sink&,
                          const std::optional<Selection>&,
                          const std::optional<Selection>&,
                          const std::optional<BracketPair>&,
                          const Layout& = Layout{},
                          const GitMarks* = nullptr) override {
        const FrameRecord rec{1, cursor.line, viewport.top, viewport.height};
        const char* p = reinterpret_cast<const char*>(&rec);
        size_t remaining = sizeof(rec);
        while (remaining > 0) {
            const ssize_t n = ::write(fd_, p, remaining);
            if (n > 0) {
                p += n;
                remaining -= static_cast<size_t>(n);
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else {
                break;
            }
        }
    }

private:
    int fd_;
};

bool writeAll(int fd, const char* data, size_t size) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    size_t off = 0;
    while (off < size && std::chrono::steady_clock::now() < deadline) {
        const ssize_t n = ::write(fd, data + off, size - off);
        if (n > 0) {
            off += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            return false;
        }
    }
    return off == size;
}

bool readAll(int fd, char* out, size_t size, int timeoutMs) {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeoutMs);
    size_t off = 0;
    while (off < size) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) return false;
        const int remainMs = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
                .count());
        struct pollfd pfd{fd, POLLIN, 0};
        const int pr = ::poll(&pfd, 1, std::max(1, remainMs));
        if (pr < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (pr == 0) return false;
        const ssize_t n = ::read(fd, out + off, size - off);
        if (n > 0) {
            off += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            return false;
        }
    }
    return true;
}

bool readRecord(int fd, FrameRecord* rec, int timeoutMs) {
    return readAll(fd, reinterpret_cast<char*>(rec), sizeof(*rec), timeoutMs);
}

bool hasPendingRecord(int fd, int timeoutMs) {
    struct pollfd pfd{fd, POLLIN, 0};
    const int pr = ::poll(&pfd, 1, timeoutMs);
    return pr > 0 && (pfd.revents & POLLIN);
}

struct ChildReaper {
    pid_t pid = -1;
    bool active = false;

    void dismiss() { active = false; }
    ~ChildReaper() {
        if (!active || pid <= 0) return;
        ::kill(pid, SIGKILL);
        int st = 0;
        while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
        }
    }
};

bool waitExit(pid_t pid, int* code, int timeoutMs) {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        int st = 0;
        const pid_t r = ::waitpid(pid, &st, WNOHANG);
        if (r == pid) {
            if (WIFEXITED(st)) {
                *code = WEXITSTATUS(st);
                return true;
            }
            return false;
        }
        if (r < 0 && errno != EINTR) return false;
        ::usleep(2000);
    }
    return false;
}

[[noreturn]] void childMain(int inFd, int frameFd) {
    if (::dup2(inFd, STDIN_FILENO) < 0) ::_exit(41);
    if (inFd > STDERR_FILENO) ::close(inFd);
    const int devnull = ::open("/dev/null", O_RDWR);
    if (devnull < 0) ::_exit(42);
    ::dup2(devnull, STDOUT_FILENO);
    ::dup2(devnull, STDERR_FILENO);
    if (devnull > STDERR_FILENO) ::close(devnull);

    Editor editor;
    Buffer& b = editor.getActiveBufferForTesting();
    b.filename = "batch.txt";
    std::vector<std::string> lines;
    lines.reserve(200);
    for (int i = 0; i < 200; ++i) lines.push_back("linea " + std::to_string(i));
    b.document.restore(lines);
    editor.setRenderer(std::make_unique<FrameCountingNullRenderer>(frameFd));
    NullSink sink;
    editor.setSink(sink);

    TtyRunLoop loop(editor);
    loop.run();
    ::_exit(0);
}

// Watcher mínimo con readiness POSIX real: el ppoll del TtyRunLoop observa
// fd(), y pollEvents() traduce un byte del pipe a una modificación del archivo.
class PipeFileWatcher final : public FileWatcher {
public:
    PipeFileWatcher(int fd, std::string path) : fd_(fd), path_(std::move(path)) {}

    void watch(const std::string&) override {}
    void unwatch(const std::string&) override {}
    int fd() const override { return fd_; }

    void pollEvents(
        const std::function<void(const FileChangeEvent&)>& callback) override {
        char byte = 0;
        ssize_t n = -1;
        do {
            n = ::read(fd_, &byte, 1);
        } while (n < 0 && errno == EINTR);
        if (n == 1) callback({path_, FileChangeKind::Modified});
    }

private:
    int fd_;
    std::string path_;
};

[[noreturn]] void childMainExternalChange(int inFd, int frameFd, int watchFd,
                                          const std::string& path) {
    if (::dup2(inFd, STDIN_FILENO) < 0) ::_exit(51);
    if (inFd > STDERR_FILENO) ::close(inFd);
    const int devnull = ::open("/dev/null", O_RDWR);
    if (devnull < 0) ::_exit(52);
    ::dup2(devnull, STDOUT_FILENO);
    ::dup2(devnull, STDERR_FILENO);
    if (devnull > STDERR_FILENO) ::close(devnull);

    auto watcher = std::make_unique<PipeFileWatcher>(watchFd, path);
    Editor editor(std::make_unique<FrameCountingNullRenderer>(frameFd),
                  std::make_unique<FakeClipboard>(), std::move(watcher));
    NullSink sink;
    editor.setSink(sink);
    if (!editor.loadIntoActiveBuffer(path)) ::_exit(53);

    Buffer& b = editor.getActiveBufferForTesting();
    b.cursor.line = 90;
    b.cursor.col = 0;
    b.cursor.clampToLine(b.document);
    b.viewport.top = 88;

    TtyRunLoop loop(editor);
    loop.run();
    ::_exit(0);
}

}  // namespace

TEST(tty_batch_events_produce_one_frame) {
    int inPipe[2] = {-1, -1};
    int framePipe[2] = {-1, -1};
    if (::pipe(inPipe) != 0) SKIP("sin pipes disponibles");
    if (::pipe(framePipe) != 0) {
        ::close(inPipe[0]);
        ::close(inPipe[1]);
        SKIP("sin pipes disponibles");
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(inPipe[0]);
        ::close(inPipe[1]);
        ::close(framePipe[0]);
        ::close(framePipe[1]);
        SKIP("fork no disponible");
    }
    if (pid == 0) {
        ::close(inPipe[1]);
        ::close(framePipe[0]);
        childMain(inPipe[0], framePipe[1]);
    }
    ::close(inPipe[0]);
    ::close(framePipe[1]);
    ChildReaper reaper{pid, true};

    FrameRecord initial{};
    if (!readRecord(framePipe[0], &initial, 5000)) {
        CHECK(false);
        ::close(inPipe[1]);
        ::close(framePipe[0]);
        return;
    }
    CHECK_EQ(initial.marker, 1);
    CHECK(initial.height > 0);
    CHECK_EQ(initial.cursorLine, 0);
    CHECK_EQ(initial.top, 0);

    // Cinco AvPág ya encolados de una sola vez (secuencias ESC [ 6 ~).
    const std::string fivePageDowns =
        "\x1b[6~\x1b[6~\x1b[6~\x1b[6~\x1b[6~";
    CHECK(writeAll(inPipe[1], fivePageDowns.data(), fivePageDowns.size()));

    FrameRecord burst{};
    if (!readRecord(framePipe[0], &burst, 5000)) {
        CHECK(false);
        ::close(inPipe[1]);
        ::close(framePipe[0]);
        return;
    }
    CHECK_EQ(burst.marker, 1);
    // Las cinco páginas se aplicaron antes del único frame del lote.
    CHECK_EQ(burst.height, initial.height);
    CHECK_EQ(burst.top, 5 * initial.height);
    CHECK_EQ(burst.cursorLine, 5 * initial.height);

    // Sin más eventos ni plazos pendientes: no debe aparecer otro frame.
    CHECK(!hasPendingRecord(framePipe[0], 120));

    // Cambio de dirección dentro de un mismo lote: se respeta el orden y el
    // lote completo vuelve a producir un único frame.
    const std::string mixed =
        "\x1b[6~\x1b[6~\x1b[5~\x1b[6~\x1b[6~";  // Down Down Up Down Down
    CHECK(writeAll(inPipe[1], mixed.data(), mixed.size()));
    FrameRecord mixedFrame{};
    if (!readRecord(framePipe[0], &mixedFrame, 5000)) {
        CHECK(false);
        ::close(inPipe[1]);
        ::close(framePipe[0]);
        return;
    }
    CHECK_EQ(mixedFrame.marker, 1);
    CHECK_EQ(mixedFrame.height, initial.height);
    // 5 + 2 - 1 + 2 = 8 páginas.
    CHECK_EQ(mixedFrame.top, 8 * initial.height);
    CHECK_EQ(mixedFrame.cursorLine, 8 * initial.height);
    CHECK(!hasPendingRecord(framePipe[0], 120));

    // Salida limpia: Ctrl+K q en un mismo lote (sin render extra).
    const char quit[] = {'\x0b', 'q'};
    CHECK(writeAll(inPipe[1], quit, sizeof(quit)));
    int code = -1;
    const bool exited = waitExit(pid, &code, 5000);
    CHECK(exited);
    if (exited) {
        CHECK_EQ(code, 0);
        reaper.dismiss();
    }
    ::close(inPipe[1]);
    ::close(framePipe[0]);
}

TEST(tty_batch_external_change_survives_empty_terminal_read) {
    using testfw::TempFile;

    std::string original;
    for (int i = 0; i < 120; ++i) {
        original += "linea original " + std::to_string(i) + "\n";
    }
    TempFile file;
    file.write(original);

    int inPipe[2] = {-1, -1};
    int framePipe[2] = {-1, -1};
    int watchPipe[2] = {-1, -1};
    if (::pipe(inPipe) != 0) SKIP("sin pipes disponibles");
    if (::pipe(framePipe) != 0) {
        ::close(inPipe[0]);
        ::close(inPipe[1]);
        SKIP("sin pipes disponibles");
    }
    if (::pipe(watchPipe) != 0) {
        ::close(inPipe[0]);
        ::close(inPipe[1]);
        ::close(framePipe[0]);
        ::close(framePipe[1]);
        SKIP("sin pipes disponibles");
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(inPipe[0]);
        ::close(inPipe[1]);
        ::close(framePipe[0]);
        ::close(framePipe[1]);
        ::close(watchPipe[0]);
        ::close(watchPipe[1]);
        SKIP("fork no disponible");
    }
    if (pid == 0) {
        ::close(inPipe[1]);
        ::close(framePipe[0]);
        ::close(watchPipe[1]);
        childMainExternalChange(inPipe[0], framePipe[1], watchPipe[0],
                                file.path);
    }
    ::close(inPipe[0]);
    ::close(framePipe[1]);
    ::close(watchPipe[0]);
    ChildReaper reaper{pid, true};

    FrameRecord initial{};
    if (!readRecord(framePipe[0], &initial, 5000)) {
        CHECK(false);
        ::close(inPipe[1]);
        ::close(framePipe[0]);
        ::close(watchPipe[1]);
        return;
    }
    CHECK_EQ(initial.marker, 1);
    CHECK_EQ(initial.cursorLine, 90);

    // stdin queda legible por EOF: readEvent(event, 0) consume el intento y
    // devuelve false. Como EOF permanece listo, la escritura posterior del
    // watcher se procesa en una vuelta con inReady && watcherReady.
    ::close(inPipe[1]);
    inPipe[1] = -1;
    file.write("contenido externo\n");
    const char wake = 'W';
    CHECK(writeAll(watchPipe[1], &wake, 1));

    // handleFileChange() recarga el archivo de una línea y renderiza allí
    // mismo: cursor y viewport deben volver al inicio sin otra tecla.
    FrameRecord reloaded{};
    if (!readRecord(framePipe[0], &reloaded, 5000)) {
        CHECK(false);
        ::close(framePipe[0]);
        ::close(watchPipe[1]);
        return;
    }
    CHECK_EQ(reloaded.marker, 1);
    CHECK_EQ(reloaded.cursorLine, 0);
    CHECK_EQ(reloaded.top, 0);
    CHECK(!hasPendingRecord(framePipe[0], 120));

    ::close(framePipe[0]);
    ::close(watchPipe[1]);
}
