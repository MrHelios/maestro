// Resumen:
//   Comprueba, sobre una ventana simulada sin mostrarla en pantalla,
//   que la interfaz responde bien cuando llegan muchos eventos seguidos del sistema:
//   arrastrar el scrollbar en las listas, mover y redimensionar la ventana,
//   mantener pulsadas teclas como AvPág o Enter, el parpadeo del cursor al moverse 
//   y el cierre limpio del programa.
//
// Prefijo de los casos: "guiloop_".
//
// Casos:
//   gui_sdl_scrollbar_drag_list_mueve_scroll
//   gui_sdl_scrollbar_drag_saveas_mueve_scroll
//   gui_sdl_scrollbar_drag_bufferselector_mueve_scroll
//   gui_runloop_idle_sirve_watcher_con_actividad_continua
//   gui_runloop_idle_evento_sdl_mueve_cursor_reinicia_blink
//   gui_runloop_idle_quit_limpio
//   gui_runloop_batch_repeats_un_solo_render_y_sin_movimiento_posterior
//   gui_runloop_batch_keyup_en_lote_posterior_se_estabiliza
//   gui_runloop_batch_cursor_vuelve_al_origen_resetea_blink
//   gui_runloop_batch_tope_de_tiempo_evita_inanicion
//   gui_runloop_ctrl_k_repetido_no_cancela_prefix
//   gui_runloop_enter_repetido_inserta_filas
//   gui_runloop_enter_repetido_en_explorador_no_entra_varias_veces
//   gui_sdl_mousemotion_durante_arrastre_cambia_viewport
//   gui_sdl_scrollbar_drag_cambia_viewport
//   guiloop_focus_gained_requests_git_inspection
//   guiloop_moved_updates_gesture_origin_and_accumulates_motion
//
// Invariantes:
//   - Requiere HAVE_SDL2 y video dummy; sin cualquiera de los dos los casos no se ejecutan
//   - Un lote de eventos se pinta una sola vez y ya con el estado final: no hay frames intermedios.
//   - Tras soltar las teclas no queda movimiento ni render residual,
//     y la latencia desde el KEYUP hasta estabilizarse está acotada.
//   - El arrastre del thumb mueve el scroll del modo correspondiente y el render lo refleja.
//   - Repetir Enter inserta una fila por repetición en Interacción,
//     pero en el explorador solo el Enter inicial entra a la carpeta.
//   - Repetir Ctrl+K no cancela el prefijo: el estado sigue siendo Prefix.
//   - MOVED actualiza el origen de gestos y cada MOUSEMOTION acumula sus xrel/yrel.
//   - El cierre encola SDL_QUIT con reintentos y el loop termina con rc 0.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "test_framework.h"
#include "test_tempfile.h"

#define private public
#include "app/Editor.h"
#undef private

#include "helpers/test_gui_idle_wait_common.h"

using namespace guiidlewait;

#ifdef HAVE_SDL2
#include <SDL2/SDL.h>

namespace {
// Sonda de video dummy init + ventana oculta para verificar disponibilidad sin efectos laterales.
struct VideoProbe {
    bool ok = false;

    VideoProbe() {
        if (const char* p = std::getenv("SDL_VIDEODRIVER")) prevVideo = p;
        if (const char* p = std::getenv("SDL_AUDIODRIVER")) prevAudio = p;
        ::setenv("SDL_VIDEODRIVER", "dummy", 1);
        ::setenv("SDL_AUDIODRIVER", "dummy", 1);
        if (SDL_Init(SDL_INIT_VIDEO) != 0) return;
        SDL_Window* w = SDL_CreateWindow("probe", 0, 0, 64, 64, SDL_WINDOW_HIDDEN);
        if (!w) {
            SDL_Quit();
            return;
        }
        SDL_DestroyWindow(w);
        SDL_Quit();
        ok = true;
    }

    ~VideoProbe() {
        if (prevVideo.empty()) ::unsetenv("SDL_VIDEODRIVER");
        else ::setenv("SDL_VIDEODRIVER", prevVideo.c_str(), 1);

        if (prevAudio.empty()) ::unsetenv("SDL_AUDIODRIVER");
        else ::setenv("SDL_AUDIODRIVER", prevAudio.c_str(), 1);
    }

    std::string prevVideo;
    std::string prevAudio;
};

// Garantiza el cierre del loop al salir del scope:
// ejecuta el release del watcher (si lo hay), encola SDL_QUIT con reintentos y une el hilo.
// Dismiss() cuando el test ya cerró.
struct LoopCloser {
    std::function<void()> release;
    std::thread& runner;
    bool closed = false;
    
    LoopCloser(std::function<void()> rel, std::thread& t)
        : release(std::move(rel)), runner(t) {}

    ~LoopCloser() {
        if (closed || !runner.joinable()) return;
        if (release) release();
        for (int i = 0; i < 500; ++i) {
            SDL_Event q{};
            q.type = SDL_QUIT;
            if (SDL_PushEvent(&q) == 1) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        runner.join();
    }

    void dismiss() { closed = true; }

    LoopCloser(const LoopCloser&) = delete;
    LoopCloser& operator=(const LoopCloser&) = delete;
};

// Restaura el tope de lote de tests aunque el test salga por return o excepción.
struct MaxBatchMsGuard {
    int prev;

    explicit MaxBatchMsGuard(int ms)
        : prev(GuiRunLoop::maxBatchMsForTests()) {
        GuiRunLoop::setMaxBatchMsForTests(ms);
    }

    ~MaxBatchMsGuard() { GuiRunLoop::setMaxBatchMsForTests(prev); }

    MaxBatchMsGuard(const MaxBatchMsGuard&) = delete;

    MaxBatchMsGuard& operator=(const MaxBatchMsGuard&) = delete;
};

// Cierra el loop con el hilo detenido en la compuerta. 
// Intenta SDL_QUIT (ruta normal)
// si la cola no lo acepta, fuerza la salida del Editor
// mientras el loop está bloqueado en pollEvents (sin acceso concurrente)
// y recién después libera la compuerta. Devuelve si el QUIT se encoló.
bool pushQuitOrForceStop(BlockingWatcher& raw, Editor& ed) {
    bool quitPushed = false;
    for (int i = 0; i < 500 && !quitPushed; ++i) {
        SDL_Event q{};
        q.type = SDL_QUIT;
        if (SDL_PushEvent(&q) == 1) quitPushed = true;
        else std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!quitPushed) ed.requestQuit(true);
    raw.release();
    return quitPushed;
}

// Registra las solicitudes que llegan desde el run loop. No entrega resultados:
// la prueba de foco solo verifica el disparo de la inspección, no el diff Git.
class RecordingGitInspector : public IGitInspector {
public:
    void request(int, std::string path, uint64_t generation) override {
        ++requestCount;
        lastPath = std::move(path);
        lastGeneration = generation;
    }

    void forget(std::string) override {}

    std::vector<GitInspectResult> takeCompleted() override { return {}; }

    bool busy() const override { return false; }

