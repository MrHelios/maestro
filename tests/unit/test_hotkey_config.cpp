// Prefijo: HotkeyConfig_* / UserOverride / ... y resolver (NoConflicts, ...)
//
// Parser y resolver de maestro.conf: capas DefaultHotkeys -> UserHotkeys ->
// EffectiveHotkeys, normalización, conflictos iterativos y diagnósticos
// estructurados (sin tocar archivos ni GUI/TTY).

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "test_framework.h"

#include "config/HotkeyConfig.h"
#include "platform/HotkeyChord.h"

using namespace config;

namespace {

HotkeySequence seq(const HotkeyChord& chord) {
    HotkeySequence s;
    s.chords.push_back(chord);
    return s;
}

HotkeyChord chord(bool ctrl, bool alt, bool shift, const std::string& key) {
    HotkeyChord c;
    c.ctrl = ctrl;
    c.alt = alt;
    c.shift = shift;
    c.key = key;
    return c;
}

bool hasDiagnostic(const ResolveResult& r, ConfigDiagnosticType type) {
    for (const ConfigDiagnostic& d : r.diagnostics)
        if (d.type == type) return true;
    return false;
}

bool effectiveHasConflicts(const EffectiveHotkeys& h) {
    std::set<std::string> seen;
    for (const auto& kv : h.bindings()) {
        if (kv.second.sequence.empty()) continue;
        const std::string c = kv.second.sequence.canonical();
        if (!seen.insert(c).second) return true;
    }
    return false;
}

}  // namespace

// ---------------------------------------------------------------- Parsing

