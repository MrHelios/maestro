#include <unistd.h>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <vector>

#include "test_framework.h"

#include "filesystem/GitService.h"
#include "filesystem/ProcessRunner.h"


namespace {

namespace fs = std::filesystem;

bool gitAvailable() {
    static const bool ok = runProcess({"git", "--version"}, "", 5000, 1 << 20).ok;
    return ok;
}

struct GitTempRepo {
    std::string path;

    explicit GitTempRepo(const std::string& tag) {
        static int n = 0;
        path = "/tmp/maestro_git_" + std::to_string(static_cast<long>(::getpid())) +
               "_" + tag + "_" + std::to_string(n++);
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    
    ~GitTempRepo() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }

    bool git(std::initializer_list<std::string> args) {
        std::vector<std::string> argv{"git", "-C", path};
        for (const auto& a : args) argv.push_back(a);
        return runProcess(argv, path, 8000, 1 << 20).ok;
    }

    std::string write(const std::string& name, const std::string& content) {
        const std::string p = path + "/" + name;
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
        return p;
    }
};

bool initRepo(GitTempRepo& repo) {
    if (!repo.git({"init", "-q"})) return false;
    repo.git({"config", "user.email", "test@example.com"});
    repo.git({"config", "user.name", "Test"});
    return true;
}

bool commitAll(GitTempRepo& repo, const std::string& msg) {
    if (!repo.git({"add", "-A"})) return false;
    return repo.git({"commit", "-q", "-m", msg});
}

} // namespace

TEST(gitservice_not_repository) {
    GitTempRepo repo("notrepo");
    const std::string p = repo.write("a.txt", "a\n");
    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::NotRepository);
}

TEST(gitservice_untracked) {
    if (!gitAvailable()) SKIP("git no disponible");
    GitTempRepo repo("untracked");
    CHECK(initRepo(repo));

    const std::string p = repo.write("a.txt", "a\n");
    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Untracked);
    CHECK(!info.inIndex);
    CHECK(!info.hasHeadBlob);
    CHECK(!info.branch.empty());
    // Texto regular y no ignorado: el Editor lo pinta entero verde.
    CHECK(info.marksSupported);
    CHECK(!info.ignored);
}

TEST(gitservice_untracked_ignored) {
    if (!gitAvailable()) SKIP("git no disponible");
    GitTempRepo repo("untracked_ignored");
    CHECK(initRepo(repo));

    repo.write(".gitignore", "*.log\n");
    const std::string p = repo.write("build.log", "x\n");
    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Untracked);
    CHECK(info.ignored); // el Editor no reserva columna para ignorados
}

// En argv, check-ignore interpreta el nombre como pathspec: "*.log" puede
// expandirse a OTRO archivo ignorado. 
// Por stdin -z debe consultar el nombre literal y no heredar el estado de ignored.log.
TEST(gitservice_check_ignore_does_not_expand_wildcards_in_filename) {
    if (!gitAvailable()) SKIP("git no disponible");
    GitTempRepo repo("check_ignore_literal");
    CHECK(initRepo(repo));

    repo.write(".gitignore", "ignored.log\n");
    repo.write("ignored.log", "otro\n");
    const std::string p = repo.write("*.log", "literal\n");
    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Untracked);
    CHECK(!info.ignored);
    CHECK(info.marksSupported); // archivo nuevo visible en verde
}

TEST(gitservice_check_ignore_literal_wildcard_filename_can_be_ignored) {
    if (!gitAvailable()) SKIP("git no disponible");
    GitTempRepo repo("check_ignore_literal_ignored");
    CHECK(initRepo(repo));

    repo.write(".gitignore", "*.log\n");
    const std::string p = repo.write("literal?.log", "x\n");
    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Untracked);
    CHECK(info.ignored);
    CHECK(!info.inIndex);
    CHECK(!info.hasHeadBlob);
}

// ".." solo es fuera del repo cuando es un componente completo.
// Un nombre que empieza por dos puntos sigue siendo una entrada válida dentro del repo.
TEST(gitservice_dotdot_prefix_filename_is_not_outside_repo) {
    if (!gitAvailable()) SKIP("git no disponible");
    GitTempRepo repo("dotdot_prefix");
    CHECK(initRepo(repo));

    const std::string p = repo.write("..config", "x\n");
    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Untracked);
    CHECK(!info.branch.empty());
    CHECK(!info.ignored);
}

