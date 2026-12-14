#pragma once

// Helpers compartidos entre los tests de espera idle del GuiRunLoop.
// Se extraen de test_gui_idle_wait.cpp al separarlo en la parte sin SDL
// (test_gui_idle_wait_pure.cpp) y la que necesita SDL2
// (test_gui_idle_wait_sdl.cpp), para evitar duplicarlos.
//
// Todo lo de este header es independiente de SDL: un renderer que cuenta
// frames, watchers controlables y el cableado Editor + GuiRunLoop.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "test_framework.h"

#include "app/Editor.h"
#include "filesystem/FileWatcher.h"
#include "filesystem/NullFileWatcher.h"
#include "helpers/FakeClipboard.h"
#include "platform/CellPos.h"
#include "platform/gui/GuiRunLoop.h"
#include "rendering/Sink.h"
#include "rendering/gui/GuiRenderer.h"

namespace guiidlewait {

using clk = std::chrono::steady_clock;

// GuiRenderer que cuenta renders reales
// (peticiones de construir/pintar el frame),
// para probar "cero renders espurios" por observación directa en
// vez de comparar snapshots visuales.
struct CountingGuiRenderer : public GuiRenderer {
    std::atomic<int> renderCount{0};

    // Últimas líneas del Document vistas por un render.
    // Se escribe en el hilo del loop;
    // leerlo tras join (o vía atómico) evita tocar el Buffer
    // desde el hilo del test mientras el loop lo está mutando.
    std::atomic<int> lastDocLineCount{0};

    // Cursor/viewport que vio cada render
    // (protegido: el loop escribe desde otro hilo y los tests de lote leen antes del join para no esperar).
    std::mutex samplesMutex;
    std::vector<std::pair<int, int>> renderedCursors;
    void renderScreenDiff(const Document& doc, const Cursor& cursor,
                          const Viewport& viewport, const std::string& filename,
                          bool modified, const ChromeRequest& chrome, Sink& sink,
                          const std::optional<Selection>& selection,
                          const std::optional<Selection>& searchHighlight,
                          const std::optional<BracketPair>& bracketPair,
                          const Layout& layout,
                          const GitMarks* gitMarks = nullptr) override {
        ++renderCount;
        lastDocLineCount.store(doc.lineCount());
        {
            std::lock_guard<std::mutex> lk(samplesMutex);
            renderedCursors.emplace_back(cursor.line, viewport.top);
        }
        GuiRenderer::renderScreenDiff(doc, cursor, viewport, filename, modified,
                                      chrome, sink, selection, searchHighlight,
                                      bracketPair, layout, gitMarks);
    }

    std::vector<std::pair<int, int>> cursorSamples() {
        std::lock_guard<std::mutex> lk(samplesMutex);
        return renderedCursors;
    }

    // Ultimo path dibujado por el explorador (FileBrowser/SaveAs)
    // Se usa para observar en que directorio quedo tras un lote de Enter.
    std::mutex filePathMutex;
    std::string lastFileListPath_;
    void renderFileList(const std::vector<FileListItem>& items, int selected,
                        int scroll, const std::string& path,
                        const MessageBarData& message, int width, int height,
                        Sink& sink) override {
        ++renderCount;
        {
            std::lock_guard<std::mutex> lk(filePathMutex);
            lastFileListPath_ = path;
        }
        GuiRenderer::renderFileList(items, selected, scroll, path, message, width, height, sink);
    }
    std::string lastFileListPath() {
        std::lock_guard<std::mutex> lk(filePathMutex);
        return lastFileListPath_;
    }
};

// Watcher con compuerta:
// el primer poll se bloquea hasta release()
// El loop llama al watcher al tope de cada vuelta, ANTES de drenar SDL, así
// que la compuerta deja el hilo detenido con la cola intacta:
// el test puede encolar un lote completo y liberar para que se procese de una vez.
// rearm() habilita una segunda compuerta:
// cuando vuelve a bloquear, el lote anterior ya se drenó/renderizó y el loop no toca el Editor,
// asi el test puede inspeccionarlo sin data race.
struct BlockingWatcher : public FileWatcher {
    std::atomic<int> pollCount{0};
    std::atomic<bool> armed{false};
    std::mutex m;
    std::condition_variable cv;
    bool blocked = false;
    bool released = false;

    void watch(const std::string&) override {}

    void unwatch(const std::string&) override {}

    int fd() const override { return -1; }

