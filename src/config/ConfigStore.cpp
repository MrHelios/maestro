#include "config/ConfigStore.h"

#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <pwd.h>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace config {
namespace {

// Plantilla por defecto: lista TODOS los comandos del catálogo con su
// hotkey por defecto, comentadas, para que el usuario encuentre y
// descomente la que quiere cambiar. Debe mantenerse en sincronía con
// DefaultHotkeys::build() (ver ConfigStore_DefaultTemplateCoversCatalog
// en tests/interaction/test_config_store.cpp) y con el bloque printf de
// ensure-user-config en el Makefile.
const char* kDefaultConfigText =
    R"TEMPLATE(# Configuración de hotkeys de Maestro
#
# Este archivo lista todos los comandos con su hotkey por defecto,
# comentadas. Para personalizar uno: descomentá su línea (quitá el #
# del inicio) y cambiá la hotkey. Lo que no se descomente conserva el
# valor por defecto.
#
# Formato: <comando>: <hotkey>  (una asignación por línea)
#
# - Una hotkey tiene un bloque o dos; un bloque es una tecla con sus
#   modificadores naturales (ctrl, también control/ctl; alt; shift).
# - Dos bloques sólo con el token prefix: "buffer.guardar: prefix s".
#   El token prefix se expande a la tecla prefijo (ver la línea
#   prefix): los comandos escritos con él siguen al prefijo si lo
#   cambiás. Los comandos cuyo atajo por defecto empieza con el
#   prefijo (app.salir, buffer.*, git.status, theme.toggle, ...) deben
#   seguir usándolo.
# - Teclas: letras, dígitos, signos, space, tab, enter, esc,
#   backspace, delete, up/down/left/right/home/end/pageup/pagedown.
# - Modificadores admitidos (los que TTY y GUI pueden representar):
#   ctrl/alt con letras y navegación; shift con letras, tab y
#   navegación; ctrl+alt con letras y navegación. ctrl+i/j/m/h y
#   ctrl+shift no se distinguen en el terminal; dígitos, signos y
#   space/enter/esc/backspace/delete sólo van sin modificadores.
# - Mayúsculas y espacios son cosméticos: CONTROL+K == ctrl+k.
# - Las líneas que empiezan con # son comentarios.
# - Los errores no impiden arrancar: se avisan en la barra de mensajes
#   y el detalle queda en maestro.log (misma carpeta; se borra si la
#   configuración está correcta).
#
# Comandos y hotkeys por defecto:

# --- Tecla prefijo ---
# prefix: ctrl+k

# --- Aplicación y archivo ---
# app.salir: prefix q
# app.salir.forzado: prefix ctrl+q
# archivo.renombrar: prefix r

# --- Buffers ---
# buffer.nuevo: prefix n
# buffer.abrir: prefix o
# buffer.guardar: prefix s
# buffer.guardar.como: prefix ctrl+s
# buffer.cerrar: prefix w
# buffer.cerrar.forzado: prefix ctrl+w
# buffer.anterior: prefix b
# buffer.selector: prefix t

# --- Cursor ---
# cursor.mover.arriba: up
# cursor.mover.abajo: down
# cursor.mover.izquierda: left
# cursor.mover.derecha: right
# cursor.mover.inicio: home
# cursor.mover.fin: end
# cursor.pagina.arriba: pageup
# cursor.pagina.abajo: pagedown

# --- Navegación ---
# navegacion.interaccion: i
# navegacion.seleccion: s
# navegacion.buscar: f
# navegacion.ir_a_fila: g
# navegacion.palabra.atras: j
# navegacion.palabra.adelante: k
# navegacion.pegar: p
# navegacion.indentar: }
# navegacion.desindentar: {

# --- Selección ---
# seleccion.total: a
# seleccion.copiar: c
# seleccion.cortar: x
# seleccion.indentar: tab
# seleccion.desindentar: shift+tab
# seleccion.j: shift+j
# seleccion.k: shift+k

# --- Edición ---
# edicion.deshacer: ctrl+u
# edicion.rehacer: ctrl+y

# --- Vista y tema ---
# vista.scroll.arriba: ctrl+up
# vista.scroll.abajo: ctrl+down
# theme.toggle: prefix l

# --- Otros ---
# bracket.jump: prefix m
# git.status: prefix g
)TEMPLATE";

