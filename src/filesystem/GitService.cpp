#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <unordered_map>

#include "filesystem/GitService.h"
#include "filesystem/ProcessRunner.h"

namespace {

namespace fs = std::filesystem;

constexpr int kGitTimeoutMs = 4000;
constexpr size_t kGitMaxOutput = 4 * 1024 * 1024;
constexpr size_t kMaxCacheEntries = 64;

// Un resultado de proceso es "error de infraestructura" 
// (git ausente, timeout, kill) y no un exit code de git. 
// En ese caso el servicio devuelve Unavailable en vez de Untracked.
bool spawnOrTimeoutFailed(const ProcessResult& r) {
    if (r.timedOut || r.outputTooLarge) return true;
    if (r.exitCode >= 0) return false;
    return true;
}

std::string trimNewline(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

ProcessResult runGit(const std::string& root, const std::vector<std::string>& args, bool literalPaths = true) {
    std::vector<std::string> argv;
    argv.reserve(args.size() + 4);
    argv.push_back("git");
    if (literalPaths) 
        argv.push_back("--literal-pathspecs");
    argv.push_back("-C");
    argv.push_back(root);
    for (const auto& a : args) 
        argv.push_back(a);
    return runProcess(argv, root, kGitTimeoutMs, kGitMaxOutput);
}

ProcessResult runGitWithInput(const std::string& root, const std::vector<std::string>& args,
                              const std::string& input) {
    std::vector<std::string> argv;
    argv.reserve(args.size() + 3);
    argv.push_back("git");
    argv.push_back("-C");
    argv.push_back(root);
    for (const auto& a : args) 
        argv.push_back(a);
    return runProcessWithInput(argv, root, kGitTimeoutMs, kGitMaxOutput, input);
}

// Busca `.git` ascendiendo por los directorios padres.
// Acepta directorio o archivo (worktrees/submódulos). 
// Devuelve el directorio que contiene .git.
bool findGitDir(const fs::path& start, fs::path& outDir) {
    std::error_code ec;
    fs::path dir = start;
    if (!fs::is_directory(dir, ec)) dir = dir.parent_path();
    while (!dir.empty()) {
        const fs::path dotgit = dir / ".git";
        if (fs::exists(dotgit, ec)) {
            outDir = dir;
            return true;
        }
        const fs::path parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    return false;
}

bool hasNul(const std::string& s) {
    return s.find('\0') != std::string::npos;
}

// Lee como máximo `limit` bytes del archivo y detecta NUL.
bool fileLooksBinary(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) 
        return false;
    std::string buf(8192, '\0');
    in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    buf.resize(static_cast<size_t>(in.gcount()));
    return hasNul(buf);
}

std::shared_ptr<const std::vector<std::string>> parseBlobLines(
    const std::string& blob) {
    auto lines = std::make_shared<std::vector<std::string>>();
    if (blob.empty()) {
        lines->emplace_back();
        return lines;
    }
    size_t start = 0;
    while (start < blob.size()) {
        const size_t nl = blob.find('\n', start);
        if (nl == std::string::npos) {
            std::string line = blob.substr(start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines->push_back(std::move(line));
            break;
        }
        std::string line = blob.substr(start, nl - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines->push_back(std::move(line));
        start = nl + 1;
    }
    // Si el blob termina en '\n' no se agrega una línea vacía extra.
    return lines;
}

bool attrDisablesMarks(const std::string& out) {
    // check-attr -z emite triples <path>\0<attr>\0<value>\0.
    size_t pos = 0;
    std::vector<std::string> fields;
    while (pos <= out.size()) {
        size_t end = out.find('\0', pos);
        if (end == std::string::npos) {
            if (pos < out.size()) fields.push_back(out.substr(pos));
            break;
        }
        fields.push_back(out.substr(pos, end - pos));
        pos = end + 1;
    }
    for (size_t i = 2; i < fields.size(); i += 3) {
        const std::string& v = fields[i];
        if (v != "unspecified" && v != "unset") return true;
    }
    return false;
}

class CliGitService : public IGitService {
public:
    GitFileInfo inspect(const std::string& absolutePath) override;

    void forget(const std::string& absolutePath) override {
        cache_.erase(absolutePath);
    }

    GitStatusInfo status(const std::string& absolutePath) override;

private:
    struct CachedInspection {
        std::string root;
        std::string headOid;
        bool hasHeadCommit = false;
        bool inIndex = false;
        bool hasHeadBlob = false;
        bool marksSupported = false;
        std::shared_ptr<const std::vector<std::string>> headLines;
    };

    std::unordered_map<std::string, CachedInspection> cache_;
};

GitFileInfo CliGitService::inspect(const std::string& absolutePath) {
    GitFileInfo info;
    std::error_code ec;
    fs::path filePath = fs::absolute(absolutePath, ec);
    if (ec) filePath = absolutePath;

    // Repositorio sin procesos: ascender buscando .git.
    fs::path gitDirCandidate;
    if (!findGitDir(filePath, gitDirCandidate)) {
        info.kind = GitKind::NotRepository;
        return info;
    }

    // Raíz autoritativa.
    const fs::path startDir = filePath.has_filename() ? filePath.parent_path() : filePath;
    ProcessResult rootRes = runGit(startDir.string(), {"rev-parse", "--show-toplevel"}, false);
    if (spawnOrTimeoutFailed(rootRes)) {
        info.kind = GitKind::Unavailable;
        info.error = "git rev-parse failed: " + (rootRes.timedOut ? std::string("timeout") : rootRes.stderrText);
        return info;
    }
    if (!rootRes.ok) {
        info.kind = GitKind::NotRepository;
        return info;
    }
    std::string root = trimNewline(rootRes.stdoutText);
    if (root.empty()) {
        info.kind = GitKind::NotRepository;
        return info;
    }
    info.root = root;

    // Rama.
    ProcessResult branchRes = runGit(root, {"symbolic-ref", "--quiet", "--short", "HEAD"}, false);
    if (spawnOrTimeoutFailed(branchRes)) {
        info.kind = GitKind::Unavailable;
        info.error = "git symbolic-ref failed";
        return info;
    }
    if (branchRes.ok) {
        info.branch = trimNewline(branchRes.stdoutText);
    }

    // HEAD.
    ProcessResult headRes = runGit(root, {"rev-parse", "--verify", "HEAD"}, false);
    if (!spawnOrTimeoutFailed(headRes) && headRes.ok) {
        info.hasHeadCommit = true;
        info.headOid = trimNewline(headRes.stdoutText);
    }
    if (info.branch.empty() && info.hasHeadCommit) {
        ProcessResult shortRes = runGit(root, {"rev-parse", "--short", "HEAD"}, false);
        if (shortRes.ok) {
            info.branch = "detached @ " + trimNewline(shortRes.stdoutText);
        }
    }

    // Ruta relativa a la raíz, SIN resolver el último componente:
    // Git versiona un symlink como entrada propia (su blob es el destino),
    // asi que canonicalizar `filePath` entero inspeccionaría el archivo destino
    // en vez del enlace (o daría NotRepository si el destino está fuera del repo).
    // Se canonicalizan solo los directorios padres.
    fs::path canonRoot = fs::weakly_canonical(root, ec);
    if (ec) canonRoot = root;
    fs::path canonFile;
    if (filePath.has_filename()) {
        fs::path parent = filePath.parent_path();
        fs::path canonParent = fs::weakly_canonical(parent, ec);
        if (ec) canonParent = parent;
        canonFile = canonParent / filePath.filename();
    } else {
        canonFile = fs::weakly_canonical(filePath, ec);
        if (ec) canonFile = filePath;
    }
    fs::path rel = canonFile.lexically_relative(canonRoot);

    // Fuera del repo = un COMPONENTE exactamente "..". Un archivo válido
    // llamado "..config" no es un ascenso de directorio.
    const bool hasParentComponent = std::any_of(rel.begin(), rel.end(),
                                                [](const fs::path& component) { return component == ".."; });
    if (rel.empty() || hasParentComponent) {
        info.kind = GitKind::NotRepository;
        return info;
    }
    const std::string relStr = rel.generic_string();

    // Índice.
    ProcessResult lsRes = runGit(root, {"ls-files", "--error-unmatch", "--", relStr});
    if (spawnOrTimeoutFailed(lsRes)) {
        info.kind = GitKind::Unavailable;
        info.error = "git ls-files failed";
        return info;
    }
    info.inIndex = lsRes.ok;

    // Blob de HEAD.
    if (info.hasHeadCommit) {
        ProcessResult catERes = runGit(root, {"cat-file", "-e", info.headOid + ":" + relStr});
        if (spawnOrTimeoutFailed(catERes)) {
            info.kind = GitKind::Unavailable;
            info.error = "git cat-file -e failed";
            return info;
        }
        info.hasHeadBlob = catERes.ok;
    }

    // Trackeado = índice OR HEAD.
    if (!info.inIndex && !info.hasHeadBlob) {
        info.kind = GitKind::Untracked;
        // Un archivo no trackeado pero ignorado por .gitignore no se marca.
        // check-ignore NO acepta --literal-pathspecs ni :(literal): devuelve 128. 
        // Su modo --stdin -z sí trata cada nombre como cadena literal terminada en NUL,
        // sin expandir '*', '?' ni '[]' del nombre real.
        std::string input = relStr;
        input.push_back('\0');
        ProcessResult ciRes = runGitWithInput(root, {"check-ignore", "-z", "--stdin"}, input);
        if (spawnOrTimeoutFailed(ciRes)) {
            info.kind = GitKind::Unavailable;
            info.error = "git check-ignore failed";
            return info;
        }
        info.ignored = ciRes.ok; // exit code 0 => está ignorado
        // Soporte de marcas para archivos Untracked: las mismas reglas de tipo
        // que para trackeados (sin filtros/LFS, porque no hay blob de HEAD).
        info.marksSupported = true;
        if (fs::is_symlink(filePath, ec)) {
            info.marksSupported = false;
            info.skipReason = "symlink";
        } else if (!fs::is_regular_file(filePath, ec)) {
            info.marksSupported = false;
            info.skipReason = "binary";
        } else if (fileLooksBinary(filePath)) {
            info.marksSupported = false;
            info.skipReason = "binary";
        }
        return info;
    }
    info.kind = GitKind::Tracked;

    // Soporte de marcas (tipo de archivo + filtros).
    info.marksSupported = true;
    if (fs::is_symlink(filePath, ec)) {
        info.marksSupported = false;
        info.skipReason = "symlink";
    } else if (!fs::is_regular_file(filePath, ec)) {
        info.marksSupported = false;
        info.skipReason = "binary";
    }

    if (info.marksSupported) {
        ProcessResult attrRes = runGit(root, {"check-attr", "-z", "filter", "ident", "--", relStr});
        if (spawnOrTimeoutFailed(attrRes)) {
            info.kind = GitKind::Unavailable;
            info.error = "git check-attr failed";
            return info;
        }
        if (attrRes.ok && attrDisablesMarks(attrRes.stdoutText)) {
            info.marksSupported = false;
            info.skipReason = "filter";
        }
    }

    // Baseline de HEAD (con reutilización por cache).
    CachedInspection cached;
    const bool haveCached = cache_.find(absolutePath) != cache_.end();
    if (haveCached) cached = cache_[absolutePath];

    std::shared_ptr<const std::vector<std::string>> headLines;
    if (info.hasHeadBlob) {
        const bool same =
            haveCached && cached.root == info.root &&
            cached.headOid == info.headOid &&
            cached.hasHeadCommit == info.hasHeadCommit &&
            cached.inIndex == info.inIndex &&
            cached.hasHeadBlob == info.hasHeadBlob &&
            cached.marksSupported == info.marksSupported;
        if (same && cached.headLines) {
            headLines = cached.headLines;
        } else {
            ProcessResult blobRes = runGit(root, {"cat-file", "blob", info.headOid + ":" + relStr});
            if (blobRes.outputTooLarge) {
                // El blob es demasiado grande para leerse completo:
                // no se puede diffear, pero el archivo sigue siendo trackeado
                // y la rama debe mostrarse. Solo se desactivan las marcas
                // y se registra el truncamiento del baseline.
                info.baselineTruncated = true;
                info.marksSupported = false;
                info.skipReason = "too-large";
            } else if (spawnOrTimeoutFailed(blobRes)) {
                info.kind = GitKind::Unavailable;
                info.error = "git cat-file blob failed";
                return info;
            } else if (!blobRes.ok) {
                // El blob existe (`cat-file -e` lo confirmó) pero no se pudo leer:
                // es un fallo del servicio, no un archivo nuevo.
                // Dejar headLines nulo haría que el Editor pintara todo `Added`.
                info.kind = GitKind::Unavailable;
                info.error = "git cat-file blob failed";
                return info;
            } else {
                if (hasNul(blobRes.stdoutText)) {
                    info.marksSupported = false;
                    info.skipReason = "binary";
                } else {
                    headLines = parseBlobLines(blobRes.stdoutText);
                }
            }
        }
    } else {
        headLines = std::make_shared<const std::vector<std::string>>();
    }

    if (info.marksSupported && fileLooksBinary(filePath.string())) {
        info.marksSupported = false;
        info.skipReason = "binary";
    }

    info.headLines = headLines;

    // Cache (sin locks: solo lo usa el worker).
    if (cache_.size() >= kMaxCacheEntries && !haveCached) {
        cache_.erase(cache_.begin());
    }
    CachedInspection entry;
    entry.root = info.root;
    entry.headOid = info.headOid;
    entry.hasHeadCommit = info.hasHeadCommit;
    entry.inIndex = info.inIndex;
    entry.hasHeadBlob = info.hasHeadBlob;
    entry.marksSupported = info.marksSupported;
    entry.headLines = info.headLines;
    cache_[absolutePath] = std::move(entry);

    return info;
}

// Parsea la salida de `git status --porcelain=v1 -z`. Cada registro es
// "XY <ruta>" terminado en NUL. Los renames/copies (R/C en cualquiera de los
// dos flags) emiten DOS campos NUL-terminados: primero la ruta NUEVA (el
// archivo que existe) y después la VIEJA; se conserva la primera y se descarta
// la segunda. Sin -z los nombres con espacios/UTF-8 llegarían crudos, así que
// el formato -z es el único seguro para rutas arbitrarias.
void parsePorcelainZStatus(const std::string& out,
                           std::vector<std::string>& files) {
    size_t pos = 0;
    while (pos < out.size()) {
        const size_t nul = out.find('\0', pos);
        const size_t end = (nul == std::string::npos) ? out.size() : nul;
        const std::string record = out.substr(pos, end - pos);
        pos = (nul == std::string::npos) ? out.size() : nul + 1;
        // Defensivo: un registro corto ("XY" sin ruta) no aporta nada.
        if (record.size() < 3) continue;
        const char x = record[0];
        const char y = record[1];
        std::string path = record.substr(3);
        if (x == 'R' || x == 'C' || y == 'R' || y == 'C') {
            // Rename/copy: el segundo campo NUL es la ruta vieja. Se descarta
            // (lo que se abre es el archivo destino, que sí existe).
            const size_t nul2 = out.find('\0', pos);
            pos = (nul2 == std::string::npos) ? out.size() : nul2 + 1;
        }
        if (!path.empty()) files.push_back(std::move(path));
    }
}

GitStatusInfo CliGitService::status(const std::string& absolutePath) {
    GitStatusInfo info;
    std::error_code ec;
    fs::path filePath = fs::absolute(absolutePath, ec);
    if (ec) filePath = absolutePath;

    // Mismo criterio que inspect(): ascender buscando .git decide si el
    // archivo está bajo algún git.
    fs::path gitDirCandidate;
    if (!findGitDir(filePath, gitDirCandidate)) {
        info.kind = GitStatusKind::NotRepository;
        return info;
    }

    // Raíz autoritativa.
    const fs::path startDir = filePath.has_filename() ? filePath.parent_path() : filePath;
    ProcessResult rootRes = runGit(startDir.string(), {"rev-parse", "--show-toplevel"}, false);
    if (spawnOrTimeoutFailed(rootRes)) {
        info.kind = GitStatusKind::Unavailable;
        info.error = "git rev-parse failed: " + (rootRes.timedOut ? std::string("timeout") : rootRes.stderrText);
        return info;
    }
    if (!rootRes.ok) {
        info.kind = GitStatusKind::NotRepository;
        return info;
    }
    const std::string root = trimNewline(rootRes.stdoutText);
    if (root.empty()) {
        info.kind = GitStatusKind::NotRepository;
        return info;
    }
    info.root = root;

    // -uall: untracked se lista archivo por archivo (el modo normal colapsa
    // carpetas en "dir/", que no se podrían abrir). Los ignorados no salen
    // (sin --ignored), igual que git status.
    // COSTO: -uall en un repo con muchísimos untracked escanea y emite mucho;
    // la consulta es síncrona (ver IGitService::status: el Editor la sirve
    // desde el hilo de UI). Queda acotada por kGitTimeoutMs y kGitMaxOutput
    // (runProcess mata el proceso y devuelve outputTooLarge/timedOut →
    // spawnOrTimeoutFailed → Unavailable acá abajo).
    ProcessResult stRes = runGit(root, {"status", "--porcelain=v1", "-z",
                                        "--untracked-files=all"}, false);
    if (spawnOrTimeoutFailed(stRes)) {
        info.kind = GitStatusKind::Unavailable;
        info.error = "git status failed: " + (stRes.timedOut ? std::string("timeout") : stRes.stderrText);
        return info;
    }
    if (!stRes.ok) {
        info.kind = GitStatusKind::Unavailable;
        info.error = "git status failed";
        return info;
    }

    parsePorcelainZStatus(stRes.stdoutText, info.files);
    info.kind = GitStatusKind::Ok;
    return info;
}

class NullGitService : public IGitService {
public:
    GitFileInfo inspect(const std::string&) override {
        GitFileInfo info;
        info.kind = GitKind::Unavailable;
        info.error = "git service disabled";
        return info;
    }
    void forget(const std::string&) override {}
    GitStatusInfo status(const std::string&) override {
        GitStatusInfo info;
        info.kind = GitStatusKind::Unavailable;
        info.error = "git service disabled";
        return info;
    }
};

} // namespace

std::unique_ptr<IGitService> makeCliGitService() {
    return std::unique_ptr<IGitService>(new CliGitService());
}

std::unique_ptr<IGitService> makeNullGitService() {
    return std::unique_ptr<IGitService>(new NullGitService());
}
