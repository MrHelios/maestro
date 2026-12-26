#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "app/CliArgs.h"
#include "app/Editor.h"
#include "config/ConfigStore.h"
#include "filesystem/FileWatcherFactory.h"
#include "platform/MouseButton.h"
#include "platform/clipboard/ClipboardFactory.h"
#include "platform/gui/GuiOptions.h"
#include "platform/gui/GuiRunLoop.h"
#include "platform/tty/TtyRunLoop.h"
#include "rendering/gui/GuiRenderer.h"
#include "rendering/tty/TtyRenderer.h"
#include "rendering/tty/TtySink.h"

namespace {

void printHelp(const char* prog) {
    std::printf("Uso: %s [--gui] [opciones-gui] [archivo]\n", prog);
    std::printf("\n");
    std::printf("  sin flags           modo terminal (TTY)\n");
    std::printf("  --gui               modo ventana SDL2 (requiere libsdl2-dev y libsdl2-ttf-dev)\n");
    std::printf("  -h, --help          esta ayuda (válida en cualquier posición; sale sin abrir ventana)\n");
    std::printf("\n");
    std::printf("Opciones GUI (requieren --gui):\n");
    std::printf("  --font <ruta>       fuente TTF monoespaciada (precede a MAESTRO_FONT y a\n");
    std::printf("                      los candidatos del sistema; si falla, error sin fallback).\n");
    std::printf("                      También --font=ruta (admite rutas con guion inicial)\n");
    std::printf("  --font-size <px>    píxeles lógicos base (default 16; misma altura visual en cualquier monitor)\n");
    std::printf("  --theme dark|light  tema inicial (default dark)\n");
    std::printf("  --no-hidpi          desactiva SDL_WINDOW_ALLOW_HIGHDPI\n");
    std::printf("  --geometry WxH      coords iniciales de ventana, no píxeles físicos (ej. 1200x800)\n");
    std::printf("\n");
    std::printf("Selección de fuente: --font > MAESTRO_FONT > candidatos del sistema > ~/.fonts.\n");
}

// Mensaje de uso tras un error de args
void printBadUse(const char* prog, const std::string& reason) {
    std::fprintf(stderr, "maestro: %s\n", reason.c_str());
    std::fprintf(stderr, "Uso: %s [--gui] [opciones-gui] [archivo] (ayuda: %s --help)\n", prog, prog);
}

}  // namespace

// main: 
// acá se cablean los backends concretos
// (TtyRenderer/TtySink/X11MouseButtonQuery/TtyRunLoop o GuiRenderer/GuiRunLoop), que solo conoce puertos
// neutros (ScreenRenderer, Sink, oracle) y la fachada handleEvent/resize/renderFrame/tick. 
// Un solo binario, dos modos: TTY por defecto, GUI con --gui.
int main(int argc, char* argv[]) {
    Args args = parseArgs(argc, argv);
    const char* prog = argc > 0 ? argv[0] : "maestro";

    if (args.help) {
        printHelp(prog);
        return 0;
    }

    if (args.bad) {
        printBadUse(prog, args.badReason.empty() ? std::string("argumentos inválidos") : args.badReason);
        return 1;
    }

    // Configuración de hotkeys: se resuelve una sola vez antes de construir
    // el Editor (sin dependencias de GUI/TTY) y nunca impide el arranque.
    config::ConfigLoadResult configLoad = config::prepareConfig();
    if (!configLoad.configError.empty()) {
        std::fprintf(stderr, "maestro: configuración: %s\n",
                     configLoad.configError.c_str());
    }
    if (!configLoad.logError.empty()) {
        std::fprintf(stderr, "maestro: no se pudo escribir maestro.log: %s\n",
                     configLoad.logError.c_str());
    }
    auto applyConfigTo = [&](Editor& editor) {
        editor.setHotkeys(configLoad.effective);
        if (!configLoad.warning.empty())
            editor.setConfigWarning(configLoad.warning);
    };

    auto openFile = [&](Editor& editor) -> int {
        if (args.file.empty()) return 0;
        if (Editor::isDirectory(args.file)) {
            std::fprintf(stderr,"Error: '%s' es una carpeta. Solo se pueden abrir archivos.\n",args.file.c_str());
            return 1;
        }
        editor.loadIntoActiveBuffer(args.file);
        return 0;
    };

    // Rama GUI: backend SDL2 + loop de ventana. 
    // Clipboard SDL (reemplaza X11: SDL_Get/SetClipboardText, síncrono sin INCR); 
    // watcher inotify reusado tal cual
    if (args.gui) {
        auto guiRenderer = std::make_unique<GuiRenderer>(args.guiOptions);
        GuiRenderer* raw = guiRenderer.get();
        Editor editor(std::move(guiRenderer), makeSdlClipboard(), makeFileWatcher());
        editor.enableGitIntegration();
        applyConfigTo(editor);
        if (int rc = openFile(editor)) 
            return rc;
        GuiRunLoop loop(editor, args.guiOptions);
        loop.setGuiRenderer(raw);
        return loop.run();
    }

    // Rama TTY
    // Dueño explícito del recurso X11 (sin static de proceso).
    platform::X11MouseButtonQuery mouseQuery;

    // Backend de escritura real.
    TtySink ttySink;

    // Backend de presentación real + clipboard/watcher reales
    Editor editor(std::make_unique<TtyRenderer>());
    editor.enableGitIntegration();
    applyConfigTo(editor);

    editor.setSink(ttySink);

    // Oraculo fisico para el autoscroll: 
    // si se suelta fuera de la ventana no llega evento de release; 
    // el tick consulta X11 y frena igual.
    editor.setMouseButtonPressedQuery([&] { 
        return mouseQuery.held();
    });

    if (int rc = openFile(editor)) 
        return rc;

    // El loop TTY vive fuera del Editor: 
    // mide el tamaño inicial vía resize() y corre el ciclo. 
    TtyRunLoop loop(editor);
    loop.run();
    return 0;
}
