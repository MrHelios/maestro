#include <algorithm>
#include <cctype>
#include <climits>
#include <filesystem>
#include <cerrno>
#include <system_error>
#include <sys/stat.h>

#include "app/Editor.h"
#include "app/EditorHandlersCommon.h"
#include "app/ChromePresentation.h"
#include "app/GitMarksBuilder.h"
#include "base/utf8.h"
#include "layout/Gutter.h"
#include "layout/ScreenToCursor.h"
#include "syntax/SyntaxHighlighter.h"
#include "platform/clipboard/ClipboardFactory.h"
#include "filesystem/FileProbe.h"
#include "filesystem/FileWatcherFactory.h"
#include "rendering/NullScreenRenderer.h"

using namespace editor_internal;

namespace {

inline bool bracketPairCoversCursor(const BracketPair& p, Position cur) {
    // cubre desde el open inclusive hasta el close inclusive
    return !(cur < p.open) && !(p.close < cur);
}

inline Edit makeIndentEditForLine(int line, int delta, const std::string& before) {
    if (delta > 0) return {EditType::Insert, {line, 0}, {line, delta}, std::string(static_cast<size_t>(delta), ' ')};
    return {EditType::Delete, {line, 0}, {line, -delta}, before.substr(0, static_cast<size_t>(-delta))};
}

} // namespace

// ---- Constantes de inspección Git ----
static constexpr auto kGitDebounce = std::chrono::milliseconds(200);
static constexpr auto kGitMaxLatency = std::chrono::milliseconds(800);
static constexpr auto kGitPollInterval = std::chrono::milliseconds(3000);
static constexpr auto kGitActivationMaxAge = std::chrono::seconds(1);
static constexpr auto kGitBusyPollMs = 25;


Editor::Editor() : Editor(makeSystemClipboard(), makeFileWatcher()) {}

Editor::Editor(std::unique_ptr<ScreenRenderer> renderer)
    : Editor(std::move(renderer), makeSystemClipboard(), makeFileWatcher()) {}

Editor::Editor(std::unique_ptr<SystemClipboard> clipboard)
    : Editor(std::move(clipboard), makeFileWatcher()) {}

Editor::Editor(std::unique_ptr<SystemClipboard> clipboard, std::unique_ptr<FileWatcher> watcher)
    : Editor(std::make_unique<NullScreenRenderer>(), std::move(clipboard), std::move(watcher)) {}

Editor::Editor(std::unique_ptr<ScreenRenderer> renderer, std::unique_ptr<SystemClipboard> clipboard,
               std::unique_ptr<FileWatcher> watcher): 
               renderer_(std::move(renderer)),clipboard_(std::move(clipboard)), watcher_(std::move(watcher)) {

    // Sin fallback silencioso: 
    // el único Null intencional lo crea el ctor (clipboard, watcher) con un NullScreenRenderer explícito.
    // Pasar nullptr acá degrada X11/inotify sin aviso, así que es assert.
    assert(renderer_  != nullptr && "Editor: renderer nulo  (usar NullScreenRenderer explícito si es intencional)");
    assert(clipboard_ != nullptr && "Editor: clipboard nulo (usar makeNullClipboard() explícito si es intencional)");
    assert(watcher_   != nullptr && "Editor: watcher nulo   (usar makeNullFileWatcher() explícito si es intencional)");
    setStatusMessage(kHelpEmpty);
    // Contexto inicial: el buffer sin nombre apenas puede activar el aviso
    // global de root (el resto de las condiciones necesita una ruta).
    refreshPermanentMessage();
    registerCommands();
    setHotkeys(config::loadHotkeysFromText("").effective);
    // La integración Git (worker + CLI) NO arranca en el constructor: es un
    // recurso de producción que el punto de composición (main) habilita con
    // enableGitIntegration(). Así los tests que no inyectan un inspector no
    // lanzan procesos `git` ni alteran sus deadlines de idle.
    // el Buffer recién creado trae el default del struct Viewport,
    // que no coincide con el contenido (filas - chrome)
    // Sincronizar acá deja una geometría coherente aunque el dueño nunca llame a resize()
    // resize() aplica después el tamaño real y mantiene el invariante.
    for (int i = 0; i < buffers.count(); ++i)
        syncViewportSize(buffers.at(i));
}

Editor::~Editor() = default;

void Editor::watchFile(const std::string& path) {
    if (path.empty() || !watcher_) return;
    if (watchedFiles_.find(path) != watchedFiles_.end()) return;
    watcher_->watch(path);
    watchedFiles_.insert(path);
}

void Editor::unwatchFile(const std::string& path) {
    if (path.empty() || !watcher_) return;
    if (watchedFiles_.find(path) == watchedFiles_.end()) return;
    for (int i = 0; i < buffers.count(); ++i)
        if (buffers.at(i).filename == path) return;

    watcher_->unwatch(path);
    watchedFiles_.erase(path);
}

std::string Editor::blockToString(const std::vector<std::string>& block) {
    if (block.empty()) return "";
    std::string s = block[0];
    for (size_t i = 1; i < block.size(); ++i) { 
        s += "\n"; s += block[i]; 
    }
    return s;
}

std::vector<std::string> Editor::stringToBlock(const std::string& text) {
    if (text.empty()) return {};
    
    std::vector<std::string> out;
    size_t start = 0;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == '\n') {
            out.emplace_back(text.substr(start, i - start));
            start = i + 1;
        }
    }
    return out;
}

std::vector<std::string> Editor::getClipboardBlock() const {
    auto opt = clipboard_->paste();
    if (!opt) return {};
    return stringToBlock(*opt);
}

void Editor::setClipboardBlock(const std::vector<std::string>& block) {
    clipboard_->copy(blockToString(block));
}

std::string Editor::getClipboardText() const {
    auto opt = clipboard_->paste();
    return opt ? *opt : "";
}

bool Editor::isClipboardEmpty() const {
    auto opt = clipboard_->paste();
    return !opt || opt->empty();
}

void Editor::setStatusMessage(const std::string& msg, MessageKind kind,
                               std::optional<int> cursor,
                               std::optional<int> boldPrefix) {
    statusMessage_ = Message{msg, kind, std::nullopt, cursor, boldPrefix};
}

void Editor::setActionMessage(const std::string& msg, MessageKind kind) {
    statusMessage_ = Message{msg, kind, std::chrono::steady_clock::now() + kActionMessageTimeout};
}

// Un mensaje de accion expira por si solo pasados los 5 segundos. 
// Los mensajes persistentes NO se tocan (persistent() es true).
// Al quedar vacio el de primer plano, effectiveMessage() deja ver solo el
// permanente de contexto (si hay alguno): el temporal lo suplo y al caducar
// el permanente reaparece sin tener que rearmarlo nadie.
void Editor::clearExpiredActionMessage(std::chrono::steady_clock::time_point now) { 
    if (statusMessage_.persistent()) return;
    if (statusMessage_.expired(now))
        statusMessage_ = Message{};
}

Message Editor::effectiveMessage() const {
    // El primer plano manda mientras tenga texto (feedback de una accion,
    // ayuda de modo o prompt de entrada). Sin el, se ve el mensaje
    // permanente de contexto; vacios los dos, MessageBar vacio.
    if (!statusMessage_.text.empty()) return statusMessage_;
    return permanentMessage_;
}

void Editor::setPermanentMessage(const std::string& msg, MessageKind kind) {
    permanentMessage_ = Message{msg, kind, std::nullopt};
}

void Editor::clearPermanentMessage() {
    permanentMessage_ = Message{};
}

// Textos fijos de los avisos de contexto (MessageBar permanente).
static constexpr const char* kNoticeNoRead  = "El usuario no tiene permisos para leer este archivo";
static constexpr const char* kNoticeNoWrite = "El usuario no tiene permisos para modificar este archivo";
static constexpr const char* kNoticeBinary  = "El usuario esta leyendo un binario";
static constexpr const char* kNoticeRoot    = "El usuario esta usando root";

void Editor::refreshPermanentMessage() {
    // Prioridad fija: gana la primera condicion que aplique.
    //   sin lectura > sin escritura > binario > root.
    // Las condiciones de archivo solo aplican con ruta activa y archivo
    // existente (un archivo nuevo todavia no tiene permisos que evaluar);
    // root es global y tambien aplica a buffers sin nombre.
    clearPermanentMessage();
    const Buffer& b = active();
    if (!b.filename.empty()) {
        std::error_code ec;
        const bool exists = std::filesystem::exists(b.filename, ec);
        if (ec == std::errc::permission_denied) {
            // stat no pudo resolverse la ruta: falta permiso de traversal en
            // algun directorio padre. El usuario tampoco puede leer el
            // archivo (aunque exista), asi que aplica el aviso de "sin
            // lectura" en vez de descartarlo como si no existiera.
            setPermanentMessage(kNoticeNoRead, MessageKind::Error);
            return;
        }
        // exists == false sin ec => ENOENT legitimo (archivo nuevo): no hay
        // permisos que evaluar. Otros errores (ELOOP, ENAMETOOLONG, EIO...)
        // tampoco permiten afirmar que la ruta no existe: se descartan y
        // apenas puede aplicar el aviso global de root.
        if (exists) {
            if (!filesystem::fileReadable(b.filename)) {
                setPermanentMessage(kNoticeNoRead, MessageKind::Error);
                return;
            }
            // W_OK sobre el archivo: coincide con el guardado in-place de
            // Document::saveToFile (ver el acoplamiento documentado en
            // FileProbe.h::fileWritable).
            if (!filesystem::fileWritable(b.filename)) {
                setPermanentMessage(kNoticeNoWrite, MessageKind::Warning);
                return;
            }
            if (filesystem::fileLooksBinary(b.filename)) {
                setPermanentMessage(kNoticeBinary, MessageKind::Warning);
                return;
            }
        }
    }
    if (filesystem::isRootUser())
        setPermanentMessage(kNoticeRoot, MessageKind::Info);
}

