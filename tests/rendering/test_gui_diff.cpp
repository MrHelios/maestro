// Resumen:
//   La ventana gráfica no redibuja toda la pantalla en cada cuadro: 
//   recuerda lo que ya está pintado y solo repinta lo que cambió. 
//   Estos tests comprueban que esa decisión es correcta y acotada, y que la imagen final
//   es exactamente la misma que la de un redibujado completo. 
//   Los casos sin SDL verifican la decisión y los datos generados; 
//   los que usan SDL2 la ejecutan en una ventana oculta (driver dummy) 
//   y comparan los píxeles de ambos caminos. 
//   Las lecturas de píxeles usan la textura persistente portable entre plataformas.
// Ejecutar solo este grupo:  make test-one FILTER='gui_diff_*:gui_sdl_*'
//
// Casos:
//   gui_diff_primer_frame_es_completo
//   gui_diff_pantalla_quieta_no_repinta_filas
//   gui_diff_mover_cursor_repinta_dos_filas
//   gui_diff_editar_una_linea_repinta_acotado
//   gui_diff_invalidateCache_fuerza_completo
//   gui_diff_toggle_theme_fuerza_completo
//   gui_diff_resize_fuerza_completo
//   gui_diff_caches_editor_y_modal_no_hacen_thrash
//   gui_diff_modal_mover_seleccion_repinta_vieja_y_nueva
//   gui_diff_chrome_solo_no_repinta_contenido
//   gui_diff_totales_acumulan_frames
//   gui_sdl_parcial_iguala_full_en_pixeles
//   gui_sdl_volver_de_modal_muestra_editor
//   gui_sdl_barra_en_chrome_no_queda_residual
//   gui_sdl_cambio_metricas_misma_grilla_fuerza_full
//   gui_sdl_texto_largo_a_corto_sin_restos
//   gui_sdl_toggle_theme_paridad_en_tema_nuevo
//   gui_diff_cursor_move_same_top_construye_O1_filas
//   gui_diff_cursor_move_paridad_dto_con_full
//   gui_diff_cursor_move_con_seleccion_cae_a_completo_pero_correcto
//   gui_sdl_cursor_move_paridad_pixeles_con_full
//   gui_diff_scroll_plus1_construye_O1_filas
//   gui_diff_scroll_minus1_construye_O1_filas
//   gui_diff_scroll_paridad_dto_con_full
//   gui_diff_scroll_con_seleccion_igual_reutiliza
//   gui_diff_scroll_con_seleccion_cambiada_fallback_completo
//   gui_diff_scroll_delta_medio_camino_rapido
//   gui_diff_scroll_delta_menor_que_H_paridad_dto
//   gui_diff_scroll_pagina_sin_solape_h6_paridad_dto
//   gui_diff_scroll_pagina_sin_solape_h48_paridad_dto
//   gui_diff_scroll_pagina_bordes_clamp_paridad_dto
//   gui_diff_scroll_media_declina_ante_cambios
//   gui_sdl_scroll_paridad_pixeles_con_full
//   gui_sdl_scroll_paginas_paridad_pixeles_con_full
//   gui_sdl_scroll_bordes_cursor_block_paridad_pixeles
//   gui_sdl_scroll_dst_fb_falla_repinta_frame_actual
//   gui_sdl_fb_falla_reconstruye_siguiente_frame
//   gui_sdl_scroll_src_fb_falla_invalida_y_reconstruye
//   gui_sdl_scroll_pagina_fb_falla_declina_y_presenta_frame_actual
//   gui_sdl_framebuffer_recreado_repinta_imagen_completa
//   gui_diff_softwrap_cursor_move_fuerza_completo_y_paridad_dto
//   gui_diff_softwrap_scroll_camino_rapido_y_paridad_dto
//   gui_diff_softwrap_topoffset_camino_rapido_y_paridad_dto
//   gui_diff_softwrap_paginas_lineas_cortas_paridad_dto
//   gui_diff_softwrap_paginas_clamp_paridad_dto
//   gui_diff_softwrap_lineas_largas_topoffset_paridad_dto
//   gui_diff_softwrap_indice_desactualizado_declina_y_paridad_dto
//   gui_diff_sdl_softwrap_fast_paths_paridad_pixeles_con_full
//   gui_diff_sdl_softwrap_cursor_post_blit_paridad_pixeles
//   gui_diff_runloop_font_explicita_fallida_retorna_1_y_limpia
//   gui_diff_renderer_ciclo_vida_hidpi_tallas_esperadas
//
// Invariantes:
//   - la imagen de un frame parcial es SIEMPRE idéntica a la del frame completo del mismo estado: 
//   - sin cambios no se repinta ninguna fila;
//   - siempre fuerzan frame completo: el primer frame, una invalidación
//     explícita, un cambio de tema, un resize, un cambio de métricas físicas
//     (aunque la grilla en celdas sea igual), un cambio de modo/ancho de soft
//     wrap y la recreación del framebuffer;
//   - editor y cada modal tienen caché propia: 
//     alternar entre ellos no invalida la del otro ni provoca repintados innecesarios;
//   - los caminos rápidos (cursor-move sin wrap con el mismo top, scroll
//     vertical de cualquier delta con o sin soft-wrap) dejan el mismo snapshot,
//     chrome y cursor que el camino completo; con selección cambiada o cambios
//     de documento/layout/lenguaje declinan y el resultado sigue siendo correcto;
//   - si falla la adquisición de una superficie (origen o destino), la caché
//     se invalida y el siguiente frame se reconstruye completo e idéntico a un
//     render limpio; el frame actual nunca queda con la imagen vieja;
//   - los totales acumulados (frames, full, repintadas, omitidas) coinciden
//     con los frames realmente ejecutados;
//   - un error de arranque de la GUI (fuente inexistente) devuelve 1 y libera
//     todo lo adquirido, dejando SDL reutilizable;
//   - las tallas de fuente HiDPI que aplica el renderer coinciden con las que
//     calcula el loop en cada transición (arranque, 2×, minimizado, restaurado).

#include <string>
#include <vector>

#include "test_framework.h"

#include "app/ChromePresentation.h"
#include "app/Editor.h"
#include "base/utf8.h"
#include "diagnostics/Instrument.h"
#include "document/Selection.h"
#include "layout/Gutter.h"
#include "layout/SoftWrap.h"
#include "platform/gui/GuiRunLoop.h"
#include "platform/gui/GuiSdlMapper.h"
#include "rendering/Sink.h"
#include "rendering/gui/GuiChrome.h"
#include "rendering/gui/GuiRenderer.h"

#ifdef HAVE_SDL2
#include <SDL2/SDL.h>

#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

class NullTestSink : public Sink {
public:
    bool writeStdout(const std::string&) override { return true; }
};

Viewport makeVp(int h = 5, int w = 40) {
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = h;
    vp.width = w;
    return vp;
}

ChromeRequest navChrome() {
    Message msg{std::string(""), MessageKind::Info, std::nullopt};
    return makeChromeRequest(msg, State::Navegacion);
}

void renderDoc(GuiRenderer& gui, NullTestSink& sink, Document& doc,
               Cursor& cur, Viewport& vp, const ChromeRequest& cr,
               const std::string& filename = "t.txt") {
    gui.renderScreenDiff(doc, cur, vp, filename, false, cr, sink,
                         std::nullopt, std::nullopt, std::nullopt);
}

bool contains(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

// Contenido con líneas que ocupan varias filas visuales con textWidth 17:
// L0 y L2/L3 usan 3 filas; la línea corta usa 1. Viewport 6 de alto deja
// visibles continuaciones de L0 y el comienzo de L2.
std::vector<std::string> softWrapLines() {
    return {std::string(40, 'a'), "corta", std::string(40, 'b'),
            std::string(40, 'c')};
}

void captureContent(GuiRenderer& gui, std::vector<std::string>& plain,
                    std::vector<bool>& current) {
    plain.clear();
    current.clear();
    for (const auto& row : gui.lastContentRows()) {
        plain.push_back(row.plain());
        current.push_back(row.isCurrentLine);
    }
}

// Comprueba que el último render (camino rápido) dejó exactamente el mismo
// DTO que el camino completo del mismo estado (invalidateCache + render).
// Deja el renderer con el frame completo de referencia.
void checkFastScrollParity(GuiRenderer& gui, NullTestSink& sink, Document& doc,
                           Cursor& cur, Viewport& vp,
                           const ChromeRequest& cr,
                           const std::string& filename = "t.txt") {
    CHECK(!gui.lastWasFull());
    const std::vector<GuiContentRow> fastRows = gui.lastContentRows();
    const ChromeData fastChrome = gui.lastChrome();
    const StyleRole fastAccent = gui.lastAccent();
    const FrameCursor fastCursor = gui.lastCursor();
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, cr, filename);
    CHECK(gui.lastWasFull());
    CHECK(gui.lastContentRows() == fastRows);
    CHECK(gui.lastChrome() == fastChrome);
    CHECK(gui.lastAccent() == fastAccent);
    CHECK(gui.lastCursor().visible == fastCursor.visible);
    CHECK(gui.lastCursor().shape == fastCursor.shape);
    CHECK(gui.lastCursor().cell == fastCursor.cell);
}

#ifdef HAVE_SDL2
struct SdlDummyLocal {
    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    int w = 400;
    int h = 300;
    // Fase 2/P2: tamaño REAL del drawable (output size del renderer), al que
    // se alimenta setDrawableMetrics. No se confía en las dimensiones
    // solicitadas al crear la ventana (pueden diferir del drawable con HiDPI).
    int drawableW = 0;
    int drawableH = 0;
    bool ok = false;
    std::string prevVideo;
    std::string prevAudio;
    bool hadVideo = false;
    bool hadAudio = false;
    
    SdlDummyLocal(int w = 400, int h = 300) : w(w), h(h) {
        if (const char* p = std::getenv("SDL_VIDEODRIVER")) {
            prevVideo = p;
            hadVideo = true;
        }
        if (const char* p = std::getenv("SDL_AUDIODRIVER")) {
            prevAudio = p;
            hadAudio = true;
        }
        ::setenv("SDL_VIDEODRIVER", "dummy", 1);
        ::setenv("SDL_AUDIODRIVER", "dummy", 1);
        if (SDL_Init(SDL_INIT_VIDEO) != 0) return;
        win = SDL_CreateWindow("maestro-diff-test", 0, 0, w, h, SDL_WINDOW_HIDDEN);
        if (!win) return;
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
        ok = (ren != nullptr);
        // Fase 2/P2: el renderer consume el tamaño REAL del drawable (no el
        // solicitado): se consulta el output size y se almacena como la única
        // fuente para setDrawableMetrics.
        if (ren) SDL_GetRendererOutputSize(ren, &drawableW, &drawableH);
        if (drawableW <= 0 || drawableH <= 0) {
            drawableW = w;
            drawableH = h;
        }
    }
    
