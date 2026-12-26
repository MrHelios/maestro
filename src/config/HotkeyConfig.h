#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "platform/HotkeyChord.h"

namespace config {

// Una entrada de diagnóstico estructurada. El parser y el resolver NO
// escriben archivos de log: solo producen estos valores. ConfigStore es el
// único componente que decide persistirlos en maestro.log.
enum class ConfigDiagnosticType {
    UnknownCommand,
    InvalidLine,
    InvalidCombination,
    Conflict,
    ConfigIoError,
};

struct ConfigDiagnostic {
    ConfigDiagnosticType type = ConfigDiagnosticType::InvalidLine;
    int line = 0;               // 1-based; 0 cuando no hay línea asociada
    int otherLine = 0;          // segunda línea en conflictos user-user
    std::string command;        // comando afectado (puede estar vacío)
    std::string description;    // texto completo para maestro.log
    // Datos estructurados extra (útiles para tests y para el log).
    std::string otherCommand;
    std::string hotkey;
    // "user-user" / "user-default" / "".
    std::string conflictKind;
    std::string fallback;
};

enum class HotkeySource {
    Default,
    User,
};

struct HotkeyBinding {
    std::string command;
    HotkeySequence sequence;
    HotkeySource source = HotkeySource::Default;
    int line = 0;
    // true si la combinación se escribió usando el token "prefix" y, por
    // tanto, debe seguir a la tecla prefijo efectiva.
    bool prefixRelative = false;
    // Texto original de la asignación de usuario (para re-expandir "prefix"
    // si la tecla prefijo efectiva cambia durante la resolución).
    std::string rawHotkey;
};

// Catálogo de comandos configurables. Incluye los comandos registrados por
// el Editor y el pseudo-comando "prefix" (que define la tecla prefijo).
const std::vector<std::string>& commandCatalog();
bool isKnownCommand(const std::string& name);

// Capa 1: valores por defecto, siempre completos y sin conflictos.
// `prefix` permite construir la tabla con otra tecla prefijo (útil para
// resolver una personalización de "prefix" antes de comparar secuencias).
class DefaultHotkeys {
public:
    static DefaultHotkeys build(
        const HotkeySequence& prefix = defaultPrefix());

    static HotkeySequence defaultPrefix();

    const std::map<std::string, HotkeyBinding>& bindings() const {
        return bindings_;
    }
    const HotkeyBinding* find(const std::string& command) const;
    const HotkeySequence& prefix() const { return prefix_; }

private:
    void add(const std::string& command, const HotkeySequence& sequence);

    std::map<std::string, HotkeyBinding> bindings_;
    HotkeySequence prefix_;
};

// Capa 2: personalizaciones del usuario más los diagnósticos de parsing.
class UserHotkeys {
public:
    static UserHotkeys parse(const std::string& text);

    const std::map<std::string, HotkeyBinding>& bindings() const {
        return bindings_;
    }
    const std::vector<ConfigDiagnostic>& parseDiagnostics() const {
        return diagnostics_;
    }
    const std::optional<HotkeySequence>& proposedPrefix() const {
        return proposedPrefix_;
    }
    bool empty() const { return bindings_.empty(); }

private:
    std::map<std::string, HotkeyBinding> bindings_;
    std::optional<HotkeySequence> proposedPrefix_;
    std::vector<ConfigDiagnostic> diagnostics_;

    friend std::vector<ConfigDiagnostic> parseHotkeyConfig(
        const std::string& text, UserHotkeys& out);
};

// Capa 3: tabla efectiva. `bindings` contiene los comandos (incluido
// "prefix") ya resueltos. `prefix` es la tecla prefijo efectiva.
class EffectiveHotkeys {
public:
    const std::map<std::string, HotkeyBinding>& bindings() const {
        return bindings_;
    }
    const HotkeyBinding* findCommand(const std::string& command) const;
    const HotkeyBinding* findBySequence(const HotkeySequence& sequence) const;
    bool hasSequencesStartingWith(const HotkeySequence& prefix) const;
    const HotkeySequence& prefix() const { return prefix_; }
    // true si alguna personalización del usuario sobrevivió al resolver.
    bool hasUserCustomization() const { return hasUserCustomization_; }

    // Combinaciones que eran el default de algún comando pero que la
    // configuración efectiva reemplazó (por personalización o por cambio de
    // prefijo). El dispatcher las consume como no-op para que el fallback
    // semántico histórico no siga ejecutando el atajo viejo.
    bool isSuppressedDefault(const HotkeyChord& chord) const;
    // Igual que isSuppressedDefault pero devuelve el binding del default
    // reemplazado (conoce el comando, para que el Editor decida si el
    // fallback histórico habría actuado en el modo actual).
    const HotkeyBinding* findSuppressedDefault(const HotkeyChord& chord) const;
    const std::vector<HotkeySequence>& suppressedDefaults() const {
        return suppressedDefaults_;
    }

    void setBindings(std::map<std::string, HotkeyBinding> b,
                     HotkeySequence prefix, bool hasUserCustomization,
                     std::vector<HotkeySequence> suppressedDefaults = {});
    void setSuppressedDefaultBindings(std::vector<HotkeyBinding> bindings);

private:
    std::map<std::string, HotkeyBinding> bindings_;
    HotkeySequence prefix_;
    bool hasUserCustomization_ = false;
    std::vector<HotkeySequence> suppressedDefaults_;
    std::vector<HotkeyBinding> suppressedDefaultBindings_;
};

struct ResolveResult {
    EffectiveHotkeys effective;
    std::vector<ConfigDiagnostic> diagnostics;
};

// Parser puro de líneas `<command>: <hotkey>`. Los diagnósticos de parsing
// quedan en UserHotkeys; no toca archivos.
std::vector<ConfigDiagnostic> parseHotkeyConfig(const std::string& text,
                                                UserHotkeys& out);

// Parser de una combinación/secuencia. Acepta sinónimos (control/ctrl),
// normaliza mayúsculas/espacios y expande el token "prefix".
bool parseHotkeySequence(const std::string& raw,
                         const HotkeySequence& prefix,
                         HotkeySequence& out,
                         std::string& error);

// Resolución determinística iterativa entre defaults y personalizaciones.
ResolveResult resolveHotkeys(const DefaultHotkeys& defaults,
                             const UserHotkeys& user);

// Conveniencia: parsea el texto y resuelve contra los defaults base.
ResolveResult loadHotkeysFromText(const std::string& text);

const char* diagnosticTypeName(ConfigDiagnosticType type);

// Texto del aviso único del MessageBar (vacío si no hay diagnósticos).
std::string configWarningMessage(const std::vector<ConfigDiagnostic>& diags,
                                 const std::string& logError = {});

}  // namespace config
