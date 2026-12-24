// Resumen:
//   Tests de regresion del chrome sobre SDL real: pintado una sola vez por
//   cuadro, cursor Bar del prompt, transiciones anchored/legacy, listas y
//   geometria del framebuffer (pseudo fila/columna y capacidad).
//
// Prefijo de los casos: "gui_sdl_".
//
// Casos:
//   gui_sdl_chrome_no_residuos_framebuffer_resize
//   gui_sdl_chrome_paint_once_full_fresh
//   gui_sdl_chrome_paint_once_parcial_contenido
//   gui_sdl_chrome_paint_once_parcial_chrome_dirty
//   gui_sdl_chrome_paint_once_cursor_rapido
//   gui_sdl_chrome_paint_once_scroll_normal
//   gui_sdl_chrome_paint_once_fallback_sin_framebuffer
//   gui_sdl_chrome_messagebar_cursor_bar_blink
//   gui_sdl_chrome_statusbar_legacy_una_fila
//   gui_sdl_chrome_transicion_anchored_a_legacy_sin_residuos
//   gui_sdl_chrome_transicion_legacy_a_anchored_sin_franjas
//   gui_sdl_chrome_paint_once_lista_full
//   gui_sdl_chrome_paint_once_lista_parcial
//   gui_sdl_chrome_paint_once_lista_fallback_sin_framebuffer
//   gui_sdl_chrome_status_branch_icon_pintado
//   gui_sdl_paintgridtext_fallback_solo_chrome
//   gui_sdl_messagebar_input_icono_sin_fallback
//   gui_sdl_frame_pixels_pseudo_fila_columna_y_capacidad
//
// Invariantes:
//   - Requiere HAVE_SDL2 y video dummy; si falta cualquiera de los dos, los
//     casos se saltan (SKIP) en vez de fallar.
//   - La barra de estado y la de mensajes quedan pegadas al borde inferior y,
//     tras cualquier cambio de tamano, sin franjas ni restos del cuadro previo.
//   - El chrome se pinta una sola vez por cuadro, tanto en el camino completo
//     como en los caminos parcial, de cursor rapido y de scroll.
//   - El cursor en barra parpadea y queda centrado dentro de la banda de la
//     barra de mensajes.
//   - El framebuffer cubre exactamente el area disponible (pseudo fila y
//     pseudo columna incluidas) y solo se recrea al cruzar un borde de celda.

#include "helpers/test_gui_chrome_common.h"
#include "helpers/test_sdl.h"

#ifdef HAVE_SDL2
#include <SDL2/SDL.h>

#include <cstdlib>
#include <filesystem>

#include "rendering/gui/FontOrder.h"
#endif

#ifdef HAVE_SDL2

namespace {

bool readRow(SDL_Renderer* r, int y, int w, std::vector<GuiColor>& out) {
    if (w <= 0) 
        return false;

    std::vector<Uint32> buf(static_cast<size_t>(w));
    SDL_Rect rc{0, y, w, 1};
    if (SDL_RenderReadPixels(r, &rc, SDL_PIXELFORMAT_ARGB8888, buf.data(), w * static_cast<int>(sizeof(Uint32))) != 0)
        return false;

    out.resize(static_cast<size_t>(w));
    for (int x = 0; x < w; ++x) {
        const Uint32 v = buf[static_cast<size_t>(x)];
        out[static_cast<size_t>(x)] = GuiColor{static_cast<uint8_t>((v >> 16) & 0xFF),
                                               static_cast<uint8_t>((v >> 8) & 0xFF),
                                               static_cast<uint8_t>(v & 0xFF), 0xFF};
    }
    return true;
}

// Tests de regresión del chrome: invariante "pintar una sola vez por frame" y cursor Bar del prompt.

struct ChromeFixture {
    SdlDummy sdl;
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    Cursor cur;
    Viewport vp;
    Message msg{"Guardado", MessageKind::Info, std::nullopt};

    explicit ChromeFixture(int w = 800, int h = 600) : sdl(w, h) {
        if (!sdl.ok) return;
        gui.initForRenderer(sdl.ren);
        // setDrawableMetrics puede rechazar métricas inválidas
        // en un fixture de prueba las dimensiones deben ser válidas,
        // asi que se exige explícitamente que la aplicación tuvo éxito.
        CHECK(gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH,gui.contentTopInset()));

        doc.restore({"hola", "mundo", "linea 3"});
        vp = makeVp(sdl.drawableH / gui.cellH() - 2, sdl.drawableW / gui.cellW());
    }

    bool ok() const { 
        return sdl.ok;
    }

    void render(State st = State::Navegacion) {
        auto chrome = makeChromeRequest(msg, st);
        gui.renderScreenDiff(doc, cur, vp, "t.txt", false,
                             chrome, sink, std::nullopt, std::nullopt, std::nullopt);
    }
};

struct Shot {
    std::vector<GuiColor> px;
    int w = 0, h = 0, inset = 0, ch = 0, cw = 0;
    bool dark = false;
    Layout lo;
    guichrome::ChromePaintGeometry g;

    GuiColor at(int x, int y) const {
        return px[static_cast<size_t>(y) * w + x];
    }
};

}  // namespace
#endif

