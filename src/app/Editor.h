#pragma once

#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

#include "layout/BracketMatcher.h"
#include "layout/SoftWrap.h"
#include "document/Buffer.h"
#include "document/BufferManager.h"
#include "syntax/SyntaxSpan.h"
#include "platform/clipboard/SystemClipboard.h"
#include "filesystem/FileWatcher.h"
#include "app/CommandMap.h"
#include "app/EditorState.h"
#include "app/FileBrowser.h"
#include "app/Message.h"
#include "rendering/Renderer.h"
#include "rendering/ScreenRenderer.h"
#include "platform/InputEvent.h"
#include "platform/WindowSize.h"

// Editor es el "engine": maneja una coleccion de buffers (v0.6.3), un
// buffer activo, el modo, los mensajes y el portapapeles global. Todo lo
// que le pertenece a un documento (Document, Cursor, Viewport, seleccion,
// undo/redo, filename, modified) vive en el Buffer. Traduce eventos
// semanticos en mutaciones sobre el buffer activo. No conoce bytes ni
// secuencias crudas de teclado (las decodifica el backend de plataforma)
// ni el backend de escritura (solo ve la interfaz Sink). El dibujado se
// delega en el Renderer propio, alimentado por el Sink inyectado.
// Editor desacoplado del loop de plataforma — no incluye terminal
// ni tablas de teclas, no construye el clipboard del sistema ni el watcher
// (eso lo hacen las factories). El tamaño de ventana es estado propio
// (currentRows_/Cols_) actualizado por resize(). El loop de
// plataforma vive fuera y solo usa la fachada pública neutra:
//
//   CICLO REAL (por giro del loop; el timeout lo sugiere nextTimeoutMs):
//     0. processClipboardEvents()  // Pre-wait solo-clipboard (heartbeat
//                                  // INCR, sin estado visible)
//     - .ppoll sobre stdin/clipboard/watcher (readiness real)
//     - Rama timeout:   tick(now) + renderFrame()
//     - Rama readiness: pollExternalEvents() (+ clearExpiredMessages)
//     - Rama entrada:   handleEvent(event) + clearExpiredMessages +
//                       renderFrame()
//
// tick() completo vive SOLO en la rama timeout, a propósito: el
// autoscroll temporal de selección avanza únicamente ahí. En la rama
// de eventos se usa clearExpiredMessages() para no dar un paso extra
// tras cada tecla ni consultar al oráculo del mouse sin necesidad.
// "poll -> handle -> tick -> render" es el modelo mental, no el código.
//
// nextTimeoutMs(now) devuelve el timeout sugerido para wait (-1 = indefinido).
// Acceso a fd (clipboardFd/watcherFd): son TTY-only, deuda documentada en
// architecture.md §2; la fachada neutra NO los expone. El loop TTY los usa
// para armar su ppoll (level-triggered, sin auto-disparo); el futuro loop
// GUI usará callbacks/polling, no estos fd.
class Editor {
public:
    // El renderer se inyecta (puerto neutro ScreenRenderer): el Editor nunca
    // nombra ni construye ningún backend. Los defaults traen un
    // NullScreenRenderer neutro (no pinta nada): sirven para tests de lógica
    // y para builds sin backend. Producción construye en un paso con el
    // ctor explícito de renderer (backend real + clipboard/watcher reales
    // de las factories); los tests que afirman bytes de pantalla inyectan
    // el backend real (ctor de renderer o setRenderer tardío, ver
    // tests/interaction/test_support.h).
    //
    // Cadena de delegación:
    //   Editor() -> (clipboard, watcher) con makeSystemClipboard() +
    //     makeFileWatcher() y renderer Null (solo tests de lógica).
    //   Editor(renderer) -> total con makeSystemClipboard() +
    //     makeFileWatcher() (producción, main.cpp).
    //   Editor(clipboard) / Editor(clipboard, watcher) -> total con
    //     NullScreenRenderer explícito (tests con FakeClipboard/Inotify).
    // El ctor total exige los tres no-nulos (assert, sin fallback
    // silencioso a Null): pasar nullptr es error de programación.
    // El único Null intencional lo crea el ctor (clipboard, watcher).
    Editor();
    explicit Editor(std::unique_ptr<ScreenRenderer> renderer);
    explicit Editor(std::unique_ptr<SystemClipboard> clipboard);
    Editor(std::unique_ptr<SystemClipboard> clipboard, std::unique_ptr<FileWatcher> watcher);
    Editor(std::unique_ptr<ScreenRenderer> renderer,
           std::unique_ptr<SystemClipboard> clipboard,
           std::unique_ptr<FileWatcher> watcher);
    // nullptr suelto es ambiguo entre los dos ctors de un arg (renderer vs
    // clipboard): se prohíbe explícito para que falle con mensaje claro en
    // vez de resolución ambigua. Pasar null al total también es error
    // (assert en el .cpp, sin degradación silenciosa a Null).
    Editor(std::nullptr_t) = delete;
    ~Editor();

    struct ScrollInfo {
        int top = 0;
        int visible = 0;
        int total = 0;

        bool enabled() const {
            return visible > 0 && total > visible;
        }
    };

    ScrollInfo scrollInfo();
    // ScrollInfo del MODO ACTUAL: para content es el del buffer activo
    // (viewport/documento); para modos lista (BufferSelector / FileBrowser /
    // SaveAsFileBrowser) es el scroll del modo lista (bufferSelectorScroll_
    // o scroll_), desacoplado del indice seleccionado, con la misma regla
    // de oro (visible > 0 && total > visible => overflow).
    // GuiRunLoop::syncScrollbarInfo lo usa para alimentar el renderer sin
    // pisar la fuente del scroll segun el state vigente.
    ScrollInfo scrollInfoForCurrentState();
    void setViewportTop(int top);