void Editor::registerCommands() {
    // --- Navegacion ---
    commands_.registerCommand("navegacion.interaccion", [this] {
        state_ = State::Interaccion;
        setStatusMessage(kHelpEmpty);
    });
    commands_.registerCommand("navegacion.seleccion", [this] {
        beginSelection();
        state_ = State::Seleccion;
        setStatusMessage(kHelpEmpty);
    });
    commands_.registerCommand("navegacion.pegar", [this] {
        Buffer& b = active();
        auto maybe = clipboard_->paste();
        if (!maybe || maybe->empty()) {
            setActionMessage("Nada para pegar.", MessageKind::Warning);
            return;
        }
        auto block = stringToBlock(*maybe);
        if (block.empty()) {
            setActionMessage("Nada para pegar.", MessageKind::Warning);
            return;
        }
        HistoryEntry e = b.beginHistoryEntry();
        if (hasSelection()) {
            auto sel = selection();
            auto removed = b.document.extractRange(sel->start.line, sel->start.col,
                                                   sel->end.line, sel->end.col);
            b.document.deleteRange(sel->start.line, sel->start.col,
                                   sel->end.line, sel->end.col);
            e.edits.push_back({EditType::Delete, sel->start, sel->end,
                               blockToString(removed)});
            b.cursor.line = sel->start.line;
            b.cursor.col = sel->start.col;
        }
        int insLine = b.cursor.line, insCol = b.cursor.col;
        Position end = b.document.insertBlock(insLine, insCol, block);
        e.edits.push_back({EditType::Insert, {insLine, insCol}, end, *maybe});
        b.cursor.line = end.line;
        b.cursor.col = end.col;
        invalidateWrapIndex();
        resetPreferredVisualColumn();
        updateModified(b);
        clearSelection();
        state_ = State::Navegacion;
        setActionMessage("Pegado.", MessageKind::Success);
        b.commitHistoryEntry(std::move(e));
    });
    commands_.registerCommand("navegacion.palabra.atras", [this] {
        active().cursor.moveToPreviousWord(active().document);
        resetPreferredVisualColumn();
    });
    commands_.registerCommand("navegacion.palabra.adelante", [this] {
        active().cursor.moveToNextWord(active().document);
        resetPreferredVisualColumn();
    });
    commands_.registerCommand("seleccion.total", [this] {
        Buffer& b = active();
        b.selectAllPrevious = b.selection;
        b.selection = selectAllSelection();
        b.selectAllActive = true;
        state_ = State::Seleccion;
        setStatusMessage(kHelpEmpty);
    });
    commands_.registerCommand("navegacion.ir_a_fila", [this] {
        startGoToLine();
    });
    commands_.registerCommand("archivo.renombrar", [this] {
        // Via GUI (sin Prefix) no hay priorState_ guardado: capturarlo
        // como hace buffer.guardar para poder volver al contexto.
        if (state_ != State::Prefix) priorState_ = state_;
        startRename();
    });


    // --- Seleccion ---
    commands_.registerCommand("seleccion.j", [this] {
        beginSelection();
        active().cursor.moveToPreviousWord(active().document);
        updateSelectionPosition();
    });
    commands_.registerCommand("seleccion.k", [this] {
        beginSelection();
        active().cursor.moveToNextWord(active().document);
        updateSelectionPosition();
    });
    commands_.registerCommand("seleccion.copiar", [this] {
        Buffer& b = active();
        bool hadSelection = hasSelection();
        if (hadSelection) {
            auto sel = selection();
            auto block = b.document.extractRange(sel->start.line, sel->start.col,
                                                 sel->end.line, sel->end.col);
            if (!clipboard_->copy(blockToString(block))) {
                setActionMessage("Error al copiar al portapapeles.", MessageKind::Error);
                return;
            }
        }
        clearSelection();
        b.selectAllPrevious.reset();
        b.selectAllActive = false;
        state_ = State::Navegacion;
        setActionMessage(hadSelection ? "Copiado." : "Nada seleccionado.");
    });
    commands_.registerCommand("seleccion.cortar", [this] {
        Buffer& b = active();
        bool hadSelection = hasSelection();
        if (hadSelection) {
            auto sel = selection();
            auto block = b.document.extractRange(sel->start.line, sel->start.col,
                                                 sel->end.line, sel->end.col);
            std::string text = blockToString(block);
            if (!clipboard_->copy(text)) {
                setActionMessage("Error al copiar al portapapeles.", MessageKind::Error);
                return;
            }
            HistoryEntry e = b.beginHistoryEntry();
            b.document.deleteRange(sel->start.line, sel->start.col,
                                   sel->end.line, sel->end.col);
            e.edits.push_back({EditType::Delete, sel->start, sel->end, text});
            b.cursor.line = sel->start.line;
            b.cursor.col = sel->start.col;
            invalidateWrapIndex();
            resetPreferredVisualColumn();
            updateModified(b);
            b.commitHistoryEntry(std::move(e));
        }
        clearSelection();
        b.selectAllPrevious.reset();
        b.selectAllActive = false;
        state_ = State::Navegacion;
        setActionMessage(hadSelection ? "Cortado." : "Nada seleccionado.");
    });
    // '}' tabula el rango seleccionado hacia adentro; '{' le quita un nivel.
    // Solo tienen significado en modo Seleccion ('}' / '{' se ignoran en
    // el resto de modos) y solo si hay rango NO vacio.
    commands_.registerCommand("seleccion.indentar", [this] {
        indentSelection(true);
    });
    commands_.registerCommand("seleccion.desindentar", [this] {
        indentSelection(false);
    });

    // Navegacion: '}' indenta la linea actual; '{' desindenta la linea actual.
    // No requieren seleccion; operan sobre la linea donde esta el cursor.
    commands_.registerCommand("navegacion.indentar", [this] {
        indentCurrentLine(true);
    });
    commands_.registerCommand("navegacion.desindentar", [this] {
        indentCurrentLine(false);
    });

    // --- Prefijo (Ctrl+K) ---
    commands_.registerCommand("buffer.nuevo", [this] {
        createBuffer();
        state_ = State::Navegacion;
    });
    commands_.registerCommand("buffer.selector", [this] {
        if (buffers.count() <= 1) {
            setActionMessage("Solo hay un buffer.", MessageKind::Warning);
            state_ = priorState_;
        } else {
            // La lista esta en orden MRU: el cursor arranca en el buffer
            // anterior (posicion 1), no en el activo (posicion 0).
            bufferSelectorIndex_ = buffers.previousMruPosition();
            bufferSelectorScroll_ = 0;
            state_ = State::BufferSelector;
            setStatusMessage("Buffers: ↑/↓ mover | Enter abrir | ESC cancelar");
        }
    });
    // Ctrl+K g: lista de archivos con cambios según git status del archivo activo
    // (vista modal igual al selector de buffers).
    // La semantica completa (repo, mensajes, entrada al modo)
    commands_.registerCommand("git.status", [this] {
        startGitStatusList();
    });
    commands_.registerCommand("buffer.cerrar", [this] {
        closeActiveBuffer();
    });
    // Ctrl+K Ctrl+W: cerrar el buffer activo aunque tenga cambios sin guardar
    // En el ultimo buffer se mantiene la invariante de Ctrl+K w
    // (se reinicia vacio y sin nombre, nunca desaparece).
    commands_.registerCommand("buffer.cerrar.forzado", [this] {
        closeActiveBuffer(true);
    });
    commands_.registerCommand("buffer.abrir", [this] {
        startFileBrowser();
    });
    commands_.registerCommand("buffer.anterior", [this] {
        switchToPreviousBuffer();
    });
    commands_.registerCommand("navegacion.buscar", [this] {
        startSearch();
    });
    commands_.registerCommand("theme.toggle", [this] {
        toggleTheme();
    });
    commands_.registerCommand("bracket.jump", [this] {
        Buffer& b = active();
        Position cur{b.cursor.line, b.cursor.col};
    
        SyntaxLanguage lang = languageFromFilename(b.filename);
        if (lang == SyntaxLanguage::None) lang = SyntaxLanguage::Cpp;
    
        std::optional<Position> target;
    
        // 1. ¿pair cache válido cubre el cursor?
        if (bracketPair_ && bracketPairCoversCursor(*bracketPair_, cur)) {
            target = (nextBracketJump_ == BracketJumpTarget::Open)
                ? bracketPair_->open
                : bracketPair_->close;
        } else {
            // 2. No hay pair válido (o no cubre el cursor, típico en viewport-only).
            // Calcular el par completo bajo demanda usando búsqueda incremental.
            // Esto es O(distancia) pero solo se paga al comando explícito Ctrl+K m.
            auto src = makeBracketSpanSource(b, lang);
            auto pair = findMatchingBracketFrom(b.document, cur, lang, src);
            
            if (!pair) {
                bracketPair_.reset();
                nextBracketJump_ = BracketJumpTarget::Open;
                setActionMessage("Sin bracket.", MessageKind::Warning);
                state_ = priorState_;
                return;
            }
            
            target = (nextBracketJump_ == BracketJumpTarget::Open)
                ? pair->open
                : pair->close;
        }
    
        b.cursor.line = target->line;
        b.cursor.col = target->col;
        b.cursor.clampToLine(b.document);
        resetPreferredVisualColumn();
    
        centerViewportOnCursor();
        clearSelection();
    
        nextBracketJump_ = (nextBracketJump_ == BracketJumpTarget::Open)
            ? BracketJumpTarget::Close
            : BracketJumpTarget::Open;
    
        bracketJumpPendingPreserve_ = true;
        refreshBracketAfterJump();

        state_ = priorState_;
        setActionMessage("Bracket.", MessageKind::Info);
    });

    // --- Cobertura completa: intenciones sin parámetros ---
    // Cada comando representa la INTENCIÓN de aplicación y es dueño de la
    // semántica completa por modo (regla InputEvent/CommandMap): 
    // el handling (handleNavegacion/Interaccion/SeleccionEvent) 
    // solo resuelve InputEvent -> nombre, sin envolver la acción. 
    // Así el camino TTY y el botón GUI (executeCommand) producen exactamente lo mismo:
    //   Navegacion/Interaccion -> mover pelado;
    //   Seleccion (sin 'a')    -> begin + mover + update;
    //   Seleccion total ('a')  -> salto a extremo (flechas) o no-op;
    //   modales                -> no-op, como el teclado.
    // Eventos con payload (InsertChar.text, Mouse.coords, Resize) 
    // NO son comandos (Handler es void()): viajan por handleEvent.
    commands_.registerCommand("cursor.mover.izquierda", [this] {
        Buffer& b = active();
        if (state_ == State::Seleccion && b.selectAllActive) {
            jumpSelectAllEdge(false);  // BOF, como flecha en seleccion total
            return;
        }
        if (state_ == State::Seleccion) {
            beginSelection();
            b.cursor.moveLeft(b.document);
            updateSelectionPosition();
            // Movimiento horizontal: reiniciar columna visual preferida
            resetPreferredVisualColumn();
            return;
        }
        if (state_ == State::Navegacion || state_ == State::Interaccion) {
            b.cursor.moveLeft(b.document);
            resetPreferredVisualColumn();
        }
    });
    commands_.registerCommand("cursor.mover.derecha", [this] {
        Buffer& b = active();
        if (state_ == State::Seleccion && b.selectAllActive) {
            jumpSelectAllEdge(true);  // EOF, como flecha en seleccion total
            return;
        }
        if (state_ == State::Seleccion) {
            beginSelection();
            b.cursor.moveRight(b.document);
            updateSelectionPosition();
            resetPreferredVisualColumn();
            return;
        }
        if (state_ == State::Navegacion || state_ == State::Interaccion) {
            b.cursor.moveRight(b.document);
            resetPreferredVisualColumn();
        }
    });
    commands_.registerCommand("cursor.mover.arriba", [this] {
        Buffer& b = active();
        if (state_ == State::Seleccion && b.selectAllActive) {
            jumpSelectAllEdge(false);
            return;
        }
        if (isWrapEnabledFor(*this, b)) {
            const softwrap::Index& idx = wrapFor(this, b);
            int prevLine = b.cursor.line - 1;
            if (prevLine >= 0) {
                // Wrap: navegar entre LINEAS LOGICAS. La fila destino es la
                // primera fila de la linea anterior; la columna preferida se
                // conserva y se adapta a los limites de la linea destino.
                int prefCol = preferredVisualCol_.value_or(
                    visualColumnOf(idx, b.document, {b.cursor.line, b.cursor.col}));
                preferredVisualCol_ = prefCol;
                Position np = idx.positionAtFirstRow(b.document, prevLine, prefCol);
                if (state_ == State::Seleccion) {
                    beginSelection();
                    b.cursor.line = np.line;
                    b.cursor.col = np.col;
                    updateSelectionPosition();
                } else if (state_ == State::Navegacion || state_ == State::Interaccion) {
                    b.cursor.line = np.line;
                    b.cursor.col = np.col;
                }
            }
        } else {
            if (state_ == State::Seleccion) {
                beginSelection();
                b.cursor.moveUp(b.document);
                updateSelectionPosition();
                return;
            }
            if (state_ == State::Navegacion || state_ == State::Interaccion) {
                b.cursor.moveUp(b.document);
            }
        }
    });
    commands_.registerCommand("cursor.mover.abajo", [this] {
        Buffer& b = active();
        if (state_ == State::Seleccion && b.selectAllActive) {
            jumpSelectAllEdge(true);
            return;
        }
        if (isWrapEnabledFor(*this, b)) {
            const softwrap::Index& idx = wrapFor(this, b);
            int nextLine = b.cursor.line + 1;
            if (nextLine < b.document.lineCount()) {
                // Wrap: navegar entre LINEAS LOGICAS. La fila destino es la
                // primera fila de la linea siguiente; la columna preferida se
                // conserva y se adapta a los limites de la linea destino.
                int prefCol = preferredVisualCol_.value_or(
                    visualColumnOf(idx, b.document, {b.cursor.line, b.cursor.col}));
                preferredVisualCol_ = prefCol;
                Position np = idx.positionAtFirstRow(b.document, nextLine, prefCol);
                if (state_ == State::Seleccion) {
                    beginSelection();
                    b.cursor.line = np.line;
                    b.cursor.col = np.col;
                    updateSelectionPosition();
                } else if (state_ == State::Navegacion || state_ == State::Interaccion) {
                    b.cursor.line = np.line;
                    b.cursor.col = np.col;
                }
            }
        } else {
            if (state_ == State::Seleccion) {
                beginSelection();
                b.cursor.moveDown(b.document);
                updateSelectionPosition();
                return;
            }
            if (state_ == State::Navegacion || state_ == State::Interaccion) {
                b.cursor.moveDown(b.document);
            }
        }
    });
    commands_.registerCommand("cursor.mover.inicio", [this] {
        Buffer& b = active();
        if (state_ == State::Seleccion && b.selectAllActive) return;
        if (isWrapEnabledFor(*this, b)) {
            // Inicio de la LINEA LOGICA. En wrap el cursor puede estar en una
            // fila de continuación; Inicio siempre va al comienzo lógico.
            if (state_ == State::Seleccion) {
                beginSelection();
                b.cursor.col = 0;
                updateSelectionPosition();
                resetPreferredVisualColumn();
            } else if (state_ == State::Navegacion || state_ == State::Interaccion) {
                b.cursor.col = 0;
                resetPreferredVisualColumn();
            }
        } else {
            if (state_ == State::Seleccion) {
                beginSelection();
                b.cursor.moveHome();
                updateSelectionPosition();
                return;
            }
            if (state_ == State::Navegacion || state_ == State::Interaccion) {
                b.cursor.moveHome();
            }
        }
    });
    commands_.registerCommand("cursor.mover.fin", [this] {
        Buffer& b = active();
        if (state_ == State::Seleccion && b.selectAllActive) return;
        if (isWrapEnabledFor(*this, b)) {
            // Fin de la LINEA LOGICA (posición exclusiva), no de la fila
            // visual donde cae el cursor.
            const int endCol = b.document.lineLength(b.cursor.line);
            if (state_ == State::Seleccion) {
                beginSelection();
                b.cursor.col = endCol;
                updateSelectionPosition();
                resetPreferredVisualColumn();
            } else if (state_ == State::Navegacion || state_ == State::Interaccion) {
                b.cursor.col = endCol;
                resetPreferredVisualColumn();
            }
        } else {
            if (state_ == State::Seleccion) {
                beginSelection();
                b.cursor.moveEnd(b.document);
                updateSelectionPosition();
                return;
            }
            if (state_ == State::Navegacion || state_ == State::Interaccion) {
                b.cursor.moveEnd(b.document);
            }
        }
    });
    commands_.registerCommand("cursor.pagina.arriba", [this] {
        applyPageCommand(-1, 1);
    });
    commands_.registerCommand("cursor.pagina.abajo", [this] {
        applyPageCommand(+1, 1);
    });
    commands_.registerCommand("vista.scroll.arriba", [this] {
        if (state_ == State::Seleccion && active().selectAllActive) return;  // no-op, como el teclado
        if (state_ == State::Navegacion || state_ == State::Interaccion ||
            state_ == State::Seleccion) {
            applyScroll(-3);
        }
    });
    commands_.registerCommand("vista.scroll.abajo", [this] {
        if (state_ == State::Seleccion && active().selectAllActive) return;  // no-op, como el teclado
        if (state_ == State::Navegacion || state_ == State::Interaccion ||
            state_ == State::Seleccion) {
            applyScroll(3);
        }
    });
    commands_.registerCommand("edicion.deshacer", [this] {
        undo();
    });
    commands_.registerCommand("edicion.rehacer", [this] {
        redo();
    });
    // Ctrl+K s / botón GUI "Guardar": con nombre guarda directo (y sale
    // del prefijo si venía de él); sin nombre abre el explorador SaveAs
    // (fijando priorState_ si no venía del prefijo, para poder volver).
    commands_.registerCommand("buffer.guardar", [this] {
        if (active().filename.empty()) {
            if (state_ != State::Prefix && state_ != State::SaveAsFileBrowser)
                priorState_ = state_;
            startSaveAs();
            return;
        }
        save();
        if (state_ == State::Prefix) state_ = priorState_;
    });
    // Ctrl+K Ctrl+S / botón GUI "Guardar como": siempre abre el explorador.
    commands_.registerCommand("buffer.guardar.como", [this] {
        if (state_ != State::Prefix && state_ != State::SaveAsFileBrowser)
            priorState_ = state_;
        startSaveAs();
    });
    // Ctrl+K q / botón GUI "Salir": bloquea si hay modificados.
    // Ctrl+K Ctrl+Q / botón GUI "Salir sin guardar": salida inmediata.
    // Ambos delegan en requestQuit (fuente única del chequeo), que además
    // reporta el resultado al loop GUI (ver Editor.h).
    commands_.registerCommand("app.salir", [this] {
        requestQuit(false);
    });
    commands_.registerCommand("app.salir.forzado", [this] {
        requestQuit(true);
    });
}

const std::vector<std::string>& Editor::requiredCommandNames() {
    static const std::vector<std::string> k = {
        "edicion.deshacer", "edicion.rehacer", "buffer.guardar",
        "buffer.guardar.como", "app.salir", "app.salir.forzado",
        "cursor.mover.izquierda", "cursor.mover.derecha", "cursor.mover.arriba",
        "cursor.mover.abajo", "cursor.mover.inicio", "cursor.mover.fin",
        "cursor.pagina.arriba", "cursor.pagina.abajo", "vista.scroll.arriba",
        "vista.scroll.abajo",
    };
    return k;
}

void Editor::executeCommand(const std::string& name) {
    // Entrada directa para la GUI: este comando NO pasa por handleEvent(),
    // asi que el sello de alli tampoco corre. Un comando puede mover el
    // cursor o tocar el documento; cualquier interrupcion de la escritura
    // debe sellar la corrida igual que su equivalente recibido por
    // teclado (sino el siguiente caracter se absorberia en la entrada
    // anterior desde una posicion distinta).
    sealTypingGroups();
    commands_.execute(name);
}

bool Editor::hasCommand(const std::string& name) const {
    return commands_.has(name);
}

void Editor::setHotkeys(const config::EffectiveHotkeys& hotkeys) {
    hotkeyDispatcher_.setHotkeys(hotkeys);
}

void Editor::setConfigWarning(const std::string& warning) {
    configWarning_ = warning;
    if (!warning.empty()) {
        setStatusMessage(warning, MessageKind::Error);
    }
}

void Editor::restoreConfigWarning() {
    if (!configWarning_.empty()) {
        setStatusMessage(configWarning_, MessageKind::Error);
    }
}

bool Editor::isHotkeyCommandApplicable(const std::string& command,
                                       State state) const {
    const bool editing = state == State::Navegacion ||
                         state == State::Interaccion ||
                         state == State::Seleccion;
    if (!editing) return false;

    // Comandos de modo: solo tienen sentido en su modo. En Interaccion una
    // letra suelta debe insertarse como texto, no disparar el comando de
    // navegacion/seleccion.
    if (command == "navegacion.interaccion" ||
        command == "navegacion.seleccion" ||
        command == "navegacion.palabra.atras" ||
        command == "navegacion.palabra.adelante" ||
        command == "navegacion.ir_a_fila" ||
        command == "navegacion.buscar" ||
        command == "navegacion.indentar" ||
        command == "navegacion.desindentar") {
        return state == State::Navegacion;
    }
    const bool selectAll =
        state == State::Seleccion && active().selectAllActive;
    if (command == "seleccion.j" || command == "seleccion.k") {
        // En seleccion total j/k no hacen nada historicamente; en Seleccion
        // normal el caso por defecto se conserva via InsertChar y estas
        // personalizaciones solo aplican cuando el usuario las define.
        return state == State::Seleccion && !selectAll;
    }
    if (command == "seleccion.copiar" || command == "seleccion.cortar" ||
        command == "seleccion.indentar" ||
        command == "seleccion.desindentar") {
        return state == State::Seleccion;
    }
    if (command == "seleccion.total") {
        return state == State::Navegacion || state == State::Seleccion;
    }
    if (command == "navegacion.pegar") {
        // En seleccion total 'p' historicamente es no-op (no pega ni
        // reemplaza todo el archivo).
        return state == State::Navegacion ||
               (state == State::Seleccion && !selectAll);
    }
    if (command == "cursor.mover.izquierda" ||
        command == "cursor.mover.derecha" ||
        command == "cursor.mover.arriba" ||
        command == "cursor.mover.abajo" ||
        command == "cursor.mover.inicio" ||
        command == "cursor.mover.fin" ||
        command == "cursor.pagina.arriba" ||
        command == "cursor.pagina.abajo" ||
        command == "vista.scroll.arriba" ||
        command == "vista.scroll.abajo" ||
        command == "edicion.deshacer" ||
        command == "edicion.rehacer") {
        return true;
    }
    // Comandos de prefijo/globales: disponibles en los modos de edicion.
    if (command == "buffer.nuevo" || command == "buffer.selector" ||
        command == "buffer.cerrar" ||
        command == "buffer.cerrar.forzado" || command == "buffer.abrir" ||
        command == "buffer.anterior" || command == "buffer.guardar" ||
        command == "buffer.guardar.como" || command == "git.status" ||
        command == "theme.toggle" || command == "bracket.jump" ||
        command == "archivo.renombrar" || command == "app.salir" ||
        command == "app.salir.forzado") {
        return true;
    }
    return false;
}