    int requestCount = 0;
    std::string lastPath;
    uint64_t lastGeneration = 0;
};

}  // namespace

// SDL_MOUSEBUTTONDOWN + SDL_MOUSEMOTION sobre el pulgar del scrollbar en el MODO LISTA
// (FileBrowser / load / save-as): el drag por click en el thumb debe
// el drag por click en el thumb debe mover el scroll del listado y el render posterior debe reflejarlo.
TEST(guiloop_scrollbar_drag_list_mueve_scroll) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyDrivers env;
    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));

    h.ed->state_ = State::FileBrowser;
    h.ed->getActiveBufferForTesting().viewport.height = 5;
    h.ed->fileBrowser.entries_.clear();
    for (int i = 0; i < 20; ++i) {
        FileBrowserEntry e;
        e.name = "f" + std::to_string(i);
        e.isDirectory = false;
        e.fullPath = "/tmp/" + e.name;
        h.ed->fileBrowser.entries_.push_back(e);
    }
    h.ed->fileBrowser.index_ = 0;
    h.ed->fileBrowser.scroll_ = 0;

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);

    int lastRender = -1;
    int stable = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int rcNow = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && rcNow == lastRender) {
            if (++stable >= 10) idle = true;
        } else {
            stable = 0;
        }
        lastRender = rcNow;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);
    if (!idle) return;

    raw->arm();
    if (!raw->waitBlocked()) return;

    h.ed->getActiveBufferForTesting().viewport.height = 5;
    h.loop->syncScrollbarInfo();
    h.ed->renderFrame();

    const Layout layout = h.gui->lastLayout();
    const GuiPixelRect track = h.gui->scrollbarTrackRect(layout);
    const GuiPixelRect thumb = h.gui->scrollbarThumbRect(layout);
    const GuiPixelRect hit = h.gui->scrollbarHitRect(layout);
    const GuiScrollInfo si = h.gui->scrollInfo();

    CHECK(track.valid);
    CHECK(thumb.valid);
    CHECK(si.total > si.visible);
    CHECK(h.ed->getStateForTesting() == State::FileBrowser);
    CHECK(hit.valid);
    if (!track.valid || !thumb.valid || !hit.valid) return;

    int winW = 0, winH = 0, outW = 0, outH = 0;
    SDL_Window* win = static_cast<SDL_Window*>(h.loop->sdlWinForTesting());
    auto ren = SDL_GetRenderer(win);
    SDL_GetWindowSize(win, &winW, &winH);
    SDL_GetRendererOutputSize(ren, &outW, &outH);
    auto toWinX = [&](int px) { return (px * winW) / std::max(1, outW); };
    auto toWinY = [&](int px) { return (px * winH) / std::max(1, outH); };

    const int dragX = thumb.x + thumb.w / 2;
    const int dragStartY = thumb.y + thumb.h / 2;
    const int dragEndY = track.y + track.h - 1;

    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEBUTTONDOWN;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.state = SDL_PRESSED;
        ev.button.x = toWinX(dragX);
        ev.button.y = toWinY(dragStartY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEMOTION;
        ev.motion.state = SDL_BUTTON_LMASK;
        ev.motion.x = toWinX(dragX);
        ev.motion.y = toWinY(dragEndY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEBUTTONUP;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.state = SDL_RELEASED;
        ev.button.x = toWinX(dragX);
        ev.button.y = toWinY(dragEndY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event ev{};
        ev.type = SDL_WINDOWEVENT;
        ev.window.event = SDL_WINDOWEVENT_EXPOSED;
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event quit{};
        quit.type = SDL_QUIT;
        CHECK(SDL_PushEvent(&quit) == 1);
    }

    raw->release();
    runner.join();
    closer.dismiss();
    CHECK(rc == 0);
    CHECK(h.ed->fileBrowser.scroll_ > 0);

    const GuiScrollInfo siAfter = h.gui->scrollInfo();
    // El drag movio el scroll del modo lista (top del scrollbar > 0).
    CHECK(siAfter.top > 0);
}
#endif

// Igual que el anterior pero en modo SaveAsFileBrowser (guardar como):
// SaveAs comparte implementacion con FileBrowser 
// (mismo scroll_ y mismo moveListScroll), 
// y el drag del thumb debe mover el scroll del listado.
TEST(guiloop_scrollbar_drag_saveas_mueve_scroll) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyDrivers env;
    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));

    h.ed->state_ = State::SaveAsFileBrowser;
    h.ed->getActiveBufferForTesting().viewport.height = 5;
    h.ed->fileBrowser.entries_.clear();
    for (int i = 0; i < 20; ++i) {
        FileBrowserEntry e;
        e.name = "f" + std::to_string(i);
        e.isDirectory = false;
        e.fullPath = "/tmp/" + e.name;
        h.ed->fileBrowser.entries_.push_back(e);
    }
    h.ed->fileBrowser.index_ = 0;
    h.ed->fileBrowser.scroll_ = 0;
    h.ed->saveAsFileName_ = "";

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);

    int lastRender = -1;
    int stable = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int rcNow = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && rcNow == lastRender) {
            if (++stable >= 10) idle = true;
        } else {
            stable = 0;
        }
        lastRender = rcNow;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);
    if (!idle) return;

    raw->arm();
    if (!raw->waitBlocked()) return;

    h.ed->getActiveBufferForTesting().viewport.height = 5;
    h.loop->syncScrollbarInfo();
    h.ed->renderFrame();

    const Layout layout = h.gui->lastLayout();
    const GuiPixelRect track = h.gui->scrollbarTrackRect(layout);
    const GuiPixelRect thumb = h.gui->scrollbarThumbRect(layout);
    const GuiPixelRect hit = h.gui->scrollbarHitRect(layout);
    const GuiScrollInfo si = h.gui->scrollInfo();
    CHECK(track.valid);
    CHECK(thumb.valid);
    CHECK(si.total > si.visible);
    CHECK(h.ed->getStateForTesting() == State::SaveAsFileBrowser);
    CHECK(hit.valid);

    if (!track.valid || !thumb.valid || !hit.valid) return;

    int winW = 0, winH = 0, outW = 0, outH = 0;
    SDL_Window* win = static_cast<SDL_Window*>(h.loop->sdlWinForTesting());
    auto ren = SDL_GetRenderer(win);
    SDL_GetWindowSize(win, &winW, &winH);
    SDL_GetRendererOutputSize(ren, &outW, &outH);
    auto toWinX = [&](int px) { return (px * winW) / std::max(1, outW); };
    auto toWinY = [&](int px) { return (px * winH) / std::max(1, outH); };

    const int dragX = thumb.x + thumb.w / 2;
    const int dragStartY = thumb.y + thumb.h / 2;
    const int dragEndY = track.y + track.h - 1;

    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEBUTTONDOWN;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.state = SDL_PRESSED;
        ev.button.x = toWinX(dragX);
        ev.button.y = toWinY(dragStartY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEMOTION;
        ev.motion.state = SDL_BUTTON_LMASK;
        ev.motion.x = toWinX(dragX);
        ev.motion.y = toWinY(dragEndY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEBUTTONUP;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.state = SDL_RELEASED;
        ev.button.x = toWinX(dragX);
        ev.button.y = toWinY(dragEndY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event ev{};
        ev.type = SDL_WINDOWEVENT;
        ev.window.event = SDL_WINDOWEVENT_EXPOSED;
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event quit{};
        quit.type = SDL_QUIT;
        CHECK(SDL_PushEvent(&quit) == 1);
    }
    raw->release();

    runner.join();
    closer.dismiss();
    CHECK(rc == 0);
    CHECK(h.ed->fileBrowser.scroll_ > 0);

    const GuiScrollInfo siAfter = h.gui->scrollInfo();
    // El drag movio el scroll del modo lista (top del scrollbar > 0).
    CHECK(siAfter.top > 0);
}
#endif

// Igual que el anterior pero en modo BufferSelector (selector de buffers):
// moveListScroll() escribe bufferSelectorScroll_ (no index_)
// y el drag del thumb debe mover el scroll del listado del selector.
TEST(guiloop_scrollbar_drag_bufferselector_mueve_scroll) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyDrivers env;
    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));

    h.ed->state_ = State::BufferSelector;
    h.ed->getActiveBufferForTesting().viewport.height = 5;
    for (int i = 0; i < 20; ++i) {
        h.ed->buffers.createBuffer(5, 80);
    }
    h.ed->bufferSelectorIndex_ = 0;
    h.ed->bufferSelectorScroll_ = 0;

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);

    int lastRender = -1;
    int stable = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int rcNow = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && rcNow == lastRender) {
            if (++stable >= 10) idle = true;
        } else {
            stable = 0;
        }
        lastRender = rcNow;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);
    if (!idle) return;

    raw->arm();
    if (!raw->waitBlocked()) return;

    h.ed->getActiveBufferForTesting().viewport.height = 5;
    h.loop->syncScrollbarInfo();
    h.ed->renderFrame();

    const Layout layout = h.gui->lastLayout();
    const GuiPixelRect track = h.gui->scrollbarTrackRect(layout);
    const GuiPixelRect thumb = h.gui->scrollbarThumbRect(layout);
    const GuiPixelRect hit = h.gui->scrollbarHitRect(layout);
    const GuiScrollInfo si = h.gui->scrollInfo();
    CHECK(track.valid);
    CHECK(thumb.valid);
    CHECK(si.total > si.visible);
    CHECK(h.ed->getStateForTesting() == State::BufferSelector);
    CHECK(hit.valid);

    if (!track.valid || !thumb.valid || !hit.valid) return;

    int winW = 0, winH = 0, outW = 0, outH = 0;
    SDL_Window* win = static_cast<SDL_Window*>(h.loop->sdlWinForTesting());
    auto ren = SDL_GetRenderer(win);
    SDL_GetWindowSize(win, &winW, &winH);
    SDL_GetRendererOutputSize(ren, &outW, &outH);
    auto toWinX = [&](int px) { return (px * winW) / std::max(1, outW); };
    auto toWinY = [&](int px) { return (px * winH) / std::max(1, outH); };

    const int dragX = thumb.x + thumb.w / 2;
    const int dragStartY = thumb.y + thumb.h / 2;
    const int dragEndY = track.y + track.h - 1;

    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEBUTTONDOWN;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.state = SDL_PRESSED;
        ev.button.x = toWinX(dragX);
        ev.button.y = toWinY(dragStartY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEMOTION;
        ev.motion.state = SDL_BUTTON_LMASK;
        ev.motion.x = toWinX(dragX);
        ev.motion.y = toWinY(dragEndY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEBUTTONUP;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.state = SDL_RELEASED;
        ev.button.x = toWinX(dragX);
        ev.button.y = toWinY(dragEndY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event ev{};
        ev.type = SDL_WINDOWEVENT;
        ev.window.event = SDL_WINDOWEVENT_EXPOSED;
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event quit{};
        quit.type = SDL_QUIT;
        CHECK(SDL_PushEvent(&quit) == 1);
    }
    raw->release();

    runner.join();
    closer.dismiss();
    CHECK(rc == 0);
    CHECK(h.ed->bufferSelectorScroll_ > 0);

    const GuiScrollInfo siAfter = h.gui->scrollInfo();
    // El drag movio el scroll del modo lista (top del scrollbar > 0).
    CHECK(siAfter.top > 0);
}
#endif

TEST(guiloop_idle_sirve_watcher_con_actividad_continua) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;

    auto watcher = std::make_unique<CountingWatcher>();
    CountingWatcher* rawWatcher = watcher.get();
    Harness h = makeHarness(std::move(watcher));
    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer({}, runner);

    // Compuerta observable: 
    // el loop está vivo y sirviendo (primer servicio del watcher) antes de inundar. 
    // Acotada: si el video nunca inicia, run() ya devolvió 1 y el join no cuelga.
    bool ready = false;
    for (int i = 0; i < 300 && !ready; ++i) {
        ready = rawWatcher->pollCount.load() >= 1;
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    CHECK(ready);

    // Flood SOSTENIDO a toda máquina (sin lotes ni pausas): 
    // el productor supera al drenado (push ~ns vs drenado con reloj+switch por evento),
    // así la cola permanece no vacía y el loop no vuelve a la espera en toda la ventana.
    // Duración >> periodicidad (30ms) a propósito:
    // no depende del costo por evento de cada máquina. 
    // Los drops por cola llena no importan 
    // (la cola sigue no vacía, que es lo que fuerza el camino de drenado).
    const auto floodStart = clk::now();
    const auto floodEndTarget = floodStart + std::chrono::milliseconds(300);
    long pushed = 0;
    while (clk::now() < floodEndTarget) {
        SDL_Event ev{};
        ev.type = SDL_MOUSEMOTION;  // sin botón: se drena sin renderizar
        SDL_PushEvent(&ev);
        ++pushed;
    }
    const auto floodEnd = clk::now();
    CHECK(pushed > 1000);

    // Cierre con reintentos (la cola puede estar llena justo al terminar).
    bool quitPushed = false;
    for (int i = 0; i < 500 && !quitPushed; ++i) {
        SDL_Event q{};
        q.type = SDL_QUIT;
        if (SDL_PushEvent(&q) == 1) quitPushed = true;
        else std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(quitPushed);

    runner.join();
    closer.dismiss();
    CHECK(rc == 0);
    // Servicios estrictamente DENTRO de la ventana de flood
    // (se excluyen el de arranque anterior y los de la cola de salida posterior)
    // con ~10 períodos de 30ms en 300ms se esperan ~10 se exigen 2 por margen.
    std::vector<clk::time_point> inside;
    for (const auto& t : rawWatcher->serviceTimes)
        if (t > floodStart && t < floodEnd) inside.push_back(t);
    CHECK(inside.size() >= 2);

    // Postergación acotada DURANTE la actividad: 
    // ningún gap entre servicios consecutivos dentro de la ventana supera 5× la periodicidad. 
    // Sin el servicio dentro del drenado, un drenado gigante pospondría el polling toda la ventana
    // (gap ~300ms) y este bound lo cazaría.
    auto maxGap = std::chrono::milliseconds(0);
    for (size_t i = 1; i < inside.size(); ++i)
        maxGap = std::max(maxGap, std::chrono::duration_cast<std::chrono::milliseconds>(inside[i] - inside[i - 1]));
    CHECK(maxGap < std::chrono::milliseconds(150));
}

// el cursor se mueve por un evento SDL real antes del vencimiento del blink 
// (segundo camino de despertar: handleSdlEvent).
// El render del evento debe resetear el ancla: 
// la barra vuelve a ON y el deadline siguiente se calcula desde la nueva ancla.
TEST(guiloop_idle_evento_sdl_mueve_cursor_reinicia_blink) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;

    auto watcher = std::make_unique<CountingWatcher>();
    CountingWatcher* rawWatcher = watcher.get();
    Harness h = makeHarness(std::move(watcher));

    // Archivo real con contenido 
    // (sin modificar: el QUIT final debe ser aceptado) 
    // para que la flecha tenga a dónde moverse.
    testfw::TempFile tmp;
    tmp.write("hello\n");
    CHECK(h.ed->loadIntoActiveBuffer(tmp.path));
    h.ed->handleEvent(insertCharEv("i"));  // Interaccion: Bar, cursor (0,0)
    GuiRenderer* gui = h.gui;
    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer({}, runner);

    // Compuerta: primer servicio del loop 
    // (ocurre tras el primer render, que fija el ancla inicial). 
    // Así los 800ms siguientes miden fase real, sin depender de la velocidad de init. 
    // Acotada y no fatal: si el video nunca inicia, run() ya devolvió 1 y el join no cuelga.
    bool ready = false;
    for (int i = 0; i < 300 && !ready; ++i) {
        ready = rawWatcher->pollCount.load() >= 1;
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    CHECK(ready);

    // Espera a que la fase inicial quede OFF 
    // (800ms >> medio período de 530ms desde el primer render): 
    // así el reseteo del ancla es distinguible (sin él, la fase seguiría OFF).
    std::this_thread::sleep_for(std::chrono::milliseconds(800));

    // SDL_KEYDOWN real (flecha derecha): 
    // mueve el cursor una celda a la derecha SIN modificar el buffer 
    // (un InsertChar marcaría modified y el QUIT posterior sería correctamente rechazado, colgando el join).
    const auto tPush = clk::now();
    {
        SDL_Event ev{};
        ev.type = SDL_KEYDOWN;
        ev.key.keysym.sym = SDLK_RIGHT;
        ev.key.keysym.mod = KMOD_NONE;
        ev.key.state = SDL_PRESSED;
        ev.key.repeat = 0;
        SDL_PushEvent(&ev);
    }
    SDL_Event quit{};
    quit.type = SDL_QUIT;
    SDL_PushEvent(&quit);
    runner.join();
    closer.dismiss();

    CHECK(rc == 0);
    // El cursor se movió por el evento SDL 
    // (coords de contenido: la celda de pantalla suma el gutter, por eso no se afirma contra ella).
    CHECK(gui->lastCursor().shape == FrameCursorShape::Bar);
    CHECK(gui->lastCursor().visible);
    CHECK(h.ed->getActiveBufferForTesting().cursor.col == 1);
    // El ancla se reseteó al moverse: 
    // fase ON aunque el reloj de la fase anterior estaba en OFF. 
    // cursorShown() usa el último tiempo inyectado
    // (el del render del evento), así que es determinista, sin relojes.
    CHECK(gui->cursorShown());
    // El deadline siguiente sale de la nueva ancla: consultado 100ms
    // después del push (el evento se procesa en ms), el resto ronda 430+;
    // con el ancla vieja (~850ms atrás) rondaría ~210. Margen 400.
    const auto rest = gui->msUntilBlinkToggle(tPush + std::chrono::milliseconds(100));
    CHECK(rest.has_value());
    CHECK(*rest > 400);
    CHECK(*rest <= 530);
}

TEST(guiloop_idle_quit_limpio) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;

    Harness h = makeHarness();
    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer({}, runner);
    for (int i = 0; i < 200 && !(SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    SDL_Event quit{};
    quit.type = SDL_QUIT;
    SDL_PushEvent(&quit);
    runner.join();
    closer.dismiss();

    CHECK(rc == 0);
}

// Reproduce el lag de AvPág: 
// KEYDOWN + N repeats + KEYUP en un solo lote. 
// El loop aplica todos los eventos (FIFO) pero pinta UNA vez,
// y tras soltar no quedan repeticiones pendientes que muevan la vista.
TEST(guiloop_batch_repeats_un_solo_render_y_sin_movimiento_posterior) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;
    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));
    static constexpr int kLines = 2000;
    std::string content;
    for (int i = 0; i < kLines; ++i)
        content += "linea " + std::to_string(i) + "\n";
    testfw::TempFile tmp;
    tmp.write(content);
    CHECK(h.ed->loadIntoActiveBuffer(tmp.path));

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);

    // Esperar a que el loop haya drenado los eventos de creación de la ventana y esté en reposo
    // (render estable + watcher ya servido);
    // recien ahí se arma la compuerta para no bloquear a mitad del drenado inicial.
    int lastRender = -1;
    int stable = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int rcNow = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && rcNow == lastRender) {
            if (++stable >= 10) idle = true;
        } else {
            stable = 0;
        }
        lastRender = rcNow;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);

    raw->arm();
    const bool blocked = raw->waitBlocked();
    CHECK(blocked);

    if (!blocked) return;
    const int base = h.gui->renderCount.load();
    const int hgt = h.ed->getActiveBufferForTesting().viewport.height;
    CHECK(hgt > 0);
    CHECK(hgt < kLines);

    // Referencia secuencial: 
    // mismo documento y misma geometría, procesando
    // los AvPág uno a uno con la semántica real del Editor.
    // La expectativa no reimplementa la fórmula de applyPage; solo verifica que el lote
    // produce el mismo estado que el manejo secuencial
    constexpr int kPageDowns = 5;
    Harness ref = makeHarness();
    CHECK(ref.ed->loadIntoActiveBuffer(tmp.path));

    {
        Buffer& rb = ref.ed->getActiveBufferForTesting();
        const Buffer& lb = h.ed->getActiveBufferForTesting();
        rb.viewport.height = lb.viewport.height;
        rb.viewport.width = lb.viewport.width;
        rb.viewport.top = lb.viewport.top;
        rb.viewport.left = lb.viewport.left;
        rb.cursor.line = lb.cursor.line;
        rb.cursor.col = lb.cursor.col;
    }
    InputEvent pageDown;
    pageDown.type = InputEventType::PageDown;
    for (int i = 0; i < kPageDowns; ++i)
        ref.ed->processEventForTesting(pageDown);
    const int expectedTop = ref.ed->getActiveBufferForTesting().viewport.top;
    const int expectedCursor = ref.ed->getActiveBufferForTesting().cursor.line;
    const size_t samplesBefore = h.gui->cursorSamples().size();

    auto pushKeyDown = [](SDL_Keycode sym, bool repeat) {
        SDL_Event ev{};
        ev.type = SDL_KEYDOWN;
        ev.key.keysym.sym = sym;
        ev.key.keysym.mod = KMOD_NONE;
        ev.key.state = SDL_PRESSED;
        ev.key.repeat = repeat ? 1 : 0;
        CHECK(SDL_PushEvent(&ev) == 1);
    };
    pushKeyDown(SDLK_PAGEDOWN, false);
    for (int i = 1; i < kPageDowns; ++i) pushKeyDown(SDLK_PAGEDOWN, true);

    SDL_Event up{};
    up.type = SDL_KEYUP;
    up.key.keysym.sym = SDLK_PAGEDOWN;
    up.key.state = SDL_RELEASED;
    CHECK(SDL_PushEvent(&up) == 1);
    raw->release();

    bool rendered = false;
    for (int i = 0; i < 300 && !rendered; ++i) {
        rendered = h.gui->renderCount.load() > base;
        if (!rendered) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(rendered);

    // Dejar terminar el render (el contador sube al inicio del frame).
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(h.ed->getActiveBufferForTesting().viewport.top == expectedTop);
    CHECK(h.ed->getActiveBufferForTesting().cursor.line == expectedCursor);

    // La compuerta garantiza que la cola estaba vacía y que lo único
    // encolado es el lote de teclas: 
    // cualquier render posterior es de este lote.
    // Se exige UN render y UNA muestra, y que esa muestra ya tenga el estado final
    // (ningún frame intermedio).
    CHECK(h.gui->renderCount.load() == base + 1);

    const auto samples = h.gui->cursorSamples();
    CHECK(samples.size() == samplesBefore + 1);

    if (samples.size() == samplesBefore + 1)
        CHECK(samples.back() == std::make_pair(expectedCursor, expectedTop));
    // Sin eventos pendientes: ni renders ni movimiento adicionales.
    const int settled = h.gui->renderCount.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK(h.gui->renderCount.load() == settled);
    CHECK(h.ed->getActiveBufferForTesting().viewport.top == expectedTop);
    CHECK(h.ed->getActiveBufferForTesting().cursor.line == expectedCursor);

    bool quitPushed = false;
    for (int i = 0; i < 500 && !quitPushed; ++i) {
        SDL_Event q{};
        q.type = SDL_QUIT;
        if (SDL_PushEvent(&q) == 1) quitPushed = true;
        else std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(quitPushed);

    runner.join();
    closer.dismiss();
    CHECK(rc == 0);
}

// KEYUP (y repeats) llegan DESPUÉS del primer render, en un lote posterior:
// (a) que cada lote se pinta una vez, 
// (b) que el render del primer lote NO vio las repeticiones, y 
// (c) que tras el lote final no queda movimiento residual y la latencia desde el KEYUP está acotada.
TEST(guiloop_batch_keyup_en_lote_posterior_se_estabiliza) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;

    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));
    static constexpr int kLines = 2000;
    std::string content;
    for (int i = 0; i < kLines; ++i)
        content += "linea " + std::to_string(i) + "\n";
    testfw::TempFile tmp;
    tmp.write(content);
    CHECK(h.ed->loadIntoActiveBuffer(tmp.path));

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);
    int lastRender = -1;
    int stableCount = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int rcNow = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && rcNow == lastRender) {
            if (++stableCount >= 10) idle = true;
        } else {
            stableCount = 0;
        }
        lastRender = rcNow;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);

    raw->arm();
    const bool blocked = raw->waitBlocked();
    CHECK(blocked);

    if (!blocked) return;
    const int base = h.gui->renderCount.load();
    const size_t samplesBefore = h.gui->cursorSamples().size();
    const int hgt = h.ed->getActiveBufferForTesting().viewport.height;
    CHECK(hgt > 0);
    CHECK(hgt < kLines);

    constexpr int kRepeats = 4;
    // Referencia secuencial: 
    // (lote 1) y luego una más por cada repetición 
    // (lote 2), con la semántica real del Editor.
    Harness ref = makeHarness();
    CHECK(ref.ed->loadIntoActiveBuffer(tmp.path));

    {
        Buffer& rb = ref.ed->getActiveBufferForTesting();
        const Buffer& lb = h.ed->getActiveBufferForTesting();
        rb.viewport.height = lb.viewport.height;
        rb.viewport.width = lb.viewport.width;
        rb.viewport.top = lb.viewport.top;
        rb.viewport.left = lb.viewport.left;
        rb.cursor.line = lb.cursor.line;
        rb.cursor.col = lb.cursor.col;
    }
    InputEvent pageDown;
    pageDown.type = InputEventType::PageDown;
    ref.ed->processEventForTesting(pageDown);
    const std::pair<int, int> expectedFirst{
        ref.ed->getActiveBufferForTesting().cursor.line,
        ref.ed->getActiveBufferForTesting().viewport.top
    };
    for (int i = 0; i < kRepeats; ++i)
        ref.ed->processEventForTesting(pageDown);
    const std::pair<int, int> expectedAll{
        ref.ed->getActiveBufferForTesting().cursor.line,
        ref.ed->getActiveBufferForTesting().viewport.top
    };

    auto pushKeyDown = [](SDL_Keycode sym, bool repeat) {
        SDL_Event ev{};
        ev.type = SDL_KEYDOWN;
        ev.key.keysym.sym = sym;
        ev.key.keysym.mod = KMOD_NONE;
        ev.key.state = SDL_PRESSED;
        ev.key.repeat = repeat ? 1 : 0;
        CHECK(SDL_PushEvent(&ev) == 1);
    };
    // Lote 1: solo el KEYDOWN inicial.
    pushKeyDown(SDLK_PAGEDOWN, false);
    raw->release();
    bool firstRender = false;
    for (int i = 0; i < 300 && !firstRender; ++i) {
        firstRender = h.gui->renderCount.load() > base;
        if (!firstRender) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(firstRender);

    if (!firstRender) return;
    // Lote 2: los repeats y el KEYUP llegan mientras el loop pinta el lote 1.
    for (int i = 0; i < kRepeats; ++i) pushKeyDown(SDLK_PAGEDOWN, true);
    SDL_Event up{};
    up.type = SDL_KEYUP;
    up.key.keysym.sym = SDLK_PAGEDOWN;
    up.key.state = SDL_RELEASED;
    CHECK(SDL_PushEvent(&up) == 1);

    const auto tKeyUp = clk::now();
    bool settledAll = false;
    for (int i = 0; i < 1000 && !settledAll; ++i) {
        const Buffer& lb = h.ed->getActiveBufferForTesting();
        settledAll = h.gui->renderCount.load() > base + 1 &&
                     lb.cursor.line == expectedAll.first &&
                     lb.viewport.top == expectedAll.second;
        if (!settledAll)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    const auto tStable = clk::now();
    CHECK(settledAll);

    // Un render por lote: el del KEYDOWN inicial y el de repeats+KEYUP.
    CHECK(h.gui->renderCount.load() == base + 2);

    const auto samples = h.gui->cursorSamples();
    CHECK(samples.size() == samplesBefore + 2);
    if (samples.size() == samplesBefore + 2) {
        // El primer render NO vio las repeticiones (lote posterior).
        CHECK(samples[samplesBefore] == expectedFirst);
        CHECK(samples[samplesBefore + 1] == expectedAll);
    }
    // Sin movimiento residual tras el lote que contiene el KEYUP.
    const int settledRenders = h.gui->renderCount.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK(h.gui->renderCount.load() == settledRenders);
    CHECK(h.ed->getActiveBufferForTesting().cursor.line == expectedAll.first);
    CHECK(h.ed->getActiveBufferForTesting().viewport.top == expectedAll.second);
    // Latencia acotada desde el KEYUP hasta la estabilización.
    CHECK(tStable - tKeyUp < std::chrono::milliseconds(1000));

    bool quitPushed = false;
    for (int i = 0; i < 500 && !quitPushed; ++i) {
        SDL_Event q{};
        q.type = SDL_QUIT;
        if (SDL_PushEvent(&q) == 1) quitPushed = true;
        else std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(quitPushed);

    runner.join();
    closer.dismiss();
    CHECK(rc == 0);
}

// AvPág + RePág en el MISMO lote: la celda final es igual a la inicial, pero hubo actividad intermedia. 
// El render debe resetear el ancla (Bar ON) aunque el renderer no vea cambio de celda.
TEST(guiloop_batch_cursor_vuelve_al_origen_resetea_blink) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;

    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));
    std::string content;
    for (int i = 0; i < 200; ++i)
        content += "linea " + std::to_string(i) + "\n";
    testfw::TempFile tmp;
    tmp.write(content);
    CHECK(h.ed->loadIntoActiveBuffer(tmp.path));

    h.ed->executeCommand("navegacion.interaccion");  // Bar sin modificar
    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);

    // Esperar a que el loop haya drenado los eventos de creación de la
    // ventana y esté en reposo (render estable + watcher ya servido)
    // recien ahí se arma la compuerta para no bloquear a mitad del drenado inicial.
    int lastRender = -1;
    int stable = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int rcNow = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && rcNow == lastRender) {
            if (++stable >= 10) idle = true;
        } else {
            stable = 0;
        }
        lastRender = rcNow;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);

    raw->arm();
    const bool blocked = raw->waitBlocked();
    CHECK(blocked);

    if (!blocked) return;
    CHECK(h.gui->lastCursor().shape == FrameCursorShape::Bar);

    const int base = h.gui->renderCount.load();
    const int top0 = h.ed->getActiveBufferForTesting().viewport.top;
    const int cursor0 = h.ed->getActiveBufferForTesting().cursor.line;
    const int hgt = h.ed->getActiveBufferForTesting().viewport.height;
    CHECK(hgt > 0);

    // Llevar la fase a OFF de forma determinista: 
    // el loop está bloqueado, así que se inyecta el reloj sin render y se espera el cambio de fase.
    // (Un sleep fijo no sirve: el ancla puede tener una edad arbitraria por los renders idle previos.)
    for (int i = 0; i < 200 && h.gui->blinkPhaseOn(); ++i) {
        h.gui->setBlinkNow(clk::now());
        if (h.gui->blinkPhaseOn())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(!h.gui->blinkPhaseOn());

    auto push = [](SDL_Keycode sym) {
        SDL_Event ev{};
        ev.type = SDL_KEYDOWN;
        ev.key.keysym.sym = sym;
        ev.key.keysym.mod = KMOD_NONE;
        ev.key.state = SDL_PRESSED;
        ev.key.repeat = 0;
        CHECK(SDL_PushEvent(&ev) == 1);
    };
    push(SDLK_PAGEDOWN);
    push(SDLK_PAGEUP);
    raw->release();

    bool rendered = false;
    for (int i = 0; i < 300 && !rendered; ++i) {
        rendered = h.gui->renderCount.load() > base;
        if (!rendered) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(rendered);

    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(h.ed->getActiveBufferForTesting().viewport.top == top0);
    CHECK(h.ed->getActiveBufferForTesting().cursor.line == cursor0);

    // El AvPág intermedio no se renderizó: 
    // todos los samples tienen el cursor en la posición original 
    // (el lote se aplicó completo).
    for (const auto& sample : h.gui->cursorSamples()) {
        CHECK(sample.first == cursor0);
    }
    // Sin la actividad intermedia el ancla seguiría en el primer render y
    // la fase continuaría OFF.
    CHECK(h.gui->cursorShown());

    const auto rest = h.gui->msUntilBlinkToggle(clk::now());
    CHECK(rest.has_value());
    CHECK(*rest > 300);

    bool quitPushed = false;
    for (int i = 0; i < 500 && !quitPushed; ++i) {
        SDL_Event q{};
        q.type = SDL_QUIT;
        if (SDL_PushEvent(&q) == 1) quitPushed = true;
        else std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(quitPushed);
    runner.join();
    closer.dismiss();
    CHECK(rc == 0);
}

// Lote grande con render pedido: 
// con el tope de tiempo se pinta más de una vez ANTES de haber procesado todo 
// (sin tope habría un único render al final). 
// El hook de tests acorta el tope para que la prueba no dependa del costo por evento de la máquina; 
// el orden FIFO se verifica por el cursor final.
TEST(guiloop_batch_tope_de_tiempo_evita_inanicion) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;

    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));
    static constexpr int kEvents = 60000;
    std::string content(kEvents + 100, 'a');
    content += "\n";
    testfw::TempFile tmp;
    tmp.write(content);
    CHECK(h.ed->loadIntoActiveBuffer(tmp.path));

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);
    int lastRender = -1, stable = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int r = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && r == lastRender) {
            if (++stable >= 10) idle = true;
        } else {
            stable = 0;
        }
        lastRender = r;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);

    raw->arm();
    const bool blocked = raw->waitBlocked();
    CHECK(blocked);

    if (!blocked) return;
    MaxBatchMsGuard batchCap(5);
    const int base = h.gui->renderCount.load();
    for (int i = 0; i < kEvents; ++i) {
        SDL_Event ev{};
        ev.type = SDL_KEYDOWN;
        ev.key.keysym.sym = SDLK_RIGHT;
        ev.key.keysym.mod = KMOD_NONE;
        ev.key.state = SDL_PRESSED;
        ev.key.repeat = 0;
        CHECK(SDL_PushEvent(&ev) == 1);
    }
    raw->release();

    bool done = false;
    for (int i = 0; i < 2000 && !done; ++i) {
        done = h.ed->getActiveBufferForTesting().cursor.col == kEvents;
        if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const int renders = h.gui->renderCount.load() - base;
    CHECK(done);
    CHECK(renders >= 2);
    CHECK(h.ed->getActiveBufferForTesting().cursor.col == kEvents);

    bool quitPushed = false;
    for (int i = 0; i < 500 && !quitPushed; ++i) {
        SDL_Event q{};
        q.type = SDL_QUIT;
        if (SDL_PushEvent(&q) == 1) quitPushed = true;
        else std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(quitPushed);

    runner.join();
    closer.dismiss();
    CHECK(rc == 0);
}

// Ctrl+K repetido NO debe alternar/cancelar el prefijo:
// la repeticion se filtra en el keymap (Prefix no es repetible).
// El SDL_QUIT va detrás en la misma cola FIFO:
// si los dos Ctrl+K se procesaran, el segundo
// cancelaría el prefijo y el estado final sería Navegacion.
TEST(guiloop_ctrl_k_repetido_no_cancela_prefix) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;

    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);

    int lastRender = -1, stable = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int r = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && r == lastRender) {
            if (++stable >= 10) idle = true;
        } else {
            stable = 0;
        }
        lastRender = r;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);

    raw->arm();
    const bool blocked = raw->waitBlocked();
    CHECK(blocked);

    if (!blocked) return;
    auto pushCtrlK = [](bool repeat) {
        SDL_Event ev{};
        ev.type = SDL_KEYDOWN;
        ev.key.keysym.sym = SDLK_k;
        ev.key.keysym.mod = KMOD_CTRL;
        ev.key.state = SDL_PRESSED;
        ev.key.repeat = repeat ? 1 : 0;
        CHECK(SDL_PushEvent(&ev) == 1);
    };
    pushCtrlK(false);
    pushCtrlK(true);
    const bool quitPushed = pushQuitOrForceStop(*raw, *h.ed);
    runner.join();
    closer.dismiss();
    CHECK(rc == 0);
    CHECK(quitPushed);
    CHECK_EQ(static_cast<int>(h.ed->cursorViewSnapshot().state), static_cast<int>(State::Prefix));
}