    // v0.6.2: true si `path` existe y es una carpeta (absoluta o relativa).
    // Las carpetas no se pueden abrir todavia: solo archivos. Delega en
    // FileBrowser (que es quien sabe de paths).
    static bool isDirectory(const std::string& path);

    // Abre (o crea) el archivo indicado en el buffer ACTIVO. Acepta rutas
    // relativas o absolutas (p.ej. /home/usuario/Docs/README.md). Si
    // `path` es una carpeta, no abre nada, no cambia el estado y devuelve
    // false.
    bool loadIntoActiveBuffer(const std::string& path);

    // Fachada pública para loops externos (TTY o futuro GUI).
    // El Editor no posee ningún loop: el dueño (composition root / loop
    // de plataforma) inyecta eventos y pide renders/ticks.
    // resize() aplica un tamaño nuevo (payload autónomo, válido para
    // TTY y GUI). Payload inválido (filas/cols <= 0) se ignora.
    // Solo sincroniza viewports + clamp de cursor; el diff detecta el
    // cambio de geometría solo en el próximo render (sin invalidate).
    void resize(const platform::WindowSize& size);
    // Sobrecarga de compatibilidad (TTY-only): usa rows/cols, cell/pixel = 0.
    void resize(int rows, int cols);
    // Entrada semántica ya decodificada (InputEvent -> handling -> CommandMap).
    // Resize delega en resize(); el resto se despacha por modo.
    void handleEvent(const InputEvent& event);
    // Dibuja el frame actual según state_. Se comparte entre el flujo
    // normal del ciclo y el despertar por timeout.
    void renderFrame();
    // Invalidación total de pantalla: el próximo renderFrame emite el
    // frame completo en vez del diff. La usa el loop TTY al volver de
    // SIGCONT (la pantalla física se perdió aunque la geometría no haya
    // cambiado: re-entrada a alt screen sobre buffer limpio). No es parte
    // del ciclo canónico: el engine nunca se autoinvalida (el diff
    // detecta cambios de contenido/geometría solo).
    void invalidateScreen();
    // Paso periódico agrupado (SOLO camino de timeout del loop):
    // expiración de mensajes de acción + autoscroll temporal de selección
    // por mouse. `now` inyectable.
    void tick(std::chrono::steady_clock::time_point now);
    bool isRunning() const { return running_; }
    // Petición de suspensión (Ctrl+Z en TTY): handleEvent la marca ante
    // InputEventType::Suspend en cualquier modo (incluidos los modales) y
    // el loop de plataforma la consume auto-enviándose SIGTSTP (los
    // handlers ya restauran/recomponen la terminal). Neutra: sin señales
    // ni fds acá; la GUI simplemente nunca produce Suspend. Consumo
    // destructivo: cada petición se atiende una sola vez.
    bool consumeSuspendRequest();
    // Intento de cierre (botón GUI o comando): force=false bloquea si hay
    // buffers modificados (aviso en status) y devuelve false; force=true
    // sale siempre. Devuelve true si el loop debe terminar. Fuente única
    // del chequeo de modificados (los comandos app.salir* delegan acá).
    bool requestQuit(bool force);
    // Bombeo agrupado de fuentes externas (clipboard + watcher):
    // idempotente, no-op si no hay nada. El loop lo llama cuando hay
    // readiness; no necesita saber qué fuente está lista. La recarga
    // concreta (handleFileChange) es detalle privado invocado desde acá.
    void pollExternalEvents();
    // Timeout sugerido para el wait del loop (-1 = indefinido).
    // Agrupa: clipboard pendiente (20ms), expiración de mensaje de
    // acción y paso de autoscroll. `now` inyectable para tests
    // deterministas. No expone statusMessage_ ni timers.
    int nextTimeoutMs(std::chrono::steady_clock::time_point now) const;

    // Bombeo solo-clipboard (sin watcher): para el pre-wait del loop TTY.
    // El clipboard tiene heartbeat INCR que necesita bombeo periódico aunque
    // no haya readiness. No muta estado visible. El loop GUI no lo necesita.
    void processClipboardEvents();
    // Expiración de mensajes sola, sin autoscroll ni consulta al oráculo:
    // para el camino de eventos y wakeups externos, donde el autoscroll
    // solo avanza en el timeout. Evita un paso extra tras cada evento y
    // movimientos sin render posterior. `now` inyectable para tests.
    void clearExpiredMessages(std::chrono::steady_clock::time_point now);

    // Acceso TTY-only para armar el ppoll (deuda documentada en
    // architecture.md §2): el futuro loop GUI usará callbacks/polling,
    // no estos fd. No son parte de la fachada neutra.
    int clipboardFd() const;
    int watcherFd() const;

    // --- Consultas sobre la seleccion ---
    // true solo si hay un rango NO vacio seleccionado (anchor != position).
    // No confundir con state_ == State::Seleccion (modo activo), que puede ser
    // true aunque no haya texto marcado todavia. "Seleccion activa" (modo)
    // y "texto seleccionado" (rango) son cosas distintas.
    bool hasSelection() const;
    // Seleccion actual, si la hay (normalizada: start antes que end).
    std::optional<Normalized> selection() const;

