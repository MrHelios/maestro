#pragma once

#include <chrono>
#include <mutex>

#include "platform/gui/GuiKeymap.h"
#include "platform/gui/GuiOptions.h"
#include "platform/gui/GuiWindowGeometry.h"
#include "platform/gui/IGuiKeymap.h"
#include "platform/WindowSize.h"
#include "rendering/gui/GuiTitleBar.h"

class Editor;

// GuiRunLoop: dueño del loop SDL2 (ventana + fondo + cerrar; fuente SDL_ttf
// con métricas reales para el resize; chrome StatusBar + MessageBar +
// cursor en prompts; contenido del editor y listas modales).
//
// Cursor GUI: Bloque fijo (navegación) / Barra con parpadeo 530ms
// (inserción + prompts) + ancla IME (SDL_SetTextInputRect en la celda del
// cursor lógico). El parpadeo lo resuelve GuiRenderer (fase ON/OFF); el loop
// cumple su contrato de reloj inyectando el tiempo (setBlinkNow) antes de
// cada render y actualiza el rect IME después. En la rama sin eventos el
// loop espera hasta el próximo deadline real (ver computeIdleWaitMs:
// mínimo entre el timeout del Editor y el cambio de fase del blink,
// acotado por kMaxIdleWaitMs) con SDL_WaitEventTimeout, que despierta ante
// el próximo evento de entrada o al vencer la espera. Solo se renderiza
// cuando algo venció (timer del Editor o cambio de fase): los despertares
// de polling sin cambios no solicitan ningún render (ver idleOnTimeout).
// Con eventos pendientes o bloqueos el repintado puede retrasarse: el
// deadline se calcula con precisión de ms, pero la latencia real depende
// de la planificación del SO (SDL no garantiza el instante exacto).
//
// LOTE DE EVENTOS: run() no renderiza por evento. Drena la cola SDL
// aplicando todos los eventos en orden FIFO y pinta UNA vez al final; el
// KEYUP entra en el mismo lote (sin tope que lo deje detrás de un render).
// La actividad de cursor/viewport intermedia se conserva aunque el cursor
// vuelva al origen (AvPág + RePág), para resetear el blink correctamente.
//
// INVARIANTE DE RENDER: cada render recibe el tiempo actualizado del cursor
// (setBlinkNow) antes de pintar; los despertares que no cambian el estado
// visible ni requieren procesar un timer no solicitan otro render.
// INVARIANTE DEL WATCHER: el servicio del watcher tiene periodicidad propia
// (watcherServiceDue): la espera inactiva limita el tiempo hasta el próximo
// polling, y la actividad continua de eventos no puede posponerlo
// indefinidamente (se comprueba también dentro del drenado de eventos).
// kMaxIdleWaitMs es el máximo intervalo de servicio BUSCADO, sujeto a la
// planificación del SO, no una garantía temporal absoluta.
//
// POLÍTICA TEXT INPUT: SDL_StartTextInput() se mantiene activo durante TODO
// el run (también en navegación) para que SDL gestione la composición de
// forma continua; alternarlo por modo la cortaría al cambiar entre
// Navegación/Interacción/prompts. Un guard RAII (SdlTextInputGuard, ver
// .cpp) garantiza SDL_StopTextInput() en todos los caminos de salida.
// POLÍTICA IME INVÁLIDO: si el cursor no es válido se conserva el último
// rect de SDL (no se oculta ni se detiene la entrada, para no matar una
// composición en curso).
//
// ARRANQUE SIN DESTELLO: la ventana se crea HIDDEN (guiWindowFlags) y se
// muestra con SDL_ShowWindow recién tras el primer frame completo, ya con
// renderer/fuente/grilla listos y la caché de texturas caliente. El
// contenido presentado en oculto no se da por conservado: se fuerza un frame
// completo sobre la ventana visible antes de entrar al loop.
//
// Espejo de TtyRunLoop pero sin terminal: abre una ventana SDL2 y bombea
// SDL_PollEvent hacia la fachada neutra del Editor
// (resize/handleEvent/tick/renderFrame). Sin friend: solo usa API pública.
//
// El teclado completo vive en GuiKeymap (SDL_Keysym se adapta
// a vocabulario propio (GuiKey.h, sin SDL) en el límite SDL del .cpp -> InputEvent): flechas, Home/End,
// PgUp/PgDn, Enter (incl. keypad), Backspace/Delete, Escape, Ctrl+K/S/Q/U/
// Y/Z y Ctrl+Shift+S (SaveAs directo a `buffer.guardar.como` sin prefijo,
// vía comando semántico existente, nunca sintetizando teclas TTY).
// SDL_KEYDOWN es comandos/navegación/modificadores; el texto confirmado
// (incl. UTF-8 y AltGr —comportamiento actual según layout, no garantía
// universal—) llega por SDL_TEXTINPUT → InsertChar por celda
// (utf8::splitCells); KEYDOWN nunca lleva texto imprimible (sin doble
// inserción). La composición provisional (SDL_TEXTEDITING) se descarta a
// propósito hasta tener superficie de pintado (nunca se inserta en el
// Document).
// El mouse vive en el mismo límite (GuiSdlMapper.h, único que nombra
// SDL_BUTTON_*/SDL_MOUSEWHEEL_*/SDL_WINDOWEVENT_FOCUS_LOST): puntos de
// evento -> píxeles de drawable (guiScaleCoord, obligatorio con
// ALLOW_HIGHDPI: a escala N los puntos son N× menores) -> CellPos 0-based
// (división por la celda escalada o fallback escalado) -> MousePress/Drag/Release
// (solo botón izquierdo; medio/derecho se ignoran, paridad TTY) y rueda ->
// ScrollUp/Down (discreta con acumulación: preciseY se junta hasta la unidad
// y cada unidad emite un evento; el Editor ya aplica ±3 líneas
// solo-viewport). El Motion solo emite drag con LMask (sin tráfico
// de hover). El resize también usa el drawable (no SDL_GetWindowSize): con
// HiDPI la grilla cols/filas = drawable/celda (guiGridSize en GuiSdlMapper.h,
// pura y testeada: fallback canónico, clamp >=1), que es el espacio donde el
// renderer dibuja (sin logical size/scale) y donde vive la celda TTF.
// CONTRATO VISUAL-ESTABLE (P1): la fuente se escala con el drawable
// (guiScaledFontPixels: 16 -> 32 a 2×) y el fallback por eje (guiScaleSize),
// así la grilla se mantiene (~106×33) en vez de duplicarse con texto diminuto.
// Anti-release-perdido en 3 capas: captura explícita best-effort en el
// press (el up fuera igual llega; el auto-capture ≥2.0.22 no se da por
// sentado; en Wayland el compositor puede denegarla y NO es error fatal:
// ver sdlCaptureMouseBestEffort en el .cpp — la selección queda coherente
// con la última celda válida dentro y el arrastre de fuera simplemente no
// extiende hasta re-entrar, liberarse dentro, FOCUS_LOST u oráculo),
// release sintético en FOCUS_LOST (la captura cae sola y el up puede ir a
// otra ventana) y oráculo SDL_GetGlobalMouseState como respaldo del tick
// (consulta al OS, no el caché del último pump). Al recuperar el foco
// (FOCUS_GAINED) se reinspecciona Git (un commit externo no despierta al
// watcher), se repinta y se recalcula el ancla IME desde la geometría actual
// del cursor (el rect guardado pudo quedar obsoleto en el medio; sin cursor
// válido aún rige el último conocido). El idle (tick+render al
// vencer el deadline del Editor) ya avanza el autoscroll sin mover el mouse.
class GuiRenderer;

