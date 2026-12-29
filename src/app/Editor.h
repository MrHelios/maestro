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
#include "layout/Gutter.h"
#include "layout/SoftWrap.h"
#include "document/Buffer.h"
#include "document/BufferManager.h"
#include "syntax/SyntaxSpan.h"
#include "filesystem/FileWatcher.h"
#include "app/CommandMap.h"
#include "app/EditorState.h"
#include "app/FileBrowser.h"
#include "app/GitInspector.h"
#include "app/Message.h"
#include "config/HotkeyConfig.h"
#include "platform/HotkeyChord.h"
#include "platform/HotkeyDispatcher.h"
#include "filesystem/GitService.h"
#include "rendering/GitMarks.h"
#include "rendering/Renderer.h"
#include "rendering/ScreenRenderer.h"
#include "platform/InputEvent.h"
#include "platform/WindowSize.h"
#include "platform/clipboard/SystemClipboard.h"

// Coordina los buffers, los modos, los mensajes y la presentación del editor.
// Cada documento conserva su propio estado en Buffer.
class Editor {
public:
    // Los constructores permiten usar las dependencias del sistema o inyectar
    // un renderer, un portapapeles y un watcher.
    Editor();
    explicit Editor(std::unique_ptr<ScreenRenderer> renderer);
    explicit Editor(std::unique_ptr<SystemClipboard> clipboard);
    Editor(std::unique_ptr<SystemClipboard> clipboard, std::unique_ptr<FileWatcher> watcher);
    Editor(std::unique_ptr<ScreenRenderer> renderer,
           std::unique_ptr<SystemClipboard> clipboard,
           std::unique_ptr<FileWatcher> watcher);

    // Evita que nullptr resulte ambiguo entre los constructores de un argumento.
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

    // Devuelve la información de desplazamiento correspondiente al modo actual.
    ScrollInfo scrollInfoForCurrentState();

    void setViewportTop(int top);

    // Indica si `path` corresponde a un directorio existente.
    static bool isDirectory(const std::string& path);

    // Abre o crea el archivo indicado en el buffer activo. No admite directorios.
    bool loadIntoActiveBuffer(const std::string& path);

    // Actualiza el tamaño de la ventana y adapta los viewports de los buffers.
    void resize(const platform::WindowSize& size);

    // Actualiza el tamaño usando filas y columnas.
    void resize(int rows, int cols);

    // Procesa un evento de entrada según el modo actual del editor.
    void handleEvent(const InputEvent& event);

    // Procesa `count` repeticiones consecutivas del evento. Para páginas en
    // modos de edición resuelve la ráfaga como un único desplazamiento, con la
    // misma semántica final que aplicarlas una por una. Otros eventos o modos
    // conservan el procesamiento secuencial.
    void handlePageEvent(const InputEvent& event, int count);

    // Dibuja el estado actual del editor.
    void renderFrame();

    // Solicita un redibujado completo en el próximo frame.
    void invalidateScreen();

    // Actualiza los mensajes temporales y el desplazamiento automático de la selección.
    void tick(std::chrono::steady_clock::time_point now);

    bool isRunning() const {
        return running_;
    }

    // Consulta y consume una solicitud de suspensión pendiente.
    bool consumeSuspendRequest();

    // Solicita cerrar el editor. Devuelve false si no puede cerrarse sin
    // descartar los cambios de algún buffer.
    bool requestQuit(bool force);

    // Procesa los eventos pendientes del portapapeles y de los archivos observados.
    void pollExternalEvents();

    // Calcula el próximo tiempo de espera del bucle de eventos (-1 si no hay límite).
    int nextTimeoutMs(std::chrono::steady_clock::time_point now) const;

    // Procesa los eventos pendientes del portapapeles.
    void processClipboardEvents();

    // Elimina los mensajes temporales que ya vencieron.
    void clearExpiredMessages(std::chrono::steady_clock::time_point now);