TEST(gitservice_untracked_binary_disables_marks) {
    if (!gitAvailable()) SKIP("git no disponible");
    GitTempRepo repo("untracked_binary");
    CHECK(initRepo(repo));

    std::string bin = "abc";
    bin.push_back('\0');
    bin += "def";
    const std::string p = repo.write("bin.dat", bin);
    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Untracked);
    CHECK(!info.marksSupported);
    CHECK_EQ(info.skipReason, std::string("binary"));
}

TEST(gitservice_untracked_symlink_disables_marks) {
    if (!gitAvailable()) 
        SKIP("git no disponible");

    GitTempRepo repo("untracked_symlink");
    CHECK(initRepo(repo));

    const std::string target = repo.write("target.txt", "t\n");
    const std::string link = repo.path + "/link.txt";
    std::error_code ec;
    fs::create_symlink(target, link, ec);
    CHECK(!ec);

    auto svc = makeCliGitService();
    auto info = svc->inspect(link);
    // Se inspecciona el enlace, no el destino: sigue siendo Untracked y sin
    // marcas aunque el destino (no trackeado) sí sería elegible.
    CHECK(info.kind == GitKind::Untracked);
    CHECK(!info.inIndex);
    CHECK(!info.hasHeadBlob);
    CHECK(!info.marksSupported);
    CHECK_EQ(info.skipReason, std::string("symlink"));
    CHECK(!info.branch.empty());
}

// El destino del symlink está FUERA del repositorio. Resolver el enlace al
// calcular la ruta relativa daría una ruta con ".." y el servicio devolvería NotRepository;
// el symlink en sí vive dentro del repo y debe inspeccionarse.
TEST(gitservice_symlink_external_target_stays_in_repo) {
    if (!gitAvailable()) SKIP("git no disponible");
    GitTempRepo repo("symlink_external");
    CHECK(initRepo(repo));

    GitTempRepo outside("symlink_external_target");
    const std::string target = outside.write("target.txt", "t\n");
    const std::string link = repo.path + "/link.txt";
    std::error_code ec;
    fs::create_symlink(target, link, ec);
    CHECK(!ec);

    auto svc = makeCliGitService();
    auto info = svc->inspect(link);
    CHECK(info.kind == GitKind::Untracked); // no NotRepository
    CHECK(!info.marksSupported);
    CHECK_EQ(info.skipReason, std::string("symlink"));
    CHECK(!info.branch.empty());
}

// El destino del symlink está DENTRO del repo y está versionado.
// Resolver el enlace haría que el symlink heredara el estado (rama, baseline, marcas)
// del archivo destino; debe seguir siendo un Untracked sin marcas.
TEST(gitservice_symlink_internal_tracked_target_stays_untracked) {
    if (!gitAvailable()) SKIP("git no disponible");
    GitTempRepo repo("symlink_tracked_target");
    CHECK(initRepo(repo));

    const std::string target = repo.write("target.txt", "t\n");
    CHECK(commitAll(repo, "target"));

    const std::string link = repo.path + "/link.txt";
    std::error_code ec;
    fs::create_symlink(target, link, ec);
    CHECK(!ec);

    auto svc = makeCliGitService();
    auto info = svc->inspect(link);
    CHECK(info.kind == GitKind::Untracked);
    CHECK(!info.inIndex);
    CHECK(!info.hasHeadBlob);
    CHECK(!info.marksSupported);
    CHECK_EQ(info.skipReason, std::string("symlink"));
}

// `cat-file -e` confirma que el blob de HEAD existe, pero leerlo puede fallar
// (objeto corrupto). No debe quedar Tracked con `headLines` nulo: el Editor
// el Editor interpretaría "sin baseline" y pintaría todo como agregado. 
// Es Unavailable.
TEST(gitservice_corrupt_head_blob_is_unavailable) {
    if (!gitAvailable()) SKIP("git no disponible");
    GitTempRepo repo("corrupt_blob");
    CHECK(initRepo(repo));

    const std::string p = repo.write("a.txt", "one\ntwo\n");
    CHECK(commitAll(repo, "first"));

    auto rev = runProcess({"git", "-C", repo.path, "rev-parse", "HEAD:a.txt"}, repo.path, 8000, 1 << 20);
    CHECK(rev.ok);
    std::string oid = rev.stdoutText;
    while (!oid.empty() && (oid.back() == '\n' || oid.back() == '\r'))
        oid.pop_back();
    CHECK_EQ(oid.size(), static_cast<size_t>(40));

    // Los objetos sueltos son de solo lectura: habilitar escritura y corromper.
    const std::string obj = repo.path + "/.git/objects/" + oid.substr(0, 2) + "/" + oid.substr(2);
    std::error_code ec;
    fs::permissions(obj, fs::perms::owner_write, fs::perm_options::add, ec);
    {
        std::ofstream f(obj, std::ios::binary | std::ios::trunc);
        f << "garbage";
    }
    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Unavailable);
    CHECK(info.headLines == nullptr);
}