    ~SdlDummyLocal() {
        if (ren) SDL_DestroyRenderer(ren);
        if (win) SDL_DestroyWindow(win);
        SDL_Quit();
        if (hadVideo)
            ::setenv("SDL_VIDEODRIVER", prevVideo.c_str(), 1);
        else
            ::unsetenv("SDL_VIDEODRIVER");
        if (hadAudio)
            ::setenv("SDL_AUDIODRIVER", prevAudio.c_str(), 1);
        else
            ::unsetenv("SDL_AUDIODRIVER");
    }
};

// Lee la superficie persistente de `gui` (ver readLastSurfacePixels, única
// vía portable). Vacío + false si no hay framebuffer o falla ReadPixels.
bool readSurfaceLocal(GuiRenderer& gui, std::vector<GuiColor>& out) {
    int w = 0, h = 0;
    if (!gui.readLastSurfacePixels(out, w, h) || out.empty()) {
        out.clear();
        return false;
    }
    return true;
}
#endif

}  // namespace

TEST(gui_diff_primer_frame_es_completo) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    Viewport vp = makeVp();
    Cursor cur;
    doc.restore({"hola", "mundo"});
    CHECK(!gui.hasCache());
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.hasCache());
    CHECK(gui.lastWasFull());
    // contentH == height del viewport
    CHECK_EQ(gui.lastRepainted(), 5);
    CHECK_EQ(gui.lastSkipped(), 0);
    CHECK(gui.lastChromeDirty());
}

TEST(gui_diff_pantalla_quieta_no_repinta_filas) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore({"hola", "mundo"});
    Viewport vp = makeVp();
    Cursor cur;
    
    for(int i=0; i<2; i++)
        renderDoc(gui, sink, doc, cur, vp, navChrome());
    //renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 0);
    CHECK_EQ(gui.lastSkipped(), 5);
    CHECK(!gui.lastChromeDirty());
    
    // El snapshot sigue idéntico (el parcial no degrada el DTO).
    const std::string before = gui.lastContentRows()[0].plain();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK_EQ(gui.lastContentRows()[0].plain(), before);
}

TEST(gui_diff_mover_cursor_repinta_dos_filas) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore({"a", "b", "c", "d", "e"});
    Viewport vp = makeVp();
    Cursor cur;    // (0,0): línea actual = fila 0
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    cur.line = 1;  // mueve el cursor: cambian los flags CurrentLine de 2 filas
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    
    // Fila vieja + fila nueva (más la del cursor si coincide, ya incluida).
    CHECK(gui.lastRepainted() <= 3);
    CHECK(gui.lastRepainted() >= 1);
    CHECK_EQ(gui.lastRepainted() + gui.lastSkipped(), 5);
}

TEST(gui_diff_editar_una_linea_repinta_acotado) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore({"aaa", "bbb", "ccc", "ddd", "eee"});
    Viewport vp = makeVp();
    Cursor cur;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    
    doc.insertText(2, 1, "X");  // solo la fila 2 cambia (+ chrome por col)
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    CHECK(gui.lastRepainted() <= 3);
    CHECK(contains(gui.lastContentRows()[2].plain(), "X"));
}

TEST(gui_diff_invalidateCache_fuerza_completo) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore({"hola"});
    Viewport vp = makeVp();
    Cursor cur;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    
    gui.invalidateCache();
    CHECK(!gui.hasCache());
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 5);
}

TEST(gui_diff_toggle_theme_fuerza_completo) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore({"hola"});
    Viewport vp = makeVp();
    Cursor cur;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    
    gui.toggleTheme();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 5);
}

TEST(gui_diff_resize_fuerza_completo) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore({"hola"});
    Viewport vp = makeVp(5, 40);
    Cursor cur;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    Viewport wide = makeVp(5, 60);
    renderDoc(gui, sink, doc, cur, wide, navChrome());
    CHECK(gui.lastWasFull());
}

TEST(gui_diff_caches_editor_y_modal_no_hacen_thrash) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore({"hola"});
    Viewport vp = makeVp();
    Cursor cur;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    std::vector<std::string> names = {"a.txt", "b.txt"};
    gui.renderBufferList(names, 0, 0, 40, 5, sink);
    CHECK(gui.lastWasFull());  // primer modal: full en su propio caché
    
    gui.renderBufferList(names, 0, 0, 40, 5, sink);
    CHECK(!gui.lastWasFull());  // steady del modal: parcial
    CHECK_EQ(gui.lastRepainted(), 0);
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    // Volver al editor reutiliza SU caché (no lo invalidó el modal).
    CHECK(!gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 0);
}

TEST(gui_diff_modal_mover_seleccion_repinta_vieja_y_nueva) {
    GuiRenderer gui;
    NullTestSink sink;
    std::vector<std::string> names = {"a.txt", "b.txt", "c.txt"};
    gui.renderBufferList(names, 0, 0, 40, 5, sink);
    gui.renderBufferList(names, 1, 0, 40, 5, sink);
    
    // Fila 0 (pierde destacado) + fila 1 (lo gana).
    CHECK(!gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 2);
    CHECK_EQ(gui.lastRepainted() + gui.lastSkipped(), 5);
}

TEST(gui_diff_chrome_solo_no_repinta_contenido) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore({"hola"});
    Viewport vp = makeVp();
    Cursor cur;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    // Mismo contenido, otro mensaje -> solo chrome dirty.
    Message busy{std::string("Guardado"), MessageKind::Info, std::nullopt};
    renderDoc(gui, sink, doc, cur, vp, makeChromeRequest(busy, State::Navegacion));
    CHECK(!gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 0);
    CHECK(gui.lastChromeDirty());
}

TEST(gui_diff_totales_acumulan_frames) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore({"hola"});
    Viewport vp = makeVp();
    Cursor cur;
    
    for(int i=0; i<2; i++)
        renderDoc(gui, sink, doc, cur, vp, navChrome());
    //renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK_EQ(gui.totalFrames(), 2);
    CHECK_EQ(gui.totalFull(), 1);
    CHECK_EQ(gui.totalRepainted(), 5);
    CHECK_EQ(gui.totalSkipped(), 5);
}

// Paridad de píxeles: 
// el parcial pinta lo mismo que el full. Se fuerza un full (invalidate) y un parcial (steady + edición de 1 fila) 
// y se comparan las superficies persistentes
TEST(gui_sdl_parcial_iguala_full_en_pixeles) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);  // fuente real si hay (más tinta que verificar)
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    
    NullTestSink sink;
    Document doc;
    doc.restore({"hola mundo", "segunda fila", "tercera"});
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    
    // Full de referencia.
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> ref;
    if (!readSurfaceLocal(gui, ref)) SKIP("ReadPixels no disponible");
    // Steady parcial: sin cambios -> 0 filas, mismos píxeles.
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 0);
    
    std::vector<GuiColor> steady;
    CHECK(readSurfaceLocal(gui, steady));
    CHECK(steady == ref);
    
    // Edición de 1 fila en parcial.
    doc.insertText(1, 0, "XX");
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    
    std::vector<GuiColor> parcial;
    CHECK(readSurfaceLocal(gui, parcial));
    
    // Full equivalente del mismo estado.
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> full;
    CHECK(readSurfaceLocal(gui, full));
    CHECK(full == parcial);
#endif
}

// editor -> modal -> editor sin cambios debe volver a mostrar el EDITOR, no el modal. 
// Con una sola textura compartida, el tercer Present mostraba la lista
TEST(gui_sdl_volver_de_modal_muestra_editor) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);  // fuente real si hay (más tinta que verificar)
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    
    NullTestSink sink;
    Document doc;
    doc.restore({"hola mundo", "segunda fila", "tercera"});
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> editorPx;
    if (!readSurfaceLocal(gui, editorPx)) SKIP("ReadPixels no disponible");
    
    // Modal (superficie distinta, su propio full).
    std::vector<std::string> names = {"a.txt", "b.txt"};
    gui.renderBufferList(names, 0, 0, 40, 10, sink);
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> modalPx;
    CHECK(readSurfaceLocal(gui, modalPx));
    CHECK(modalPx != editorPx);  // cordura: el modal realmente se ve distinto
    
    // De vuelta al editor sin cambios: 0 filas, pero la IMAGEN es el editor.
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 0);
    
    std::vector<GuiColor> back;
    CHECK(readSurfaceLocal(gui, back));
    CHECK(back == editorPx);
    
    // Y de vuelta al modal sin cambios: también su imagen, sin repintar.
    gui.renderBufferList(names, 0, 0, 40, 10, sink);
    CHECK(!gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 0);
    
    std::vector<GuiColor> backModal;
    CHECK(readSurfaceLocal(gui, backModal));
    CHECK(backModal == modalPx);
#endif
}

// (barra residual en el chrome): 
// prompt con barra visible en el MessageBar -> mismo chrome estructural pero cursor invisible. 
// El chrome debe repintarse para borrar la barra aunque chromeDirty sea falso
// Sin la corrección, el parcial dejaba la barra dibujada y difería del full.
TEST(gui_sdl_barra_en_chrome_no_queda_residual) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);  // fuente real si hay (más tinta que verificar)
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    
    NullTestSink sink;
    Document doc;
    doc.restore({"hola mundo", "segunda"});
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    ChromeRequest prompt;
    
    cur.line = 100;  // fuera del viewport: el cursor de contenido es invisible
    cur.col = 0;
    MessageBarData mbar{std::string("Find: ho"), MessageKind::Prompt};
    mbar.cursor = 8;
    prompt.message = mbar;
    prompt.estado = "X";
    prompt.accent = StyleRole::StatusAccentDefault;
    prompt.cursorShape = FrameCursorShape::Bar;
    prompt.cursorVisibleByMode = true;
    prompt.cursorInMessageBar = true;
    
    // Prompt: barra visible en el MessageBar.
    gui.renderScreenDiff(doc, cur, vp, "t.txt", false, prompt, sink, std::nullopt, std::nullopt, std::nullopt);
    CHECK(gui.lastCursor().visible);
    CHECK(gui.lastCursor().shape == FrameCursorShape::Bar);
    
    // MISMO chrome estructural, cursor invisible: debe borrar la barra.
    ChromeRequest plain = prompt;
    plain.cursorInMessageBar = false;
    plain.cursorShape = FrameCursorShape::Block;
    gui.renderScreenDiff(doc, cur, vp, "t.txt", false, plain, sink, std::nullopt, std::nullopt, std::nullopt);
    CHECK(!gui.lastWasFull());
    CHECK(!gui.lastChromeDirty());
    CHECK(!gui.lastCursor().visible);
    
    std::vector<GuiColor> parcial;
    CHECK(readSurfaceLocal(gui, parcial));
    
    // Full equivalente: píxeles idénticos (sin barra residual).
    gui.invalidateCache();
    gui.renderScreenDiff(doc, cur, vp, "t.txt", false, plain, sink, std::nullopt, std::nullopt, std::nullopt);
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> full;
    CHECK(readSurfaceLocal(gui, full));
    CHECK(full == parcial);