    // Mensaje que realmente se pinta en el MessageBar: el de primer plano
    // (statusMessage_: feedback de una accion, ayuda de modo o prompt de
    // entrada) si tiene texto; si no, el permanente de contexto
    // (permanentMessage_). renderFrame() lo usa para el frame principal;
    // los modales (explorador, selector, guardar como) conservan su propio
    // mensaje y nunca muestran el permanente.
    Message effectiveMessage() const;

    // Descriptores que usa el bucle de terminal para detectar eventos pendientes.
    int clipboardFd() const;
    int watcherFd() const;

    // Indica si hay texto seleccionado, no solo si está activo el modo Selección.
    bool hasSelection() const;

    // Devuelve el rango seleccionado, normalizado.
    std::optional<Normalized> selection() const;

    static constexpr size_t MAX_UNDO = Buffer::MAX_UNDO;

    // Duración máxima de un mensaje de acción.
    static constexpr auto kActionMessageTimeout = std::chrono::seconds(5);

    // ---- Git por buffer ----
    // Estado de inspección Git por buffer (clave: Buffer::id). Público para
    // que los tests de integración puedan inspeccionarlo sin getters extra.
    struct GitBufferState {
        bool everChecked = false;
        std::string inspectedPath;  // ruta de la última inspección aplicada
        std::string root;
        std::string branch;
        std::string headOid;
        bool hasHeadCommit = false;
        bool inIndex = false;
        bool hasHeadBlob = false;
        bool marksSupported = false;
        std::string skipReason;

        bool tracked = false;
        bool ignored = false; // el archivo está ignorado por .gitignore
        bool hasChanges = false;

        std::shared_ptr<const std::vector<std::string>> headLines;
        GitMarks marks;

        uint64_t requestedGeneration = 0;
        uint64_t appliedGeneration = 0;

        uint64_t observedDocVersion = 0;
        uint64_t marksDocVersion = UINT64_MAX;
        bool debounceActive = false;
        std::chrono::steady_clock::time_point debounceDeadline{};
        std::chrono::steady_clock::time_point firstDirtyAt{};

        std::chrono::steady_clock::time_point lastApplied{};
        std::chrono::steady_clock::time_point nextPoll{};
    };

    // Inyecta un inspector Git (para tests usar InlineGitInspector).
    void setGitInspectorForTesting(std::unique_ptr<IGitInspector> inspector);

    // Habilita la integración Git de producción (worker AsyncGitInspector + servicio CLI)
    // Idempotente: cada dependencia (inspector y servicio de `git status` para Ctrl+K g) 
    // tiene su propia condición de inicialización, así que inyectar un inspector de testing 
    // primero no deja sin servicio a la lista de cambios.
    // El punto de composición la llama al arrancar; sin ella, el Editor no ejecuta procesos Git.
    void enableGitIntegration();

    // Inyecta el servicio Git usado por la lista de cambios (Ctrl+K g).
    // Para tests: un fake determinista sin procesos Git.
    // En prod lo crea enableGitIntegration().
    void setGitStatusServiceForTesting(std::unique_ptr<IGitService> service);

    // ---- Geometría Git (fuente única) ----
    // Columna reservada permanentemente al marcador, independientemente del
    // estado Git. Los parámetros identifican el buffer en la interfaz común.
    int gitMarkerColsFor(int token, const std::string& path) const;
    // Lo mismo para el buffer activo (frente de la MRU).
    int activeGitMarkerCols() const;
    // Gutter del buffer activo sobre un ancho de contenido dado. Es la única
    // fórmula que deben usar render, cursor, wrap y hit-test.
    GutterMetrics activeGutterMetrics(int width) const;

    // Descriptor con el que el loop TTY despierta cuando hay resultados Git.
    // -1 si no aplica.
    int gitEventFd() const;
    // Aplica los resultados pendientes. Devuelve true si cambió algo visible.
    bool drainGitResults();

    // Reinspecciona el buffer activo al recuperar el foco o reanudar el editor.
    // Un commit externo no cambia el archivo y, por tanto, no despierta al watcher.
    void refreshGitOnFocus();

    // Ejecuta un comando por nombre; la GUI utiliza esta entrada para sus acciones.
    void executeCommand(const std::string& name);
    bool hasCommand(const std::string& name) const;