// El idle de GuiRunLoop expira los mensajes con timeout: 
// es el mismo camino que run() ejecuta en cada vuelta sin eventos (idleDelayMs + idleStep),
// pero ejercido acá sin SDL ni ventana, con tiempos controlados. 
// El test anterior maneja tick/renderFrame a mano; 
// este cubre la composición que realmente usa el loop.
TEST(gui_sdl_chrome_no_residuos_framebuffer_resize) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummy sdl(800, 600);
    if (!sdl.ok) SKIP("sin video dummy");

    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    if (!gui.hasFont()) SKIP("sin fuente");

    GuiColor probe{};
    if (!readPixel(sdl.ren, 0, 0, probe)) SKIP("ReadPixels no disponible");

    NullTestSink sink;
    Document doc;
    doc.restore({"hola"});
    const int cw = gui.cellW(), ch = gui.cellH();
    Cursor cur;
    Message msg{std::string("Guardado"), MessageKind::Info, std::nullopt};
    const int inset = gui.contentTopInset();

    // Barrido de 2*ch + 4 alturas consecutivas: 
    // cualquier intervalo de esa longitud cruza al menos dos límites de fila y obliga a la geometría
    // anclada a recalcularse en cada frame, igual que al arrastrar el borde superior de la ventana. 
    // Usamos residuo inicial >= 3 para que haya gap y la posición lógica quede dentro de él.
    const int startUsable = 20 * ch + 3;            // residuo = 3, hay gap
    const int endUsable = startUsable + 2 * ch + 4;

    for (int usableH = startUsable; usableH <= endUsable; ++usableH) {
        const int targetH = usableH + inset;
        SDL_SetWindowSize(sdl.win, 800, targetH);
        SDL_PumpEvents();
        int outW = 0, outH = 0;
        SDL_GetRendererOutputSize(sdl.ren, &outW, &outH);
        CHECK_EQ(outH, targetH);

        sdl.drawableW = outW;
        sdl.drawableH = outH;
        // Fase 2: el renderer consume métricas almacenadas del drawable
        // el test debe re-medir (como haría el loop) tras cada resize.
        gui.setDrawableMetrics(outW, outH, gui.contentTopInset());

        const int rows = (outH - inset) / ch;
        Viewport vp = makeVp(rows - 2, outW / cw);
        ChromeRequest chrome = makeChromeRequest(msg, State::Navegacion);
        gui.renderScreenDiff(doc, cur, vp, "t.txt", false, chrome, sink,
                             std::nullopt, std::nullopt, std::nullopt);
        const Layout lo = gui.lastLayout();
        const guichrome::BottomChromeGeometry geom =
            guichrome::calculateBottomChromeGeometry(outH - inset, ch, lo.content.height, lo.chrome.height);
        CHECK(geom.anchored);

        // Columnas del chrome ocupadas solo por espacios: 
        // posiciones donde el fondo no lleva glifos, de modo que se puede exigir estrictamente su
        // color sin tolerar residuos en otras columnas.
        // Calcula las columnas del StatusBar ocupadas solo por espacios.
        std::vector<int> stBlank;
        int statusCol = 0;
        for (const auto& sg : guichrome::statusSegments(
                 gui.lastChrome().statusBar, gui.lastAccent(), lo.chrome.width)) {
            const int n = chrome::colCount(sg.text);
            if (n > 0 && sg.text.find_first_not_of(' ') == std::string::npos)
                for (int i = 0; i < n; ++i)
                    stBlank.push_back(statusCol + i);
            statusCol += n;
        }
        // Calcula las columnas del MessageBar ocupadas solo por espacios.
        std::vector<int> msgBlank;
        int messageCol = 0;
        for (const auto& sg : guichrome::messageSegments(
                 gui.lastChrome().message, lo.chrome.width)) {
            const int n = chrome::colCount(sg.text);
            if (n > 0 && sg.text.find_first_not_of(' ') == std::string::npos)
                for (int i = 0; i < n; ++i)
                    msgBlank.push_back(messageCol + i);
            messageCol += n;
        }
        CHECK(!stBlank.empty());
        CHECK(!msgBlank.empty());

        const bool dark = gui.isDarkTheme();
        const GuiColor statusBg = guichrome::statusBackground(dark);
        const GuiColor msgBg = guichrome::messageBackground(dark);
        const GuiColor editorBg = guichrome::background(dark);
        std::vector<GuiColor> row;

        // Posicion logica del StatusBar dentro del framebuffer.
        const int logicalStatusY = inset + lo.chrome.row * ch;
        // Posicion anclada real (donde debería pintarse finalmente).
        const int anchoredStatusY = inset + geom.statusTop;
        // En la posicion anclada SIEMPRE debe haber StatusBar: se exige en
        // TODAS las columnas libres de glifos, no solo en una.
        CHECK(readRow(sdl.ren, anchoredStatusY + ch / 2, outW, row));

        int statusMism = 0;
        for (int col : stBlank) {
            // Centro en píxeles de la columna dentro del chrome.
            const int x = (lo.chrome.col + col) * cw + cw / 2;
            if (x >= outW || row[static_cast<size_t>(x)] != statusBg) ++statusMism;
        }
        CHECK_EQ(statusMism, 0);

        // Si hay gap real (posicion logica estrictamente antes de la anclada),
        // la fila COMPLETA debe ser fondo del editor: el gap queda fuera del
        // contenido y del chrome, asi que no admite glifos ni residuos.
        if (logicalStatusY < anchoredStatusY) {
            for (int y = logicalStatusY; y < anchoredStatusY; ++y) {
                CHECK(readRow(sdl.ren, y, outW, row));
                int mism = 0;
                for (int x = 0; x < outW; ++x)
                    if (row[static_cast<size_t>(x)] != editorBg) ++mism;
                CHECK_EQ(mism, 0);
            }
        }

        // MessageBar: la fila logica antigua se recorre completa (ch px).
        // Segun el residuo puede quedar cubierta por el StatusBar anclado,
        // por el MessageBar anclado o por el fondo del editor; en cada tramo
        // se exige estrictamente el color de la region que la ocupa en todas
        // las columnas libres de glifos de esa region.
        if (lo.chrome.height >= 2) {
            const int logicalMsgY = inset + (lo.chrome.row + 1) * ch;
            const int anchoredMsgY = inset + geom.messageTop;
            const int anchoredStatusEnd = anchoredStatusY + ch;
            // En la posicion anclada SIEMPRE debe haber MessageBar.
            CHECK(readRow(sdl.ren, anchoredMsgY + ch / 2, outW, row));

            int msgMism = 0;
            for (int col : msgBlank) {
                // Centro en píxeles de la columna dentro del chrome.
                const int x = (lo.chrome.col + col) * cw + cw / 2;
                if (x >= outW || row[static_cast<size_t>(x)] != msgBg) ++msgMism;
            }
            CHECK_EQ(msgMism, 0);

            for (int y = logicalMsgY; y < logicalMsgY + ch; ++y) {
                if (y < anchoredStatusY) continue;  // gap: ya verificado
                CHECK(readRow(sdl.ren, y, outW, row));
                int mism = 0;
                if (y < anchoredStatusEnd) {
                    // Tramo ocupado por el StatusBar anclado.
                    for (int col : stBlank) {
                        // Centro en píxeles de la columna dentro del chrome.
                        const int x = (lo.chrome.col + col) * cw + cw / 2;
                        if (x >= outW || row[static_cast<size_t>(x)] != statusBg)
                            ++mism;
                    }
                } else if (y < anchoredMsgY + ch) {
                    // Tramo ocupado por el MessageBar anclado.
                    for (int col : msgBlank) {
                        // Centro en píxeles de la columna dentro del chrome.
                        const int x = (lo.chrome.col + col) * cw + cw / 2;
                        if (x >= outW || row[static_cast<size_t>(x)] != msgBg)
                            ++mism;
                    }
                } else {
                    // Fuera del chrome anclado: fondo del editor.
                    for (int x = 0; x < outW; ++x)
                        if (row[static_cast<size_t>(x)] != editorBg) ++mism;
                }
                CHECK_EQ(mism, 0);
            }
        }
    }
#endif
}


TEST(gui_sdl_chrome_paint_once_full_fresh) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    ChromeFixture f;
    if (!f.ok()) SKIP("sin video dummy");

    f.gui.resetChromePaintCountersForTests();
    f.render();

    CHECK_EQ(f.gui.chromePaintCalls(), 1);
    CHECK_EQ(f.gui.messageBarCursorPaints(), 0);
#endif
}