bool Editor::handleHotkeyChord(const HotkeyChord& chord, bool repeated) {
    // Sin personalizaciones del usuario, los keymaps históricos siguen
    // resolviendo los defaults (incluidos los eventos contextuales como
    // PageUp batched, el prefijo repetido y Ctrl+Z/Suspend en TTY). El
    // dispatcher compartido toma el control en cuanto hay una hotkey
    // personalizada válida, usando la tabla efectiva completa.
    if (!hotkeyDispatcher_.hotkeys().hasUserCustomization()) return false;

    // Los modos modales (prompts, selectores, exploradores) conservan su
    // política histórica: ahí las teclas son texto/edición del modal y no
    // se interceptan con el dispatcher de hotkeys.
    if (state_ != State::Navegacion && state_ != State::Interaccion &&
        state_ != State::Seleccion) {
        hotkeyDispatcher_.reset();
        return false;
    }

    const HotkeyDispatcher::Result r = hotkeyDispatcher_.feed(chord);
    switch (r.kind) {
        case HotkeyDispatcher::Kind::NoMatch:
            return false;
        case HotkeyDispatcher::Kind::Pending: {
            // No consumir la tecla como secuencia pendiente si ningún
            // comando candidato podría ejecutarse en el estado actual:
            // dejar que el fallback histórico la use (p. ej. una letra es
            // texto en Interacción aunque exista una secuencia larga que
            // la capture).
            bool anyApplicable = false;
            for (const std::string& candidate :
                 hotkeyDispatcher_.pendingCandidates()) {
                if (isHotkeyCommandApplicable(candidate, state_)) {
                    anyApplicable = true;
                    break;
                }
            }
            if (!anyApplicable) return false;
            return true;
        }
        case HotkeyDispatcher::Kind::Suppressed:
            // Un default reemplazado sólo se suprime donde el fallback
            // histórico habría actuado. En Interaccion, por ejemplo, la
            // 's' de navegacion.seleccion reemplazada debe seguir siendo
            // texto si el comando no aplica en ese modo.
            if (!r.command.empty() && r.command != "prefix" &&
                !isHotkeyCommandApplicable(r.command, state_)) {
                return false;
            }
            return true;
        case HotkeyDispatcher::Kind::Cancelled:
            setActionMessage("Comando cancelado.");
            return true;
        case HotkeyDispatcher::Kind::Command: {
            // PageUp/PageDown por defecto se dejan al camino semántico
            // histórico para conservar el batching de páginas de los loops
            // TTY/GUI (mismo resultado, una sola operación por ráfaga).
            if (r.source == config::HotkeySource::Default &&
                (r.command == "cursor.pagina.arriba" ||
                 r.command == "cursor.pagina.abajo")) {
                return false;
            }
            if (repeated) {
                const bool repeatable =
                    r.command.rfind("cursor.mover.", 0) == 0 ||
                    r.command.rfind("cursor.pagina.", 0) == 0 ||
                    r.command.rfind("vista.scroll.", 0) == 0 ||
                    r.command == "edicion.deshacer" ||
                    r.command == "edicion.rehacer";
                if (!repeatable) return true;  // consumir sin re-ejecutar
            }
            // 'a' en seleccion total es un toggle: el comando
            // seleccion.total solo enciende el modo, mientras que la
            // semantica historica de la tecla lo apaga y restaura la
            // seleccion previa. Reenviar el InsertChar reproduce el toggle.
            if (r.command == "seleccion.total" &&
                state_ == State::Seleccion && active().selectAllActive) {
                InputEvent toggle;
                toggle.type = InputEventType::InsertChar;
                toggle.text = "a";
                handleEvent(toggle);
                return true;
            }
            if (!isHotkeyCommandApplicable(r.command, state_)) {
                // Un comando de modo que no aplica en el estado actual no
                // debe consumir una tecla simple: en Interaccion, por
                // ejemplo, 's' debe insertarse como texto. Si era una
                // secuencia de varias combinaciones, se consume igual para
                // no filtrar la última tecla al documento.
                return r.multiChord;
            }
            // El camino histórico pasa por State::Prefix, que guarda el
            // modo previo; los comandos que abren modales o restauran estado
            // (toggleTheme, buffer.selector, etc.) esperan ese priorState_.
            if (state_ != State::Prefix) priorState_ = state_;
            executeCommand(r.command);
            return true;
        }
    }
    return false;
}

bool Editor::isDirectory(const std::string& path) {
    return FileBrowser::isDirectory(path);
}

Buffer& Editor::active() {
    return buffers.active();
}

const Buffer& Editor::active() const {
    return buffers.active();
}

bool Editor::loadIntoActiveBuffer(const std::string& path) {
    // El contenido del buffer activo se reemplaza: el grupo de escritura
    // anterior (si quedara abierto) ya no pertenece a este historial.
    sealTypingGroups();
    // solo archivos. 
    // Una carpeta no se trata como archivo nuevo: 
    // se rechaza y el editor queda como estaba.
    if (isDirectory(path)) {
        setActionMessage("No se pueden abrir carpetas.", MessageKind::Error);
        return false;
    }

    Buffer& b = active();
    // La barra de estado muestra siempre una ruta absoluta:
    // si el archivo se abrio con ruta relativa, la resolvemos contra cwd().
    const std::string oldFilename = b.filename;
    b.filename = resolveAbsolutePath(path);
    LoadResult result = b.document.loadFromFile(path);

    if (result != LoadResult::Success && result != LoadResult::NotFound) {
        // Error real (permisos, E/S): 
        // no se trata como archivo nuevo y Document::loadFromFile garantiza no tocar 
        // el documento en este camino (ver Document.cpp).
        b.filename = oldFilename;
        setActionMessage((result == LoadResult::PermissionDenied)
                                  ? "Sin permisos de lectura: " + path
                                  : "No se pudo leer: " + path,
                         MessageKind::Error);
        return false;
    }
    b.syncSavedState();
    b.savedIdentity = (result == LoadResult::Success) ? captureIdentity(b.filename) : Buffer::FileIdentity{};
    b.cursor.line = 0;
    b.cursor.col = 0;
    invalidateWrapIndex();
    resetPreferredVisualColumn();
    b.selection.reset();
    b.selectAllActive = false;
    b.selectAllPrevious.reset();
    if (oldFilename != b.filename) unwatchFile(oldFilename);
    watchFile(b.filename);
    state_ = State::Navegacion;
    setStatusMessage("");
    if (result == LoadResult::NotFound) {
        setActionMessage("Archivo nuevo: " + path, MessageKind::Success);
    }
    restoreConfigWarning();
    // El buffer activo quedo con esta ruta: reevaluar avisos de contexto.
    refreshPermanentMessage();
    // Inspeccionar Git tras cargar (ruta nueva o existente).
    requestInspection(b.id, b.filename, true);
    return result == LoadResult::Success;
}

void Editor::resize(const platform::WindowSize& size) {
    if (size.rows <= 0 || size.cols <= 0) return;

    // Los run loops (TTY y GUI) invocan resize() DIRECTAMENTE, sin pasar
    // por handleEvent(): el sello de alli no corre. Como ademas clamp-ea
    // el cursor de todos los buffers, cualquier corrida de tipeo abierta
    // queda sellada.
    sealTypingGroups();

    currentRows_ = size.rows;
    currentCols_ = size.cols;
    for (int i = 0; i < buffers.count(); ++i) {
        syncViewportSize(buffers.at(i));
        buffers.at(i).cursor.clampToLine(buffers.at(i).document);
    }
    // Sin invalidateCache: 
    // el diff del backend detecta el cambio de geometría solo y rebuilda; 
    // un resize al mismo tamaño conserva el fast path.
}

void Editor::resize(int rows, int cols) {
    resize(platform::WindowSize{rows, cols, 0, 0, 0, 0});
}

void Editor::syncViewportSize(Buffer& b) {
    BufferManager::fitViewport(b, currentRows_, currentCols_);
}

void Editor::sealTypingGroups() {
    coalescingTyping_ = false;
    typingRun_ = false;
}

void Editor::createBuffer() {
    sealTypingGroups();
    invalidateWrapIndex();
    resetPreferredVisualColumn();
    const int rows = currentRows_, cols = currentCols_;
    // El nuevo buffer se vuelve activo y pasa al frente de la MRU
    // automaticamente en BufferManager::createBuffer.
    const int idx = buffers.createBuffer(rows, cols);
    renderer_->invalidateCache();
    setActionMessage("Buffer nuevo: " + buffers.at(idx).unnamedName, MessageKind::Success);
    // Buffer sin nombre: reevaluar (apenas puede activar el aviso de root).
    refreshPermanentMessage();
}

void Editor::closeActiveBuffer(bool force) {
    sealTypingGroups();
    invalidateWrapIndex();
    resetPreferredVisualColumn();
    Buffer& cur = active();
    std::string oldPath = cur.filename;
    const int closedId = cur.id;
    const int rows = currentRows_, cols = currentCols_;
    auto cr = buffers.closeActive(rows, cols, force);
    if (cr != CloseResult::ModifiedBlocked) {
        unwatchFile(oldPath);
        // El buffer se cerró o reinició de verdad: borrar su estado Git.
        // En ModifiedBlocked el buffer sigue abierto y debe conservar marcas
        // y rama, así que ni el estado ni el cache del servicio se tocan.
        gitStates_.erase(closedId);
        if (gitInspector_ && !oldPath.empty())
            gitInspector_->forget(oldPath);
    }
    
    switch (cr) {
        case CloseResult::ModifiedBlocked:
            setActionMessage("Buffer modificado: guarda con Ctrl+K s o restaura.", MessageKind::Warning);
            state_ = priorState_;
            break;
        case CloseResult::ResetLast:
            setActionMessage("Buffer reiniciado: " + active().unnamedName);
            state_ = State::Navegacion;
            renderer_->invalidateCache();
            // El buffer quedo sin archivo: reevaluar el aviso de contexto.
            refreshPermanentMessage();
            break;
        case CloseResult::Removed: {
            // closeActive() 
            // ya dejo activo el frente de la MRU (el buffer anterior). 
            // Reconciliamos el modo con su seleccion.
            const bool hasSelection = buffers.activateMruPosition(0);
            state_ = hasSelection ? State::Seleccion : State::Navegacion;
            renderer_->invalidateCache();
            // El buffer que pasa a estar visible pudo haber quedado con
            // marcas basadas en un HEAD viejo (p. ej. commit externo hecho
            // mientras estaba en segundo plano). Al cerrar el actual hay que
            // reinspeccionarlo aunque su último resultado sea reciente.
            refreshGitForActiveBuffer(true);
            setActionMessage("Buffer cerrado. Activo: " + active().displayName());
            // El activo es otro buffer: su contexto (permisos, binario) manda.
            refreshPermanentMessage();
            break;
        }
    }
}

// 'w' / Ctrl+W dentro del selector de buffers: cierra el buffer bajo
// el cursor de la lista (orden MRU), que no es necesariamente el activo
// El selector solo se abre con dos o mas buffers, 
// asi que tras cerrar siempre queda al menos uno:
void Editor::closeBufferFromSelector(bool force) {
    sealTypingGroups();
    invalidateWrapIndex();
    resetPreferredVisualColumn();

    const int pos = bufferSelectorIndex_;
    // Datos del objetivo ANTES de cerrarlo: la referencia muere con el
    // erase y el watcher/estado Git se liberan por path e id.
    Buffer& target = buffers.atMruPosition(pos);
    std::string oldPath = target.filename;
    const int closedId = target.id;
    const bool wasActive = (target.id == buffers.active().id);

    const CloseResult cr = buffers.closeMruPosition(pos, force);
    if (cr == CloseResult::ModifiedBlocked) {
        setActionMessage("Buffer modificado: guarda con Ctrl+K s o restaura.", MessageKind::Warning);
        return;  // se sigue en el selector: lista y activo no cambian
    }

    // El buffer se cerro de verdad: liberar su watcher y su estado Git.
    unwatchFile(oldPath);
    gitStates_.erase(closedId);
    if (gitInspector_ && !oldPath.empty())
        gitInspector_->forget(oldPath);
    renderer_->invalidateCache();

    if (buffers.count() > 1) {
        // Quedan dos o mas: el selector sigue abierto.
        // El cursor puede haber quedado pasado el final de la lista acortada.
        if (bufferSelectorIndex_ >= buffers.count())
            bufferSelectorIndex_ = buffers.count() - 1;
        // Si se cerro el activo, el nuevo frente MRU pudo quedar con
        // marcas basadas en un HEAD viejo: reinspeccionar.
        if (wasActive) {
            refreshGitForActiveBuffer(true);
            // ESC en el selector restaura priorState_: hay que reconciliarlo
            // con la seleccion del nuevo buffer activo (Seleccion si hay
            // rango no vacio, Navegacion si no), sino cancelar puede dejar
            // el modo inconsistente con la seleccion. El estado visible
            // sigue siendo BufferSelector.
            priorState_ = buffers.activateMruPosition(0)
                              ? State::Seleccion
                              : State::Navegacion;
        }
        setActionMessage("Buffer cerrado. Activo: " + active().displayName());
        // El activo pudo cambiar de buffer: reevaluar su contexto.
        refreshPermanentMessage();
        return;
    }

    // Queda un unico buffer: salir del selector y transicionar a el
    // (el unico archivo abierto), como haria Enter sobre su fila.
    const bool hasSelection = buffers.activateMruPosition(0);
    state_ = hasSelection ? State::Seleccion : State::Navegacion;
    refreshGitForActiveBuffer(true);
    setActionMessage("Buffer cerrado. Activo: " + active().displayName());
    // El activo es el buffer que sobrevivio: reevaluar su contexto.
    refreshPermanentMessage();
}

void Editor::refreshGitForActiveBuffer(bool force) {
    if (!gitInspector_) return;
    Buffer& b = active();
    if (b.filename.empty()) return;
    auto now = std::chrono::steady_clock::now();
    auto it = gitStates_.find(b.id);
    // (Re)inspeccionar si no hay estado, cambió la ruta, el estado aplicado
    // es muy antiguo o el llamador exige refresco inmediato (cierre de un
    // buffer que deja visible a otro con marcas potencialmente obsoletas).
    const bool needInspect = force ||
        it == gitStates_.end() ||
        it->second.inspectedPath != b.filename ||
        now - it->second.lastApplied >= kGitActivationMaxAge;
    if (needInspect)
        requestInspection(b.id, b.filename, true);
}

void Editor::activateBuffer(int idx) {
    sealTypingGroups();
    invalidateWrapIndex();
    resetPreferredVisualColumn();
    const bool hasSelection = buffers.activateIndex(idx);
    state_ = hasSelection ? State::Seleccion : State::Navegacion;
    setStatusMessage("");
    // El buffer activo es otro: su contexto (permisos, binario) manda ahora.
    refreshPermanentMessage();
    renderer_->invalidateCache();
    refreshGitForActiveBuffer(false);
}

void Editor::activateBufferAtMruPosition(int pos) {
    sealTypingGroups();
    invalidateWrapIndex();
    resetPreferredVisualColumn();
    const bool hasSelection = buffers.activateMruPosition(pos);
    state_ = hasSelection ? State::Seleccion : State::Navegacion;
    setStatusMessage("");
    // El buffer activo es otro: su contexto (permisos, binario) manda ahora.
    refreshPermanentMessage();
    renderer_->invalidateCache();
    refreshGitForActiveBuffer(false);
}

void Editor::switchToPreviousBuffer() {
    if (buffers.count() <= 1) {
        setActionMessage("No hay buffer anterior.", MessageKind::Warning);
        state_ = priorState_;  // Restaurar estado previo al entrar en Prefix
        return;
    }

    // La MRU ya expresa el toggle: activar la posicion 1 promueve ese
    // buffer al frente y deja el actual como nuevo "anterior".
    activateBufferAtMruPosition(buffers.previousMruPosition());
    setActionMessage("Buffer anterior: " + active().displayName());
}

