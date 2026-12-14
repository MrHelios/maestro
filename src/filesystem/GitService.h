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
};

std::unique_ptr<IGitService> makeCliGitService();
std::unique_ptr<IGitService> makeNullGitService();
