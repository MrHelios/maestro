// Prefijo: safe_quit_*

#include "test_support.h"
#include "test_tempfile.h"
#include "helpers/FakeClipboard.h"

TEST(safe_quit_single_saved_exits) {
    Editor ed(std::make_unique<FakeClipboard>());
    CHECK(!ed.active().modified);

    safeQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_single_modified_blocks) {
    Editor ed(std::make_unique<FakeClipboard>());
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    CHECK(ed.active().modified);

    safeQuit(ed);
    CHECK(ed.running_);
    CHECK(ed.statusMessage_.text.find("sin guardar") != std::string::npos);
}

TEST(safe_quit_one_saved_one_modified_from_A) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    type(ed, "modB");
    press(ed, InputEventType::Escape);
    ed.buffers.activateIndex(0);
    CHECK(!ed.buffers.at(0).modified);
    CHECK(ed.buffers.at(1).modified);

    safeQuit(ed);
    CHECK(ed.running_);
}

TEST(safe_quit_active_saved_inactive_modified) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    type(ed, "x");
    press(ed, InputEventType::Escape);
    ed.buffers.activateIndex(0);
    safeQuit(ed);
    CHECK(ed.running_);
}

TEST(safe_quit_active_modified_others_saved) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    newBuffer(ed);
    type(ed, "modActive");
    press(ed, InputEventType::Escape);
    CHECK(!ed.buffers.at(0).modified);
    CHECK(!ed.buffers.at(1).modified);
    CHECK(ed.buffers.at(2).modified);

    safeQuit(ed);
    CHECK(ed.running_);
}

TEST(safe_quit_varios_modificados) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    newBuffer(ed);
    for (int i = 0; i < 3; ++i) 
        ed.buffers.at(i).modified = true;
    safeQuit(ed);
    CHECK(ed.running_);
    CHECK(ed.statusMessage_.text.find("sin guardar") != std::string::npos);
}

TEST(safe_quit_todos_guardados_despues) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    newBuffer(ed);
    for (int i = 0; i < 3; ++i) {
        ed.buffers.at(i).modified = true;
        ed.buffers.at(i).originalSnapshot_ = ed.buffers.at(i).document.snapshot();
        ed.buffers.at(i).modified = false;
    }
    safeQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_no_destruye_buffers) {
    Editor ed(std::make_unique<FakeClipboard>());
    type(ed, "abc");
    press(ed, InputEventType::Escape);
    int cnt = ed.buffers.count();
    auto snap = ed.active().document.snapshot();
    safeQuit(ed);
    CHECK(ed.running_);
    CHECK_EQ(ed.buffers.count(), cnt);
    CHECK(ed.active().document.snapshot() == snap);
}

TEST(safe_quit_reintentar_despues_de_guardar) {
    Editor ed(std::make_unique<FakeClipboard>());
    type(ed, "xyz");
    press(ed, InputEventType::Escape);
    safeQuit(ed);
    CHECK(ed.running_);

    ed.active().modified = false;
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    safeQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_bloquea_forzado_permite) {
    Editor ed(std::make_unique<FakeClipboard>());
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    safeQuit(ed);
    CHECK(ed.running_);

    forcedQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_forzado_varios_modificados) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    newBuffer(ed);
    for (int i = 0; i < 3; ++i) 
        ed.buffers.at(i).modified = true;
    safeQuit(ed);
    CHECK(ed.running_);

    forcedQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_buffer_nuevo_vacio) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    CHECK(!ed.active().modified);

    safeQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_buffer_nuevo_con_contenido) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    type(ed, "contenido");
    press(ed, InputEventType::Escape);
    CHECK(ed.active().modified);

    safeQuit(ed);
    CHECK(ed.running_);
}