std::vector<std::string> Editor::bufferNames() const {
    return buffers.mruNames();
}

void Editor::clearExpiredMessages(
    std::chrono::steady_clock::time_point now) {
    clearExpiredActionMessage(now);
}

bool Editor::hasClipboardPending() const {
    return clipboard_ && clipboard_->hasPending();
}

void Editor::processClipboardEvents() {
    if (clipboard_) clipboard_->processEvents();
}

int Editor::clipboardFd() const {
    return clipboard_ ? clipboard_->fd() : -1;
}

int Editor::watcherFd() const {
    return watcher_ ? watcher_->fd() : -1;
}

void Editor::pollWatcherEvents() {
    if (!watcher_) return;
    watcher_->pollEvents([this](const FileChangeEvent& ev) {
        handleFileChange(ev);
    });
}

void Editor::pollExternalEvents() {
    processClipboardEvents();
    pollWatcherEvents();
}

// ---------------------------------------------------------------------------
// Git: estado por buffer, inspección asíncrona, debounce y polling.
// ---------------------------------------------------------------------------

Editor::GitBufferState& Editor::gitStateFor(int token) {
    return gitStates_[token];
}

const Editor::GitBufferState* Editor::gitStateFor(int token) const {
    auto it = gitStates_.find(token);
    if (it == gitStates_.end()) return nullptr;
    return &it->second;
}

void Editor::setGitInspectorForTesting(std::unique_ptr<IGitInspector> inspector) {
    gitInspector_ = std::move(inspector);
}

void Editor::setGitStatusServiceForTesting(std::unique_ptr<IGitService> service) {
    gitStatusService_ = std::move(service);
}

void Editor::enableGitIntegration() {
    // Cada dependencia tiene su propia condición de inicialización: un
    // inspector inyectado antes (setGitInspectorForTesting) no debe dejar sin
    // servicio a la lista de cambios. Idempotente: llamarlo dos veces no
    // duplica ninguna de las dos.
    if (!gitInspector_)
        gitInspector_ = std::make_unique<AsyncGitInspector>(makeCliGitService());
    // Servicio dedicado a la consulta síncrona de `git status` (Ctrl+K g):
    // instancia propia del hilo de UI. La del worker no se comparte (su cache
    // solo lo toca el worker).
    if (!gitStatusService_)
        gitStatusService_ = makeCliGitService();
}

int Editor::gitMarkerColsFor(int, const std::string&) const {
    // La geometría no depende del estado Git: reservar siempre la columna
    // evita que el contenido se desplace al cambiar de buffer o de marcas.
    return kGutterGitMarkerCols;
}

int Editor::activeGitMarkerCols() const {
    const Buffer& b = active();
    return gitMarkerColsFor(b.id, b.filename);
}

GutterMetrics Editor::activeGutterMetrics(int width) const {
    const Buffer& b = active();
    return gutterMetrics(b.document.lineCount(), width,
                         gitMarkerColsFor(b.id, b.filename));
}

int Editor::gitEventFd() const {
    return gitInspector_ ? gitInspector_->wakeFd() : -1;
}

bool Editor::drainGitResults() { return drainGitInspector(); }

void Editor::refreshGitOnFocus() {
    if (!gitInspector_ || buffers.count() == 0) return;
    const Buffer& b = active();
    if (b.filename.empty() || isDirectory(b.filename)) return;
    requestInspection(b.id, b.filename, true);
}

void Editor::requestInspection(int token, const std::string& path, bool force) {
    if (!gitInspector_ || path.empty()) return;
    auto& st = gitStateFor(token);
    if (!st.inspectedPath.empty() && st.inspectedPath != path) {
        // SaveAs/Rename/reapertura en el mismo buffer: el estado anterior no
        // describe el nuevo archivo. No conservar rama, baseline ni marcas
        // mientras llega la inspección asíncrona de la nueva ruta.
        const auto nextPoll = st.nextPoll;
        st = GitBufferState{};
        st.nextPoll = nextPoll;
        renderer_->invalidateCache();
    }
    // Generación global monotónica (no por buffer): si el estado se borra al
    // cerrar/reiniciar un buffer y luego se reutiliza el id o se reabre la
    // misma ruta, un resultado pendiente de la inspección anterior nunca
    // coincide con la nueva generación (evita el ABA token+path+generation).
    st.requestedGeneration = ++gitRequestGeneration_;
    st.everChecked = true;
    if (force) {
        // Una inspección forzada (abrir/guardar/renombrar) no debe disparar
        // además el polling periódico inmediatamente después.
        st.nextPoll = std::chrono::steady_clock::now() + kGitPollInterval;
    }
    gitInspector_->request(token, path, st.requestedGeneration);
}

bool Editor::drainGitInspector() {
    if (!gitInspector_) return false;
    bool changed = false;
    for (const auto& result : gitInspector_->takeCompleted()) {
        if (applyGitResult(result)) changed = true;
    }
    return changed;
}

// DocLines: líneas del documento como vector de strings (helper local).
// Solo se llama después de comprobar los presupuestos de líneas y bytes.
static std::vector<std::string> docLines(const Document& doc) {
    std::vector<std::string> out;
    out.reserve(static_cast<size_t>(doc.lineCount()));
    for (int l = 0; l < doc.lineCount(); ++l)
        out.push_back(doc.lineAt(l));
    return out;
}

// Mismo coste aproximado que GitMarksBuilder: contenido + separador por línea.
// Se recorren las strings ya existentes, sin copiarlas, y se corta al superar
// el límite. Así una línea gigante no se duplica antes de descartar el diff.
static bool documentExceedsByteBudget(const Document& doc, size_t limit) {
    size_t total = 0;
    for (int l = 0; l < doc.lineCount(); ++l) {
        total += doc.lineAt(l).size() + 1;
        if (total > limit) return true;
    }
    return false;
}

// markNewFileAdded: archivo nuevo sin baseline en HEAD (trackeado solo en el
// índice, o todavía no trackeado) se pinta entero de verde (Added). No necesita
// copiar el contenido: las marcas solo dependen de la cantidad de líneas.
// `tracked` refleja el estado real del archivo; la columna del gutter no
// depende de él sino de hasChanges (ver GitMarks::markersVisible).
static void markNewFileAdded(GitMarks& marks, size_t lineCount,
                             uint64_t epoch, bool tracked) {
    marks.tracked = tracked;
    marks.epoch = epoch;
    marks.lines.assign(lineCount, GitLineMark::Added);
    marks.deletionBefore.assign(lineCount + 1, 0);
    marks.hasChanges = lineCount > 0;
}

// Recalcula las marcas contra el baseline ya inspeccionado (sin ejecutar
// Git). Punto único para los tres casos: trackeado con blob, archivo nuevo
// sin baseline (índice o untracked no ignorado) y sin marcas.
void Editor::recomputeGitMarks(GitBufferState& st, const Document& doc) {
    const GitDiffLimits limits;
    // Aplicar el presupuesto de bytes ANTES de docLines(): copiar primero y
    // rechazar después permitiría duplicar en memoria una línea enorme.
    if (documentExceedsByteBudget(doc, limits.maxBaselineBytes)) {
        st.marks = GitMarks{};
        st.hasChanges = false;
        return;
    }

    const size_t lineCount = static_cast<size_t>(std::max(0, doc.lineCount()));
    const bool nonEmpty = lineCount > 0;
    if (st.tracked && st.headLines) {
        // El builder repetiría este rechazo después de la copia. Adelantarlo
        // evita materializar un documento que no puede entrar al diff. Usa el
        // mismo modelo de "efectivamente vacío" para no cambiar sus límites.
        const bool baseEmpty =
            !st.hasHeadBlob || st.headLines->empty() ||
            (st.headLines->size() == 1 && st.headLines->front().empty());
        const bool curEmpty =
            lineCount == 0 || (lineCount == 1 && doc.lineAt(0).empty());
        const size_t baseCount = baseEmpty ? 0 : st.headLines->size();
        const size_t curCount = curEmpty ? 0 : lineCount;
        if (baseCount + curCount >
            static_cast<size_t>(std::max(0, limits.maxLines))) {
            st.marks = GitMarks{};
        } else {
            const std::vector<std::string> current = docLines(doc);
            st.marks = buildGitMarks(current, *st.headLines, st.hasHeadBlob,
                                     st.marksSupported, st.marks.epoch);
        }
    } else if (st.tracked && !st.hasHeadBlob && st.marksSupported && nonEmpty) {
        // Solo un archivo nuevo en el índice (no hay blob de HEAD) se pinta
        // entero verde. `headLines == nullptr` con `hasHeadBlob == true`
        // significa que el blob no se pudo leer: no se inventan marcas.
        markNewFileAdded(st.marks, lineCount, st.marks.epoch, /*tracked=*/true);
    } else if (!st.tracked && !st.ignored && st.marksSupported && nonEmpty) {
        markNewFileAdded(st.marks, lineCount, st.marks.epoch, /*tracked=*/false);
    } else {
        st.marks = GitMarks{};
    }
    st.hasChanges = st.marks.hasChanges;
}

bool Editor::applyGitResult(const GitInspectResult& result) {
    auto it = gitStates_.find(result.token);
    if (it == gitStates_.end()) return false;  // buffer ya cerrado
    Editor::GitBufferState& st = it->second;
    Buffer* b = nullptr;
    for (int i = 0; i < buffers.count(); ++i) {
        if (buffers.at(i).id == result.token) { b = &buffers.at(i); break; }
    }
    if (!b) return false;

    // Estado render-visible previo (para decidir si invalidar renderer).
    const bool prevTracked = st.tracked;
    const bool prevIgnored = st.ignored;
    const bool prevHasChanges = st.hasChanges;
    const std::string prevBranch = st.branch;
    const std::string prevHeadOid = st.headOid;
    const bool prevMarkersVisible = st.marks.markersVisible();
    const uint64_t prevEpoch = st.marks.epoch;
    const bool prevTrackedMarks = st.marks.tracked;
    const GitMarks prevMarks = st.marks;
    // El plazo de polling no forma parte del estado visible: preservarlo
    // cuando se reinicia el estado (cambio de ruta o resultado no trackeado)
    // evita que tick() re-solicite una inspección inmediata en bucle.
    const auto prevNextPoll = st.nextPoll;

    // Descartar resultado viejo (ruta o generación no coinciden).
    if (result.path != b->filename) return false;
    if (result.generation != st.requestedGeneration) return false;
    st.appliedGeneration = result.generation;

    const bool kindTracked = (result.info.kind == GitKind::Tracked);
    bool renderChanged = false;

    if (kindTracked) {
        // Si cambió de path, limpiar estado previo para no mezclar archivos.
        if (st.inspectedPath != result.path) {
            const uint64_t savedGen = st.requestedGeneration;
            st = GitBufferState{};
            st.requestedGeneration = savedGen;
            st.nextPoll = prevNextPoll;
            st.everChecked = true;
        }
        st.root = result.info.root;
        st.branch = result.info.branch;
        st.headOid = result.info.headOid;
        st.hasHeadCommit = result.info.hasHeadCommit;
        st.inIndex = result.info.inIndex;
        st.hasHeadBlob = result.info.hasHeadBlob;
        st.marksSupported = result.info.marksSupported;
        st.skipReason = result.info.skipReason;
        st.headLines = result.info.headLines;
        st.tracked = true;
        st.ignored = result.info.ignored;
        st.inspectedPath = result.path;
        st.lastApplied = std::chrono::steady_clock::now();

        // Recalcular marcas contra el documento actual (sin ejecutar Git).
        // Si no hay baseline en HEAD (archivo nuevo en índice) o el archivo
        // todavía no está trackeado, recomputeGitMarks lo pinta entero verde.
        const uint64_t docVersion = b->document.version();
        recomputeGitMarks(st, b->document);
        st.marksDocVersion = docVersion;
        // Las marcas ya se recalcularon contra el documento actual: no hay
        // una edición pendiente que deba entrar en debounce.
        st.observedDocVersion = docVersion;
        st.debounceActive = false;
    } else {
        // Untracked / NotRepository / Unavailable sin path previo.
        if (result.info.kind == GitKind::Unavailable &&
            st.inspectedPath == result.path && st.everChecked) {
            // Error temporal: conservar último estado válido de esta ruta.
            // No tocar tracked/ignored/hasChanges/marks: el renderer sigue
            // mostrando lo último válido hasta que Git se recupere.
            st.lastApplied = std::chrono::steady_clock::now();
        } else {
            st = GitBufferState{};
            st.nextPoll = prevNextPoll;
            st.everChecked = true;
            st.inspectedPath = result.path;
            st.lastApplied = std::chrono::steady_clock::now();
            st.tracked = (result.info.kind == GitKind::Tracked);
            st.ignored = result.info.ignored;
            st.marksSupported = result.info.marksSupported;
            st.branch = result.info.branch;
            st.root = result.info.root;

            // Untracked no ignorado en un repo válido: todas las líneas
            // verdes (Added). NotRepository/Unavailable/ignorado: sin marcas.
            recomputeGitMarks(st, b->document);
            st.marksDocVersion = UINT64_MAX;
            st.observedDocVersion = b->document.version();
            st.debounceActive = false;
        }
    }

    // Detectar cambios que afectan al render y actualizar el epoch.
    // El epoch es responsabilidad de Editor: se incrementa cuando cambian
    // branch, headOid, tracked, ignored, hasChanges o el patrón de marcas,
    // para que TTY y GUI fuercen un rebuild total de sus caches diferenciales.
    // `ignored` también decide si la rama se muestra en el StatusBar.
    if (st.tracked != prevTracked || st.ignored != prevIgnored ||
        st.hasChanges != prevHasChanges ||
        st.branch != prevBranch || st.headOid != prevHeadOid ||
        st.marks.markersVisible() != prevMarkersVisible ||
        st.marks.tracked != prevTrackedMarks ||
        st.marks.lines != prevMarks.lines ||
        st.marks.deletionBefore != prevMarks.deletionBefore) {
        renderChanged = true;
        st.marks.epoch = prevEpoch + 1;
    }

    if (renderChanged) {
        renderer_->invalidateCache();
    }
    return renderChanged;
}

void Editor::maybeRequestPoll(int token, const std::string& path,
                              std::chrono::steady_clock::time_point now) {
    if (!gitInspector_) return;
    auto it = gitStates_.find(token);
    if (it == gitStates_.end()) return;
    Editor::GitBufferState& st = it->second;
    if (st.nextPoll > now) return;
    st.nextPoll = now + kGitPollInterval;
    requestInspection(token, path, false);
}


bool Editor::requestQuit(bool force) {
    if (!force) {
        bool anyModified = false;
        for (int i = 0; i < buffers.count(); ++i) {
            if (buffers.at(i).modified) { anyModified = true; break; }
        }
        if (anyModified) {
            if (state_ == State::Prefix) state_ = priorState_;
            setActionMessage("Hay archivos sin guardar", MessageKind::Warning);
            return false;
        }
    }
    running_ = false;
    return true;
}

Editor::CursorViewSnapshot Editor::cursorViewSnapshot() const {
    const Buffer& b = active();
    return {b.id, b.cursor.line, b.cursor.col, b.viewport.top, state_};
}

bool Editor::consumeSuspendRequest() {
    if (!suspendRequested_) return false;
    suspendRequested_ = false;
    return true;
}

static int msUntil(std::chrono::steady_clock::time_point now,std::chrono::steady_clock::time_point target) {
    const auto remaining = target - now;
    const long ms = std::chrono::duration_cast<std::chrono::milliseconds>(remaining).count();
    return ms <= 0 ? 0 : static_cast<int>(std::min<long>(ms, INT_MAX));
}

// Ruta es un directorio (defensa: no inspeccionar directorios).
static bool isDirectoryPath(const std::string& path);