#endif
}

// un cambio de métricas físicas (celda en píxeles, como el re-escalado de fuente ante un cambio HiDPI) 
// fuerza frame completo aunque la grilla en celdas sea idéntica. 
// sameLayout() solo ve celdas y Editor::resize no invalida a propósito, así que el renderer lo detecta
// solo; si no, el parcial pintaría con la geometría vieja.
TEST(gui_sdl_cambio_metricas_misma_grilla_fuerza_full) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);  // abre la fuente real y mide la celda
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    if (!gui.hasFont()) SKIP("sin fuente");
    
    NullTestSink sink;
    Document doc;
    doc.restore({"hola mundo", "segunda fila", "tercera"});
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    
    const int cw0 = gui.cellW(), ch0 = gui.cellH();
    // Misma grilla (mismo viewport), otra talla de fuente: 
    // simula el re-escalado HiDPI del loop (ensureFontPixels antes del resize).
    gui.ensureFontPixels(gui.fontPixels() * 2);
    if (gui.cellW() == cw0 && gui.cellH() == ch0)
        SKIP("la fuente no cambió de métricas");
        
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());  // grilla igual, superficie distinta
    
    std::vector<GuiColor> full;
    if (!readSurfaceLocal(gui, full)) SKIP("ReadPixels no disponible");
    
    // Y con métricas estables vuelve el parcial, con la misma imagen
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 0);
    
    std::vector<GuiColor> steady;
    CHECK(readSurfaceLocal(gui, steady));
    CHECK(steady == full);
#endif
}

// Texto largo -> texto corto en parcial: 
// no quedan restos del texto eliminado a la derecha. 
// La fila repintada limpia su fondo antes de los segmentos; 
// sin ese fill, la textura persistente conservaría la cola vieja
// y el parcial diferiría del full.
TEST(gui_sdl_texto_largo_a_corto_sin_restos) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);  // fuente real: sin ella el texto nunca se
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    if (!gui.hasFont()) SKIP("sin fuente");  // rasteriza y el test es ciego
    
    NullTestSink sink;
    Document doc;
    doc.restore({"0123456789ABCDEFGHIJ0123456789ABCDEFGHIJ", "segunda"});
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    
    // la fila acortada (0) NO es la actual: 
    // sin pad de CurrentLine, solo el fill previo la limpia entera
    cur.line = 1;  
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    // Solo se acorta la fila 0; el resto y el chrome no cambian.
    doc.restore({"corto", "segunda"});
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    CHECK(!gui.lastChromeDirty());
    CHECK_EQ(gui.lastRepainted(), 1);
    
    std::vector<GuiColor> parcial;
    if (!readSurfaceLocal(gui, parcial)) SKIP("ReadPixels no disponible");
    
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> full;
    CHECK(readSurfaceLocal(gui, full));
    CHECK(full == parcial);
#endif
}

// Cambio de tema con SDL: 
// el steady parcial en el tema nuevo coincide con el full del tema nuevo 
// (fondos y texturas del otro tema no sobreviven en la superficie persistente).
TEST(gui_sdl_toggle_theme_paridad_en_tema_nuevo) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);  // fuente real si hay (más tinta que verificar)
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    NullTestSink sink;
    Document doc;
    doc.restore({"hola mundo", "segunda fila"});
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    
    std::vector<GuiColor> dark;
    if (!readSurfaceLocal(gui, dark)) SKIP("ReadPixels no disponible");
    
    gui.toggleTheme();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> light;
    CHECK(readSurfaceLocal(gui, light));
    CHECK(light != dark);  // cordura: el tema realmente cambió la imagen
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 0);
    
    std::vector<GuiColor> steady;
    CHECK(readSurfaceLocal(gui, steady));
    CHECK(steady == light);
#endif
}

// Camino rápido de cursor-move (etapa ↑/↓ sin scroll): con el mismo
// viewport.top y sin cambios, mover el cursor construye O(1) filas
// (CurrentLine vieja+nueva), no las H del viewport. Se mide con
// Instrument::renderEditorRow (cada buildContentRow cuenta 1).
TEST(gui_diff_cursor_move_same_top_construye_O1_filas) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i)
        lines.push_back("linea numero " + std::to_string(i) + " con algo de texto");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    
    cur.line = 5;
    renderDoc(gui, sink, doc, cur, vp, navChrome());  // full
    CHECK(gui.lastWasFull());
    
    instrument::enable(true);
    instrument::resetFrame();
    cur.line = 6;  // mismo viewport.top: sin scroll
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    auto m = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK(!gui.lastWasFull());
    CHECK(gui.lastRepainted() <= 3);
    CHECK_EQ(gui.lastRepainted() + gui.lastSkipped(), 10);
    CHECK(m.renderEditorRow <= 3);  // O(1), no H=10
    CHECK(m.renderEditorRow >= 1);
}

// Paridad DTO: 
// el camino rápido deja el mismo snapshot/chrome/cursor que el
// camino completo de referencia (no solo contadores).
TEST(gui_diff_cursor_move_paridad_dto_con_full) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i)
        lines.push_back("linea numero " + std::to_string(i) +
                        " con algo de texto");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    
    cur.line = 5;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    cur.line = 6;
    renderDoc(gui, sink, doc, cur, vp, navChrome());  // camino rápido
    CHECK(!gui.lastWasFull());
    
    std::vector<std::string> fastPlain;
    std::vector<bool> fastCur;
    for (auto& r : gui.lastContentRows()) {
        fastPlain.push_back(r.plain());
        fastCur.push_back(r.isCurrentLine);
    }
    const ChromeData fastChrome = gui.lastChrome();
    const FrameCursor fastCursor = gui.lastCursor();
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());  // referencia completa
    CHECK(gui.lastWasFull());
    CHECK_EQ(gui.lastContentRows().size(), fastPlain.size());
    
    for (size_t i = 0; i < fastPlain.size(); ++i) {
        CHECK_EQ(gui.lastContentRows()[i].plain(), fastPlain[i]);
        CHECK_EQ(gui.lastContentRows()[i].isCurrentLine, fastCur[i]);
    }
    CHECK(gui.lastChrome() == fastChrome);
    CHECK(gui.lastCursor().visible == fastCursor.visible);
    CHECK(gui.lastCursor().shape == fastCursor.shape);
    CHECK(gui.lastCursor().cell == fastCursor.cell);
}

// Fallback correcto: 
// con selección activa el camino rápido declina (el highlight cubre N filas) 
// y el camino completo resuelve bien.
TEST(gui_diff_cursor_move_con_seleccion_cae_a_completo_pero_correcto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i)
        lines.push_back("linea numero " + std::to_string(i) + " con algo de texto");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    
    cur.line = 5;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    const std::optional<Selection> sel = Selection{Position{5, 0}, Position{5, 3}};
    instrument::enable(true);
    instrument::resetFrame();
    cur.line = 6;
    gui.renderScreenDiff(doc, cur, vp, "t.txt", false, navChrome(), sink, sel, std::nullopt, std::nullopt);
    auto m = instrument::snapshotAndReset();
    instrument::enable(false);
    
    // Construyó todo el viewport (fallback), pero el pintado sigue siendo
    // diferencial (caché válido) y el highlight quedó aplicado.
    CHECK_EQ(m.renderEditorRow, 10u);
    CHECK(!gui.lastWasFull());
    CHECK(gui.lastContentRows()[5].hasRole(StyleRole::Selection));
}

// Paridad de píxeles (SDL dummy): 
// el cursor-move rápido pinta lo mismo que el full, 
// incluido el glifo bajo el cursor Block (resuelto vía snapshot en el camino rápido y vía Frame en el completo).
TEST(gui_sdl_cursor_move_paridad_pixeles_con_full) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    NullTestSink sink;
    Document doc;
    doc.restore({"hola mundo", "segunda fila", "tercera línea", "cuarta fila", "quinta"});
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    
    cur.line = 1;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    cur.line = 2;  // mismo viewport.top: camino rápido (Block en navegación)
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    
    std::vector<GuiColor> parcial;
    if (!readSurfaceLocal(gui, parcial)) SKIP("ReadPixels no disponible");
    
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> full;
    CHECK(readSurfaceLocal(gui, full));
    CHECK(full == parcial);
#endif
}

// Scroll +1: 
// rota snapshots y construye O(1) filas (entrante + CurrentLine), no las H del viewport. 
// El repintado sigue saliendo del caché hasta el
// scroll-blit (etapa siguiente): acá se mide CONSTRUCCIÓN, no pintado.
TEST(gui_diff_scroll_plus1_construye_O1_filas) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i)
        lines.push_back("linea numero " + std::to_string(i) + " con algo de texto");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    vp.top = 10;
    Cursor cur;
    cur.line = 12;
    
    // full
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    instrument::enable(true);
    instrument::resetFrame();
    // scroll +1 con el cursor acompañando (caso ↑/↓ en borde)
    vp.top = 11;  
    cur.line = 13;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    auto m = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK(!gui.lastWasFull());
    // Entrante (línea 20) + CurrentLine vieja (12) y nueva (13): O(1).
    CHECK(m.renderEditorRow <= 4);
    CHECK(m.renderEditorRow >= 1);
    // La fila entrante quedó cacheada con el contenido correcto.
    CHECK(contains(gui.lastContentRows()[9].plain(), "linea numero 20"));
}

// Scroll -1: simétrico al +1.
TEST(gui_diff_scroll_minus1_construye_O1_filas) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i)
        lines.push_back("linea numero " + std::to_string(i) + " con algo de texto");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    vp.top = 11;
    Cursor cur;
    cur.line = 13;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    instrument::enable(true);
    instrument::resetFrame();
    vp.top = 10;
    cur.line = 12;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    auto m = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK(!gui.lastWasFull());
    CHECK(m.renderEditorRow <= 4);
    CHECK(m.renderEditorRow >= 1);
    CHECK(contains(gui.lastContentRows()[0].plain(), "linea numero 10"));
}