// Regresión: 
// en Interaccion cada SDL_KEYDOWN de Enter con repeat=1 debe insertar una fila 
// (el keymap recibe allowRepeatedNewline=true desde GuiRunLoop). 
// Sin esa excepción contextual los repetidos se descartaban y mantener Enter en la última fila no avanzaba.
TEST(guiloop_enter_repetido_inserta_filas) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;

    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));
    auto& b = h.ed->getActiveBufferForTesting();
    b.document.restore(std::vector<std::string>{"a", "b", "c"});
    b.cursor.line = 2;  // última fila
    b.cursor.col = 0;
    b.viewport.top = 0;
    h.ed->handleEvent(insertCharEv("i"));  // Navegacion -> Interaccion
    const int baseLines = b.document.lineCount();

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);

    // Compuerta: el loop está vivo y en espera antes de encolar el lote.
    int lastRender = -1, stable = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int r = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && r == lastRender) {
            if (++stable >= 10) idle = true;
        } else {
            stable = 0;
        }
        lastRender = r;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);

    raw->arm();
    const bool blocked = raw->waitBlocked();
    CHECK(blocked);

    if (!blocked) return;
    constexpr int kRepeats = 6;
    auto pushEnter = [](bool repeat) {
        SDL_Event ev{};
        ev.type = SDL_KEYDOWN;
        ev.key.keysym.sym = SDLK_RETURN;
        ev.key.keysym.mod = KMOD_NONE;
        ev.key.state = SDL_PRESSED;
        ev.key.repeat = repeat ? 1 : 0;
        CHECK(SDL_PushEvent(&ev) == 1);
    };
    const int baseRenders = h.gui->renderCount.load();
    pushEnter(false);
    for (int i = 0; i < kRepeats; ++i) pushEnter(true);
    raw->release();

    // El render del lote confirma que el loop drenó y aplicó TODOS los Enter encolados
    // Recién después se rearma la compuerta;
    // cuando vuelve a bloquear, el loop ya terminó el render y no toca el Editor.
    // Desde ese punto el hilo del test puede leer/escribir el Buffer sin carreras.
    bool rendered = false;
    for (int i = 0; i < 2000 && !rendered; ++i) {
        rendered = h.gui->renderCount.load() > baseRenders;
        if (!rendered) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(rendered);

    if (!rendered) return;
    raw->rearm();
    const bool blockedAfterBatch = raw->waitBlocked();
    CHECK(blockedAfterBatch);

    if (!blockedAfterBatch) return;
    const int expected = baseLines + kRepeats + 1;

    // El buffer quedó modificado: limpiar con el loop detenido para que
    // SDL_QUIT cierre sin prompt de "archivos sin guardar". 
    // No se lee el Buffer acá: 
    // los valores se verifican tras el join, usando lo que capturó el renderer en el hilo del loop.
    b.modified = false;
    const bool quitPushed = pushQuitOrForceStop(*raw, *h.ed);
    runner.join();
    closer.dismiss();
    CHECK(rc == 0);
    CHECK(quitPushed);

    // Join garantiza que el loop dejó de tocar el Editor:
    // recien ahora se comprueba el estado capturado en el último render del lote.
    CHECK_EQ(h.gui->lastDocLineCount.load(), expected);
    const auto samples = h.gui->cursorSamples();
    CHECK(!samples.empty());
    if (!samples.empty()) CHECK_EQ(samples.back().first, expected - 1);
}