    // ---- Hotkeys configurables (maestro.conf) ----
    // Instala la tabla efectiva resuelta antes de construir el Editor. El
    // dispatcher compartido TTY/GUI la consulta antes del keymap semántico.
    void setHotkeys(const config::EffectiveHotkeys& hotkeys);
    const config::EffectiveHotkeys& hotkeys() const {
        return hotkeyDispatcher_.hotkeys();
    }
    // Alimenta una combinación física normalizada al dispatcher compartido.
    // Devuelve true si el evento fue consumido (comando ejecutado, secuencia
    // pendiente, cancelación o default reemplazado). false = el backend debe
    // seguir con el fallback semántico histórico (keymap -> InputEvent).
    bool handleHotkeyChord(const HotkeyChord& chord, bool repeated = false);
    // Aviso único de configuración para el MessageBar (persistente, Error).
    // Se conserva como pendiente para republicarlo si loadIntoActiveBuffer
    // limpia el mensaje de estado al abrir un archivo.
    void setConfigWarning(const std::string& warning);
    const std::string& configWarning() const { return configWarning_; }

    // Estado del cursor que el loop GUI usa para detectar actividad de navegación,
    // incluso cuando vuelve a su posición inicial antes del siguiente render.
    struct CursorViewSnapshot {
        // Identidad del buffer activo.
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

    // Permite enviar eventos directamente al editor desde los tests.
    void processEventForTesting(const InputEvent& event) {
        handleEvent(event);
    }

    // Accesores para las pruebas.
    State getStateForTesting() const               { return state_; }
    std::string getGoToLineQueryForTesting() const { return goToLineQuery_; }
    std::string getRenameQueryForTesting() const   { return renameQuery_; }
    Buffer& getActiveBufferForTesting()            { return active(); }

    // Define cómo consultar si el botón principal del mouse sigue presionado.
    void setMouseButtonPressedQuery(std::function<bool()> query) {
        mouseButtonPressedQuery_ = std::move(query);
    }

    // Configura el destino de salida de renderFrame().
    // Debe establecerse antes de dibujar.
    void setSink(Sink& s) { sink_ = &s; }
    void clearSink()      { sink_ = nullptr; }
    Sink& sink() {
        assert(sink_ != nullptr && "Editor::setSink() antes del primer render");
        return *sink_;
    }

    // Índice de soft-wrap del buffer activo.
    softwrap::Index& wrapIndex()             { return wrapIndex_; }
    const softwrap::Index& wrapIndex() const { return wrapIndex_; }

    // Reemplaza el renderer utilizado para dibujar el editor.
    void setRenderer(std::unique_ptr<ScreenRenderer> r) {
        assert(r != nullptr && "Editor::setRenderer() con nullptr");
        if (r) renderer_ = std::move(r);
    }

private:
    // ---- Mensajes al usuario ----
    // Los mensajes de estado permanecen visibles hasta ser reemplazados; los
    // mensajes de acción desaparecen al vencer su tiempo de duración.
    void setStatusMessage(const std::string& msg, MessageKind kind = MessageKind::Info,
                           std::optional<int> cursor = std::nullopt,
                           std::optional<int> boldPrefix = std::nullopt);
    void setActionMessage(const std::string& msg, MessageKind kind = MessageKind::Info);

    // Elimina el mensaje de acción cuando vence.
    void clearExpiredActionMessage(std::chrono::steady_clock::time_point now);

    // ---- Mensaje permanente de contexto ----
    // Capa DEBAJO de los mensajes de primer plano (statusMessage_):
    // informacion extra sobre el archivo/buffer activo (sin permiso de
    // lectura/escritura, binario, root). Generalmente el MessageBar esta
    // vacio; cuando una condicion aplica, su mensaje permanece hasta que la
    // condicion cambia. Un mensaje temporal (setActionMessage) o un prompt
    // lo suplanta mientras dure y, al caducar, el permanente vuelve solo:
    // effectiveMessage() resuelve cual de los dos se pinta.
    void setPermanentMessage(const std::string& msg, MessageKind kind = MessageKind::Info);
    void clearPermanentMessage();