// Paridad DTO del scroll: 
// rotación + entrante + CurrentLine dan el mismo snapshot/chrome/cursor que el camino completo 
// (gutter, tabs y roles incluidos: la entrada i sigue siendo docLine top+i).
TEST(gui_diff_scroll_paridad_dto_con_full) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i)
        lines.push_back("linea numero " + std::to_string(i) + " con algo de texto");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    vp.top = 10;
    Cursor cur;
    cur.line = 12;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    vp.top = 11;
    cur.line = 13;
    
    // scroll rapido
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    
    std::vector<std::string> fastPlain;
    std::vector<bool> fastCur;
    for (auto& r : gui.lastContentRows()) {
        fastPlain.push_back(r.plain());
        fastCur.push_back(r.isCurrentLine);
    }
    const ChromeData fastChrome = gui.lastChrome();
    const FrameCursor fastCursor = gui.lastCursor();
    gui.invalidateCache();
    
    // referencia completa
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    CHECK_EQ(gui.lastContentRows().size(), fastPlain.size());
    
    for (size_t i = 0; i < fastPlain.size(); ++i) {
        CHECK_EQ(gui.lastContentRows()[i].plain(), fastPlain[i]);
        CHECK_EQ(gui.lastContentRows()[i].isCurrentLine, fastCur[i]);
    }
    CHECK(gui.lastChrome() == fastChrome);
    CHECK(gui.lastCursor().visible == fastCursor.visible);
    CHECK(gui.lastCursor().shape == fastCursor.shape);
    CHECK(gui.lastCursor().cell == fastCursor.cell);
}

// Scroll con selección IGUAL (no cambió): 
// el overlay es función de docLine y la rotación lo preserva, 
// así que el camino rápido sigue valiendo.
TEST(gui_diff_scroll_con_seleccion_igual_reutiliza) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i)
        lines.push_back("linea numero " + std::to_string(i) + " con algo de texto");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    vp.top = 10;
    Cursor cur;
    cur.line = 12;
    const std::optional<Selection> sel = Selection{Position{12, 0}, Position{14, 4}}; 
    gui.renderScreenDiff(doc, cur, vp, "t.txt", false, navChrome(), sink, sel, std::nullopt, std::nullopt);
    CHECK(gui.lastWasFull());
    
    instrument::enable(true);
    instrument::resetFrame();
    vp.top = 11;
    cur.line = 13;
    gui.renderScreenDiff(doc, cur, vp, "t.txt", false, navChrome(), sink, sel, std::nullopt, std::nullopt);
    auto m = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK(!gui.lastWasFull());
    CHECK(m.renderEditorRow <= 4);
    
    // El highlight rotó con las filas (líneas 12-14 siguen marcadas donde corresponde bajo el nuevo top).
    CHECK(gui.lastContentRows()[1].hasRole(StyleRole::Selection));
    CHECK(gui.lastContentRows()[3].hasRole(StyleRole::Selection));
}

// Fallback: scroll + selección CAMBIADA reconstruye todo (correcto).
TEST(gui_diff_scroll_con_seleccion_cambiada_fallback_completo) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i)
        lines.push_back("linea numero " + std::to_string(i) + " con algo de texto");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    vp.top = 10;
    Cursor cur;
    cur.line = 12;
    const std::optional<Selection> sel1 = Selection{Position{12, 0}, Position{12, 3}};
    
    gui.renderScreenDiff(doc, cur, vp, "t.txt", false, navChrome(), sink, sel1, std::nullopt, std::nullopt);
    CHECK(gui.lastWasFull());
    
    const std::optional<Selection> sel2 = Selection{Position{13, 0}, Position{15, 4}};
    instrument::enable(true);
    instrument::resetFrame();
    vp.top = 11;
    cur.line = 13;
    gui.renderScreenDiff(doc, cur, vp, "t.txt", false, navChrome(), sink, sel2, std::nullopt, std::nullopt);
    auto m = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK_EQ(m.renderEditorRow, 10u);  // camino completo
    CHECK(!gui.lastWasFull());         // ...pero pintado diferencial válido
    CHECK(gui.lastContentRows()[2].hasRole(StyleRole::Selection));
}

// Camino rápido: salto mediano (0 < |delta| < H) rota snapshots y construye
// solo las filas entrantes + CurrentLine, con paridad DTO contra el full.
TEST(gui_diff_scroll_delta_medio_camino_rapido) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i)
        lines.push_back("linea numero " + std::to_string(i) + " con algo de texto");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    vp.top = 10;
    Cursor cur;
    cur.line = 12;

    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());

    instrument::enable(true);
    instrument::resetFrame();
    vp.top = 15;               // salto intermedio: delta +5 (< H=10)
    cur.line = 17;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    auto m = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK(!gui.lastWasFull());
    // Entrantes (5 filas) + CurrentLine nueva (1): lejos de las H del full.
    CHECK(m.renderEditorRow <= 7);
    CHECK(m.renderEditorRow >= 5);
    CHECK_EQ(gui.lastRepainted() + gui.lastSkipped(), 10);
    CHECK(contains(gui.lastContentRows()[0].plain(), "linea numero 15"));
    checkFastScrollParity(gui, sink, doc, cur, vp, navChrome());
}

// Delta menor que H (±3): rotación + entrantes + CurrentLine vieja/nueva.
TEST(gui_diff_scroll_delta_menor_que_H_paridad_dto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i)
        lines.push_back("linea numero " + std::to_string(i) + " con algo de texto");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    const ChromeRequest chrome = navChrome();

    auto transition = [&](int fromTop, int fromLine, int toTop, int toLine) {
        gui.invalidateCache();
        vp.top = fromTop;
        cur.line = fromLine;
        renderDoc(gui, sink, doc, cur, vp, chrome);
        CHECK(gui.lastWasFull());
        instrument::enable(true);
        instrument::resetFrame();
        vp.top = toTop;
        cur.line = toLine;
        renderDoc(gui, sink, doc, cur, vp, chrome);
        auto m = instrument::snapshotAndReset();
        instrument::enable(false);
        CHECK(!gui.lastWasFull());
        CHECK(m.renderEditorRow <= 5);
        CHECK(contains(gui.lastContentRows()[0].plain(),
                       "linea numero " + std::to_string(toTop)));
        checkFastScrollParity(gui, sink, doc, cur, vp, chrome);
    };
    transition(10, 12, 13, 15);  // delta +3
    transition(13, 15, 10, 12);  // delta -3
}

// Página completa sin solape |delta| == H (h=6): reconstruye las H filas
// directo sin rotar, y también cubre |delta| > H.
TEST(gui_diff_scroll_pagina_sin_solape_h6_paridad_dto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 50; ++i)
        lines.push_back("linea numero " + std::to_string(i));
    doc.restore(lines);
    Viewport vp = makeVp(6, 40);
    vp.top = 10;
    Cursor cur;
    cur.line = 12;
    const ChromeRequest chrome = navChrome();

    renderDoc(gui, sink, doc, cur, vp, chrome);
    CHECK(gui.lastWasFull());

    auto page = [&](int toTop, int toLine) {
        instrument::enable(true);
        instrument::resetFrame();
        vp.top = toTop;
        cur.line = toLine;
        renderDoc(gui, sink, doc, cur, vp, chrome);
        auto m = instrument::snapshotAndReset();
        instrument::enable(false);
        CHECK(!gui.lastWasFull());
        CHECK_EQ(m.renderEditorRow, 6u);
        CHECK_EQ(gui.lastRepainted(), 6);
        CHECK_EQ(gui.lastSkipped(), 0);
        CHECK(contains(gui.lastContentRows()[0].plain(),
                       "linea numero " + std::to_string(toTop)));
        checkFastScrollParity(gui, sink, doc, cur, vp, chrome);
    };
    page(16, 18);  // PageDown: delta +6 == H
    page(10, 12);  // PageUp: delta -6 == H
    page(22, 24);  // salto mayor que una página: delta +12 > H
}

// Página completa sin solape con h=48 (viewport del informe).
TEST(gui_diff_scroll_pagina_sin_solape_h48_paridad_dto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 120; ++i)
        lines.push_back("linea numero " + std::to_string(i));
    doc.restore(lines);
    Viewport vp = makeVp(48, 40);
    vp.top = 10;
    Cursor cur;
    cur.line = 20;
    const ChromeRequest chrome = navChrome();

    renderDoc(gui, sink, doc, cur, vp, chrome);
    CHECK(gui.lastWasFull());

    instrument::enable(true);
    instrument::resetFrame();
    vp.top = 58;
    cur.line = 68;
    renderDoc(gui, sink, doc, cur, vp, chrome);
    auto down = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK(!gui.lastWasFull());
    CHECK_EQ(down.renderEditorRow, static_cast<unsigned>(48));
    CHECK_EQ(gui.lastRepainted(), 48);
    CHECK_EQ(gui.lastSkipped(), 0);
    CHECK(contains(gui.lastContentRows()[0].plain(), "linea numero 58"));
    checkFastScrollParity(gui, sink, doc, cur, vp, chrome);

    instrument::enable(true);
    instrument::resetFrame();
    vp.top = 10;
    cur.line = 20;
    renderDoc(gui, sink, doc, cur, vp, chrome);
    auto up = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK(!gui.lastWasFull());
    CHECK_EQ(up.renderEditorRow, static_cast<unsigned>(48));
    CHECK(contains(gui.lastContentRows()[0].plain(), "linea numero 10"));
    checkFastScrollParity(gui, sink, doc, cur, vp, chrome);
}

// Página en los bordes con clamp: |delta| < H por actualización parcial
// (arriba y abajo) sigue usando rotación + entrantes con paridad exacta.
TEST(gui_diff_scroll_pagina_bordes_clamp_paridad_dto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 20; ++i)
        lines.push_back("linea numero " + std::to_string(i));
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    Cursor cur;
    const ChromeRequest chrome = navChrome();

    auto transition = [&](int fromTop, int fromLine, int toTop, int toLine) {
        gui.invalidateCache();
        vp.top = fromTop;
        cur.line = fromLine;
        renderDoc(gui, sink, doc, cur, vp, chrome);
        CHECK(gui.lastWasFull());
        instrument::enable(true);
        instrument::resetFrame();
        vp.top = toTop;
        cur.line = toLine;
        renderDoc(gui, sink, doc, cur, vp, chrome);
        auto m = instrument::snapshotAndReset();
        instrument::enable(false);
        CHECK(!gui.lastWasFull());
        CHECK(m.renderEditorRow <= 8);
        CHECK(contains(gui.lastContentRows()[0].plain(),
                       "linea numero " + std::to_string(toTop)));
        checkFastScrollParity(gui, sink, doc, cur, vp, chrome);
    };
    // PageDown desde top=4: clamp en el final -> top=10, delta real +6 < H.
    transition(4, 5, 10, 11);
    // PageUp desde top=6: clamp en el inicio -> top=0, delta real -6 < H.
    transition(6, 7, 0, 1);
}

