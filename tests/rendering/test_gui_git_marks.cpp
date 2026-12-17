// Marcas Git en el render GUI.
// Prefijo de tests: guimark_
//
// Cubre:
//   - snapshot de contenido conserva gitMark/gitDeletedAbove/Below;
//   - operator== incluye los flags;
//   - el marcador se pinta a la izquierda del número (geometría del gutter);
//   - con SDL dummy: color de la barra fina y triángulo de borrado;
//   - un cambio de epoch invalida el frame completo.

#include <algorithm>
#include <string>
#include <vector>

#include "app/ChromePresentation.h"
#include "layout/Layout.h"
#include "rendering/GitMarks.h"
#include "rendering/Sink.h"
#include "rendering/Theme.h"
#include "rendering/gui/GuiChrome.h"
#include "rendering/gui/GuiRenderer.h"
#include "test_framework.h"

#ifdef HAVE_SDL2
#include <SDL2/SDL.h>

#include <cstdlib>
#endif

namespace {

class GitNullSink : public Sink {
public:
    bool writeStdout(const std::string&) override { return true; }
};

GitMarks makeMarks(std::vector<GitLineMark> lines,
                   std::vector<uint8_t> deletions,
                   uint64_t epoch = 1) {
    GitMarks m;
    m.tracked = true;
    m.hasChanges = true;
    m.epoch = epoch;
    m.lines = std::move(lines);
    m.deletionBefore = std::move(deletions);
    return m;
}

#ifdef HAVE_SDL2
struct DummySdl {
    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    int dw = 0, dh = 0;
    bool ok = false;
    DummySdl() {
        ::setenv("SDL_VIDEODRIVER", "dummy", 1);
        ::setenv("SDL_AUDIODRIVER", "dummy", 1);
        if (SDL_Init(SDL_INIT_VIDEO) != 0) return;
        win = SDL_CreateWindow("maestro-git-test", 0, 0, 400, 300,
                               SDL_WINDOW_HIDDEN);
        if (!win) return;
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
        ok = ren != nullptr;
        if (ren) SDL_GetRendererOutputSize(ren, &dw, &dh);
    }
    ~DummySdl() {
        if (ren) SDL_DestroyRenderer(ren);
        if (win) SDL_DestroyWindow(win);
        SDL_Quit();
    }
};
#endif

} // namespace

TEST(guimark_snapshot_carries_flags) {
    Document doc;
    doc.restore({"one", "two", "three"});
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 5;
    vp.width = 40;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    GitMarks marks = makeMarks(
        {GitLineMark::Added, GitLineMark::Modified, GitLineMark::None},
        {0, 0, 1, 0});

    GuiRenderer gui;
    GitNullSink sink;
    gui.renderScreenDiff(doc, cur, vp, "t", false,
                         makeChromeRequest("", State::Navegacion, "main"), sink,
                         std::nullopt, std::nullopt, std::nullopt,
                         computeLayout(vp.height + kChromeRows, vp.width),
                         &marks);

    const auto& rows = gui.lastContentRows();
    CHECK_EQ(rows.size(), 5u);
    CHECK(rows[0].gitMark == GitLineMark::Added);
    CHECK(rows[1].gitMark == GitLineMark::Modified);
    CHECK(rows[2].gitMark == GitLineMark::None);
    CHECK(!rows[1].gitDeletedAbove);
    CHECK(rows[2].gitDeletedAbove);
}

TEST(guimark_operator_equality_includes_flags) {
    GuiContentRow a;
    GuiContentRow b;
    a.segs = b.segs = {};
    CHECK(a == b);
    b.gitMark = GitLineMark::Modified;
    CHECK(!(a == b));
    b.gitMark = GitLineMark::None;
    CHECK(a == b);
    b.gitDeletedAbove = true;
    CHECK(!(a == b));
    b.gitDeletedAbove = false;
    b.gitDeletedBelow = true;
    CHECK(!(a == b));
}

TEST(guimark_epoch_change_forces_full_frame) {
    Document doc;
    doc.restore({"one", "two", "three"});
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 5;
    vp.width = 40;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    GuiRenderer gui;
    GitNullSink sink;
    const Layout layout = computeLayout(vp.height + kChromeRows, vp.width);
    GitMarks first = makeMarks(
        {GitLineMark::Added, GitLineMark::None, GitLineMark::None},
        {0, 0, 0, 0}, 10);
    gui.renderScreenDiff(doc, cur, vp, "t", false,
                         makeChromeRequest("", State::Navegacion), sink,
                         std::nullopt, std::nullopt, std::nullopt, layout,
                         &first);
    CHECK(gui.lastWasFull());

    // Segundo frame sin cambios de documento/cursor pero con otro epoch: el
    // camino rápido debe declinar y reconstruir.
    GitMarks second = makeMarks(
        {GitLineMark::None, GitLineMark::Modified, GitLineMark::None},
        {0, 0, 0, 0}, 11);
    gui.renderScreenDiff(doc, cur, vp, "t", false,
                         makeChromeRequest("", State::Navegacion), sink,
                         std::nullopt, std::nullopt, std::nullopt, layout,
                         &second);
    CHECK(gui.lastWasFull());
    const auto& rows = gui.lastContentRows();
    CHECK(rows[0].gitMark == GitLineMark::None);
    CHECK(rows[1].gitMark == GitLineMark::Modified);
}