    // Reevalua las condiciones del buffer activo y actualiza
    // permanentMessage_ (prioridad fija: sin lectura > sin escritura >
    // binario > root). Se llama cuando cambia el contexto: abrir, cambiar,
    // cerrar, guardar o renombrar archivo/buffer, y al recargar desde disco.
    void refreshPermanentMessage();

    // ---- Colección de buffers ----
    // Buffers abiertos en el editor.
    BufferManager buffers;
    Buffer& active();
    const Buffer& active() const;

    // Crea un buffer vacío y lo activa.
    void createBuffer();

    // Ajusta el viewport de un buffer al tamaño actual de la ventana.
    void syncViewportSize(Buffer& b);

    // Cierra el buffer activo. Si tiene cambios, requiere force; el último
    // buffer se conserva vacío en lugar de eliminarse.
    void closeActiveBuffer(bool force = false);

    // 'w' / Ctrl+W dentro del selector de buffers
    // cierra el buffer bajo el cursor de la lista (no necesariamente el activo).
    // 'w' bloquea si hay cambios sin guardar; 
    // force (Ctrl+W) los descarta.
    void closeBufferFromSelector(bool force = false);

    // Activa el buffer indicado por su índice interno.
    void activateBuffer(int idx);

    // Activa el buffer según su posición en el orden de uso reciente.
    void activateBufferAtMruPosition(int pos);

    // Vuelve al buffer usado inmediatamente antes del actual.
    void switchToPreviousBuffer();

    // Sella los grupos de escritura del historial (typingRun_ y
    // coalescingTyping_). Ambos grupos pertenecen al HISTORIAL del
    // buffer activo, asi que cualquier operacion que cambie de buffer
    // o reemplace su contenido debe sellarlos: las rutas de teclado ya
    // sellan por evento (Prefix/estado), pero createBuffer,
    // activateBuffer, closeActiveBuffer y loadIntoActiveBuffer tambien
    // se invocan directamente (tests, GUI, arranque) sin evento que
    // los selle.
    void sealTypingGroups();

    // Devuelve los nombres visibles en el selector de buffers.
    std::vector<std::string> bufferNames() const;

    // Procesa la entrada mientras se muestra el selector de buffers.
    void handleBufferSelectorEvent(const InputEvent& event);

    // Procesa los clics en el selector de buffers y en los exploradores.
    // Un clic selecciona la entrada; otro clic sobre la misma la activa o abre.
    // Los clics fuera de una entrada válida no producen cambios.
    void handleBufferSelectorClick(CellPos cell);
    void handleFileBrowserClick(CellPos cell, bool directoryOnly);

    // ---- Lista de cambios de Git (Ctrl+K g) ----
    // Consulta `git status` del archivo activo y, si hay cambios, entra en
    // State::GitStatusList con la lista (rutas relativas a la raíz para
    // mostrar, absolutas para abrir). Si el archivo no está bajo ningún git,
    // no entra al modo y avisa.
    void startGitStatusList();

    // Procesa la entrada mientras se muestra la lista de cambios de Git.
    // Solo ↑/↓, Enter y ESC; todo lo demás es no-op (modal puro, igual que
    // el selector de buffers).
    void handleGitStatusListEvent(const InputEvent& event);

    // Devuelve el índice de la entrada ubicada en `cell`, o -1 si no hay ninguna.
    int listIndexAtCell(CellPos cell, int scroll, int count) const;

    // ---- Explorador de archivos ----
    // Abre el explorador de archivos.
    void startFileBrowser();

    // Procesa la entrada mientras se muestra el explorador.
    void handleFileBrowserEvent(const InputEvent& event);

    // Abre el archivo seleccionado o entra en el directorio elegido.
    void fileBrowserEnterSelected();

    // En "Guardar como", permite entrar en directorios sin abrir archivos.
    void fileBrowserEnterDirectoryOnly();

    // Abre el archivo en un buffer nuevo o activa el buffer que ya lo contiene.
    void openFileInBuffer(const std::string& path);