TEST(gui_sdl_chrome_paint_once_parcial_contenido) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    ChromeFixture f;
    if (!f.ok()) SKIP("sin video dummy");

    // Frame base para llenar la caché de contenido.
    f.render();
    CHECK(f.gui.lastWasFull());

    // Camino parcial: estado estable sin cambios de contenido.
    f.gui.resetChromePaintCountersForTests();
    f.render();

    // Debe ser parcial (no full) y el chrome debe pintarse una sola vez.
    CHECK(!f.gui.lastWasFull());
    CHECK_EQ(f.gui.chromePaintCalls(), 1);
#endif
}

TEST(gui_sdl_chrome_paint_once_parcial_chrome_dirty) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    ChromeFixture f;
    if (!f.ok()) SKIP("sin video dummy");

    f.render();
    CHECK(f.gui.lastWasFull());

    // Contenido intacto, chrome distinto: escenario del doble pintado original.
    f.msg = Message{"Guardado correctamente", MessageKind::Info, std::nullopt};
    f.gui.resetChromePaintCountersForTests();
    f.render();

    CHECK(!f.gui.lastWasFull());
    CHECK(f.gui.lastChromeDirty());
    CHECK_EQ(f.gui.chromePaintCalls(), 1);
#endif
}

TEST(gui_sdl_chrome_paint_once_cursor_rapido) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    ChromeFixture f;
    if (!f.ok()) SKIP("sin video dummy");

    // Frame base para llenar la caché.
    f.render();
    CHECK(f.gui.lastWasFull());

    // Camino rápido: mover el cursor sin cambiar el contenido.
    f.gui.resetChromePaintCountersForTests();
    f.cur.line = 2;
    f.render();

    CHECK(!f.gui.lastWasFull());
    CHECK_EQ(f.gui.chromePaintCalls(), 1);
#endif
}

TEST(gui_sdl_chrome_paint_once_scroll_normal) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    ChromeFixture f;
    if (!f.ok()) SKIP("sin video dummy");

    // Frame base para llenar la caché.
    f.render();
    CHECK(f.gui.lastWasFull());

    // Camino rápido: scroll +1 sin cambiar el contenido.
    f.gui.resetChromePaintCountersForTests();
    f.vp.top = 1;
    f.render();

    CHECK(!f.gui.lastWasFull());
    CHECK_EQ(f.gui.chromePaintCalls(), 1);
#endif
}

TEST(gui_sdl_chrome_paint_once_fallback_sin_framebuffer) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    ChromeFixture f;
    if (!f.ok()) SKIP("sin video dummy");

    f.gui.setFramebufAcquireFailAfterForTests(0);
    f.gui.resetChromePaintCountersForTests();
    f.render();
    f.gui.setFramebufAcquireFailAfterForTests(-1);

    CHECK_EQ(f.gui.chromePaintCalls(), 1);
#endif
}

TEST(gui_sdl_chrome_messagebar_cursor_bar_blink) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    ChromeFixture f;
    if (!f.ok()) SKIP("sin video dummy");

    Message prompt{"Find: ho", MessageKind::Prompt, std::nullopt, 7, 6};

    auto t0 = std::chrono::steady_clock::now();

    // Fase ON: blinkNow == anchor, elapsed = 0, phase = 0 < 530 => ON.
    // El primer render con prompt ancla el blink en t0.
    f.gui.setBlinkNow(t0);
    f.gui.resetChromePaintCountersForTests();
    f.gui.renderScreenDiff(f.doc, f.cur, f.vp, "t.txt", false,
                           makeChromeRequest(prompt, State::Busqueda),
                           f.sink, std::nullopt, std::nullopt, std::nullopt);

    CHECK_EQ(f.gui.chromePaintCalls(), 1);
    CHECK_EQ(f.gui.messageBarCursorPaints(), 1);
    CHECK(f.gui.lastCursor().visible);
    CHECK(f.gui.lastCursor().shape == FrameCursorShape::Bar);

    // Fase OFF: elapsed = 530ms, phase = 530, no es < 530 => OFF.
    // El cursor no cambia, por lo que el ancla no se mueve.
    f.gui.setBlinkNow(t0 + std::chrono::milliseconds(530));
    f.gui.resetChromePaintCountersForTests();
    f.gui.renderScreenDiff(f.doc, f.cur, f.vp, "t.txt", false,
                           makeChromeRequest(prompt, State::Busqueda),
                           f.sink, std::nullopt, std::nullopt, std::nullopt);

    CHECK_EQ(f.gui.chromePaintCalls(), 1);
    CHECK_EQ(f.gui.messageBarCursorPaints(), 0);
    CHECK(f.gui.lastCursor().visible);
    CHECK(f.gui.lastCursor().shape == FrameCursorShape::Bar);

    // Fase ON de nuevo: elapsed = 1060ms, phase = 0 < 530 => ON.
    f.gui.setBlinkNow(t0 + std::chrono::milliseconds(1060));
    f.gui.resetChromePaintCountersForTests();
    f.gui.renderScreenDiff(f.doc, f.cur, f.vp, "t.txt", false,
                           makeChromeRequest(prompt, State::Busqueda),
                           f.sink, std::nullopt, std::nullopt, std::nullopt);

    CHECK_EQ(f.gui.chromePaintCalls(), 1);
    CHECK_EQ(f.gui.messageBarCursorPaints(), 1);
    CHECK(f.gui.lastCursor().visible);
    CHECK(f.gui.lastCursor().shape == FrameCursorShape::Bar);
#endif
}

TEST(gui_sdl_chrome_statusbar_legacy_una_fila) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    ChromeFixture f(800, 600);
    if (!f.ok()) SKIP("sin video dummy");
    const int cw = f.gui.cellW(), ch = f.gui.cellH();
    f.vp = makeVp(20, f.sdl.drawableW / cw);
    f.msg = Message{"", MessageKind::Info, std::nullopt}; // solo StatusBar

    // r = ch => legacy.
    // Redimensiona la ventana a (20 + 2) * ch + ch px utiles y refresca las métricas del drawable.
    SDL_SetWindowSize(f.sdl.win, 800, f.gui.contentTopInset() + (20 + 2) * ch + ch);
    SDL_PumpEvents();
    int resizeW = 0, resizeH = 0;
    SDL_GetRendererOutputSize(f.sdl.ren, &resizeW, &resizeH);
    f.sdl.drawableW = resizeW;
    f.sdl.drawableH = resizeH;
    f.gui.setDrawableMetrics(resizeW, resizeH, f.gui.contentTopInset());
    f.gui.invalidateCache();
    f.gui.setCaptureEnabled(true);
    f.render();
    Shot s;
    // Lee los píxeles de la ventana y calcula la geometría del chrome con los datos del renderer.
    CHECK(f.gui.readWindowPixels(s.px, s.w, s.h));
    s.inset = f.gui.contentTopInset();
    s.ch = f.gui.cellH();
    s.cw = f.gui.cellW();
    s.dark = f.gui.isDarkTheme();
    s.lo = f.gui.lastLayout();
    s.g = guichrome::chromePaintGeometry(s.lo, s.w, s.h - s.inset, s.ch, s.cw);
    f.gui.setCaptureEnabled(false);

    // Precondicion: modo legacy.
    CHECK(!s.g.anchored);

    // 1. El StatusBar debe tener su fondo en su posicion legacy.
    const GuiColor statusBg = guichrome::statusBackground(s.dark);
    const int baseX = s.lo.chrome.col * cw;
    const int statusY = s.inset + s.g.statusTop + ch / 2;
    CHECK(s.at(baseX, statusY) == statusBg);

    // 2. Si hay una sola fila de chrome, verificar la cola residual
    // (statusTail), incluyendo el extremo derecho del drawable.
    if (s.lo.chrome.height == 1) {
        CHECK(s.g.statusTailHeight > 0);
        CHECK(s.g.statusTailWidth > 0);
        const int tailY = s.inset + s.g.statusTailTop + s.g.statusTailHeight / 2;
        CHECK(s.at(baseX, tailY) == statusBg);
        CHECK(s.at(s.w - 1, tailY) == statusBg);
    }