// Si cambia selección, lenguaje, versión/documento o layout, el camino rápido
// declina aunque el delta sea mediano y el resultado sigue siendo correcto.
TEST(gui_diff_scroll_media_declina_ante_cambios) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 30; ++i)
        lines.push_back("linea numero " + std::to_string(i));
    doc.restore(lines);
    Viewport vp = makeVp(6, 40);
    vp.top = 10;
    Cursor cur;
    cur.line = 12;
    const ChromeRequest chrome = navChrome();

    // `expectFullPaint` es el valor de lastWasFull() (pintado completo por
    // falta de caché o cambio de geometría/tema), NO indica si se usó el
    // camino completo: éste también hace diff parcial si la caché y el layout
    // siguen siendo válidos. La declinación del camino rápido se verifica
    // directamente contando buildContentRow (renderEditorRow == H = 6; el
    // camino rápido para delta +2 construiría solo 2 entrantes + CurrentLine).
    auto expectFullBuild = [&](const std::string& filename,
                               bool expectFullPaint) {
        instrument::enable(true);
        instrument::resetFrame();
        gui.renderScreenDiff(doc, cur, vp, filename, false, chrome, sink,
                             std::nullopt, std::nullopt, std::nullopt);
        auto m = instrument::snapshotAndReset();
        instrument::enable(false);
        CHECK_EQ(m.renderEditorRow, 6u);
        CHECK_EQ(gui.lastWasFull(), expectFullPaint);
    };

    // Selección cambiada (delta +2): full build; el highlight queda aplicado.
    gui.invalidateCache();
    vp.top = 10;
    cur.line = 12;
    renderDoc(gui, sink, doc, cur, vp, chrome);
    const std::optional<Selection> sel =
        Selection{Position{12, 0}, Position{13, 4}};
    vp.top = 12;
    cur.line = 14;
    instrument::enable(true);
    instrument::resetFrame();
    gui.renderScreenDiff(doc, cur, vp, "t.txt", false, chrome, sink, sel,
                         std::nullopt, std::nullopt);
    auto mSel = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK_EQ(mSel.renderEditorRow, 6u);
    CHECK(!gui.lastWasFull());  // full build, pintado diferencial
    CHECK(gui.lastContentRows()[0].hasRole(StyleRole::Selection));

    // Cambio de lenguaje (t.txt -> t.cpp): declina y construye todo. La
    // caché/layout siguen válidos, así que el pintado es diferencial.
    gui.invalidateCache();
    vp.top = 10;
    cur.line = 12;
    renderDoc(gui, sink, doc, cur, vp, chrome);
    vp.top = 12;
    cur.line = 14;
    expectFullBuild("t.cpp", false);

    // Cambio de versión del documento (misma cantidad de líneas): declina y
    // construye todo; el diff sigue siendo parcial.
    gui.invalidateCache();
    vp.top = 10;
    cur.line = 12;
    renderDoc(gui, sink, doc, cur, vp, chrome);
    doc.insertText(20, 0, "X");
    vp.top = 12;
    cur.line = 14;
    expectFullBuild("t.txt", false);

    // Cambio de instancia de documento (buffer distinto, mismas dimensiones).
    gui.invalidateCache();
    vp.top = 10;
    cur.line = 12;
    renderDoc(gui, sink, doc, cur, vp, chrome);
    Document other;
    other.restore(lines);
    vp.top = 12;
    cur.line = 14;
    instrument::enable(true);
    instrument::resetFrame();
    gui.renderScreenDiff(other, cur, vp, "t.txt", false, chrome, sink,
                         std::nullopt, std::nullopt, std::nullopt);
    auto mDoc = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK_EQ(mDoc.renderEditorRow, 6u);
    CHECK(!gui.lastWasFull());  // full build, pintado diferencial

    // Cambio de layout (ancho): declina, cambia la geometría y el frame es
    // completo también en el pintado.
    gui.invalidateCache();
    vp.top = 10;
    cur.line = 12;
    renderDoc(gui, sink, doc, cur, vp, chrome);
    vp.top = 12;
    vp.width = 50;
    cur.line = 14;
    expectFullBuild("t.txt", true);
}

// Paridad de píxeles del scroll (SDL dummy): 
// la rotación + entrante pintan lo mismo que el full, con gutter y cursor Block correctos tras el ráster.
TEST(gui_sdl_scroll_paridad_pixeles_con_full) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 15; ++i)
        lines.push_back("linea " + std::to_string(i) + " de prueba");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    vp.top = 0;
    Cursor cur;
    cur.line = 2;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    vp.top = 1;
    cur.line = 3;  // scroll +1 rápido
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    
    std::vector<GuiColor> parcial;
    if (!readSurfaceLocal(gui, parcial)) SKIP("ReadPixels no disponible");
    
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> full;
    CHECK(readSurfaceLocal(gui, full));
    CHECK(full == parcial);
#endif
}

// Paridad de píxeles del scroll vertical de página / saltos medianos (SDL
// dummy): cubre scroll-blit con |delta| > 1 (sin soft-wrap) y el caso sin
// solape |delta| >= H, alternando PageDown/PageUp repetidos.
TEST(gui_sdl_scroll_paginas_paridad_pixeles_con_full) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");

    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());

    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i)
        lines.push_back("linea " + std::to_string(i) + " de prueba con texto");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    vp.top = 4;
    Cursor cur;
    cur.line = 12;
    const ChromeRequest chrome = navChrome();

    renderDoc(gui, sink, doc, cur, vp, chrome);
    CHECK(gui.lastWasFull());

    auto parity = [&](int toTop, int toLine) -> bool {
        vp.top = toTop;
        cur.line = toLine;
        renderDoc(gui, sink, doc, cur, vp, chrome);
        CHECK(!gui.lastWasFull());
        std::vector<GuiColor> parcial;
        if (!readSurfaceLocal(gui, parcial)) return false;

        gui.invalidateCache();
        renderDoc(gui, sink, doc, cur, vp, chrome);
        CHECK(gui.lastWasFull());
        std::vector<GuiColor> full;
        CHECK(readSurfaceLocal(gui, full));
        CHECK(full == parcial);
        return true;
    };

    // Scroll-blit con |delta| > 1 en ambos sentidos.
    if (!parity(7, 15)) SKIP("ReadPixels no disponible");   // +3
    if (!parity(3, 11)) SKIP("ReadPixels no disponible");   // -4
    // Páginas completas sin solape repetidas (PageDown/PageUp).
    if (!parity(13, 21)) SKIP("ReadPixels no disponible");  // +10 == H
    if (!parity(23, 31)) SKIP("ReadPixels no disponible");  // +10 == H
    if (!parity(13, 21)) SKIP("ReadPixels no disponible");  // -10 == H
    if (!parity(3, 11)) SKIP("ReadPixels no disponible");   // -10 == H
    // Un delta menor intercalado tras las páginas.
    if (!parity(7, 15)) SKIP("ReadPixels no disponible");   // +4
#endif
}

// Scroll de una fila en AMBAS direcciones con el cursor Block pegado al borde del viewport: 
// el blit debe dejar exactamente los mismos píxeles que el frame completo, 
// incluida la fila de borde (borrado del cursor viejo y dibujado del nuevo), 
// que el desplazamiento de región puede dejar residual.
TEST(gui_sdl_scroll_bordes_cursor_block_paridad_pixeles) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 20; ++i)
        lines.push_back("linea " + std::to_string(i) + " de prueba");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    Cursor cur;

    auto paridad = [&](int fromTop, int fromLine, int toTop, int toLine, int filaCursorEsperada) -> bool {
        gui.invalidateCache();
        vp.top = fromTop;
        cur.line = fromLine;
        renderDoc(gui, sink, doc, cur, vp, navChrome());
        CHECK(gui.lastWasFull());
        CHECK(gui.lastCursor().shape == FrameCursorShape::Block);
        CHECK_EQ(gui.lastCursor().cell.row, fromLine - fromTop);
        
        vp.top = toTop;
        cur.line = toLine;
        renderDoc(gui, sink, doc, cur, vp, navChrome());
        CHECK(!gui.lastWasFull());  // scroll ±1 por el camino rápido
        CHECK(gui.lastCursor().shape == FrameCursorShape::Block);
        CHECK_EQ(gui.lastCursor().cell.row, filaCursorEsperada);
        
        std::vector<GuiColor> parcial;
        if (!readSurfaceLocal(gui, parcial)) return false;
        
        gui.invalidateCache();
        vp.top = toTop;
        cur.line = toLine;
        renderDoc(gui, sink, doc, cur, vp, navChrome());
        CHECK(gui.lastWasFull());
        
        std::vector<GuiColor> full;
        CHECK(readSurfaceLocal(gui, full));
        CHECK(full == parcial);
        return true;
    };

    // +1 con el cursor Block en la última fila visible.
    if (!paridad(4, 13, 5, 14, 9)) SKIP("ReadPixels no disponible");
    
    // -1 con el cursor Block en la primera fila visible.
    if (!paridad(5, 5, 4, 4, 0)) SKIP("ReadPixels no disponible");
#endif
}

// Framebuffer: 
// si falla SOLO la adquisición del destino del scroll-blit, el origen sigue vigente y 
// la rama de recuperación repinta todo el contenido sobre él. 
// El frame actual NO se queda con la imagen vieja (ni sin pintar):
// los píxeles deben igualar al frame completo del estado nuevo.
TEST(gui_sdl_scroll_dst_fb_falla_repinta_frame_actual) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    gui.setFramebufAcquireFailAfterForTests(-1);
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 20; ++i)
        lines.push_back("linea " + std::to_string(i) + " de prueba");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    vp.top = 4;
    Cursor cur;
    cur.line = 4;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());

    vp.top = 5;
    cur.line = 5;
    gui.setFramebufAcquireFailAfterForTests(1);  // deja pasar el origen
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    
    std::vector<GuiColor> reparado;
    if (!readSurfaceLocal(gui, reparado)) SKIP("ReadPixels no disponible");
    
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> full;
    CHECK(readSurfaceLocal(gui, full));
    CHECK(reparado == full);

    gui.setFramebufAcquireFailAfterForTests(-1);