TEST(safe_quit_buffer_nuevo_guardado_posterior) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    type(ed, "contenido");
    press(ed, InputEventType::Escape);
    ed.active().modified = false;
    ed.active().originalSnapshot_ = ed.active().document.snapshot();
    safeQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_mixto_integracion) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    type(ed, "modB");
    press(ed, InputEventType::Escape);
    newBuffer(ed);
    newBuffer(ed);
    type(ed, "modD");
    press(ed, InputEventType::Escape);
    CHECK(!ed.buffers.at(0).modified);
    CHECK(ed.buffers.at(1).modified);
    CHECK(!ed.buffers.at(2).modified);
    CHECK(ed.buffers.at(3).modified);

    safeQuit(ed);
    CHECK(ed.running_);

    ed.buffers.at(1).modified = false;
    ed.buffers.at(3).modified = false;
    safeQuit(ed);
    CHECK(!ed.running_);
}

// --------------
// Otros
// --------------

TEST(safe_quit_save_as_copy_prefill_editable_and_moves) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f;
    f.write("hola");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    type(ed, "X");
    press(ed, InputEventType::Escape);
    openSaveAs(ed);  // Ctrl+K Ctrl+S
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::SaveAsFileBrowser));
    CHECK_EQ(ed.saveAsFileName_, std::filesystem::path(f.path).filename().string());

    press(ed, InputEventType::Escape);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
    CHECK(ed.active().modified);

    openSaveAs(ed);
    testfw::TempFile g;
    clearPrompt(ed);
    typePrompt(ed, std::filesystem::path(g.path).filename().string());
    saveAsConfirm(ed);  // Ctrl+S
    CHECK_EQ(ed.active().filename, g.path);
    CHECK(!ed.active().modified);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
}

TEST(safe_quit_salir_sin_modificados) {
    Editor ed(std::make_unique<FakeClipboard>());
    CHECK(!ed.active().modified);

    safeQuit(ed);
    CHECK(!ed.running_);
    CHECK(ed.statusMessage_.text.find("sin guardar") == std::string::npos);
}

TEST(safe_quit_un_buffer_guardado) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; f.write("contenido");
    CHECK(ed.loadIntoActiveBuffer(f.path));
    CHECK(!ed.active().modified);

    safeQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_un_buffer_modificado_cancela) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; f.write("a");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    type(ed, "X");
    press(ed, InputEventType::Escape);
    CHECK(ed.active().modified);

    auto snap = ed.active().document.snapshot();
    int stateBefore = static_cast<int>(ed.state_);
    safeQuit(ed);
    CHECK(ed.running_);
    CHECK_EQ(static_cast<int>(ed.state_), stateBefore);
    CHECK(ed.statusMessage_.text.find("sin guardar") != std::string::npos);
    CHECK(ed.active().document.snapshot() == snap);
}

TEST(safe_quit_varios_todos_guardados) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; f.write("a");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    newBuffer(ed);
    CHECK(!ed.buffers.at(0).modified);
    CHECK(!ed.buffers.at(1).modified);

    safeQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_varios_uno_sin_guardar) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; f.write("A");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    newBuffer(ed);
    type(ed, "modB");
    press(ed, InputEventType::Escape);
    CHECK(!ed.buffers.at(0).modified);
    CHECK(ed.buffers.at(1).modified);

    safeQuit(ed);
    CHECK(ed.running_);
    CHECK(ed.buffers.at(1).modified);
}

TEST(safe_quit_varios_varios_sin_guardar) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    newBuffer(ed);
    for (int i = 0; i < 3; ++i) 
        ed.buffers.at(i).modified = true;
    auto snaps = ed.buffers.at(0).document.snapshot();
    safeQuit(ed);
    CHECK(ed.running_);
    CHECK(ed.statusMessage_.text.find("sin guardar") != std::string::npos);
    for (int i = 0; i < 3; ++i) 
        CHECK(ed.buffers.at(i).modified);
}

TEST(safe_quit_buffer_nuevo_sin_modificaciones) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    CHECK(!ed.active().modified);

    safeQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_buffer_2_nuevo_con_contenido) {
    Editor ed(std::make_unique<FakeClipboard>());
    newBuffer(ed);
    type(ed, "hola");
    press(ed, InputEventType::Escape);
    CHECK(ed.active().modified);

    safeQuit(ed);
    CHECK(ed.running_);
}