class GuiRunLoop {
public:
    // Rectángulo del track del scrollbar en PUNTOS DE VENTANA (no drawable).
    // Inmutable: se publica atómicamente desde el hilo del loop y se lee
    // desde el hilo del callback SDL (guiTitleBarHitTest).
    struct ScrollbarHitRect {
        int x = 0, y = 0, w = 0, h = 0;
        bool valid() const { return w > 0 && h > 0; }
    };
    // Predicado puro: punto dentro del track del scrollbar (puntos de ventana).
    // Semiabierto [x, x+w) × [y, y+h). Inválido si track.w <= 0 || track.h <= 0.
    static inline bool pointInScrollbarTrack(const ScrollbarHitRect& r, int x, int y) {
        if (!r.valid()) return false;
        return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
    }
    class ScrollbarHitSnapshot {
    public:
        void set(const ScrollbarHitRect& r) {
            std::lock_guard<std::mutex> g(m_);
            r_ = r;
        }
        void clear() { set({}); }
        ScrollbarHitRect get() const {
            std::lock_guard<std::mutex> g(m_);
            return r_;
        }
    private:
        mutable std::mutex m_;
        ScrollbarHitRect r_{};
    };

    struct TitleBarHitState {
        int winW = 0;
        int winH = 0;
        int titleH = 0;
        // Una ventana maximizada no ofrece resize ni arrastre desde la barra:
        // el callback devuelve NORMAL para esas zonas (botones/scrollbar
        // siguen activos). Se actualiza al maximizar/restaurar.
        bool maximized = false;
        GuiTitleBar* titleBar = nullptr;
        ScrollbarHitSnapshot scrollbar;
    };
    GuiRunLoop(Editor& editor, const GuiOptions& opts = GuiOptions{});
    void setGuiRenderer(GuiRenderer* r) { gui_ = r; }
    // Getters para tests: acceso a handles SDL vivos durante run().
    void* sdlWinForTesting() const { return sdlWin_; }
    // Última posición de ventana (puntos de pantalla) medida por
    // currentSize() / actualizada por SDL_WINDOWEVENT_MOVED. Origen de los
    // gestos manuales (resize de borde / arrastre de barra).
    int lastWinXForTesting() const { return lastWinX_; }
    int lastWinYForTesting() const { return lastWinY_; }
    // Rectángulo base del gesto de resize manual en curso (origen + tamaño).
    int manualResizeWinXForTesting() const { return manualResizeWinX_; }
    int manualResizeWinYForTesting() const { return manualResizeWinY_; }
    // Acumulado de deltas del gesto de resize manual en curso.
    int manualResizeDragDXForTesting() const { return manualResizeDragDX_; }
    int manualResizeDragDYForTesting() const { return manualResizeDragDY_; }
    // Solo tests: armar un gesto de resize manual desde el borde dado, usando
    // lastWinX_/lastWinY_ como origen (refresheados por
    // SDL_WINDOWEVENT_MOVED). Permite verificar que el gesto arranca desde la
    // posición actual sin salto y que los deltas relativos se acumulan por
    // evento (ev.motion.xrel / ev.motion.yrel).
    void startManualResizeForTesting(GuiWindowEdge edge) {
        manualResizeEdge_ = edge;
        manualTitleDrag_ = false;
        manualResizeWinX_ = lastWinX_;
        manualResizeWinY_ = lastWinY_;
        manualResizeWinW_ = lastWinW_;
        manualResizeWinH_ = lastWinH_;
        manualResizeDragDX_ = 0;
        manualResizeDragDY_ = 0;
    }
    // Tabla tecla -> Evento que el SDL_KEYDOWN consulta (remapeable en
    // tiempo de ejecución). Única vía pública: la interfaz GUI; el tipo
    // concreto GuiKeymap es detalle privado, nunca se expone.
    IGuiKeymap& keymapIface() { return keymap_; }
    const IGuiKeymap& keymapIface() const { return keymap_; }
    // Devuelve código de salida (0 ok, 1 sin SDL2).
    int run();

