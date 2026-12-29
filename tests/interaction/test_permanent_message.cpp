// Prefijo: permanent_message_*
//
// Mensaje permanente de contexto: capa de fondo del MessageBar que el Editor
// evalua al cambiar el contexto (abrir/cambiar/guardar/renombrar/cerrar) y
// que los mensajes temporales suplanter hasta caducar.
//
// Reglas que cubren estos tests:
//   - Generalmente no hay mensaje; una condicion activa lo deja fijo.
//   - Prioridad fija: sin lectura > sin escritura > binario > root.
//   - Un mensaje temporal (o un prompt) lo tapa; al limpiarse/caducar,
//     el permanente reaparece solo (effectiveMessage()).
// Los casos de permisos se saltean bajo root: el kernel le concede R_OK/W_OK.

#include "test_framework.h"
#include "test_tempfile.h"
#include "test_support.h"
#include "helpers/spy_screen_renderer.h"

#include <chrono>
#include <fstream>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

#include "filesystem/FileProbe.h"

namespace {

bool runningAsRoot() {
    return ::geteuid() == 0;
}

// Archivo con un NUL en los primeros bytes: heuristica de "binario".
void makeBinary(const std::string& path) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write("abc\0def", 7);
}

constexpr const char* kNoRead  = "El usuario no tiene permisos para leer este archivo";
constexpr const char* kNoWrite = "El usuario no tiene permisos para modificar este archivo";
constexpr const char* kBinary  = "El usuario esta leyendo un binario";
constexpr const char* kRoot    = "El usuario esta usando root";

} // namespace

// ---- Detecciones ----

TEST(permanent_message_buffer_sin_nombre) {
    Editor ed;
    if (runningAsRoot()) {
        // root es global: el aviso aplica incluso sin archivo.
        CHECK_EQ(ed.permanentMessage_.text, std::string(kRoot));
        CHECK(ed.permanentMessage_.kind == MessageKind::Info);
    } else {
        CHECK(ed.permanentMessage_.empty());
        CHECK(ed.effectiveMessage().empty());
    }
}

TEST(permanent_message_archivo_normal) {
    if (runningAsRoot()) SKIP("bajo root aplica el aviso global de root");
    TempDir dir;
    std::string p = dir.file("normal.txt");
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(p));
    CHECK(ed.permanentMessage_.empty());
    CHECK(ed.effectiveMessage().empty());
}

TEST(permanent_message_sin_permiso_de_escritura) {
    if (runningAsRoot()) SKIP("root siempre puede escribir");
    TempDir dir;
    std::string p = dir.file("solo_lectura.txt");
    ::chmod(p.c_str(), 0444);
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(p));
    CHECK_EQ(ed.permanentMessage_.text, std::string(kNoWrite));
    CHECK(ed.permanentMessage_.kind == MessageKind::Warning);
    // Sin mensaje de primer plano, el efectivo es el permanente.
    CHECK_EQ(ed.effectiveMessage().text, std::string(kNoWrite));
    // El aviso contrasta con el guardado real (in-place, ofstream trunc):
    // abrir el 444 para escribir falla con EACCES y save() lo reporta.
    ed.save();
    CHECK_EQ(ed.statusMessage_.text, std::string("Error al guardar."));
    ::chmod(p.c_str(), 0644);
}

TEST(permanent_message_directorio_solo_lectura_con_archivo_escribible) {
    // El guardado es in-place (ofstream trunc sobre la misma ruta): NO
    // necesita permiso de escritura del DIRECTORIO. El aviso modela esa
    // capacidad: archivo escribible dentro de un directorio solo-lectura =>
    // sin aviso, y el guardado funciona igual. Bajo root el contraste se
    // mantiene (el kernel concede todo), asi que no hace falta skip.
    TempDir dir;
    std::string p = dir.file("en_dir_ro.txt");
    ::chmod(dir.path.c_str(), 0555);
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(p));    // leer el directorio sigue permitido
    CHECK(filesystem::fileWritable(p));   // el archivo en si es escribible
    CHECK(ed.permanentMessage_.empty());  // => sin aviso de "no puede modificar"
    ed.save();                            // in-place: el directorio no se toca
    CHECK_EQ(ed.statusMessage_.text, std::string("Guardado."));
    ::chmod(dir.path.c_str(), 0755);      // restaurar: ~TempDir debe poder borrarlo
}