TEST(guimark_fast_cursor_move_invalidated_by_epoch) {
    Document doc;
    doc.restore({"one", "two", "three"});
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 5;
    vp.width = 40;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    GuiRenderer gui;
    GitNullSink sink;
    const Layout layout = computeLayout(vp.height + kChromeRows, vp.width);
    GitMarks marks = makeMarks(
        {GitLineMark::Added, GitLineMark::None, GitLineMark::None},
        {0, 0, 0, 0}, 20);
    gui.renderScreenDiff(doc, cur, vp, "t", false,
                         makeChromeRequest("", State::Navegacion), sink,
                         std::nullopt, std::nullopt, std::nullopt, layout,
                         &marks);

    // Mismo epoch: el camino rápido de cursor puede resolverlo.
    Cursor down = cur;
    down.line = 1;
    gui.renderScreenDiff(doc, down, vp, "t", false,
                         makeChromeRequest("", State::Navegacion), sink,
                         std::nullopt, std::nullopt, std::nullopt, layout,
                         &marks);
    CHECK(!gui.lastWasFull());

    // Epoch distinto: aunque solo se mueva el cursor, el fast path debe
    // declinar y reconstruir el frame completo.
    GitMarks changed = makeMarks(
        {GitLineMark::None, GitLineMark::Modified, GitLineMark::None},
        {0, 0, 0, 0}, 21);
    gui.renderScreenDiff(doc, down, vp, "t", false,
                         makeChromeRequest("", State::Navegacion), sink,
                         std::nullopt, std::nullopt, std::nullopt, layout,
                         &changed);
    CHECK(gui.lastWasFull());
    CHECK(gui.lastContentRows()[0].gitMark == GitLineMark::None);
    CHECK(gui.lastContentRows()[1].gitMark == GitLineMark::Modified);
}

TEST(guimark_untracked_new_file_snapshot_marked) {
    Document doc;
    doc.restore({"nueva"});
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 3;
    vp.width = 40;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    // tracked=false (no está en Git) pero hasChanges=true: archivo nuevo
    // guardado sin trackear; el snapshot debe conservar la marca Added.
    GitMarks marks;
    marks.tracked = false;
    marks.hasChanges = true;
    marks.epoch = 5;
    marks.lines = {GitLineMark::Added};
    marks.deletionBefore = {0, 0};

    GuiRenderer gui;
    GitNullSink sink;
    gui.renderScreenDiff(doc, cur, vp, "t", false,
                         makeChromeRequest("", State::Navegacion, "main"), sink,
                         std::nullopt, std::nullopt, std::nullopt,
                         computeLayout(vp.height + kChromeRows, vp.width),
                         &marks);

    CHECK(gui.lastContentRows()[0].gitMark == GitLineMark::Added);
    CHECK(gui.lastContentRows()[0].plain().find("nueva") != std::string::npos);
}

TEST(guimark_marker_pixel_left_of_number) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    DummySdl sdl;
    if (!sdl.ok) SKIP("sin video dummy");

    Document doc;
    doc.restore({"one", "two", "three"});
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 5;
    vp.width = 40;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    GitMarks marks = makeMarks(
        {GitLineMark::Added, GitLineMark::Modified, GitLineMark::None},
        {0, 0, 1, 0});

    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.dw, sdl.dh, gui.contentTopInset());
    GitNullSink sink;
    const Layout layout = computeLayout(vp.height + kChromeRows, vp.width);
    gui.renderScreenDiff(doc, cur, vp, "t", false,
                         makeChromeRequest("", State::Navegacion), sink,
                         std::nullopt, std::nullopt, std::nullopt, layout,
                         &marks);

    std::vector<GuiColor> px;
    int w = 0, h = 0;
    CHECK(gui.readLastSurfacePixels(px, w, h));
    const int cw = gui.cellWForTests();
    const int ch = gui.cellHForTests();

    const GutterMetrics gut = gutterMetrics(doc.lineCount(), layout.content.width, 1);
    CHECK(gut.markerField == 1);
    const int gutterPx = layout.content.col * cw;
    const int markerPx = gutterPx;                     // columna 0 del gutter
    const int numberPx = gutterPx + gut.markerField * cw;
    CHECK(markerPx < numberPx);

    const int barW = gitMarkerBarWidthPx(cw);
    CHECK(barW >= 3); // ~3x el grosor histórico (1..2 px)
    const int y = (layout.content.row + 0) * ch + ch / 2;
    const int x = markerPx + barW / 2;
    CHECK(x < w);
    CHECK(y < h);
    const GuiColor got = px[static_cast<size_t>(y) * w + x];
    const GuiColor want = guichrome::colorFor(StyleRole::GitAdded, true);
    CHECK(got.r == want.r && got.g == want.g && got.b == want.b);

    // Tamaño de la barra: debe ocupar todo el ancho configurado (3..6 px,
    // ~3x el grosor histórico de 1..2 px). Se congelan los píxeles para que
    // un cambio accidental de tamaño rompa el test.
    for (int dx = 0; dx < barW; ++dx) {
        const GuiColor c = px[static_cast<size_t>(y) * w + markerPx + dx];
        CHECK(c.r == want.r && c.g == want.g && c.b == want.b);
    }

    // El resto de la celda conserva el fondo de la fila actual: la barra Git
    // es un overlay, no un recorte del resaltado.
    CHECK(cw > barW);
    if (cw > barW) {
        const GuiColor markerBg =
            px[static_cast<size_t>(y) * w + markerPx + cw - 1];
        const GuiColor currentBg = guichrome::currentLineBackground(true);
        CHECK(markerBg == currentBg);
    }

    // La barra no invade el campo numérico.
    const GuiColor after = px[static_cast<size_t>(y) * w + numberPx + cw / 2];
    CHECK(!(after.r == want.r && after.g == want.g && after.b == want.b));
#endif
}