    // Renderizador que dibuja el contenido del editor.
    std::unique_ptr<ScreenRenderer> renderer_;

    // Indica si el último frame mostró un selector o un explorador.
    bool wasModal_ = false;

    // Destino donde se escribe el frame generado por el editor.
    Sink* sink_ = nullptr;

    // Tamaño actual de la ventana.
    int currentRows_ = 24;
    int currentCols_ = 80;

    // Comandos disponibles para las distintas acciones del editor.
    CommandMap commands_;

    // Dispatcher compartido de hotkeys configurables.
    HotkeyDispatcher hotkeyDispatcher_;
    bool isHotkeyCommandApplicable(const std::string& command,
                                   State state) const;
    void restoreConfigWarning();

    // Aviso persistente de errores en maestro.conf (vacío si no hubo).
    std::string configWarning_;

    // Registra los comandos que puede ejecutar el editor.
    void registerCommands();

    // Nombres de los comandos que también puede ejecutar la GUI.
    static const std::vector<std::string>& requiredCommandNames();

    State state_ = State::Navegacion;

    // Agrupa en una sola operación de deshacer el reemplazo de una selección
    // y los caracteres escritos a continuación.
    bool coalescingTyping_ = false;

    // Caso base del historial: abierto mientras la corrida continua de
    // caracteres no separadores (letras, digitos y signos por igual — de
    // alli "run" y no "palabra") pueda absorberse en UNA entrada de
    // undo. La mecanica de separadores y sellados vive en
    // EditorEventHandlers.cpp.
    bool typingRun_ = false;

    // Modo al que vuelve el editor al cancelar el prefijo o el selector.
    State priorState_ = State::Navegacion;

    bool running_ = true;

    // Indica que hay una solicitud de suspensión pendiente.
    bool suspendRequested_ = false;

    // Mensaje que se muestra en la barra de estado.
    Message statusMessage_;

    // Mensaje permanente de contexto (capa de fondo del MessageBar):
    // siempre persistente (sin expiry); vacio si ninguna condicion aplica.
    Message permanentMessage_;

    std::unique_ptr<SystemClipboard> clipboard_;

    static std::string blockToString(const std::vector<std::string>& block);

    static std::vector<std::string> stringToBlock(const std::string& text);

    // Acceso al contenido del portapapeles utilizado por los tests.
    std::vector<std::string> getClipboardBlock() const;
    void setClipboardBlock(const std::vector<std::string>& block);
    std::string getClipboardText() const;
    bool isClipboardEmpty() const;

    // Posición seleccionada en el orden de buffers recientes.
    int bufferSelectorIndex_ = 0;

    // Primera fila visible del selector de buffers.
    int bufferSelectorScroll_ = 0;

    // ---- Lista de cambios de Git (Ctrl+K g) ----
    // Snapshot de `git status` al entrar al modo: las rutas ABSOLUTAS se
    // usan para abrir (Enter) y las RELATIVAS a la raíz para mostrar. Se
    // reconstruyen en cada entrada al modo (git status es barato y el usuario
    // espera ver el estado actual, no el de cuando se abrió la vista).
    std::vector<std::string> gitStatusFiles_;
    std::vector<std::string> gitStatusNames_;
    std::string gitStatusRoot_;
    int gitStatusIndex_ = 0;
    int gitStatusScroll_ = 0;

    // ---- Explorador de archivos ----
    // Estado y navegación del explorador de archivos.
    FileBrowser fileBrowser;

    // Ruta pendiente de confirmación antes de sobrescribir un archivo.
    std::string saveAsConfirmPath_;

    // Nombre de archivo elegido en el modo "Guardar como".
    std::string saveAsFileName_;

    // ---- Búsqueda ----
    // se utiliza para buscar una palabra o caracter en el buffer activo
    // puede haber mas de una concidencia.
    // hay un contador tambien que llegas hasta 100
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

    // ---- Ir a fila ----
    // te permite moverte a una determinada fila dentro de buffer
    // si es que es valida
    std::string goToLineQuery_;
    void startGoToLine();
    void handleIrAFilaEvent(const InputEvent& event);

