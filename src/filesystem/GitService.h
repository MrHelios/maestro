#pragma once

#include <memory>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// GitService: inspección de Git para un archivo concreto.
//
// Vive en filesystem/ (fuera de rendering/) y ejecuta la CLI de Git sin shell
// La interfaz es inyectable para tests.
//
// Reglas clave:
//   tracked = (en índice) OR (en HEAD). `ls-files` solo prueba el índice.
//   baseline = blob de HEAD; si el archivo está solo en el índice, vacío.
//   Un error de Git es Unavailable, NUNCA Untracked.
// ---------------------------------------------------------------------------

enum class GitKind {
    Unavailable,   // git ausente, timeout, error de proceso
    NotRepository, // no hay repo o no es work tree
    Untracked,     // repo válido, archivo ni en índice ni en HEAD
    Tracked,       // en índice y/o en HEAD
};

// ---------------------------------------------------------------------------
// Resultado de `git status` sobre el work tree que contiene un archivo.
// Vive acá (junto a IGitService) porque es la misma capa que ejecuta la CLI.
// ---------------------------------------------------------------------------

enum class GitStatusKind {
    Ok,            // repo válido: `files` trae los cambios (puede estar vacío)
    NotRepository, // el archivo no está bajo ningún git
    Unavailable,   // git ausente, timeout, error de proceso
};

struct GitStatusInfo {
    GitStatusKind kind = GitStatusKind::Unavailable;

    std::string root;   // raíz del repo (solo Ok)
    std::string error;  // diagnóstico de Unavailable

    // Rutas RELATIVAS a `root`, en el orden que las emite git status:
    // modificados/borrados trackeados + untracked (uno por archivo, sin
    // colapsar carpetas). Los ignorados por .gitignore no aparecen.
    std::vector<std::string> files;
};

struct GitFileInfo {
    GitKind kind = GitKind::Unavailable;

    std::string root;
    std::string branch;          // rama o "detached @ <hash>"
    std::string headOid;
    bool hasHeadCommit = false;
    bool inIndex = false;
    bool hasHeadBlob = false;
    bool ignored = false;        // el archivo está en .gitignore (solo Untracked)

    bool marksSupported = false; // texto regular, sin filtros/LFS
    std::string skipReason;      // "binary" | "symlink" | "filter" | "too-large"
    bool baselineTruncated = false;

    std::string error;           // diagnóstico de Unavailable

    // Baseline inmutable compartido (cache del servicio + estado del Editor).
    // nullptr = sin blob en HEAD (archivo nuevo en índice / repo sin commits).
    std::shared_ptr<const std::vector<std::string>> headLines;
};

class IGitService {
public:
    virtual ~IGitService() = default;

    // Inspecciona un archivo absoluto. Solo lo usa el worker de inspección.
    virtual GitFileInfo inspect(const std::string& absolutePath) = 0;

    // Libera el cache de una ruta al cerrar/renombrar el buffer.
    virtual void forget(const std::string& absolutePath) = 0;

    // Estado del work tree que contiene `absolutePath` (git status).
    // Consulta SÍNCRONA y sin estado: no usa ni toca el cache de inspect(),
    // por lo que una instancia dedicada puede servirla desde el hilo de UI
    // (así lo hace el Editor con gitStatusService_, instancia separada de la
    // que usa el worker de inspección; el worker sigue siendo el único dueño
    // de la suya).
    //
    // CORTE CONOCIDO (diseño aceptado): al correr en el hilo de UI, en un
    // repo grande (o con muchísimos untracked — que -uall lista archivo por
    // archivo) la interfaz puede congelarse durante la consulta, hasta que
    // termine o hasta las acotaciones del proceso: timeout (kGitTimeoutMs en
    // GitService.cpp) o tope de salida (kGitMaxOutput; superarlo es
    // Unavailable, no un colgado). El diseño es a propósito: el usuario aprieta
    // Ctrl+K g y espera la lista YA, sin pantalla de carga. Si algún día duele
    // en la práctica, la salida de diseño es encolar la consulta por el worker
    // asíncrono (IGitInspector) con un estado "cargando" en la vista.
    virtual GitStatusInfo status(const std::string& absolutePath) = 0;
};

std::unique_ptr<IGitService> makeCliGitService();
std::unique_ptr<IGitService> makeNullGitService();