    // Camino de render idle (tick+render con tiempo de blink inyectado)
    // extraído para tests. run() lo usa vía idleOnTimeout SOLO cuando venció
    // un deadline real; los wakes de polling sin cambios no lo llaman.
    // tick(now) expira mensajes con timeout y avanza el autoscroll;
    // renderFrame repinta. Sin bombeo externo a propósito: run() sirve al
    // watcher por periodicidad propia (serviceWatcherIfDue), así el camino
    // idle no lo repite. Quien lo llame directo (tests) bombea antes vía
    // editor_.pollExternalEvents(), igual que run(). Sin SDL: solo toca
    // Editor + GuiRenderer.
    void idleStep(std::chrono::steady_clock::time_point now);
    // Sincroniza el ScrollInfo del renderer con el estado actual del Editor
    // (fuente de verità del scroll). Útil en tests que llaman renderFrame()
    // directo sin pasar por idleStep() del loop.
    void syncScrollbarInfo();
    // Cota superior de la espera idle (ms): máximo intervalo de servicio
    // BUSCADO para el polling del watcher (único consumidor real de la
    // cota: SDL no multiplexa el fd de inotify con los eventos de ventana
    // y sin cota un cambio externo en disco no despertaría al loop). No es
    // cadencia de animación ni garantía temporal absoluta. El clipboard GUI
    // es síncrono y no justifica cota alguna.
    static constexpr int kMaxIdleWaitMs = 30;
    // Tope de tiempo (ms) sin renderizar dentro de un lote de eventos SDL.
    // Si el drenado sigue con eventos pendientes y ya hay un render pedido,
    // se corta el lote y se pinta: bajo entrada continua la cola puede no
    // vaciarse nunca y sin este tope la presentación (y el blink) quedaría
    // postergada indefinidamente. Los eventos restantes se procesan en el
    // lote siguiente, en el mismo orden FIFO (nada se descarta).
    static constexpr int kMaxBatchMs = 30;
    // Solo tests: fija el tope de lote (0 = restaura el default kMaxBatchMs).
    // Permite secuencias deterministas con lotes artificialmente cortos sin
    // depender del costo por evento de cada máquina. No usar en producción.
    static void setMaxBatchMsForTests(int ms);
    static int maxBatchMsForTests() { return maxBatchMsOverride_; }
    // Espera idle hasta el próximo deadline real (ms para SDL_WaitEventTimeout):
    // mínimo entre el timeout del Editor (mensaje/autoscroll; -1 = ausente)
    // y el cambio de fase del blink (ausente = sin animación pendiente),
    // acotado por kMaxIdleWaitMs. Puro y sin SDL. Los deadlines ausentes no
    // intervienen en el mínimo (un -1 nunca tapa un deadline real).
    // PRECONDICIÓN: los deadlines vencidos (== 0) se despachan sin esperar
    // (ver idleOnTimeout); con esta precondición el resultado es > 0 en la
    // práctica (el blink nunca devuelve 0: el borde da 1).
    int computeIdleWaitMs(std::chrono::steady_clock::time_point now) const;
    // Delay del idle derivado del Editor (compatibilidad: delega en
    // computeIdleWaitMs). Los tests nuevos usan computeIdleWaitMs.
    int idleDelayMs(std::chrono::steady_clock::time_point now) const;
    // ¿Toca servir al watcher? Periodicidad propia del polling externo:
    // true si pasaron >= kMaxIdleWaitMs desde el último servicio (o si
    // nunca se sirvió). Pura y testeable; run() la comprueba al tope de
    // cada vuelta Y dentro del drenado de eventos.
    static bool watcherServiceDue(
        std::chrono::steady_clock::time_point lastService,
        std::chrono::steady_clock::time_point now) {
        return (now - lastService) >=
               std::chrono::milliseconds(kMaxIdleWaitMs);
    }
    // Maneja un wake por timeout de la espera idle, sin SDL (testeable):
    // sirve al watcher si toca, y ejecuta tick/render SOLO si venció un
    // deadline real (timer del Editor -> tick+render; cambio de fase del
    // blink -> render sin tick). La fase se registra DESPUÉS del render
    // (el render puede resetear el ancla) y la rama del blink se omite sin
    // animación pendiente. Un wake de polling sin cambios no renderiza ni
    // presenta nada. Devuelve true si renderizó. No toca el
    // rect IME (run() lo actualiza tras un render, igual que en idleStep).
    bool idleOnTimeout(std::chrono::steady_clock::time_point now);

private:
    // Fase 2: actualización COMPLETA de la geometría del ciclo. Aplica en un
    // solo punto la medición fresca (grilla/editor + métricas de drawable +
    // inset de contenido) a los consumidores: Editor (grilla/viewport) y
    // GuiRenderer (viewport + chrome). No depende de efectos secundarios
    // previos: quien llame le pasa TODAS las métricas ya medidas.
    void applyWindowSize(const platform::WindowSize& size, int contentTopInsetPx);

