// Prefijo: scroll_tty_*

#include <memory>
#include <unistd.h>
#include <fcntl.h>

#include "test_support.h"
#include "test_tempfile.h"

#include "rendering/tty/TtyRenderer.h"
#include "rendering/Sink.h"
#include "rendering/tty/TtySink.h"
#include "platform/tty/Terminal.h"

TEST(scroll_tty_up_moves_viewport) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("line " + std::to_string(i));
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.top = 20;
    ed.active().cursor.line = 25;
    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.active().viewport.top, 17);
    CHECK_EQ(ed.active().cursor.line, 25);
}

TEST(scroll_tty_down_moves_viewport) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("line " + std::to_string(i));
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.top = 20;
    ed.active().cursor.line = 22;
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.active().viewport.top, 23);
    CHECK_EQ(ed.active().cursor.line, 22);
}

TEST(scroll_tty_up_clamps_at_top) {
    Editor ed;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i) 
        lines.push_back("l");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.top = 1;
    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.active().viewport.top, 0);

    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.active().viewport.top, 0);
}

TEST(scroll_tty_down_clamps_at_bottom) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i) 
        lines.push_back("l");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.top = 38;
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.active().viewport.top, 40);

    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.active().viewport.top, 40);
}

TEST(scroll_tty_does_not_move_cursor) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("l");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.top = 50;
    ed.active().cursor.line = 50;
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.active().viewport.top, 53);
    CHECK_EQ(ed.active().cursor.line, 50);
}

TEST(scroll_tty_in_selection_does_not_extend) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("l");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.top = 20;
    ed.active().cursor.line = 22;
    enterSeleccion(ed);
    int topBefore = ed.active().viewport.top;
    int cursorBefore = ed.active().cursor.line;
    press(ed, InputEventType::ScrollDown);
    CHECK(ed.active().viewport.top > topBefore);
    CHECK_EQ(ed.active().cursor.line, cursorBefore);
}

TEST(scroll_tty_does_not_snap_back_on_render) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    NullSink null;
    ed.setSink(null);
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("line " + std::to_string(i));
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 80;
    ed.active().viewport.top = 50;
    ed.active().cursor.line = 50;
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.active().viewport.top, 53);
    CHECK_EQ(ed.active().cursor.line, 50);

    ed.renderFrame();
    CHECK_EQ(ed.active().viewport.top, 53);
    CHECK_EQ(ed.active().cursor.line, 50);

    press(ed, InputEventType::ScrollUp);
    ed.renderFrame();
    CHECK_EQ(ed.active().viewport.top, 50);
}

// Regresion: el scroll con rueda (vista.scroll.*) debe persistir entre
// renders, igual que el scrollbar. El sello suppressScrollToCursor_ es de
// un solo render: el segundo render (cualquier evento posterior: mouse,
// blink, timer, git) devolvia el viewport al cursor.
TEST(scroll_tty_wheel_scroll_persists_across_renders) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    NullSink null;
    ed.setSink(null);
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i)
        lines.push_back("line " + std::to_string(i));
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 80;
    ed.active().viewport.top = 50;
    ed.active().cursor.line = 50;

    // Rueda hacia abajo: el cursor (50) queda fuera, arriba del viewport.
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.active().viewport.top, 53);
    CHECK_EQ(ed.active().cursor.line, 50);

    // Varios renders consecutivos (como los que produce cualquier evento
    // posterior: mouse, blink, timer): el scroll manual debe mantenerse.
    for (int i = 0; i < 3; ++i) {
        ed.renderFrame();
        CHECK_EQ(ed.active().viewport.top, 53);
        CHECK_EQ(ed.active().cursor.line, 50);
    }

    // Igual hacia arriba: el cursor queda fuera, abajo del viewport.
    ed.active().viewport.top = 50;
    ed.active().cursor.line = 60;
    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.active().viewport.top, 47);
    for (int i = 0; i < 3; ++i) {
        ed.renderFrame();
        CHECK_EQ(ed.active().viewport.top, 47);
        CHECK_EQ(ed.active().cursor.line, 60);
    }
}

TEST(scroll_tty_small_file_no_move) {
    Editor ed;
    ed.active().document.restore({"a", "b", "c"});
    ed.active().viewport.height = 10;
    ed.active().viewport.top = 0;
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.active().viewport.top, 0);

    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.active().viewport.top, 0);
}