void Editor::tick(std::chrono::steady_clock::time_point now) {
    clearExpiredActionMessage(now);
    tickMouseAutoscroll(now);

    // ---- Git: debounce, polling y drenado de resultados del inspector ----
    Buffer* activeBuf = nullptr;
    int activeToken = -1;
    if (buffers.count() > 0) {
        activeBuf = &buffers.active();
        activeToken = activeBuf->id;
    }

    // Drenar resultados pendientes del inspector (aplica marcas/rama).
    drainGitInspector();

    // Solo archivos regulares con nombre tienen estado Git. Los buffers
    // anónimos o directorios no deben crear un estado que después dispare
    // polling sin sentido.
    GitBufferState* st = nullptr;
    const bool validPath = activeBuf && !activeBuf->filename.empty() &&
                           !isDirectoryPath(activeBuf->filename);
    if (activeToken >= 0 && validPath)
        st = &gitStateFor(activeToken);

    if (st && gitInspector_ && activeBuf) {
        // Debounce: reiniciar plazo en cada nueva versión del documento.
        const uint64_t v = activeBuf->document.version();
        if (v != st->observedDocVersion) {
            st->observedDocVersion = v;
            st->debounceDeadline = now + kGitDebounce;
            if (!st->debounceActive) {
                st->debounceActive = true;
                st->firstDirtyAt = now;
            }
        }

        const bool due =
            st->debounceActive &&
            (now >= st->debounceDeadline ||
             now - st->firstDirtyAt >= kGitMaxLatency);

        if (due && st->marksDocVersion != v) {
            if (st->inspectedPath != activeBuf->filename) {
                // Todavía no hay baseline de esta ruta (SaveAs/Rename o primera
                // apertura). No recalcular el documento nuevo contra el estado
                // anterior: la inspección en vuelo rehará las marcas al llegar.
                st->marksDocVersion = v;
                st->debounceActive = false;
            } else {
                // Recalcular marcas contra el baseline actual (sin ejecutar Git).
                // recomputeGitMarks cubre tracked con HEAD, archivo nuevo en el
                // índice y untracked no ignorado (todo verde).
                const GitMarks prevMarks = st->marks;
                recomputeGitMarks(*st, activeBuf->document);
                st->marksDocVersion = v;
                st->debounceActive = false;
                // Si el patrón de marcas cambió (líneas añadidas/modificadas/
                // borradas en distinto patrón), incrementar el epoch para forzar
                // rebuild total en los caches diferenciales de TTY y GUI.
                if (st->marks.lines != prevMarks.lines ||
                    st->marks.deletionBefore != prevMarks.deletionBefore) {
                    st->marks.epoch = prevMarks.epoch + 1;
                    renderer_->invalidateCache();
                }
            }
        }

        // Polling obligatorio: inspeccionar aunque no haya eventos.
        maybeRequestPoll(activeToken, activeBuf->filename, now);
    }
}

// Ruta es un directorio (defensa: no inspeccionar directorios).
static bool isDirectoryPath(const std::string& path) {
    if (path.empty()) return true;
    std::error_code ec;
    return std::filesystem::is_directory(path, ec);
}

int Editor::nextTimeoutMs(std::chrono::steady_clock::time_point now) const {
    int waitMs = -1;
    if (hasClipboardPending()) waitMs = 20;
    if (statusMessage_.expiry) {
        int msgMs = msUntil(now, *statusMessage_.expiry);
        if (waitMs < 0) waitMs = msgMs;
        else waitMs = std::min(waitMs, msgMs);
    }
    if (mouseAutoscrollActive()) {
        const auto target =
            mouseAutoscrollLastStep_ + kMouseAutoscrollInterval;
        int tickMs = msUntil(now, target);
        if (waitMs < 0) waitMs = tickMs;
        else waitMs = std::min(waitMs, tickMs);
    }

    // ---- Git: próximos plazos ----
    if (gitInspector_) {
        // Resultados listos: hay que drenar YA (no esperar al polling).
        if (gitInspector_->hasCompletedResults()) {
            return 0;
        }
        // 25 ms mientras el inspector esté ocupado (procesando o con
        // solicitudes pendientes).
        if (gitInspector_->busy()) {
            int busyMs = static_cast<int>(kGitBusyPollMs);
            if (waitMs < 0) waitMs = busyMs;
            else waitMs = std::min(waitMs, busyMs);
        }
        if (buffers.count() > 0) {
            const Buffer& b = buffers.active();
            const bool validPath =
                !b.filename.empty() && !isDirectoryPath(b.filename);
            if (validPath) {
                const GitBufferState* st = gitStateFor(b.id);
                if (st) {
                    // Debounce deadline del buffer activo.
                    if (st->debounceActive) {
                        int dbMs = msUntil(now, st->debounceDeadline);
                        if (waitMs < 0) waitMs = dbMs;
                        else waitMs = std::min(waitMs, dbMs);
                    }
                    // Próximo poll (si ya venció, tick debe correr ya).
                    int plMs =
                        st->nextPoll > now ? msUntil(now, st->nextPoll) : 0;
                    if (waitMs < 0) waitMs = plMs;
                    else waitMs = std::min(waitMs, plMs);
                } else {
                    // Sin estado todavía (p. ej. abierto desde el explorador):
                    // dejar que tick() cree el estado y solicite la inspección.
                    waitMs = 0;
                }
            }
        }
    }

    return waitMs;
}

void Editor::invalidateScreen() {
    renderer_->invalidateCache();
}

void Editor::renderFrame() {
    Buffer& b = active();
    // Transición modal: 
    // invalida el diff al entrar Y al salir (una sola vez por transición, no por frame). 
    // Adentro del modal el cache ya está invalidado y ningún camino lo revalida; 
    // al salir, el primer frame del editor es rebuild total.
    const bool isModal = (state_ == State::BufferSelector || state_ == State::GitStatusList || state_ == State::FileBrowser || state_ == State::SaveAsFileBrowser);
    if (isModal != wasModal_) {
        renderer_->invalidateCache();
        wasModal_ = isModal;
    }
    if (state_ == State::BufferSelector) {
        // Pantalla del selector: se dibuja la lista de buffers con la
        // barra MULTIBUFFER al final, manteniendo el aspecto del editor.
        // Normaliza unicamente el offset al rango valido (sin tocar index_):
        // cubre cambios de cantidad de buffers o altura de ventana que
        // dejen bufferSelectorScroll_ fuera de rango.
        const int n = buffers.count();
        const int visible = std::max(1, b.viewport.height);
        const int maxScroll = std::max(0, n - visible);
        bufferSelectorScroll_ = std::clamp(bufferSelectorScroll_, 0, maxScroll);
        renderer_->renderBufferList(bufferNames(), bufferSelectorIndex_,
                                    bufferSelectorScroll_,
                                    b.viewport.width, b.viewport.height, sink());
    } else if (state_ == State::GitStatusList) {
        // Vista de cambios de git (Ctrl+K g): misma lista que el selector de
        // buffers (chrome propio: raíz del repo + etiqueta), con los archivos
        // que git status reporta como modificados. Mismo clamp defensivo de
        // scroll que el selector. A diferencia del selector, el MessageBar se
        // pinta (toMessageBar): la ayuda de entrada y los avisos de la vista
        // ("el archivo ya no existe") necesitan verse dentro del modo.
        const int n = static_cast<int>(gitStatusFiles_.size());
        const int visible = std::max(1, b.viewport.height);
        const int maxScroll = std::max(0, n - visible);
        gitStatusScroll_ = std::clamp(gitStatusScroll_, 0, maxScroll);
        renderer_->renderGitStatusList(gitStatusNames_, gitStatusIndex_,
                                       gitStatusScroll_, gitStatusRoot_,
                                       toMessageBar(statusMessage_),
                                       b.viewport.width, b.viewport.height, sink());
    } else if (state_ == State::FileBrowser) {
        // Nota: no se re-normaliza scroll_ desde index_ aca. El scroll movido
        // por el scrollbar (Editor::moveListScroll -> setViewportTop) es
        // autoritativo; clampScroll(index-based) lo re-imputir desde el
        // indice y romperia el drag del thumb. La navegacion (handlers) ya
        // llama clampScroll despues de cada movimiento.
        // DEUDA (Alcance 1): el vector adaptado se reconstruye por frame
        // (O(n) copias + 1 alloc). Aceptable fuera del camino critico y
        // consistente con bufferNames(); a futuro cachearlo en
        // FileBrowser::reload() o pasar una vista no propietaria al Renderer.
        // Normaliza unicamente el offset al rango valido (sin tocar index_):
        // cubre recargas del directorio con menos entradas o cambios de
        // altura de ventana que dejen scroll_ fuera de rango.
        fileBrowser.normalizeScroll(b.viewport.height);
        std::vector<FileListItem> items;
        items.reserve(fileBrowser.entries_.size());
        for (const FileBrowserEntry& e : fileBrowser.entries_)
            items.push_back(FileListItem{e.name, e.isDirectory});
        
        renderer_->renderFileList(items, fileBrowser.index_, fileBrowser.scroll_,
                                  fileBrowser.path_, toMessageBar(statusMessage_),
                                  b.viewport.width, b.viewport.height, sink());
    } else if (state_ == State::SaveAsFileBrowser) {
        // Nota: no se re-normaliza scroll_ desde index_ aca. El scroll movido
        // por el scrollbar (Editor::moveListScroll -> setViewportTop) es
        // autoritativo; clampScroll(index-based) lo re-imputir desde el
        // indice y romperia el drag del thumb. La navegacion (handlers) ya
        // llama clampScroll despues de cada movimiento.
        // Normaliza unicamente el offset al rango valido (sin tocar index_):
        // cubre recargas del directorio con menos entradas o cambios de
        // altura de ventana que dejen scroll_ fuera de rango.
        fileBrowser.normalizeScroll(b.viewport.height);
        std::vector<FileListItem> items;
        items.reserve(fileBrowser.entries_.size());
        for (const FileBrowserEntry& e : fileBrowser.entries_) 
            items.push_back(FileListItem{e.name, e.isDirectory});

        // El input vive en el MessageBar (debajo del StatusBar), como
        // el resto de los prompts modales ("Find: ..."): si hay un mensaje
        // activo se muestra el; si no, la linea de input con el nombre.
        // El cursor va al final del nombre, antes del sufijo.
        Message shown = statusMessage_;
        if (shown.text.empty()) {
            shown = Message{std::string(kHelpNombrar) + saveAsFileName_ + kHelpSaveAsSuffix,
                            MessageKind::Prompt, std::nullopt,
                            promptCursor(kHelpNombrar, saveAsFileName_),
                            promptBoldPrefix(kHelpNombrar)};
        }
        renderer_->renderSaveAsFileList(items,fileBrowser.index_, fileBrowser.scroll_,
                                        fileBrowser.path_, toMessageBar(shown),
                                        b.viewport.width, b.viewport.height, sink());
    } else {
        // Sincroniza lenguaje del cache con el buffer activo antes de bracket/render
        {
            // Idioma real del archivo (None => sin highlight): este caché es del renderer. 
            // Los brackets usan bracketCache_ propio (siempre Cpp); 
            // forzar Cpp acá reintroduciría el thrash de idioma con
            // Renderer::updateSyntaxLanguage (invalidateAll por frame).
            SyntaxLanguage lang = languageFromFilename(b.filename);

            if (b.syntaxCache.language() != lang) b.syntaxCache.setLanguage(lang);

            renderer_->setExternalSyntaxCache(&b.syntaxCache);
        }

        bool wrap = isWrapEnabledFor(*this, b);
        // Layout completo desde las dimensiones logicas del Editor (fuente
        // unica): computeLayout(currentRows_, currentCols_). Se calcula una
        // sola vez por frame y se reusa tanto para el ancho efectivo del
        // scroll horizontal (reserva del rail) como para el render: el
        // backend mide sobre el MISMO layout que pinta.
        const Layout layout = computeLayout(currentRows_, currentCols_);
        if (wrap) {
            // En wrap `viewport.top` es una LÍNEA LÓGICA. Forzar left=0 y
            // acotar top al rango de líneas del documento.
            b.viewport.left = 0;
            const int lineCount = b.document.lineCount();
            if (b.viewport.top < 0) b.viewport.top = 0;
            if (b.viewport.top > lineCount - 1)
                b.viewport.top = std::max(0, lineCount - 1);

            // Si el documento puede caber en el viewport, el índice cubre todo
            // el documento (ver ensure()) y maxTop() es exacto: recupera
            // top=0 cuando las filas visuales totales entran en la altura.
            if (b.viewport.height > 0 && b.viewport.height >= lineCount &&
                b.viewport.top > 0) {
                const softwrap::Index& full = wrapFor(this, b);
                const int mt = full.maxTop(b.viewport.top, b.viewport.height);
                if (b.viewport.top > mt) {
                    b.viewport.top = mt;
                    b.viewport.topOffset = 0;
                }
            }
        }

        // IMPORTANTE: scroll antes que bracket highlight.
        // Si no, tras un page/jump el cursor puede quedar fuera del rango de scan.
        // Scroll manual (scrollbar o rueda): si el viewport se desplazó
        // manualmente y el cursor NO ha cambiado de posición, NO seguir al
        // cursor. El sello persiste entre renders hasta que el cursor se
        // mueva (suppressScrollToCursor_ era de un solo render y el
        // viewport "saltaba" al cursor en el render siguiente).
        bool preserveManualViewport = false;
        if (b.manualScroll) {
            const bool cursorUnchanged =
                b.cursor.line == b.manualScrollCursor.line &&
                b.cursor.col  == b.manualScrollCursor.col;

            if (cursorUnchanged) {
                preserveManualViewport = true;
            } else {
                // El cursor se movió: volver a seguirlo en este mismo render.
                b.manualScroll = false;
            }
        }

        if (!preserveManualViewport) {
            // Aplicar la lógica existente de suppressScrollToCursor_
            // y, cuando corresponda, desplazar hacia el cursor.
            if (suppressScrollToCursor_) {
                suppressScrollToCursor_ = false;
            } else {
                if (wrap) {
                    const softwrap::Index& idx = wrapFor(this, b);
                    // Validar topOffset inmediatamente tras obtener el índice
                    // actualizado (puede haberse reconstruido por resize o
                    // edición que reduzca filas de la línea top). Hacerlo ANTES
                    // de cualquier uso de visualRowOf/firstRowOfViewport.
                    b.viewport.topOffset = idx.clampTopOffset(b.viewport.top,
                                                               b.viewport.topOffset);
                    const int contentH = b.viewport.height;
                    if (contentH > 0) {
                        if (!idx.coversLine(b.cursor.line)) {
                            // El cursor quedó fuera de la ventana (salto
                            // lejano): reubicar el top hacia el cursor antes de
                            // mapear. Arriba del viewport: top = cursor.line.
                            // Abajo: top = cursor.line - contentH + 1 (el cursor
                            // queda en la última fila visible).
                            int desiredTop = 0;
                            if (b.cursor.line < idx.firstLine())
                                desiredTop = b.cursor.line;
                            else
                                desiredTop = std::max(0, b.cursor.line - contentH + 1);
                            b.viewport.top = desiredTop;
                            b.viewport.topOffset = 0;
                        }
                        // `wrapFor` re-solicita la ventana (rebuild si el top
                        // cambió) y devuelve la misma instancia.
                        const softwrap::Index& idx2 = wrapFor(this, b);
                        const int curRow =
                            idx2.visualRowOf({b.cursor.line, b.cursor.col});
                        int topRow = idx2.firstRowOfViewport(b.viewport.top,
                                                             b.viewport.topOffset);
                        if (topRow < 0) topRow = 0;
                        const int rel = curRow - topRow;
                        if (rel < 0) {
                            // Cursor arriba de la vista: su línea pasa a ser
                            // la primera visible, offset 0.
                            b.viewport.top = b.cursor.line;
                            b.viewport.topOffset = 0;
                        } else if (rel >= contentH) {
                            // Cursor debajo de la vista.
                            if (b.cursor.line == b.viewport.top) {
                                // Misma línea lógica que top: ajustar
                                // topOffset para que el cursor quede en la
                                // última fila visible (scroll fino dentro de
                                // la línea larga).
                                const int firstOfLine =
                                    idx2.firstRowOfLine(b.cursor.line);
                                int newOffset = curRow - firstOfLine - contentH + 1;
                                b.viewport.topOffset =
                                    idx2.clampTopOffset(b.viewport.top, newOffset);
                            } else {
                                // Línea diferente: buscar la línea cuyo
                                // intervalo visual contenga `target` (la
                                // primera fila que permitiría al cursor
                                // quedar en la última fila visible). Si
                                // target cae dentro de una línea anterior,
                                // empezar ahí con el topOffset adecuado para
                                // mostrar contexto previo antes del cursor.
                                const int target = curRow - contentH + 1;
                                int l = b.cursor.line;
                                bool found = false;

                                // Buscar hacia atrás: ¿target cae dentro del
                                // rango visual de alguna línea anterior?
                                while (l > idx2.firstLine()) {
                                    const int prevFirst =
                                        idx2.firstRowOfLine(l - 1);
                                    const int prevRows =
                                        idx2.rowsInLine(l - 1);
                                    const int prevLast =
                                        prevFirst + prevRows - 1;

                                    if (target >= prevFirst &&
                                        target <= prevLast) {
                                        // target cae dentro de esta línea
                                        // anterior: empezar ahí.
                                        b.viewport.top = l - 1;
                                        b.viewport.topOffset =
                                            target - prevFirst;
                                        found = true;
                                        break;
                                    }

                                    if (target < prevFirst) {
                                        // target está antes de esta línea:
                                        // seguir buscando hacia atrás.
                                        --l;
                                    } else {
                                        // target está después de esta línea:
                                        // ninguna línea anterior puede
                                        // contenerlo.
                                        break;
                                    }
                                }

                                if (!found) {
                                    // No se encontró una línea que contenga
                                    // target: subir el top hasta que el
                                    // cursor quede en (o por encima de) la
                                    // última fila visible.
                                    while (l > idx2.firstLine() &&
                                           idx2.firstRowOfLine(l - 1) >=
                                               target)
                                        --l;
                                    b.viewport.top = l;
                                    if (l == b.cursor.line) {
                                        // La línea del cursor es la nueva
                                        // top: calcular offset para que el
                                        // cursor quede visible (última fila
                                        // visible de la línea larga).
                                        const int firstOfLine =
                                            idx2.firstRowOfLine(
                                                b.cursor.line);
                                        int newOffset =
                                            curRow - firstOfLine -
                                            contentH + 1;
                                        b.viewport.topOffset =
                                            idx2.clampTopOffset(
                                                b.viewport.top,
                                                newOffset);
                                    } else {
                                        b.viewport.topOffset = 0;
                                    }
                                }
                            }
                        }
                    }
                } else {
                    // Ancho efectivo: descuenta las columnas reservadas al
                    // scrollbar overlay (rail visible), para que el viewport
                    // se desplace justo cuando el cursor llega a la celda donde
                    // empieza el rail (antes: el cursor quedaba invisible bajo el
                    // overlay sin scroll).
                    b.viewport.scrollToCursor(
                        b.cursor,
                        b.document,
                        effectiveTextWidth(b, layout)
                    );
                }
            }
        }

        // Bracket highlight: viewport-acotado.
        if (bracketJumpPendingPreserve_) {
            refreshBracketAfterJump();
            bracketJumpPendingPreserve_ = false;
        } else {
            updateBracketHighlight();
        }

        std::optional<BracketPair> toRender =
            (state_ == State::Seleccion) ? std::nullopt : bracketPair_;

        // Garantiza que el índice de wrap corresponda a la versión actual del
        // documento antes de entregarlo al renderer
        // (tambien en el camino rápido de scroll vertical).
        const softwrap::Index& idx = wrapFor(this, b);
        if (wrap) {
            renderer_->setWrapIndex(&idx);
        } else {
            renderer_->setWrapIndex(nullptr);
        }

        // `layout` ya se calculó al inicio del frame (misma fuente unica
        // computeLayout(currentRows_, currentCols_)): se reusa para que la
        // reserva del scrollbar y el pintado no puedan divergir.
        const GitBufferState* gst = &gitStateFor(b.id);
        // Tras SaveAs/Rename puede llegar una inspección nueva más tarde. El
        // estado de otra ruta no debe prestarse al renderer ni un solo frame.
        const bool gitPathMatches = gst && gst->inspectedPath == b.filename;
        const GitMarks* gitMarks =
            (gitPathMatches && gst->marks.markersVisible()) ? &gst->marks : nullptr;
        const std::string gitBranch =
            (gitPathMatches && !gst->ignored) ? gst->branch : std::string{};

        // Modales: sin marcas ni rama.
        const bool isModal =
            (state_ == State::BufferSelector || state_ == State::GitStatusList ||
             state_ == State::FileBrowser || state_ == State::SaveAsFileBrowser);
        const GitMarks* modalMarks = isModal ? nullptr : gitMarks;
        const std::string& modalBranch = isModal ? std::string{} : gitBranch;

        renderer_->renderScreenDiff(
            b.document,
            b.cursor,
            b.viewport,
            b.filename,
            b.modified,
            // effectiveMessage(): el primer plano (accion/help/prompt) si
            // esta activo; si no, el permanente de contexto. Los modales de
            // arriba (selector/listas) conservan su propio mensaje.
            makeChromeRequest(effectiveMessage(), state_, modalBranch),
            sink(),
            b.selection,
            searchHighlight_,
            toRender,
            layout,
            modalMarks
        );

        renderer_->setExternalSyntaxCache(nullptr);
    }
}