#endif
}

// Framebuffer: en una página completa (|delta| >= H) el camino rápido pinta
// sobre la superficie activa. Si la adquisición falla, debe declinar ANTES de
// mutar snapshots/estado para que el camino completo resuelva el frame actual;
// nunca debe quedar visible la página anterior hasta el próximo render.
TEST(gui_sdl_scroll_pagina_fb_falla_declina_y_presenta_frame_actual) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");

    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    gui.setFramebufAcquireFailAfterForTests(-1);

    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 60; ++i)
        lines.push_back("linea numero " + std::to_string(i) + " de prueba");
    doc.restore(lines);
    Viewport vp = makeVp(6, 40);
    vp.top = 0;
    Cursor cur;
    cur.line = 2;
    const ChromeRequest chrome = navChrome();

    renderDoc(gui, sink, doc, cur, vp, chrome);
    CHECK(gui.lastWasFull());

    auto falloPagina = [&](int toTop, int toLine) -> bool {
        vp.top = toTop;
        cur.line = toLine;
        // Falla la siguiente adquisición de la superficie activa.
        gui.setFramebufAcquireFailAfterForTests(0);
        renderDoc(gui, sink, doc, cur, vp, chrome);
        // El camino rápido declinó sin mutar: la caché sigue válida y el
        // frame actual ya muestra la página nueva (resuelta por el full).
        CHECK(gui.hasContentCache());
        CHECK(contains(gui.lastContentRows()[0].plain(),
                       "linea numero " + std::to_string(toTop)));
        std::vector<GuiColor> actual;
        if (!readSurfaceLocal(gui, actual)) return false;

        gui.invalidateCache();
        renderDoc(gui, sink, doc, cur, vp, chrome);
        CHECK(gui.lastWasFull());
        std::vector<GuiColor> full;
        CHECK(readSurfaceLocal(gui, full));
        CHECK(actual == full);
        return true;
    };

    if (!falloPagina(6, 8)) SKIP("ReadPixels no disponible");    // +6 == H
    if (!falloPagina(12, 14)) SKIP("ReadPixels no disponible");  // +6 == H
    if (!falloPagina(18, 20)) SKIP("ReadPixels no disponible");  // +6 == H
    if (!falloPagina(6, 8)) SKIP("ReadPixels no disponible");    // -12 > H
    if (!falloPagina(0, 2)) SKIP("ReadPixels no disponible");    // -6 == H
    gui.setFramebufAcquireFailAfterForTests(-1);
#endif
}

// Framebuffer: 
// si falla la adquisición en el camino rápido de cursor, la caché se invalida 
// y el frame actual queda pendiente, pero el SIGUIENTE ya debe ser completo y correcto
TEST(gui_sdl_fb_falla_reconstruye_siguiente_frame) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    gui.setFramebufAcquireFailAfterForTests(-1);
    
    NullTestSink sink;
    Document doc;
    doc.restore({"linea 0", "linea 1", "linea 2", "linea 3", "linea 4",
                 "linea 5", "linea 6", "linea 7"});
    Viewport vp = makeVp(10, 40);
    vp.top = 0;
    Cursor cur;
    cur.line = 3;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());

    // Movimiento de cursor (mismo top): tryFastCursorMove adquiere una sola
    // superficie; el hook la hace fallar y la caché se invalida.
    cur.line = 4;
    gui.setFramebufAcquireFailAfterForTests(0);
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.hasContentCache());

    gui.setFramebufAcquireFailAfterForTests(-1);
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    CHECK(gui.hasContentCache());
    
    std::vector<GuiColor> recompuesto;
    if (!readSurfaceLocal(gui, recompuesto)) SKIP("ReadPixels no disponible");
    
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> full;
    CHECK(readSurfaceLocal(gui, full));
    CHECK(recompuesto == full);
#endif
}

// Framebuffer: 
// si falla la adquisición del ORIGEN del scroll-blit no hay imagen vigente desde la que desplazar. 
// La caché se invalida y el frame siguiente debe ser completo e idéntico a un render limpio.
TEST(gui_sdl_scroll_src_fb_falla_invalida_y_reconstruye) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    gui.setFramebufAcquireFailAfterForTests(-1);
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 20; ++i)
        lines.push_back("linea " + std::to_string(i) + " de prueba");
    doc.restore(lines);
    Viewport vp = makeVp(10, 40);
    vp.top = 4;
    Cursor cur;
    cur.line = 4;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());

    vp.top = 5;
    cur.line = 5;
    gui.setFramebufAcquireFailAfterForTests(0);  // falla el origen
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.hasContentCache());

    gui.setFramebufAcquireFailAfterForTests(-1);
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    CHECK(gui.hasContentCache());
    
    std::vector<GuiColor> recompuesto;
    if (!readSurfaceLocal(gui, recompuesto)) SKIP("ReadPixels no disponible");
    
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> full;
    CHECK(readSurfaceLocal(gui, full));
    CHECK(recompuesto == full);
#endif
}

// Framebuffer: 
// recreación de las superficies persistentes (resize/renderer).
// El próximo render debe repintar la imagen completa aunque el diff lógico diga "sin filas sucias": 
// la superficie vieja (y su contenido) ya no existe.
TEST(gui_sdl_framebuffer_recreado_repinta_imagen_completa) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    NullTestSink sink;
    Document doc;
    doc.restore({"linea 0", "linea 1", "linea 2", "linea 3", "linea 4",
                 "linea 5", "linea 6", "linea 7"});
    Viewport vp = makeVp(10, 40);
    vp.top = 0;
    Cursor cur;
    cur.line = 3;
    
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    std::vector<GuiColor> ref;
    if (!readSurfaceLocal(gui, ref)) SKIP("ReadPixels no disponible");

    gui.dropContentFramebuffersForTests();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    std::vector<GuiColor> recreado;
    CHECK(readSurfaceLocal(gui, recreado));
    CHECK(recreado == ref);  // imagen completa, no una superficie en blanco

    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    CHECK_EQ(gui.lastRepainted(), 0);
    
    std::vector<GuiColor> steady;
    CHECK(readSurfaceLocal(gui, steady));
    CHECK(steady == ref);
#endif
}

// Soft Wrap: 
// el camino rápido de cursor-move no puede mapear `docLine - viewport.top` a filas visuales. 
// Al moverse dentro de una línea larga cambian de CurrentLine TODAS sus continuaciones, no solo una fila.
// También al saltar entre líneas lógicas el mapeo deja de ser 1:1. 
// El fast path debe declinar y el resultado (DTO) coincidir con el frame completo.
TEST(gui_diff_softwrap_cursor_move_fuerza_completo_y_paridad_dto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore(softWrapLines());
    Viewport vp = makeVp(6, 24);
    Cursor cur;
    
    const int textWidth = vp.width - gutterWidth(doc.lineCount(), vp.width);
    softwrap::Index idx;
    CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
    CHECK(idx.enabled());
    
    gui.setWrapIndex(&idx);
    renderDoc(gui, sink, doc, cur, vp, navChrome());  // full inicial
    CHECK(gui.lastWasFull());
    CHECK_EQ(gui.lastContentRows().size(), static_cast<size_t>(6));

    // Movimiento dentro de L0: de la primera fila visual a su continuación.
    instrument::enable(true);
    instrument::resetFrame();
    cur.col = 20;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    auto moved = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK_EQ(moved.renderEditorRow, 6u);               // frame completo, no O(1)
    CHECK(gui.lastContentRows()[1].isCurrentLine);
    CHECK(gui.lastContentRows()[2].isCurrentLine);
    
    std::vector<std::string> fastPlain;
    std::vector<bool> fastCur;
    captureContent(gui, fastPlain, fastCur);
    const std::vector<GuiContentRow> fastRows = gui.lastContentRows();
    const ChromeData fastChrome = gui.lastChrome();
    const FrameCursor fastCursor = gui.lastCursor();

    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    CHECK_EQ(gui.lastContentRows().size(), fastPlain.size());
    CHECK_EQ(gui.lastContentRows().size(), static_cast<size_t>(6));
    
    // Paridad fila a fila: 
    // segmentos, roles y CurrentLine de TODAS las filas visuales (no solo el texto aplanado).
    CHECK(gui.lastContentRows() == fastRows);
    for (size_t i = 0; i < fastPlain.size(); ++i) {
        CHECK_EQ(gui.lastContentRows()[i].plain(), fastPlain[i]);
        CHECK_EQ(gui.lastContentRows()[i].isCurrentLine, fastCur[i]);
    }
    CHECK(gui.lastChrome() == fastChrome);
    CHECK(gui.lastCursor().visible == fastCursor.visible);
    CHECK(gui.lastCursor().shape == fastCursor.shape);
    CHECK(gui.lastCursor().cell == fastCursor.cell);

    // Movimiento entre líneas lógicas 
    // (L0 -> L1, una sola fila visual).
    instrument::enable(true);
    instrument::resetFrame();
    cur.line = 1;
    cur.col = 0;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    moved = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK_EQ(moved.renderEditorRow, 6u);
    
    captureContent(gui, fastPlain, fastCur);
    const std::vector<GuiContentRow> fastRowsL1 = gui.lastContentRows();
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    CHECK_EQ(gui.lastContentRows().size(), fastPlain.size());
    CHECK(gui.lastContentRows() == fastRowsL1);
    for (size_t i = 0; i < fastPlain.size(); ++i) {
        CHECK_EQ(gui.lastContentRows()[i].plain(), fastPlain[i]);
        CHECK_EQ(gui.lastContentRows()[i].isCurrentLine, fastCur[i]);
    }
}