    static constexpr size_t MAX_UNDO = Buffer::MAX_UNDO;

    // Duracion maxima de los mensajes de ACCION (feedback de una accion
    // realizada: "Copiado.", "Seleccion cancelada.", ...). Los mensajes
    // persistentes (ayuda de modo, prompts de comando, informacion de
    // estado) NO expiran: solo los de accion llevan timeout.
    static constexpr auto kActionMessageTimeout = std::chrono::seconds(5);

    // Método público para testing: permite inyectar eventos directamente
    // Solo debe usarse en tests, no en el flujo normal de la aplicación
    void processEventForTesting(const InputEvent& event) {
        handleEvent(event);
    }

    // Puerta GUI (regla InputEvent/CommandMap): ejecuta un comando nombrado
    // SIN sintetizar eventos de teclado ni pasar por el prefijo. Es el único
    // punto de entrada para botones/acciones GUI; handleEvent queda para la
    // entrada decodificada (InputEvent -> handling -> CommandMap).
    // Nombre desconocido -> no-op robusto (igual que CommandMap::execute).
    void executeCommand(const std::string& name);
    bool hasCommand(const std::string& name) const;

    // Snapshot neutro del estado visible que puede mover el cursor. Lo usa
    // el loop GUI para detectar actividad DENTRO de un lote de eventos,
    // incluso si el cursor vuelve a su posición original antes del render
    // (p. ej. AvPág + RePág): el renderer necesita resetear el ancla de
    // blink en ese caso. Incluye la identidad del buffer activo para que un
    // cambio de buffer cuente como actividad aunque coincidan coordenadas y
    // estado. No expone el Buffer ni depende de la GUI.
    struct CursorViewSnapshot {
        // Identidad estable del buffer activo (Buffer::id, unico por sesion):
        // un cambio de buffer mueve el cursor aunque las coordenadas y el
        // estado coincidan (p. ej. otro buffer recien abierto en 0,0).
        int bufferId = 0;
        int cursorLine = 0;
        int cursorCol = 0;
        int viewportTop = 0;
        State state = State::Navegacion;
        bool operator==(const CursorViewSnapshot& o) const {
            return bufferId == o.bufferId && cursorLine == o.cursorLine &&
                   cursorCol == o.cursorCol && viewportTop == o.viewportTop &&
                   state == o.state;
        }
        bool operator!=(const CursorViewSnapshot& o) const {
            return !(*this == o);
        }
    };
    CursorViewSnapshot cursorViewSnapshot() const;

    // Getters para testing
    State getStateForTesting() const { return state_; }
    std::string getGoToLineQueryForTesting() const { return goToLineQuery_; }
    std::string getRenameQueryForTesting() const { return renameQuery_; }
    Buffer& getActiveBufferForTesting() { return active(); }

    // Consulta del estado del botón físico del mouse: responde si el botón
    // principal sigue presionado. Existe porque soltar FUERA de la ventana
    // no entrega evento (el release se pierde) y el tick no tiene forma de
    // notarlo solo con eventos. Por defecto siempre dice "presionado"
    // (tests y entornos sin X11); la app real instala el sondeo específico
    // de plataforma en main. El tick lo consulta y desarma como un release.
    void setMouseButtonPressedQuery(std::function<bool()> query) {
        mouseButtonPressedQuery_ = std::move(query);
    }

    // Sink de escritura para renderFrame. El Editor SOLO conoce la
    // interfaz pura (Sink*): nunca construye ni incluye ningún backend.
    // Lo inyecta el dueño en el composition root (backend real en
    // producción; sink de captura/nulo en tests). Precondición: setSink
    // antes del primer renderFrame (assert en sink()).
    void setSink(Sink& s) { sink_ = &s; }
    void clearSink() { sink_ = nullptr; }
    Sink& sink() {
        assert(sink_ != nullptr && "Editor::setSink() antes del primer render");
        return *sink_;
    }

    // Acceso al índice de soft-wrap para el buffer activo
    softwrap::Index& wrapIndex() { return wrapIndex_; }
    const softwrap::Index& wrapIndex() const { return wrapIndex_; }

    // Inyección tardía del backend de presentación (tests que afirman
    // bytes; main.cpp ya construye con el renderer en un paso).
    // Precondición: r no-nulo (assert). Nulo en release = no-op (se
    // conserva el anterior) para no dejar renderer_ colgado.
    void setRenderer(std::unique_ptr<ScreenRenderer> r) {
        assert(r != nullptr && "Editor::setRenderer() con nullptr");
        if (r) renderer_ = std::move(r);
    }

private:
    // ---- Mensajes al usuario (paso 8) ----
    // Un unico valor `statusMessage_` (ui::Message) lleva el texto, el tipo
    // y el vencimiento del mensaje vigente. `setStatusMessage` muestra un
    // mensaje PERSISTENTE (ayuda de modo, prompts de comando, informacion
    // de estado): se queda hasta que otra cosa lo reemplace y cancela
    // cualquier timeout vigente. `setActionMessage` muestra un mensaje de
    // ACCION (feedback de una accion ya realizada) con timeout de
    // kActionMessageTimeout: se limpia solo pasado ese tiempo, para no
    // quedar pegado en pantalla.
    void setStatusMessage(const std::string& msg, MessageKind kind = MessageKind::Info,
                           std::optional<int> cursor = std::nullopt,
                           std::optional<int> boldPrefix = std::nullopt);
    void setActionMessage(const std::string& msg, MessageKind kind = MessageKind::Info);
    // En el ciclo principal, si hay un mensaje de accion expirado se limpia
    // (statusMessage_ pasa a vacio). Nunca toca los persistentes.
    // `now` inyectable para tests deterministas.
    void clearExpiredActionMessage(std::chrono::steady_clock::time_point now);