// Complemento del caso Interaccion: 
// en FileBrowser Enter confirma "entrar a la carpeta" y el estado sigue siendo FileBrowser. 
// Si los repeats de Enter no se filtraran (allowRepeatedNewline siempre true),
// cada repeticion volveria a confirmar y el explorador terminaria en otro directorio
// Con el contexto correcto solo el Enter inicial (repeat=false) entra a level2.
TEST(guiloop_enter_repetido_en_explorador_no_entra_varias_veces) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;

    testfw::TempDir tmp("/tmp/edit_test_gui_enter_repeat_" + std::to_string(static_cast<long>(::getpid())));
    const std::string level1 = tmp.path + "/level1";
    const std::string level2 = level1 + "/level2";
    std::filesystem::create_directories(level2);

    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));
    auto& b = h.ed->getActiveBufferForTesting();

    // startFileBrowser arranca en el directorio del archivo activo.
    b.filename = level1 + "/seed.txt";
    h.ed->executeCommand("buffer.abrir");
    CHECK_EQ(static_cast<int>(h.ed->getStateForTesting()), static_cast<int>(State::FileBrowser));

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);

    // Compuerta: el loop esta vivo y en espera antes de encolar el lote.
    int lastRender = -1, stable = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int r = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && r == lastRender) {
            if (++stable >= 10) idle = true;
        } else {
            stable = 0;
        }
        lastRender = r;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);

    raw->arm();
    const bool blocked = raw->waitBlocked();
    CHECK(blocked);

    if (!blocked) return;
    auto pushKey = [](SDL_Keycode sym, bool repeat) {
        SDL_Event ev{};
        ev.type = SDL_KEYDOWN;
        ev.key.keysym.sym = sym;
        ev.key.keysym.mod = KMOD_NONE;
        ev.key.state = SDL_PRESSED;
        ev.key.repeat = repeat ? 1 : 0;
        CHECK(SDL_PushEvent(&ev) == 1);
    };

    // level1 contiene ".." (indice 0) y "level2" (indice 1).
    const int baseRenders = h.gui->renderCount.load();
    pushKey(SDLK_DOWN, false);
    pushKey(SDLK_RETURN, false);
    constexpr int kRepeats = 3;
    for (int i = 0; i < kRepeats; ++i) pushKey(SDLK_RETURN, true);
    raw->release();

    bool rendered = false;
    for (int i = 0; i < 2000 && !rendered; ++i) {
        rendered = h.gui->renderCount.load() > baseRenders;
        if (!rendered) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(rendered);

    if (!rendered) return;
    raw->rearm();
    const bool blockedAfterBatch = raw->waitBlocked();
    CHECK(blockedAfterBatch);

    if (!blockedAfterBatch) return;
    const bool quitPushed = pushQuitOrForceStop(*raw, *h.ed);
    runner.join();
    closer.dismiss();
    CHECK(rc == 0);
    CHECK(quitPushed);
    // Join garantiza que el loop dejo de tocar el Editor
    // el ultimo render del explorador confirma que quedo en level2 
    // (no volvio a confirmar).
    CHECK_EQ(h.gui->lastFileListPath(), level2);
    CHECK_EQ(static_cast<int>(h.ed->getStateForTesting()), static_cast<int>(State::FileBrowser));
}