TEST(gitservice_tracked_head) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("tracked");
    CHECK(initRepo(repo));

    const std::string p = repo.write("a.txt", "a\nb\n");
    CHECK(commitAll(repo, "first"));

    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Tracked);
    CHECK(info.inIndex);
    CHECK(info.hasHeadCommit);
    CHECK(info.hasHeadBlob);
    CHECK(!info.branch.empty());
    CHECK(info.marksSupported);
    CHECK(info.headLines != nullptr);
    CHECK_EQ(info.headLines->size(), 2u);
    CHECK_EQ((*info.headLines)[0], std::string("a"));
    CHECK_EQ((*info.headLines)[1], std::string("b"));
}

TEST(gitservice_tracked_only_in_index) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("staged");
    CHECK(initRepo(repo));

    const std::string p = repo.write("new.txt", "x\ny\n");
    CHECK(repo.git({"add", "-A"}));

    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Tracked);
    CHECK(info.inIndex);
    CHECK(!info.hasHeadBlob);
    CHECK(info.headLines != nullptr);
    CHECK(info.headLines->empty());
}

TEST(gitservice_head_deleted_from_index) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("rmcached");
    CHECK(initRepo(repo));

    const std::string p = repo.write("a.txt", "a\n");
    CHECK(commitAll(repo, "first"));
    CHECK(repo.git({"rm", "--cached", "a.txt"}));

    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Tracked);
    CHECK(!info.inIndex);
    CHECK(info.hasHeadBlob);
}

TEST(gitservice_detached_branch) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("detached");
    CHECK(initRepo(repo));

    const std::string p = repo.write("a.txt", "a\n");
    CHECK(commitAll(repo, "first"));
    CHECK(repo.git({"checkout", "-q", "--detach"}));

    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Tracked);
    CHECK_EQ(info.branch.rfind("detached @ ", 0), 0u);
}

TEST(gitservice_no_commits) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("nocommits");
    CHECK(initRepo(repo));

    const std::string p = repo.write("a.txt", "a\n");
    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Untracked);
    CHECK(!info.hasHeadCommit);
}

TEST(gitservice_literal_pathspec) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("literal");
    CHECK(initRepo(repo));

    const std::string p = repo.write("a*b[1]?.txt", "content\n");
    CHECK(commitAll(repo, "literal"));

    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Tracked);
    CHECK(info.marksSupported);
}

TEST(gitservice_binary) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("binary");
    CHECK(initRepo(repo));

    std::string bin = "abc";
    bin.push_back('\0');
    bin += "def";
    const std::string p = repo.write("bin.dat", bin);
    CHECK(commitAll(repo, "binary"));

    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Tracked);
    CHECK(!info.marksSupported);
    CHECK_EQ(info.skipReason, std::string("binary"));
}

TEST(gitservice_symlink) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("symlink");
    CHECK(initRepo(repo));

    const std::string target = repo.write("target.txt", "t\n");
    const std::string link = repo.path + "/link.txt";
    std::error_code ec;
    fs::create_symlink(target, link, ec);
    CHECK(!ec);
    CHECK(commitAll(repo, "symlink"));

    auto svc = makeCliGitService();
    auto info = svc->inspect(link);
    CHECK(info.kind == GitKind::Tracked);
    CHECK(!info.marksSupported);
    CHECK_EQ(info.skipReason, std::string("symlink"));
}

TEST(gitservice_path_with_spaces_and_utf8) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("unicode");
    CHECK(initRepo(repo));
    const std::string p = repo.write("archivo con espacios ñandú.txt", "uno\ndos\n");
    CHECK(commitAll(repo, "unicode"));

    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Tracked);
    CHECK(info.marksSupported);
    CHECK(info.headLines != nullptr);
    CHECK_EQ(info.headLines->size(), 2u);
    CHECK_EQ((*info.headLines)[1], std::string("dos"));
}

