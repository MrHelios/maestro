#pragma once

#include <string>
#include <vector>

#include "config/HotkeyConfig.h"

namespace config {

struct ConfigPaths {
    std::string configDir;
    std::string configFile;
    std::string logFile;
};

// Resuelve la ubicación una sola vez: $XDG_CONFIG_HOME/maestro/ o, si la
// variable no está definida/vacía, ~/.config/maestro/.
ConfigPaths resolveConfigPaths(const std::string& xdgConfigHome,
                               const std::string& home);
ConfigPaths resolveConfigPathsFromEnv();

// Crea el directorio y maestro.conf si faltan, sin sobrescribir nunca una
// configuración existente (idempotente, seguro ante carrera con O_EXCL).
bool ensureConfigFile(const ConfigPaths& paths, std::string* error = nullptr);

// Escribe maestro.log sólo si hay diagnósticos. Con errores reemplaza el
// log completo (no mezcla ejecuciones anteriores). Sin errores no crea ni
// modifica el archivo.
bool writeConfigLog(const std::string& logFile,
                    const std::vector<ConfigDiagnostic>& diagnostics,
                    std::string* error = nullptr);

std::string formatConfigLog(
    const std::vector<ConfigDiagnostic>& diagnostics);

struct ConfigLoadResult {
    ConfigPaths paths;
    EffectiveHotkeys effective;
    std::vector<ConfigDiagnostic> diagnostics;
    std::string warning;     // texto para MessageBar; vacío sin errores
    std::string logError;    // error de escritura de maestro.log (si hubo)
    std::string configError; // error creando/leyendo maestro.conf (si hubo)
    bool logWritten = false;
    bool configCreated = false;
};

// Resultado completo de arranque para paths explícitos (testeable sin
// tocar el entorno real).
ConfigLoadResult loadConfigForPaths(const ConfigPaths& paths);

// Arranque real: resuelve XDG/HOME una sola vez, garantiza maestro.conf,
// valida, resuelve y escribe el log únicamente si hay diagnósticos.
ConfigLoadResult prepareConfig();

}  // namespace config