TEST(scroll_tty_renders_new_window) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("line " + std::to_string(i));
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 80;
    ed.active().viewport.top = 10;
    ed.active().cursor.line = 12;
    TtyRenderer r;
    std::string before = r.buildScreen(ed.active().document, ed.active().cursor, 
                                       ed.active().viewport, "t", false, makeChromeRequest("", ed.state_), std::nullopt);
    press(ed, InputEventType::ScrollDown);
    std::string after = r.buildScreen(ed.active().document, ed.active().cursor, 
                                       ed.active().viewport, "t", false, makeChromeRequest("", ed.state_), std::nullopt);
    CHECK(before != after);
    CHECK(contains(after, "line 13"));
}

TEST(scroll_tty_repeated_up_clamps_at_top) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("l");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 20;
    ed.active().viewport.top = 40;
    ed.active().cursor.line = 50;
    for (int i = 0; i < 1000; ++i) 
        press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.active().viewport.top, 0);
    CHECK(ed.active().viewport.top >= 0);
    CHECK_EQ(ed.active().cursor.line, 50);
}

TEST(scroll_tty_repeated_down_clamps_at_max) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("l");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 20;
    ed.active().viewport.top = 10;
    ed.active().cursor.line = 15;
    for (int i = 0; i < 1000; ++i) 
        press(ed, InputEventType::ScrollDown);
    int maxTop = 100 - 20;
    CHECK_EQ(ed.active().viewport.top, maxTop);
    CHECK(ed.active().viewport.top <= maxTop);
    CHECK_EQ(ed.active().cursor.line, 15);
}

TEST(scroll_tty_never_negative_nor_beyond_eof) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("l");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 20;
    ed.active().cursor.line = 10;
    for (int i = 0; i < 500; ++i) 
        press(ed, InputEventType::ScrollUp);
    CHECK(ed.active().viewport.top >= 0);

    for (int i = 0; i < 1000; ++i) 
        press(ed, InputEventType::ScrollDown);
    CHECK(ed.active().viewport.top <= 80);

    for (int i = 0; i < 500; ++i) 
        press(ed, InputEventType::ScrollUp);
    CHECK(ed.active().viewport.top >= 0);
    CHECK_EQ(ed.active().cursor.line, 10);
}

TEST(scroll_tty_navegacion) {
    Editor ed;
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("l");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.top = 10;
    ed.active().cursor.line = 12;
    auto topBefore = ed.active().viewport.top;
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.active().viewport.top, topBefore + 3);
    CHECK_EQ(ed.active().cursor.line, 12);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Navegacion));
}

TEST(scroll_tty_interaccion) {
    Editor ed;
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("l");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.top = 10;
    enterInteraccion(ed);
    ed.active().cursor.line = 12;
    auto topBefore = ed.active().viewport.top;
    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.active().viewport.top, topBefore - 3);
    CHECK_EQ(ed.active().cursor.line, 12);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Interaccion));
}

TEST(scroll_tty_busqueda_no_rompe) {
    Editor ed;
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("hello");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.top = 10;
    ed.handleEvent(insert('f'));
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Busqueda));

    int topBefore = ed.active().viewport.top;
    press(ed, InputEventType::ScrollDown);
    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::Busqueda));
    CHECK_EQ(ed.active().viewport.top, topBefore);
    CHECK(ed.searchQuery_.empty());
}

TEST(scroll_tty_filebrowser) {
    TempDir td;
    td.file("aaa.txt");
    td.file("bbb.txt");
    td.file("ccc.txt");
    CwdGuard cg;
    cg.enter(td.path);
    Editor ed;
    ed.active().viewport.height = 10;
    ed.active().document.restore({"a"});
    openFileBrowser(ed);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::FileBrowser));

    ed.fileBrowser.index_ = 0;
    ed.fileBrowser.clampScroll(ed.active().viewport.height);
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.fileBrowser.index_, 1);

    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.fileBrowser.index_, 2);

    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.fileBrowser.index_, 1);

    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.fileBrowser.index_, 0);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::FileBrowser));
}

TEST(scroll_tty_bufferselector) {
    Editor ed;
    ed.active().document.restore({"a"});
    newBuffer(ed);
    ed.active().document.restore({"b"});
    newBuffer(ed);
    ed.active().document.restore({"c"});
    openSelector(ed);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::BufferSelector));

    ed.bufferSelectorIndex_ = 0;
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);

    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.bufferSelectorIndex_, 2);

    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);

    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.bufferSelectorIndex_, 0);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::BufferSelector));
}