// Un atributo `filter` o `ident` desactiva las marcas
// (el blob de HEAD no representa el contenido de trabajo), 
// sin perder la rama ni el tracked.
TEST(gitservice_filter_attribute_disables_marks) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("filter");
    CHECK(initRepo(repo));
    CHECK(repo.git({"config", "filter.test.clean", "cat"}));
    CHECK(repo.git({"config", "filter.test.smudge", "cat"}));

    repo.write(".gitattributes", "*.bin.txt filter=test\n");
    const std::string p = repo.write("a.bin.txt", "x\ny\n");
    CHECK(commitAll(repo, "filter"));

    auto svc = makeCliGitService();
    auto info = svc->inspect(p);
    CHECK(info.kind == GitKind::Tracked);
    CHECK(!info.marksSupported);
    CHECK_EQ(info.skipReason, std::string("filter"));
}

TEST(gitservice_baseline_reused) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("reuse");
    CHECK(initRepo(repo));

    const std::string p = repo.write("a.txt", "a\nb\n");
    CHECK(commitAll(repo, "first"));

    auto svc = makeCliGitService();
    auto first = svc->inspect(p);
    auto second = svc->inspect(p);
    CHECK(first.headLines != nullptr);
    CHECK(first.headLines.get() == second.headLines.get());
}

TEST(gitservice_forget_does_not_break) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("forget");
    CHECK(initRepo(repo));

    const std::string p = repo.write("a.txt", "a\n");
    CHECK(commitAll(repo, "first"));

    auto svc = makeCliGitService();
    auto first = svc->inspect(p);
    svc->forget(p);
    auto second = svc->inspect(p);
    CHECK(first.headLines != nullptr);
    CHECK(second.headLines != nullptr);
    CHECK(first.headLines.get() != second.headLines.get());
}

// ---------------------------------------------------------------------------
// IGitService::status (git status para la lista de cambios, Ctrl+K g)
// ---------------------------------------------------------------------------

bool hasFile(const std::vector<std::string>& files, const std::string& name) {
    for (const auto& f : files)
        if (f == name) return true;
    return false;
}

TEST(gitservice_status_not_repository) {
    // Directorio sin .git: el archivo no está bajo ningún git.
    GitTempRepo repo("status_notrepo");
    const std::string p = repo.write("a.txt", "a\n");
    auto svc = makeCliGitService();
    auto info = svc->status(p);
    CHECK(info.kind == GitStatusKind::NotRepository);
    CHECK(info.files.empty());
}

TEST(gitservice_status_clean_repo) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("status_clean");
    CHECK(initRepo(repo));
    repo.write("a.txt", "a\n");
    CHECK(commitAll(repo, "first"));

    auto svc = makeCliGitService();
    auto info = svc->status(repo.path + "/a.txt");
    CHECK(info.kind == GitStatusKind::Ok);
    CHECK(!info.root.empty());
    CHECK(info.files.empty());
}

TEST(gitservice_status_lists_modified_and_untracked_not_ignored) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("status_mixed");
    CHECK(initRepo(repo));
    repo.write(".gitignore", "*.log\n");
    repo.write("tracked.txt", "uno\n");
    CHECK(commitAll(repo, "first"));

    // Trackeado modificado + untracked + ignorado.
    repo.write("tracked.txt", "uno\ndos\n");
    repo.write("nuevo.txt", "x\n");
    repo.write("build.log", "ignorado\n");

    auto svc = makeCliGitService();
    auto info = svc->status(repo.path + "/tracked.txt");
    CHECK(info.kind == GitStatusKind::Ok);
    CHECK_EQ(info.files.size(), size_t(2));
    CHECK(hasFile(info.files, "tracked.txt"));
    CHECK(hasFile(info.files, "nuevo.txt"));
    CHECK(!hasFile(info.files, "build.log")); // ignorado: git status no lo lista
}

TEST(gitservice_status_rename_keeps_new_path) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("status_rename");
    CHECK(initRepo(repo));
    repo.write("viejo.txt", "v\n");
    CHECK(commitAll(repo, "first"));
    CHECK(repo.git({"mv", "viejo.txt", "nuevo.txt"}));

    auto svc = makeCliGitService();
    auto info = svc->status(repo.path + "/nuevo.txt");
    CHECK(info.kind == GitStatusKind::Ok);
    // El rename se emite como `R  <nuevo>\0<viejo>\0`: se queda la ruta
    // NUEVA (la que existe y se puede abrir), nunca la vieja.
    CHECK_EQ(info.files.size(), size_t(1));
    CHECK_EQ(info.files[0], std::string("nuevo.txt"));
}