TEST(permanent_message_sin_permiso_de_lectura) {
    if (runningAsRoot()) SKIP("root siempre puede leer");
    TempDir dir;
    std::string p = dir.file("secreto.txt");
    // Caso real: se abre cuando es legible y despues se revoca la lectura
    // (el watcher recarga, falla con PermissionDenied y el refresh de
    // contexto deja el aviso sobre el buffer que ya tenia ruta).
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(p));
    CHECK(ed.permanentMessage_.empty());
    ::chmod(p.c_str(), 0000);
    ed.refreshPermanentMessage();
    CHECK_EQ(ed.permanentMessage_.text, std::string(kNoRead));
    CHECK(ed.permanentMessage_.kind == MessageKind::Error);
    ::chmod(p.c_str(), 0644);
}

TEST(permanent_message_ruta_inatraversable_avisa_sin_lectura) {
    if (runningAsRoot()) SKIP("root atraviesa cualquier directorio");
    TempDir dir;
    std::string subdir = dir.dir("secret");
    std::string p = subdir + "/oculto.txt";
    {
        std::ofstream f(p);
        f << "secreto\n";
    }
    // Sin permiso de traversal en el padre: stat(p) falla con EACCES y
    // exists() devuelve false + permission_denied. No hay que descartarlo
    // como inexistente: el usuario tampoco puede leer el archivo.
    ::chmod(subdir.c_str(), 0000);
    Editor ed;
    ed.getActiveBufferForTesting().filename = p;
    ed.refreshPermanentMessage();
    CHECK_EQ(ed.permanentMessage_.text, std::string(kNoRead));
    CHECK(ed.permanentMessage_.kind == MessageKind::Error);
    ::chmod(subdir.c_str(), 0755); // restaurar: ~TempDir necesita borrarlo
}

TEST(permanent_message_binario) {
    TempDir dir;
    std::string p = dir.file("datos.bin");
    makeBinary(p);
    Editor ed;
    // Aplica incluso bajo root: la prioridad lo deja por encima del aviso.
    CHECK(ed.loadIntoActiveBuffer(p));
    CHECK_EQ(ed.permanentMessage_.text, std::string(kBinary));
    CHECK(ed.permanentMessage_.kind == MessageKind::Warning);
}

// ---- Prioridad fija ----

TEST(permanent_message_prioridad_escritura_sobre_binario) {
    if (runningAsRoot()) SKIP("root siempre puede escribir");
    TempDir dir;
    std::string p = dir.file("binario_ro.txt");
    makeBinary(p);
    ::chmod(p.c_str(), 0444);
    Editor ed;
    // Binario Y sin escritura: gana el aviso de escritura.
    CHECK(ed.loadIntoActiveBuffer(p));
    CHECK_EQ(ed.permanentMessage_.text, std::string(kNoWrite));
    ::chmod(p.c_str(), 0644);
}

TEST(permanent_message_prioridad_lectura_sobre_todo) {
    if (runningAsRoot()) SKIP("root siempre puede leer");
    TempDir dir;
    std::string p = dir.file("binario_sc.txt");
    makeBinary(p);
    ::chmod(p.c_str(), 0000);
    Editor ed;
    // Sin lectura (y sin escritura, y binario): gana el de mayor prioridad.
    ed.getActiveBufferForTesting().filename = p;
    ed.refreshPermanentMessage();
    CHECK_EQ(ed.permanentMessage_.text, std::string(kNoRead));
    ::chmod(p.c_str(), 0644);
}

// ---- Los temporales tienen prioridad ----

TEST(permanent_message_temporal_lo_suplanta_y_vuelve) {
    if (runningAsRoot()) SKIP("root siempre puede escribir");
    TempDir dir;
    std::string p = dir.file("ro.txt");
    ::chmod(p.c_str(), 0444);
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(p));
    const std::string permanente = ed.permanentMessage_.text;
    CHECK(!permanente.empty());

    // Un mensaje temporal lo suplanta mientras dure...
    ed.setActionMessage("Copiado.", MessageKind::Success);
    CHECK_EQ(ed.effectiveMessage().text, std::string("Copiado."));

    // ...y al caducar, el permanente reaparece solo.
    const auto tarde = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    ed.clearExpiredActionMessage(tarde);
    CHECK(ed.statusMessage_.empty());
    CHECK_EQ(ed.effectiveMessage().text, permanente);
    ::chmod(p.c_str(), 0644);
}