// Regresion del bug del scrollbar: en el selector de buffers el scroll del
// modo lista debe moverse desde el mismo entrypoint que usa el scrollbar
// y es independiente del indice seleccionado
TEST(scroll_tty_bufferselector_scrollbar_mueve) {
    Editor ed;
    ed.active().document.restore({"a"});
    newBuffer(ed);
    ed.active().document.restore({"b"});
    newBuffer(ed);
    ed.active().document.restore({"c"});
    openSelector(ed);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::BufferSelector));

    // 3 buffers en viewport de 2 filas -> overflow: scrollbar habilitado.
    // maxScroll = max(0, 3 - 2) = 1.
    ed.active().viewport.height = 2;

    // Mover el scroll (thumb) no toca el indice seleccionado.
    ed.bufferSelectorIndex_ = 0;
    ed.bufferSelectorScroll_ = 0;
    ed.setViewportTop(1);
    CHECK_EQ(ed.bufferSelectorScroll_, 1);
    CHECK_EQ(ed.bufferSelectorIndex_, 0);

    // Mover el indice seleccionado dentro del viewport visible no toca el scroll.
    ed.bufferSelectorIndex_ = 0;
    ed.bufferSelectorScroll_ = 0;
    // ScrollDown: index va de 0 a 1, que sigue dentro de [scroll, scroll+visible) = [0,2).
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);
    CHECK_EQ(ed.bufferSelectorScroll_, 0);

    // Mover el indice fuera del viewport ajusta el scroll.
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.bufferSelectorIndex_, 2);
    CHECK_EQ(ed.bufferSelectorScroll_, 1);

    // Regresión: thumb desplazado hacia abajo, selección arriba, pulsación Down
    // El índice sale de 0 a 1 pero sigue fuera del viewport [8,10);
    // el scroll debe re-centrarse para incluir la selección.
    ed.bufferSelectorIndex_ = 0;
    ed.bufferSelectorScroll_ = 8;
    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);
    CHECK_EQ(ed.bufferSelectorScroll_, 1);

    // Regresión: thumb desplazado hacia arriba, selección abajo, pulsación Up
    // El índice sale de 7 a 6 pero sigue fuera del viewport [0,2);
    // el scroll debe re-centrarse para incluir la selección.
    ed.bufferSelectorIndex_ = 7;
    ed.bufferSelectorScroll_ = 0;
    press(ed, InputEventType::ScrollUp);
    CHECK_EQ(ed.bufferSelectorIndex_, 6);
    CHECK_EQ(ed.bufferSelectorScroll_, 5);
}

// Regresion del bug del scrollbar: en el explorador de archivos 
// (modo load / save-as) el scroll del listado debe moverse desde 
// Editor::setViewportTop -> moveListScroll (scroll del FileBrowser).
TEST(scroll_tty_filebrowser_scrollbar_mueve) {
    TempDir td;
    td.file("aaa.txt");
    td.file("bbb.txt");
    td.file("ccc.txt");
    CwdGuard cg;
    cg.enter(td.path);
    Editor ed;
    ed.active().viewport.height = 2;
    ed.active().document.restore({"a"});
    openFileBrowser(ed);
    CHECK_EQ(static_cast<int>(ed.state_), static_cast<int>(State::FileBrowser));

    ed.fileBrowser.index_ = 0;
    ed.fileBrowser.clampScroll(ed.active().viewport.height);
    // 3 entradas en viewport de 2 -> overflow: scrollbar habilitado.
    CHECK((int)ed.fileBrowser.entries_.size() > ed.fileBrowser.scroll_ + ed.active().viewport.height);

    // El scrollbar (drag/move) mueve el scroll del listado.
    ed.setViewportTop(1);
    CHECK_EQ(ed.fileBrowser.scroll_, 1);
}

TEST(scroll_tty_terminal_event_to_viewport) {
    int savedStdin = dup(STDIN_FILENO);
    int pfd[2];
    if (pipe(pfd) != 0) SKIP("pipe failed");
    dup2(pfd[0], STDIN_FILENO);
    close(pfd[0]);
    std::string seq = "\x1b[<64;10;5M";
    write(pfd[1], seq.c_str(), seq.size());
    Terminal t;
    InputEvent e;
    bool got = t.readEvent(e, 100);
    dup2(savedStdin, STDIN_FILENO);
    close(savedStdin);
    close(pfd[1]);
    CHECK(got);
    CHECK_EQ(static_cast<int>(e.type), static_cast<int>(InputEventType::ScrollUp));

    Editor ed;
    NullSink nullViewport;
    ed.setSink(nullViewport);
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) lines.push_back("line " + std::to_string(i));
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 80;
    ed.active().viewport.top = 20;
    ed.active().cursor.line = 25;
    TtyRenderer r;
    std::string before = r.buildScreen(ed.active().document, ed.active().cursor, 
                                       ed.active().viewport, "t", false, makeChromeRequest("", ed.state_), std::nullopt);
    ed.handleEvent(e);
    CHECK_EQ(ed.active().viewport.top, 17);
    CHECK_EQ(ed.active().cursor.line, 25);

    std::string after = r.buildScreen(ed.active().document, ed.active().cursor, 
                                      ed.active().viewport, "t", false, makeChromeRequest("", ed.state_), std::nullopt);
    CHECK(before != after);
    CHECK(contains(after, "line 17"));

    InputEvent e2;
    Terminal::parseMouseSgr("[<65;10;5M", e2);
    ed.handleEvent(e2);
    CHECK_EQ(ed.active().viewport.top, 20);

    ed.renderFrame();
    CHECK_EQ(ed.active().viewport.top, 20);
}