TEST(gitservice_status_deleted_file_listed) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("status_deleted");
    CHECK(initRepo(repo));
    repo.write("a.txt", "a\n");
    repo.write("b.txt", "b\n");
    CHECK(commitAll(repo, "first"));
    CHECK(repo.git({"rm", "-q", "a.txt"}));

    auto svc = makeCliGitService();
    auto info = svc->status(repo.path + "/b.txt");
    CHECK(info.kind == GitStatusKind::Ok);
    // Un borrado del work tree también es un cambio de git status.
    CHECK(hasFile(info.files, "a.txt"));
}

TEST(gitservice_status_untracked_files_listed_individually) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("status_uall");
    CHECK(initRepo(repo));
    repo.write("a.txt", "a\n");
    CHECK(commitAll(repo, "first"));

    // Carpeta entera untracked: -uall la lista archivo por archivo (el modo
    // normal la colapsaría en "dir/").
    std::error_code ec;
    fs::create_directories(repo.path + "/sub", ec);
    repo.write("sub/one.txt", "1\n");
    repo.write("sub/two.txt", "2\n");

    auto svc = makeCliGitService();
    auto info = svc->status(repo.path + "/a.txt");
    CHECK(info.kind == GitStatusKind::Ok);
    CHECK_EQ(info.files.size(), size_t(2));
    CHECK(hasFile(info.files, "sub/one.txt"));
    CHECK(hasFile(info.files, "sub/two.txt"));
}

TEST(gitservice_status_paths_with_spaces_and_utf8) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("status_unicode");
    CHECK(initRepo(repo));
    const std::string name = "archivo con espacios ñandú.txt";
    repo.write(name, "uno\n");
    CHECK(commitAll(repo, "unicode"));
    repo.write(name, "uno\ndos\n");

    auto svc = makeCliGitService();
    auto info = svc->status(repo.path + "/" + name);
    CHECK(info.kind == GitStatusKind::Ok);
    // El formato -z no cita ni escapa nombres: llega crudo.
    CHECK_EQ(info.files.size(), size_t(1));
    CHECK_EQ(info.files[0], name);
}

TEST(gitservice_status_file_in_subdirectory) {
    if (!gitAvailable()) SKIP("git no disponible");

    GitTempRepo repo("status_subdir");
    CHECK(initRepo(repo));
    std::error_code ec;
    fs::create_directories(repo.path + "/sub", ec);
    repo.write("sub/x.txt", "x\n");
    CHECK(commitAll(repo, "first"));
    repo.write("sub/x.txt", "x\ny\n");

    // Se consulta desde un archivo del subdirectorio: la raíz se detecta
    // ascendiendo y las rutas son relativas a ella.
    auto svc = makeCliGitService();
    auto info = svc->status(repo.path + "/sub/x.txt");
    CHECK(info.kind == GitStatusKind::Ok);
    CHECK_EQ(info.files.size(), size_t(1));
    CHECK_EQ(info.files[0], std::string("sub/x.txt"));
}

TEST(processrunner_exit_codes) {
    auto ok = runProcess({"/bin/true"}, "", 5000, 4096);
    CHECK(ok.ok);
    CHECK_EQ(ok.exitCode, 0);

    auto bad = runProcess({"/bin/false"}, "", 5000, 4096);
    CHECK(!bad.ok);
    CHECK_EQ(bad.exitCode, 1);
}

TEST(processrunner_timeout) {
    auto r = runProcess({"/bin/sleep", "2"}, "", 50, 4096);
    CHECK(!r.ok);
    CHECK(r.timedOut);
}

TEST(processrunner_output_too_large) {
    auto r = runProcess({"/usr/bin/yes"}, "", 2000, 1024);
    CHECK(!r.ok);
    CHECK(r.outputTooLarge);
}

TEST(processrunner_stdout_and_stderr) {
    auto r = runProcess({"/bin/sh", "-c", "echo out; echo err >&2"}, "", 5000, 4096);
    CHECK(r.ok);
    CHECK_EQ(r.stdoutText, std::string("out\n"));
    CHECK_EQ(r.stderrText, std::string("err\n"));
}

TEST(processrunner_stdin_literal_input) {
    const std::string input = "linea *\nlinea ?\n";
    auto r = runProcessWithInput({"/bin/cat"}, "", 5000, 4096, input);
    CHECK(r.ok);
    CHECK_EQ(r.stdoutText, input);
}

TEST(processrunner_nonexistent_command) {
    auto r = runProcess({"/definitely/not/a/command_xyz"}, "", 5000, 4096);
    CHECK(!r.ok);
    CHECK_EQ(r.exitCode, -1);
    CHECK(!r.timedOut);
}