    // ---- Coleccion de buffers (v0.6.3) ----
    // La lista de buffers, el indice activo y el contador de nombres
    // viven en `buffers` (BufferManager). El estado por documento vive
    // dentro de cada Buffer; el Editor SOLO delega.
    BufferManager buffers;

    Buffer& active();
    const Buffer& active() const;

    // v0.6.3: Ctrl+K n -> crea un buffer nuevo SIN NOMBRE y lo activa
    // inmediatamente. El buffer nuevo arranca en Navegacion, vacio.
    void createBuffer();
    // Dimensiones del viewport de un buffer, tomadas del tamaño actual
    // (currentRows_/Cols_, actualizado por resize()). Un buffer recién
    // creado arranca con el default del struct Viewport y este helper le
    // da sus dimensiones reales.
    void syncViewportSize(Buffer& b);
    // v0.6.3: Ctrl+K w -> cierra el buffer activo.
    //   - modificado: NO cierra; muestra aviso (hay que guardar o restaurar).
    //   - ultimo buffer: no se elimina; se convierte en vacio sin nombre.
    //   - varios buffers: se elimina y se pasa al selector de buffers.
    // Con `force` (Ctrl+K Ctrl+W) se descartan los cambios sin guardar:
    // el buffer modificado se cierra igual, manteniendo el comportamiento
    // del ultimo buffer (se reinicia, nunca desaparece).
    void closeActiveBuffer(bool force = false);
    // v0.6.3: activa el buffer en el indice FISICO `idx` y reconcilia el
    // modo con el estado de su seleccion (Seleccion si tiene rango no
    // vacio, si no Navegacion). Uso interno/tests.
    void activateBuffer(int idx);
    // v0.6.3: activa el buffer en la posicion MRU `pos` y reconcilia el
    // modo. Es el camino de la UI (selector).
    void activateBufferAtMruPosition(int pos);
    // Cambia al buffer anterior (posicion 1 de la MRU) para Ctrl+K b.
    void switchToPreviousBuffer();

private:
    // Nombres visibles de todos los buffers, para el selector. Los buffers
    // modificados se marcan con " *" al final.
    std::vector<std::string> bufferNames() const;

    // Maneja los eventos mientras state_ == State::BufferSelector.
    void handleBufferSelectorEvent(const InputEvent& event);

    // Click izquierdo en los modos lista (BufferSelector / FileBrowser /
    // SaveAsFileBrowser). La fila de la celda (0-based, el contenido arranca
    // en la fila 0) se mapea a un indice con el scroll del modo:
    //   - click sobre OTRA entrada: mueve el cursor de la lista (no activa);
    //   - click sobre la entrada YA seleccionada: la activa.
    // BufferSelector: activa ese buffer (equivale a Enter).
    // FileBrowser: ".." sube, carpeta entra, archivo lo abre (igual que Enter).
    // SaveAsFileBrowser: ".." sube y carpeta entra; un archivo NO se abre
    // (misma restriccion que enterDirectoryOnly/Enter).
    // Un click fuera de una entrada real (chrome o relleno) es no-op.
    void handleBufferSelectorClick(CellPos cell);
    void handleFileBrowserClick(CellPos cell, bool directoryOnly);
    // Indice de la entrada bajo `cell` en el listado visible, o -1 si la
    // celda no cae sobre una entrada real (chrome, relleno, fuera de rango).
    int listIndexAtCell(CellPos cell, int scroll, int count) const;

    // ---- Explorador de archivos (v0.6.4) ----
    // Ctrl+K o -> startFileBrowser(). El estado y la navegacion viven en
    // fileBrowser (FileBrowser); el Editor decide las consecuencias
    // (abrir archivo, entrar a carpeta, cancelar) sobre state_/statusMessage_.
    void startFileBrowser();
    void handleFileBrowserEvent(const InputEvent& event);
    void fileBrowserEnterSelected();
    // Variante para "Guardar como": solo entra a carpetas, nunca abre
    // archivos (Enter sobre un archivo es no-op).
    void fileBrowserEnterDirectoryOnly();
    // Abre `path` (absoluta) en un buffer NUEVO, o activa el existente
    // si ya hay uno con esa ruta. Sale del explorador a Navegacion.
    void openFileInBuffer(const std::string& path);

    // Backend de presentación por puntero (puerto neutro): los detalles de
    // cada backend viven en su TU. El tema se cambia solo vía
    // renderer_->toggleTheme(); el cache diferencial se invalida en las
    // transiciones hacia/desde el modal (ver wasModal_).
    std::unique_ptr<ScreenRenderer> renderer_;
    // Frontera modal del último renderFrame: true si se pintó modal. Sirve
    // para invalidar el diff solo en la transición (entrada y salida),
    // no en cada frame del modal.
    bool wasModal_ = false;
    // Sink inyectado (no poseído). El Editor no sabe qué backend es:
    // el composition root inyecta el real y los tests el suyo local.
    // Nulo hasta setSink(); el futuro GUI inyectará el suyo sin que el
    // engine construya ningún backend por su cuenta.
    Sink* sink_ = nullptr;
    // Tamaño actual de la ventana (estado del editor, no del backend).
    // Fallback 24x80 (igual que terminal sin TTY): el constructor ya deja
    // los viewports sincronizados con este tamaño, así que renderizar sin
    // resize() previo es seguro (geometría coherente, aunque no real).
    // resize(rows, cols) aplica el tamaño real del dueño (composition
    // root / loop de plataforma) antes del primer render en producción.
    int currentRows_ = 24;
    int currentCols_ = 80;
    // Despacho de comandos por nombre. El Editor registra los handlers en
    // el constructor (registerCommands) y los modos resuelven la tecla ->
    // nombre -> handler aqui, en vez de tener cada accion dispersa en
    // bloques de switch.
    CommandMap commands_;