TEST(safe_quit_modificar_guardar_q) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; f.write("a");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    type(ed, "x");
    press(ed, InputEventType::Escape);
    CHECK(ed.active().modified);

    save(ed);
    CHECK(!ed.active().modified);

    safeQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_modificar_guardar_modificar_nuevamente) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; f.write("a");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    type(ed, "X");
    press(ed, InputEventType::Escape);
    save(ed);
    CHECK(!ed.active().modified);

    type(ed, "Y");
    press(ed, InputEventType::Escape);
    CHECK(ed.active().modified);

    safeQuit(ed);
    CHECK(ed.running_);
    CHECK(ed.statusMessage_.text.find("sin guardar") != std::string::npos);
}

TEST(safe_quit_q_no_guarda_automaticamente) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; f.write("orig");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    type(ed, "MOD");
    press(ed, InputEventType::Escape);
    auto snap = ed.active().document.snapshot();
    std::string before = snap[0];
    safeQuit(ed);
    CHECK(ed.running_);
    CHECK(ed.active().modified);
    CHECK(ed.active().document.snapshot() == snap);

    std::ifstream in(f.path);
    std::string disk((std::istreambuf_iterator<char>(in)), {});
    CHECK(disk == "orig");
}

TEST(safe_quit_salir_despues_de_guardar_manualmente) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; 
    f.write("a");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    type(ed, "X");
    press(ed, InputEventType::Escape);
    safeQuit(ed);
    CHECK(ed.running_);

    save(ed);
    CHECK(!ed.active().modified);

    safeQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_activo_guardado_inactivo_modificado) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; f.write("A");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    newBuffer(ed);
    type(ed, "Bmod");
    press(ed, InputEventType::Escape);
    ed.buffers.activateIndex(0);
    CHECK(!ed.buffers.at(0).modified);
    CHECK(ed.buffers.at(1).modified);

    safeQuit(ed);
    CHECK(ed.running_);
}

TEST(safe_quit_activo_modificado_resto_guardado) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; f.write("A");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    newBuffer(ed);
    newBuffer(ed);
    ed.buffers.activateIndex(2);
    type(ed, "X");
    press(ed, InputEventType::Escape);
    CHECK(ed.buffers.at(2).modified);
    CHECK(!ed.buffers.at(0).modified);
    CHECK(!ed.buffers.at(1).modified);

    safeQuit(ed);
    CHECK(ed.running_);
}

TEST(safe_quit_cambiar_buffer_despues_cancelada) {
    Editor ed(std::make_unique<FakeClipboard>());
    type(ed, "Amod");
    press(ed, InputEventType::Escape);
    CHECK(ed.buffers.at(0).modified);

    safeQuit(ed);
    CHECK(ed.running_);

    newBuffer(ed);
    CHECK(ed.buffers.at(0).modified);

    ed.buffers.activateIndex(0);
    CHECK(ed.buffers.at(0).modified);
    CHECK(ed.running_);
}

TEST(safe_quit_mensaje_aparece) {
    Editor ed(std::make_unique<FakeClipboard>());
    type(ed, "x");
    press(ed, InputEventType::Escape);
    safeQuit(ed);
    CHECK(ed.statusMessage_.text.find("sin guardar") != std::string::npos);
    CHECK(ed.running_);
}

TEST(safe_quit_mensaje_desaparece) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; f.write("a");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    type(ed, "x");
    press(ed, InputEventType::Escape);
    safeQuit(ed);
    CHECK(ed.statusMessage_.text.find("sin guardar") != std::string::npos);

    save(ed);
    CHECK(!ed.active().modified);

    safeQuit(ed);
    CHECK(!ed.running_);
}

TEST(safe_quit_regresion_ctrl_k_s) {
    Editor ed(std::make_unique<FakeClipboard>());
    testfw::TempFile f; f.write("orig");
    CHECK(ed.loadIntoActiveBuffer(f.path));

    type(ed, "MOD");
    press(ed, InputEventType::Escape);
    CHECK(ed.active().modified);

    save(ed);
    CHECK(!ed.active().modified);

    std::ifstream in(f.path);
    std::string disk((std::istreambuf_iterator<char>(in)), {});
    CHECK(disk.find("MOD") != std::string::npos);
    CHECK(ed.statusMessage_.text.find("Guardado") != std::string::npos);
}
