// Prefijo: file_probe_*
//
// Sondeos de filesystem de solo lectura que usan los avisos de contexto del
// MessageBar (mensaje permanente del Editor). Los casos que dependen de que
// el usuario NO sea root se saltean bajo root: el kernel le concede R_OK/W_OK
// y las comprobaciones de acceso no distinguen.

#include <filesystem>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

#include "test_framework.h"
#include "test_tempfile.h"
#include "filesystem/FileProbe.h"

using testfw::TempFile;

namespace {

bool runningAsRoot() {
    return ::geteuid() == 0;
}

} // namespace

TEST(file_probe_root_concuerde_con_geteuid) {
    CHECK_EQ(filesystem::isRootUser(), runningAsRoot());
}

TEST(file_probe_lectura_y_escritura) {
    TempFile f;
    f.write("contenido\n");
    CHECK(filesystem::fileReadable(f.path));
    CHECK(filesystem::fileWritable(f.path));

    ::chmod(f.path.c_str(), 0444);
    CHECK(filesystem::fileReadable(f.path));
    if (runningAsRoot()) {
        // root siempre puede escribir: el kernel le concede W_OK.
        CHECK(filesystem::fileWritable(f.path));
    } else {
        CHECK(!filesystem::fileWritable(f.path));
    }

    ::chmod(f.path.c_str(), 0000);
    if (!runningAsRoot())
        CHECK(!filesystem::fileReadable(f.path));

    ::chmod(f.path.c_str(), 0644); // restaurar: ~TempFile puede borrarlo
}

TEST(file_probe_inexistente) {
    TempFile f; // la ruta nunca llega a crearse
    CHECK(!std::filesystem::exists(f.path));
    CHECK(!filesystem::fileReadable(f.path));
    CHECK(!filesystem::fileWritable(f.path));
    CHECK(!filesystem::fileLooksBinary(f.path));
}

TEST(file_probe_binario) {
    TempFile texto;
    texto.write("hola mundo\n");
    CHECK(!filesystem::fileLooksBinary(texto.path));

    TempFile bin;
    {
        std::ofstream f(bin.path, std::ios::binary | std::ios::trunc);
        f.write("abc\0def", 7);
    }
    CHECK(filesystem::fileLooksBinary(bin.path));

    TempFile vacio; // vacio: sin NUL, no es binario
    CHECK(!filesystem::fileLooksBinary(vacio.path));
}