     // Registra bajo nombres los handlers de los comandos de modo (i/s/p/
    // c/x/a/j/k) y de prefijo (n/t/w/o/l). Los CUERPOS quedan registrados
    // como lambdas que capturan este editor.
    void registerCommands();

    // Nombres de los comandos sin-parametros que debe conocer la GUI
    // (puerta de entrada via executeCommand). Lista canonica: se define una
    // sola vez aqui y tanto Editor::registerCommands como los tests la
    // leen, evitando escribir los mismos strings dos veces.
    static const std::vector<std::string>& requiredCommandNames();

    State state_ = State::Navegacion;
    // P0 interaction: grupo de escritura sobre seleccion. Cuando se escribe
    // una letra sobre un rango marcado, el reemplazo se empuja UNA vez y la
    // escritura consecutiva posterior se absorbe en la MISMA entrada de undo,
    // de modo que "reemplazar + teclear" se deshace en una sola operacion.
    // true solo mientras se digita continuamente tras un reemplazo de
    // seleccion; cualquier otra accion (borrar, Enter, ESC, mover, undo/redo)
    // o una escritura normal (sin reemplazo) lo apagan. La escritura normal
    // sigue deshaciendose por caracter.
    bool coalescingTyping_ = false;
    // Estado previo, guardado al entrar en Prefix para volver a el si
    // el prefijo se cancela o ejecuta (p.ej. guardar sin salir de
    // seleccion si el prefijo se abrio estando en Seleccion). Tambien se
    // usa para saber a que modo volver al cancelar el selector con ESC.
    State priorState_ = State::Navegacion;
    bool running_ = true;
    // Pedido de suspensión pendiente (ver consumeSuspendRequest).
    bool suspendRequested_ = false;
    // Mensaje vigente (paso 8): texto + tipo + vencimiento en un solo valor.
    // En lugar de testear actionMessageActive_/actionMessageExpiry_, se
    // pregunta statusMessage_.persistent()/.expired().
    Message statusMessage_;

    std::unique_ptr<SystemClipboard> clipboard_;
    static std::string blockToString(const std::vector<std::string>& block);
    static std::vector<std::string> stringToBlock(const std::string& text);
    // Helpers de portapapeles — solo para testing (acceso via
    // `#define private public` en tests/). En produccion el editor usa
    // `clipboard_` directo; aqui no aparecen usos en ui/*.cpp fuera de
    // sus propias definiciones, lo cual es intencional.
    std::vector<std::string> getClipboardBlock() const;
    void setClipboardBlock(const std::vector<std::string>& block);
    std::string getClipboardText() const;
    bool isClipboardEmpty() const;

    // Posicion seleccionada en la pantalla del selector de buffers.
    // Es una POSICION MRU (no un indice fisico): 0 = activo, 1 = anterior.
    int bufferSelectorIndex_ = 0;
    // Primera fila visible del listado del selector de buffers (scroll del
    // modo lista). Desacoplado de bufferSelectorIndex_: el thumb del
    // scrollbar mueve el scroll, no la selección; la navegación por teclado
    // ajusta el scroll solo cuando la selección sale de la ventana visible.
    // Igual que FileBrowser separa index_ y scroll_.
    int bufferSelectorScroll_ = 0;

    // ---- Explorador de archivos (v0.6.4) ----
    // Estado y navegacion del explorador (ruta actual, entradas, indice y
    // scroll). El Editor no duplica ese estado: solo decide las
    // consecuencias de las acciones del explorador.
    FileBrowser fileBrowser;

    // Ruta armada para confirmación de sobrescritura: si commitSaveAsFileBrowser
    // detecta que el destino existe y difiere del archivo del buffer, arma
    // esta ruta y espera un segundo Ctrl+S (vacía = sin aviso pendiente).
    std::string saveAsConfirmPath_;
    // Nombre de archivo escrito por el usuario en el explorador "Guardar como"
    // (modo SaveAsFileBrowser). CONTRATO basename: solo el nombre, sin path
    // (sin '/', '\\', '.' ni '..'); se combina con fileBrowser.path_ al
    // confirmar con Ctrl+S. El directorio solo cambia navegando carpetas.
    std::string saveAsFileName_;

    // ---- Busqueda (v0.8 / feature f) ----
    std::string searchQuery_;
    Position searchOrigin_{0, 0};
    std::optional<Selection> searchHighlight_;
    void startSearch();
    void handleBusquedaEvent(const InputEvent& event);
    void updateSearch();
    void navigateSearch(int dir);
    void updateSearchMessage(bool found, int current, int total);
    std::vector<Position> collectMatches(const std::string& query) const;
    void setSearchHighlight(const Position& pos, int len);
    void clearSearchHighlight();
    void centerViewportOnCursor();

    // ---- Ir a fila (feature g) ----
    std::string goToLineQuery_;
    void startGoToLine();
    void handleIrAFilaEvent(const InputEvent& event);