#endif
}

TEST(gui_sdl_chrome_transicion_anchored_a_legacy_sin_residuos) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    ChromeFixture f(800, 600);
    if (!f.ok()) SKIP("sin video dummy");
    const int cw = f.gui.cellW(), ch = f.gui.cellH();
    CHECK(ch >= 2);
    f.vp = makeVp(20, f.sdl.drawableW / cw);
    const int grid = (20 + 2) * ch;

    f.gui.setCaptureEnabled(true);

    // Frame 1: anclado con gap real de ch/2.
    // Redimensiona la ventana a grid + ch / 2 px utiles y refresca las métricas del drawable.
    SDL_SetWindowSize(f.sdl.win, 800, f.gui.contentTopInset() + grid + ch / 2);
    SDL_PumpEvents();
    int resizeW1 = 0, resizeH1 = 0;
    SDL_GetRendererOutputSize(f.sdl.ren, &resizeW1, &resizeH1);
    f.sdl.drawableW = resizeW1;
    f.sdl.drawableH = resizeH1;
    f.gui.setDrawableMetrics(resizeW1, resizeH1, f.gui.contentTopInset());
    f.gui.invalidateCache();
    f.render();
    Shot a;
    // Lee los píxeles de la ventana y calcula la geometría del chrome con los datos del renderer.
    CHECK(f.gui.readWindowPixels(a.px, a.w, a.h));
    a.inset = f.gui.contentTopInset();
    a.ch = f.gui.cellH();
    a.cw = f.gui.cellW();
    a.dark = f.gui.isDarkTheme();
    a.lo = f.gui.lastLayout();
    a.g = guichrome::chromePaintGeometry(a.lo, a.w, a.h - a.inset, a.ch, a.cw);
    CHECK_EQ(a.lo.content.height, 20);
    CHECK_EQ(a.lo.chrome.height, 2);
    CHECK_EQ(a.h - a.inset, grid + ch / 2);
    CHECK(a.g.anchored);
    CHECK_EQ(a.g.gapHeight, ch / 2);

    // Frame 2: legacy (r == ch).
    // Redimensiona la ventana a grid + ch px utiles y refresca las métricas del drawable.
    SDL_SetWindowSize(f.sdl.win, 800, f.gui.contentTopInset() + grid + ch);
    SDL_PumpEvents();
    int resizeW2 = 0, resizeH2 = 0;
    SDL_GetRendererOutputSize(f.sdl.ren, &resizeW2, &resizeH2);
    f.sdl.drawableW = resizeW2;
    f.sdl.drawableH = resizeH2;
    f.gui.setDrawableMetrics(resizeW2, resizeH2, f.gui.contentTopInset());
    f.gui.invalidateCache();
    f.render();
    Shot leg;
    // Lee los píxeles de la ventana y calcula la geometría del chrome con los datos del renderer.
    CHECK(f.gui.readWindowPixels(leg.px, leg.w, leg.h));
    leg.inset = f.gui.contentTopInset();
    leg.ch = f.gui.cellH();
    leg.cw = f.gui.cellW();
    leg.dark = f.gui.isDarkTheme();
    leg.lo = f.gui.lastLayout();
    leg.g = guichrome::chromePaintGeometry(leg.lo, leg.w, leg.h - leg.inset, leg.ch, leg.cw);
    f.gui.setCaptureEnabled(false);
    CHECK_EQ(leg.lo.chrome.height, 2);
    CHECK_EQ(leg.h - leg.inset, grid + ch);
    CHECK(!leg.g.anchored);

    const int baseX = leg.lo.chrome.col * cw;
    const int endX = (leg.lo.chrome.col + leg.lo.chrome.width) * cw;
    const GuiColor editorBg = guichrome::background(leg.dark);

    // Franja inferior bajo el chrome legacy: no debe quedar chrome viejo.
    int total = 0;
    int bad = 0;
    // Cuenta píxeles distintos del fondo del editor en la franja bajo el chrome legacy.
    for (int y = leg.inset + grid; y < leg.inset + grid + ch && y < leg.h; ++y)
        for (int x = baseX; x < endX && x < leg.w; ++x) {
            ++total;
            if (leg.at(x, y) != editorBg) ++bad;
        }
    CHECK(total > 0);
    CHECK_EQ(bad, 0);
#endif
}