    // ---- Renombrar archivo ----
    // Nombre nuevo para el archivo activo; solo se puede renombrar un archivo guardado.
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

    // Caché del análisis de brackets del documento activo.
    SyntaxCache bracketCache_;
    void updateBracketHighlight();
    void refreshBracketAfterJump();

    // ---- Selección total ----
    // Operaciones sobre la selección que abarca todo el documento.
    std::optional<Selection> selectAllSelection() const;

    // Procesa la entrada mientras está activa la selección total.
    void handleSelectAllEvent(const InputEvent& event);

    // ---- Helpers de seleccion ----
    
    // Si no hay seleccion, la inicia poniendo el anchor en la posicion actual del cursor.
    void beginSelection();
    
    // Sincroniza el extremo de la seleccion con la posicion del cursor.
    void updateSelectionPosition();
    void clearSelection();

    // Inicia un gesto del mouse y cancela la selección actual si corresponde.
    void handleMousePress(const InputEvent& event);
    
    // Actualiza la selección durante el arrastre. Los movimientos por debajo
    // del umbral se interpretan como un clic.
    void handleMouseDrag(const InputEvent& event);
    
    // Finaliza el gesto de selección con el mouse.
    void handleMouseRelease(const InputEvent& event);

    // Convierte la posición del mouse en una posición del documento durante el arrastre
    // Devuelve nullopt si no puede resolverla.
    std::optional<Position> resolveMouseDragPosition(CellPos cell);

    // Actualiza el cursor y la selección con la posición calculada para el arrastre.
    void applyMouseDragPosition(const Position& pos);

    // Indica si el arrastre necesita desplazar automáticamente el viewport.
    bool mouseAutoscrollActive() const;

    // Avanza el desplazamiento automático de la selección durante el arrastre.
    // Devuelve true si avanzó.
    bool tickMouseAutoscroll(std::chrono::steady_clock::time_point now);

    void save();

    // Procesa la tecla siguiente después de activar el prefijo Ctrl+K.
    void handlePrefixKey(const InputEvent& event);

    // ---- Guardar como con explorador ----
    // Abre el explorador para elegir el directorio y el nombre del archivo.
    void startSaveAs();

    // Procesa la navegación y el nombre del archivo en el modo "Guardar como".
    void handleSaveAsFileBrowserEvent(const InputEvent& event);

    // Guarda el buffer en el directorio y con el nombre elegidos.
    void commitSaveAsFileBrowser();

    // --- Despacho por modo ---
    void handleNavegacionEvent(const InputEvent& event);
    void handleInteraccionEvent(const InputEvent& event);
    void handleSeleccionEvent(const InputEvent& event);

    // Desplaza el cursor y el viewport una página.
    void applyPage(int dir);

    // Variante para una ráfaga de páginas consecutivas de la misma dirección.
    void applyPageSteps(int dir, int steps);

    // Aplica la política de selección del comando de página y luego el salto.
    void applyPageCommand(int dir, int steps);

    // Desplaza el viewport sin mover el cursor.
    void applyScroll(int delta);

    // Desplaza el viewport por filas visuales cuando soft-wrap está activo.
    // Devuelve true si hubo desplazamiento.
    bool scrollWrapVisual(int delta);

    // Variante que reutiliza un índice ya asegurado para el viewport actual.
    bool scrollWrapVisualWithIndex(const softwrap::Index& idx, int delta);

    // Indica si el modo actual muestra una lista con desplazamiento propio.
    bool isScrollableListState(State s) const;

    // Cambia la primera fila visible de la lista actual.
    void moveListScroll(int top);

    // Calculan el ancho disponible para mostrar el contenido y el texto del buffer.
    int effectiveContentWidth(const Buffer& b, const Layout& layout) const;
    int effectiveTextWidth(const Buffer& b, const Layout& layout) const;

    // Lleva el cursor al inicio o al final durante la selección total.
    void jumpSelectAllEdge(bool toEnd);
    bool suppressScrollToCursor_ = false;
    
    // Estado del gesto de selección con el mouse.
    bool mouseGestureActive_ = false;
    bool mouseDragStarted_ = false;
    std::optional<Position> dragAnchor_;