TEST(HotkeyConfig_Defaults) {
    const DefaultHotkeys defaults = DefaultHotkeys::build();
    CHECK_EQ(defaults.bindings().size(), commandCatalog().size());
    for (const std::string& cmd : commandCatalog()) {
        const HotkeyBinding* b = defaults.find(cmd);
        CHECK(b != nullptr);
        if (!b) continue;
        CHECK(b->source == HotkeySource::Default);
        CHECK(!b->sequence.empty());
        CHECK(b->line == 0);
    }
    // Los defaults son siempre válidos y sin conflictos entre sí.
    for (const auto& kv : defaults.bindings()) {
        const HotkeyBinding* bySeq = defaults.find(kv.first);
        CHECK(bySeq != nullptr);
    }
    std::set<std::string> canonical;
    for (const auto& kv : defaults.bindings()) {
        CHECK(canonical.insert(kv.second.sequence.canonical()).second);
    }
    const ResolveResult resolved = loadHotkeysFromText("");
    CHECK(resolved.diagnostics.empty());
    CHECK(!effectiveHasConflicts(resolved.effective));
    CHECK_EQ(resolved.effective.findCommand("app.salir")->sequence.canonical(),
             std::string("ctrl+k q"));
    CHECK_EQ(resolved.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k s"));
}

TEST(UserOverride) {
    const ResolveResult r =
        loadHotkeysFromText("buffer.guardar: prefix alt+s\n");
    CHECK(r.diagnostics.empty());
    const HotkeyBinding* b = r.effective.findCommand("buffer.guardar");
    CHECK(b != nullptr);
    if (b) {
        CHECK(b->source == HotkeySource::User);
        CHECK_EQ(b->sequence.canonical(), std::string("ctrl+k alt+s"));
        CHECK_EQ(b->line, 1);
    }
    // Los demás comandos conservan su default.
    CHECK_EQ(r.effective.findCommand("buffer.abrir")->sequence.canonical(),
             std::string("ctrl+k o"));
}

TEST(PartialOverride) {
    const ResolveResult r = loadHotkeysFromText(
        "# comentario\n"
        "\n"
        "theme.toggle: prefix alt+t\n"
        "buffer.guardar: prefix alt+s   # inline\n");
    CHECK(r.diagnostics.empty());
    CHECK_EQ(r.effective.findCommand("theme.toggle")->sequence.canonical(),
             std::string("ctrl+k alt+t"));
    CHECK_EQ(r.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k alt+s"));
    CHECK(r.effective.findCommand("theme.toggle")->source == HotkeySource::User);
    CHECK_EQ(r.effective.findCommand("app.salir")->sequence.canonical(),
             std::string("ctrl+k q"));
    CHECK(r.effective.findCommand("app.salir")->source == HotkeySource::Default);
}

TEST(UnknownCommand) {
    const ResolveResult r =
        loadHotkeysFromText("buffer.close: ctrl+alt+x\n");
    CHECK_EQ(r.diagnostics.size(), static_cast<std::size_t>(1));
    CHECK(hasDiagnostic(r, ConfigDiagnosticType::UnknownCommand));
    const ConfigDiagnostic& d = r.diagnostics[0];
    CHECK_EQ(d.line, 1);
    CHECK_EQ(d.command, std::string("buffer.close"));
    CHECK(d.description.find("desconocido") != std::string::npos);
    CHECK(d.description.find("buffer.close") != std::string::npos);
    // El comando desconocido no altera la tabla efectiva.
    CHECK(!effectiveHasConflicts(r.effective));
    CHECK_EQ(r.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k s"));
}

TEST(InvalidLine) {
    const ResolveResult r = loadHotkeysFromText(
        "esto no tiene formato\n"
        "buffer.guardar:\n"
        "\n"
        "buffer.nuevo: prefix alt+n\n");
    CHECK(hasDiagnostic(r, ConfigDiagnosticType::InvalidLine));
    bool sawLine1 = false;
    for (const ConfigDiagnostic& d : r.diagnostics) {
        if (d.type != ConfigDiagnosticType::InvalidLine) continue;
        if (d.line == 1) {
            sawLine1 = true;
            CHECK(d.description.find("<command>: <hotkey>") !=
                  std::string::npos);
        }
    }
    CHECK(sawLine1);
    // La línea válida posterior sí se aplica.
    CHECK_EQ(r.effective.findCommand("buffer.nuevo")->sequence.canonical(),
             std::string("ctrl+k alt+n"));
    CHECK_EQ(r.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k s"));
}

TEST(InvalidCombination) {
    const ResolveResult r = loadHotkeysFromText(
        "buffer.guardar: ctrl+\n"
        "buffer.nuevo: tecla_inventada\n");
    std::size_t invalid = 0;
    for (const ConfigDiagnostic& d : r.diagnostics) {
        if (d.type == ConfigDiagnosticType::InvalidCombination) ++invalid;
    }
    CHECK_EQ(invalid, static_cast<std::size_t>(2));
    // Cada asignación inválida conserva el default de su comando.
    CHECK_EQ(r.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k s"));
    CHECK(r.effective.findCommand("buffer.guardar")->source == HotkeySource::Default);
    CHECK_EQ(r.effective.findCommand("buffer.nuevo")->sequence.canonical(),
             std::string("ctrl+k n"));
}

TEST(PrefixOverride) {
    const ResolveResult r = loadHotkeysFromText(
        "prefix: ctrl+g\n"
        "theme.toggle: prefix x\n");
    CHECK(r.diagnostics.empty());
    CHECK_EQ(r.effective.prefix().canonical(), std::string("ctrl+g"));
    CHECK_EQ(r.effective.findCommand("prefix")->sequence.canonical(),
             std::string("ctrl+g"));
    // Los defaults que usan el prefijo se resuelven con el nuevo prefijo.
    CHECK_EQ(r.effective.findCommand("app.salir")->sequence.canonical(),
             std::string("ctrl+g q"));
    CHECK_EQ(r.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+g s"));
    // La personalización con token "prefix" también sigue al nuevo prefijo.
    CHECK_EQ(r.effective.findCommand("theme.toggle")->sequence.canonical(),
             std::string("ctrl+g x"));
    CHECK(r.effective.findCommand("theme.toggle")->source == HotkeySource::User);
    // La secuencia vieja ya no está ocupada por un default.
    const HotkeySequence oldPrefix = seq(chord(true, false, false, "k"));
    const HotkeySequence newPrefix = seq(chord(true, false, false, "g"));
    CHECK(r.effective.findBySequence(newPrefix) != nullptr);
    CHECK(r.effective.findBySequence(oldPrefix) == nullptr);
}

TEST(Parser_DuplicatePrefixLines) {
    // Dos prefijos válidos: manda el primero, el segundo se diagnostica
    // como repetido (la primera declaración es autoritativa).
    const ResolveResult r = loadHotkeysFromText(
        "prefix: ctrl+g\n"
        "prefix: ctrl+b\n");
    CHECK_EQ(r.diagnostics.size(), static_cast<std::size_t>(1));
    CHECK(r.diagnostics[0].type == ConfigDiagnosticType::InvalidLine);
    CHECK_EQ(r.diagnostics[0].line, 2);
    CHECK(r.diagnostics[0].description.find("repetida") != std::string::npos);
    CHECK_EQ(r.effective.prefix().canonical(), std::string("ctrl+g"));

    // Prefijo inválido seguido de uno válido: el primero se diagnostica
    // ("se conserva ctrl+k") y el segundo NO puede aplicarse en silencio,
    // porque contradeciría ese diagnóstico: se reporta como repetido.
    const ResolveResult invalidFirst = loadHotkeysFromText(
        "prefix: ctrl+\n"
        "prefix: ctrl+g\n");
    CHECK_EQ(invalidFirst.diagnostics.size(), static_cast<std::size_t>(2));
    bool sawInvalidFirst = false;
    bool sawRepeatSecond = false;
    for (const ConfigDiagnostic& d : invalidFirst.diagnostics) {
        if (d.line == 1 &&
            d.type == ConfigDiagnosticType::InvalidCombination)
            sawInvalidFirst = true;
        if (d.line == 2 && d.type == ConfigDiagnosticType::InvalidLine)
            sawRepeatSecond = true;
    }
    CHECK(sawInvalidFirst);
    CHECK(sawRepeatSecond);
    // Consistencia: el diagnóstico dice "se conserva ctrl+k" y el prefijo
    // efectivo es realmente ctrl+k.
    CHECK_EQ(invalidFirst.effective.prefix().canonical(),
             std::string("ctrl+k"));
    CHECK(invalidFirst.effective.findCommand("prefix")->source ==
          HotkeySource::Default);
    CHECK_EQ(invalidFirst.effective.findCommand("app.salir")->sequence.canonical(),
             std::string("ctrl+k q"));
}

TEST(Parser_InvalidAssignmentThenValid) {
    // Primera aparición inválida + segunda válida del mismo comando: la
    // primera es autoritativa (conserva el default) y la segunda se
    // diagnostica como repetida en vez de aplicarse en silencio.
    const ResolveResult r = loadHotkeysFromText(
        "buffer.guardar: ctrl+\n"
        "buffer.guardar: ctrl+alt+s\n");
    CHECK_EQ(r.diagnostics.size(), static_cast<std::size_t>(2));
    bool sawInvalidFirst = false;
    bool sawRepeatSecond = false;
    for (const ConfigDiagnostic& d : r.diagnostics) {
        if (d.line == 1 &&
            d.type == ConfigDiagnosticType::InvalidCombination)
            sawInvalidFirst = true;
        if (d.line == 2 && d.type == ConfigDiagnosticType::InvalidLine)
            sawRepeatSecond = true;
    }
    CHECK(sawInvalidFirst);
    CHECK(sawRepeatSecond);
    CHECK_EQ(r.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k s"));
    CHECK(r.effective.findCommand("buffer.guardar")->source ==
          HotkeySource::Default);
}

TEST(Parser_ValidAssignmentThenInvalid) {
    // Primera aparición válida + segunda inválida: la primera se aplica y
    // la segunda se ignora diagnosticada como repetida.
    const ResolveResult r = loadHotkeysFromText(
        "buffer.guardar: prefix alt+s\n"
        "buffer.guardar: zz+\n");
    CHECK_EQ(r.diagnostics.size(), static_cast<std::size_t>(1));
    CHECK(r.diagnostics[0].type == ConfigDiagnosticType::InvalidLine);
    CHECK_EQ(r.diagnostics[0].line, 2);
    CHECK_EQ(r.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k alt+s"));
    CHECK(r.effective.findCommand("buffer.guardar")->source ==
          HotkeySource::User);
}

// --------------------------------------------------------------- Resolver

TEST(NoConflicts) {
    const ResolveResult r = loadHotkeysFromText(
        "buffer.guardar: prefix alt+s\n"
        "buffer.abrir: prefix alt+o\n"
        "theme.toggle: prefix alt+t\n");
    CHECK(r.diagnostics.empty());
    CHECK_EQ(r.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k alt+s"));
    CHECK_EQ(r.effective.findCommand("buffer.abrir")->sequence.canonical(),
             std::string("ctrl+k alt+o"));
    CHECK_EQ(r.effective.findCommand("theme.toggle")->sequence.canonical(),
             std::string("ctrl+k alt+t"));
    CHECK(!effectiveHasConflicts(r.effective));
}

TEST(UserVsUser) {
    const ResolveResult r = loadHotkeysFromText(
        "buffer.guardar: prefix x\n"
        "buffer.abrir: prefix x\n");
    CHECK(hasDiagnostic(r, ConfigDiagnosticType::Conflict));
    CHECK_EQ(r.diagnostics.size(), static_cast<std::size_t>(1));
    const ConfigDiagnostic& d = r.diagnostics[0];
    CHECK_EQ(d.conflictKind, std::string("user-user"));
    CHECK_EQ(d.hotkey, std::string("ctrl+k x"));
    const bool mentionsGuardar =
        d.command == "buffer.guardar" ||
        d.otherCommand == "buffer.guardar" ||
        d.description.find("buffer.guardar") != std::string::npos;
    const bool mentionsAbrir =
        d.command == "buffer.abrir" ||
        d.otherCommand == "buffer.abrir" ||
        d.description.find("buffer.abrir") != std::string::npos;
    CHECK(mentionsGuardar && mentionsAbrir);
    CHECK(!d.fallback.empty());
    // Se anulan ambas personalizaciones y vuelven ambos defaults.
    CHECK_EQ(r.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k s"));
    CHECK(r.effective.findCommand("buffer.guardar")->source == HotkeySource::Default);
    CHECK_EQ(r.effective.findCommand("buffer.abrir")->sequence.canonical(),
             std::string("ctrl+k o"));
    CHECK(r.effective.findCommand("buffer.abrir")->source == HotkeySource::Default);
}

TEST(UserVsDefault) {
    // navegacion.buscar (no global) se personaliza a ctrl+u, que es el
    // default de edicion.deshacer: cede la personalización.
    const ResolveResult r =
        loadHotkeysFromText("navegacion.buscar: ctrl+u\n");
    CHECK(hasDiagnostic(r, ConfigDiagnosticType::Conflict));
    CHECK_EQ(r.diagnostics.size(), static_cast<std::size_t>(1));
    const ConfigDiagnostic& d = r.diagnostics[0];
    CHECK_EQ(d.conflictKind, std::string("user-default"));
    CHECK_EQ(d.hotkey, std::string("ctrl+u"));
    CHECK(d.description.find("navegacion.buscar") != std::string::npos);
    CHECK(d.description.find("edicion.deshacer") != std::string::npos);
    CHECK(d.description.find("por defecto") != std::string::npos);
    // Sólo se anula la personalización; el default del otro comando sigue.
    CHECK_EQ(r.effective.findCommand("navegacion.buscar")->sequence.canonical(),
             std::string("f"));
    CHECK(r.effective.findCommand("navegacion.buscar")->source == HotkeySource::Default);
    CHECK_EQ(r.effective.findCommand("edicion.deshacer")->sequence.canonical(),
             std::string("ctrl+u"));
    CHECK(r.effective.findCommand("edicion.deshacer")->source == HotkeySource::Default);
}

TEST(MultipleUserConflicts) {
    const ResolveResult r = loadHotkeysFromText(
        "buffer.guardar: prefix x\n"
        "buffer.abrir: prefix x\n"
        "navegacion.buscar: ctrl+u\n"
        "theme.toggle: prefix alt+t\n");
    int conflicts = 0;
    for (const ConfigDiagnostic& d : r.diagnostics)
        if (d.type == ConfigDiagnosticType::Conflict) ++conflicts;
    CHECK_EQ(conflicts, 2);
    // Las personalizaciones conflictivas se anulan; la libre sobrevive.
    CHECK(r.effective.findCommand("buffer.guardar")->source == HotkeySource::Default);
    CHECK(r.effective.findCommand("buffer.abrir")->source == HotkeySource::Default);
    CHECK(r.effective.findCommand("navegacion.buscar")->source == HotkeySource::Default);
    CHECK(r.effective.findCommand("theme.toggle")->source == HotkeySource::User);
    CHECK_EQ(r.effective.findCommand("theme.toggle")->sequence.canonical(),
             std::string("ctrl+k alt+t"));
    CHECK(!effectiveHasConflicts(r.effective));
}

TEST(RestoredDefaultConflict) {
    // 1) buffer.abrir se personaliza a prefix x y choca con theme.toggle
    //    (ambas personalizaciones se anulan).
    // 2) Al restaurarse el default de buffer.abrir (ctrl+k o), choca con la
    //    personalización de buffer.nuevo (prefix o), que también se anula.
    const ResolveResult r = loadHotkeysFromText(
        "buffer.abrir: prefix x\n"
        "theme.toggle: prefix x\n"
        "buffer.nuevo: prefix o\n");
    bool userUser = false;
    bool userDefault = false;
    for (const ConfigDiagnostic& d : r.diagnostics) {
        if (d.type != ConfigDiagnosticType::Conflict) continue;
        if (d.conflictKind == "user-user") userUser = true;
        if (d.conflictKind == "user-default" &&
            d.description.find("buffer.nuevo") != std::string::npos)
            userDefault = true;
    }
    CHECK(userUser);
    CHECK(userDefault);
    CHECK_EQ(r.effective.findCommand("buffer.nuevo")->sequence.canonical(),
             std::string("ctrl+k n"));
    CHECK(r.effective.findCommand("buffer.nuevo")->source == HotkeySource::Default);
    CHECK_EQ(r.effective.findCommand("buffer.abrir")->sequence.canonical(),
             std::string("ctrl+k o"));
    CHECK(!effectiveHasConflicts(r.effective));
}

TEST(DefaultsRemainValid) {
    const ResolveResult r = loadHotkeysFromText(
        "no.existe: ctrl+x\n"
        "buffer.guardar: ctrl+\n"
        "buffer.abrir: prefix s\n"
        "theme.toggle: prefix alt+x\n"
        "buffer.nuevo: prefix alt+n\n");
    // Tras cualquier combinación de errores/conflictos siguen existiendo
    // todos los comandos con una secuencia válida y sin duplicados.
    CHECK_EQ(r.effective.bindings().size(), commandCatalog().size());
    for (const std::string& cmd : commandCatalog()) {
        const HotkeyBinding* b = r.effective.findCommand(cmd);
        CHECK(b != nullptr);
        if (b) CHECK(!b->sequence.empty());
    }
    CHECK(!effectiveHasConflicts(r.effective));
    // Defaults no tocados por personalizaciones válidas sobrevivientes.
    CHECK_EQ(r.effective.findCommand("app.salir")->sequence.canonical(),
             std::string("ctrl+k q"));
    CHECK_EQ(r.effective.findCommand("buffer.cerrar")->sequence.canonical(),
             std::string("ctrl+k w"));
    // La personalización conflictiva (buffer.abrir prefix s = default de
    // buffer.guardar) se anuló; las libres sobrevivieron.
    CHECK_EQ(r.effective.findCommand("buffer.abrir")->sequence.canonical(),
             std::string("ctrl+k o"));
    CHECK(r.effective.findCommand("theme.toggle")->source == HotkeySource::User);
    CHECK(r.effective.findCommand("buffer.nuevo")->source == HotkeySource::User);
}

TEST(OrderIndependent) {
    const ResolveResult a = loadHotkeysFromText(
        "buffer.guardar: prefix x\n"
        "buffer.abrir: prefix x\n"
        "buffer.nuevo: prefix alt+n\n");
    const ResolveResult b = loadHotkeysFromText(
        "buffer.nuevo: prefix alt+n\n"
        "buffer.abrir: prefix x\n"
        "buffer.guardar: prefix x\n");
    for (const std::string& cmd : commandCatalog()) {
        const HotkeyBinding* ba = a.effective.findCommand(cmd);
        const HotkeyBinding* bb = b.effective.findCommand(cmd);
        CHECK(ba != nullptr && bb != nullptr);
        if (!ba || !bb) continue;
        CHECK_EQ(ba->sequence.canonical(), bb->sequence.canonical());
        CHECK(ba->source == bb->source);
    }
    CHECK_EQ(a.diagnostics.size(), b.diagnostics.size());
}

TEST(NormalizedBindings) {
    // Sinónimos control/ctrl y mayúsculas/espacios se normalizan antes de
    // comparar; "prefix" se expande y resuelve antes de la secuencia final.
    HotkeySequence parsed;
    std::string err;
    CHECK(parseHotkeySequence("  CONTROL + K ",
                              DefaultHotkeys::defaultPrefix(), parsed, err));
    CHECK(err.empty());
    CHECK_EQ(parsed.canonical(), std::string("ctrl+k"));

    // "PREFIX S" y "prefix s" son la misma asignación normalizada: chocan
    // entre sí y se anulan ambas.
    const ResolveResult normalizedConflict = loadHotkeysFromText(
        "buffer.guardar: PREFIX S\n"
        "buffer.abrir: prefix s\n");
    CHECK(hasDiagnostic(normalizedConflict, ConfigDiagnosticType::Conflict));
    CHECK(normalizedConflict.effective.findCommand("buffer.guardar")->source == HotkeySource::Default);
    CHECK(normalizedConflict.effective.findCommand("buffer.abrir")->source == HotkeySource::Default);

    // El token prefix se expande con el prefijo propuesto (aunque use
    // sinónimos/mayúsculas) y choca con la forma normalizada equivalente.
    const ResolveResult prefixConflict = loadHotkeysFromText(
        "prefix: CONTROL+G\n"
        "buffer.guardar: prefix s\n"
        "buffer.nuevo: PREFIX s\n");
    CHECK(hasDiagnostic(prefixConflict, ConfigDiagnosticType::Conflict));
    CHECK(prefixConflict.effective.findCommand("buffer.guardar")->source == HotkeySource::Default);
    CHECK(prefixConflict.effective.findCommand("buffer.nuevo")->source == HotkeySource::Default);
    CHECK_EQ(prefixConflict.effective.prefix().canonical(),
             std::string("ctrl+g"));
    // Los demás defaults siguen rebasados al prefijo efectivo ctrl+g.
    CHECK_EQ(prefixConflict.effective.findCommand("app.salir")->sequence.canonical(),
             std::string("ctrl+g q"));
}


// ------------------------------------------------- Gramática y catálogo

TEST(Grammar_MultiBlockRequiresPrefixToken) {
    // Dos bloques sin el token prefix son inválidos (aunque las teclas
    // sean válidas): "g f" ya no puede capturar texto en Interacción
    // porque simplemente no se acepta.
    const ResolveResult r = loadHotkeysFromText("navegacion.buscar: g f\n");
    CHECK_EQ(r.diagnostics.size(), static_cast<std::size_t>(1));
    CHECK(r.diagnostics[0].type == ConfigDiagnosticType::InvalidCombination);
    CHECK(r.diagnostics[0].description.find("prefix") != std::string::npos);
    CHECK_EQ(r.effective.findCommand("navegacion.buscar")->sequence.canonical(),
             std::string("f"));
    CHECK(r.effective.findCommand("navegacion.buscar")->source ==
          HotkeySource::Default);
    // Con el token prefix, la secuencia de dos bloques es válida.
    const ResolveResult ok =
        loadHotkeysFromText("navegacion.buscar: prefix z\n");
    CHECK(ok.diagnostics.empty());
    CHECK_EQ(ok.effective.findCommand("navegacion.buscar")->sequence.canonical(),
             std::string("ctrl+k z"));
    CHECK(ok.effective.findCommand("navegacion.buscar")->source ==
          HotkeySource::User);
}

TEST(Grammar_PrefixBoundCommandsRequireToken) {
    // Los comandos cuyo default arranca con la tecla prefijo (globales) no
    // pueden ligarse a una letra suelta ni a secuencias sin token: así no
    // capturan texto en Interacción ni se desincronizan si cambia el prefijo.
    const ResolveResult r = loadHotkeysFromText(
        "buffer.nuevo: z\n"
        "app.salir: x y\n"
        "buffer.guardar: ctrl+alt+s\n"
        "buffer.cerrar.forzado: w\n"
        "theme.toggle: prefix alt+t\n");
    CHECK_EQ(r.diagnostics.size(), static_cast<std::size_t>(4));
    for (const ConfigDiagnostic& d : r.diagnostics) {
        CHECK(d.type == ConfigDiagnosticType::InvalidCombination);
        CHECK(d.line >= 1 && d.line <= 4);
        CHECK(d.description.find("prefix") != std::string::npos);
    }
    CHECK_EQ(r.effective.findCommand("buffer.nuevo")->sequence.canonical(),
             std::string("ctrl+k n"));
    CHECK_EQ(r.effective.findCommand("app.salir")->sequence.canonical(),
             std::string("ctrl+k q"));
    CHECK_EQ(r.effective.findCommand("buffer.guardar")->sequence.canonical(),
             std::string("ctrl+k s"));
    CHECK_EQ(r.effective.findCommand("buffer.cerrar.forzado")->sequence.canonical(),
             std::string("ctrl+k ctrl+w"));
    // La asignación con token sobrevive.
    CHECK_EQ(r.effective.findCommand("theme.toggle")->sequence.canonical(),
             std::string("ctrl+k alt+t"));
    CHECK(r.effective.findCommand("theme.toggle")->source == HotkeySource::User);
    CHECK(!effectiveHasConflicts(r.effective));
}

TEST(Grammar_TokenRequiresExactlyOneFinalChord) {
    // "prefix" solo (sin tecla final) y "prefix" con dos teclas finales
    // son inválidos: el token exige exactamente una combinación final.
    const ResolveResult a =
        loadHotkeysFromText("navegacion.buscar: prefix\n");
    CHECK_EQ(a.diagnostics.size(), static_cast<std::size_t>(1));
    CHECK(a.diagnostics[0].type == ConfigDiagnosticType::InvalidCombination);
    CHECK_EQ(a.effective.findCommand("navegacion.buscar")->sequence.canonical(),
             std::string("f"));

    const ResolveResult b =
        loadHotkeysFromText("navegacion.buscar: prefix f g\n");
    CHECK_EQ(b.diagnostics.size(), static_cast<std::size_t>(1));
    CHECK(b.diagnostics[0].type == ConfigDiagnosticType::InvalidCombination);
    CHECK_EQ(b.effective.findCommand("navegacion.buscar")->sequence.canonical(),
             std::string("f"));
}

TEST(ChordCatalog_RejectsUnsupported) {
    // insert/f1-f12: ningún backend los traduce a HotkeyChord.
    // ctrl+i/j/m: indistinguibles de tab/enter en el terminal.
    // ctrl+shift: el terminal entrega el mismo byte de control.
    // dígitos/signos con modificadores y alt+tab/ctrl+space: la GUI no lo
    // representa (GuiKeySym sin símbolos; WM captura alt+tab).
    struct Case {
        const char* command;
        const char* hotkey;
    };
    static const Case kCases[] = {
        {"navegacion.buscar", "insert"},
        {"navegacion.buscar", "f1"},
        {"navegacion.buscar", "f12"},
        {"navegacion.buscar", "ctrl+i"},
        {"navegacion.buscar", "ctrl+j"},
        {"navegacion.buscar", "ctrl+m"},
        {"navegacion.buscar", "ctrl+h"},
        {"navegacion.buscar", "ctrl+alt+i"},
        {"navegacion.buscar", "ctrl+shift+f"},
        {"navegacion.buscar", "ctrl+1"},
        {"navegacion.buscar", "alt+5"},
        {"navegacion.buscar", "alt+tab"},
        {"navegacion.buscar", "ctrl+space"},
        {"navegacion.buscar", "alt+space"},
        {"navegacion.buscar", "ctrl+enter"},
        {"navegacion.buscar", "shift+1"},
    };
    for (const Case& c : kCases) {
        const ResolveResult r = loadHotkeysFromText(
            std::string(c.command) + ": " + c.hotkey + "\n");
        CHECK_EQ(r.diagnostics.size(), static_cast<std::size_t>(1));
        CHECK(r.diagnostics[0].type ==
              ConfigDiagnosticType::InvalidCombination);
        // Conserva el default.
        CHECK_EQ(r.effective.findCommand(c.command)->sequence.canonical(),
                 DefaultHotkeys::build().find(c.command)->sequence.canonical());
        CHECK(r.effective.findCommand(c.command)->source ==
              HotkeySource::Default);
    }
}

TEST(ChordCatalog_AcceptsSupported) {
    // Combinaciones que TTY y GUI sí pueden representar.
    struct Case {
        const char* command;
        const char* hotkey;
        const char* expected;
    };
    static const Case kCases[] = {
        {"navegacion.buscar", "ctrl+alt+f", "ctrl+alt+f"},
        {"navegacion.buscar", "alt+f", "alt+f"},
        {"navegacion.buscar", "alt+i", "alt+i"},  // ESC+letra desambigua
        {"navegacion.buscar", "shift+f", "shift+f"},
        {"cursor.mover.arriba", "shift+up", "shift+up"},
        {"cursor.mover.fin", "ctrl+end", "ctrl+end"},
        {"cursor.mover.inicio", "alt+home", "alt+home"},
        {"cursor.pagina.abajo", "shift+pagedown", "shift+pagedown"},
        {"vista.scroll.arriba", "ctrl+alt+up", "ctrl+alt+up"},
        {"navegacion.buscar", "space", "space"},
        {"navegacion.buscar", "@", "@"},
        {"navegacion.buscar", "7", "7"},
    };
    for (const Case& c : kCases) {
        const ResolveResult r = loadHotkeysFromText(
            std::string(c.command) + ": " + c.hotkey + "\n");
        CHECK(r.diagnostics.empty());
        CHECK_EQ(r.effective.findCommand(c.command)->sequence.canonical(),
                 std::string(c.expected));
        CHECK(r.effective.findCommand(c.command)->source ==
              HotkeySource::User);
    }
}