    void pollEvents(
        const std::function<void(const FileChangeEvent&)>&) override {
        ++pollCount;
        if (!armed.load(std::memory_order_acquire)) return;
        std::unique_lock<std::mutex> lk(m);
        if (!blocked) {
            blocked = true;
            cv.notify_all();
            cv.wait(lk, [&] { return released; });
        }
    }

    void arm() {
        armed.store(true, std::memory_order_release);
    }

    bool waitBlocked() {
        std::unique_lock<std::mutex> lk(m);
        return cv.wait_for(lk, std::chrono::seconds(5),
                           [&] { return blocked; });
    }

    void release() {
        std::lock_guard<std::mutex> lk(m);
        released = true;
        cv.notify_all();
    }

    void rearm() {
        std::lock_guard<std::mutex> lk(m);
        blocked = false;
        released = false;
    }
};

struct CountingWatcher : public FileWatcher {

    // Contador atómico:
    // el loop lo escribe desde su hilo en el test de
    // actividad continua y el test lo lee para la compuerta de arranque.
    std::atomic<int> pollCount{0};

    // Instantes de cada servicio
    // (solo los escribe el hilo del loop; el test los lee tras el join).
    // Permiten probar que el servicio ocurrió
    // DURANTE la actividad, no antes ni después.
    std::vector<std::chrono::steady_clock::time_point> serviceTimes;

    void watch(const std::string&) override {}

    void unwatch(const std::string&) override {}

    int fd() const override { return -1; }

    void pollEvents(
        const std::function<void(const FileChangeEvent&)>&) override {
        ++pollCount;
        serviceTimes.push_back(std::chrono::steady_clock::now());
    }
};

inline InputEvent insertCharEv(const std::string& text) {
    InputEvent ie;
    ie.type = InputEventType::InsertChar;
    ie.text = text;
    return ie;
}

inline InputEvent mousePressAt(int col, int row) {
    InputEvent e;
    e.type = InputEventType::MousePress;
    e.cell = CellPos{col - 1, row - 1};
    return e;
}

inline InputEvent mouseDragAt(int col, int row) {
    InputEvent e;
    e.type = InputEventType::MouseDrag;
    e.cell = CellPos{col - 1, row - 1};
    return e;
}

// Editor + CountingGuiRenderer + GuiRunLoop cableados
// (renderer del Editor y gui_ del loop apuntan al mismo objeto, como en main.cpp).
struct Harness {
    NullSink sink;
    CountingGuiRenderer* gui = nullptr;
    std::unique_ptr<Editor> ed;
    std::unique_ptr<GuiRunLoop> loop;
};

inline Harness makeHarness(std::unique_ptr<FileWatcher> watcher) {
    Harness h;
    auto gui = std::make_unique<CountingGuiRenderer>();
    h.gui = gui.get();
    h.ed = std::make_unique<Editor>(std::make_unique<FakeClipboard>(), std::move(watcher));
    h.ed->setRenderer(std::move(gui));
    h.ed->setSink(h.sink);
    h.loop = std::make_unique<GuiRunLoop>(*h.ed);
    h.loop->setGuiRenderer(h.gui);
    return h;
}

inline Harness makeHarness() {
    return makeHarness(std::make_unique<NullFileWatcher>());
}

// Fija los drivers dummy durante TODO el test y restaura el entorno previo
// al salir del scope, incluso por return temprano o excepción.
// No toca la API de SDL: solo variables de entorno, por eso vive acá y el
// test que la valida corre también en builds sin SDL.
struct SdlDummyDrivers {
    std::string prevVideo;
    std::string prevAudio;
    bool hadVideo = false;
    bool hadAudio = false;
    SdlDummyDrivers() {
        if (const char* p = std::getenv("SDL_VIDEODRIVER")) {
            prevVideo = p;
            hadVideo = true;
        }
        if (const char* p = std::getenv("SDL_AUDIODRIVER")) {
            prevAudio = p;
            hadAudio = true;
        }
        ::setenv("SDL_VIDEODRIVER", "dummy", 1);
        ::setenv("SDL_AUDIODRIVER", "dummy", 1);
    }
    ~SdlDummyDrivers() {
        if (hadVideo)
            ::setenv("SDL_VIDEODRIVER", prevVideo.c_str(), 1);
        else
            ::unsetenv("SDL_VIDEODRIVER");
        if (hadAudio)
            ::setenv("SDL_AUDIODRIVER", prevAudio.c_str(), 1);
        else
            ::unsetenv("SDL_AUDIODRIVER");
    }
    SdlDummyDrivers(const SdlDummyDrivers&) = delete;
    SdlDummyDrivers& operator=(const SdlDummyDrivers&) = delete;
};

}  // namespace guiidlewait