    // Posición inicial del arrastre, usada para distinguir un clic de una selección.
    CellPos dragAnchorCell_;
    State pressState_ = State::Navegacion;

    // Dirección del desplazamiento automático durante un arrastre.
    enum class MouseAutoscrollDirection { None, Up, Down };
    MouseAutoscrollDirection mouseAutoscrollDirection_ = MouseAutoscrollDirection::None;

    // Última posición del mouse usada para continuar el desplazamiento automático.
    CellPos mouseAutoscrollCell_;

    // Indica si el botón principal del mouse sigue presionado.
    std::function<bool()> mouseButtonPressedQuery_ = [] { return true; };

    // Momento del último paso de desplazamiento automático.
    std::chrono::steady_clock::time_point mouseAutoscrollLastStep_{};

    static constexpr auto kMouseAutoscrollInterval = std::chrono::milliseconds(100);

    // Indenta o desindenta las líneas alcanzadas por la selección.
    void indentSelection(bool indent);

    // Indenta o desindenta la línea donde está el cursor.
    void indentCurrentLine(bool indent);

    // Elimina el texto seleccionado y deja el cursor al inicio del rango.
    // Devuelve true si había texto para borrar.
    bool deleteSelection();

    void undo();

    void redo();

    void toggleTheme();

    std::unique_ptr<FileWatcher> watcher_;
    std::unordered_set<std::string> watchedFiles_;
    std::unordered_map<int, GitBufferState> gitStates_;
    // Servicio Git DEDICADO a la consulta síncrona de `git status`
    // (Ctrl+K g): instancia propia del hilo de UI, separada de la que usa el
    // worker de inspección asíncrona (ese servicio nunca se toca desde acá).
    // Lo crea enableGitIntegration(); sin integración Git queda nulo y el
    // comando avisa "Git no disponible.".
    std::unique_ptr<IGitService> gitStatusService_;
    // Generación global monotónica de solicitudes Git. Vive en el Editor, no
    // en GitBufferState, para sobrevivir al borrado del estado al cerrar o
    // reiniciar un buffer: un resultado pendiente de una inspección anterior
    // no puede coincidir con la generación de una solicitud nueva aunque se
    // reutilice el id de buffer y la ruta (ABA).
    uint64_t gitRequestGeneration_ = 0;
    std::unique_ptr<IGitInspector> gitInspector_;
    mutable softwrap::Index wrapIndex_;         // Índice de soft-wrap del buffer activo.
    std::optional<int> preferredVisualCol_;     // Columna preferida para moverse verticalmente con soft-wrap.

    // Restablece la columna preferida cuando el cursor cambia por una acción
    // distinta del movimiento vertical.
    void resetPreferredVisualColumn() { preferredVisualCol_.reset(); }

    // Invalida el índice de soft-wrap para que se reconstruya cuando vuelva a usarse.
    void invalidateWrapIndex() { wrapIndex_.invalidate(); }

    void watchFile(const std::string& path);

    void unwatchFile(const std::string& path);

    // Actualiza el buffer cuando cambia el archivo en disco.
    void handleFileChange(const FileChangeEvent& ev);

    // ---- Git helpers (privados) ----
    GitBufferState& gitStateFor(int token);
    const GitBufferState* gitStateFor(int token) const;
    void requestInspection(int token, const std::string& path, bool force);
    // Reinspecciona el buffer activo si su estado falta, cambió de ruta o
    // está viejo; `force` omite la comprobación de antigüedad.
    void refreshGitForActiveBuffer(bool force);
    bool applyGitResult(const GitInspectResult& result);
    bool drainGitInspector();
    // Recalcula marcas locales contra el baseline ya inspeccionado. No ejecuta
    // Git: lo usan la aplicación de resultados y el debounce de tick().
    void recomputeGitMarks(GitBufferState& st, const Document& doc);
    void maybeRequestPoll(int token, const std::string& path,
                          std::chrono::steady_clock::time_point now);

    bool hasClipboardPending() const;
    void pollWatcherEvents();
};