    // ---- Renombrar archivo (Ctrl+K r) ----
    // Prompt "Nombre del archivo:" que renombra el archivo del buffer
    // activo en su mismo directorio (solo basename, sin crear carpetas).
    // Solo valido si el buffer ya tiene nombre.
    std::string renameQuery_;
    void startRename();
    void handleRenameEvent(const InputEvent& event);
    void commitRename();

    // ---- Bracket matching (feature h) ----
    std::optional<BracketPair> bracketPair_;
    enum class BracketJumpTarget { Open, Close };
    BracketJumpTarget nextBracketJump_ = BracketJumpTarget::Open;
    bool bracketJumpPendingPreserve_ = false;
    Position lastBracketCursor_{-1, -1};
    std::uint64_t lastBracketVersion_{UINT64_MAX};
    std::uint64_t lastBracketInstanceId_{0};
    int lastBracketViewportTop_ = -1;
    int lastBracketViewportBottom_ = -1;
    BracketSpanSource makeBracketSpanSource(Buffer& buf, SyntaxLanguage lang);
    BracketSpanSource makeViewportSpanSource(Buffer& buf, SyntaxLanguage lang, int firstLine, int lastLine);
    // Caché propio del path de brackets (siempre en Cpp, ver makeBracketSpanSource).
    // Separado de Buffer::syntaxCache (idioma real del archivo, lo usa el renderer):
    // compartirlo con políticas de idioma distintas lo invalidaba cada frame
    // (thrash Cpp<->None en archivos .md/.txt + reparse 0..cursor).
    SyntaxCache bracketCache_;
    void updateBracketHighlight();
    void refreshBracketAfterJump();

    // ---- Seleccion total ('a') ----
    // Nota: selectAllActive_/selectAllPrevious_ viven en el Buffer (cada
    // buffer tiene su propio estado de seleccion total). Los helpers de
    // seleccion operan sobre el buffer activo.
    // Seleccion que cubre el documento entero: [BOF, EOF].
    std::optional<Selection> selectAllSelection() const;
    // Maneja los eventos mientras selectAllActive_ es true.
    void handleSelectAllEvent(const InputEvent& event);

    // ---- Helpers de seleccion ----
    
    // Si no hay seleccion, la inicia poniendo el anchor en la posicion actual del cursor.
    void beginSelection();
    
    // Sincroniza el extremo de la seleccion con la posicion del cursor.
    void updateSelectionPosition();
    void clearSelection();

    // Click izquierdo en el viewport: 
    // si venia de Seleccion cancela el highlight EN EL PRESS 
    // (valido o fuera del area de contenido, en el chrome inferior) 
    // y vuelve a Navegacion. El drag posterior crea la nueva seleccion, 
    // el release sin drag es no-op.
    void handleMousePress(const InputEvent& event);
    
    // Arrastre con boton presionado: 
    // solo valido si un press previo lo armo (mouseGestureActive_). 
    // El primer drag efectivo entra a Seleccion con anchor=dragAnchor_;
    // los siguientes extienden selection.position. 
    // Un drag que no supera elmumbral (una sola celda en la misma fila) 
    // se trata como click: no crea rango ni cambia el modo. 
    // Incluye autoscroll de 1 linea / 1 celda por evento en bordes.
    void handleMouseDrag(const InputEvent& event);
    
    // Cierre del gesto: sin drag previo es no-op (el press ya cancelo la
    // seleccion si venia de Seleccion); con drag previo permanece en
    // Seleccion. Siempre desarma el gesto. Se conserva la rama historica
    // pressState_==Seleccion por robustez.
    void handleMouseRelease(const InputEvent& event);
    // Resuelve la posicion de un MouseDrag: dentro del viewport usa
    // screenToCursor(); fuera calcula scroll ±1 + posicion de borde, y si
    // ya esta en el limite (scroll imposible) devuelve la posicion
    // clampada al borde (siempre via byteForColumn + alignStart + clamp).
    // Devuelve nullopt solo si no hay posicion resoluble. Como efecto
    // lateral actualiza la intencion de autoscroll temporal (arriba: la
    // primera fila —contenido— se trata como intencion por decision, ya que
    // el fuera hacia arriba no es reportable; abajo: solo el fuera real en
    // el chrome inferior; el resto apaga); solo util durante el gesto de mouse.
    std::optional<Position> resolveMouseDragPosition(CellPos cell);
    // Aplica una posicion de drag a cursor+seleccion: primer drag efectivo
    // entra a Seleccion (o reinicia el rango), los siguientes extienden
    // selection.position. Cola compartida de handleMouseDrag y del tick.
    void applyMouseDragPosition(const Position& pos);
    // true si hay autoscroll temporal activo: direccion armada + gesto de
    // mouse en curso + seleccion iniciada + estado valido. Chequeo completo
    // para no dejar estado zombie que despierte el loop.
    bool mouseAutoscrollActive() const;
    // Un paso de autoscroll temporal (como maximo 1 linea, sin ponerse al
    // dia con deuda acumulada): re-ejecuta el ultimo drag fuera y extiende
    // la seleccion; en el limite sostiene el borde. `now` inyectable para
    // tests deterministas. Devuelve true si produjo posicion.
    bool tickMouseAutoscroll(std::chrono::steady_clock::time_point now);
    void save();
    // Procesa el siguiente evento cuando el editor esta en modo Prefix
    // (tras Ctrl+K). Ctrl+S/Guardar persiste, Ctrl+Q sale, Ctrl+K n crea
    // buffer, Ctrl+K t abre el selector, Ctrl+K w cierra buffer; cualquier
    // otra tecla descarta el evento y cancela el prefijo.
    void handlePrefixKey(const InputEvent& event);