    // Override de tests para kMaxBatchMs (0 = default). Ver
    // setMaxBatchMsForTests. Estático: el loop es único por proceso.
    static int maxBatchMsOverride_;
    static int batchCapMs() {
        return maxBatchMsOverride_ > 0 ? maxBatchMsOverride_ : kMaxBatchMs;
    }
    Editor& editor_;
    GuiOptions options_;
    GuiRenderer* gui_ = nullptr;
    // Significado de cada tecla. Se consulta en cada SDL_KEYDOWN;
    // remapeable en tiempo de ejecución vía keymapIface().
    GuiKeymap keymap_;
    // Fase del blink tras el último render (para detectar el cambio de fase
    // en idleOnTimeout sin render especulativo). Init ON: sin ninguna
    // inyección la fase es ON por contrato del renderer. Se actualiza en
    // cada camino con render (idleStep y renderWithBlink en run()).
    bool lastBlinkPhaseOn_ = true;
    // Último servicio del watcher (pollExternalEvents). Reloj de la
    // periodicidad propia: epoch = "nunca servido" = debido de inmediato.
    std::chrono::steady_clock::time_point lastWatcherService_{};
    // Sirve al watcher si vence su periodicidad (actualiza el reloj).
    // Sin SDL: solo Editor + reloj.
    void serviceWatcherIfDue(std::chrono::steady_clock::time_point now);
    // Handles SDL vivos durante run() (opacos para no meter SDL en el
    // header). Se fijan tras crear ventana y se limpian en el teardown;
    // fuera de run() son nullptr. El loop NO los consulta para medir:
    // currentSize() es la única medición por frame. sdlWin_ es el indicador
    // del contexto SDL activo (lo consulta updateImeRect); el renderer se
    // maneja via GuiRenderer::setSdlRenderer.
    void* sdlWin_ = nullptr;
    // Última medición hecha por currentSize(): la reusan updateImeRect (rect
    // IME del drawable a puntos de ventana), el hit-test del scrollbar en
    // renderWithBlink y los hit-tests de la barra de título (botones y
    // bordes) sin volver a preguntarle a SDL (una sola consulta al drawable
    // por frame). 0 = aún sin medir; guiImeRectToWindow trata medidas
    // inválidas como identidad.
    int lastWinW_ = 0;
    int lastWinH_ = 0;
    int lastDrawableW_ = 0;
    int lastDrawableH_ = 0;
    // Posicion de la ventana (puntos de pantalla) en la ultima medicion de
    // currentSize(); junto a lastWinW_/lastWinH_ completa el rectangulo base
    // (x,y,w,h) de los gestos manuales (arrastre de barra / resize) sin
    // consultar SDL fuera de currentSize().
    int lastWinX_ = 0;
    int lastWinY_ = 0;
    // Phase 2: barra de título propia (ventana SDL_WINDOW_BORDERLESS). El
    // alto se reserva en la grilla; los clicks de sus botones no llegan al
    // Editor. `titleBarHeightPoints_` es la misma medida en puntos de
    // ventana (hit-test y eventos), `titleBarHeightPx_` en drawable (IME).
    GuiTitleBar titleBar_;
    int titleBarHeightPx_ = 0;
    int titleBarHeightPoints_ = 0;
    GuiTitleBarButton activeTitleButton_ = GuiTitleBarButton::None;
    // Arrastre y redimensionado manuales de respaldo cuando
    // SDL_SetWindowHitTest no está disponible (p. ej. ciertos drivers). Con
    // hit-test nativo el WM se encarga y estos quedan en None/false.
    bool hitTestEnabled_ = false;
    bool manualTitleDrag_ = false;
    int manualDragWinX_ = 0;
    int manualDragWinY_ = 0;
    GuiWindowEdge manualResizeEdge_ = GuiWindowEdge::None;
    int manualResizeWinX_ = 0;
    int manualResizeWinY_ = 0;
    int manualResizeWinW_ = 0;
    int manualResizeWinH_ = 0;
    // Acumulado de deltas del puntero desde el inicio del gesto de resize
    // manual; se aplica sobre el rect inicial del gesto (startManualResize)
    // y se actualiza con ev.motion.xrel / ev.motion.yrel del SDL_MOUSEMOTION
    // en curso (que ya son el delta exacto de ese evento, sin acumulacion
    // global pendiente de SDL_GetRelativeMouseState).
    int manualResizeDragDX_ = 0;
    int manualResizeDragDY_ = 0;