// Soft Wrap + scroll: top avanza una línea lógica, pero el caché rota por la
// distancia visual real (las tres filas de L0). Las entrantes salen del índice
// de destino y CurrentLine conserva todas sus continuaciones.
TEST(gui_diff_softwrap_scroll_camino_rapido_y_paridad_dto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore(softWrapLines());
    Viewport vp = makeVp(6, 24);
    Cursor cur;
    cur.col = 20;  // continuación de L0
    
    const int textWidth = vp.width - gutterWidth(doc.lineCount(), vp.width);
    softwrap::Index idx;
    CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
    CHECK(idx.enabled());
    
    gui.setWrapIndex(&idx);
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    CHECK(gui.lastContentRows()[1].isCurrentLine);
    CHECK(gui.lastContentRows()[2].isCurrentLine);

    instrument::enable(true);
    instrument::resetFrame();
    cur.line = 1;                      // cursor en la primera fila visible tras el scroll
    cur.col  = 0;
    vp.top   = 1;                      // scroll +1 línea lógica
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    auto scrolled = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK_EQ(scrolled.buildScreen, 0u);  // no se construyó un Frame completo
    CHECK(!gui.lastWasFull());
    // Delta visual +3: tres entrantes + CurrentLine nueva en la fila 0.
    CHECK_EQ(scrolled.renderEditorRow, 4u);
    // La nueva fila 0 es la línea L1 ("corta"), no la continuación de L0.
    CHECK(gui.lastContentRows()[0].isCurrentLine);
    CHECK(contains(gui.lastContentRows()[0].plain(), "corta"));
    
    checkFastScrollParity(gui, sink, doc, cur, vp, navChrome());
}

// Soft Wrap: cambiar solo topOffset desplaza el ancla una fila visual. El
// caché rota +1 y reconstruye la entrante y las continuaciones necesarias.
TEST(gui_diff_softwrap_topoffset_camino_rapido_y_paridad_dto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore(softWrapLines());
    Viewport vp = makeVp(6, 24);
    Cursor cur;
    
    cur.col = 20;  // continuación de L0
    const int textWidth = vp.width - gutterWidth(doc.lineCount(), vp.width);
    softwrap::Index idx;
    
    CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
    CHECK(idx.enabled());
    
    gui.setWrapIndex(&idx);
    // Render inicial: top=0, 
    // topOffset=0 -> primera fila visual es la de L0.
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    
    const auto firstRows = gui.lastContentRows();
    CHECK_EQ(firstRows.size(), static_cast<size_t>(6));
    CHECK(contains(firstRows[0].plain(), std::string(16, 'a')));  // L0 desde col 0

    // Cambiar solo topOffset a 1 (top permanece 0). 
    // La primera fila visual ahora es la continuación de L0 (columna 16), 
    // no L0 desde 0.
    vp.topOffset = 1;

    instrument::enable(true);
    instrument::resetFrame();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    auto offsetChanged = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK_EQ(offsetChanged.buildScreen, 0u);
    CHECK(!gui.lastWasFull());
    // Una entrante + las dos continuaciones de L0 que siguen visibles.
    CHECK_EQ(offsetChanged.renderEditorRow, 3u);
    // La primera fila mostrada es la continuación de L0, no L0 desde 0.
    CHECK(!contains(gui.lastContentRows()[0].plain(), std::string(16, 'a'))
          || gui.lastContentRows()[0].plain() != firstRows[0].plain());

    checkFastScrollParity(gui, sink, doc, cur, vp, navChrome());
}

TEST(gui_diff_softwrap_paginas_lineas_cortas_paridad_dto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 40; ++i) {
        lines.push_back("linea corta " + std::to_string(i));
    }
    doc.restore(lines);
    Viewport vp = makeVp(6, 24);
    Cursor cur;
    cur.line = 1;
    const int textWidth = vp.width - gutterWidth(doc.lineCount(), vp.width);
    softwrap::Index idx;
    CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
    gui.setWrapIndex(&idx);
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());

    auto page = [&](int top, int cursorLine) {
        vp.top = top;
        vp.topOffset = 0;
        cur.line = cursorLine;
        cur.col = 0;
        CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
        renderDoc(gui, sink, doc, cur, vp, navChrome());
        CHECK(!gui.lastWasFull());
        checkFastScrollParity(gui, sink, doc, cur, vp, navChrome());
    };
    page(6, 8);   // PageDown: delta visual +6 == H, sin solape
    page(0, 2);   // PageUp: delta visual -6 == H
    page(12, 14); // salto mayor que una página: delta +12 > H
    page(6, 8);   // vuelve con delta -6
}

TEST(gui_diff_softwrap_paginas_clamp_paridad_dto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore(std::vector<std::string>(14, "linea"));
    Viewport vp = makeVp(6, 24);
    vp.top = 4;
    Cursor cur;
    cur.line = 5;
    const int textWidth = vp.width - gutterWidth(doc.lineCount(), vp.width);
    softwrap::Index idx;
    CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
    gui.setWrapIndex(&idx);
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());

    auto clampedPage = [&](int top, int cursorLine) {
        vp.top = top;
        vp.topOffset = 0;
        cur.line = cursorLine;
        cur.col = 0;
        CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
        renderDoc(gui, sink, doc, cur, vp, navChrome());
        CHECK(!gui.lastWasFull());
        CHECK(gui.lastRepainted() < vp.height);
        checkFastScrollParity(gui, sink, doc, cur, vp, navChrome());
    };
    clampedPage(8, 9); // EOF: delta real +4 < H, rotación + entrantes
    clampedPage(4, 5); // retroceso parcial: delta -4 < H
    clampedPage(0, 1); // inicio: delta real -4 < H
}

TEST(gui_diff_softwrap_lineas_largas_topoffset_paridad_dto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore({std::string(40, 'a'), "corta", std::string(40, 'b'),
                 std::string(40, 'c'), std::string(40, 'd'), "fin"});
    Viewport vp = makeVp(6, 24);
    Cursor cur;
    cur.col = 20;
    const int textWidth = vp.width - gutterWidth(doc.lineCount(), vp.width);
    softwrap::Index idx;
    CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
    gui.setWrapIndex(&idx);
    renderDoc(gui, sink, doc, cur, vp, navChrome(), "notas.md");
    CHECK(gui.lastWasFull());

    // Las continuaciones viejas de L0 pierden CurrentLine y las tres de L2
    // lo adquieren en el mismo scroll parcial.
    vp.topOffset = 1;
    cur.line = 2;
    cur.col = 25;
    idx.ensure(doc, textWidth, true, vp.top, vp.height);
    renderDoc(gui, sink, doc, cur, vp, navChrome(), "notas.md");
    CHECK(!gui.lastWasFull());
    CHECK(!gui.lastContentRows()[0].isCurrentLine);
    CHECK(!gui.lastContentRows()[1].isCurrentLine);
    CHECK(gui.lastContentRows()[3].isCurrentLine);
    CHECK(gui.lastContentRows()[4].isCurrentLine);
    CHECK(gui.lastContentRows()[5].isCurrentLine);
    checkFastScrollParity(gui, sink, doc, cur, vp, navChrome(), "notas.md");

    // Cambia la línea lógica top y ambas anclas tienen offset distinto de 0.
    // (0,1) -> (2,1) son cuatro filas visuales: dos reutilizadas y cuatro entrantes.
    vp.top = 2;
    vp.topOffset = 1;
    cur.line = 3;
    cur.col = 20;
    CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
    renderDoc(gui, sink, doc, cur, vp, navChrome(), "notas.md");
    CHECK(!gui.lastWasFull());
    CHECK(gui.lastContentRows()[2].isCurrentLine);
    CHECK(gui.lastContentRows()[3].isCurrentLine);
    CHECK(gui.lastContentRows()[4].isCurrentLine);
    checkFastScrollParity(gui, sink, doc, cur, vp, navChrome(), "notas.md");
}

// Paridad de píxeles con Soft Wrap: movimiento dentro de una línea larga
// (continuaciones visibles) y scroll por cambio de línea lógica top.
// Si el fast path tratara las filas como líneas documentales, 
// el parcial diferiría del frame completo.
TEST(gui_diff_sdl_softwrap_fast_paths_paridad_pixeles_con_full) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    NullTestSink sink;
    Document doc;
    doc.restore(softWrapLines());
    Viewport vp = makeVp(6, 24);
    Cursor cur;
    
    const int textWidth = vp.width - gutterWidth(doc.lineCount(), vp.width);
    softwrap::Index idx;
    CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
    CHECK(idx.enabled());
    
    gui.setWrapIndex(&idx);
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());

    // Movimiento a la continuación de L0.
    cur.col = 20;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    const std::vector<GuiContentRow> movedRows = gui.lastContentRows();
    std::vector<GuiColor> movedPx;
    if (!readSurfaceLocal(gui, movedPx)) SKIP("ReadPixels no disponible");
    
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    CHECK_EQ(gui.lastContentRows().size(), static_cast<size_t>(6));
    CHECK(gui.lastContentRows() == movedRows);  // todas las filas visuales
    
    std::vector<GuiColor> movedFull;
    CHECK(readSurfaceLocal(gui, movedFull));
    CHECK(movedFull == movedPx);

    // Scroll por cambio de línea lógica top: delta visual +3 y camino rápido.
    vp.top = 1;
    instrument::enable(true);
    instrument::resetFrame();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    const auto scrolledMetrics = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK_EQ(scrolledMetrics.buildScreen, 0u);
    CHECK(!gui.lastWasFull());
    const std::vector<GuiContentRow> scrolledRows = gui.lastContentRows();
    std::vector<GuiColor> scrolledPx;
    if (!readSurfaceLocal(gui, scrolledPx)) SKIP("ReadPixels no disponible");
    
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());
    CHECK_EQ(gui.lastContentRows().size(), static_cast<size_t>(6));
    CHECK(gui.lastContentRows() == scrolledRows);  // todas las filas visuales
    
    std::vector<GuiColor> scrolledFull;
    CHECK(readSurfaceLocal(gui, scrolledFull));
    CHECK(scrolledFull == scrolledPx);
#endif
}

