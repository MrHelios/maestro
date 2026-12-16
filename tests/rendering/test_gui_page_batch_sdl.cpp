// Prefijo: guiloop_page_batch_*
//
// Una ráfaga de AvPág consecutivas dentro del mismo lote SDL se
// resuelve como un único desplazamiento batched (handlePageEvent), con el
// mismo estado final que aplicarlas una a una y sin reconstruir la ventana del
// índice soft-wrap por cada página intermedia.

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "test_framework.h"

#define private public
#include "app/Editor.h"
#undef private

#include "helpers/test_gui_idle_wait_common.h"

using namespace guiidlewait;

#ifdef HAVE_SDL2
#include <SDL2/SDL.h>

namespace {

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
};

}  // namespace

TEST(guiloop_page_batch_wrap_burst_coalesces_rebuilds) {
    {
        VideoProbe probe;
        if (!probe.ok) SKIP("sin video dummy");
    }
    SdlDummyDrivers env;
    auto watcher = std::make_unique<BlockingWatcher>();
    BlockingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));

    std::vector<std::string> lines(500, "linea");
    Buffer& lb = h.ed->getActiveBufferForTesting();
    lb.filename = "notas.md";
    lb.document.restore(lines);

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
    const bool blocked = raw->waitBlocked();
    CHECK(blocked);
    if (!blocked) return;

    const int base = h.gui->renderCount.load();
    const int hgt = lb.viewport.height;
    CHECK(hgt > 0);
    CHECK(5 * hgt < static_cast<int>(lines.size()));

    // Referencia secuencial con la misma geometría y estado inicial.
    Harness ref = makeHarness();
    Buffer& rb = ref.ed->getActiveBufferForTesting();
    rb.filename = lb.filename;
    rb.document.restore(lines);
    rb.viewport.height = lb.viewport.height;
    rb.viewport.width = lb.viewport.width;
    rb.viewport.top = lb.viewport.top;
    rb.viewport.topOffset = lb.viewport.topOffset;
    rb.viewport.left = lb.viewport.left;
    rb.cursor = lb.cursor;
    ref.ed->preferredVisualCol_ = h.ed->preferredVisualCol_;
    ref.ed->suppressScrollToCursor_ = false;

    constexpr int kPages = 5;
    InputEvent pageDown;
    pageDown.type = InputEventType::PageDown;
    for (int i = 0; i < kPages; ++i)
        ref.ed->processEventForTesting(pageDown);
    const int expectedTop = rb.viewport.top;
    const int expectedTopOffset = rb.viewport.topOffset;
    const int expectedLine = rb.cursor.line;
    const int expectedCol = rb.cursor.col;

    const unsigned long long rebuildsBase = h.ed->wrapIndex().windowRebuilds();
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
    for (int i = 1; i < kPages; ++i) pushKeyDown(SDLK_PAGEDOWN, true);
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
    std::this_thread::sleep_for(std::chrono::milliseconds(120));

    CHECK_EQ(h.gui->renderCount.load(), base + 1);
    CHECK_EQ(lb.viewport.top, expectedTop);
    CHECK_EQ(lb.viewport.topOffset, expectedTopOffset);
    CHECK_EQ(lb.cursor.line, expectedLine);
    CHECK_EQ(lb.cursor.col, expectedCol);
    const auto samples = h.gui->cursorSamples();
    CHECK_EQ(samples.size(), samplesBefore + 1);
    if (samples.size() == samplesBefore + 1)
        CHECK(samples.back() == std::make_pair(expectedLine, expectedTop));

    // La ráfaga reconstruyó la ventana una sola vez (destino), no por página.
    const unsigned long long rebuilt =
        h.ed->wrapIndex().windowRebuilds() - rebuildsBase;
    CHECK_EQ(rebuilt, 1ULL);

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
    CHECK_EQ(rc, 0);
}
#endif
