#include <poll.h>
#include <signal.h>
#include <cerrno>
#include <chrono>
#include <climits>
#include <unistd.h>

#include "platform/tty/TtyRunLoop.h"
#include "app/Editor.h"
#include "platform/tty/Terminal.h"
#include "platform/tty/TtyWrite.h"
#include "platform/WindowSize.h"

namespace {
// Fuente única del camino medir -> aplicar: los 3 sitios de run() lo usan
// (init, SIGWINCH, EINTR). Solo mide y aplica; cada llamada conserva su
// renderFrame/continue propio (el init no repinta ahí, los otros dos sí).
void syncWindowSize(Terminal& terminal, Editor& editor) {
    int rows, cols, pixelW, pixelH;
    terminal.getWindowSize(rows, cols, pixelW, pixelH);
    editor.resize(platform::WindowSize{rows, cols, 0, 0, pixelW, pixelH});
}
}

TtyRunLoop::TtyRunLoop(Editor& editor) : editor_(editor) {}

void TtyRunLoop::run() {
    Terminal terminal;

    // Sincronización inicial: el composition root es dueño del tamaño.
    // Terminal lo mide, Editor lo aplica vía resize() (autónomo, sin
    // consultar backends). Vale igual para un futuro GUI.
    {
        syncWindowSize(terminal, editor_);
    }

    terminal.enableRawMode();
    terminal.enterAlternateScreen();
    terminal.enableMouseTracking();

    sigset_t blockMask, origMask;
    sigemptyset(&blockMask);
    sigaddset(&blockMask, SIGWINCH);
    sigprocmask(SIG_BLOCK, &blockMask, &origMask);

    // Primer frame vía fachada pública (scroll + brackets + diff internos).
    editor_.renderFrame();

    while (editor_.isRunning()) {
        // Vuelta de SIGCONT: la pantalla física se perdió (re-entrada a
        // alt screen sobre buffer limpio) aunque el tamaño sea el mismo.
        // Invalidar el diff ANTES de cualquier render de este giro,
        // incluido el camino EINTR de abajo (CONT interrumpe el ppoll).
        const bool resumed = terminal.hasResumed();
        if (resumed) {
            // El shell pudo crear un commit mientras el editor estaba
            // suspendido: ese cambio de HEAD no genera eventos del archivo.
            editor_.refreshGitOnFocus();
            editor_.invalidateScreen();
        }

        if (terminal.hasResized()) {
            // SIGWINCH -> resize autónomo (mismo camino que un evento GUI).
            syncWindowSize(terminal, editor_);
            editor_.renderFrame();
            continue;
        }

        const auto now = std::chrono::steady_clock::now();
        int waitMs = editor_.nextTimeoutMs(now);
        // Pre-ppoll SOLO clipboard (heartbeat INCR, sin estado visible):
        // el watcher va por readiness (abajo) porque handleFileChange
        // puede recargar el documento y el ppoll bloquearía con la
        // pantalla vieja.
        editor_.processClipboardEvents();
        int cfd = editor_.clipboardFd();
        struct pollfd pfds[4];
        pfds[0].fd = STDIN_FILENO;
        pfds[0].events = POLLIN;
        pfds[0].revents = 0;
        int nfds = 1;
        int clipboardIdx = -1;
        if (cfd >= 0) {
            clipboardIdx = nfds;
            pfds[nfds].fd = cfd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        int watcherIdx = -1;
        int wfd = editor_.watcherFd();
        if (wfd >= 0) {
            watcherIdx = nfds;
            pfds[nfds].fd = wfd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        int gitIdx = -1;
        int gfd = editor_.gitEventFd();
        if (gfd >= 0) {
            gitIdx = nfds;
            pfds[nfds].fd = gfd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        struct timespec ts;
        struct timespec* tsp = nullptr;
        if (waitMs >= 0) {
            ts.tv_sec = waitMs / 1000;
            ts.tv_nsec = (waitMs % 1000) * 1000000L;
            tsp = &ts;
        }
        int pr = ppoll(pfds, nfds, tsp, &origMask);
        if (pr < 0) {
            if (errno == EINTR && terminal.hasResized()) {
                syncWindowSize(terminal, editor_);
                editor_.renderFrame();
            } else if (resumed) {
                // Reanudación sin resize pendiente: igual hay que repintar
                // (el diff quedó invalidado arriba y el camino de resize
                // no corrió). Hoy CONT siempre marca resized, así que es
                // solo robustez ante un futuro desacople de flags.
                editor_.renderFrame();
            }
            continue;
        }
        if (pr == 0) {
            const auto now = std::chrono::steady_clock::now();
            editor_.tick(now);
            editor_.renderFrame();
            continue;
        }
        bool xReady = (clipboardIdx >= 0 && (pfds[clipboardIdx].revents & POLLIN));
        bool inReady = (pfds[0].revents & POLLIN);
        bool watcherReady = (watcherIdx >= 0 && (pfds[watcherIdx].revents & POLLIN));
        bool gitReady = (gitIdx >= 0 && (pfds[gitIdx].revents & POLLIN));
        bool gitChanged = false;
        if (gitReady) gitChanged = editor_.drainGitResults();
        if (xReady || watcherReady) editor_.pollExternalEvents();
        if (inReady) {
            // Drenar toda la entrada ya disponible antes de renderizar: un
            // lote de teclas produce un único frame con el estado final.
            // Las páginas consecutivas de igual dirección se agrupan; el
            // resto de eventos se aplica en orden FIFO.
            bool anyInput = false;
            bool stopLoop = false;
            bool suspended = false;
            int pendingPageDir = 0;
            int pendingPageCount = 0;
            auto flushPendingPages = [&] {
                if (pendingPageCount <= 0) return;
                InputEvent page;
                page.type = pendingPageDir < 0 ? InputEventType::PageUp
                                               : InputEventType::PageDown;
                const int count = pendingPageCount;
                pendingPageDir = 0;
                pendingPageCount = 0;
                editor_.handlePageEvent(page, count);
            };
            const auto batchStart = std::chrono::steady_clock::now();
            constexpr auto kBatchCap = std::chrono::milliseconds(30);
            InputEvent event;
            HotkeyChord chord;
            bool hasChord = false;
            while (terminal.readEvent(event, 0, &chord, &hasChord)) {
                anyInput = true;
                if (hasChord && editor_.handleHotkeyChord(chord)) {
                    flushPendingPages();
                    if (!editor_.isRunning()) {
                        stopLoop = true;
                        break;
                    }
                    if (editor_.consumeSuspendRequest()) {
                        suspended = true;
                        break;
                    }
                    if (std::chrono::steady_clock::now() - batchStart >= kBatchCap)
                        break;
                    continue;
                }
                if (event.type == InputEventType::PageUp ||
                    event.type == InputEventType::PageDown) {
                    const int dir =
                        event.type == InputEventType::PageUp ? -1 : +1;
                    if (pendingPageDir != 0 && pendingPageDir != dir)
                        flushPendingPages();
                    pendingPageDir = dir;
                    if (pendingPageCount < INT_MAX) ++pendingPageCount;
                } else {
                    flushPendingPages();
                    editor_.handleEvent(event);
                    if (!editor_.isRunning()) {
                        stopLoop = true;
                        break;
                    }
                    if (editor_.consumeSuspendRequest()) {
                        suspended = true;
                        break;
                    }
                }
                // Tope de tiempo para que entrada continua no posponga el
                // repintado indefinidamente; lo restante queda encolado y se
                // procesa en el lote siguiente (FIFO, sin descartes).
                if (std::chrono::steady_clock::now() - batchStart >= kBatchCap)
                    break;
            }
            if (stopLoop) break;
            flushPendingPages();
            if (suspended) {
                raise(SIGTSTP);
                continue;
            }
            if (anyInput) {
                // Limpieza temporal una única vez por lote. Salida y
                // suspensión abandonan antes, igual que en el flujo previo.
                const auto now = std::chrono::steady_clock::now();
                editor_.clearExpiredMessages(now);
                editor_.renderFrame();
            } else {
                if (gitChanged) {
                    editor_.clearExpiredMessages(std::chrono::steady_clock::now());
                    editor_.renderFrame();
                }
                // Readiness espuria (o EOF) de stdin no debe ocultar la
                // separación del camino externo: pollExternalEvents() ya se
                // sirvió arriba y una recarga puede haber renderizado allí.
                // Volver al ppoll preserva el orden previo y evita tratar
                // este giro como un lote de entrada sin eventos.
                if (xReady || watcherReady) continue;
            }
        } else if (gitChanged) {
            // Resultado Git listo (eventfd): repintar ya, sin esperar input.
            editor_.clearExpiredMessages(std::chrono::steady_clock::now());
            editor_.renderFrame();
        } else if (xReady || watcherReady) {
            // Sin autoscroll acá: no hay render después y movería la
            // selección con la pantalla desactualizada.
            const auto now = std::chrono::steady_clock::now();
            editor_.clearExpiredMessages(now);
        }
    }

    sigprocmask(SIG_SETMASK, &origMask, nullptr);
    terminal.disableMouseTracking();
    terminal.leaveAlternateScreen();
    terminal.disableRawMode();
    writeTtyAllBestEffort(STDOUT_FILENO, "\x1b[0m\x1b[39m\x1b[49m\x1b[?25h\x1b[2J\x1b[H", 
                          sizeof("\x1b[0m\x1b[39m\x1b[49m\x1b[?25h\x1b[2J\x1b[H") - 1);
    writeTtyAllBestEffort(STDOUT_FILENO, kCursorDefault, sizeof(kCursorDefault) - 1);
}