    // ---- Guardar como con explorador (v0.9) ----
    // Ctrl+K Ctrl+S (o buffer sin nombre al guardar): abre el explorador
    // de archivos para elegir directorio + input de nombre. Enter solo
    // entra a carpetas (nunca abre archivos); Ctrl+S confirma
    // (commitSaveAsFileBrowser combina fileBrowser.path_ + saveAsFileName_),
    // ESC cancela.
    void startSaveAs();
    // Maneja eventos en State::SaveAsFileBrowser: navegacion + input nombre + Ctrl+S.
    void handleSaveAsFileBrowserEvent(const InputEvent& event);
    // Confirma guardado: combina fileBrowser.path_ + saveAsFileName_.
    void commitSaveAsFileBrowser();

    // --- Despacho por modo ---
    void handleNavegacionEvent(const InputEvent& event);
    void handleInteraccionEvent(const InputEvent& event);
    void handleSeleccionEvent(const InputEvent& event);

    // RePag/AvPag: navegación vertical por páginas.
    // Desplaza el viewport y el cursor la misma cantidad de filas,
    // conservando la posición relativa del cursor dentro del viewport. La
    // unidad es siempre una fila VISUAL: en soft-wrap avanza viewport.height
    // filas visuales (una línea lógica puede ocupar varias) y el destino se
    // resuelve con el índice de wrap; en modo normal cada línea es una fila.
    // Si el viewport ya está en el borde, el cursor salta al extremo.
    // `dir` = -1 retrocede (RePag) y +1 avanza (AvPag).
    void applyPage(int dir);
    // Scroll de rueda: desplaza exclusivamente el viewport (±3 lineas).
    // No reutiliza navegacion de cursor (MoveUp/PageUp) y no debe llamar
    // a logica de movimiento de cursor; cursor permanece quieto (puede
    // quedar off-screen). Clampeado en [0, maxTop]. Activa
    // suppressScrollToCursor_ para que renderFrame no lo deshaga via
    // scrollToCursor en el siguiente frame. Es comportamiento del editor
    // (viewport desacoplado del cursor), no peculiaridad del terminal:
    // el Frame resultante lleva cursor.visible==false y ningun backend
    // debe pintar/clamparlo al borde.
    void applyScroll(int delta);
    // Desplazamiento visual en soft-wrap: mueve `delta` filas visuales usando
    // topOffset dentro de la línea actual y top entre líneas. Compartido por
    // applyScroll() y el autoscroll del mouse. Retorna true si se movió.
    bool scrollWrapVisual(int delta);
    // Scroll de los modos lista (BufferSelector / FileBrowser / SaveAs):
    // reporta si el state actual tiene una fuente de scroll propia (listado)
    // en vez del viewport de un buffer.
    bool isScrollableListState(State s) const;
    // Mueve el scroll del modo lista: la primera fila visible del
    // listado (bufferSelectorScroll_ para BufferSelector, scroll_ para
    // FileBrowser/SaveAsFileBrowser). Desacoplado del indice seleccionado.
    void moveListScroll(int top);

    // Geometria horizontal efectiva del buffer activo, en columnas del layout
    // REAL de la ventana (computeLayout(currentRows_, currentCols_)):
    //   effectiveContentWidth: layout.content.width menos las columnas que el
    //     backend reserva al scrollbar overlay (rail) cuando esta visible.
    //   effectiveTextWidth: ese ancho de contenido menos el gutter, derivado
    //     del MISMO ancho (columnas realmente pintables de texto).
    // Son el ancho que el Editor usa para decidir cuando el viewport debe
    // desplazarse para mantener el cursor visible (scrollToCursor, centrado en
    // el cursor, autoscroll por drag / borde). Sin descontar la reserva, el
    // cursor podia quedar en la celda cubierta por el rail (invisible al borde
    // del scroll) sin que el viewport reaccionara.
    //
    // `layout` es el layout REAL de la ventana, no una reconstruccion desde el
    // viewport: el backend mide la reserva sobre exactamente el layout que va a
    // pintar. El modo wrap se resuelve aca (isWrapEnabledFor del buffer actual)
    // y se pasa al backend, que no debe consultar su propio estado (posiblemente
    // del buffer anterior).
    //
    // Toda la geometria sale de layout.content.width: el ancho efectivo de
    // contenido es layout.content.width menos la reserva del rail, y tanto el
    // gutter como el ancho de texto se derivan de ESE ancho (no de
    // viewport.width), igual que FrameBuilder al pintar.
    int effectiveContentWidth(const Buffer& b, const Layout& layout) const;
    int effectiveTextWidth(const Buffer& b, const Layout& layout) const;

    // Salto a extremo durante seleccion total (prefijo 'a' activo): replica
    // la rama de flechas de handleSelectAllEvent (cursor al extremo,
    // seleccion degenerada sin rango, sale del prefijo 'a'). `toEnd` false
    // = BOF, true = EOF. Vive aquí para que los comandos cursor.mover.*
    // sean dueños de la semántica completa por modo (regla InputEvent /
    // CommandMap: el handling solo resuelve el nombre).
    void jumpSelectAllEdge(bool toEnd);
    bool suppressScrollToCursor_ = false;

    // ---- Gesto de seleccion por mouse (press cancela vs drag crea) ----
    