// ---------------------------------------------------------------------------
// SDL_MOUSEMOTION durante arrastre cambia el viewport
// ---------------------------------------------------------------------------

// Este test verifica que un evento SDL_MOUSEMOTION real 
// (con botón izquierdo presionado) 
// durante un arrastre de selección haga avanzar
// el viewport a través del camino completo: 
// SDL -> GuiRunLoop -> Editor::handleEvent(MouseDrag) -> autoscroll.
TEST(guiloop_sdl_mousemotion_durante_arrastre_cambia_viewport) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;

    auto watcher = std::make_unique<NullFileWatcher>();
    Harness h = makeHarness(std::move(watcher));
    h.ed->getActiveBufferForTesting().filename = "test.cpp";  // sin soft-wrap: autoscroll por lineas

    // Documento lo bastante largo para exceder el viewport real.
    std::vector<std::string> lines;
    for (int i = 0; i < 200; ++i) {
        lines.push_back("line " + std::to_string(i));
    }
    h.ed->getActiveBufferForTesting().document.restore(lines);
    h.ed->getActiveBufferForTesting().viewport.top = 0;
    h.ed->getActiveBufferForTesting().viewport.left = 0;
    h.ed->getActiveBufferForTesting().cursor.line = 0;
    h.ed->getActiveBufferForTesting().cursor.col = 0;
    // Entrar en modo Interacción (cursor Bar) para permitir selección
    h.ed->handleEvent(insertCharEv("i"));

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer({}, runner);

    // Esperar a que el video esté inicializado (ventana + renderer creados)
    for (int i = 0; i < 200 && !(SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // Esperar a que haya al menos un render (primer frame completo)
    for (int i = 0; i < 200 && h.gui->renderCount.load() == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // Obtener tamaños de ventana y drawable para convertir coordenadas
    SDL_Window* win = static_cast<SDL_Window*>(h.loop->sdlWinForTesting());
    auto ren = SDL_GetRenderer(win);
    int winW = 0, winH = 0, outW = 0, outH = 0;
    SDL_GetWindowSize(win, &winW, &winH);
    SDL_GetRendererOutputSize(ren, &outW, &outH);
    const int cellW = h.gui->cellW();  // en píxeles del drawable
    const int cellH = h.gui->cellH();  // en píxeles del drawable

    // Convertir celda drawable -> puntos de ventana
    const int cellWPts = (cellW * winW) / std::max(1, outW);
    const int cellHPts = (cellH * winH) / std::max(1, outH);

    // Alto REAL de la barra propia: misma función que usa el loop
    // Un valor fijo (28) deja el press dentro de la barra cuando cellH+10 > 28
    // (cellH=19 => 29) y el fallback de arrastre manual se lo traga.
    const int titleBarH = GuiTitleBar::heightForCell(cellHPts);

    // Dimensiones reales después del primer resize+render
    const auto& buffer = h.ed->getActiveBufferForTesting();
    const int visibleRows = buffer.viewport.height;

    CHECK(visibleRows > 0);
    CHECK(buffer.document.lineCount() > visibleRows);

    // Primera fila fuera del viewport de contenido (chrome/statusbar)
    const int relRowOutside = visibleRows;
    const int yOutside = titleBarH + relRowOutside * cellHPts;

    // Se encolan press + motions + QUIT de una sola vez para que el loop los
    // drene en el mismo lote: mientras la cola tiene eventos no se toma el
    // camino idle y el oráculo de autoscroll (SDL_GetGlobalMouseState) no
    // interviene. Bajo el driver dummy ese oráculo nunca ve el botón
    // apretado, así que un tick idle de por medio desarmaría el gesto como si
    // el release se hubiera perdido; no es lo que este test quiere medir.
    // El QUIT al final permite leer el viewport tras join, sin data race.
    constexpr int kDragMotions = 4;

    // 1. MousePress en la primera fila visible (relRow=0, fila 0).
    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEBUTTONDOWN;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.state = SDL_PRESSED;
        ev.button.x = 4 * cellWPts;              // col 4 en puntos
        ev.button.y = titleBarH + 0 * cellHPts;  // relRow=0
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    // 2. Un SDL_MOUSEMOTION con el izquierdo apretado por cada paso esperado,
    // siempre fuera del contenido (relRow = visibleRows -> chrome inferior).
    for (int i = 0; i < kDragMotions; ++i) {
        SDL_Event ev{};
        ev.type = SDL_MOUSEMOTION;
        ev.motion.state = SDL_BUTTON_LMASK;  // botón izquierdo presionado
        ev.motion.x = 4 * cellWPts;
        ev.motion.y = yOutside;              // fuera por abajo
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event quit{};
        quit.type = SDL_QUIT;
        CHECK(SDL_PushEvent(&quit) == 1);
    }

    runner.join();
    closer.dismiss();
    CHECK(rc == 0);

    // Cada MOUSEMOTION durante el arrastre da un paso de autoscroll por evento:
    // el viewport avanza una línea por evento fuera del contenido.
    const int topAfterDrag = h.ed->getActiveBufferForTesting().viewport.top;
    CHECK(topAfterDrag >= 1);
    CHECK_EQ(topAfterDrag, kDragMotions);
}

// ---------------------------------------------------------------------------
// SDL_MOUSEBUTTONDOWN + SDL_MOUSEMOTION sobre el pulgar del scrollbar
// ---------------------------------------------------------------------------

// El test anterior hace clic lejos de la barra: nunca activa
// scrollbarDragging_. Este apunta al pulgar (geometría real del último
// render) para ejercer la rama del scrollbar del loop y verificar que el
// arrastre por SDL_MOUSEMOTION mueve el viewport y que el render posterior
// ve el valor actualizado.
//
// Usa BlockingWatcher para sincronizar: espera a que el loop esté en
// reposo (primer render completado + watcher servido), arma la compuerta,
// lee la geometría del scrollbar con el loop detenido en pollEvents(),
// encola los eventos de arrastre, libera la compuerta y verifica el
// resultado tras el join. Esto evita la carrera de datos entre
// renderCount (incrementado al inicio de renderScreenDiff) y la
// actualización de lastLayout_.
TEST(guiloop_sdl_scrollbar_drag_cambia_viewport) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;

    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));

    // Documento lo bastante largo para que el scrollbar esté habilitado
    // (total > visible) después del resize del loop.
    std::vector<std::string> lines;
    for (int i = 0; i < 200; ++i) {
        lines.push_back("line " + std::to_string(i));
    }
    h.ed->getActiveBufferForTesting().document.restore(lines);
    h.ed->getActiveBufferForTesting().viewport.top = 0;
    h.ed->getActiveBufferForTesting().viewport.left = 0;
    h.ed->getActiveBufferForTesting().cursor.line = 0;
    h.ed->getActiveBufferForTesting().cursor.col = 0;

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);

    // Esperar a que el loop haya drenado los eventos de creación de la ventana y esté en reposo 
    // (render estable + watcher ya servido).
    int lastRender = -1;
    int stable = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int rcNow = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && rcNow == lastRender) {
            if (++stable >= 10) idle = true;
        } else {
            stable = 0;
        }
        lastRender = rcNow;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);

    // Armar la compuerta: 
    // el loop se bloqueará en pollEvents() y el test
    // puede leer la geometría del scrollbar sin carrera de datos.
    raw->arm();
    const bool blocked = raw->waitBlocked();
    CHECK(blocked);
    if (!blocked) return;

    // Leer geometría con el loop detenido: 
    // lastLayout_ y scrollInfo_ están frescos del último render, y el loop no los va a mutar hasta que se
    // libere la compuerta.
    const Layout layout = h.gui->lastLayout();
    const GuiPixelRect track = h.gui->scrollbarTrackRect(layout);
    const GuiPixelRect thumb = h.gui->scrollbarThumbRect(layout);
    const GuiScrollInfo si = h.gui->scrollInfo();
    CHECK(track.valid);
    CHECK(thumb.valid);
    CHECK(si.total > si.visible);

    if (!track.valid || !thumb.valid) return;

    // Geometría en píxeles del drawable -> puntos de ventana (eventos SDL).
    SDL_Window* win = static_cast<SDL_Window*>(h.loop->sdlWinForTesting());
    auto ren = SDL_GetRenderer(win);
    int winW = 0, winH = 0, outW = 0, outH = 0;
    SDL_GetWindowSize(win, &winW, &winH);
    SDL_GetRendererOutputSize(ren, &outW, &outH);
    auto toWinX = [&](int px) { return (px * winW) / std::max(1, outW); };
    auto toWinY = [&](int px) { return (px * winH) / std::max(1, outH); };

    const int dragX = thumb.x + thumb.w / 2;
    const int dragStartY = thumb.y + thumb.h / 2;
    const int dragEndY = track.y + track.h - 1;

    // Encolar eventos de arrastre del pulgar.
    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEBUTTONDOWN;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.state = SDL_PRESSED;
        ev.button.x = toWinX(dragX);
        ev.button.y = toWinY(dragStartY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEMOTION;
        ev.motion.state = SDL_BUTTON_LMASK;
        ev.motion.x = toWinX(dragX);
        ev.motion.y = toWinY(dragEndY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    // SDL_MOUSEBUTTONUP: completa el gesto y libera la captura del mouse.
    {
        SDL_Event ev{};
        ev.type = SDL_MOUSEBUTTONUP;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.state = SDL_RELEASED;
        ev.button.x = toWinX(dragX);
        ev.button.y = toWinY(dragEndY);
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    // Fuerza otro render después de soltar la cola de eventos.
    {
        SDL_Event ev{};
        ev.type = SDL_WINDOWEVENT;
        ev.window.event = SDL_WINDOWEVENT_EXPOSED;
        CHECK(SDL_PushEvent(&ev) == 1);
    }

    // SDL_QUIT para que el loop termine.
    {
        SDL_Event quit{};
        quit.type = SDL_QUIT;
        CHECK(SDL_PushEvent(&quit) == 1);
    }

    // Liberar la compuerta: el loop procesa los eventos y termina.
    raw->release();
    runner.join();
    closer.dismiss();
    CHECK(rc == 0);

    const int top = h.ed->getActiveBufferForTesting().viewport.top;
    const int maxTop = std::max(0, si.total - si.visible);
    // El arrastre llevó el pulgar al extremo inferior de la pista.
    CHECK(top > 0);
    CHECK(top <= maxTop);
    CHECK(top > maxTop / 2);

    // El último render (posterior al movimiento) vio ese mismo top.
    const auto samples = h.gui->cursorSamples();
    CHECK(!samples.empty());
    if (!samples.empty()) {
        CHECK_EQ(samples.back().second, top);
    }
}

// FOCUS_GAINED debe cruzar el run loop real y solicitar una reinspección Git.
// El watcher detiene el loop antes de drenar SDL: sin tick previo ni polling,
// la única solicitud posible es la provocada por el evento de foco.
TEST(guiloop_focus_gained_requests_git_inspection) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;
    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    raw->arm();
    Harness h = makeHarness(std::move(watcher));
    h.ed->getActiveBufferForTesting().filename = "focus.cpp";

    auto inspector = std::make_unique<RecordingGitInspector>();
    RecordingGitInspector* recording = inspector.get();
    h.ed->setGitInspectorForTesting(std::move(inspector));

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });
    LoopCloser closer([raw] { raw->release(); }, runner);
    if (!raw->waitBlocked()) {
        CHECK(false);
        return;
    }

    // Descartar eventos de creación/exposición de la ventana. Después quedan
    // únicamente el FOCUS_GAINED ejercitado y el QUIT de limpieza.
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_Event focus{};
    focus.type = SDL_WINDOWEVENT;
    focus.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    CHECK(SDL_PushEvent(&focus) == 1);
    SDL_Event quit{};
    quit.type = SDL_QUIT;
    CHECK(SDL_PushEvent(&quit) == 1);

    raw->release();
    runner.join();
    closer.dismiss();
    CHECK_EQ(rc, 0);
    CHECK_EQ(recording->requestCount, 1);
    CHECK(recording->lastPath == "focus.cpp");
    CHECK_EQ(recording->lastGeneration, static_cast<uint64_t>(1));
}