TEST(gui_sdl_chrome_transicion_legacy_a_anchored_sin_franjas) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    ChromeFixture f(800, 600);
    if (!f.ok()) SKIP("sin video dummy");
    const int cw = f.gui.cellW(), ch = f.gui.cellH();
    CHECK(ch >= 2);
    f.vp = makeVp(20, f.sdl.drawableW / cw);
    const int grid = (20 + 2) * ch;

    f.gui.setCaptureEnabled(true);

    // Frame 1: legacy.
    // Redimensiona la ventana a grid + ch px utiles y refresca las métricas del drawable.
    SDL_SetWindowSize(f.sdl.win, 800, f.gui.contentTopInset() + grid + ch);
    SDL_PumpEvents();
    int resizeW1 = 0, resizeH1 = 0;
    SDL_GetRendererOutputSize(f.sdl.ren, &resizeW1, &resizeH1);
    f.sdl.drawableW = resizeW1;
    f.sdl.drawableH = resizeH1;
    f.gui.setDrawableMetrics(resizeW1, resizeH1, f.gui.contentTopInset());
    f.gui.invalidateCache();
    f.render();
    Shot l;
    // Lee los píxeles de la ventana y calcula la geometría del chrome con los datos del renderer.
    CHECK(f.gui.readWindowPixels(l.px, l.w, l.h));
    l.inset = f.gui.contentTopInset();
    l.ch = f.gui.cellH();
    l.cw = f.gui.cellW();
    l.dark = f.gui.isDarkTheme();
    l.lo = f.gui.lastLayout();
    l.g = guichrome::chromePaintGeometry(l.lo, l.w, l.h - l.inset, l.ch, l.cw);
    CHECK_EQ(l.lo.content.height, 20);
    CHECK_EQ(l.lo.chrome.height, 2);
    CHECK_EQ(l.h - l.inset, grid + ch);
    CHECK(!l.g.anchored);

    // Frame 2: anclado con gap de ch/2.
    // Redimensiona la ventana a grid + ch / 2 px utiles y refresca las métricas del drawable.
    SDL_SetWindowSize(f.sdl.win, 800, f.gui.contentTopInset() + grid + ch / 2);
    SDL_PumpEvents();
    int resizeW2 = 0, resizeH2 = 0;
    SDL_GetRendererOutputSize(f.sdl.ren, &resizeW2, &resizeH2);
    f.sdl.drawableW = resizeW2;
    f.sdl.drawableH = resizeH2;
    f.gui.setDrawableMetrics(resizeW2, resizeH2, f.gui.contentTopInset());
    f.gui.invalidateCache();
    f.render();
    Shot s;
    // Lee los píxeles de la ventana y calcula la geometría del chrome con los datos del renderer.
    CHECK(f.gui.readWindowPixels(s.px, s.w, s.h));
    s.inset = f.gui.contentTopInset();
    s.ch = f.gui.cellH();
    s.cw = f.gui.cellW();
    s.dark = f.gui.isDarkTheme();
    s.lo = f.gui.lastLayout();
    s.g = guichrome::chromePaintGeometry(s.lo, s.w, s.h - s.inset, s.ch, s.cw);
    f.gui.setCaptureEnabled(false);
    CHECK_EQ(s.h - s.inset, grid + ch / 2);
    CHECK(s.g.anchored);
    CHECK(s.g.gapHeight > 0);
    CHECK_EQ(s.g.gapHeight, ch / 2);

    const int baseX = s.lo.chrome.col * cw;
    const int endX = (s.lo.chrome.col + s.lo.chrome.width) * cw;
    const GuiColor editorBg = guichrome::background(s.dark);

    // Gap completo: todo fondo del editor (incluye donde antes estaba el
    // chrome legacy).
    int total = 0;
    int bad = 0;
    // Cuenta píxeles distintos del fondo del editor en toda la franja del gap.
    for (int y = s.inset + s.g.gapTop;
         y < s.inset + s.g.gapTop + s.g.gapHeight && y < s.h; ++y)
        for (int x = baseX; x < endX && x < s.w; ++x) {
            ++total;
            if (s.at(x, y) != editorBg) ++bad;
        }
    CHECK(total > 0);
    CHECK_EQ(bad, 0);
#endif
}

TEST(gui_sdl_chrome_paint_once_lista_full) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummy sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    NullTestSink sink;
    std::vector<std::string> names = {"a.txt", "b.txt", "c.txt"};

    gui.resetChromePaintCountersForTests();
    gui.renderBufferList(names, 0, 0, 40, 10, sink);

    CHECK(gui.lastWasFull());
    CHECK_EQ(gui.chromePaintCalls(), 1);
#endif
}

TEST(gui_sdl_chrome_paint_once_lista_parcial) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummy sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    NullTestSink sink;
    std::vector<std::string> names = {"a.txt", "b.txt", "c.txt"};

    gui.renderBufferList(names, 0, 0, 40, 10, sink);
    CHECK(gui.lastWasFull());

    gui.resetChromePaintCountersForTests();
    gui.renderBufferList(names, 1, 0, 40, 10, sink); // cambia la seleccion

    CHECK(!gui.lastWasFull());
    CHECK_EQ(gui.chromePaintCalls(), 1);
#endif
}

TEST(gui_sdl_chrome_paint_once_lista_fallback_sin_framebuffer) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummy sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    NullTestSink sink;
    std::vector<std::string> names = {"a.txt", "b.txt", "c.txt"};

    gui.setFramebufAcquireFailAfterForTests(0); // acquireFb falla -> presentWindow
    gui.resetChromePaintCountersForTests();
    gui.renderBufferList(names, 0, 0, 40, 10, sink);
    gui.setFramebufAcquireFailAfterForTests(-1);

    CHECK_EQ(gui.chromePaintCalls(), 1);
#endif
}