TEST(gui_diff_softwrap_indice_desactualizado_declina_y_paridad_dto) {
    GuiRenderer gui;
    NullTestSink sink;
    Document doc;
    doc.restore({std::string(40, 'a'), std::string(40, 'b'), "corta",
                 std::string(40, 'c')});
    Viewport vp = makeVp(6, 24);
    Cursor cur;
    cur.col = 20;
    const int textWidth = vp.width - gutterWidth(doc.lineCount(), vp.width);
    softwrap::Index idx;
    CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
    CHECK_EQ(idx.version(), doc.version());
    gui.setWrapIndex(&idx);
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());

    // Edición que conserva lineCount(), instancia y ancho, pero cambia el
    // reparto de filas visuales de una línea. El índice NO se re-ensure()a:
    // misma geometría/ventana que antes, versión desactualizada.
    doc.restore({std::string(40, 'a'), "bb", "corta", std::string(40, 'c')});
    CHECK_EQ(doc.lineCount(), 4);
    CHECK(idx.version() != doc.version());
    vp.top = 1;
    cur.line = 1;
    cur.col = 0;
    instrument::enable(true);
    instrument::resetFrame();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    const auto afterEdit = instrument::snapshotAndReset();
    instrument::enable(false);
    // Este primer frame tras editar declina por versión de documento y
    // reconstruye con buildFrame() (la caché queda ya en la versión actual,
    // aunque el índice siga atrasado).
    CHECK(afterEdit.buildScreen != 0u);

    // Ahora la caché y doc comparten versión, pero wrapIndex_ no. Sin la
    // precondición de versión del índice, visualDistance() proyectaría el doc
    // nuevo mientras rowAt() leería las filas viejas y tomaría el fast path.
    vp.top = 0;
    cur.line = 0;
    cur.col = 0;
    instrument::enable(true);
    instrument::resetFrame();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    const auto staleIndex = instrument::snapshotAndReset();
    instrument::enable(false);
    CHECK(staleIndex.buildScreen != 0u);

    // El flujo real del Editor vuelve a llamar ensure() (wrapFor) antes del
    // render: el índice queda sincronizado y la paridad se recupera.
    CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
    CHECK_EQ(idx.version(), doc.version());
    gui.invalidateCache();
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());

    // Con el índice al día, el siguiente scroll vuelve a usar el fast path y
    // coincide con el frame completo.
    vp.top = 1;
    cur.line = 1;
    cur.col = 0;
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(!gui.lastWasFull());
    checkFastScrollParity(gui, sink, doc, cur, vp, navChrome());
}

TEST(gui_diff_sdl_softwrap_cursor_post_blit_paridad_pixeles) {
#ifndef HAVE_SDL2
    SKIP("sin SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    NullTestSink sink;
    Document doc;
    doc.restore({std::string(100, 'x')});
    Viewport vp = makeVp(4, 24);
    Cursor cur;
    cur.col = 34; // tercera fila visual con textWidth=17: fila física 2
    const int textWidth = vp.width - gutterWidth(doc.lineCount(), vp.width);
    softwrap::Index idx;
    CHECK(idx.ensure(doc, textWidth, true, vp.top, vp.height));
    gui.setWrapIndex(&idx);
    renderDoc(gui, sink, doc, cur, vp, navChrome());
    CHECK(gui.lastWasFull());

    auto transition = [&](int topOffset, int cursorCol) -> bool {
        vp.topOffset = topOffset;
        cur.col = cursorCol;
        idx.ensure(doc, textWidth, true, vp.top, vp.height);
        instrument::enable(true);
        instrument::resetFrame();
        renderDoc(gui, sink, doc, cur, vp, navChrome());
        const auto metrics = instrument::snapshotAndReset();
        instrument::enable(false);
        CHECK_EQ(metrics.buildScreen, 0u);
        CHECK(!gui.lastWasFull());
        // El cursor cambia de continuación, pero permanece en la fila física 2.
        CHECK(gui.lastCursor().visible);
        CHECK_EQ(gui.lastCursor().cell.row, gui.lastLayout().content.row + 2);
        const std::vector<GuiContentRow> fastRows = gui.lastContentRows();
        std::vector<GuiColor> fastPixels;
        if (!readSurfaceLocal(gui, fastPixels)) return false;

        gui.invalidateCache();
        renderDoc(gui, sink, doc, cur, vp, navChrome());
        CHECK(gui.lastWasFull());
        CHECK(gui.lastContentRows() == fastRows);
        std::vector<GuiColor> fullPixels;
        CHECK(readSurfaceLocal(gui, fullPixels));
        CHECK(fullPixels == fastPixels);
        return true;
    };

    // +1: el cursor viejo se copia a la fila 1; -1: se copia a la fila 3.
    if (!transition(1, 51)) SKIP("ReadPixels no disponible");
    if (!transition(0, 34)) SKIP("ReadPixels no disponible");
#endif
}

// Ruta de error de initForRenderer con --font inexistente: 
// run() no entra al ciclo de eventos, devuelve 1 y libera todo lo adquirido 
// (ventana, renderer y SDL). 
// Nada queda a medio inicializar: la fuente nunca abrió 
// (el GuiRenderer queda desacoplado vía setSdlRenderer(nullptr)) 
// y el guard de TextInput aún no existe en ese punto (se crea después del init).
// Headless con driver dummy; 
// run() es dueño total del ciclo SDL acá:
// no hay ventana del fixture viva durante el run 
// (SDL_Quit destruye las ventanas pendientes, así que compartirla sería doble-free).
TEST(gui_diff_runloop_font_explicita_fallida_retorna_1_y_limpia) {
#ifndef HAVE_SDL2
    SKIP("sin HAVE_SDL2: el loop GUI no existe");
#else
    struct DummyEnv {
        std::string prev;
        bool had = false;
        
        DummyEnv() {
            if (const char* p = std::getenv("SDL_VIDEODRIVER")) {
                prev = p;
                had = true;
            }
            ::setenv("SDL_VIDEODRIVER", "dummy", 1);
        }
        
        ~DummyEnv() {
            if (had) ::setenv("SDL_VIDEODRIVER", prev.c_str(), 1);
            else ::unsetenv("SDL_VIDEODRIVER");
        }
    };
    
    DummyEnv env;
    GuiOptions opts;
    opts.fontPath = "/maestro-test-inexistente/fuente.ttf";
    auto gui = std::make_unique<GuiRenderer>(opts);
    GuiRenderer* raw = gui.get();
    int rc = -1;
    bool fontOk = true;
    
    {
        // El mensaje de error por stderr es el comportamiento esperado del
        // producto en esta ruta (no un fallo del test): 
        // se silencia solo durante el run para no ensuciar la salida de la suite.
        struct SilenciaStderr {
            int guardado = -1;
            
            SilenciaStderr() {
                guardado = ::dup(STDERR_FILENO);
                if (guardado >= 0) {
                    int nulo = ::open("/dev/null", O_WRONLY);
                    if (nulo >= 0) {
                        ::dup2(nulo, STDERR_FILENO);
                        ::close(nulo);
                    }
                }
            }
            
            ~SilenciaStderr() {
                if (guardado >= 0) {
                    ::dup2(guardado, STDERR_FILENO);
                    ::close(guardado);
                }
            }
        };
        
        SilenciaStderr sil;
        Editor ed(std::move(gui));
        GuiRunLoop loop(ed, opts);
        loop.setGuiRenderer(raw);
        rc = loop.run();
        fontOk = raw->hasFont();
    }
    
    CHECK_EQ(rc, 1);
    CHECK(!fontOk);
    
    // SDL queda reusable tras la limpieza del camino de error
    // (Init/Quit y Create/Destroy emparejados: se puede iniciar, crear y destruir de nuevo).
    bool reused = false;
    if (SDL_Init(SDL_INIT_VIDEO) == 0) {
        SDL_Window* w = SDL_CreateWindow("maestro-reuse", 0, 0, 64, 64, SDL_WINDOW_HIDDEN);
        if (w) {
            SDL_Renderer* r = SDL_CreateRenderer(w, -1, SDL_RENDERER_SOFTWARE);
            if (r) {
                SDL_DestroyRenderer(r);
                reused = true;
            }
            SDL_DestroyWindow(w);
        }
        SDL_Quit();
    }
    CHECK(reused);
#endif
}

// Ciclo de vida HiDPI del lado renderer 
// (integración headless con vídeo dummy): 
// recorre arranque -> monitor 2× -> minimizado -> restaurado
// aplicando en cada etapa EXACTAMENTE la talla que el loop calcularía
// (guiScaledFontPixels + guiDrawableOrWindow) 
// y verifica que la fuente cargada coincide con la esperada, con métricas re-medidas del ráster.
// Complementa los tests puros de la fórmula (test_guisdlmapper.cpp):
// esos fijan el contrato matemático; este fija que el renderer lo aplica en cada transicion
// (el run() real no es testeable: bloquearía en el ciclo).
TEST(gui_diff_renderer_ciclo_vida_hidpi_tallas_esperadas) {
#ifndef HAVE_SDL2
    SKIP("sin HAVE_SDL2");
#else
    SdlDummyLocal sdl;
    if (!sdl.ok) SKIP("sin video dummy");
    
    const int base = 16;
    // Arranque 1×: medidas reales del drawable, talla esperada al abrir.
    int winW = 0, winH = 0, outW = 0, outH = 0;
    SDL_GetWindowSize(sdl.win, &winW, &winH);
    SDL_GetRendererOutputSize(sdl.ren, &outW, &outH);
    if (winW <= 0 || winH <= 0 || outW <= 0 || outH <= 0)
        SKIP("medidas dummy inválidas");

    const GuiDrawableSize fb = guiDrawableOrWindow(winW, winH, outW, outH);
    const int initPx = guiScaledFontPixels(base, winH, fb.h);
    GuiRenderer gui;
    gui.initForRenderer(sdl.ren, initPx);
    gui.setDrawableMetrics(sdl.drawableW, sdl.drawableH, gui.contentTopInset());
    if (!gui.hasFont()) SKIP("sin fuente del sistema");
    CHECK_EQ(gui.fontPixels(), initPx);

    const int cw1 = gui.cellW(), ch1 = gui.cellH();
    CHECK(cw1 > 0 && ch1 > 0);
    
    // Monitor 2× (misma ventana lógica, drawable doble)
    // el loop re-escala y el renderer recarga a la talla esperada, con métricas mayores
    // (re-medidas del ráster, no el entero guardado)
    const int px2 = guiScaledFontPixels(base, winH, fb.h * 2);
    CHECK(px2 > initPx);
    
    gui.ensureFontPixels(px2);
    CHECK(gui.hasFont());
    CHECK_EQ(gui.fontPixels(), px2);
    CHECK(gui.cellW() > cw1);
    CHECK(gui.cellH() > ch1);
    
    // Minimizado (medidas en 0)
    // fallback por eje -> identidad -> base.
    const GuiDrawableSize fmin = guiDrawableOrWindow(0, 0, 0, 0);
    gui.ensureFontPixels(guiScaledFontPixels(base, 0, fmin.h));
    CHECK(gui.hasFont());
    CHECK_EQ(gui.fontPixels(), base);
    
    // Restaurado a 1×
    // vuelve a la talla inicial con sus métricas.
    gui.ensureFontPixels(guiScaledFontPixels(base, winH, fb.h));
    CHECK_EQ(gui.fontPixels(), initPx);
    CHECK_EQ(gui.cellW(), cw1);
    CHECK_EQ(gui.cellH(), ch1);
#endif
}