// SDL_WINDOWEVENT_MOVED actualiza lastWinX_/lastWinY_
// (origen de gestos manuales) 
// y un nuevo gesto arranca desde esa posición sin salto
// varios SDL_MOUSEMOTION acumulan sus respectivos xrel/yrel.
TEST(guiloop_moved_updates_gesture_origin_and_accumulates_motion) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyDrivers env;
    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));

    int rc = 1;
    std::thread runner([&] { rc = h.loop->run(); });

    // Esperar reposo: render estable + watcher servido al menos una vez.
    int lastRender = -1;
    int stable = 0;
    bool idle = false;
    for (int i = 0; i < 500 && !idle; ++i) {
        const int rcNow = h.gui->renderCount.load();
        if (raw->pollCount.load() >= 1 && rcNow == lastRender) {
            if (++stable >= 10) idle = true;
        } else {
            stable = 0;
        }
        lastRender = rcNow;
        if (!idle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(idle);

    raw->arm();
    CHECK(raw->waitBlocked());

    // 1) La ventana se mueve sin cambiar de tamaño: MOVED trae la nueva
    //    posición en data1/data2
    //    el loop la guarda como origen de gestos
    {
        SDL_Event ev{};
        ev.type = SDL_WINDOWEVENT;
        ev.window.event = SDL_WINDOWEVENT_MOVED;
        ev.window.data1 = 150;
        ev.window.data2 = 250;
        CHECK(SDL_PushEvent(&ev) == 1);
    }
    raw->release();
    // El loop procesa MOVED y queda en SDL_WaitEventTimeout.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK_EQ(h.loop->lastWinXForTesting(), 150);
    CHECK_EQ(h.loop->lastWinYForTesting(), 250);

    // 2) Armar un gesto de resize manual desde el borde derecho: el origen
    //    debe ser la posición nueva (150, 250), sin salto.
    h.loop->startManualResizeForTesting(GuiWindowEdge::Right);
    CHECK_EQ(h.loop->manualResizeWinXForTesting(), 150);
    CHECK_EQ(h.loop->manualResizeWinYForTesting(), 250);

    // 3) Varios SDL_MOUSEMOTION acumulan sus respectivos xrel/yrel (uno por
    //    evento, sin acumulación global pendiente de SDL_GetRelativeMouseState).
    const int dxs[] = {10, 20, 5};
    const int dys[] = {5, 10, -3};
    for (size_t i = 0; i < 3; ++i) {
        SDL_Event ev{};
        ev.type = SDL_MOUSEMOTION;
        ev.motion.state = SDL_BUTTON_LMASK;
        ev.motion.xrel = dxs[i];
        ev.motion.yrel = dys[i];
        CHECK(SDL_PushEvent(&ev) == 1);
    }
    // SDL_WaitEventTimeout despierta con los eventos de moción.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // Acumulado: 10+20+5 = 35 ; 5+10+(-3) = 12
    CHECK_EQ(h.loop->manualResizeDragDXForTesting(), 35);
    CHECK_EQ(h.loop->manualResizeDragDYForTesting(), 12);

    // 4) Cerrar el loop.
    {
        SDL_Event quit{};
        quit.type = SDL_QUIT;
        CHECK(SDL_PushEvent(&quit) == 1);
    }
    raw->release();
    runner.join();
    CHECK_EQ(rc, 0);
#endif
}

#endif