std::optional<Position> Editor::resolveMouseDragPosition(CellPos cell) {
    Buffer& b = active();
    const Layout layout = computeLayout(currentRows_, currentCols_);
    const int h = layout.content.height;
    // Ancho de contenido EFECTIVO (layout.content.width menos la reserva del
    // rail): la misma area que el renderer pinta. Se usa para el gutter, el
    // clamp de dragEdgePosition y el limite de autoscroll horizontal. Antes se
    // mezclaba layout.content.width con textW (basado en viewport.width).
    const int totalW = effectiveContentWidth(b, layout);
    if (h <= 0 || totalW <= 0) return std::nullopt;

    const int relRow = cell.row - layout.content.row;
    const int relCol = cell.col - layout.content.col;
    // markerCols: reserva la columna del marcador Git cuando el buffer
    // activo tiene marcas visibles (trackeado con cambios, o nuevo no ignorado)
    // y el estado corresponde a la ruta actual.
    const int markerCols = gitMarkerColsFor(b.id, b.filename);
    const int gutterW = gutterWidth(b.document.lineCount(), totalW, markerCols);

    bool wrap = isWrapEnabledFor(b, markerCols);
    const softwrap::Index* idx = nullptr;
    int totalVisualRows = b.document.lineCount();
    int textW = 0;
    if (wrap) {
        idx = &wrapFor(this, b, markerCols);
        // En wrap `totalVisualRows` es la cantidad de filas visuales de la
        // ventana del índice; al EOF la ventana cubre el documento completo.
        totalVisualRows = idx->rowCount();
    } else {
        // Mismo ancho de contenido efectivo que el renderer pinta: gutter y
        // texto se derivan de totalW (una sola referencia geometrica).
        textW = textWidthForContentWidth(totalW, b.document.lineCount(), markerCols);
    }
    int maxTop = wrap ? idx->maxTop(b.viewport.top, h)
                      : std::max(0, totalVisualRows - h);

    // Intencion de autoscroll temporal (solo vertical, solo gesto de mouse:
    // unico llamador con gesto armado, mas el tick que re-ejecuta fuera).
    // Semantica ASIMETRICA, y hacia arriba deliberadamente distinta de
    // "estrictamente fuera":
    // - relRow == 0 ES contenido (primera fila visible), no fuera. Pero el
    //   fuera real hacia arriba (relRow < 0) no existe: la terminal reporta
    //   filas 0-based y el contenido arranca en la fila 0, asi que jamas
    //   llega relRow < 0. DECISION: tratar la primera fila como intencion
    //   de scroll-up, como sustituto del fuera inalcanzable. Consecuencia
    //   conocida y aceptada: un drag que termina justo en la primera fila
    //   scrollea (y arma el tick); con este reporte no hay forma de
    //   distinguir "seleccionar la primera fila" de "pedir scroll arriba".
    // - Hacia abajo el fuera real SI llega (chrome inferior: relRow >= h), asi
    //   que no hay sustituto: la ultima fila (h-1) es seleccion exacta,
    //   no intencion de scroll.
    // El resto del interior apaga de inmediato. Al armar (None -> intencion)
    // se fija lastStep = ahora: el primer paso lo da el tick tras el
    // intervalo, sin salto inmediato.
    {
        MouseAutoscrollDirection want = MouseAutoscrollDirection::None;
        if (relRow <= 0)
            want = MouseAutoscrollDirection::Up;
        else if (relRow >= h)
            want = MouseAutoscrollDirection::Down;
        if (want != MouseAutoscrollDirection::None) {
            if (mouseAutoscrollDirection_ == MouseAutoscrollDirection::None)
                mouseAutoscrollLastStep_ = std::chrono::steady_clock::now();
            mouseAutoscrollCell_ = cell;
        }
        mouseAutoscrollDirection_ = want;
    }

    // Fila `~` dentro del content (mas alla del EOF pero sin salir del
    // viewport): sin scroll, se extiende hasta EOF.
    const bool insideRows = relRow >= 0 && relRow < h;
    if (insideRows) {
        int visualRow = b.viewport.top + relRow;
        if (wrap) {
            int base = idx->firstRowOfViewport(b.viewport.top, b.viewport.topOffset);
            if (base < 0) return std::nullopt;
            visualRow = base + relRow;
        }
        const int totalRows = wrap ? idx->rowCount()
                                   : b.document.lineCount();
        if (visualRow >= totalRows) {
            // Más allá del EOF: el extremo de selección debe ser el EOF
            // lógico (después del último carácter), no la última celda que
            // devolvería positionAt() para un cursor/End.
            if (wrap) {
                return dragEofPosition(b.document);
            } else {
                return dragEdgePosition(relRow, relCol, b.viewport, b.document, h, totalW, markerCols);
            }
        }
    }

    // Fuera del contenido en vertical y ya en el limite: scroll imposible,
    // pero la intencion de seleccionar hacia el borde sigue siendo valida.
    // Se devuelve la posicion clampada al borde en lugar de caer en screenToCursor()
    // (nullopt). Solo activo durante seleccion por mouse: esta funcion solo
    // se llama desde handleMouseDrag con gesto armado (press previo valido).
    //
    // En soft-wrap, el desplazamiento por bordes usa scrollWrapVisual para
    // avanzar topOffset dentro de la línea actual antes de pasar a la
    // siguiente línea lógica. Así, una línea más alta que el viewport se
    // puede recorrer fila visual a fila visual en lugar de saltar de línea.
    if (relRow < 0 && b.viewport.top <= 0) {
        // Borde superior: fuera del contenido por arriba.
        if (wrap && idx) {
            // Intentar desplazar topOffset hacia arriba antes de rendirse.
            if (!scrollWrapVisual(-1)) {
                int base = idx->firstRowOfViewport(b.viewport.top,
                                                   b.viewport.topOffset);
                if (base < 0) base = 0;
                return idx->positionAt(b.document, base,
                                       std::max(0, relCol - gutterW));
            }
        } else {
            return dragEdgePosition(relRow, relCol, b.viewport, b.document,
                                    h, totalW, markerCols);
        }
    } else if (relRow >= h && b.viewport.top >= maxTop) {
        // Borde inferior: fuera del contenido por abajo (chrome).
        if (wrap && idx) {
            // Intentar desplazar topOffset hacia abajo antes de rendirse.
            if (!scrollWrapVisual(1)) {
                const int lastRow = idx->rowCount() - 1;
                const int visualCol = std::max(0, relCol - gutterW);
                const softwrap::VisualRow& row = idx->rowAt(lastRow);
                const int rowWidth = row.columnEnd - row.columnBegin;
                if (visualCol >= rowWidth) return dragEofPosition(b.document);
                return idx->positionAt(b.document, lastRow, visualCol);
            }
        } else {
            return dragEdgePosition(relRow, relCol, b.viewport, b.document,
                                    h, totalW, markerCols);
        }
    } else {
        // Autoscroll por bordes internos (1 línea / 1 celda por evento).
        // Asimetría deliberada: hacia arriba, la primera fila visible
        // (relRow == 0) cuenta como intención porque la terminal no reporta
        // filas sobre el contenido; hacia abajo, la última fila es exclusiva
        // (el fuera real es el chrome inferior, relRow >= h, ya tratado más
        // arriba). En wrap no hay scroll horizontal.
        if (wrap) {
            if (relRow <= 0) {
                scrollWrapVisual(-1);
            } else if (relRow >= h) {
                scrollWrapVisual(1);
            }
        } else {
            if (relRow <= 0 && b.viewport.top > 0) {
                b.viewport.top--;
            } else if (relRow >= h && b.viewport.top < maxTop) {
                b.viewport.top++;
            }
        }
    }
    if (!wrap) {
        if (relCol <= gutterW && b.viewport.left > 0) {
            b.viewport.left--;
            if (b.viewport.left < 0) b.viewport.left = 0;
        } else if (relCol >= gutterW + textW - 1 && textW > 0) {
            // Guard contra deriva infinita en lineas cortas: solo scroll a la
            // derecha si la linea borde tiene contenido oculto mas alla del
            // viewport (ancho visual > left + textW). El umbral usa el ancho
            // de contenido EFECTIVO (gutter + textW - 1 = ultima celda
            // utilizable con el rail visible), no el borde sin reservar: el
            // drag no debe scrollear hasta la celda que el scrollbar reserva.
            int probeLine = b.viewport.top +
                            std::min(std::max(relRow, 0), h - 1);
            if (probeLine < 0) probeLine = 0;
            if (probeLine >= b.document.lineCount()) probeLine = b.document.lineCount() - 1;
            const std::string& ls = b.document.lineAt(probeLine);
            const int visWidth = utf8::columnOf(ls, static_cast<int>(ls.size()));
            if (visWidth > b.viewport.left + textW) {
                b.viewport.left++;
            }
        }
    }

    // Tras scrollear, la posicion es el borde visible (mismo helper que
    // el camino tilde: una sola copia de la logica de columnas).
    if (wrap && idx) {
        const softwrap::Index& idx2 = wrapFor(this, b, markerCols);
        int visualRow = idx2.firstRowOfViewport(b.viewport.top, b.viewport.topOffset);
        if (visualRow < 0) visualRow = 0;
        visualRow += relRow;
        visualRow = std::clamp(visualRow, 0, std::max(0, idx2.rowCount() - 1));
        int visualCol = std::max(0, relCol - gutterW);
        return idx2.positionAt(b.document, visualRow, visualCol);
    }
    return dragEdgePosition(relRow, relCol, b.viewport, b.document, h,
                            totalW, markerCols);
}

void Editor::applyMouseDragPosition(const Position& pos) {
    Buffer& b = active();
    if (!mouseDragStarted_) {
        // Sin desplazamiento efectivo de texto 
        // (p. ej. dos celdas dentro del gutter o mas alla del fin de linea) 
        // el gesto sigue siendo un click
        if (dragAnchor_.has_value() && pos.line == dragAnchor_->line &&
            pos.col == dragAnchor_->col) {
            return;
        }
        
        // Primer drag efectivo: 
        // entra a Seleccion o reinicia el rango.
        if (pressState_ != State::Seleccion) {
            state_ = State::Seleccion;
            b.selectAllActive = false;
        } else {
            b.selection.reset();
            b.selectAllActive = false;
        }
        b.selection = Selection{dragAnchor_.value(), pos};
        b.cursor.line = pos.line;
        b.cursor.col = pos.col;
        b.cursor.clampToLine(b.document);
        resetPreferredVisualColumn();
        
        // La posicion ya viene normalizada por byteForColumn+alignStart
        // se re-sincroniza por seguridad tras el clamp.
        b.selection->position = {b.cursor.line, b.cursor.col};
        mouseDragStarted_ = true;
        return;
    }
    b.cursor.line = pos.line;
    b.cursor.col = pos.col;
    b.cursor.clampToLine(b.document);
    resetPreferredVisualColumn();
    if (b.selection.has_value())
        b.selection->position = {b.cursor.line, b.cursor.col};
    else
        b.selection = Selection{dragAnchor_.value(), {b.cursor.line, b.cursor.col}};
}

bool Editor::mouseAutoscrollActive() const {
    if (mouseAutoscrollDirection_ == MouseAutoscrollDirection::None)
        return false;
    if (!mouseGestureActive_ || !mouseDragStarted_) return false;
    if (state_ != State::Navegacion && state_ != State::Interaccion &&
        state_ != State::Seleccion)
        return false;
    if (!active().selection.has_value()) return false;
    return true;
}