    TitleBarHitState hitState_;

    // Cursor de redimensionado en hover (sin click) - cache de cursors SDL
    // Usamos void* para no incluir SDL en el header (opaco)
    void* cursorSizeWE_ = nullptr;
    void* cursorSizeNS_ = nullptr;
    void* cursorSizeNWSE_ = nullptr;
    void* cursorSizeNESW_ = nullptr;
    void* cursorArrow_ = nullptr;
    bool cursorArrowOwned_ = false;  // true si cursorArrow_ fue creado por nosotros (SDL_CreateSystemCursor)
    void* currentCursor_ = nullptr;
    bool resizeCursorsInitialized_ = false;

    // Inicializa cursors de sistema SDL (lazy init en primer uso)
    void initResizeCursors();
    // Libera cursors SDL
    void freeResizeCursors();
    // Aplica cursor si cambió (evita llamadas redundantes a SDL_SetCursor)
    void setCursorIfChanged(void* cursor);
    // Mapea ResizeCursorType (de GuiWindowGeometry) -> cursor SDL de sistema (con fallback)
    void* cursorForType(ResizeCursorType type) const;

    // Posiciona la ventana candidata del IME en la celda del cursor lógico
    // (no-op sin SDL2). Si no hay cursor válido conserva el último rect de
    // SDL a propósito (ver política en el comentario de clase): la
    // candidata queda anclada a la última celda válida. Se llama después
    // de cada render y NO consulta SDL: convierte con la última medición
    // guardada por currentSize() (una sola lectura del drawable por frame).
    void updateImeRect() const;

    // Scrollbar state
    bool scrollbarDragging_ = false;
    int scrollbarGrabOffsetPx_ = 0;

};