bool writeAllFd(int fd, const std::string& data, std::string* error) {
    std::size_t off = 0;
    while (off < data.size()) {
        const ssize_t n = ::write(fd, data.data() + off, data.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (error) *error = std::strerror(errno);
            return false;
        }
        if (n == 0) {
            if (error) *error = "escritura vacía";
            return false;
        }
        off += static_cast<std::size_t>(n);
    }
    return true;
}

}  // namespace

ConfigPaths resolveConfigPaths(const std::string& xdgConfigHome,
                               const std::string& home) {
    std::filesystem::path base;
    if (!xdgConfigHome.empty()) {
        base = std::filesystem::path(xdgConfigHome);
    } else if (!home.empty()) {
        base = std::filesystem::path(home) / ".config";
    } else {
        base = std::filesystem::path(".config");
    }
    const std::filesystem::path dir = base / "maestro";
    ConfigPaths paths;
    paths.configDir = dir.string();
    paths.configFile = (dir / "maestro.conf").string();
    paths.logFile = (dir / "maestro.log").string();
    return paths;
}

ConfigPaths resolveConfigPathsFromEnv() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::string home = std::getenv("HOME") ? std::getenv("HOME") : "";
    // Si HOME no está definido, resolver el home real por passwd para no
    // terminar escribiendo en un ".config" relativo al cwd.
    if (home.empty()) {
        if (const passwd* pw = ::getpwuid(::getuid())) {
            if (pw->pw_dir) home = pw->pw_dir;
        }
    }
    return resolveConfigPaths(xdg ? xdg : "", home);
}