TEST(permanent_message_prompt_lo_tapa) {
    if (runningAsRoot()) SKIP("root siempre puede escribir");
    TempDir dir;
    std::string p = dir.file("ro_prompt.txt");
    ::chmod(p.c_str(), 0444);
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(p));
    const std::string permanente = ed.permanentMessage_.text;

    // Un prompt de primer plano (persistente) tambien lo tapa.
    ed.setStatusMessage("ir a fila: ", MessageKind::Prompt);
    CHECK_EQ(ed.effectiveMessage().text, std::string("ir a fila: "));

    // Al limpiarse el prompt, vuelve el permanente.
    ed.setStatusMessage("");
    CHECK_EQ(ed.effectiveMessage().text, permanente);
    ::chmod(p.c_str(), 0644);
}

// ---- Reevaluacion al cambiar el contexto ----

TEST(permanent_message_abrir_normal_limpia_aviso_previo) {
    if (runningAsRoot()) SKIP("bajo root aplica el aviso global de root");
    TempDir dir;
    std::string ro = dir.file("ro.txt");
    std::string ok = dir.file("ok.txt");
    ::chmod(ro.c_str(), 0444);
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(ro));
    CHECK(!ed.permanentMessage_.empty());
    // loadIntoActiveBuffer reemplaza el contenido del buffer activo:
    // al abrir un archivo normal el aviso anterior debe limpiarse.
    CHECK(ed.loadIntoActiveBuffer(ok));
    CHECK(ed.permanentMessage_.empty());
    ::chmod(ro.c_str(), 0644);
}

TEST(permanent_message_cambiar_buffer_reevalua) {
    if (runningAsRoot()) SKIP("bajo root aplica el aviso global de root");
    TempDir dir;
    std::string ro = dir.file("ro.txt");
    ::chmod(ro.c_str(), 0444);
    Editor ed;
    CHECK(ed.loadIntoActiveBuffer(ro));
    CHECK(!ed.permanentMessage_.empty());

    // Un buffer nuevo (sin nombre) deja el aviso de archivo...
    ed.createBuffer();
    CHECK(ed.permanentMessage_.empty());

    // ...y volver al archivo solo-lectura lo trae de vuelta.
    ed.activateBuffer(0);
    CHECK_EQ(ed.permanentMessage_.text, std::string(kNoWrite));
    ::chmod(ro.c_str(), 0644);
}

// ---- Rendering: el frame principal pinta el mensaje resuelto ----

TEST(permanent_message_se_pinta_en_el_message_bar) {
    if (runningAsRoot()) SKIP("bajo root aplica el aviso global de root");
    TempDir dir;
    std::string p = dir.file("ro.txt");
    ::chmod(p.c_str(), 0444);
    auto spyOwner = std::make_unique<SpyScreenRenderer>();
    SpyScreenRenderer& spy = *spyOwner;
    Editor ed(std::move(spyOwner));
    NullSink sink;
    ed.setSink(sink);

    CHECK(ed.loadIntoActiveBuffer(p));
    ed.renderFrame();
    CHECK_EQ(spy.lastChrome.message.text, std::string(kNoWrite));
    CHECK(spy.lastChrome.message.kind == MessageKind::Warning);

    // Con un mensaje temporal activo, el frame lo pinta a el.
    ed.setActionMessage("Copiado.", MessageKind::Success);
    ed.renderFrame();
    CHECK_EQ(spy.lastChrome.message.text, std::string("Copiado."));

    // Al caducar, el frame vuelve al permanente sin ningun otro cambio.
    const auto tarde = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    ed.clearExpiredActionMessage(tarde);
    ed.renderFrame();
    CHECK_EQ(spy.lastChrome.message.text, std::string(kNoWrite));
    ::chmod(p.c_str(), 0644);
}