// El framebuffer cubre EXACTAMENTE el área disponible (drawable menos inset)
// cuando los sobrantes son los residuos de guiGridSize: pseudo columna a la
// derecha y pseudo fila entre contenido y chrome. Sin estirar celdas y sin
// recrear la textura en resizes de pocos píxeles.
TEST(gui_sdl_frame_pixels_pseudo_fila_columna_y_capacidad) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummy sdl(800, 600);
    if (!sdl.ok) SKIP("sin video dummy");
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    if (!gui.hasFont()) SKIP("sin fuente");
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH,
                           gui.contentTopInset());
    GuiColor probe{};
    if (!readPixel(sdl.ren, 0, 0, probe)) SKIP("ReadPixels no disponible");

    const int cw = gui.cellW();
    const int ch = gui.cellH();
    CHECK(cw > 1);
    CHECK(ch > 1);
    const int inset = gui.contentTopInset();
    const int colsBase = 80;
    const int contentRows = 20;
    const int chromeRows = 2;
    const int gapX = cw / 2;   // 0 < gapX < cw
    const int gapY = ch / 2;   // 0 < gapY < ch
    const int targetW = colsBase * cw + gapX;
    const int targetUsableH = (contentRows + chromeRows) * ch + gapY;
    const int targetH = inset + targetUsableH;

    auto resizeAndMeasure = [&](int w, int h) {
        SDL_SetWindowSize(sdl.win, w, h);
        SDL_PumpEvents();
        int outW = 0, outH = 0;
        SDL_GetRendererOutputSize(sdl.ren, &outW, &outH);
        sdl.drawableW = outW;
        sdl.drawableH = outH;
        gui.setDrawableMetrics(outW, outH, gui.contentTopInset());
        return std::pair<int, int>{outW, outH};
    };

    auto [outW, outH] = resizeAndMeasure(targetW, targetH);
    CHECK_EQ(outW, targetW);
    CHECK_EQ(outH, targetH);
    const int usableH = outH - inset;
    CHECK_EQ(usableH % ch, gapY);
    CHECK_EQ(outW % cw, gapX);
    const int gridRows = usableH / ch;
    CHECK_EQ(gridRows, contentRows + chromeRows);

    NullTestSink sink;
    Document doc;
    doc.restore({"hola", "mundo", "linea 3"});
    // Suficientes líneas para que un desplazamiento de viewport sea válido
    // con 20 filas de contenido.
    std::vector<std::string> extraLines(gridRows + 10, "");
    doc.insertBlock(doc.lineCount(), 0, extraLines);
    Cursor cur;
    Message msg{std::string("Guardado"), MessageKind::Info, std::nullopt};
    Viewport vp = makeVp(gridRows - chromeRows, outW / cw);

    gui.setCaptureEnabled(true);
    auto render = [&] {
        gui.renderScreenDiff(doc, cur, vp, "t.txt", false,
                             makeChromeRequest(msg, State::Navegacion), sink,
                             std::nullopt, std::nullopt, std::nullopt);
    };
    render();

    const Layout lo = gui.lastLayout();
    const guichrome::FramePixelGeometry fg = gui.lastFrameGeometry();
    CHECK(fg.valid);
    CHECK(fg.exact);
    CHECK_EQ(lo.content.height, contentRows);
    CHECK_EQ(lo.chrome.height, chromeRows);
    CHECK_EQ(fg.logicalWidth, colsBase * cw);
    CHECK_EQ(fg.logicalHeight, (contentRows + chromeRows) * ch);
    CHECK_EQ(fg.rightSpacerPx, gapX);
    CHECK_EQ(fg.preChromeSpacerPx, gapY);
    CHECK_EQ(fg.width, outW);
    CHECK_EQ(fg.height, usableH);

    // El framebuffer activo (no la capacidad reservada) mide exactamente el
    // área disponible del drawable.
    std::vector<GuiColor> fb;
    int fbW = 0, fbH = 0;
    CHECK(gui.readLastSurfacePixels(fb, fbW, fbH));
    CHECK_EQ(fbW, outW);
    CHECK_EQ(fbH, usableH);
    CHECK_EQ(static_cast<int>(fb.size()), fbW * fbH);
    const GuiColor bg = guichrome::background(gui.isDarkTheme());
    auto fbPx = [&](int x, int y) {
        return fb[static_cast<size_t>(y) * static_cast<size_t>(fbW) +
                  static_cast<size_t>(x)];
    };
    // Pseudo columna: fondo de la línea actual (CurrentLine) en la fila del cursor.
    CHECK(fbPx(fg.logicalWidth + gapX / 2, ch / 2) ==
          guichrome::currentLineBackground(gui.isDarkTheme()));
    // Pseudo fila (entre contenido y chrome): fondo.
    CHECK(fbPx(cw / 2, contentRows * ch + gapY / 2) == bg);

    // Ventana compuesta: el borde derecho y la pseudo fila también son fondo,
    // y el chrome sigue anclado al borde inferior (no se desplaza dos veces).
    std::vector<GuiColor> win;
    int winW = 0, winH = 0;
    CHECK(gui.readWindowPixels(win, winW, winH));
    CHECK_EQ(winW, outW);
    CHECK_EQ(winH, outH);
    auto winPx = [&](int x, int y) {
        return win[static_cast<size_t>(y) * static_cast<size_t>(winW) +
                   static_cast<size_t>(x)];
    };
    CHECK(winPx(outW - 1, inset + ch / 2) ==
          guichrome::currentLineBackground(gui.isDarkTheme()));
    CHECK(winPx(cw / 2, inset + contentRows * ch + gapY / 2) == bg);
    const guichrome::BottomChromeGeometry chrome =
        guichrome::calculateBottomChromeGeometry(usableH, ch, contentRows, chromeRows);
    CHECK(chrome.anchored);
    CHECK(winPx(cw / 2, inset + chrome.statusTop + ch / 2) ==
          guichrome::statusBackground(gui.isDarkTheme()));
    CHECK(winPx(cw / 2, inset + chrome.messageTop + ch / 2) ==
          guichrome::messageBackground(gui.isDarkTheme()));
    gui.setCaptureEnabled(false);

    // Resize de 1 px en ambos ejes, sin cambiar filas/columnas: el área
    // activa crece, pero la capacidad reservada absorbe el cambio. La
    // textura NO se recrea.
    const long long creations = gui.framebufCreations();
    auto [outW2, outH2] = resizeAndMeasure(targetW + 1, targetH + 1);
    CHECK_EQ(outW2, targetW + 1);
    CHECK_EQ(outH2, targetH + 1);
    render();
    CHECK_EQ(gui.framebufCreations(), creations);
    const guichrome::FramePixelGeometry fg2 = gui.lastFrameGeometry();
    CHECK(fg2.exact);
    CHECK_EQ(fg2.rightSpacerPx, gapX + 1);
    CHECK_EQ(fg2.preChromeSpacerPx, gapY + 1);
    CHECK(gui.readLastSurfacePixels(fb, fbW, fbH));
    CHECK_EQ(fbW, outW2);
    CHECK_EQ(fbH, outH2 - inset);

    // Cruzar un borde de columna cambia el layout lógico y exige más
    // capacidad: la textura se recrea (una vez), como corresponde.
    auto [outW3, outH3] =
        resizeAndMeasure(targetW + 1 + cw, targetH + 1);
    CHECK_EQ(outW3 / cw, outW2 / cw + 1);
    // La columna lógica nueva debe entrar en el layout: el viewport manda.
    vp = makeVp(gridRows - chromeRows, outW3 / cw);
    const long long beforeColumn = gui.framebufCreations();
    render();
    CHECK(gui.framebufCreations() > beforeColumn);
    CHECK(gui.lastFrameGeometry().exact);

    // 1. Scroll rápido (ping-pong entre las dos superficies de contenido).
    //    Debe ejecutar tryFastScrollLine y no caer al camino full.
    //    Comprobamos explícitamente con !gui.lastWasFull().
    Viewport vpScroll = makeVp(gridRows - chromeRows, outW3 / cw);
    vpScroll.top = 1;
    Cursor curScroll = cur;
    curScroll.line = 1;
    gui.renderScreenDiff(doc, curScroll, vpScroll, "t.txt", false,
                         makeChromeRequest(msg, State::Navegacion), sink,
                         std::nullopt, std::nullopt, std::nullopt);
    CHECK(!gui.lastWasFull());  // tryFastScrollLine tuvo éxito (no cayó a full)
    CHECK(gui.readLastSurfacePixels(fb, fbW, fbH));
    CHECK_EQ(fbW, outW3);
    CHECK_EQ(fbH, outH3 - inset);

    // 2. Render parcial real: modificar una línea del documento entre
    //    renders para forzar una fila dirty, y comprobar que se usa el
    //    camino parcial (no full) sobre la textura cuya capacidad puede
    //    ser mayor que el área activo.
    doc.insertChar(0, 0, 'X');
    render();
    CHECK(!gui.lastWasFull());

    // 3. Reducción del drawable seguida de crecimiento, sin superar la
    //    capacidad reservada: la textura no debe recrearse y el área activa
    //    sigue cubierta en modo exacto.
    const long long beforeShrink = gui.framebufCreations();
    auto [outW4, outH4] = resizeAndMeasure(targetW - 1, targetH - 1);
    CHECK_EQ(outW4, targetW - 1);
    CHECK_EQ(outH4, targetH - 1);
    {
        const int rows4 = (outH4 - inset) / ch;
        vp = makeVp(rows4 - chromeRows, outW4 / cw);
    }
    render();
    CHECK_EQ(gui.framebufCreations(), beforeShrink);
    const guichrome::FramePixelGeometry fg4 = gui.lastFrameGeometry();
    CHECK(fg4.exact);
    CHECK_EQ(fg4.width, outW4);
    CHECK_EQ(fg4.height, outH4 - inset);

    auto [outW5, outH5] = resizeAndMeasure(targetW + 1, targetH + 1);
    CHECK_EQ(outW5, targetW + 1);
    CHECK_EQ(outH5, targetH + 1);
    {
        const int rows5 = (outH5 - inset) / ch;
        vp = makeVp(rows5 - chromeRows, outW5 / cw);
    }
    render();
    CHECK_EQ(gui.framebufCreations(), beforeShrink);
    const guichrome::FramePixelGeometry fg5 = gui.lastFrameGeometry();
    CHECK(fg5.exact);
    CHECK_EQ(fg5.width, outW5);
    CHECK_EQ(fg5.height, outH5 - inset);