TEST(scroll_tty_renderFrame_diff_visual) {
    Editor ed;
    NullSink null;
    ed.setSink(null);
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("line " + std::to_string(i));
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 80;
    ed.active().viewport.top = 10;
    ed.active().cursor.line = 12;
    ed.renderFrame();
    CHECK_EQ(ed.active().viewport.top, 10);

    TtyRenderer r;
    std::string screenBefore = r.buildScreen(ed.active().document, ed.active().cursor, ed.active().viewport, 
                                             "t", false, makeChromeRequest("", ed.state_), std::nullopt);
    CHECK(contains(screenBefore, "line 10"));

    press(ed, InputEventType::ScrollDown);
    CHECK_EQ(ed.active().viewport.top, 13);
    CHECK_EQ(ed.active().cursor.line, 12);

    ed.renderFrame();
    CHECK_EQ(ed.active().viewport.top, 13);
    CHECK_EQ(ed.active().cursor.line, 12);

    std::string screenAfter = r.buildScreen(ed.active().document, ed.active().cursor, ed.active().viewport, 
                                            "t", false, makeChromeRequest("", ed.state_), std::nullopt);
    CHECK(screenBefore != screenAfter);
    CHECK(contains(screenAfter, "line 13"));
    CHECK(screenAfter.find("\x1b[?1049h") == std::string::npos);
    CHECK(screenAfter.find("\x1b[?1049l") == std::string::npos);
    CHECK(screenAfter.find("\x1b[?1000h") == std::string::npos);
}

TEST(scroll_tty_renderFrame_captures_diff) {
    Editor ed;
    ed.setRenderer(std::make_unique<TtyRenderer>());  // Inyecta el backend TTY real para capturar el diff
    NullSink null;
    TtySink real;
    ed.setSink(null);
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) 
        lines.push_back("line " + std::to_string(i));
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 80;
    ed.active().viewport.top = 10;
    ed.active().cursor.line = 12;
    ed.setSink(null);
    ed.renderFrame();
    int savedStdout = dup(STDOUT_FILENO);
    int pfd[2];
    pipe(pfd);
    dup2(pfd[1], STDOUT_FILENO);
    ed.setSink(real);
    press(ed, InputEventType::ScrollDown);
    ed.renderFrame();
    ed.setSink(null);
    dup2(savedStdout, STDOUT_FILENO);
    close(savedStdout);
    close(pfd[1]);
    char buf[8192] = {0};
    ssize_t n = read(pfd[0], buf, sizeof(buf)-1);
    close(pfd[0]);
    std::string out(buf, n > 0 ? static_cast<size_t>(n) : 0);
    CHECK(!out.empty());
    CHECK(contains(out, "line 13"));
    CHECK(out.find("\x1b[?1049h") == std::string::npos);
    CHECK(ed.active().viewport.top == 13);
    CHECK(ed.active().cursor.line == 12);
}

// ---------------------------------------------------------------------------
// Editor ScrollInfo y setViewportTop
// ---------------------------------------------------------------------------

TEST(scroll_tty_ReportsDocumentLinesWithoutWrap) {
    Editor ed;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i) 
        lines.push_back("line " + std::to_string(i));
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 80;
    ed.active().viewport.top = 5;

    auto info = ed.scrollInfo();
    CHECK_EQ(info.top, 5);
    CHECK_EQ(info.visible, 10);
    CHECK_EQ(info.total, 50);  // document.lineCount(), no visual rows
    CHECK(info.enabled());
}