bool Editor::tickMouseAutoscroll(
    std::chrono::steady_clock::time_point now) {
    if (!mouseAutoscrollActive()) return false;
    if (!mouseButtonPressedQuery_()) {
        // Suelta fuera de la ventana: el release nunca llega como evento y
        // solo el oraculo fisico lo detecta. Misma salida que un release
        // entregado (gesto cerrado, sin paso).
        mouseGestureActive_ = false;
        mouseDragStarted_ = false;
        mouseAutoscrollDirection_ = MouseAutoscrollDirection::None;
        return false;
    }
    if (now - mouseAutoscrollLastStep_ < kMouseAutoscrollInterval)
        return false;
    // Un paso: re-ejecuta el ultimo drag fuera (resolve scrollea como
    // maximo 1 linea, o sostiene el borde si ya esta en el limite). Sin
    // deuda acumulada: lastStep = ahora, no += intervalo.
    auto pos = resolveMouseDragPosition(mouseAutoscrollCell_);
    mouseAutoscrollLastStep_ = now;
    if (!pos.has_value()) return false;
    applyMouseDragPosition(*pos);
    return true;
}

std::optional<Selection> Editor::selectAllSelection() const {
    const Buffer& b = active();
    int last = b.document.lineCount() - 1;
    Position end{last, b.document.lineLength(last)};
    return Selection{{0, 0}, end};
}

bool Editor::hasSelection() const {
    const Buffer& b = active();
    return b.selection.has_value() && b.selection->anchor != b.selection->position;
}

std::optional<Normalized> Editor::selection() const {
    const Buffer& b = active();
    if (!b.selection.has_value()) return std::nullopt;
    return normalize(*b.selection);
}

void Editor::beginSelection() {
    Buffer& b = active();
    if (!b.selection.has_value()) {
        b.selection = Selection{};
        b.selection->anchor = {b.cursor.line, b.cursor.col};
        b.selection->position = {b.cursor.line, b.cursor.col};
    }
}

void Editor::updateSelectionPosition() {
    Buffer& b = active();
    if (b.selection.has_value()) {
        b.selection->position = {b.cursor.line, b.cursor.col};
    }
}

void Editor::applyPageCommand(int dir, int steps) {
    if (steps <= 0) return;
    Buffer& b = active();
    if (state_ == State::Seleccion && b.selectAllActive) return;
    if (state_ == State::Seleccion) {
        beginSelection();
        applyPageSteps(dir, steps);
        return;
    }
    if (state_ == State::Navegacion || state_ == State::Interaccion) {
        applyPageSteps(dir, steps);
    }
}

void Editor::applyPage(int dir) {
    applyPageSteps(dir, 1);
}

// Convierte una cantidad de páginas en un delta vertical sin desbordar int.
static int pageRowsDelta(int steps, int height, int dir) {
    std::int64_t rows = static_cast<std::int64_t>(steps) * height;
    if (dir < 0) rows = -rows;
    if (rows > INT_MAX) return INT_MAX;
    if (rows < INT_MIN) return INT_MIN;
    return static_cast<int>(rows);
}

void Editor::applyPageSteps(int dir, int steps) {
    if (steps <= 0 || dir == 0) return;
    dir = dir < 0 ? -1 : 1;
    Buffer& b = active();
    if (isWrapEnabledFor(*this, b)) {
        const softwrap::Index& idx = wrapFor(this, b);
        if (b.viewport.height <= 0) return;
        const int h = b.viewport.height;

        // Repag/AvPag navegan una PÁGINA DE FILAS VISUALES (viewport.height
        // filas), como el scroll vertical y el modo sin wrap. Con soft-wrap una
        // línea lógica puede ocupar varias filas.
        int topRow = idx.firstRowOfViewport(b.viewport.top, b.viewport.topOffset);
        if (topRow < 0) topRow = 0;
        // Fila relativa del cursor dentro de la pantalla (0..h-1). Si el cursor
        // quedó fuera (estado inconsistente previo al render), se acota.
        int rel = idx.visualRowOf({b.cursor.line, b.cursor.col}) - topRow;
        if (rel < 0) rel = 0;
        if (rel >= h) rel = h - 1;

        // Página es navegación vertical: conserva la columna preferida.
        const int prefVisualCol = preferredVisualCol_.value_or(
            visualColumnOf(idx, b.document, {b.cursor.line, b.cursor.col}));
        preferredVisualCol_ = prefVisualCol;

        const int originLine = b.viewport.top;
        const int originOffset = b.viewport.topOffset;
        int penultLine = originLine;
        int penultOffset = originOffset;
        if (steps > 1) {
            idx.resolveVisualScroll(b.document, originLine, originOffset,
                                    pageRowsDelta(steps - 1, h, dir), h,
                                    penultLine, penultOffset);
        }
        int newLine = penultLine;
        int newOffset = penultOffset;
        idx.resolveVisualScroll(b.document, penultLine, penultOffset,
                                pageRowsDelta(1, h, dir), h,
                                newLine, newOffset);
        const bool lastPageMoved = newLine != penultLine || newOffset != penultOffset;
        const bool scrolled = newLine != originLine || newOffset != originOffset;

        if (scrolled) {
            b.viewport.top = newLine;
            b.viewport.topOffset = newOffset;
            suppressScrollToCursor_ = true;
        }
        // El índice se reconstruye una única vez, ya en el destino.
        const softwrap::Index& idx2 = scrolled ? wrapFor(this, b) : idx;

        if (lastPageMoved) {
            // La última página desplazó la vista: conserva la fila relativa.
            int newTopRow = idx2.firstRowOfViewport(b.viewport.top,
                                                    b.viewport.topOffset);
            if (newTopRow < 0) newTopRow = 0;
            int targetRow = newTopRow + rel;
            const int maxRow = std::max(0, idx2.rowCount() - 1);
            if (targetRow > maxRow) targetRow = maxRow;
            Position target = idx2.positionAt(b.document, targetRow, prefVisualCol);
            b.cursor.line = target.line;
            b.cursor.col = target.col;
        } else {
            // La última página ya estaba en el borde: acceso rápido al extremo
            // visual, igual que el modo sin wrap.
            const int count = b.document.lineCount();
            const int lastLine = count - 1;
            const Position cur{b.cursor.line, b.cursor.col};
            if (dir > 0) {
                const bool atEnd = b.cursor.line == lastLine &&
                                   idx2.isInLastVisualRow(b.document, cur);
                if (!atEnd) {
                    Position target = idx2.positionAtLastRow(
                        b.document, lastLine, prefVisualCol);
                    b.cursor.line = target.line;
                    b.cursor.col = target.col;
                }
            } else {
                const bool atStart = b.cursor.line == 0 &&
                                     idx2.isInFirstVisualRow(b.document, cur);
                if (!atStart) {
                    Position target = idx2.positionAtFirstRow(
                        b.document, 0, prefVisualCol);
                    b.cursor.line = target.line;
                    b.cursor.col = target.col;
                }
            }
        }
        if (state_ == State::Seleccion) updateSelectionPosition();
        return;
    }

    const int count = b.document.lineCount(); // >= 1: siempre hay una linea
    const int h = b.viewport.height;
    if (h <= 0) return;

    // Caso 1: Archivo pequeno (cabe entero en una pagina). RePag -> inicio,
    // AvPag -> final, sin nunca quedar fuera del documento.
    if (h >= count) {
        b.viewport.top = 0;
        b.cursor.line = (dir < 0) ? 0 : count - 1;
        b.cursor.clampToLine(b.document);
        if (state_ == State::Seleccion) updateSelectionPosition();
        return;
    }

    // Caso 2: Archivo mas grande que la pantalla. Una ráfaga equivale a
    // repetir el desplazamiento de una página: conserva la fila relativa
    // mientras alguna página mueva el viewport, y si la última ya está en el
    // borde (ya sea porque se llegó antes o porque el origen ya estaba allí)
    // imanta el cursor al extremo correspondiente.
    const int rel = b.cursor.line - b.viewport.top;
    const int maxTop = count - h;
    const std::int64_t top0 = b.viewport.top;
    const std::int64_t steps64 = steps;
    std::int64_t stepsToEdge = 0;
    std::int64_t destTop = top0;
    if (dir < 0) {
        if (top0 == 0) stepsToEdge = 0;
        else if (top0 < 0) stepsToEdge = 1;
        else stepsToEdge = (top0 + h - 1) / h;
        std::int64_t moved = top0 - steps64 * h;
        destTop = std::max<std::int64_t>(0, moved);
    } else {
        if (top0 == maxTop) stepsToEdge = 0;
        else if (top0 > maxTop) stepsToEdge = 1;
        else stepsToEdge = (static_cast<std::int64_t>(maxTop) - top0 + h - 1) / h;
        std::int64_t moved = top0 + steps64 * h;
        destTop = std::min<std::int64_t>(maxTop, moved);
    }
    const bool magnet = steps64 > stepsToEdge;
    b.viewport.top = static_cast<int>(destTop);
    if (magnet) {
        b.cursor.line = (dir < 0) ? 0 : count - 1;
    } else {
        b.cursor.line = static_cast<int>(destTop) + rel;
    }

    // Clamp final de seguridad: el cursor nunca queda fuera de los limites.
    b.cursor.line = std::min(std::max(b.cursor.line, 0), count - 1);
    b.cursor.clampToLine(b.document);
    if (state_ == State::Seleccion) updateSelectionPosition();
}

void Editor::applyScroll(int delta) {
    Buffer& b = active();
    if (isWrapEnabledFor(*this, b)) {
        scrollWrapVisual(delta);
        return;
    }
    const int count = b.document.lineCount();
    const int h = b.viewport.height;
    if (h <= 0) return;
    if (h >= count) {
        b.viewport.top = 0;
        return;
    }
    const int maxTop = count - h;
    const int oldTop = b.viewport.top;
    b.viewport.top = std::min(std::max(b.viewport.top + delta, 0), maxTop);
    if (b.viewport.top != oldTop) {
        // Scroll de rueda = scroll manual: igual que el scrollbar
        // (setViewportTop), el viewport queda desacoplado del cursor hasta
        // que este se mueva. El sello suppressScrollToCursor_ sobraba: es
        // de UN solo render, asi que el render siguiente (cualquier evento
        // posterior: mouse, blink, timer, git) devolvia el viewport al
        // cursor. manualScroll persiste hasta que el cursor cambie.
        b.manualScroll = true;
        b.manualScrollCursor = {b.cursor.line, b.cursor.col};
    }
}

bool Editor::scrollWrapVisual(int delta) {
    Buffer& b = active();
    const int h = b.viewport.height;
    if (h <= 0 || delta == 0) return false;
    const softwrap::Index& idx = wrapFor(this, b);
    return scrollWrapVisualWithIndex(idx, delta);
}

bool Editor::scrollWrapVisualWithIndex(const softwrap::Index& idx, int delta) {
    Buffer& b = active();
    const int h = b.viewport.height;
    if (h <= 0 || delta == 0) return false;

    int newLine = b.viewport.top;
    int newOffset = b.viewport.topOffset;
    if (!idx.resolveVisualScroll(b.document, b.viewport.top,b.viewport.topOffset, delta, h,newLine, newOffset)) {
        return false;
    }
    b.viewport.top = newLine;
    b.viewport.topOffset = newOffset;
    // resolveVisualScroll solo devuelve true si la posición cambió: el
    // scroll de rueda es scroll manual, igual que el scrollbar
    // (setViewportTop): el viewport queda desacoplado del cursor hasta que
    // este se mueva. suppressScrollToCursor_ sobraba (es de UN solo
    // render): el render siguiente devolvia el viewport al cursor.
    b.manualScroll = true;
    b.manualScrollCursor = {b.cursor.line, b.cursor.col};
    return true;
}

void Editor::jumpSelectAllEdge(bool toEnd) {
    Buffer& b = active();
    if (toEnd) {
        int last = b.document.lineCount() - 1;
        b.cursor.line = last;
        b.cursor.col = b.document.lineLength(last);
    } else {
        b.cursor.line = 0;
        b.cursor.col = 0;
    }
    b.selection = Selection{{b.cursor.line, b.cursor.col},
                            {b.cursor.line, b.cursor.col}};
    resetPreferredVisualColumn();
    b.selectAllActive = false;
    b.selectAllPrevious.reset();
    setStatusMessage("SELECCION");
}

void Editor::clearSelection() {
    Buffer& b = active();
    b.selection.reset();
}

void Editor::save() {
    Buffer& b = active();
    // v0.9: save() solo se invoca para buffers CON nombre (handlePrefixKey
    // desvia los sin nombre al explorador SaveAs). El guard sigue aqui como
    // invariante defensivo: un buffer sin nombre no tiene a donde guardar.
    if (b.filename.empty()) {
        setActionMessage("Archivo sin nombre: usa Ctrl+K Ctrl+S para elegir ruta.", MessageKind::Warning);
        return;
    }
    if (b.document.saveToFile(b.filename)) {
        b.syncSavedState();
        b.savedIdentity = captureIdentity(b.filename);
        watchFile(b.filename);
        setActionMessage("Guardado.", MessageKind::Success);
        // El archivo pudo recrearse o cambiar de permisos afuera: reevaluar
        // el aviso de contexto antes de que el guardado tape la señal.
        refreshPermanentMessage();
        // Re-inspeccionar tras guardar: el estado de seguimiento puede haber
        // cambiado (p.ej. el archivo pasó a estar en el índice).
        requestInspection(b.id, b.filename, true);
    } else {
        setActionMessage("Error al guardar.", MessageKind::Error);
    }
}

bool Editor::deleteSelection() {
    Buffer& b = active();
    if (!hasSelection()) return false;
    auto sel = selection();
    HistoryEntry e = b.beginHistoryEntry();
    auto removed = b.document.extractRange(sel->start.line, sel->start.col,
                                           sel->end.line, sel->end.col);
    b.document.deleteRange(sel->start.line, sel->start.col,
                           sel->end.line, sel->end.col);
    e.edits.push_back({EditType::Delete, sel->start, sel->end,
                        blockToString(removed)});
    b.cursor.line = sel->start.line;
    b.cursor.col = sel->start.col;
    resetPreferredVisualColumn();
    updateModified(b);
    for (int l = sel->start.line; l <= sel->end.line; ++l) {
        markWrapLineDirty(this, l);
    }
    clearSelection();
    b.commitHistoryEntry(std::move(e));
    return true;
}

void Editor::indentSelection(bool indent) {
    Buffer& b = active();
    if (!hasSelection()) {
        setActionMessage("Nada seleccionado.", MessageKind::Warning);
        return;
    }
    auto sel = selection();

    // La tabulacion aplica a las lineas COMPLETAS que toca la seleccion.
    // Como el rango es [start, end) con end exclusivo, la ultima linea
    // (sel->end.line) SOLO cuenta si la seleccion llega hasta dentro de
    // ella (sel->end.col > 0): si termina justo en su columna 0, esa linea
    // no quedo realmente incluida y no se tabula. Mismo criterio que usa el
    // Renderer para decidir el salto de linea seleccionado (endsAtStart) y
    // que el resto del codigo distingue a proposito. No puede darse single
    // line + end.col == 0 con una seleccion no vacia, pero el guard lo deja
    // explicito igual.
    int firstLine = sel->start.line;
    int lastLine = sel->end.line;
    if (sel->end.col == 0 && lastLine > firstLine) {
        --lastLine;
    }

    bool willChange = false;
    for (int l = firstLine; l <= lastLine; ++l) {
        if (b.document.previewIndentDelta(l, indent, kIndentLen) != 0) { willChange = true; break; }
    }
    if (!willChange) {
        setActionMessage("Nada que tabular.", MessageKind::Info);
        return;
    }

    HistoryEntry e = b.beginHistoryEntry();
    for (int l = firstLine; l <= lastLine; ++l) {
        std::string before = b.document.lineAt(l);
        int delta = b.document.indentLine(l, indent, kIndentLen);
        if (delta == 0) continue;
        e.edits.push_back(makeIndentEditForLine(l, delta, before));
        if (b.cursor.line == l) b.cursor.col = shiftColumn(b.cursor.col, delta);
        if (b.selection.has_value()) {
            if (b.selection->anchor.line == l) b.selection->anchor.col = shiftColumn(b.selection->anchor.col, delta);
            if (b.selection->position.line == l) b.selection->position.col = shiftColumn(b.selection->position.col, delta);
        }
    }
    invalidateWrapIndex();
    resetPreferredVisualColumn();
    updateModified(b);
    b.commitHistoryEntry(std::move(e));
    setActionMessage(indent ? "Tabulado." : "Tabulacion quitada.",
                     MessageKind::Success);
}