#endif
}

// El ícono git de la rama se pinta en la StatusBar aunque la fuente no traiga
// el glifo: el test FUERZA ese escenario (fuente sin U+E0A0 vía
// GuiOptions.fontPath/loadWithPath: el primer candidato del sistema que
// exista — DejaVu/Liberation/Noto Sans Mono, ninguno incluye PUA) y ejercita
// el fallback de píxeles (paintBranchIconPixels) de punta a punta.
// Determinista en cualquier máquina: el fallback pinta con color EXACTO
// (rectángulos, sin el antialiasing de un glifo real), así que toda la tinta
// de la celda del ícono es el fg del segmento y no queda ni un píxel
// intermedio. La autoverificación (hasGlyph/hasEmojiGlyph sobre una fuente
// probeada de la misma ruta) garantiza que el test solo pasa si de verdad
// ejercitó el fallback; si una máquina exoticamente trajera el glifo, SKIP
// en vez de pasar por el camino del glifo real. El congelado del texto (el
// ícono viaja en los segmentos) está en chrome_pure_branch_statusline_order.
TEST(gui_sdl_chrome_status_branch_icon_pintado) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummy sdl(800, 600);
    if (!sdl.ok) SKIP("sin video dummy");

    // Fuente sin el glifo: el primer candidato del sistema que exista (el
    // contrato de FontOrder; ninguno de los tres incluye PUA).
    std::string fontPath;
    for (const char* c : kSystemFontCandidates)
        if (std::filesystem::exists(c)) {
            fontPath = c;
            break;
        }
    if (fontPath.empty()) SKIP("sin fuente del sistema para el test");

    // Autoverificación del escenario forzado: la fuente (y su auxiliar de
    // emoji) deben carecer del glifo; si no, el test no ejercita el
    // fallback y SKIP es más honesto que pasar en falso.
    {
        GuiFont probe;
        if (!probe.loadWithPath(16, fontPath))
            SKIP("no se pudo abrir la fuente candidata");
        if (probe.hasGlyph(chrome::kStatusBranchIconCp) ||
            probe.hasEmojiGlyph(chrome::kStatusBranchIconCp))
            SKIP("la fuente trae el glifo: el fallback no se ejercita");
    }

    GuiOptions opts;
    opts.fontPath = fontPath;
    GuiRenderer gui(opts);
    if (!gui.initForRenderer(sdl.ren)) SKIP("la fuente no se pudo cargar");
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    if (!gui.hasFont()) SKIP("sin fuente");
    // La fuente del renderer es la forzada (loadWithPath no cae a otro
    // origen: sin fallbacks silenciosos).
    CHECK_EQ(gui.fontPath(), fontPath);

    NullTestSink sink;
    Document doc;
    doc.restore({"hola"});
    Cursor cur;
    Message msg{std::string("Guardado"), MessageKind::Info, std::nullopt};
    const int cw = gui.cellW(), ch = gui.cellH();
    Viewport vp = makeVp(sdl.drawableH / ch - 2, sdl.drawableW / cw);

    gui.renderScreenDiff(doc, cur, vp, "t.txt", false,
                         makeChromeRequest(msg, State::Navegacion, "main"),
                         sink, std::nullopt, std::nullopt, std::nullopt);

    // Columna del ícono desde los segmentos reales del StatusBar.
    const Layout lo = gui.lastLayout();
    int iconCol = -1;
    int segCol = 0;
    for (const auto& sg : guichrome::statusSegments(
             gui.lastChrome().statusBar, gui.lastAccent(), lo.chrome.width)) {
        const int n = chrome::colCount(sg.text);
        const size_t at = sg.text.find(chrome::kStatusBranchIcon);
        if (at != std::string::npos && iconCol < 0)
            iconCol = segCol + chrome::colCount(sg.text.substr(0, at));
        segCol += n;
    }
    CHECK(iconCol >= 0);

    const int inset = gui.contentTopInset();
    const guichrome::BottomChromeGeometry geom =
        guichrome::calculateBottomChromeGeometry(sdl.drawableH - inset, ch,
                                                 lo.content.height,
                                                 lo.chrome.height);
    const bool dark = gui.isDarkTheme();
    const GuiColor sbg = guichrome::statusBackground(dark);
    const GuiColor fg = guichrome::colorFor(StyleRole::StatusBranch, dark);
    const int y0 = inset + geom.statusTop;

    // Celda del ícono: al menos un píxel EXACTAMENTE del fg del segmento y
    // cero píxeles intermedios. inkOther > 0 delataría un glifo real
    // antialiasado (escenario que la autoverificación de arriba ya descartó)
    // o tinta ajena a la celda.
    const int xIcon = (lo.chrome.col + iconCol) * cw;
    int inkFg = 0, inkOther = 0;
    for (int y = y0; y < y0 + ch && y < sdl.drawableH; ++y)
        for (int dx = 0; dx < cw; ++dx) {
            GuiColor p{};
            if (!readPixel(sdl.ren, xIcon + dx, y, p)) continue;
            if (p == sbg) continue;
            if (p == fg) ++inkFg;
            else ++inkOther;
        }
    CHECK(inkFg > 0);
    CHECK_EQ(inkOther, 0);

    // Sin desborde: las celdas vecinas son espacios (el segmento es
    // " - <icono> main") y deben quedar exactamente con el fondo del
    // StatusBar: el fallback dibuja dentro de su propia caja de celda.
    for (const int col : {iconCol - 1, iconCol + 1}) {
        const int x = (lo.chrome.col + col) * cw;
        int bad = 0;
        for (int y = y0; y < y0 + ch && y < sdl.drawableH; ++y)
            for (int dx = 0; dx < cw; ++dx) {
                GuiColor p{};
                if (readPixel(sdl.ren, x + dx, y, p) && p != sbg) ++bad;
            }
        CHECK_EQ(bad, 0);
    }
#endif
}