TEST(scroll_tty_UsesVisualRowsWithMarkdownWrap) {
    Editor ed;
    ed.active().filename = "notes.md";  // activa soft-wrap
    // 3 líneas largas que harán wrap con ancho pequeño
    ed.active().document.restore({
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",  // 40 chars -> 3 filas con textWidth=17
        "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",  // 40 chars -> 3 filas
        "cccccccccccccccccccccccccccccccccccccccc"   // 40 chars -> 3 filas
    });
    ed.active().viewport.height = 5;
    ed.active().viewport.width = 20;    // gutter ~3, textWidth ~17 -> 3 filas por línea
    ed.active().viewport.top = 0;
    auto info = ed.scrollInfo();
    // Con wrap la unidad de scroll es la LÍNEA LÓGICA: total = lineCount(),
    // visible = cuántas líneas caben en el viewport (filas visuales).
    CHECK_EQ(info.top, 0);
    CHECK_EQ(info.visible, 2);  // 5 filas / 3 filas por línea -> 2 líneas
    CHECK_EQ(info.total, 3);    // document.lineCount(), no visual rows
    CHECK(info.enabled());
}

TEST(scroll_tty_ClampsNegativeToZero) {
    Editor ed;
    std::vector<std::string> lines(30, "x");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 7;
    ed.active().viewport.width = 80;
    ed.active().viewport.top = 10;
    ed.setViewportTop(-5);
    CHECK_EQ(ed.active().viewport.top, 0);
}

TEST(scroll_tty_ClampsToLastScrollableRow) {
    Editor ed;
    ed.active().filename = "test.txt";  // no-wrap: camino identidad
    std::vector<std::string> lines(30, "x");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 7;
    ed.active().viewport.width = 80;
    ed.active().viewport.top = 0;
    // maxTop = total - visible = 30 - 7 = 23
    ed.setViewportTop(100);
    CHECK_EQ(ed.active().viewport.top, 23);
}

// setViewportTop solo cambia el viewport, no mueve el cursor.
// suppressScrollToCursor_ evita que el render devuelva el viewport
// a la posición del cursor. Sin wrap: cursor queda donde estaba.
TEST(scroll_tty_DoesNotMoveCursor) {
    {
        Editor ed;
        std::vector<std::string> lines(30, "0123456789abcdef");   // col 10 válida
        ed.active().document.restore(lines);
        ed.active().viewport.height = 7;
        ed.active().viewport.width = 80;
        ed.active().viewport.top = 0;
        ed.active().cursor.line = 15;
        ed.active().cursor.col = 10;
        ed.setViewportTop(10);
        CHECK_EQ(ed.active().viewport.top, 10);
        CHECK_EQ(ed.active().cursor.line, 15);  // cursor NO se mueve
        CHECK_EQ(ed.active().cursor.col, 10);
    }

    // Con wrap: cursor también queda donde estaba.
    {
        Editor ed;
        NullSink null;
        ed.setSink(null);
        ed.active().filename = "notes.md";
        ed.active().document.restore({
            "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",  // 40 chars
            "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
            "cccccccccccccccccccccccccccccccccccccccc"
        });
        ed.active().viewport.height = 5;
        ed.active().viewport.width = 21;
        ed.active().viewport.top = 0;
        ed.active().cursor.line = 0;
        ed.active().cursor.col = 0;

        // Forzar rebuild del wrap index
        ed.wrapIndex().invalidate();
        ed.renderFrame();  // asegura que el índice esté construido

        ed.setViewportTop(3);
        // maxTop con wrap: las 3 líneas NO caben en el viewport
        // /5 filas, cada línea ocupa 3 filas -> 9 totales), 
        // visibleLines(0,5)=2 < 3,
        // así que se puede scrollar hasta la última línea: maxTop = 2.
        CHECK_EQ(ed.active().viewport.top, 2); // clamp a maxTop = lineCount - 1
        // Cursor permanece en la posición original
        CHECK_EQ(ed.active().cursor.line, 0);
        CHECK_EQ(ed.active().cursor.col, 0);
    }
}

TEST(scroll_tty_DoesNotSnapBackOnRender) {
    Editor ed;
    NullSink null;
    ed.setSink(null);
    std::vector<std::string> lines(100, "line");
    ed.active().document.restore(lines);
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 80;
    ed.active().viewport.top = 0;
    ed.active().cursor.line = 5;
    // Desplazar viewport manualmente
    ed.setViewportTop(20);
    CHECK_EQ(ed.active().viewport.top, 20);
    CHECK_EQ(ed.active().cursor.line, 5);  // cursor NO se mueve

    // Varios renders consecutivos: el scroll manual debe mantenerse hasta
    // que una acción de navegación justifique volver a seguir el cursor.
    for (int i = 0; i < 3; ++i) {
        ed.renderFrame();
        CHECK_EQ(ed.active().viewport.top, 20);
        CHECK_EQ(ed.active().cursor.line, 5);
    }
}
