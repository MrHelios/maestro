// Prefijo: Log*/NoLog*/MessageBar*/NoMessage*/HotkeyIntegration*
//
// ConfigStore: maestro.conf/maestro.log, diagnósticos a log, aviso único de
// MessageBar y dispatcher compartido entre frontends TTY/GUI.

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_tempfile.h"
#include "helpers/spy_screen_renderer.h"

#include "app/Editor.h"
#include "config/ConfigStore.h"
#include "rendering/Sink.h"
#include "config/HotkeyConfig.h"
#include "platform/HotkeyChord.h"
#include "platform/HotkeyDispatcher.h"
#include "platform/MouseEvent.h"
#include "platform/gui/GuiHotkey.h"
#include "platform/gui/GuiKey.h"

using namespace config;

namespace {

void writeTextFile(const std::string& path, const std::string& content) {
    std::filesystem::create_directories(
        std::filesystem::path(path).parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

std::string readTextFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

ConfigPaths pathsFor(const testfw::TempDir& dir) {
    return resolveConfigPaths(dir.path, "");
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

HotkeyChord hotkeyChord(bool ctrl, bool alt, bool shift,
                        const std::string& key) {
    HotkeyChord c;
    c.ctrl = ctrl;
    c.alt = alt;
    c.shift = shift;
    c.key = key;
    return c;
}

}  // namespace

// ------------------------------------------------------------- Creación

TEST(ConfigStore_CreatesConfigOnceWithoutOverwrite) {
    testfw::TempDir dir(testfw::tmpPath() + ".config");
    const ConfigPaths paths = pathsFor(dir);

    const ConfigLoadResult first = loadConfigForPaths(paths);
    CHECK(first.configCreated);
    CHECK(std::filesystem::exists(paths.configFile));
    CHECK(first.diagnostics.empty());
    CHECK(first.warning.empty());
    CHECK(!std::filesystem::exists(paths.logFile));

    const std::string custom = "buffer.guardar: prefix alt+s\n";
    writeTextFile(paths.configFile, custom);
    const ConfigLoadResult second = loadConfigForPaths(paths);
    CHECK(!second.configCreated);
    CHECK_EQ(readTextFile(paths.configFile), custom);
    CHECK_EQ(second.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k alt+s"));
    CHECK(second.diagnostics.empty());
}

TEST(ConfigStore_DefaultTemplateCoversCatalog) {
    // La plantilla creada lista TODOS los comandos del catálogo con su
    // hotkey por defecto, comentada y una sola vez, y el Makefile
    // (ensure-user-config) genera la misma plantilla.
    testfw::TempDir dir(testfw::tmpPath() + ".config");
    const ConfigPaths paths = pathsFor(dir);

    const ConfigLoadResult res = loadConfigForPaths(paths);
    CHECK(res.configCreated);
    CHECK(res.diagnostics.empty());
    const std::string text = readTextFile(paths.configFile);

    std::string makefile;
    {
        std::ifstream in("Makefile");
        std::ostringstream ss;
        ss << in.rdbuf();
        makefile = ss.str();
    }
    CHECK(!makefile.empty());

    const DefaultHotkeys defaults = DefaultHotkeys::build();
    std::size_t listed = 0;
    for (const std::string& cmd : commandCatalog()) {
        const HotkeyBinding* b = defaults.find(cmd);
        CHECK(b != nullptr);
        if (!b) continue;
        // Los comandos cuyo default arranca con la tecla prefijo se listan
        // con el token `prefix` (la forma que el parser acepta y que sigue
        // al prefijo si el usuario lo cambia), no con la tecla hardcodeada.
        std::string hotkeyText = b->sequence.canonical();
        if (b->prefixRelative &&
            b->sequence.size() > defaults.prefix().size()) {
            HotkeySequence rest;
            for (std::size_t i = defaults.prefix().size();
                 i < b->sequence.size(); ++i)
                rest.chords.push_back(b->sequence.chords[i]);
            hotkeyText = "prefix " + rest.canonical();
        }
        const std::string line = "# " + cmd + ": " + hotkeyText;
        // Aparece comentada exactamente una vez en el archivo creado.
        std::size_t count = 0;
        std::size_t pos = 0;
        while ((pos = text.find(line, pos)) != std::string::npos) {
            ++count;
            pos += line.size();
        }
        CHECK_EQ(count, static_cast<std::size_t>(1));
        // El Makefile crea la misma plantilla.
        CHECK(contains(makefile, line));
        ++listed;
    }
    CHECK_EQ(listed, commandCatalog().size());
    // Descomentar las líneas de comandos de la plantilla no genera
    // diagnósticos: cada una es una asignación válida igual al default.
    std::string uncommented;
    {
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line)) {
            if (line.rfind("# ", 0) != 0) continue;
            const std::string rest = line.substr(2);
            const std::size_t colon = rest.find(':');
            if (colon == std::string::npos) continue;
            const std::string cmdPart = rest.substr(0, colon);
            // Sólo asignaciones de comandos reales (los encabezados de
            // la plantilla, p.ej. "# Formato: ...", no cuentan).
            if (!isKnownCommand(cmdPart)) continue;
            uncommented += rest;
            uncommented += "\n";
        }
    }
    const UserHotkeys user = UserHotkeys::parse(uncommented);
    CHECK(user.parseDiagnostics().empty());
    CHECK_EQ(user.bindings().size(), commandCatalog().size());
    const ResolveResult all = resolveHotkeys(DefaultHotkeys::build(), user);
    CHECK(all.diagnostics.empty());
    for (const std::string& cmd : commandCatalog()) {
        CHECK_EQ(all.effective.findCommand(cmd)->sequence.canonical(),
                 defaults.find(cmd)->sequence.canonical());
    }
}

TEST(ConfigStore_BrokenSymlinkNotOverwritten) {
    testfw::TempDir dir(testfw::tmpPath() + ".config");
    const ConfigPaths paths = pathsFor(dir);
    std::filesystem::create_directories(paths.configDir);
    std::filesystem::create_symlink("/destino.inexistente.maestro",
                                    paths.configFile);

    const ConfigLoadResult res = loadConfigForPaths(paths);
    // Un enlace roto no es una configuración: no se sobrescribe, se
    // reporta el error de IO y se usan los defaults.
    CHECK(contains(res.configError, "enlace roto"));
    CHECK_EQ(res.diagnostics.size(), static_cast<std::size_t>(1));
    CHECK(res.diagnostics[0].type == ConfigDiagnosticType::ConfigIoError);
    CHECK(!res.warning.empty());
    std::error_code ec;
    CHECK(std::filesystem::is_symlink(paths.configFile, ec));
    CHECK_EQ(res.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k s"));
    // El error de IO queda en el log (hay diagnósticos).
    CHECK(res.logWritten);
    CHECK(contains(readTextFile(paths.logFile), "config-io"));
}

TEST(ConfigStore_LogReplacesPreviousRun) {
    testfw::TempDir dir(testfw::tmpPath() + ".config");
    const ConfigPaths paths = pathsFor(dir);
    writeTextFile(paths.configFile, "linea rota\n");
    writeTextFile(paths.logFile, "contenido de una corrida anterior\n");

    const ConfigLoadResult res = loadConfigForPaths(paths);
    CHECK(res.logWritten);
    const std::string log = readTextFile(paths.logFile);
    CHECK(contains(log, "invalid-line"));
    CHECK(!contains(log, "corrida anterior"));
}

// ------------------------------------------------------------------ Logs

TEST(LogUnknownCommand) {
    testfw::TempDir dir(testfw::tmpPath() + ".config");
    const ConfigPaths paths = pathsFor(dir);
    writeTextFile(paths.configFile, "comando.inventado: ctrl+alt+x\n");

    const ConfigLoadResult res = loadConfigForPaths(paths);
    CHECK(res.logWritten);
    CHECK(std::filesystem::exists(paths.logFile));
    CHECK(contains(res.warning, "Error en la configuración"));
    CHECK(contains(res.warning, "maestro.conf"));
    CHECK(contains(res.warning, "Revisá maestro.log"));
    const std::string log = readTextFile(paths.logFile);
    CHECK(contains(log, "unknown-command"));
    CHECK(contains(log, "Línea 1"));
    CHECK(contains(log, "comando desconocido"));
    CHECK(contains(log, "comando.inventado"));
}

TEST(LogInvalidLine) {
    testfw::TempDir dir(testfw::tmpPath() + ".config");
    const ConfigPaths paths = pathsFor(dir);
    writeTextFile(paths.configFile, "linea con formato incorrecto\n");

    const ConfigLoadResult res = loadConfigForPaths(paths);
    CHECK(res.logWritten);
    const std::string log = readTextFile(paths.logFile);
    CHECK(contains(log, "invalid-line"));
    CHECK(contains(log, "formato inválido"));
    CHECK(contains(log, "<command>: <hotkey>"));
    CHECK(contains(log, "Línea 1"));
}

TEST(LogConflictingCommands) {
    testfw::TempDir dir(testfw::tmpPath() + ".config");
    const ConfigPaths paths = pathsFor(dir);
    writeTextFile(paths.configFile,
                  "buffer.guardar: prefix x\n"
                  "buffer.abrir: prefix x\n"
                  "navegacion.buscar: ctrl+u\n");

    const ConfigLoadResult res = loadConfigForPaths(paths);
    CHECK(res.logWritten);
    const std::string log = readTextFile(paths.logFile);
    // Conflicto usuario-usuario: ambos comandos, hotkey normalizada y que
    // se anulan ambas personalizaciones con sus defaults.
    CHECK(contains(log, "buffer.guardar"));
    CHECK(contains(log, "buffer.abrir"));
    CHECK(contains(log, "ctrl+k x"));
    CHECK(contains(log, "personalizaciones"));
    CHECK(contains(log, "buffer.guardar='ctrl+k s'"));
    CHECK(contains(log, "buffer.abrir='ctrl+k o'"));
    // Conflicto usuario-default: comando usuario, comando dueño del default,
    // hotkey y default restaurado.
    CHECK(contains(log, "navegacion.buscar"));
    CHECK(contains(log, "edicion.deshacer"));
    CHECK(contains(log, "ctrl+u"));
    CHECK(contains(log, "personalizado"));
    CHECK(contains(log, "navegacion.buscar='f'"));
    CHECK(contains(log, "edicion.deshacer='ctrl+u'"));
}

TEST(NoLogWithoutErrors) {
    testfw::TempDir dir(testfw::tmpPath() + ".config");
    const ConfigPaths paths = pathsFor(dir);
    writeTextFile(paths.configFile, "# sin errores\nbuffer.guardar: prefix alt+s\n");

    const ConfigLoadResult res = loadConfigForPaths(paths);
    CHECK(res.diagnostics.empty());
    CHECK(res.warning.empty());
    CHECK(!std::filesystem::exists(paths.logFile));
    CHECK(res.paths.configFile == paths.configFile);

    // Política del log: refleja la corrida actual. Sin errores, un log
    // viejo de una corrida anterior se ELIMINA para no sugerir problemas
    // que ya no existen (y nunca se crea uno vacío).
    writeTextFile(paths.logFile, "log viejo\n");
    const ConfigLoadResult res2 = loadConfigForPaths(paths);
    CHECK(res2.diagnostics.empty());
    CHECK(!std::filesystem::exists(paths.logFile));
}

TEST(LogWriteFailure) {
    testfw::TempDir dir(testfw::tmpPath() + ".config");
    const ConfigPaths paths = pathsFor(dir);
    writeTextFile(paths.configFile, "buffer.guardar: ctrl+\n");
    // El destino del log es un directorio: la escritura/rename falla.
    std::filesystem::create_directories(paths.logFile);

    const ConfigLoadResult res = loadConfigForPaths(paths);
    CHECK(!res.logWritten);
    CHECK(!res.logError.empty());
    CHECK(contains(res.warning, "No se pudo escribir maestro.log"));
    // La configuración inválida no impide cargar: siguen los defaults.
    CHECK(res.effective.findCommand("buffer.guardar") != nullptr);
    CHECK_EQ(res.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k s"));
}

// ------------------------------------------------------------- MessageBar

TEST(MessageBarOnErrors) {
    testfw::TempDir dir(testfw::tmpPath() + ".config");
    const ConfigPaths paths = pathsFor(dir);
    writeTextFile(paths.configFile, "linea invalida\n");

    const ConfigLoadResult res = loadConfigForPaths(paths);
    CHECK(!res.warning.empty());

    Editor ed;
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& spy = *spyOwner;
    ed.setRenderer(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);

    ed.setHotkeys(res.effective);
    ed.setConfigWarning(res.warning);
    ed.renderFrame();
    CHECK(spy.lastChrome.message.kind == MessageKind::Error);
    CHECK(contains(spy.lastChrome.message.text, "Error en la configuración"));
    CHECK(contains(spy.lastChrome.message.text, "maestro.conf"));
    CHECK(contains(spy.lastChrome.message.text, "valores por defecto"));
    CHECK(contains(spy.lastChrome.message.text, "maestro.log"));

    // Abrir un archivo limpia el statusMessage: el aviso de configuración
    // debe republicarse para no perderse.
    testfw::TempFile file;
    file.write("hola\n");
    ed.loadIntoActiveBuffer(file.path);
    ed.renderFrame();
    CHECK(contains(spy.lastChrome.message.text, "Error en la configuración"));
    CHECK(spy.lastChrome.message.kind == MessageKind::Error);
}

TEST(NoMessageWithoutErrors) {
    testfw::TempDir dir(testfw::tmpPath() + ".config");
    const ConfigPaths paths = pathsFor(dir);
    writeTextFile(paths.configFile, "buffer.guardar: prefix alt+s\n");

    const ConfigLoadResult res = loadConfigForPaths(paths);
    CHECK(res.diagnostics.empty());
    CHECK(res.warning.empty());

    Editor ed;
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& spy = *spyOwner;
    ed.setRenderer(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);

    ed.setHotkeys(res.effective);
    if (!res.warning.empty()) ed.setConfigWarning(res.warning);
    ed.renderFrame();
    CHECK(spy.lastChrome.message.text.empty());
    CHECK(spy.lastChrome.message.kind != MessageKind::Error);
}

// -------------------------------------------------- Dispatcher TTY/GUI

TEST(HotkeyIntegration_TtyAndGuiSameEffective) {
    const ResolveResult resolved =
        loadHotkeysFromText("theme.toggle: prefix alt+t\n");
    CHECK(resolved.diagnostics.empty());

    // Dos frentes (TTY y GUI) comparten exactamente la misma tabla efectiva
    // y el mismo dispatcher neutral.
    Editor tty;
    Editor gui;
    auto ttySpyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& ttySpy = *ttySpyOwner;
    auto guiSpyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& guiSpy = *guiSpyOwner;
    tty.setRenderer(std::move(ttySpyOwner));
    gui.setRenderer(std::move(guiSpyOwner));
    NullSink ttySink;
    NullSink guiSink;
    tty.setSink(ttySink);
    gui.setSink(guiSink);
    tty.setHotkeys(resolved.effective);
    gui.setHotkeys(resolved.effective);

    const int ttyBase = ttySpy.toggleCount;
    const int guiBase = guiSpy.toggleCount;
    // Personalización bajo prefijo: "theme.toggle: prefix alt+t" es
    // Ctrl+K seguido de Alt+T; alterna el tema en ambos frentes con la
    // MISMA secuencia resuelta.
    const HotkeyChord prefix = hotkeyChord(true, false, false, "k");
    const HotkeyChord custom =
        hotkeyChord(false, true, false, "t");
    CHECK(tty.handleHotkeyChord(prefix));
    CHECK(gui.handleHotkeyChord(prefix));
    CHECK(tty.handleHotkeyChord(custom));
    CHECK(gui.handleHotkeyChord(custom));
    CHECK_EQ(ttySpy.toggleCount, ttyBase + 1);
    CHECK_EQ(guiSpy.toggleCount, guiBase + 1);

    // El default viejo (Ctrl+K l) quedó suplantado en ambos frentes: la
    // secuencia se consume como cancelada y no ejecuta el comando.
    const HotkeyChord l = hotkeyChord(false, false, false, "l");
    CHECK(tty.handleHotkeyChord(prefix));
    CHECK(gui.handleHotkeyChord(prefix));
    CHECK(tty.handleHotkeyChord(l));
    CHECK(gui.handleHotkeyChord(l));
    CHECK_EQ(ttySpy.toggleCount, ttyBase + 1);
    CHECK_EQ(guiSpy.toggleCount, guiBase + 1);
}

TEST(HotkeyIntegration_GuiMappingAndShiftText) {
    const ResolveResult resolved = loadHotkeysFromText(
        "theme.toggle: prefix alt+t\n"
        "cursor.mover.fin: shift+n\n");
    CHECK(resolved.diagnostics.empty());

    Editor ed;
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& spy = *spyOwner;
    ed.setRenderer(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);
    ed.setHotkeys(resolved.effective);
    ed.getActiveBufferForTesting().document.restore({"uno dos tres"});

    // Pulsaciones KEYDOWN GUI (Ctrl+K y Alt+T) -> chords neutrales ->
    // dispatcher: theme.toggle vive bajo el prefijo ("prefix alt+t"), la
    // secuencia se completa en dos pulsaciones.
    GuiKeyPress prefixPress;
    prefixPress.sym = GuiKeySym::KeyK;
    prefixPress.mods.ctrl = true;
    const HotkeyChord prefixChord = guiHotkeyChordFromPress(prefixPress);
    CHECK(prefixChord.valid());
    CHECK_EQ(prefixChord.canonical(), std::string("ctrl+k"));
    CHECK(ed.handleHotkeyChord(prefixChord));
    GuiKeyPress press;
    press.sym = GuiKeySym::KeyT;
    press.mods.alt = true;
    const HotkeyChord keyChord = guiHotkeyChordFromPress(press);
    CHECK(keyChord.valid());
    CHECK_EQ(keyChord.canonical(), std::string("alt+t"));
    CHECK(ed.handleHotkeyChord(keyChord));
    CHECK_EQ(spy.toggleCount, 1);

    // Las letras planas no se traducen en KEYDOWN (llegan por TEXTINPUT).
    GuiKeyPress plain;
    plain.sym = GuiKeySym::KeyN;
    CHECK(!guiHotkeyChordFromPress(plain).valid());

    // TEXTINPUT mayúscula => shift+letra; el modo se preserva y el comando
    // aplicable se ejecuta (cursor.mover.fin en Interaccion).
    const HotkeyChord interaccion =
        hotkeyChord(false, false, false, "i");
    CHECK(ed.handleHotkeyChord(interaccion));
    CHECK(ed.getStateForTesting() == State::Interaccion);
    const HotkeyChord shiftedN = guiHotkeyChordFromText("N");
    CHECK_EQ(shiftedN.canonical(), std::string("shift+n"));
    CHECK(ed.handleHotkeyChord(shiftedN));
    CHECK(ed.getStateForTesting() == State::Interaccion);
    CHECK_EQ(ed.getActiveBufferForTesting().cursor.col, 12);
    // N minúscula no es un binding: en Interaccion debe caer al texto.
    const HotkeyChord plainN = guiHotkeyChordFromText("n");
    CHECK_EQ(plainN.canonical(), std::string("n"));
    CHECK(!ed.handleHotkeyChord(plainN));
}

TEST(HotkeyIntegration_SuppressedDefaultDoesNotBlockText) {
    const ResolveResult resolved =
        loadHotkeysFromText("navegacion.seleccion: ctrl+alt+s\n");
    CHECK(resolved.diagnostics.empty());

    Editor ed;
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    ed.setRenderer(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);
    ed.setHotkeys(resolved.effective);

    // En Navegacion la 's' vieja quedó suplantada: se consume sin entrar a
    // Seleccion.
    const HotkeyChord s = hotkeyChord(false, false, false, "s");
    CHECK(ed.handleHotkeyChord(s));
    CHECK(ed.getStateForTesting() == State::Navegacion);

    // En Interaccion la misma letra es texto: el default reemplazado no
    // debe bloquear la escritura.
    CHECK(ed.handleHotkeyChord(hotkeyChord(false, false, false, "i")));
    CHECK(ed.getStateForTesting() == State::Interaccion);
    CHECK(!ed.handleHotkeyChord(s));
    InputEvent textEvent;
    textEvent.type = InputEventType::InsertChar;
    textEvent.text = "s";
    ed.handleEvent(textEvent);
    CHECK_EQ(ed.getActiveBufferForTesting().document.lineAt(0),
             std::string("s"));
}

TEST(HotkeyIntegration_SelectionUppercaseAndModePreserved) {
    const ResolveResult resolved =
        loadHotkeysFromText("theme.toggle: prefix alt+t\n");
    CHECK(resolved.diagnostics.empty());

    Editor ed;
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& spy = *spyOwner;
    ed.setRenderer(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);
    ed.setHotkeys(resolved.effective);
    ed.getActiveBufferForTesting().document.restore({"uno dos tres"});

    // Entrar a Interaccion y ejecutar un comando personalizado bajo
    // prefijo debe conservar el modo (priorState_ como en el camino
    // historico Prefix).
    CHECK(ed.handleHotkeyChord(hotkeyChord(false, false, false, "i")));
    CHECK(ed.getStateForTesting() == State::Interaccion);
    CHECK(ed.handleHotkeyChord(hotkeyChord(true, false, false, "k")));
    const HotkeyChord toggle = guiHotkeyChordFromPress(
        [] {
            GuiKeyPress p;
            p.sym = GuiKeySym::KeyT;
            p.mods.alt = true;
            return p;
        }());
    CHECK(ed.handleHotkeyChord(toggle));
    CHECK_EQ(spy.toggleCount, 1);
    CHECK(ed.getStateForTesting() == State::Interaccion);

    // Volver a Navegacion y entrar a Seleccion con el default 's'.
    InputEvent esc;
    esc.type = InputEventType::Escape;
    ed.handleEvent(esc);
    CHECK(ed.handleHotkeyChord(hotkeyChord(false, false, false, "s")));
    CHECK(ed.getStateForTesting() == State::Seleccion);

    // Shift+K (TEXTINPUT mayuscula) ejecuta seleccion.k por el dispatcher,
    // extendiendo la seleccion (no reemplaza el documento).
    const HotkeyChord shiftK = guiHotkeyChordFromText("K");
    CHECK(ed.handleHotkeyChord(shiftK));
    CHECK(ed.hasSelection());
    CHECK(ed.getStateForTesting() == State::Seleccion);
    CHECK_EQ(ed.getActiveBufferForTesting().cursor.col, 3);
    CHECK_EQ(ed.getActiveBufferForTesting().document.lineAt(0),
             std::string("uno dos tres"));
}

TEST(HotkeyIntegration_SelectAllToggleViaReassignedHotkey) {
    // seleccion.total movida a 'm': la 'a' vieja queda suprimida (no
    // enciende la selección total), la nueva hotkey la enciende desde
    // Navegacion y volver a pulsarla en selección total la apaga
    // (toggle histórico, no solo encendido).
    const ResolveResult resolved =
        loadHotkeysFromText("seleccion.total: m\n");
    CHECK(resolved.diagnostics.empty());

    Editor ed;
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    ed.setRenderer(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);
    ed.setHotkeys(resolved.effective);
    ed.getActiveBufferForTesting().document.restore({"uno dos tres"});

    const HotkeyChord a = hotkeyChord(false, false, false, "a");
    const HotkeyChord m = hotkeyChord(false, false, false, "m");

    // La 'a' default fue reemplazada: se consume sin efecto.
    CHECK(ed.handleHotkeyChord(a));
    CHECK(!ed.getActiveBufferForTesting().selectAllActive);
    CHECK(ed.getStateForTesting() == State::Navegacion);

    // La hotkey reasignada enciende la selección total.
    CHECK(ed.handleHotkeyChord(m));
    CHECK(ed.getActiveBufferForTesting().selectAllActive);

    // Pulsarla de nuevo en selección total la apaga (toggle histórico).
    CHECK(ed.handleHotkeyChord(m));
    CHECK(!ed.getActiveBufferForTesting().selectAllActive);
}

TEST(HotkeyIntegration_PrefixOverrideOldPrefixSuppressed) {
    const ResolveResult resolved = loadHotkeysFromText(
        "prefix: ctrl+g\n"
        "theme.toggle: prefix alt+t\n");
    CHECK(resolved.diagnostics.empty());

    Editor ed;
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    ed.setRenderer(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);
    ed.setHotkeys(resolved.effective);

    const HotkeyChord oldPrefix = hotkeyChord(true, false, false, "k");
    const HotkeyChord newPrefix = hotkeyChord(true, false, false, "g");
    const HotkeyChord s = hotkeyChord(false, false, false, "s");
    // La tecla prefijo vieja queda reemplazada: se consume sin abrir
    // ninguna secuencia.
    CHECK(ed.handleHotkeyChord(oldPrefix));
    CHECK(ed.getStateForTesting() == State::Navegacion);
    // El prefijo nuevo completa los defaults rebasados (Ctrl+G s guarda).
    CHECK(ed.handleHotkeyChord(newPrefix));
    CHECK(ed.handleHotkeyChord(s));
    CHECK(ed.getStateForTesting() == State::SaveAsFileBrowser);
}

TEST(HotkeyIntegration_LetterPrefixContract) {
    // "prefix: z" es una elección explícita del usuario: los defaults
    // globales rebasados bajo el prefijo (app.salir, theme.toggle, ...) son
    // candidatos aplicables en cualquier modo de edición, así que la 'z'
    // inicia la secuencia pendiente también en Interaccion (no cae al
    // texto). La completación contra un comando no aplicable en el modo
    // (navegacion.buscar en Interaccion) se consume sin ejecutarse.
    const ResolveResult resolved = loadHotkeysFromText(
        "prefix: z\n"
        "navegacion.buscar: prefix f\n");
    CHECK(resolved.diagnostics.empty());

    Editor ed;
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    ed.setRenderer(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);
    ed.setHotkeys(resolved.effective);
    ed.getActiveBufferForTesting().document.restore({"gato"});

    // Entrar a Interaccion por la ruta semántica.
    InputEvent enterI;
    enterI.type = InputEventType::InsertChar;
    enterI.text = "i";
    ed.handleEvent(enterI);
    CHECK(ed.getStateForTesting() == State::Interaccion);

    const HotkeyChord z = hotkeyChord(false, false, false, "z");
    const HotkeyChord f = hotkeyChord(false, false, false, "f");

    // 'z' inicia la secuencia pendiente (candidatos globales aplicables).
    CHECK(ed.handleHotkeyChord(z));
    // 'f' completa navegacion.buscar, que no aplica en Interaccion: la
    // secuencia multi-combinación se consume sin ejecutarse.
    CHECK(ed.handleHotkeyChord(f));
    CHECK(ed.getStateForTesting() == State::Interaccion);
    // No se insertó ningún texto.
    CHECK_EQ(ed.getActiveBufferForTesting().document.lineAt(0),
             std::string("gato"));

    // En Navegacion la misma secuencia ejecuta la búsqueda.
    InputEvent esc;
    esc.type = InputEventType::Escape;
    ed.handleEvent(esc);
    CHECK(ed.getStateForTesting() == State::Navegacion);
    CHECK(ed.handleHotkeyChord(z));
    CHECK(ed.handleHotkeyChord(f));
    CHECK(ed.getStateForTesting() != State::Navegacion);
}

TEST(HotkeyIntegration_MousePressResetsPendingSequence) {
    // Una secuencia pendiente queda invalidada por un evento ajeno al
    // teclado: con un click entre Ctrl+K y la siguiente tecla, ésa NO es
    // la segunda parte de la secuencia vieja.
    const ResolveResult resolved =
        loadHotkeysFromText("theme.toggle: prefix alt+t\n");
    CHECK(resolved.diagnostics.empty());

    // Control: sin mouse, Ctrl+K s guarda (abre SaveAs sin nombre).
    Editor ctrl;
    auto spyCtrl = std::make_unique<SpyScreenRenderer>();
    ctrl.setRenderer(std::move(spyCtrl));
    NullSink sinkCtrl;
    ctrl.setSink(sinkCtrl);
    ctrl.setHotkeys(resolved.effective);
    ctrl.getActiveBufferForTesting().document.restore({"uno dos tres"});
    const HotkeyChord prefix = hotkeyChord(true, false, false, "k");
    const HotkeyChord s = hotkeyChord(false, false, false, "s");
    CHECK(ctrl.handleHotkeyChord(prefix));
    CHECK(ctrl.handleHotkeyChord(s));
    CHECK(ctrl.getStateForTesting() == State::SaveAsFileBrowser);

    // Con un click en medio: la secuencia se resetea y la 's' resuelve al
    // default de selección, no a la segunda parte de Ctrl+K s.
    Editor clicked;
    auto spyClicked = std::make_unique<SpyScreenRenderer>();
    clicked.setRenderer(std::move(spyClicked));
    NullSink sinkClicked;
    clicked.setSink(sinkClicked);
    clicked.setHotkeys(resolved.effective);
    clicked.getActiveBufferForTesting().document.restore({"uno dos tres"});
    CHECK(clicked.handleHotkeyChord(prefix));
    InputEvent click = makeMousePressEvent(CellPos{0, 0});
    clicked.handleEvent(click);
    CHECK(clicked.handleHotkeyChord(s));
    CHECK(clicked.getStateForTesting() == State::Seleccion);
}