// El fallback de píxeles del ícono git está acotado al pintado del chrome
// (paintGridText, parámetro chromeIcons): con una fuente sin el glifo, el
// MISMO texto pintado como contenido (chromeIcons=false, el default que usan
// paintSegmentRow/paintText/paintContentCursor) deja la celda del ícono en
// blanco — un U+E0A0 tecleado o pegado en un archivo es un carácter más, no
// el ícono git— y pintado como chrome (chromeIcons=true) sí lo dibuja.
// Cubre el mecanismo del gate en las dos direcciones; el camino end-to-end
// del chrome está en gui_sdl_chrome_status_branch_icon_pintado.
TEST(gui_sdl_paintgridtext_fallback_solo_chrome) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummy sdl(800, 600);
    if (!sdl.ok) SKIP("sin video dummy");

    // Fuente sin el glifo: el primer candidato del sistema que exista (mismo
    // criterio que el test del chrome).
    std::string fontPath;
    for (const char* c : kSystemFontCandidates)
        if (std::filesystem::exists(c)) {
            fontPath = c;
            break;
        }
    if (fontPath.empty()) SKIP("sin fuente del sistema para el test");

    GuiFont font;
    if (!font.loadWithPath(16, fontPath)) SKIP("no se pudo abrir la fuente");
    if (font.hasGlyph(chrome::kStatusBranchIconCp) ||
        font.hasEmojiGlyph(chrome::kStatusBranchIconCp))
        SKIP("la fuente trae el glifo: el fallback no se ejercita");

    GuiColor probe{};
    if (!readPixel(sdl.ren, 0, 0, probe)) SKIP("ReadPixels no disponible");

    const int cw = font.cellW(), ch = font.cellH();
    CHECK(cw > 0 && ch > 0);
    // "a<icono>b": la celda del ícono es la 1 (a=0, icono=1, b=2).
    const std::string text = "a" + std::string(chrome::kStatusBranchIcon) + "b";
    const GuiColor fg{0xFF, 0xFF, 0xFF, 0xFF};
    const GuiColor bg{0x00, 0x00, 0x00, 0xFF};

    // Pinta sobre el fondo limpio y cuenta la tinta de la celda del ícono.
    // Patrón probado del pintor: clear -> pintar -> Present -> leer (ver
    // test_gui_sdl_mapper.cpp).
    auto inkInIconCell = [&](bool chromeIcons) {
        SDL_SetRenderDrawColor(sdl.ren, bg.r, bg.g, bg.b, bg.a);
        SDL_RenderClear(sdl.ren);
        paintGridTextForTests(sdl.ren, font, text, fg, 0, 0, cw, ch,
                              chromeIcons);
        SDL_RenderPresent(sdl.ren);
        int ink = 0;
        for (int y = 0; y < ch; ++y)
            for (int dx = 0; dx < cw; ++dx) {
                GuiColor p{};
                if (readPixel(sdl.ren, cw + dx, y, p) && p != bg) ++ink;
            }
        return ink;
    };

    // CONTENIDO (chromeIcons=false, default): la celda queda en blanco.
    CHECK_EQ(inkInIconCell(false), 0);
    // CHROME (chromeIcons=true): la celda recibe la tinta del ícono.
    CHECK(inkInIconCell(true) > 0);
#endif
}

// El MessageBar puede contener texto del usuario (prompts con input:
// Búsqueda, Ir a fila, Guardar como, Renombrar) y el fallback de píxeles del
// ícono git NO se aplica ahí (paintMessageBarOverlay no pasa chromeIcons):
// con una fuente sin el glifo, un U+E0A0 escrito o pegado en el prompt queda
// en blanco (la celda conserva el fondo del MessageBar), igual que cualquier
// glifo ausente. El ícono solo se degrada a píxeles en el StatusBar (ver
// gui_sdl_chrome_status_branch_icon_pintado y
// gui_sdl_paintgridtext_fallback_solo_chrome).
TEST(gui_sdl_messagebar_input_icono_sin_fallback) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummy sdl(800, 600);
    if (!sdl.ok) SKIP("sin video dummy");

    // Fuente sin el glifo: el primer candidato del sistema que exista (mismo
    // criterio que los tests del ícono).
    std::string fontPath;
    for (const char* c : kSystemFontCandidates)
        if (std::filesystem::exists(c)) {
            fontPath = c;
            break;
        }
    if (fontPath.empty()) SKIP("sin fuente del sistema para el test");

    GuiOptions opts;
    opts.fontPath = fontPath;
    GuiRenderer gui(opts);
    if (!gui.initForRenderer(sdl.ren)) SKIP("la fuente no se pudo cargar");
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    if (!gui.hasFont()) SKIP("sin fuente");
    CHECK_EQ(gui.fontPath(), fontPath);

    // Autoverificación del escenario: la fuente (y su auxiliar de emoji)
    // carecen del glifo; si no, la celda no discrimina el fallback.
    {
        GuiFont probe;
        if (!probe.loadWithPath(16, fontPath))
            SKIP("no se pudo abrir la fuente candidata");
        if (probe.hasGlyph(chrome::kStatusBranchIconCp) ||
            probe.hasEmojiGlyph(chrome::kStatusBranchIconCp))
            SKIP("la fuente trae el glifo: el test no discrimina");
    }

    GuiColor probe{};
    if (!readPixel(sdl.ren, 0, 0, probe)) SKIP("ReadPixels no disponible");

    NullTestSink sink;
    Document doc;
    doc.restore({"hola"});
    Cursor cur;
    // Prompt con U+E0A0 dentro del texto que escribe el usuario.
    const std::string promptText =
        "Find: a" + std::string(chrome::kStatusBranchIcon) + "b";
    const Message prompt{promptText, MessageKind::Prompt, std::nullopt};
    const int cw = gui.cellW(), ch = gui.cellH();
    Viewport vp = makeVp(sdl.drawableH / ch - 2, sdl.drawableW / cw);

    gui.renderScreenDiff(doc, cur, vp, "t.txt", false,
                         makeChromeRequest(prompt, State::Busqueda),
                         sink, std::nullopt, std::nullopt, std::nullopt);

    // Columna del ícono desde los segmentos reales del MessageBar.
    const Layout lo = gui.lastLayout();
    int iconCol = -1;
    int segCol = 0;
    for (const auto& sg : guichrome::messageSegments(
             gui.lastChrome().message, lo.chrome.width)) {
        const int n = chrome::colCount(sg.text);
        const size_t at = sg.text.find(chrome::kStatusBranchIcon);
        if (at != std::string::npos && iconCol < 0)
            iconCol = segCol + chrome::colCount(sg.text.substr(0, at));
        segCol += n;
    }
    CHECK(iconCol >= 0);

    // La celda del ícono en el MessageBar: cero tinta (conserva el fondo de
    // la banda). La fila es la del texto del MessageBar (messageTextTop),
    // la misma geometría que usa el pintor.
    const int inset = gui.contentTopInset();
    const guichrome::ChromePaintGeometry geom =
        guichrome::chromePaintGeometry(lo, sdl.drawableW,
                                       sdl.drawableH - inset, ch, cw);
    const GuiColor mbg = guichrome::messageBackground(gui.isDarkTheme());
    const int x = (lo.chrome.col + iconCol) * cw;
    const int y0 = inset + geom.messageTextTop;
    int ink = 0;
    for (int y = y0; y < y0 + ch && y < sdl.drawableH; ++y)
        for (int dx = 0; dx < cw; ++dx) {
            GuiColor p{};
            if (readPixel(sdl.ren, x + dx, y, p) && p != mbg) ++ink;
        }
    CHECK_EQ(ink, 0);
#endif
}