    // press en Seleccion limpia el highlight de inmediato 
    // (valido o fuera del area de contenido, en el chrome inferior) y vuelve a Navegacio.
    // luego arma (mueve cursor + guarda anchor). 
    // El primer drag que supera el umbral (dos posiciones en la misma fila, o cambio de fila) crea la nueva seleccion; 
    // un drag menor se trata como click y conserva el modo (Navegacion/Interaccion), 
    // mientras que en Seleccion el click mantiene la conducta historica (cancela y vuelve a Navegacion). 
    // release sin drag es no-op y con drag permanece en Seleccion.
    bool mouseGestureActive_ = false;
    bool mouseDragStarted_ = false;
    std::optional<Position> dragAnchor_;
    // Celda del press: umbral de activacion del drag (al menos dos
    // posiciones en la misma fila; un cambio de fila siempre cuenta). Por
    // debajo del umbral el gesto se trata como click y conserva el modo.
    CellPos dragAnchorCell_;
    State pressState_ = State::Navegacion;

    // ---- Autoscroll temporal de seleccion por mouse (solo vertical) ----
    // Intencion, no coordenadas: hacia abajo el mouse sigue fuera del area
    // de edicion, en el chrome inferior; hacia arriba no hay fuera
    // reportable, asi que
    // por DECISION la primera fila (contenido) cuenta como intencion, con
    // la consecuencia conocida de que un drag terminado justo ahi scrollea.
    // El loop despierta por timeout y tickMouseAutoscroll() da un paso por
    // intervalo, sin necesidad de mover el mouse.
    enum class MouseAutoscrollDirection { None, Up, Down };
    MouseAutoscrollDirection mouseAutoscrollDirection_ =
        MouseAutoscrollDirection::None;
    // Ultimo drag en zona de scroll (celda 0-based): fuera real por
    // abajo (chrome inferior) o primera fila por sustitucion hacia arriba
    // (ver DECISION en el bloque de armado). El tick lo re-ejecuta
    // para dar un paso.
    // Nota: NO gatear por cell.valid(). El tick solo lee esta celda bajo
    // mouseAutoscrollActive() (direccion != None + gesto armado, y la
    // direccion solo se arma junto a la escritura de la celda), asi que el
    // default {-1,-1} nunca se lee. Además los tests inyectan fila -1
    // sintética como "fuera por arriba" irrepresentable por SGR real.
    CellPos mouseAutoscrollCell_;
    // Oraculo del boton fisico (ver setter): por defecto "presionado".
    std::function<bool()> mouseButtonPressedQuery_ = [] { return true; };
    // Instante del ultimo paso (o del armado): el primer tick mueve solo
    // tras el intervalo, sin salto inmediato al salir del viewport.
    std::chrono::steady_clock::time_point mouseAutoscrollLastStep_{};
    static constexpr auto kMouseAutoscrollInterval =
        std::chrono::milliseconds(100);

    // Indenta / desindenta el rango seleccionado actual (todas las lineas
    // que toca). `indent` true tabula hacia adentro ('}'), `indent` false
    // quita un nivel ('{'). Solo opera si hay rango NO vacio (hasSelection);
    // si no, avisa y no cambia nada. Empuja una sola entrada de historial y
    // marca modified. No cambia de modo: la seleccion se conserva.
    void indentSelection(bool indent);

    // Indenta / desindenta la linea actual del cursor en modo Navegacion.
    // `indent` true tabula hacia adentro ('}'), `indent` false quita un nivel
    // ('{'). No requiere seleccion; opera sobre la linea donde esta el cursor.
    // Empuja una entrada de historial y marca modified. No cambia de modo.
    void indentCurrentLine(bool indent);

    // Borra el rango seleccionado actual (si hay texto marcado) y deja el
    // cursor en el INICIO del rango. Empuja historial de undo y marca
    // modified como una edicion (igual que cortar, pero SIN tocar el
    // portapapeles: la seleccion se elimina sin copiarla). No cambia de
    // modo. Devuelve true si borro algo.
    bool deleteSelection();

    void undo();
    void redo();

    void toggleTheme();

    std::unique_ptr<FileWatcher> watcher_;
    std::unordered_set<std::string> watchedFiles_;
    mutable softwrap::Index wrapIndex_;  // cache de wrap para el buffer activo
    std::optional<int> preferredVisualCol_;  // columna visual preferida para navegación vertical en wrap
    // Invalida la preferencia cuando el cursor cambia por una intención que
    // no es vertical (mouse, búsqueda, edición, cambio de buffer, etc.).
    // PageUp/PageDown y las flechas verticales NO la reinician.
    void resetPreferredVisualColumn() { preferredVisualCol_.reset(); }
    // Fuerza reconstrucción completa del índice en el próximo ensure(). Se usa
    // en mutaciones que no marcan todas las líneas afectadas (undo/redo,
    // pegar, indentar, recargas, cambios de buffer, etc.): las marcas dirty
    // son una optimización, nunca una excusa para devolver filas obsoletas.
    void invalidateWrapIndex() { wrapIndex_.invalidate(); }
    void watchFile(const std::string& path);
    void unwatchFile(const std::string& path);
    // Recarga de archivos cambiados en disco. Solo la invoca
    // pollExternalEvents(); los tests la ejercitan vía
    // `#define private public`.
    void handleFileChange(const FileChangeEvent& ev);
    // Helpers internos del bombeo externo (ver pollExternalEvents).
    bool hasClipboardPending() const;
    void pollWatcherEvents();
};