bool ensureConfigFile(const ConfigPaths& paths, std::string* error) {
    if (paths.configDir.empty() || paths.configFile.empty()) {
        if (error) *error = "ruta de configuración vacía";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(paths.configDir, ec);
    if (ec) {
        if (error) *error = ec.message();
        return false;
    }
    struct stat st{};
    if (::stat(paths.configFile.c_str(), &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
            if (error) *error = "maestro.conf es un directorio";
            return false;
        }
        return true;  // ya existe: nunca se sobrescribe
    }
    if (errno == ENOENT) {
        struct stat lst{};
        if (::lstat(paths.configFile.c_str(), &lst) == 0) {
            if (error) *error = "maestro.conf es un enlace roto";
            return false;
        }
    }
    if (errno != ENOENT) {
        if (error) *error = std::strerror(errno);
        return false;
    }
    const int fd = ::open(paths.configFile.c_str(),
                          O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd < 0) {
        if (errno == EEXIST) {
            // Otra instancia la creó en la carrera: nunca se sobrescribe.
            if (::stat(paths.configFile.c_str(), &st) == 0) {
                if (S_ISDIR(st.st_mode)) {
                    if (error) *error = "maestro.conf es un directorio";
                    return false;
                }
                return true;
            }
            struct stat lst{};
            if (::lstat(paths.configFile.c_str(), &lst) == 0) {
                if (error) *error = "maestro.conf es un enlace roto";
                return false;
            }
            if (error) *error = std::strerror(errno);
            return false;
        }
        if (error) *error = std::strerror(errno);
        return false;
    }
    std::string writeError;
    const bool ok = writeAllFd(fd, kDefaultConfigText, &writeError);
    if (::close(fd) != 0 && ok) {
        writeError = std::strerror(errno);
        ::unlink(paths.configFile.c_str());
        if (error) *error = writeError;
        return false;
    }
    if (!ok) {
        ::unlink(paths.configFile.c_str());
        if (error) *error = writeError;
        return false;
    }
    return true;
}

std::string formatConfigLog(
    const std::vector<ConfigDiagnostic>& diagnostics) {
    std::ostringstream out;
    out << "Maestro - diagnóstico de configuración (maestro.conf)\n";
    for (const ConfigDiagnostic& d : diagnostics) {
        out << "[" << diagnosticTypeName(d.type) << "] ";
        const bool descHasLine =
            d.description.rfind("Línea ", 0) == 0;
        if (d.line > 0 && !descHasLine)
            out << "Línea " << d.line << ": ";
        if (!d.description.empty()) {
            out << d.description;
        } else {
            if (!d.command.empty()) out << "comando '" << d.command << "' ";
            if (!d.otherCommand.empty())
                out << "vs '" << d.otherCommand << "' ";
            if (!d.hotkey.empty()) out << "hotkey '" << d.hotkey << "'";
        }
        out << "\n";
    }
    return out.str();
}

bool writeConfigLog(const std::string& logFile,
                    const std::vector<ConfigDiagnostic>& diagnostics,
                    std::string* error) {
    if (diagnostics.empty()) return true;  // nunca crear/actualizar log vacío
    if (logFile.empty()) {
        if (error) *error = "ruta de log vacía";
        return false;
    }
    const std::string tmp = logFile + ".tmp." + std::to_string(::getpid());
    const int fd = ::open(tmp.c_str(),
                          O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        if (error) *error = std::strerror(errno);
        return false;
    }
    const std::string content = formatConfigLog(diagnostics);
    std::string writeError;
    const bool wrote = writeAllFd(fd, content, &writeError);
    const int closeRc = ::close(fd);
    if (!wrote || closeRc != 0) {
        if (error) {
            *error = wrote ? std::strerror(errno) : writeError;
        }
        ::unlink(tmp.c_str());
        return false;
    }
    if (::rename(tmp.c_str(), logFile.c_str()) != 0) {
        if (error) *error = std::strerror(errno);
        ::unlink(tmp.c_str());
        return false;
    }
    return true;
}

ConfigLoadResult loadConfigForPaths(const ConfigPaths& paths) {
    ConfigLoadResult result;
    result.paths = paths;

    std::error_code existsEc;
    const bool existedBefore =
        std::filesystem::exists(paths.configFile, existsEc);
    bool ioDiagnosticAdded = false;
    std::string ensureError;
    if (!ensureConfigFile(paths, &ensureError)) {
        result.configError = ensureError;
        ConfigDiagnostic d;
        d.type = ConfigDiagnosticType::ConfigIoError;
        d.line = 0;
        d.description =
            "No se pudo crear/verificar maestro.conf ('" + paths.configFile +
            "'): " + ensureError + ". Se usarán los valores por defecto.";
        result.diagnostics.push_back(std::move(d));
        ioDiagnosticAdded = true;
    } else if (!existedBefore && !existsEc) {
        result.configCreated = true;
    }

    std::string text;
    {
        std::ifstream in(paths.configFile, std::ios::binary);
        if (in) {
            std::ostringstream ss;
            ss << in.rdbuf();
            if (in.bad() || ss.fail()) {
                if (result.configError.empty()) {
                    result.configError =
                        "no se pudo leer maestro.conf: " + paths.configFile;
                }
                if (!ioDiagnosticAdded) {
                    ConfigDiagnostic d;
                    d.type = ConfigDiagnosticType::ConfigIoError;
                    d.line = 0;
                    d.description =
                        "No se pudo leer maestro.conf ('" + paths.configFile +
                        "'); se usarán los valores por defecto.";
                    result.diagnostics.push_back(std::move(d));
                    ioDiagnosticAdded = true;
                }
            } else {
                text = ss.str();
            }
        } else {
            std::error_code readEc;
            const bool existsNow =
                std::filesystem::exists(paths.configFile, readEc);
            if (existsNow || readEc) {
                if (result.configError.empty()) {
                    result.configError =
                        "no se pudo leer maestro.conf: " + paths.configFile;
                }
                if (!ioDiagnosticAdded) {
                    ConfigDiagnostic d;
                    d.type = ConfigDiagnosticType::ConfigIoError;
                    d.line = 0;
                    d.description =
                        "No se pudo leer maestro.conf ('" + paths.configFile +
                        "'); se usarán los valores por defecto.";
                    result.diagnostics.push_back(std::move(d));
                }
            }
        }
    }

    UserHotkeys user = UserHotkeys::parse(text);
    ResolveResult resolved = resolveHotkeys(DefaultHotkeys::build(), user);
    result.effective = std::move(resolved.effective);
    for (ConfigDiagnostic& d : resolved.diagnostics)
        result.diagnostics.push_back(std::move(d));

    if (!result.diagnostics.empty()) {
        std::string logError;
        result.logWritten =
            writeConfigLog(paths.logFile, result.diagnostics, &logError);
        if (!result.logWritten) result.logError = logError;
        result.warning =
            configWarningMessage(result.diagnostics, result.logError);
    } else {
        // Política del log: refleja la corrida ACTUAL. Sin errores, un
        // maestro.log viejo de una corrida anterior se elimina (best
        // effort) para no sugerir problemas que ya no existen. Sin
        // diagnósticos nunca se CREA un log (ni vacío ni de otra cosa).
        std::error_code rmEc;
        std::filesystem::remove(paths.logFile, rmEc);
    }
    return result;
}

ConfigLoadResult prepareConfig() {
    return loadConfigForPaths(resolveConfigPathsFromEnv());
}

}  // namespace config