void Editor::indentCurrentLine(bool indent) {
    Buffer& b = active();
    int line = b.cursor.line;
    if (b.document.previewIndentDelta(line, indent, kIndentLen) == 0) {
        setActionMessage("Nada que tabular.", MessageKind::Info);
        return;
    }

    std::string before = b.document.lineAt(line);
    int delta = b.document.indentLine(line, indent, kIndentLen);
    if (delta == 0) {
        setActionMessage("Nada que tabular.", MessageKind::Info);
        return;
    }

    HistoryEntry e = b.beginHistoryEntry();
    e.edits.push_back(makeIndentEditForLine(line, delta, before));
    b.cursor.col = shiftColumn(b.cursor.col, delta);

    invalidateWrapIndex();
    resetPreferredVisualColumn();
    updateModified(b);
    b.commitHistoryEntry(std::move(e));
    setActionMessage(indent ? "Tabulado." : "Tabulacion quitada.",
                     MessageKind::Success);
}

void Editor::undo() {
    coalescingTyping_ = false;
    typingRun_ = false;
    Buffer& b = active();

    // Buffer::undo aplica las edits en reversa, restaura el estado "antes"
    // y mueve la entrada al redoStack.
    if (!b.undo()) {
        setActionMessage("Nada que deshacer.", MessageKind::Warning);
        return;
    }

    // La seleccion restaurada vuelve a estar VIGENTE. Importante: el modo
    // Seleccion solo debe activarse si el rango restaurado es realmente NO
    // vacio. Compartimos el criterio con hasSelection() (anchor != position).
    invalidateWrapIndex();
    resetPreferredVisualColumn();
    state_ = (b.selection.has_value() && b.selection->anchor != b.selection->position)
           ? State::Seleccion
           : State::Navegacion;
    setActionMessage("Deshecho.", MessageKind::Success);
}

void Editor::redo() {
    coalescingTyping_ = false;
    typingRun_ = false;
    Buffer& b = active();

    // Buffer::redo reaplica las edits, restaura el estado "despues" y
    // devuelve la entrada al undoStack.
    if (!b.redo()) {
        setActionMessage("Nada que rehacer.", MessageKind::Warning);
        return;
    }

    invalidateWrapIndex();
    resetPreferredVisualColumn();
    state_ = (b.selection.has_value() && b.selection->anchor != b.selection->position)
            ? State::Seleccion
            : State::Navegacion;
    setActionMessage("Rehecho.", MessageKind::Success);
}

void Editor::toggleTheme() {
    renderer_->toggleTheme();
    state_ = priorState_;
    setActionMessage(renderer_->isDarkTheme() ? "Tema oscuro" : "Tema claro", MessageKind::Info);
}

void Editor::startGoToLine() {
    goToLineQuery_.clear();
    state_ = State::IrAFila;
    setStatusMessage(std::string(kHelpIrAFila), MessageKind::Prompt,
                     promptCursor(kHelpIrAFila, goToLineQuery_),
                     promptBoldPrefix(kHelpIrAFila));
}

BracketSpanSource Editor::makeBracketSpanSource(Buffer& buf, SyntaxLanguage lang) {
    // El path de brackets usa caché propio (siempre Cpp, incluso si el archivo
    // es None): comparte documento pero no idioma con Buffer::syntaxCache.
    // syncDocument() invalida solo ante cambio de documento/buffer.
    auto& cache = bracketCache_;
    if (cache.language() != lang) cache.setLanguage(lang);
    const Document* doc = &buf.document;
    BracketSpanSource src;
    src.ensure = [&cache, doc](int line) {
        if (line >= 0) cache.ensureValid(*doc, line + 1);
    };
    src.spans = [&cache](int line) -> const std::vector<SyntaxSpan>& {
        return cache.spansFor(line);
    };
    return src;
}

// Fuente viewport-only sobre SyntaxCache: reutiliza los spans con estado
// sintáctico correcto (before_[line]) en vez de resaltar cada línea desde
// SyntaxState{}. El acotado al viewport lo impone findMatchingBracketBounded
// vía firstLine/lastLineExclusive, no la fuente.
BracketSpanSource Editor::makeViewportSpanSource(Buffer& buf, SyntaxLanguage lang, int firstLine, int lastLine) {
    (void)firstLine;
    (void)lastLine;
    return makeBracketSpanSource(buf, lang);
}

void Editor::updateBracketHighlight() {
    Buffer& b = active();
    Position cur{b.cursor.line, b.cursor.col};

    int top, bottom;
    if (isWrapEnabledFor(*this, b)) {
        // En wrap `viewport.top` es una línea lógica: el viewport cubre como
        // máximo viewport.height líneas (cada una aporta >= 1 fila visual), así
        // que el rango visible cabe en el mismo esquema líneas.
        top = std::max(0, b.viewport.top);
        int height = std::max(0, b.viewport.height);
        bottom = std::min(b.document.lineCount(), top + height);
        // Para cache, usar viewport top lógico
        if (cur == lastBracketCursor_ &&
            b.document.version() == lastBracketVersion_ &&
            b.document.instanceId() == lastBracketInstanceId_ &&
            top == lastBracketViewportTop_ &&
            bottom == lastBracketViewportBottom_) {
            return;
        }
    } else {
        top = std::max(0, b.viewport.top);
        int height = std::max(0, b.viewport.height);
        bottom = std::min(b.document.lineCount(), top + height);

        if (cur == lastBracketCursor_ &&
            b.document.version() == lastBracketVersion_ &&
            b.document.instanceId() == lastBracketInstanceId_ &&
            top == lastBracketViewportTop_ &&
            bottom == lastBracketViewportBottom_) {
            return;
        }
    }

    SyntaxLanguage lang = languageFromFilename(b.filename);
    if (lang == SyntaxLanguage::None) lang = SyntaxLanguage::Cpp;

    // firstLine/lastLine salen directamente del rango visible
    auto source = makeViewportSpanSource(b, lang, top, bottom);
    auto p = findMatchingBracketBounded(b.document, cur, lang, source, top, bottom);

    if (!p) {
        bracketPair_.reset();
        nextBracketJump_ = BracketJumpTarget::Open;
    } else {
        bool samePair = bracketPair_ && *bracketPair_ == *p;
        bool cursorMoved = (lastBracketCursor_.line != cur.line ||
                            lastBracketCursor_.col != cur.col);
        if (!bracketPair_ || !samePair) {
            bracketPair_ = p;
            nextBracketJump_ = BracketJumpTarget::Open;
        } else if (cursorMoved) {
            nextBracketJump_ = BracketJumpTarget::Open;
            bracketPair_ = p;
        } else {
            bracketPair_ = p;
        }
    }

    lastBracketCursor_ = cur;
    lastBracketVersion_ = b.document.version();
    lastBracketInstanceId_ = b.document.instanceId();
    lastBracketViewportTop_ = top;
    lastBracketViewportBottom_ = bottom;
}

void Editor::refreshBracketAfterJump() {
    Buffer& b = active();
    Position cur{b.cursor.line, b.cursor.col};

    int top, bottom;
    if (isWrapEnabledFor(*this, b)) {
        // En wrap `viewport.top` es una línea lógica: el rango visible en
        // líneas cabe en top..top + height (cada línea aporta >= 1 fila).
        top = std::max(0, b.viewport.top);
        const int height = std::max(0, b.viewport.height);
        bottom = std::min(b.document.lineCount(), top + height);

        // Fast path O(1): incluye top y bottom para detectar resizes
        if (cur == lastBracketCursor_ &&
            b.document.version() == lastBracketVersion_ &&
            b.document.instanceId() == lastBracketInstanceId_ &&
            top == lastBracketViewportTop_ &&
            bottom == lastBracketViewportBottom_) {
            return;
        }
    } else {
        top = std::max(0, b.viewport.top);
        const int height = std::max(0, b.viewport.height);
        bottom = std::min(b.document.lineCount(), top + height);

        // Fast path O(1): incluye top y bottom para detectar resizes
        if (cur == lastBracketCursor_ &&
            b.document.version() == lastBracketVersion_ &&
            b.document.instanceId() == lastBracketInstanceId_ &&
            top == lastBracketViewportTop_ &&
            bottom == lastBracketViewportBottom_) {
            return;
        }
    }

    SyntaxLanguage lang = languageFromFilename(b.filename);
    if (lang == SyntaxLanguage::None) lang = SyntaxLanguage::Cpp;

    // Fuente viewport-only sobre SyntaxCache (estado entre líneas correcto).
    auto src = makeViewportSpanSource(b, lang, top, bottom);
    auto p = findMatchingBracketBounded(b.document, cur, lang, src, top, bottom);

    if (!p) {
        bracketPair_.reset();
        // nextBracketJump_ se conserva después de jump
    } else {
        bracketPair_ = p;
    }

    lastBracketCursor_ = cur;
    lastBracketVersion_ = b.document.version();
    lastBracketInstanceId_ = b.document.instanceId();
    lastBracketViewportTop_ = top;
    lastBracketViewportBottom_ = bottom;
}

int Editor::effectiveContentWidth(const Buffer& b, const Layout& layout) const {
    // El modo wrap lo resuelve el Editor para el buffer ACTUAL y se pasa al
    // backend: el renderer no consulta su propio indice (puede ser el del
    // buffer anterior, p. ej. Markdown con wrap -> TXT sin wrap). Con wrap no
    // hay scroll horizontal: ni el indice ni el rail reservan columnas.
    const bool wrapEnabled = isWrapEnabledFor(b, gitMarkerColsFor(b.id, b.filename));
    const int reserve =
        renderer_ ? renderer_->contentReserveCols(layout, wrapEnabled) : 0;
    // Misma referencia geometrica que el renderer: ancho de CONTENIDO del
    // layout menos la reserva del rail. No se usa viewport.width (concepto
    // distinto: ventana de desplazamiento vs. area pintable).
    const int contentW = layout.content.width - reserve;
    return contentW > 0 ? contentW : 0;
}

int Editor::effectiveTextWidth(const Buffer& b, const Layout& layout) const {
    // Gutter y ancho de texto sobre el MISMO ancho de contenido efectivo que
    // FrameBuilder usa al pintar (layoutEff.content.width): una sola formula,
    // sin restar una reserva expresada en columnas del layout a un ancho
    // calculado desde otra geometria. La columna del marcador Git se descuenta
    // con la misma politica que el render (gutterMetrics).
    return textWidthForContentWidth(effectiveContentWidth(b, layout),
                                    b.document.lineCount(),
                                    gitMarkerColsFor(b.id, b.filename));
}

Editor::ScrollInfo Editor::scrollInfo() {
    Buffer& b = active();

    int total = b.document.lineCount();

    if (isWrapEnabledFor(*this, b)) {
        const softwrap::Index& idx = wrapFor(this, b);
        // En wrap la unidad de scroll es la línea lógica; `visible` es la
        // cantidad de líneas que caben en el viewport (filas visuales).
        const int visible = idx.visibleLines(b.viewport.top, b.viewport.height,
                                              b.viewport.topOffset);
        total = b.document.lineCount();
        return ScrollInfo{
            b.viewport.top,
            visible,
            total
        };
    }

    return ScrollInfo{
        b.viewport.top,
        b.viewport.height,
        total
    };
}

Editor::ScrollInfo Editor::scrollInfoForCurrentState() {
    // Modos lista: la fuente de scroll es del listado, no del viewport del
    // buffer. Para el selector de buffers es el scroll del selector
    // (bufferSelectorScroll_, desacoplado del indice seleccionado); para la
    // lista de cambios de git es gitStatusScroll_; para el explorador
    // (load/save-as) es el scroll del FileBrowser. La regla de oro del
    // scrollbar (visible > 0 && total > visible => overflow) se mantiene:
    // visible = filas del viewport, total = cantidades del listado.
    if (isScrollableListState(state_)) {
        if (state_ == State::BufferSelector) {
            const int n = buffers.count();
            const int visible = std::max(0, active().viewport.height);
            return ScrollInfo{bufferSelectorScroll_, visible, n};
        }
        if (state_ == State::GitStatusList) {
            const int n = static_cast<int>(gitStatusFiles_.size());
            const int visible = std::max(0, active().viewport.height);
            return ScrollInfo{gitStatusScroll_, visible, n};
        }
        const int n = static_cast<int>(fileBrowser.entries_.size());
        const int visible = std::max(0, active().viewport.height);
        return ScrollInfo{fileBrowser.scroll_, visible, n};
    }
    return scrollInfo();
}

void Editor::setViewportTop(int top) {
    // Scroll del modo actual: en editor content se aplica el clamp al
    // viewport del buffer; en las listas modales (BufferSelector / FileBrowser
    // / SaveAsFileBrowser) se delega en el scroll del modo lista
    // (bufferSelectorScroll_ / scroll_), igual que el scrollbar ya hace para
    // content. Asi un drag del scrollbar (o un setViewportTop directo) mueve
    // el contenido correcto de cada modo en vez de siempre el viewport del
    // buffer activo.
    if (isScrollableListState(state_)) {
        moveListScroll(top);
        return;
    }
    Buffer& b = active();
    const ScrollInfo info = scrollInfo();

    // Scroll manual: el viewport se desacopla del cursor hasta que este se mueva.
    b.manualScroll = true;
    b.manualScrollCursor = {b.cursor.line, b.cursor.col};

    if (info.visible <= 0) {
        b.viewport.top = 0;
        b.viewport.topOffset = 0;
        return;
    }

    int maxTop;
    if (isWrapEnabledFor(*this, b)) {
        const softwrap::Index& idx = wrapFor(this, b);
        maxTop = idx.maxTop(b.viewport.top, b.viewport.height);
    } else {
        maxTop = std::max(0, info.total - info.visible);
    }
    b.viewport.top = std::clamp(top, 0, maxTop);
    b.viewport.topOffset = 0;

    // NOTA: no se mueve el cursor. El scrollbar solo cambia el viewport.
    // manualScroll evita que scrollToCursor devuelva el viewport
    // a la posición del cursor en renders posteriores.
    if (state_ == State::Seleccion) updateSelectionPosition();
}

bool Editor::isScrollableListState(State s) const {
    // Modos con un "contenido" desplazable que tiene su propio scroll: los
    // listados modales del chrome (selector de buffers / lista de cambios de
    // git / explorador / guardar como). Comparten la regla de oro del
    // scrollbar (solo si no caben las filas) pero con fuente propia: el scroll
    // del modo lista.
    return s == State::BufferSelector || s == State::GitStatusList ||
           s == State::FileBrowser || s == State::SaveAsFileBrowser;
}

void Editor::moveListScroll(int top) {
    // Mueve la fuente del scroll del modo lista actual desde una posicion
    // cruda (`top`, ya resuelta por el scrollbar: 0..maxTop). En BufferSelector
    // la fuente es bufferSelectorScroll_ (la primera fila visible del
    // listado, desacoplada del indice seleccionado); en GitStatusList es
    // gitStatusScroll_; en FileBrowser/SaveAsFileBrowser es el offset del
    // scroll del listado.
    if (state_ == State::BufferSelector) {
        const int n = buffers.count();
        const int visible = std::max(1, active().viewport.height);
        const int maxScroll = std::max(0, n - visible);
        bufferSelectorScroll_ = std::clamp(top, 0, maxScroll);
        return;
    }
    if (state_ == State::GitStatusList) {
        const int n = static_cast<int>(gitStatusFiles_.size());
        const int visible = std::max(1, active().viewport.height);
        const int maxScroll = std::max(0, n - visible);
        gitStatusScroll_ = std::clamp(top, 0, maxScroll);
        return;
    }
    const int n = static_cast<int>(fileBrowser.entries_.size());
    if (n <= 0) {
        fileBrowser.scroll_ = 0;
        return;
    }
    // El scroll movido es autoritativo: no se reconstruye desde index_
    // (clampScroll lo re-imputa desde el indice, lo que anularia drags).
    const int visible = std::max(1, active().viewport.height);
    const int maxScroll = std::max(0, n - visible);
    fileBrowser.scroll_ = std::clamp(top, 0, maxScroll);
}


