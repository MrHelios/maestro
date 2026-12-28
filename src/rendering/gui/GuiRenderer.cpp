#include <algorithm>
#include <cassert>
#include <cmath>
#include <string_view>
#include <utility>

#include "rendering/gui/GuiRenderer.h"
#include "layout/Gutter.h"
#include "rendering/RenderUtil.h"
#include "rendering/gui/GuiTitleBar.h"
#include "base/utf8.h"

#ifdef HAVE_SDL2
#include <SDL2/SDL.h>

namespace {
// Establece explícitamente el estado gráfico que necesita cualquier camino
// que pinte (o lea) sobre un framebuffer: target, viewport y clip rect por
// defecto, sin depender de operaciones gráficas previas.
// Devuelve false si alguna operación falla; el llamador abandona el camino
// rápido y recurre a un fallback seguro (render completo).
bool prepareFramebufferTarget(SDL_Renderer* r, SDL_Texture* fb) {
    if (!r || !fb) return false;
    if (SDL_SetRenderTarget(r, fb) != 0) return false;
    if (SDL_RenderSetViewport(r, nullptr) != 0) return false;
    if (SDL_RenderSetClipRect(r, nullptr) != 0) return false;
    return true;
}
}  // namespace
#endif

GuiRenderer::GuiRenderer(const GuiOptions& opts) : options_(opts) {
    if (opts.theme == GuiTheme::Light) dark_ = false;
}

GuiRenderer::~GuiRenderer() {
    // Vaciar los cachés de texturas ANTES de que se destruya el renderer
    // (font_ es miembro y se destruye tras este cuerpo). SDL_DestroyRenderer
    // destruye las texturas asociadas; si no las liberamos primero, el
    // destructor de GuiFont intentaría destruirlas nuevamente (doble liberacion).
    font_.clearCache();
    destroyFramebuf();
}

void GuiRenderer::destroyFb(FrameSurface& s) {
#ifdef HAVE_SDL2
    if (s.tex) {
        SDL_DestroyTexture(static_cast<SDL_Texture*>(s.tex));
        s.tex = nullptr;
    }
#else
    s.tex = nullptr;
#endif
    s.w = 0;
    s.h = 0;
    s.activeW = 0;
    s.activeH = 0;
    s.validActiveRightPx_ = -1;
}

void GuiRenderer::destroyFramebuf() {
    destroyFb(contentFb_[0]);
    destroyFb(contentFb_[1]);
    destroyFb(listFb_);
}

// Calcula y almacena la geometría de pintado del chrome inferior y la del
// frame físico (dimensiones activas + pseudo fila/columna).
// Debe llamarse cuando se conoce el tamaño real del drawable (outH).
// Produce posiciones válidas en modo anclado y legacy: el overlay no
// interpreta modos, solo pinta la geometría recibida.
void GuiRenderer::updateChromeGeometry(const Layout& layout, int outW,
                                       int outH) {
    const int ch = font_.cellH();
    const int cw = font_.cellW();
    if (ch <= 0 || cw <= 0) {
        lastChromeGeometry_ = guichrome::ChromePaintGeometry{};
        lastFrameGeometry_ = guichrome::FramePixelGeometry{};
        return;
    }
    const int H = outH - contentTopInset_;
    lastFrameGeometry_ =
        guichrome::framePixelGeometry(layout, outW, H, cw, ch);
    lastChromeGeometry_ = guichrome::chromePaintGeometry(layout, outW, H, ch,
                                                         cw);
}

bool GuiRenderer::resolveFramePixels(const Layout& layout, int& activeW,
                                     int& activeH, int& capW,
                                     int& capH) const {
    const int cw = font_.cellW();
    const int ch = font_.cellH();
    const int usableH = drawablePixelH_ - contentTopInset_;
    const guichrome::FramePixelGeometry f =
        guichrome::framePixelGeometry(layout, drawablePixelW_, usableH, cw, ch);
    if (!f.valid) return false;
    activeW = f.width;
    activeH = f.height;
    if (f.exact) {
        // Reserva el máximo del layout actual: cualquier residuo de píxel
        // (0 <= r < celda) cabe sin recrear la textura durante el resize.
        capW = f.logicalWidth + cw - 1;
        capH = f.logicalHeight + ch - 1;
    } else {
        capW = activeW;
        capH = activeH;
    }
    return activeW > 0 && activeH > 0;
}

void* GuiRenderer::acquireFb(FrameSurface& s, void* sdlRenderer, int activeW,
                             int activeH, int capW, int capH, bool& fresh) {
    fresh = false;
#ifdef HAVE_SDL2
    if (!sdlRenderer || activeW <= 0 || activeH <= 0) return nullptr;
    // Hook de tests (ver setFramebufAcquireFailAfterForTests): simula OOM de
    // SDL_CreateTexture sin tocar el estado de la superficie.
    if (framebufFailAfter_ >= 0) {
        if (framebufFailAfter_ == 0) {
            framebufFailAfter_ = -1;
            return nullptr;
        }
        --framebufFailAfter_;
    }
    SDL_Renderer* r = static_cast<SDL_Renderer*>(sdlRenderer);
    if (framebufTarget_ == 0)
        framebufTarget_ = SDL_RenderTargetSupported(r) ? 1 : -1;
    if (framebufTarget_ < 0) return nullptr;
    if (capW < activeW) capW = activeW;
    if (capH < activeH) capH = activeH;
    // La capacidad existente alcanza: se reutiliza aunque el área activa
    // (drawable + gaps) haya cambiado. Solo se recrea si el nuevo frame no
    // cabe en la textura reservada.
    if (s.tex && (s.w < capW || s.h < capH)) destroyFb(s);
    if (!s.tex) {
        SDL_Texture* t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888,
                                           SDL_TEXTUREACCESS_TARGET, capW,
                                           capH);
        if (!t) return nullptr;
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
        s.tex = static_cast<void*>(t);
        s.w = capW;
        s.h = capH;
        s.validActiveRightPx_ = -1;  // contenido indefinido hasta pintarlo entero
        ++framebufCreations_;
        fresh = true;
    }
    s.activeW = activeW;
    s.activeH = activeH;
    return s.tex;
#else
    (void)s;
    (void)sdlRenderer;
    (void)activeW;
    (void)activeH;
    (void)capW;
    (void)capH;
    return nullptr;
#endif
}

void GuiRenderer::setSdlRenderer(void* r) {
    // Las texturas del caché pertenecen al renderer anterior: liberación
    // ansiosa al cambiar. (Defensa en profundidad: GuiFont también vacía
    // el caché solo si textTexture() recibe un renderer distinto al activo.)
    // El framebuffer también muere con el renderer (y se re-prueba el
    // soporte de render targets, que puede diferir entre renderers).
    // OBLIGACIÓN DE CICLO DE VIDA (ver GuiFont.h): llamar con nullptr ANTES
    // de destruir el SDL_Renderer. La detección de cambio es por identidad
    // de puntero y un renderer nuevo podría reutilizar la misma dirección.
    if (sdlRenderer_ != r) {
        font_.clearCache();
        destroyFramebuf();
        framebufTarget_ = 0;
        contentFbActive_ = 0;
    }
    sdlRenderer_ = r;
}

bool GuiRenderer::setDrawableMetrics(int pixelW, int pixelH,
                                    int contentTopInsetPx) {
    // Fase 2: recibe las métricas COMPLETAS ya medidas por el dueño del ciclo
    // (GuiRunLoop::applyWindowSize con la WindowSize): píxeles totales del
    // drawable + el inset de contenido (px, p.ej. barra de título). Se aplican
    // juntas como la única fuente de geometría (viewport + chrome) del camino
    // de pintado: los render* ya no consultan SDL_GetRendererOutputSize.
    // Rechaza estados geométricos inválidos (tamaño no positivo o inset que
    // sobrepasa el alto del drawable) para no dejar al renderer en un estado
    // de pintado inconsistente.
    if (pixelW <= 0 || pixelH <= 0) {
        return false;
    }
    const int inset = contentTopInsetPx > 0 ? contentTopInsetPx : 0;
    if (inset > pixelH) {
        return false;
    }
    drawablePixelW_ = pixelW;
    drawablePixelH_ = pixelH;
    contentTopInset_ = inset;
    drawableMetricsInitialized_ = true;
    return true;
}

bool GuiRenderer::initForRenderer(void* r, int fontPixels) {
    setSdlRenderer(r);
    if (!r) return true;
    if (options_.fontPath.has_value()) {
        if (!font_.loadWithPath(fontPixels, *options_.fontPath)) {
            return false;
        }
    } else {
        font_.load(fontPixels);
    }
    return true;
}

bool GuiRenderer::readLastSurfacePixels(std::vector<GuiColor>& out, int& wPx,
                                        int& hPx) {
    out.clear();
    wPx = 0;
    hPx = 0;
#ifdef HAVE_SDL2
    if (!sdlRenderer_) return false;
    SDL_Renderer* r = static_cast<SDL_Renderer*>(sdlRenderer_);
    const FrameSurface& s =
        lastIsList_ ? listFb_ : contentFb_[contentFbActive_];
    SDL_Texture* fb = static_cast<SDL_Texture*>(s.tex);
    if (!fb || s.w <= 0 || s.h <= 0) return false;
    const int activeW = s.activeW > 0 ? std::min(s.activeW, s.w) : s.w;
    const int activeH = s.activeH > 0 ? std::min(s.activeH, s.h) : s.h;
    if (activeW <= 0 || activeH <= 0) return false;
    // Guarda/restaura el destino activo: la lectura no perturba al loop.
    SDL_Texture* prev = SDL_GetRenderTarget(r);
    if (!prepareFramebufferTarget(r, fb)) {
        SDL_SetRenderTarget(r, prev);
        return false;
    }
    std::vector<Uint32> raw(static_cast<size_t>(s.w) *
                            static_cast<size_t>(s.h));
    const bool ok =
        SDL_RenderReadPixels(r, nullptr, SDL_PIXELFORMAT_ARGB8888, raw.data(),
                             s.w * static_cast<int>(sizeof(Uint32))) == 0;
    SDL_SetRenderTarget(r, prev);
    if (!ok) return false;
    // La textura puede tener capacidad mayor que el frame activo. Se publica
    // solo el rectángulo activo, que es lo que representa el frame actual.
    out.reserve(static_cast<size_t>(activeW) * static_cast<size_t>(activeH));
    for (int y = 0; y < activeH; ++y) {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(s.w);
        for (int x = 0; x < activeW; ++x) {
            const Uint32 v = raw[row + static_cast<size_t>(x)];
            out.push_back(GuiColor{static_cast<uint8_t>((v >> 16) & 0xFF),
                                   static_cast<uint8_t>((v >> 8) & 0xFF),
                                   static_cast<uint8_t>(v & 0xFF), 0xFF});
        }
    }
    wPx = activeW;
    hPx = activeH;
    return true;
#else
    return false;
#endif
}

#ifdef HAVE_SDL2
void GuiRenderer::captureBackbuffer_(SDL_Renderer* r) {
    lastCaptureValid_ = false;
    const int outW = drawablePixelW_;
    const int outH = drawablePixelH_;
    if (outW <= 0 || outH <= 0) return;

    std::vector<Uint32> raw(static_cast<size_t>(outW) *
                            static_cast<size_t>(outH));
    if (SDL_RenderReadPixels(r, nullptr, SDL_PIXELFORMAT_ARGB8888, raw.data(),
                             outW * static_cast<int>(sizeof(Uint32))) != 0)
        return;

    lastCapture_.resize(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        const Uint32 p = raw[i];
        lastCapture_[i] = GuiColor{static_cast<uint8_t>((p >> 16) & 0xFF),
                                   static_cast<uint8_t>((p >> 8) & 0xFF),
                                   static_cast<uint8_t>(p & 0xFF),
                                   static_cast<uint8_t>((p >> 24) & 0xFF)};
    }
    lastCaptureW_ = outW;
    lastCaptureH_ = outH;
    lastCaptureValid_ = true;
}
#endif

bool GuiRenderer::readWindowPixels(std::vector<GuiColor>& out, int& wPx,
                                   int& hPx) {
    out.clear();
    wPx = hPx = 0;
    if (!lastCaptureValid_) return false;
    out = lastCapture_;
    wPx = lastCaptureW_;
    hPx = lastCaptureH_;
    return true;
}

void GuiRenderer::setFramebufAcquireFailAfterForTests(int skips) {
    framebufFailAfter_ = skips;
}

void GuiRenderer::dropContentFramebuffersForTests() {
    destroyFb(contentFb_[0]);
    destroyFb(contentFb_[1]);
    contentFbActive_ = 0;
}

void GuiRenderer::ensureFontPixels(int desiredPixels) {
    if (desiredPixels <= 0) return;
    // Sin cambio de talla y con fuente válida: no se toca nada (el reload
    // vaciaría el caché de texturas en cada resize sin necesidad).
    if (font_.ok() && font_.pixelSize() == desiredPixels) return;
    // Respeta --font: la talla escalada por HiDPI se reabre desde la ruta
    // explícita, no desde los candidatos del sistema (si no, el primer
    // resize perdería la fuente custom).
    if (options_.fontPath.has_value()) {
        font_.loadWithPath(desiredPixels, *options_.fontPath);
    } else {
        font_.load(desiredPixels);
    }
}

void GuiRenderer::toggleTheme() {
    dark_ = !dark_;
    // Solo ahorro de memoria (el color va en la clave del caché): sin esto
    // el toggle seguiría siendo correcto, solo conservaría texturas viejas
    // hasta el flush de 512. Se invalidan ADEMÁS los cachés diferenciales:
    // todos los fondos RGB cambian y ninguna fila cacheada sigue válida.
    // El próximo render* es completo. No se tocan los snapshots last*: se
    // regeneran en el próximo render* y ningún camino los usa para saltear
    // pintado (probado en gui_toggle_pantalla_quieta_repinta_todo con la
    // pantalla quieta, en editor y en lista modal).
    font_.clearCache();
    contentHasCache_ = false;
    listHasCache_ = false;
    resetIncrementalState();
}

void GuiRenderer::invalidateCache() {
    contentHasCache_ = false;
    listHasCache_ = false;
    // Las texturas de contenido dejan de ser válidas para la geometría activa
    // hasta que un render completo las repinte (Paso A.3).
    contentFb_[0].validActiveRightPx_ = -1;
    contentFb_[1].validActiveRightPx_ = -1;
    listFb_.validActiveRightPx_ = -1;
    resetIncrementalState();
}

void GuiRenderer::resetIncrementalState() const {
    contentTop_ = -1;
    contentTopOffset_ = 0;
    contentWrap_ = false;
    contentWrapWidth_ = 0;
    contentLeft_ = -1;
    contentVpWidth_ = -1;
    contentVpHeight_ = -1;
    contentLineCount_ = -1;
    contentFilename_.clear();
    contentModified_ = false;
    contentDocVersion_ = 0;
    contentDocInstance_ = 0;
    contentCursorLine_ = -1;
    contentSelection_.reset();
    contentSearch_.reset();
    contentBracket_.reset();
    contentCursorInMsg_ = false;
    contentGitEpoch_ = 0;
    contentMarkerCols_ = 0;
}

bool GuiRenderer::sameLayout(const Layout& a, const Layout& b) {
    return a.content.row == b.content.row && a.content.col == b.content.col &&
           a.content.width == b.content.width &&
           a.content.height == b.content.height &&
           a.chrome.row == b.chrome.row && a.chrome.col == b.chrome.col &&
           a.chrome.width == b.chrome.width &&
           a.chrome.height == b.chrome.height;
}

void GuiRenderer::noteStats(bool full, int repainted, int skipped,
                            bool chromeDirty) const {
    lastWasFull_ = full;
    lastRepainted_ = repainted;
    lastSkipped_ = skipped;
    lastChromeDirty_ = chromeDirty;
    ++totalFrames_;
    if (full) ++totalFull_;
    totalRepainted_ += repainted;
    totalSkipped_ += skipped;
}

void GuiRenderer::markCursorRow(std::vector<char>& dirty, const Layout& layout,
                                const FrameCursor& c) {
    if (!c.visible || !c.cell.valid()) return;
    const int rel = c.cell.row - layout.content.row;
    if (rel < 0 || rel >= static_cast<int>(dirty.size())) return;
    // Solo filas de contenido: un cursor en el chrome (prompts con input)
    // no invalida contenido (el chrome se decide por chromeDirty).
    const int relCol = c.cell.col - layout.content.col;
    if (relCol < 0 || relCol >= layout.content.width) return;
    dirty[static_cast<size_t>(rel)] = 1;
}

void GuiRenderer::setBlinkNow(
    std::chrono::steady_clock::time_point now) {
    blinkNow_ = now;
    blinkNowSet_ = true;
}

void GuiRenderer::markCursorActivity() { cursorActivity_ = true; }

void GuiRenderer::noteCursorForBlink(const FrameCursor& next) const {
    const bool changed =
        cursorActivity_ || !blinkAnchorSet_ ||
        next.visible != lastCursor_.visible ||
        next.shape != lastCursor_.shape || !(next.cell == lastCursor_.cell);
    cursorActivity_ = false;
    if (!changed) return;
    // CONTRATO: el reloj lo inyecta el propietario con setBlinkNow() antes
    // de cada render; el renderer nunca consulta el reloj interno para el
    // parpadeo. Sin tiempo inyectado aún no hay ancla (la fase queda ON);
    // con tiempo inyectado el ancla es ese tiempo. Un reloj obsoleto
    // (inyectar una vez y dejar de hacerlo) congela la fase a propósito:
    // es bug del propietario, no se disimula con el reloj real.
    if (!blinkNowSet_) return;
    blinkAnchor_ = blinkNow_;
    blinkAnchorSet_ = true;
}

std::pair<bool, int> GuiRenderer::blinkPhaseForElapsedMs(long elapsedMs) {
    const long phase = elapsedMs % kBlinkPeriodMs;
    const bool on = phase < kBlinkOnMs;
    int rest = on ? static_cast<int>(kBlinkOnMs - phase)
                  : static_cast<int>(kBlinkPeriodMs - phase);
    if (rest <= 0) rest = 1;
    return {on, rest};
}

bool GuiRenderer::blinkPhaseOn() const {
    // Bloque (navegación y modales): fijo, sin parpadeo.
    if (lastCursor_.shape == FrameCursorShape::Block) return true;
    // Barra (inserción + prompts): parpadea 530ms ON / 530ms OFF.
    if (!blinkAnchorSet_ || !blinkNowSet_) return true;
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(blinkNow_ -
                                                              blinkAnchor_)
            .count();
    if (ms < 0) return true;
    return blinkPhaseForElapsedMs(ms).first;
}

std::optional<int> GuiRenderer::msUntilBlinkToggle(
    std::chrono::steady_clock::time_point now) const {
    // Solo la barra visible se anima: el bloque es fijo y un cursor
    // apagado nunca se pinta (cursorShown() es siempre false), así que en
    // ambos casos no hay cambio de fase que esperar.
    if (lastCursor_.shape != FrameCursorShape::Bar) return std::nullopt;
    if (!lastCursor_.visible) return std::nullopt;
    if (!blinkAnchorSet_ || !blinkNowSet_) return std::nullopt;
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now -
                                                                    blinkAnchor_)
                  .count();
    // Consulta anterior al ancla (tiempos fijos en tests): fase ON completa.
    if (ms < 0) ms = 0;
    return blinkPhaseForElapsedMs(ms).second;
}

bool GuiRenderer::cursorShown() const {
    return lastCursor_.visible && blinkPhaseOn();
}

GuiPixelRect GuiRenderer::cursorPixelRect() const {
    GuiPixelRect r;
    // Geometría LÓGICA: solo depende del cursor lógico (visible + celda
    // válida), no de la fase de blink. En OFF sigue siendo válida; el
    // caller decide si pinta con cursorShown().
    if (!lastCursor_.visible || !lastCursor_.cell.valid()) return r;
    const int cw = font_.cellW();
    const int ch = font_.cellH();
    if (cw <= 0 || ch <= 0) return r;
    
    int y = lastCursor_.cell.row * ch;
    // Si el cursor está en el chrome y hay geometría anclada, ajustar Y
    if (lastChromeGeometry_.anchored &&
        lastCursor_.cell.row >= lastLayout_.chrome.row) {
        const int chromeRowInLayout = lastCursor_.cell.row - lastLayout_.chrome.row;
        if (chromeRowInLayout == 0) {
            // StatusBar
            y = lastChromeGeometry_.statusTop;
        } else if (chromeRowInLayout == 1) {
            // MessageBar: misma celda centrada que pinta el overlay.
            y = lastChromeGeometry_.messageTextTop;
        }
    }
    
    r.x = lastCursor_.cell.col * cw;
    r.y = y;
    r.w = (lastCursor_.shape == FrameCursorShape::Bar) ? 2 : cw;
    r.h = ch;
    r.valid = true;
    return r;
}

GuiPixelRect GuiRenderer::imeRectPx() const {
    GuiPixelRect r;
    if (!lastCursor_.visible || !lastCursor_.cell.valid()) return r;
    const int cw = font_.cellW();
    const int ch = font_.cellH();
    if (cw <= 0 || ch <= 0) return r;
    // Ancla IME: celda completa (la ventana candidata del IME se posiciona
    // en la celda del cursor lógico, haya o no fase visible de blink).
    int y = lastCursor_.cell.row * ch;
    if (lastChromeGeometry_.anchored &&
        lastCursor_.cell.row >= lastLayout_.chrome.row) {
        const int chromeRowInLayout = lastCursor_.cell.row - lastLayout_.chrome.row;
        if (chromeRowInLayout == 0) {
            y = lastChromeGeometry_.statusTop;
        } else if (chromeRowInLayout == 1) {
            y = lastChromeGeometry_.messageTextTop;
        }
    }
    r.x = lastCursor_.cell.col * cw;
    r.y = y;
    r.w = cw;
    r.h = ch;
    r.valid = true;
    return r;
}

Frame GuiRenderer::buildFrame(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const softwrap::Index* wrapIndex, const GitMarks* gitMarks) {
    // Layout derivado (caller con content dims, p.ej. tests): comportamiento
    // historico (content + kChromeRows).
    return frameBuilder_.buildFrame(doc, cursor, viewport, filename, modified,
                                   chrome, selection, searchHighlight,
                                   bracketPair, wrapIndex, gitMarks);
}

Frame GuiRenderer::buildFrame(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const softwrap::Index* wrapIndex,
    const Layout& layout, const GitMarks* gitMarks) {
    // Layout ya resuelto por el Editor (computeLayout(currentRows_,
    // currentCols_)): fuente unica, sin reconstruccion desde viewport.height.
    return frameBuilder_.buildFrame(doc, cursor, viewport, filename, modified,
                                    chrome, selection, searchHighlight,
                                    bracketPair, wrapIndex, layout, gitMarks);
}

ChromeData GuiRenderer::bufferListChrome(
    const std::vector<std::string>& names, int selected) const {
    ChromeData data;
    data.statusBar.name = "Buffers";
    data.statusBar.estado = "SELECCIONAR";
    const int total = static_cast<int>(names.size());
    // Display-only defensivo: nunca "-1/N" aunque el caller viole la
    // precondición (0 <= selected < total). En rango válido no cambia nada.
    int pos = selected + 1;
    if (pos < 0) pos = 0;
    if (pos > total) pos = total;
    data.statusBar.right =
        std::to_string(pos) + "/" + std::to_string(total);
    return data;
}

ChromeData GuiRenderer::gitStatusListChrome(
    const std::vector<std::string>& names, int selected,
    const std::string& root, const MessageBarData& message) const {
    ChromeData data;
    // La raíz del repo se compone igual que el directorio navegado del
    // FileBrowser (y que el archivo del editor): nombre = último componente
    // (siempre completo), ruta = padre con lo que sobra del ancho
    // (ChromeLayout). Sin raíz no hay nada que colapsar.
    const auto split = chrome::splitStatusPath(root);
    data.statusBar.name = split.first;
    data.statusBar.path = split.second;
    data.statusBar.estado = "GIT STATUS";
    const int total = static_cast<int>(names.size());
    // Mismo display defensivo que bufferListChrome.
    int pos = selected + 1;
    if (pos < 0) pos = 0;
    if (pos > total) pos = total;
    data.statusBar.right =
        std::to_string(pos) + "/" + std::to_string(total);
    // A diferencia del selector de buffers, esta vista SÍ tiene MessageBar:
    // ayuda al entrar y avisos ("el archivo ya no existe", etc.).
    data.message = message;
    return data;
}

ChromeData GuiRenderer::fileListChrome(
    const std::string& path, const MessageBarData& message,
    const std::vector<FileListItem>& items, int selected, int scroll,
    const char* estado) const {
    ChromeData data;
    // El directorio navegado se compone igual que en el editor:
    // nombre = último componente (siempre completo), ruta = padre con lo que sobra del ancho
    // Antes la ruta entera iba al slot del nombre y se truncaba desde el FINAL a un
    // tope fijo, perdiendo el componente más profundo.
    const auto split = chrome::splitStatusPath(path);
    data.statusBar.name = split.first;
    data.statusBar.path = split.second;
    data.statusBar.estado = estado;
    const int total = static_cast<int>(items.size());
    // Display-only defensivo: nunca "-1/20" ni "25/20" aunque el caller
    // viole la precondición (selected en [scroll, scroll+height)).
    // En rango válido no cambia nada.
    if (total == 0) {
        data.statusBar.right = "0/0";
    } else {
        int pos = selected - scroll + 1;
        if (pos < 1) pos = 1;
        if (pos > total) pos = total;
        data.statusBar.right =
            std::to_string(pos) + "/" + std::to_string(total);
    }
    data.message = message;
    return data;
}

// Forward declarations globales (definidas después del namespace) para que
// las funciones del namespace anónimo (paintSegmentRow, etc.) puedan llamar a
// paintText/paintGridText.
#ifdef HAVE_SDL2
int paintGridText(SDL_Renderer*, GuiFont&, std::string_view, const GuiColor&,
                  int, int, int, int, bool chromeIcons = false);
int paintText(SDL_Renderer*, GuiFont&, std::string_view, const GuiColor&,
              int, int);
#endif

namespace {

constexpr int kScrollbarMinThumbPx = 24;

int scrollbarWidthPx(int cellW) {
    return std::max(12, cellW / 2);
}

// Snapshot puro del Frame (sin SDL): copia texto+rol por segmento para
// tests sin ventana. Incluye Selection (selección o highlight de búsqueda,
// ya fusionados por FrameBuilder), BracketMatch, sintaxis y CurrentLine.
void snapshotFrameContent(const Frame& f,
                          std::vector<GuiContentRow>& out) {
    out.clear();
    out.reserve(f.contentRows.size());
    for (const auto& row : f.contentRows) {
        GuiContentRow gr;
        gr.isCurrentLine = row.isCurrentLine;
        gr.gitMark = row.gitMark;
        gr.gitDeletedAbove = row.gitDeletedAbove;
        gr.gitDeletedBelow = row.gitDeletedBelow;
        gr.segs.reserve(row.segs.size());
        for (const auto& s : row.segs) {
            GuiContentSeg gs;
            gs.text.assign(s.text.data(), s.text.size());
            gs.role = s.role;
            gr.segs.push_back(std::move(gs));
        }
        out.push_back(std::move(gr));
    }
}

#ifdef HAVE_SDL2
// ¿Vive este cursor como barra visible dentro del chrome? Solo esas barras
// ensucian el chrome al dibujarse/borrarse (las de contenido ensucian su
// fila vía markCursorRow; los bloques fijos se deciden por cambio de celda).
// P2: el caller la evalúa con el cursor ANTERIOR y el nuevo.
bool isChromeBar(const FrameCursor& c, const Layout& layout) {
    if (!c.visible || c.shape != FrameCursorShape::Bar || !c.cell.valid())
        return false;
    const int r0 = layout.chrome.row, r1 = r0 + layout.chrome.height;
    return c.cell.row >= r0 && c.cell.row < r1;
}
#endif

// La composición de las líneas de los modales vive en
// rendering/ListLines.h (compartida con TTY): acá solo se snapshot/pinta.

#ifdef HAVE_SDL2
// Glifo bajo el cursor Block para inversión (paridad visual con el TTY,
// que mantiene el carácter legible sobre el bloque). Puro, sin SDL: se
// resuelve desde el Frame / líneas del modal + Layout, sin leer píxeles.
//   hasGlyph=false -> celda vacía/espacio o fuera de contenido: solo fill.
//   hasGlyph=true  -> `text` es la celda UTF-8 (1 col; 2 si ancha líder) a
//                    repintar sobre el fondo del cursor, con fg según la
//                    política de guichrome::cursorGlyphFg (inversión exacta
//                    con el fondo efectivo o fallback de contraste).
// `cellBg` es el fondo EFECTIVO de la celda (styleFor con rol + línea
// actual en contenido; estilo de lista en modales). Sin fuente el caller
// hace solo fill (modo degradado): el resolver igual devuelve glifo + bg.
struct BlockGlyph {
    std::string text;
    int widthCols = 1;
    bool hasGlyph = false;
    GuiColor cellBg{};
    bool hasCellBg = false;
};

// Celda visual encontrada por el recorrido compartido de abajo: `text`
// con sus bytes UTF-8 y `widthCols` (2 si líder ancha). `empty=true`
// significa "sin glifo que repintar, solo fill": espacio (el fill ya es el
// fondo), segunda mitad de un carácter ancho (se deja solo fill para no
// desalinear la textura de 2 celdas sobre 1; esa posición es inalcanzable
// por el cursor: Cursor::visualColumn alinea a inicio de celda, ver test
// cursor_visual_siempre_en_inicio_de_celda) o expansión de tab (defensiva,
// ver contrato de scanSegmentCells).
struct CellHit {
    std::string text;
    int widthCols = 1;
    bool empty = true;
};

// ÚNICA implementación del recorrido de celdas visuales (la usan el
// contenido por segmentos y las listas de a una línea: no duplicar).
// Escanea UN segmento visual `sv` con `absCol` (in/out: columna visual del
// inicio/fin del segmento, para encadenar piezas sin doble contabilidad de
// anchos ni chrome::colCount en la localización). Si `relCol` cae en este
// segmento describe la celda en `hit` y devuelve true (haya o no glifo);
// si no, avanza `absCol` hasta el final del segmento y devuelve false.
// Contrato de entrada: texto VISUAL (tabs ya expandidos, sin ANSI) con
// celdas nunca partidas entre piezas. En contenido lo garantiza
// FrameBuilder::buildContentRow (expandTabsInto antes de segmentar, cortes
// vía utf8::range); en modales, la composición de ListLines.h ("  nombre",
// "/", "  ~") nunca emite tabs. La rama de '\t' es solo defensiva ante
// una violación de contrato (un tab crudo): su expansión se trata como
// vacía (solo fill). Mide con utf8::cellWidth/cellLen, las mismas
// primitivas de utf8::columnOf/range del FrameBuilder y el pintor.
// Sin caché adicional a propósito: el cursor resuelve una sola celda por
// frame y el trabajo está acotado al ancho de la fila.
bool scanSegmentCells(std::string_view sv, int& absCol, int relCol,
                      CellHit& hit) {
    const int n = static_cast<int>(sv.size());
    int i = 0;
    while (i < n) {
        if (sv[i] == '\t') {
            const int w = utf8::TAB_WIDTH - (absCol % utf8::TAB_WIDTH);
            if (relCol >= absCol && relCol < absCol + w) {
                hit = CellHit{};
                return true;
            }
            absCol += w;
            ++i;
            continue;
        }
        int len = utf8::cellLen(sv, i, n);
        if (len <= 0) len = 1;
        if (i + len > n) len = n - i;
        int w = utf8::cellWidth(sv, i, n);
        if (w <= 0) w = 1;
        if (relCol >= absCol && relCol < absCol + w) {
            if (w > 1 && relCol != absCol) {
                hit = CellHit{};
                return true;
            }
            hit.text.assign(sv.data() + i, static_cast<size_t>(len));
            if (hit.text.empty() || hit.text == " ") {
                hit = CellHit{};
                return true;
            }
            hit.widthCols = (w == 2) ? 2 : 1;
            hit.empty = false;
            return true;
        }
        absCol += w;
        i += len;
    }
    return false;
}

// Extrae la celda visual en `targetCol` sobre UNA línea (vía de modales).
// Misma convención histórica: devuelve false si no hay glifo que repintar
// (más allá del texto, espacio, 2ª mitad de ancho doble o tab).
bool cellGlyphAt(const std::string& line, int targetCol, std::string& out,
                 int& outW) {
    if (targetCol < 0) return false;
    int absCol = 0;
    CellHit hit;
    if (!scanSegmentCells(line, absCol, targetCol, hit)) return false;
    if (hit.empty) return false;
    out = hit.text;
    outW = hit.widthCols;
    return true;
}

// Resuelve el glifo bajo un cursor Block en contenido del editor
// (filas del Frame: gutter + texto ya expandido + fillers CurrentLine).
// Fuera del área de contenido o más allá de las celdas -> sin glifo.
// El fondo efectivo sale de styleFor (rol + línea actual): es lo que
// alimenta la inversión exacta de cursorGlyphFg.
//
// Recorrido de celdas sobre los segmentos en orden, con la misma
// contabilidad visual que el pintor (paintFrameContent emite los segmentos
// en orden y cada celda ocupa absCol creciente), a través del núcleo
// compartido scanSegmentCells (el mismo que la vía de modales: una sola
// implementación, sin chrome::colCount en la localización).
//
// Marco de coordenadas (sin doble conteo del gutter): relCol resta el
// ORIGEN del contenido (layout.content.col) y los segmentos se recorren
// desde ese mismo origen, con el gutter como primer segmento — igual que
// el pintor (basePx = content.col). La celda ya trae el gutter incluido
// (editorCursorPos suma gutterW a la columna visual), así que restar el
// gutter además del origen desplazaría el glifo una celda. Ver test
// gui_sdl_cursor_block_gutter_no_desplaza_glifo.
//
// Contratos de FrameBuilder::buildContentRow en los que se apoya (ver
// scanSegmentCells): texto con tabs expandidos y segmentos que nunca
// parten celdas.
BlockGlyph blockGlyphInContent(const Frame& f, const FrameCursor& cursor,
                               const Layout& layout, bool dark) {
    BlockGlyph g;
    if (!cursor.visible || !cursor.cell.valid()) return g;
    const int relRow = cursor.cell.row - layout.content.row;
    const int relCol = cursor.cell.col - layout.content.col;
    if (relRow < 0 || relCol < 0) return g;
    if (relRow >= static_cast<int>(f.contentRows.size())) return g;
    if (relCol >= layout.content.width) return g;
    const StyledRow& row = f.contentRows[static_cast<size_t>(relRow)];
    int absCol = 0;
    for (const auto& seg : row.segs) {
        const GuiColor segBg =
            guichrome::styleFor(seg.role, row.isCurrentLine, dark).bg;
        const std::string_view sv(seg.text.data(), seg.text.size());
        CellHit hit;
        if (!scanSegmentCells(sv, absCol, relCol, hit)) continue;
        g.cellBg = segBg;
        g.hasCellBg = true;
        if (hit.empty) return g;  // espacio, 2ª mitad o tab: solo fill
        g.text = std::move(hit.text);
        g.widthCols = hit.widthCols;
        g.hasGlyph = true;
        return g;
    }
    return g;
}

// Resuelve el glifo bajo un cursor Block en listas modales
// (BufferSelector/FileBrowser: líneas "  nombre" + "~" de relleno).
// El cursor de lista siempre cae en col 0 (espacio) en la práctica, pero
// se resuelve genérico por si la geometría se mueve. El fondo efectivo es
// el de la fila (ListSelected si es la destacada, base si no); el relleno
// "~" no cambia el fondo, solo el fg tenue del texto.
// `selectedRow` es relativo al contenido (igual que paintListContent).
BlockGlyph blockGlyphInList(const std::vector<ListLine>& lines,
                            const FrameCursor& cursor, const Layout& layout,
                            bool dark, int selectedRow) {
    BlockGlyph g;
    if (!cursor.visible || !cursor.cell.valid()) return g;
    const int relRow = cursor.cell.row - layout.content.row;
    const int relCol = cursor.cell.col - layout.content.col;
    if (relRow < 0 || relCol < 0) return g;
    if (relRow >= static_cast<int>(lines.size())) return g;
    if (relCol >= layout.content.width) return g;
    const StyleRole role = (relRow == selectedRow) ? StyleRole::ListSelected
                                                   : StyleRole::Default;
    g.cellBg = guichrome::styleFor(role, false, dark).bg;
    g.hasCellBg = true;
    const std::string& text = lines[static_cast<size_t>(relRow)].text;
    std::string glyph;
    int w = 1;
    if (cellGlyphAt(text, relCol, glyph, w)) {
        g.text = std::move(glyph);
        g.widthCols = (w == 2) ? 2 : 1;
        g.hasGlyph = true;
    }
    return g;
}

// Resuelve el glifo bajo un cursor Block sobre el SNAPSHOT de contenido
// (GuiContentRow: texto propio + rol + línea actual), sin Frame.
// Espejo exacto de blockGlyphInContent pero sobre el DTO cacheado: mismo
// recorrido (scanSegmentCells compartido), mismo fondo efectivo
// (styleFor por segmento) y mismo marco de coordenadas (origen del
// contenido, gutter incluido como primer segmento, igual que el pintor).
// La usa el camino rápido de cursor-move, que no construye el Frame y por
// tanto no puede resolver vía blockGlyphInContent; la paridad visual con el
// camino completo se congela en tests de píxeles (SDL dummy) y de DTO.
BlockGlyph blockGlyphInSnapshot(const std::vector<GuiContentRow>& rows,
                                const Layout& layout,
                                const FrameCursor& cursor, bool dark) {
    BlockGlyph g;
    if (!cursor.visible || !cursor.cell.valid()) return g;
    const int relRow = cursor.cell.row - layout.content.row;
    const int relCol = cursor.cell.col - layout.content.col;
    if (relRow < 0 || relCol < 0) return g;
    if (relRow >= static_cast<int>(rows.size())) return g;
    if (relCol >= layout.content.width) return g;
    const GuiContentRow& row = rows[static_cast<size_t>(relRow)];
    int absCol = 0;
    for (const auto& seg : row.segs) {
        const GuiColor segBg =
            guichrome::styleFor(seg.role, row.isCurrentLine, dark).bg;
        const std::string_view sv(seg.text.data(), seg.text.size());
        CellHit hit;
        if (!scanSegmentCells(sv, absCol, relCol, hit)) continue;
        g.cellBg = segBg;
        g.hasCellBg = true;
        if (hit.empty) return g;  // espacio, 2ª mitad o tab: solo fill
        g.text = std::move(hit.text);
        g.widthCols = hit.widthCols;
        g.hasGlyph = true;
        return g;
    }
    return g;
}

#endif

// Igualdad de selecciones opcionales (el highlight es función de sus
// extremos; dos renders con la misma selección pintan lo mismo por fila).
// Selection no define operator==: se compara campo a campo.
bool sameOptSelection(const std::optional<Selection>& a,
                      const std::optional<Selection>& b) {
    if (!a.has_value() || !b.has_value())
        return a.has_value() == b.has_value();
    return a->anchor == b->anchor && a->position == b->position;
}

void paintSegmentRow(SDL_Renderer* r, GuiFont& font, bool dark,
                     int basePx, int basePy, int cw, int ch,
                     const char* text, size_t len, StyleRole role,
                     bool isCurrentLine, int& colCells) {
    // PERF(GUI): este es el punto caliente probable del pintado, a medir
    // cuando empiece el trabajo de performance GUI (hoy no se optimiza: la
    // GUI primero tiene que funcionar). Costo POR SEGMENTO y por frame:
    //   - 1 alloc de heap (la vista se copia a la clave NUL-terminada del
    //     caché dentro de GuiFont::textTexture),
    //   - 1 lookup en el caché de texturas (clave por texto+color),
    //   - 1 SDL_RenderCopy + 1 fill de fondo.
    // Con syntax highlighting una línea se fragmenta en muchos segmentos
    // (keyword | identifier | punctuation | string | comment | ...) y eso
    // multiplica el trabajo por frame. Interactúa además con el caché
    // acotado de GuiFont (LRU de una evicción por inserción sobre el tope):
    // más segmentos por frame = más entradas = más evicciones.
    // Al medir, empezar por: segmentos/frame, hit rate y evicciones del
    // caché, y cantidad de RenderCopy. Candidatas (no implementar a ciegas):
    // coalescer runs contiguos del mismo estilo, o cachear filas ya
    // compuestas. NOTA: no pasar (text,len) directo a SDL_ttf: el segmento
    // puede no terminar en NUL; GuiFont::textTexture ya hace la copia segura.
    const std::string_view view(text, len);
    const int cols = chrome::colCount(view);
    if (cols <= 0) return;
    // Las celdas Git no llevan texto: la geometría la pinta paintGitMarker.
    // Se conserva el avance de columna para que el resto de segmentos quede
    // alineado (el cursor nunca cae en esta celda).
    if (role == StyleRole::GitAdded || role == StyleRole::GitModified ||
        role == StyleRole::GitDeleted) {
        colCells += cols;
        return;
    }
    const guichrome::GuiStyle st = guichrome::styleFor(role, isCurrentLine, dark);
    SDL_Rect bg{basePx + colCells * cw, basePy, cols * cw, ch};
    SDL_SetRenderDrawColor(r, st.bg.r, st.bg.g, st.bg.b, st.bg.a);
    SDL_RenderFillRect(r, &bg);
    paintText(r, font, view, st.fg, bg.x, bg.y);
    colCells += cols;
}

// Color de fondo del fill de una fila hasta activeRightPx (incluye el gap
// horizontal). Debe coincidir con el fondo de los segmentos de relleno de la
// fila, o el residuo sub-celda queda con otro color.
static GuiColor rowFillBg(bool isCurrentLine, bool dark) {
    return guichrome::styleFor(
               isCurrentLine ? StyleRole::CurrentLine : StyleRole::Default,
               isCurrentLine, dark).bg;
}

// Marcas Git del gutter (GUI): barra fina de píxeles para Added/Modified y
// triángulo para borrados en los límites. La fila ya tiene su fondo pintado
// (paintFrameContent/paintSnapshotRow); acá solo se dibuja la geometría.
// El marcador vive en la columna 0 del gutter (antes del número).
void paintGitMarker(SDL_Renderer* r, bool dark, const Layout& layout,
                    int relRow, const GuiContentRow& row,
                    const GutterMetrics& gutter, int cw, int ch) {
    if (gutter.markerField <= 0 || cw <= 0 || ch <= 0) return;
    const int py = (layout.content.row + relRow) * ch;
    const int markerPx = layout.content.col * cw;
    const int barW = gitMarkerBarWidthPx(cw);
    // Barra vertical: alineada al borde superior de la fila.
    if (row.gitMark == GitLineMark::Added ||
        row.gitMark == GitLineMark::Modified) {
        const StyleRole role = row.gitMark == GitLineMark::Added
                                   ? StyleRole::GitAdded
                                   : StyleRole::GitModified;
        const GuiColor c = guichrome::colorFor(role, dark);
        SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
        SDL_Rect bar{markerPx, py, barW, ch};
        SDL_RenderFillRect(r, &bar);
    }
    // Triángulo (borrado): centrado en la celda del marcador.
    if (row.gitDeletedAbove || row.gitDeletedBelow) {
        const GuiColor c = guichrome::colorFor(StyleRole::GitDeleted, dark);
        SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
        const int size = std::max(3, std::min(cw / 2, ch / 2));
        const int cx = markerPx + std::max(0, (cw - size) / 2);
        for (int i = 0; i < size; ++i) {
            const int lineW = std::max(1, size - i);
            const int x = cx + (size - lineW) / 2;
            const int y = row.gitDeletedAbove ? (py + i) : (py + ch - 1 - i);
            SDL_Rect line{x, y, lineW, 1};
            SDL_RenderFillRect(r, &line);
        }
    }
}

// Ícono git de la rama en la StatusBar (GUI): fallback de PÍXELES cuando la
// fuente no trae el glifo. Las fuentes default de la GUI (DejaVu/Liberation/
// Noto Sans Mono) no incluyen el glifo Nerd Font de chrome::kStatusBranchIcon
// y paintGridText dejaría la celda en blanco; acá se dibuja un mini grafo de
// rama —tronco vertical con nodo al pie y diagonal hasta el nodo superior
// derecho— con el fg del segmento dentro de la caja de la celda. Mismo
// precedente que paintGitMarker: la geometría git de la GUI no depende de la
// fuente. paintGridText SOLO invoca esto cuando la fuente principal y la de
// emoji carecen del glifo Y el pintado es del StatusBar (chromeIcons): con
// una Nerd Font se pinta el glifo real; un U+E0A0 dentro del contenido de un
// documento o del texto del usuario del MessageBar queda como cualquier
// glifo ausente (celda en blanco), no como el ícono git.
void paintBranchIconPixels(SDL_Renderer* r, const GuiColor& fg, int px, int py,
                           int cols, int cw, int ch) {
    if (cols <= 0 || cw <= 0 || ch <= 0) return;
    const int boxW = cols * cw;
    // Celdas degeneradas (tallas de fuente extremas): con menos de 4 px de
    // ancho/alto ningún trazo ni nodo cabe entero sin invadir celdas
    // vecinas; se deja la celda en blanco (comportamiento histórico) en vez
    // de desbordar la caja. Con la celda default (9x18) y cualquier
    // --font-size razonable esto nunca se activa.
    if (boxW < 4 || ch < 4) return;
    SDL_SetRenderDrawColor(r, fg.r, fg.g, fg.b, fg.a);

    // Trazo y nodo proporcionales a la celda. El nodo es más ancho que el
    // trazo para leerse como commit y no como un engrosamiento del tronco.
    const int stroke = std::max(2, boxW / 5);
    const int ds = std::max(3, std::min(boxW * 2 / 5, ch / 4));

    // Tronco (rama principal): vertical, centrado al 30% del ancho. Llega
    // hasta el nodo del pie (se solapan, nunca quedan separados).
    const int trunkCx = px + boxW * 30 / 100;
    const int trunkTop = py + ch * 25 / 100;
    const int trunkBot = py + ch * 67 / 100;
    SDL_Rect trunk{trunkCx - stroke / 2, trunkTop, stroke,
                   trunkBot - trunkTop};
    SDL_RenderFillRect(r, &trunk);

    // Nodo al pie del tronco (commit de la main).
    const int botCy = py + ch * 71 / 100;
    SDL_Rect nBot{trunkCx - ds / 2, botCy - ds / 2, ds, ds};
    SDL_RenderFillRect(r, &nBot);

    // Diagonal (la rama que se separa): banda de `stroke` px fila por fila,
    // del medio del tronco hasta el borde inferior del nodo superior
    // derecho (encajan sin hueco y sin fundirse: el nodo sigue viéndose
    // como cuadrado entero).
    const int tipCx = px + boxW * 72 / 100;
    const int tipCy = py + ch * 27 / 100;
    const int diagFromY = py + ch * 49 / 100;
    const int diagToX = tipCx - ds / 2;
    const int diagToY = tipCy + ds / 2;
    const int dy = std::max(1, diagFromY - diagToY);
    for (int y = diagToY; y <= diagFromY; ++y) {
        const int x = trunkCx + (diagToX - trunkCx) * (diagFromY - y) / dy;
        SDL_Rect seg{x - stroke / 2, y, stroke, 1};
        SDL_RenderFillRect(r, &seg);
    }

    // Nodo en la punta de la rama.
    SDL_Rect nTip{tipCx - ds / 2, tipCy - ds / 2, ds, ds};
    SDL_RenderFillRect(r, &nTip);
}

// Contenido del editor: filas del Frame con gutter + sintaxis + Selection
// (selección y highlight de búsqueda comparten rol) + BracketMatch +
// fondo de línea actual. Sin SDL es no-op (el snapshot ya se guardó).
// El fondo de cada fila se extiende hasta rightSpacerPx para cubrir el ancho
// completo del frame activo (pseudo columna).
void paintFrameContent(SDL_Renderer* r, GuiFont& font, bool dark,
                       const Layout& layout, const Frame& f,
                       int activeRightPx) {
    const int cw = font.cellW();
    const int ch = font.cellH();
    if (cw <= 0 || ch <= 0) return;
    for (size_t row = 0; row < f.contentRows.size(); ++row) {
        const StyledRow& fr = f.contentRows[row];
        const int py = (layout.content.row + static_cast<int>(row)) * ch;
        const int basePx = layout.content.col * cw;
        // Fondo de la fila desde basePx hasta el borde derecho activo del
        // frame, sin asumir que el contenido empieza en X=0.
        const int rowWpx = activeRightPx - basePx;
        {
            const GuiColor fillBg = rowFillBg(fr.isCurrentLine, dark);
            SDL_Rect fill{basePx, py, rowWpx, ch};
            SDL_SetRenderDrawColor(r, fillBg.r, fillBg.g, fillBg.b, fillBg.a);
            SDL_RenderFillRect(r, &fill);
        }
        int colCells = 0;
        for (const auto& seg : fr.segs) {
            paintSegmentRow(r, font, dark, basePx, py, cw, ch,
                            seg.text.data(), seg.text.size(), seg.role,
                            fr.isCurrentLine, colCells);
        }
        GuiContentRow markerRow;
        markerRow.gitMark = fr.gitMark;
        markerRow.gitDeletedAbove = fr.gitDeletedAbove;
        markerRow.gitDeletedBelow = fr.gitDeletedBelow;
        paintGitMarker(r, dark, layout, static_cast<int>(row), markerRow,
                       f.gutter, cw, ch);
    }
}

// Contenido de los modales: una línea por fila visible; la seleccionada va
// con fondo ListSelected (== CurrentLine). `selectedRow` es relativo al
// contenido (selected-scroll en FileBrowser, selected en BufferSelector);
// -1 = ninguna destacada (args inválidos o lista vacía). El estilo tenue
// del relleno sale del flag filler (nunca de comparar el texto: un archivo
// real "~" tiene el mismo texto "  ~" pero filler=false).
void paintListContent(SDL_Renderer* r, GuiFont& font, bool dark,
                      const Layout& layout,
                      const std::vector<ListLine>& lines, int selectedRow,
                      int activeRightPx) {
    const int cw = font.cellW();
    const int ch = font.cellH();
    if (cw <= 0 || ch <= 0) return;
    for (size_t row = 0; row < lines.size(); ++row) {
        const bool sel = (static_cast<int>(row) == selectedRow);
        const StyleRole role =
            sel ? StyleRole::ListSelected : StyleRole::Default;
        const guichrome::GuiStyle st = guichrome::styleFor(role, false, dark);
        const int py = (layout.content.row + static_cast<int>(row)) * ch;
        const int px = layout.content.col * cw;
        const std::string& text = lines[row].text;
        const int cols = chrome::colCount(text);
        // Fondo de la fila: se extiende hasta el borde derecho activo.
        const int rowWpx = activeRightPx - px;
        SDL_Rect bg{px, py, rowWpx, ch};
        SDL_SetRenderDrawColor(r, st.bg.r, st.bg.g, st.bg.b, st.bg.a);
        SDL_RenderFillRect(r, &bg);
        if (!lines[row].filler) {
            paintText(r, font, text, st.fg, px, py);
        } else if (cols > 0) {
            // Relleno "~" con tono tenue (marker). El flag filler decide:
            // un archivo real "~" tiene el mismo texto pero filler=false.
            const GuiColor mfg =
                guichrome::colorFor(StyleRole::Marker, dark);
            paintText(r, font, text, mfg, px, py);
        }
    }
}
// Repintado parcial (caché por línea): pinta UNA fila de contenido desde el
// snapshot (texto+rol+línea actual, la misma fuente que el full). El fondo
// de la fila se limpia primero con el fondo efectivo (styleFor por
// segmento, igual que paintSegmentRow) así que no hace falta RenderClear:
// las filas limpias del backbuffer se conservan intactas entre Presents.
void paintSnapshotRow(SDL_Renderer* r, GuiFont& font, bool dark,
                      const Layout& layout, int relRow,
                      const GuiContentRow& row, const GutterMetrics& gutter,
                      int activeRightPx) {
    const int cw = font.cellW();
    const int ch = font.cellH();
    if (cw <= 0 || ch <= 0) return;
    const int py = (layout.content.row + relRow) * ch;
    const int basePx = layout.content.col * cw;
    // Fondo de la fila desde basePx hasta el borde derecho activo del frame.
    // Si la fila es la línea actual, usa el estilo CurrentLine para el fondo
    // del gap, no el fondo general, así la selección visual no se corta.
    const int rowWpx = activeRightPx - basePx;
    {
        const GuiColor fillBg = rowFillBg(row.isCurrentLine, dark);
        SDL_Rect fill{basePx, py, rowWpx, ch};
        SDL_SetRenderDrawColor(r, fillBg.r, fillBg.g, fillBg.b, fillBg.a);
        SDL_RenderFillRect(r, &fill);
    }
    int colCells = 0;
    for (const auto& seg : row.segs) {
        paintSegmentRow(r, font, dark, basePx, py, cw, ch, seg.text.data(),
                        seg.text.size(), seg.role, row.isCurrentLine,
                        colCells);
    }
    paintGitMarker(r, dark, layout, relRow, row, gutter, cw, ch);
}

// Una fila de modal (fondo de fila completa + texto o "~" tenue).
// Misma composición que paintListContent pero para una sola fila.
void paintSnapshotListRow(SDL_Renderer* r, GuiFont& font, bool dark,
                          const Layout& layout, int relRow, const ListLine& line,
                          bool selected, int activeRightPx) {
    const int cw = font.cellW();
    const int ch = font.cellH();
    if (cw <= 0 || ch <= 0) return;
    const StyleRole role =
        selected ? StyleRole::ListSelected : StyleRole::Default;
    const guichrome::GuiStyle st = guichrome::styleFor(role, false, dark);
    const int py = (layout.content.row + relRow) * ch;
    const int px = layout.content.col * cw;
    const std::string& text = line.text;
    const int cols = chrome::colCount(text);
    // Fondo de la fila: se extiende hasta el borde derecho activo.
    const int rowWpx = activeRightPx - px;
    SDL_Rect bg{px, py, rowWpx, ch};
    SDL_SetRenderDrawColor(r, st.bg.r, st.bg.g, st.bg.b, st.bg.a);
    SDL_RenderFillRect(r, &bg);
    if (!line.filler) {
        paintText(r, font, text, st.fg, px, py);
    } else if (cols > 0) {
        const GuiColor mfg = guichrome::colorFor(StyleRole::Marker, dark);
        paintText(r, font, text, mfg, px, py);
    }
}

// Cursor de contenido/lista (bloque con glifo invertido / barra 2px), sin
// Present. NUNCA pinta el cursor de la MessageBar: ese pertenece
// exclusivamente a paintMessageBarOverlay (ver isChromeBar).
void paintContentCursor(SDL_Renderer* r, GuiFont& font, bool dark,
                        const Layout& layout, const FrameCursor& cursor,
                        bool cursorShown, const Frame* contentFrame,
                        const std::vector<ListLine>* listLines,
                        int listSelectedRow) {
    if (!cursorShown || !cursor.visible || !cursor.cell.valid()) return;
    // El cursor Bar de un prompt vive en la MessageBar y lo pinta el
    // overlay en coordenadas de ventana. Pintarlo acá (coordenadas de
    // grilla) lo duplicaría.
    if (isChromeBar(cursor, layout)) return;
    const int cw = font.cellW();
    const int ch = font.cellH();
    if (cw <= 0 || ch <= 0) return;
    const GuiColor cc = guichrome::cursorColor(dark);
    const int px = cursor.cell.col * cw;
    const int py = cursor.cell.row * ch;
    if (cursor.shape == FrameCursorShape::Bar) {
        SDL_SetRenderDrawColor(r, cc.r, cc.g, cc.b, cc.a);
        SDL_Rect crect{px, py, 2, ch};
        SDL_RenderFillRect(r, &crect);
        return;
    }
    BlockGlyph glyph;
    if (contentFrame) {
        glyph = blockGlyphInContent(*contentFrame, cursor, layout, dark);
    } else if (listLines) {
        glyph = blockGlyphInList(*listLines, cursor, layout, dark,
                                 listSelectedRow);
    }
    const int wpx =
        (glyph.hasGlyph && glyph.widthCols == 2) ? 2 * cw : cw;
    SDL_SetRenderDrawColor(r, cc.r, cc.g, cc.b, cc.a);
    SDL_Rect crect{px, py, wpx, ch};
    SDL_RenderFillRect(r, &crect);
    if (glyph.hasGlyph && font.ok()) {
        const GuiColor cellBg = glyph.hasCellBg
                                    ? glyph.cellBg
                                    : guichrome::background(dark);
        const GuiColor fg = guichrome::cursorGlyphFg(cellBg, dark);
        paintGridText(r, font, glyph.text, fg, px, py, cw, ch);
    }
}

// Pinta el StatusBar en una posición y dada (coordenadas útiles + topInset).
// Única implementación de los segmentos/estilos del StatusBar.
void paintStatusBarAt(SDL_Renderer* r, GuiFont& font, bool dark,
                      const ChromeData& chromeData, StyleRole accent,
                      const Layout& layout, int cw, int ch,
                      int statusTop, int topInset, int chromeWidthPx) {
    if (layout.chrome.height < 1 || layout.chrome.width <= 0) return;
    const int totalWpx = chromeWidthPx;
    const int baseX = layout.chrome.col * cw;
    const GuiColor sbg = guichrome::statusBackground(dark);
    SDL_Rect srect{baseX, topInset + statusTop, totalWpx, ch};
    SDL_SetRenderDrawColor(r, sbg.r, sbg.g, sbg.b, sbg.a);
    SDL_RenderFillRect(r, &srect);
    if (font.ok()) {
        const std::vector<guichrome::GuiChromeSeg> segs =
            guichrome::statusSegments(chromeData.statusBar, accent,
                                      layout.chrome.width);
        int consumed = 0;
        const int y = topInset + statusTop;
        for (const auto& sg : segs) {
            if (sg.text.empty()) continue;
            const int cols = chrome::colCount(sg.text);
            const bool onlySpaces =
                sg.text.find_first_not_of(' ') == std::string::npos;
            if (!onlySpaces) {
                const GuiColor fg = guichrome::colorFor(sg.role, dark);
                paintGridText(r, font, sg.text, fg,
                              baseX + consumed * cw, y, cw, ch,
                              /*chromeIcons=*/true);
            }
            consumed += cols;
        }
    }
}

// Pinta la MessageBar sobre el destino de VENTANA (target por defecto):
// rellena la banda visible, dibuja el texto centrado y el cursor Bar. Es el
// ÚNICO dueño del cursor de MessageBar. Recibe la geometría ya resuelta
// (ChromePaintGeometry): no reinterpreta modos ni duplica el centrado.
void paintMessageBarOverlay(SDL_Renderer* r, GuiFont& font, bool dark,
                            const Layout& layout, const ChromeData& chromeData,
                            const FrameCursor& cursor, bool cursorShown,
                            int ch, int topInset,
                            const guichrome::ChromePaintGeometry& geometry,
                            int& cursorPaints) {
    const int cw = font.cellW();
    if (cw <= 0 || ch <= 0 || layout.chrome.width <= 0) return;
    if (layout.chrome.height < 2) {
        // Sin MessageBar: solo posible cola del StatusBar en modo legacy.
        if (geometry.statusTailHeight > 0) {
            const GuiColor sbg = guichrome::statusBackground(dark);
            SDL_SetRenderDrawColor(r, sbg.r, sbg.g, sbg.b, sbg.a);
            SDL_Rect rest{layout.chrome.col * cw,
                          topInset + geometry.statusTailTop,
                          geometry.statusTailWidth, geometry.statusTailHeight};
            SDL_RenderFillRect(r, &rest);
        }
        return;
    }
    if (geometry.messageBandHeight <= 0) return;
    const int baseX = layout.chrome.col * cw;
    const int bandW = layout.chrome.width * cw;
    const GuiColor mbg = guichrome::messageBackground(dark);
    SDL_Rect band{baseX, topInset + geometry.messageBandTop, bandW,
                  geometry.messageBandHeight};
    SDL_SetRenderDrawColor(r, mbg.r, mbg.g, mbg.b, mbg.a);
    SDL_RenderFillRect(r, &band);
    if (font.ok()) {
        const std::vector<guichrome::GuiChromeSeg> segs =
            guichrome::messageSegments(chromeData.message,
                                       layout.chrome.width);
        int consumed = 0;
        for (const auto& sg : segs) {
            if (sg.text.empty()) continue;
            const int cols = chrome::colCount(sg.text);
            const bool onlySpaces =
                sg.text.find_first_not_of(' ') == std::string::npos;
            if (!onlySpaces) {
                const GuiColor fg = guichrome::colorFor(sg.role, dark);
                // SIN chromeIcons: el MessageBar puede contener texto del
                // usuario (prompts con input: Búsqueda, Ir a fila, Guardar
                // como, Renombrar) y un U+E0A0 ahí es un carácter más, no el
                // ícono git. El fallback de íconos es solo del StatusBar.
                paintGridText(r, font, sg.text, fg,
                              baseX + consumed * cw,
                              topInset + geometry.messageTextTop, cw, ch);
            }
            consumed += cols;
        }
    }
    // Cursor Bar en la fila del MessageBar (prompts con input): misma
    // referencia vertical que el texto; no toca la geometría de otras filas.
    if (cursorShown && cursor.visible && cursor.cell.valid() &&
        cursor.shape == FrameCursorShape::Bar &&
        cursor.cell.row == layout.chrome.row + 1) {
        const GuiColor cc = guichrome::cursorColor(dark);
        const int px = cursor.cell.col * cw;
        const int py = topInset + geometry.messageTextTop;
        SDL_SetRenderDrawColor(r, cc.r, cc.g, cc.b, cc.a);
        SDL_Rect crect{px, py, 2, ch};
        SDL_RenderFillRect(r, &crect);
        ++cursorPaints;
    }
}

// Con barra de título propia el contenido se pinta en un viewport que
// empieza debajo de ella. El RenderClear sigue limpiando toda la ventana
// (no respeta viewport), y el cierre restaura el viewport completo antes de
// los overlays.
void beginContentViewport(SDL_Renderer* r, int topInset, int drawableW,
                          int drawableH) {
    if (topInset <= 0) return;
    if (drawableH <= topInset) return;
    SDL_Rect vp{0, topInset, drawableW, drawableH - topInset};
    SDL_RenderSetViewport(r, &vp);
}

// ÚNICO pintor de chrome (StatusBar + MessageBar + title bar). Debe llamarse
// con el viewport restaurado al target completo, después del contenido.
// No interpreta modos: pinta la geometría ya resuelta por
// updateChromeGeometry (anclada o legacy). El gap solo se rellena cuando
// geometry.gapHeight > 0 (modo anclado).
void paintWindowChromeOverlays(SDL_Renderer* r, GuiFont& font, bool dark,
                               const Layout& layout,
                               const ChromeData& chromeData,
                               StyleRole accent,
                               const FrameCursor& cursor, bool cursorShown,
                               int ch, int topInset,
                               const GuiTitleBar* titleBar,
                               const guichrome::ChromePaintGeometry& geometry,
                               int& chromePaintCalls, int& cursorPaints,
                               int drawableW, int drawableH,
                               int chromeLeftPx, int chromeRightPx,
                               int /*chromeTopPx*/, int /*chromeBottomPx*/) {
    ++chromePaintCalls;
    SDL_RenderSetViewport(r, nullptr);

    // Fase 2: métricas del drawable ya medidas por el dueño del ciclo
    // (GuiRunLoop::applyWindowSize -> setDrawableMetrics): el chrome se
    // pinta con la geometría resuelta sobre las mismas métricas que el
    // loop usó para la grilla (drawable completo, sin re-medir).
    const int outW = drawableW;
    const int outH = drawableH;
    const int H = outH - topInset;
    if (H <= 0) return;

    // 1. Residuo entre contenido y chrome (solo anclado): background.
    //    El gap se rellena hasta chromeRightPx (incluye rightSpacerPx en
    //    modo exacto para no dejar franjas sin pintar).
    if (geometry.gapHeight > 0) {
        const int baseX = chromeLeftPx;
        const int bandW = chromeRightPx - chromeLeftPx;
        const GuiColor bg = guichrome::background(dark);
        SDL_Rect gap{baseX, topInset + geometry.gapTop, bandW,
                     geometry.gapHeight};
        SDL_SetRenderDrawColor(r, bg.r, bg.g, bg.b, bg.a);
        SDL_RenderFillRect(r, &gap);
    }

    // 2. StatusBar (en ambos modos: la geometría trae su fila).
    //    El fondo del StatusBar se extiende hasta chromeRightPx.
    paintStatusBarAt(r, font, dark, chromeData, accent, layout,
                     font.cellW(), ch, geometry.statusTop, topInset,
                     chromeRightPx - chromeLeftPx);

    // 3. MessageBar: fondo, texto y cursor Bar.
    paintMessageBarOverlay(r, font, dark, layout, chromeData, cursor,
                           cursorShown, ch, topInset, geometry, cursorPaints);

    // 4. Barra de título propia (si existe).
    if (titleBar && topInset > 0) {
        titleBar->paint(r, font, outW, topInset, dark);
    }
}

// Cursor del contenido resuelto desde el SNAPSHOT (GuiContentRow), sin Frame.
// Espejo de la rama de contenido de paintContentCursor (Bar 2px / Block con
// glifo invertido vía blockGlyphInSnapshot): la usan los caminos rápidos,
// que no construyen el Frame. Paridad congelada en tests de píxeles SDL.
void paintContentCursorFromSnapshot(SDL_Renderer* r, GuiFont& font, bool dark,
                                    const Layout& layout,
                                    const std::vector<GuiContentRow>& rows,
                                    const FrameCursor& cursor, bool shown) {
    if (!shown || !cursor.visible || !cursor.cell.valid()) return;
    // Defensa en profundidad: el cursor de MessageBar pertenece al overlay.
    // Los caminos rápidos ya bailan con cursorInMessageBar, pero el contrato
    // no debe depender de esa precondición.
    if (isChromeBar(cursor, layout)) return;
    const int cw = font.cellW();
    const int ch = font.cellH();
    if (cw <= 0 || ch <= 0) return;
    const GuiColor cc = guichrome::cursorColor(dark);
    const int px = cursor.cell.col * cw;
    const int py = cursor.cell.row * ch;
    if (cursor.shape == FrameCursorShape::Bar) {
        SDL_SetRenderDrawColor(r, cc.r, cc.g, cc.b, cc.a);
        SDL_Rect crect{px, py, 2, ch};
        SDL_RenderFillRect(r, &crect);
        return;
    }
    const BlockGlyph glyph = blockGlyphInSnapshot(rows, layout, cursor, dark);
    const int wpx =
        (glyph.hasGlyph && glyph.widthCols == 2) ? 2 * cw : cw;
    SDL_SetRenderDrawColor(r, cc.r, cc.g, cc.b, cc.a);
    SDL_Rect crect{px, py, wpx, ch};
    SDL_RenderFillRect(r, &crect);
    if (glyph.hasGlyph && font.ok()) {
        const GuiColor cellBg = glyph.hasCellBg
                                    ? glyph.cellBg
                                    : guichrome::background(dark);
        const GuiColor fg = guichrome::cursorGlyphFg(cellBg, dark);
        paintGridText(r, font, glyph.text, fg, px, py, cw, ch);
    }
}

}  // namespace

#ifdef HAVE_SDL2
// Pinta `text` avanzando X por columnas visuales (w * cw por glifo) y nunca
// por el ancho real de la textura. Cada glifo se dibuja dentro de su caja de
// celdas (w * cw × ch), centrado si la textura no la llena. Si el glifo no
// esta en la fuente principal pero sí en la fuente auxiliar de emoji, se
// renderiza desde alla; si no esta en ninguna, se deja solo el fondo
// (placeholder). Devuelve el total de columnas visuales consumidas.
// `chromeIcons` (hoy solo lo activa el StatusBar): habilita el fallback de
// píxeles de los íconos chrome (paintBranchIconPixels) para glifos ausentes.
// En el contenido de un documento Y en el texto del usuario del MessageBar
// (prompts) el fallback NUNCA se aplica: un U+E0A0 tecleado/pegado ahí es un
// carácter más (celda en blanco como cualquier glifo ausente), no el ícono
// git. Si el MessageBar llegara a necesitar íconos propios, se habilitarían
// explícitamente solo para los segmentos que los necesiten.
//
// AGRUPACIÓN (perf): los tramos contiguos de glifos de 1 columna cubiertos
// por la fuente principal se renderizan con una sola textura y una llamada
// SDL_RenderCopy. La inspección sigue siendo por codepoint (codepointAt,
// cellWidth, hasGlyph): lo que se evita es crear/consultar una textura
// individual por glifo y ejecutar un RenderCopy por glifo. Emoji, glifos
// anchos y codepoints fuera de la fuente principal conservan el camino
// individual. El avance sigue siendo por celdas: nunca se usa el ancho real
// de la textura para decidir dónde empieza el siguiente glifo. GuiFont abre
// la fuente con kerning desactivado, de modo que los glifos dentro del tramo
// también quedan en su celda (no solo el ancho total).
int paintGridText(SDL_Renderer* r, GuiFont& font, std::string_view text,
                  const GuiColor& fg, int px, int py, int cw, int ch,
                  bool chromeIcons) {
    if (text.empty() || !font.ok() || cw <= 0 || ch <= 0)
        return chrome::colCount(text);
    const int totalCols = chrome::colCount(text);
    int x = px;
    int i = 0;
    const int n = static_cast<int>(text.size());

    // Dibuja `t` dentro de la caja de `cols` celdas que empieza en `boxX`,
    // preservando su aspect ratio y centrándola. Para texturas que ya miden
    // exactamente cols*cw × ch (el caso normal de la fuente principal) el
    // escalado es identidad.
    auto drawInCellBox = [&](SDL_Texture* t, int boxX, int cols) {
        int tw = 0, th = 0;
        SDL_QueryTexture(t, nullptr, nullptr, &tw, &th);
        const int dstW = cols * cw;
        const int dstH = ch;
        // NotoColorEmoji entrega un bitmap nativo (p. ej. 136x128) que no
        // coincide con la caja de 2 celdas; se escala proporcionalmente para
        // no desbordar ni desalinear la grilla.
        int drawW = tw;
        int drawH = th;
        if (tw > 0 && th > 0 && (tw != dstW || th != dstH)) {
            const double scale = std::min(
                static_cast<double>(dstW) / tw,
                static_cast<double>(dstH) / th);
            drawW = std::max(1, static_cast<int>(std::lround(tw * scale)));
            drawH = std::max(1, static_cast<int>(std::lround(th * scale)));
        }
        const int dstX = boxX + (dstW - drawW) / 2;
        const int dstY = py + (dstH - drawH) / 2;
        SDL_Rect dst{dstX, dstY, drawW, drawH};
        SDL_RenderCopy(r, t, nullptr, &dst);
    };

    // Camino individual por codepoint: emoji, glifos anchos o caracteres
    // fuera de la fuente principal. Mantiene el avance por columnas.
    auto paintCodepoint = [&](int pos, int len, uint32_t cp, int w, int atX) {
        SDL_Texture* t = nullptr;
        if (cp != 0 && font.hasGlyph(cp)) {
            void* tex = font.textTexture(r, text.substr(pos, len),
                                         fg.r, fg.g, fg.b);
            t = static_cast<SDL_Texture*>(tex);
        } else if (cp != 0 && font.hasEmojiGlyph(cp)) {
            void* tex = font.emojiTexture(r, cp, fg.r, fg.g, fg.b);
            t = static_cast<SDL_Texture*>(tex);
        }
        // Glifo sin textura (ausente en ambas fuentes): íconos chrome con
        // fallback de píxeles (paintBranchIconPixels) SOLO en el pintado del
        // chrome (chromeIcons); el resto queda solo fill, sin textura que
        // desalinee la grilla. En contenido, U+E0A0 es un carácter más.
        if (t) {
            drawInCellBox(t, atX, w);
        } else if (chromeIcons &&
                   cp == static_cast<uint32_t>(chrome::kStatusBranchIconCp)) {
            paintBranchIconPixels(r, fg, atX, py, w, cw, ch);
        }
    };

    while (i < n) {
        int len = 0;
        uint32_t cp = utf8::codepointAt(text, i, n, len);
        int w = utf8::cellWidth(text, i, n);
        if (w <= 0) w = 1;

        if (cp != 0 && w == 1 && font.hasGlyph(cp)) {
            // Extiende el tramo mientras cada codepoint siga siendo texto
            // de 1 columna cubierto por la fuente principal.
            int end = i + len;
            int cols = 1;
            while (end < n) {
                int nextLen = 0;
                uint32_t nextCp = utf8::codepointAt(text, end, n, nextLen);
                int nextW = utf8::cellWidth(text, end, n);
                if (nextW <= 0) nextW = 1;
                if (nextCp == 0 || nextW != 1 || !font.hasGlyph(nextCp))
                    break;
                end += nextLen;
                ++cols;
            }
            void* tex =
                font.textTexture(r, text.substr(i, end - i), fg.r, fg.g, fg.b);
            SDL_Texture* t = static_cast<SDL_Texture*>(tex);
            int tw = 0, th = 0;
            if (t) SDL_QueryTexture(t, nullptr, nullptr, &tw, &th);
            if (t && tw == cols * cw && th == ch) {
                // La textura del tramo coincide con la grilla: copia directa
                // sin escalado ni centrado (equivale a pintar celda a celda).
                SDL_Rect dst{x, py, tw, th};
                SDL_RenderCopy(r, t, nullptr, &dst);
            } else {
                // @cleanup(perf): la textura agrupada ya quedó creada y
                // almacenada en la caché antes de saber que no sirve. Este
                // fallback deja esa entrada sin usar + una textura por
                // codepoint, así que es visualmente correcto pero no
                // recupera el consumo de caché anterior. Resolver a futuro
                // (p. ej. validar dimensiones antes de cachear o descartar
                // la entrada agrupada); no es urgente ni bloquea el patch.
                int cx = x;
                for (int p = i; p < end;) {
                    int oneLen = 0;
                    uint32_t oneCp = utf8::codepointAt(text, p, n, oneLen);
                    int oneW = utf8::cellWidth(text, p, n);
                    if (oneW <= 0) oneW = 1;
                    paintCodepoint(p, oneLen, oneCp, oneW, cx);
                    cx += oneW * cw;
                    p += oneLen;
                }
            }
            x += cols * cw;
            i = end;
            continue;
        }

        paintCodepoint(i, len, cp, w, x);
        x += w * cw;
        i += len;
    }
    return totalCols;
}

int paintText(SDL_Renderer* r, GuiFont& font, std::string_view text,
              const GuiColor& fg, int px, int py) {
    return paintGridText(r, font, text, fg, px, py, font.cellW(),
                         font.cellH());
}

// Solo tests: expone paintGridText para verificar el pintado por celdas.
int paintGridTextForTests(void* sdlRenderer, GuiFont& font,
                          std::string_view text, const GuiColor& fg,
                          int px, int py, int cw, int ch, bool chromeIcons) {
    return paintGridText(static_cast<SDL_Renderer*>(sdlRenderer), font,
                         text, fg, px, py, cw, ch, chromeIcons);
}
#endif

bool GuiRenderer::tryFastCursorMove(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const Layout& layout, const GitMarks* gitMarks) {
    const int markerCols = kGutterGitMarkerCols;
    const uint64_t gitEpoch = gitMarks ? gitMarks->epoch : 0;
    if (markerCols != contentMarkerCols_ || gitEpoch != contentGitEpoch_)
        return false;
    // Precondiciones probadas (etapa ↑/↓ sin scroll). Si alguna no se cumple,
    // false SIN mutar nada: el caller cae al camino completo existente.
    // No basta con pintar menos filas después de buildFrame(): este camino
    // tampoco CONSTRUYE ni copia los segmentos de las filas que no cambiaron.
    // Con Soft Wrap una línea lógica ocupa varias filas visuales y el mapeo
    // `fila relativa = docLine - viewport.top` deja de ser válido; cursor-move
    // sigue declinando en esta fase. También hay que rechazar la transición
    // wrap -> sin wrap: el caché anterior estaría indexado por filas visuales.
    const bool wrap = frameBuilder_.isWrapEnabled(wrapIndex_);
    if (!contentHasCache_) return false;
    if (wrap || wrap != contentWrap_) return false;
    // El layout completo (incluye chrome) debe coincidir con el cacheado.
    // Un resize que cambie solo las filas de chrome (p.ej. 3 filas totales ->
    // 2 filas totales: content=1 en ambos, chrome 2->1) no se detectaría
    // solo por viewport.height.
    if (!sameLayout(layout, contentLayout_)) return false;
    if (selection.has_value() || searchHighlight.has_value() ||
        contentSelection_.has_value() || contentSearch_.has_value()) {
        return false;  // el highlight de selección/búsqueda cubre N filas
    }
    // Etapa 2 (conservadora): cualquier bracket presente o cacheado invalida
    // el camino rápido; su overlay puede cubrir filas fuera de CurrentLine.
    if (bracketPair.has_value() || contentBracket_.has_value()) return false;
    if (chrome.cursorInMessageBar || contentCursorInMsg_) return false;
    // Idioma: si cambió, el caché de sintaxis se invalidó y hay que rebuild.
    // (Idempotente: el camino completo lo llamaría de nuevo como no-op.)
    if (frameBuilder_.updateSyntaxLanguage(filename)) return false;
    if (filename != contentFilename_) return false;
    if (doc.instanceId() != contentDocInstance_ ||
        doc.version() != contentDocVersion_) {
        return false;  // edición o cambio de buffer
    }
    if (doc.lineCount() != contentLineCount_) return false;
    // Mismo viewport.top y topOffset (sin scroll; el scroll ±1 es la etapa
    // siguiente) y mismo left/ancho/alto (un scroll horizontal o resize cambia
    // todas). En soft-wrap, un cambio de topOffset con top constante desplaza
    // la primera fila visual y debe invalidar el caché.
    if (viewport.top != contentTop_ ||
        viewport.topOffset != contentTopOffset_ ||
        viewport.left != contentLeft_ ||
        viewport.width != contentVpWidth_ ||
        viewport.height != contentVpHeight_) {
        return false;
    }
    const FrameBuilder::EditorGeometry g =
        frameBuilder_.editorGeometry(doc, layout, nullptr, markerCols);
    const int cw = font_.cellW();
    const int ch = font_.cellH();
    if (cw != contentCellW_ || ch != contentCellH_ ||
        dark_ != contentDark_) {
        return false;  // tema o métricas HiDPI: frame completo
    }
    const int H = g.layout.content.height;
    if (H <= 0 ||
        static_cast<int>(contentRows_.size()) != H ||
        static_cast<int>(lastContentRows_.size()) != H) {
        return false;
    }
#ifdef HAVE_SDL2
    // Sin superficie persistente no hay parcial seguro (ver camino completo:
    // el fallback pinta TODO directo, pero acá no hay Frame completo con que
    // hacerlo). Caer al camino completo, que sí lo tiene. Sin SDL no hay
    // pintado y el camino rápido sigue valiendo (ahorro de CPU puro).
    if (sdlRenderer_ && contentFb_[contentFbActive_].tex == nullptr) {
        return false;
    }
#endif
    // Chrome barato (sin filas): si cambió se repinta aunque el contenido no.
    const FrameBuilder::ChromePayload payload =
        frameBuilder_.buildChrome(filename, modified, cursor,
                                  doc.lineCount(), chrome);
    const bool chromeSame = (payload.data == contentChrome_) &&
                            (payload.statusAccent == contentAccent_);
    const bool chromeDirty = !chromeSame;
    // Cursor como buildFrame (contenido; el caso MessageBar ya se excluyó).
    FrameCursor next;
    next.shape = chrome.cursorShape;
    CellPos pos;
    const bool inViewport =
        frameBuilder_.editorCursorPos(doc, cursor, viewport, g, pos);
    const bool visible = chrome.cursorVisibleByMode && inViewport;
    next.visible = visible;
    next.cell = visible ? pos : CellPos{};
    // Filas afectadas por CurrentLine (vieja y nueva, si están visibles).
    // El cursor siempre vive en su CurrentLine, así que su fila también queda
    // cubierta para el repintado de borrado/dibujado de abajo.
    const int gutterW = g.gutterW;
    const int textWidth =
        std::max(0, g.layout.content.width - gutterW);
    const int relOld = contentCursorLine_ - viewport.top;
    const int relNew = cursor.line - viewport.top;
    int rels[2];
    int nRels = 0;
    if (relOld >= 0 && relOld < H) rels[nRels++] = relOld;
    if (relNew >= 0 && relNew < H && relNew != relOld) rels[nRels++] = relNew;
    // Reconstruye SOLO esas filas (O(1), no O(H)): ninguna otra fila se
    // construye ni se copia. buildContentRow asegura el SyntaxCache que
    // necesite (ya válido hasta top+H por el frame anterior: no reparsea).
    const std::optional<Normalized> noSel, noSearch, noBrOpen, noBrClose;
    struct Rebuilt {
        int rel = -1;
        StyledRow styled;
        GuiContentRow snap;
        bool changed = false;
    };
    Rebuilt rb[2];
    for (int k = 0; k < nRels; ++k) {
        const int rel = rels[k];
        const int docLine = viewport.top + rel;
        rb[k].rel = rel;
        rb[k].styled = frameBuilder_.buildContentRow(
            doc, cursor, viewport, noSel, noSearch, noBrOpen, noBrClose,
            docLine, g.gutter, textWidth, gitMarks);
        GuiContentRow gr;
        gr.isCurrentLine = rb[k].styled.isCurrentLine;
        gr.gitMark = rb[k].styled.gitMark;
        gr.gitDeletedAbove = rb[k].styled.gitDeletedAbove;
        gr.gitDeletedBelow = rb[k].styled.gitDeletedBelow;
        gr.segs.reserve(rb[k].styled.segs.size());
        for (const auto& s : rb[k].styled.segs) {
            GuiContentSeg gs;
            gs.text.assign(s.text.data(), s.text.size());
            gs.role = s.role;
            gr.segs.push_back(std::move(gs));
        }
        rb[k].snap = std::move(gr);
        rb[k].changed =
            (rb[k].snap != contentRows_[static_cast<size_t>(rel)]);
    }
    std::vector<char> dirty(static_cast<size_t>(H), 0);
    for (int k = 0; k < nRels; ++k) {
        if (rb[k].changed) dirty[static_cast<size_t>(rb[k].rel)] = 1;
    }
    // Cursor: borrar la vieja + dibujar la nueva (misma regla que el camino
    // completo). Bar visible: su fila siempre (parpadeo, 1 fila/frame).
    const FrameCursor prevContent = contentCursor_;
    const bool cursorChanged =
        prevContent.visible != next.visible ||
        prevContent.shape != next.shape ||
        !(prevContent.cell == next.cell);
    if (cursorChanged) {
        markCursorRow(dirty, g.layout, prevContent);
        markCursorRow(dirty, g.layout, next);
    } else if (next.visible &&
               next.shape == FrameCursorShape::Bar &&
               next.cell.valid()) {
        markCursorRow(dirty, g.layout, next);
    }
    int repainted = 0, skipped = 0;
    for (char d : dirty) (d ? repainted : skipped) += 1;
    noteStats(false, repainted, skipped, chromeDirty);
    // Publica snapshots y caché (solo las filas reconstruidas).
    lastChrome_ = payload.data;
    lastAccent_ = payload.statusAccent;
    noteCursorForBlink(next);
    lastCursor_ = next;
    lastLayout_ = g.layout;
    lastListLines_.clear();
    lastListSelected_ = -1;
    lastListScroll_ = 0;
#ifdef HAVE_SDL2
    const bool shown = cursorShown();
#endif
    for (int k = 0; k < nRels; ++k) {
        contentRows_[static_cast<size_t>(rb[k].rel)] = rb[k].snap;
        lastContentRows_[static_cast<size_t>(rb[k].rel)] = rb[k].snap;
    }
    contentChrome_ = payload.data;
    contentAccent_ = payload.statusAccent;
    contentLayout_ = g.layout;
    contentDark_ = dark_;
    contentCellW_ = cw;
    contentCellH_ = ch;
    contentCursor_ = next;
    contentHasCache_ = true;
    lastIsList_ = false;
    contentModified_ = modified;
    contentCursorLine_ = cursor.line;
    contentGitEpoch_ = gitEpoch;
    contentMarkerCols_ = markerCols;
#ifdef HAVE_SDL2
    if (sdlRenderer_) {
        SDL_Renderer* r = static_cast<SDL_Renderer*>(sdlRenderer_);
        const GuiColor bg = guichrome::background(dark_);
        int wPx = 0, hPx = 0, capW = 0, capH = 0;
        bool fbFresh = false;
        SDL_Texture* fb = nullptr;
        if (resolveFramePixels(g.layout, wPx, hPx, capW, capH)) {
            bool fr = false;
            fb = static_cast<SDL_Texture*>(acquireFb(
                contentFb_[contentFbActive_], sdlRenderer_, wPx, hPx, capW,
                capH, fr));
            fbFresh = (fb != nullptr) && fr;
        }
        // Pre-chequeado arriba: fb existe y no es fresco (misma geometría).
        // Si algo cambió bajo los pies (reserva de textura fallida), el
        // parcial no es seguro; se invalida y se deja el frame sin pintar:
        // el próximo renderFrame será completo. No se puede caer al camino
        // completo desde acá (ya se publicaron snapshots parciales válidos,
        // pero faltaría el pintado de este frame).
        if (!fb || fbFresh) {
            invalidateCache();
            return true;
        }
        const auto fg = guichrome::framePixelGeometry(
            g.layout, drawablePixelW_, drawablePixelH_ - contentTopInset_,
            font_.cellW(), font_.cellH());
        const int activeRightPx = fg.logicalWidth + fg.rightSpacerPx;
        // Paso A.2/E: la textura debe estar válida para el activeRightPx
        // actual antes de usarla como origen/destino del camino rápido.
        if (contentFb_[contentFbActive_].validActiveRightPx_ != activeRightPx) {
            invalidateCache();
            return true;
        }
        if (!prepareFramebufferTarget(r, fb)) {
            // No se puede establecer el target del framebuffer: el camino
            // rápido no es seguro (B.1).
            invalidateCache();
            return true;
        }
        for (int k = 0; k < nRels; ++k) {
            if (!dirty[static_cast<size_t>(rb[k].rel)]) continue;
            paintSnapshotRow(r, font_, dark_, g.layout, rb[k].rel,
                             contentRows_[static_cast<size_t>(rb[k].rel)],
                             g.gutter, activeRightPx);
        }
        // Filas dirty SOLO por cursor (sin rebuild): se repintan desde el
        // snapshot cacheado (idéntico al que pintaría el camino completo).
        for (int i = 0; i < H; ++i) {
            if (!dirty[static_cast<size_t>(i)]) continue;
            bool rebuilt = false;
            for (int k = 0; k < nRels; ++k) {
                if (rb[k].rel == i) {
                    rebuilt = true;
                    break;
                }
            }
            if (!rebuilt) {
                paintSnapshotRow(r, font_, dark_, g.layout, i,
                                 contentRows_[static_cast<size_t>(i)],
                                 g.gutter, activeRightPx);
            }
        }
        // Cursor desde el snapshot (sin Frame en el camino rápido).
        paintContentCursorFromSnapshot(r, font_, dark_, g.layout,
                                       contentRows_, next, shown);
        presentFramebuf(r, fb, bg, g.layout, ch, payload.data, next, shown);
    }
#else
    // Sin SDL2: no-op (el loop nunca llega acá).
#endif
    return true;
}

bool GuiRenderer::prepareFastVerticalScroll(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair, const Layout& layout,
    const GitMarks* gitMarks, FastVerticalScrollContext& out) const {
    const int markerCols = kGutterGitMarkerCols;
    const uint64_t gitEpoch = gitMarks ? gitMarks->epoch : 0;
    if (markerCols != contentMarkerCols_ || gitEpoch != contentGitEpoch_)
        return false;
    // Toda precondición se valida antes de mutar snapshots/estado: si alguna
    // falla, el caller cae al camino completo. En wrap las filas del caché se
    // indexan desde un ancla visual, no como contentTop_ + i.
    const bool wrap = frameBuilder_.isWrapEnabled(wrapIndex_);
    if (!contentHasCache_) return false;
    if (wrap != contentWrap_) return false;
    // El layout completo (incluye chrome) debe coincidir con el cacheado.
    // Un resize que cambie solo las filas de chrome (p.ej. 3 filas totales ->
    // 2 filas totales: content=1 en ambos, chrome 2->1) no se detectaría
    // solo por viewport.height.
    if (!sameLayout(layout, contentLayout_)) return false;
    if (!wrap) {
        const int delta = viewport.top - contentTop_;
        const int deltaOff = viewport.topOffset - contentTopOffset_;
        if (delta == 0 || deltaOff != 0) return false;
    }
    // Selección/búsqueda/bracket: se admiten si son IGUALES a las cacheadas
    // (el overlay es función de docLine y la rotación lo preserva); cualquier
    // cambio invalida el camino rápido.
    if (!sameOptSelection(selection, contentSelection_)) return false;
    if (!sameOptSelection(searchHighlight, contentSearch_)) return false;
    if (bracketPair.has_value() != contentBracket_.has_value()) return false;
    if (bracketPair.has_value() && *bracketPair != *contentBracket_) {
        return false;
    }
    if (chrome.cursorInMessageBar || contentCursorInMsg_) return false;
    if (frameBuilder_.updateSyntaxLanguage(filename)) return false;
    if (filename != contentFilename_) return false;
    if (doc.instanceId() != contentDocInstance_ ||
        doc.version() != contentDocVersion_) {
        return false;
    }
    if (doc.lineCount() != contentLineCount_) return false;
    if (viewport.left != contentLeft_ ||
        viewport.width != contentVpWidth_ ||
        viewport.height != contentVpHeight_) {
        return false;
    }
    const FrameBuilder::EditorGeometry g =
        frameBuilder_.editorGeometry(doc, layout, wrapIndex_, markerCols);
    const int cw = font_.cellW();
    const int ch = font_.cellH();
    if (cw != contentCellW_ || ch != contentCellH_ ||
        dark_ != contentDark_) {
        return false;
    }
    const int H = g.layout.content.height;
    if (H <= 0 ||
        static_cast<int>(contentRows_.size()) != H ||
        static_cast<int>(lastContentRows_.size()) != H) {
        return false;
    }

    int delta = viewport.top - contentTop_;
    int visualBase = 0;
    if (wrap) {
        if (!wrapIndex_) return false;
        const int textWidth = std::max(0, g.layout.content.width - g.gutterW);
        // sameLayout + mismos markerCols/lineCount ya fijan textWidth. Guardar
        // también el ancho del índice detecta un índice externo incompatible.
        // La versión es imprescindible además de la identidad/cantidad de
        // líneas: una edición puede conservar lineCount() y el ancho pero
        // cambiar el reparto de filas visuales. Sin esta criba,
        // visualDistance() (que proyecta el doc actual) y rowAt() (que lee
        // esta ventana cacheada) describirían proyecciones distintas.
        if (wrapIndex_->version() != doc.version() ||
            wrapIndex_->textWidth() != contentWrapWidth_ ||
            wrapIndex_->textWidth() != textWidth ||
            wrapIndex_->instanceId() != doc.instanceId() ||
            wrapIndex_->lineCount() != doc.lineCount()) {
            return false;
        }
        const int topLine = std::clamp(
            viewport.top, 0, std::max(0, doc.lineCount() - 1));
        visualBase = wrapIndex_->firstRowOfViewport(topLine,
                                                    viewport.topOffset);
        if (visualBase < 0) return false;
        delta = wrapIndex_->visualDistance(
            doc, contentTop_, contentTopOffset_, topLine,
            viewport.topOffset, H);
        if (delta == 0) return false;
    }
#ifdef HAVE_SDL2
    // Igual que el camino de cursor-move: sin superficie persistente no hay
    // parcial seguro y acá no hay Frame completo con que pintar el fallback.
    if (sdlRenderer_ && contentFb_[contentFbActive_].tex == nullptr) {
        return false;
    }
#endif
    const FrameBuilder::ChromePayload payload =
        frameBuilder_.buildChrome(filename, modified, cursor,
                                  doc.lineCount(), chrome);
    const bool chromeSame = (payload.data == contentChrome_) &&
                            (payload.statusAccent == contentAccent_);
    FrameCursor next;
    next.shape = chrome.cursorShape;
    CellPos pos;
    const bool inViewport =
        frameBuilder_.editorCursorPos(doc, cursor, viewport, g, pos);
    const bool visible = chrome.cursorVisibleByMode && inViewport;
    next.visible = visible;
    next.cell = visible ? pos : CellPos{};
    out.g = g;
    out.payload = payload;
    out.next = next;
    out.markerCols = markerCols;
    out.gitEpoch = gitEpoch;
    out.delta = delta;
    out.visualBase = visualBase;
    out.contentHeight = H;
    out.chromeDirty = !chromeSame;
    return true;
}

bool GuiRenderer::tryFastVerticalScroll(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair,
    const Layout& layout, const GitMarks* gitMarks) {
    FastVerticalScrollContext ctx;
    if (!prepareFastVerticalScroll(doc, cursor, viewport, filename, modified,
                                   chrome, selection, searchHighlight,
                                   bracketPair, layout, gitMarks, ctx)) {
        return false;
    }
    const FrameBuilder::EditorGeometry& g = ctx.g;
    const FrameBuilder::ChromePayload& payload = ctx.payload;
    const FrameCursor& next = ctx.next;
    const int delta = ctx.delta;
    const int H = ctx.contentHeight;
    const bool wrap = g.wrapEnabled;
    const softwrap::Index* wrapIdx = g.wrapIndex;
    const int visualBase = ctx.visualBase;
    const int absDelta = delta < 0 ? -delta : delta;
    // Se usan en el preflight SDL y también para publicar contentCellW_/H_
    // más abajo, incluso en el camino sin SDL (caché/snapshot headless).
    const int cw = font_.cellW();
    const int ch = font_.cellH();
    const bool fullPageReplace = (absDelta >= H);
#ifdef HAVE_SDL2
    // La página completa no tiene solape: se pinta todo sobre la superficie
    // activa. Comprobar/adquirir y preparar esa superficie ANTES de mutar los
    // snapshots o el estado lógico. Si no está disponible, declinar sin mutar
    // para que el camino completo resuelva ESTE MISMO frame; si no, el frame
    // actual quedaría mostrando la página anterior hasta el próximo render.
    SDL_Renderer* fastSdl =
        sdlRenderer_ ? static_cast<SDL_Renderer*>(sdlRenderer_) : nullptr;
    SDL_Texture* fullPageFb = nullptr;
    bool fullPageFbFresh = false;
    const int fullPageSrcIdx = contentFbActive_;
    if (fastSdl && fullPageReplace) {
        int wPx = 0, hPx = 0, capW = 0, capH = 0;
        if (!resolveFramePixels(g.layout, wPx, hPx, capW, capH) ||
            cw <= 0 || ch <= 0) {
            return false;
        }
        fullPageFb = static_cast<SDL_Texture*>(
            acquireFb(contentFb_[fullPageSrcIdx], sdlRenderer_, wPx, hPx,
                      capW, capH, fullPageFbFresh));
        if (!fullPageFb) return false;
        if (!prepareFramebufferTarget(fastSdl, fullPageFb)) return false;
    }
#endif
    const int gutterW = g.gutterW;
    const int textWidth =
        std::max(0, g.layout.content.width - gutterW);
    const std::optional<Normalized> sel =
        selection.has_value() ? normalize(*selection) : std::nullopt;
    const std::optional<Normalized> searchSel =
        searchHighlight.has_value() ? normalize(*searchHighlight)
                                    : std::nullopt;
    std::optional<Normalized> bracketOpen, bracketClose;
    FrameBuilder::normalizeBracketPair(bracketPair, bracketOpen, bracketClose);
    auto snapshotOf = [](const StyledRow& sr) {
        GuiContentRow gr;
        gr.isCurrentLine = sr.isCurrentLine;
        gr.gitMark = sr.gitMark;
        gr.gitDeletedAbove = sr.gitDeletedAbove;
        gr.gitDeletedBelow = sr.gitDeletedBelow;
        gr.segs.reserve(sr.segs.size());
        for (const auto& s : sr.segs) {
            GuiContentSeg gs;
            gs.text.assign(s.text.data(), s.text.size());
            gs.role = s.role;
            gr.segs.push_back(std::move(gs));
        }
        return gr;
    };
    auto buildRowSnap = [&](int rel) {
        if (wrap) {
            const softwrap::VisualRow vr =
                wrapIdx->rowAt(visualBase + rel);
            return snapshotOf(frameBuilder_.buildContentRow(
                doc, cursor, viewport, sel, searchSel, bracketOpen,
                bracketClose, vr, g.gutter, textWidth, gitMarks));
        }
        return snapshotOf(frameBuilder_.buildContentRow(
            doc, cursor, viewport, sel, searchSel, bracketOpen, bracketClose,
            viewport.top + rel, g.gutter, textWidth, gitMarks));
    };
    // SyntaxCache: asegurar de antemano hasta la última línea visible, igual
    // que buildFrame(). Con wrap hay que mirar los VisualRow: top + H no es
    // una cota de líneas documentales cuando hay continuaciones.
    {
        const int lineCount = doc.lineCount();
        int maxDocLineNeeded = -1;
        if (wrap) {
            for (int r = 0; r < H; ++r) {
                const int windowRow = visualBase + r;
                if (windowRow >= wrapIdx->rowCount()) break;
                const softwrap::VisualRow vr = wrapIdx->rowAt(windowRow);
                if (vr.docLine >= 0 && vr.docLine < lineCount) {
                    maxDocLineNeeded = std::max(maxDocLineNeeded, vr.docLine);
                }
            }
        } else if (lineCount > 0) {
            maxDocLineNeeded =
                std::min(viewport.top + H - 1, lineCount - 1);
        }
        const int need = maxDocLineNeeded + 1;
        if (need > 0) {
            auto& cache = frameBuilder_.activeCache();
            if (!cache.isValidThrough(need)) {
                const_cast<SyntaxCache&>(cache).ensureValid(doc, need);
            }
        }
    }
    std::vector<char> dirty(static_cast<size_t>(H), 0);
    if (fullPageReplace) {
        // Sin solape: construir directamente las H filas nuevas.
        for (int i = 0; i < H; ++i) {
            contentRows_[static_cast<size_t>(i)] = buildRowSnap(i);
            lastContentRows_[static_cast<size_t>(i)] =
                contentRows_[static_cast<size_t>(i)];
            dirty[static_cast<size_t>(i)] = 1;
        }
    } else {
        // Rotación de snapshots: sin wrap la entrada i pasa a representar
        // viewport.top + i; con wrap representa la fila visual i desde la
        // nueva ancla. En ambos casos texto, sintaxis y overlays se preservan.
        // Solo movimientos O(H) sin allocs (los strings ya son dueños).
        if (delta > 0) {
            for (int i = 0; i + delta < H; ++i) {
                contentRows_[static_cast<size_t>(i)] =
                    std::move(contentRows_[static_cast<size_t>(i + delta)]);
                lastContentRows_[static_cast<size_t>(i)] =
                    std::move(lastContentRows_[static_cast<size_t>(i + delta)]);
            }
        } else {
            const int d = -delta;
            for (int i = H - 1; i >= d; --i) {
                contentRows_[static_cast<size_t>(i)] =
                    std::move(contentRows_[static_cast<size_t>(i - d)]);
                lastContentRows_[static_cast<size_t>(i)] =
                    std::move(lastContentRows_[static_cast<size_t>(i - d)]);
            }
        }
        auto isEntering = [&](int rel) {
            if (delta > 0) return rel >= H - delta;
            return rel < -delta;
        };
        auto buildEntering = [&](int rel) {
            contentRows_[static_cast<size_t>(rel)] = buildRowSnap(rel);
            lastContentRows_[static_cast<size_t>(rel)] =
                contentRows_[static_cast<size_t>(rel)];
            dirty[static_cast<size_t>(rel)] = 1;
        };
        if (delta > 0) {
            for (int i = H - delta; i < H; ++i) buildEntering(i);
        } else {
            for (int i = 0; i < -delta; ++i) buildEntering(i);
        }
        // Filas por CurrentLine vieja/nueva si siguen visibles y no son
        // entrantes. Con wrap una línea lógica puede aportar varias filas:
        // hay que revisar TODAS sus continuaciones, no solo una fila relativa.
        auto rebuildCurrentRow = [&](int rel) {
            if (rel < 0 || rel >= H || isEntering(rel)) return;
            GuiContentRow gr = buildRowSnap(rel);
            if (gr != contentRows_[static_cast<size_t>(rel)]) {
                contentRows_[static_cast<size_t>(rel)] = gr;
                lastContentRows_[static_cast<size_t>(rel)] = gr;
                dirty[static_cast<size_t>(rel)] = 1;
            }
        };
        if (wrap) {
            for (int rel = 0; rel < H; ++rel) {
                const int docLine = wrapIdx->rowAt(visualBase + rel).docLine;
                if (docLine == contentCursorLine_ || docLine == cursor.line) {
                    rebuildCurrentRow(rel);
                }
            }
        } else {
            const int lines[2] = {contentCursorLine_, cursor.line};
            for (int line : lines) rebuildCurrentRow(line - viewport.top);
        }
    }
    // Cursor: borrar la vieja + dibujar la nueva (misma regla que el camino
    // completo). Bar visible: su fila siempre (parpadeo, 1 fila/frame).
    const FrameCursor prevContent = contentCursor_;
    const bool cursorChanged =
        prevContent.visible != next.visible ||
        prevContent.shape != next.shape ||
        !(prevContent.cell == next.cell);
    if (cursorChanged) {
        markCursorRow(dirty, g.layout, prevContent);
        markCursorRow(dirty, g.layout, next);
    } else if (next.visible &&
               next.shape == FrameCursorShape::Bar &&
               next.cell.valid()) {
        markCursorRow(dirty, g.layout, next);
    }
    if (!fullPageReplace && prevContent.visible && prevContent.cell.valid() &&
        (wrap || cursorChanged)) {
        // El scroll-blit también arrastra los píxeles del cursor viejo. Su
        // fila en el destino es oldRow - delta. Con wrap hay que limpiarla
        // incluso si next == prev: el cursor pudo cambiar de continuación y
        // conservar la misma celda física, dejando el residual en otra fila.
        FrameCursor shiftedPrev = prevContent;
        shiftedPrev.cell.row -= delta;
        markCursorRow(dirty, g.layout, shiftedPrev);
    }
    int repainted = 0, skipped = 0;
    for (char d : dirty) (d ? repainted : skipped) += 1;
    noteStats(false, repainted, skipped, ctx.chromeDirty);
    lastChrome_ = payload.data;
    lastAccent_ = payload.statusAccent;
    noteCursorForBlink(next);
    lastCursor_ = next;
    lastLayout_ = g.layout;
    lastListLines_.clear();
    lastListSelected_ = -1;
    lastListScroll_ = 0;
#ifdef HAVE_SDL2
    const bool shown = cursorShown();
#endif
    contentChrome_ = payload.data;
    contentAccent_ = payload.statusAccent;
    contentLayout_ = g.layout;
    contentDark_ = dark_;
    contentCellW_ = cw;
    contentCellH_ = ch;
    contentCursor_ = next;
    contentHasCache_ = true;
    lastIsList_ = false;
    contentTop_ = viewport.top;
    contentTopOffset_ = viewport.topOffset;
    contentWrap_ = frameBuilder_.isWrapEnabled(wrapIndex_);
    contentWrapWidth_ = contentWrap_ && wrapIndex_
        ? wrapIndex_->textWidth()
        : 0;
    contentLeft_ = viewport.left;
    contentVpWidth_ = viewport.width;
    contentVpHeight_ = viewport.height;
    contentLineCount_ = doc.lineCount();
    contentFilename_ = filename;
    contentModified_ = modified;
    contentDocVersion_ = doc.version();
    contentDocInstance_ = doc.instanceId();
    contentCursorLine_ = cursor.line;
    contentSelection_ = selection;
    contentSearch_ = searchHighlight;
    contentBracket_ = bracketPair;
    contentCursorInMsg_ = chrome.cursorInMessageBar;
    contentGitEpoch_ = ctx.gitEpoch;
    contentMarkerCols_ = ctx.markerCols;
#ifdef HAVE_SDL2
    if (sdlRenderer_) {
        SDL_Renderer* r = static_cast<SDL_Renderer*>(sdlRenderer_);
        const GuiColor bg = guichrome::background(dark_);
        const int ccw = font_.cellW();
        const int cch = font_.cellH();
        int wPx = 0, hPx = 0, capW = 0, capH = 0;
        if (!resolveFramePixels(g.layout, wPx, hPx, capW, capH) || ccw <= 0 ||
            cch <= 0) {
            invalidateCache();
            return true;
        }
        const auto fg = guichrome::framePixelGeometry(
            g.layout, drawablePixelW_, drawablePixelH_ - contentTopInset_,
            font_.cellW(), font_.cellH());
        const int activeRightPx = fg.logicalWidth + fg.rightSpacerPx;
        // Una sola adquisición del origen por camino: en página completa se
        // reutiliza la del preflight; con solape se adquiere recién abajo.
        const int srcIdx = contentFbActive_;
        SDL_Texture* srcFb = nullptr;
        bool srcFresh = false;
        if (fullPageReplace) {
            // Sin región solapada: la superficie activa ya fue adquirida y
            // preparada en el preflight previo a mutar snapshots/estado.
            srcFb = fullPageFb;
            srcFresh = fullPageFbFresh;
            assert(srcFb != nullptr);  // garantizado por el preflight
            // Si la textura activa es nueva o venía de otra geometría, hay
            // píxeles indefinidos/obsoletos fuera de las filas de contenido:
            // limpiar una vez y luego repintar todo el contenido.
            if (srcFresh ||
                contentFb_[srcIdx].validActiveRightPx_ != activeRightPx) {
                SDL_SetRenderDrawColor(r, bg.r, bg.g, bg.b, bg.a);
                SDL_RenderClear(r);
            }
            for (int i = 0; i < H; ++i) {
                paintSnapshotRow(r, font_, dark_, g.layout, i,
                                 contentRows_[static_cast<size_t>(i)],
                                 g.gutter, activeRightPx);
            }
            paintContentCursorFromSnapshot(r, font_, dark_, g.layout,
                                           contentRows_, next, shown);
            // Todas las filas repintadas hasta activeRightPx: la activa queda
            // válida para este extremo activo.
            contentFb_[srcIdx].validActiveRightPx_ = activeRightPx;
            presentFramebuf(r, srcFb, bg, g.layout, cch, payload.data, next,
                            shown);
            return true;
        }
        // Camino con solape (la página completa ya retornó): activa (imagen
        // vigente) y destino del ping-pong. Nunca se copia una textura sobre
        // sí misma (SDL lo deja indefinido): el blit va de la activa a la
        // inactiva y se conmuta al presentar.
        srcFb = static_cast<SDL_Texture*>(
            acquireFb(contentFb_[srcIdx], sdlRenderer_, wPx, hPx, capW, capH,
                      srcFresh));
        const int dstIdx = 1 - contentFbActive_;
        bool dstFresh = false;
        SDL_Texture* dstFb = static_cast<SDL_Texture*>(
            acquireFb(contentFb_[dstIdx], sdlRenderer_, wPx, hPx, capW, capH,
                      dstFresh));
        // Tres casos distintos de recuperación:
        //  - origen inválido o recién creado: no contiene la imagen vigente,
        //    así que no hay nada seguro de donde blitear ni repintar. Se
        //    invalida y el próximo frame será completo;
        //  - destino inválido (OOM): no se puede blitear, pero el origen SÍ
        //    es válido. Se repinta TODO el contenido desde el caché sobre el
        //    origen, se presenta y se conserva como activo (no se conmuta);
        //  - destino recién creado: su contenido es indefinido, pero el blit
        //    cubre entera la región de contenido y el chrome se repinta
        //    siempre; se puede usar el camino normal.
        const bool srcUsable = srcFb && !srcFresh;
        if (!srcUsable) {
            invalidateCache();
            return true;
        }
        // Paso A.2/E: el origen del scroll-blit debe estar válido para el
        // activeRightPx actual; de lo contrario sus píxeles son de una
        // geometría anterior y no se pueden copiar de forma segura.
        if (contentFb_[srcIdx].validActiveRightPx_ != activeRightPx) {
            invalidateCache();
            return true;
        }
        if (!dstFb) {
            if (!prepareFramebufferTarget(r, srcFb)) {
                invalidateCache();
                return true;
            }
            for (int i = 0; i < H; ++i) {
                paintSnapshotRow(r, font_, dark_, g.layout, i,
                                 contentRows_[static_cast<size_t>(i)],
                                 g.gutter, activeRightPx);
            }
            paintContentCursorFromSnapshot(r, font_, dark_, g.layout,
                                           contentRows_, next, shown);
            // Todas las filas repintadas hasta activeRightPx: srcFb queda
            // válida para este extremo activo.
            contentFb_[srcIdx].validActiveRightPx_ = activeRightPx;
            presentFramebuf(r, srcFb, bg, g.layout, cch, payload.data, next, shown);
            return true;
        }
        // Scroll-blit: desplaza la región de contenido |delta| filas hacia el
        // destino. El chrome NO se desplaza (posición fija): se repinta
        // siempre sobre el destino (2 filas baratas; su región en el destino
        // puede estar obsoleta y el blit no la cubre).
        if (!prepareFramebufferTarget(r, dstFb)) {
            // No hay destino válido para el blit: no es seguro continuar.
            invalidateCache();
            return true;
        }
        const int x0 = g.layout.content.col * ccw;
        const int y0 = g.layout.content.row * cch;
        const int overlapRows = H - absDelta;
        if (overlapRows > 0) {
            const int wRow = activeRightPx - x0;
            const int overlapH = overlapRows * cch;
            SDL_Rect src{0, 0, 0, 0}, dst{0, 0, 0, 0};
            if (delta > 0) {
                // El contenido sube: destino[i] <- origen[i+delta].
                src = SDL_Rect{x0, y0 + delta * cch, wRow, overlapH};
                dst = SDL_Rect{x0, y0, wRow, overlapH};
            } else {
                // El contenido baja: destino[i] <- origen[i-|delta|].
                src = SDL_Rect{x0, y0, wRow, overlapH};
                dst = SDL_Rect{x0, y0 + absDelta * cch, wRow, overlapH};
            }
            SDL_RenderCopy(r, srcFb, &src, &dst);
        }
        // Las filas expuestas por el scroll (todas las entrantes están dirty)
        // se repintan desde el snapshot para actualizar su fondo (incluyendo
        // el gap horizontal) y su contenido.
        for (int i = 0; i < H; ++i) {
            if (!dirty[static_cast<size_t>(i)]) continue;
            paintSnapshotRow(r, font_, dark_, g.layout, i,
                             contentRows_[static_cast<size_t>(i)],
                             g.gutter, activeRightPx);
        }
        paintContentCursorFromSnapshot(r, font_, dark_, g.layout,
                                       contentRows_, next, shown);
        presentFramebuf(r, dstFb, bg, g.layout, cch, payload.data, next, shown);
        // Blit de H-|delta| filas + repintado de entrantes y dirty cubren
        // todas las filas hasta activeRightPx: dstFb queda válida.
        contentFb_[dstIdx].validActiveRightPx_ = activeRightPx;
        contentFbActive_ = dstIdx;
    }
#else
    // Sin SDL2: no-op (el loop nunca llega acá).
#endif
    return true;
}

void GuiRenderer::renderScreenDiff(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    Sink& sink, const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair) {
    // Layout derivado (callers que solo conocen el content, p.ej. TTY y tests
    // existentes): comportamiento historico (content + kChromeRows).
    return renderScreenDiff(doc, cursor, viewport, filename, modified, chrome,
                            sink, selection, searchHighlight, bracketPair,
                            computeLayout(viewport.height + kChromeRows,
                                          viewport.width));
}

void GuiRenderer::renderScreenDiff(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    Sink& sink, const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair, const Layout& layout) {
    renderScreenDiff(doc, cursor, viewport, filename, modified, chrome, sink,
                     selection, searchHighlight, bracketPair, layout, nullptr);
}

void GuiRenderer::renderScreenDiff(
    const Document& doc, const Cursor& cursor, const Viewport& viewport,
    const std::string& filename, bool modified, const ChromeRequest& chrome,
    Sink& sink, const std::optional<Selection>& selection,
    const std::optional<Selection>& searchHighlight,
    const std::optional<BracketPair>& bracketPair, const Layout& layout,
    const GitMarks* gitMarks) {
    (void)sink;  // la GUI pinta en el SDL_Renderer, no en el Sink de bytes.

    const int markerCols = kGutterGitMarkerCols;
    const uint64_t gitEpoch = gitMarks ? gitMarks->epoch : 0;

    // Reserva horizontal del scrollbar: el track es un overlay en el borde
    // derecho del drawable, así que el área de contenido (texto y cursor)
    // no debe alcanzar el borde de la ventana. Se descuentan del ancho de
    // contenido las columnas completas que cubren el ancho del track.
    //
    // IMPORTANTE: no se desplaza viewport.left ni se modifica el viewport
    // del Editor. Solo se reduce el ancho lógico del área de contenido usado
    // para pintar y para clamp-ear el cursor. De este modo el mapeo de
    // entrada (mouse) sigue usando el mismo viewport.left del Editor y no
    // hay desincronización entre lo que se pinta y lo que el usuario
    // clickea. Si el cursor lógico queda fuera del área reducida, simplemente
    // no se pinta (el usuario puede desplazarse horizontalmente para traerlo
    // al área visible).
    // Solo sin soft-wrap: con wrap el índice visual se construye en el
    // Editor con el ancho completo; recortar acá dejaría filas y cursor
    // inconsistentes. El wrap no usa scroll horizontal, así que conserva su
    // comportamiento previo.
    //
    // Nota: layoutEff.content.width es el ancho de pintura (reducido por el
    // scrollbar). viewport.width se conserva intacto: representan conceptos
    // distintos (área de contenido vs. ventana de desplazamiento) y no
    // necesariamente deben ser iguales.
    Layout layoutEff = layout;
    const bool railVisible =
        scrollInfo_.visible > 0 && scrollbarMaxTop() > 0;
    const int cwEff = font_.cellW();
    if (railVisible && cwEff > 0 &&
        !frameBuilder_.isWrapEnabled(wrapIndex_)) {
        layoutEff = contentLayoutForRail(layout, /*railVisible=*/true);
    }

    // Mantener la geometría física del frame sincronizada con el drawable
    // actual, incluso cuando se tome un camino rápido que no pasa por
    // presentFramebuf/presentWindow. Sin esto, lastFrameGeometry_ queda
    // obsoleto tras un resize que no altera el viewport/layout (p. ej. un
    // resize de 1 px que no cambia filas ni columnas).
    //
    // Nota: se pasa el layout ORIGINAL (no layoutEff). La reserva del
    // scrollbar solo afecta al área de contenido pintada (buildFrame,
    // fast paths, cursor clamp), no a la geometría física del framebuffer
    // ni del chrome, que debe conservar el ancho completo de la ventana.
    if (drawableMetricsInitialized_) {
        updateChromeGeometry(layout, drawablePixelW_, drawablePixelH_);
    }

    // Camino rápido (etapa ↑/↓ sin scroll): evita buildFrame() completo si
    // solo se movió el cursor sobre el mismo viewport sin cambios. Si lo
    // resuelve, ya actualizó cachés/stats/snapshots y pintó; si no, se cae al
    // camino completo de abajo sin haber mutado nada. Cursor-move sigue
    // autodescartándose con Soft Wrap activo (ver sus precondiciones).
    if (tryFastCursorMove(doc, cursor, viewport, filename, modified, chrome,
                          selection, searchHighlight, bracketPair, layoutEff,
                          gitMarks)) {
        return;
    }
    // Camino rápido de scroll vertical (cualquier delta, con o sin wrap):
    // rota snapshots si hay solape o reconstruye las H filas si no lo hay.
    // Mismas garantías de equivalencia; el pintado sale del caché persistente.
    if (tryFastVerticalScroll(doc, cursor, viewport, filename, modified,
                              chrome, selection, searchHighlight, bracketPair,
                              layoutEff, gitMarks)) {
        return;
    }
    Frame f = buildFrame(doc, cursor, viewport, filename, modified, chrome,
                         selection, searchHighlight, bracketPair, wrapIndex_,
                         layoutEff, gitMarks);
    const bool havePrevContent = contentHasCache_;
    const FrameCursor prevContent = contentCursor_;
    lastChrome_ = f.chrome;
    lastAccent_ = f.statusAccent;
    noteCursorForBlink(f.cursor);
    lastCursor_ = f.cursor;
    lastLayout_ = f.layout;
    std::vector<GuiContentRow> fresh;
    snapshotFrameContent(f, fresh);
    // P2-copias: `fresh` se conserva local hasta terminar el pintado; al
    // final se publica el snapshot (una copia) y se transfiere al caché por
    // movimiento, sin segunda copia profunda.
    lastListLines_.clear();
    lastListSelected_ = -1;
    lastListScroll_ = 0;
#ifdef HAVE_SDL2
    const bool shown = cursorShown();
#endif

    // --- Diff por línea contra el caché de contenido ---
    const int contentH = static_cast<int>(fresh.size());
    const int cw = font_.cellW();
    const int ch = font_.cellH();
    const bool chromeSame = contentHasCache_ && contentChrome_ == f.chrome &&
                            contentAccent_ == f.statusAccent;
    const bool layoutSame =
        contentHasCache_ && sameLayout(contentLayout_, f.layout);
    // P2-resize: la celda física forma parte de la validez (ver header).
    const bool metricsSame = contentHasCache_ && contentCellW_ == cw &&
                             contentCellH_ == ch;
    const bool wrapEnabled = frameBuilder_.isWrapEnabled(wrapIndex_);
    const int wrapWidth = wrapEnabled && wrapIndex_
        ? wrapIndex_->textWidth()
        : 0;
    const bool full = !contentHasCache_ || !layoutSame ||
                      contentDark_ != dark_ || !metricsSame ||
                      contentWrap_ != wrapEnabled ||
                      contentWrapWidth_ != wrapWidth ||
                      contentMarkerCols_ != markerCols ||
                      contentGitEpoch_ != gitEpoch;
    bool chromeDirty = full || !chromeSame;
    std::vector<char> dirty(static_cast<size_t>(std::max(0, contentH)), 0);
    int repainted = 0, skipped = 0;
    if (full) {
        std::fill(dirty.begin(), dirty.end(), 1);
        repainted = contentH;
    } else {
        for (int i = 0; i < contentH; ++i) {
            bool same = i < static_cast<int>(contentRows_.size()) &&
                        contentRows_[static_cast<size_t>(i)] == fresh[static_cast<size_t>(i)];
            dirty[static_cast<size_t>(i)] = same ? 0 : 1;
        }
        // Cursor: borrar la vieja + dibujar la nueva, siempre dentro de la
        // MISMA superficie (prevContent, no el cursor global que puede ser
        // del modal). Block fijo: solo si cambió; Bar (parpadeo): su fila
        // siempre (1 fila/frame en inserción vs N del full). En chrome no
        // marca contenido (lo cubre el overlay de chrome).
        const bool cursorChanged =
            !havePrevContent || prevContent.visible != f.cursor.visible ||
            prevContent.shape != f.cursor.shape ||
            !(prevContent.cell == f.cursor.cell);
        if (cursorChanged) {
            if (havePrevContent) markCursorRow(dirty, f.layout, prevContent);
            markCursorRow(dirty, f.layout, f.cursor);
        } else if (f.cursor.visible &&
                   f.cursor.shape == FrameCursorShape::Bar &&
                   f.cursor.cell.valid()) {
            markCursorRow(dirty, f.layout, f.cursor);
        }
        for (char d : dirty) (d ? repainted : skipped) += 1;
    }
    noteStats(full, repainted, skipped, chromeDirty);
    contentChrome_ = f.chrome;
    contentAccent_ = f.statusAccent;
    contentLayout_ = f.layout;
    contentDark_ = dark_;
    contentCellW_ = cw;
    contentCellH_ = ch;
    contentCursor_ = f.cursor;
    contentHasCache_ = true;
    lastIsList_ = false;
    // Estado de validación incremental (ver contentTop_): lo publica el camino
    // completo y lo consumen/rotan los caminos rápidos. Sin esto el fast path
    // nunca podría validar sus precondiciones.
    contentTop_ = viewport.top;
    contentTopOffset_ = viewport.topOffset;
    contentWrap_ = frameBuilder_.isWrapEnabled(wrapIndex_);
    contentWrapWidth_ = contentWrap_ && wrapIndex_ ? wrapIndex_->textWidth() : 0;
    contentLeft_ = viewport.left;
    contentVpWidth_ = viewport.width;
    contentVpHeight_ = viewport.height;
    contentLineCount_ = doc.lineCount();
    contentFilename_ = filename;
    contentModified_ = modified;
    contentDocVersion_ = doc.version();
    contentDocInstance_ = doc.instanceId();
    contentCursorLine_ = cursor.line;
    contentSelection_ = selection;
    contentSearch_ = searchHighlight;
    contentBracket_ = bracketPair;
    contentCursorInMsg_ = chrome.cursorInMessageBar;
    contentGitEpoch_ = gitEpoch;
    contentMarkerCols_ = markerCols;
#ifdef HAVE_SDL2
    if (sdlRenderer_) {
        lastCaptureValid_ = false;
        SDL_Renderer* r = static_cast<SDL_Renderer*>(sdlRenderer_);
        const GuiColor bg = guichrome::background(dark_);
        // el parcial pinta sobre el framebuffer persistente
        // (las filas limpias conservan sus píxeles AHÍ, no en el backbuffer).
        // Despues se compone a ventana con clear+copia+Present: el backbuffer nunca se lee.
        int wPx = 0, hPx = 0, capW = 0, capH = 0;
        bool fbFresh = false;
        SDL_Texture* fb = nullptr;
        if (resolveFramePixels(f.layout, wPx, hPx, capW, capH)) {
            bool fr = false;
            fb = static_cast<SDL_Texture*>(acquireFb(
                contentFb_[contentFbActive_], sdlRenderer_, wPx, hPx, capW,
                capH, fr));
            fbFresh = (fb != nullptr) && fr;
        }
        if (!fb) {
            // Fallback sin render targets: composición completa directa en
            // ventana (el parcial no es seguro sin superficie persistente).
            presentWindow(r, bg, f.layout, ch, f.chrome, f.statusAccent,
                          f.cursor, shown, &f, nullptr, -1,
                          /*withScrollbar=*/true);
        } else {
            if (!prepareFramebufferTarget(r, fb)) {
                // Fallback seguro: composición completa directa en ventana
                // cuando no se puede preparar el target del framebuffer (B.1).
                presentWindow(r, bg, f.layout, ch, f.chrome, f.statusAccent,
                              f.cursor, shown, &f, nullptr, -1,
                              /*withScrollbar=*/true);
            } else {
                const auto fg = guichrome::framePixelGeometry(
                    f.layout, drawablePixelW_, drawablePixelH_ - contentTopInset_,
                    font_.cellW(), font_.cellH());
                const int activeRightPx = fg.logicalWidth + fg.rightSpacerPx;
                // Paso A.2/E: si la textura persistente no está válida para el
                // activeRightPx actual (p. ej. tras un resize que cambió
                // rightSpacerPx), el camino partial no es seguro: las filas
                // limpias conservan píxeles del ancho anterior. Forzar render
                // completo.
                const bool paintAll =
                    full || fbFresh ||
                    contentFb_[contentFbActive_].validActiveRightPx_ != activeRightPx;
                if (paintAll) {
                    SDL_SetRenderDrawColor(r, bg.r, bg.g, bg.b, bg.a);
                    SDL_RenderClear(r);
                    paintFrameContent(r, font_, dark_, f.layout, f,
                                      activeRightPx);
                    paintContentCursor(r, font_, dark_, f.layout, f.cursor, shown,
                                       &f, nullptr, -1);
                    contentFb_[contentFbActive_].validActiveRightPx_ =
                        activeRightPx;
                } else {
                    // Parcial sobre la textura: sin RenderClear; solo filas
                    // dirty + cursor. El chrome lo pinta el overlay una sola
                    // vez. Lee `fresh` (aún no movido).
                    for (int i = 0; i < contentH; ++i)
                        if (dirty[static_cast<size_t>(i)])
                            paintSnapshotRow(r, font_, dark_, f.layout, i,
                                             fresh[static_cast<size_t>(i)],
                                             f.gutter, activeRightPx);
                    paintContentCursor(r, font_, dark_, f.layout, f.cursor,
                                       shown, &f, nullptr, -1);
                }
                presentFramebuf(r, fb, bg, f.layout, ch, f.chrome, f.cursor,
                                shown);
            }
        }
    }
#else
    // Sin SDL2: no-op (el loop nunca llega acá, main avisa antes).
#endif
    // P2-copias: `fresh` sirvió al diff y al pintado; recién acá se publica
    // el snapshot de observabilidad (ÚNICA copia profunda) y se transfiere
    // al caché por movimiento. Todos los caminos lo guardan (con/sin SDL).
    lastContentRows_ = fresh;
    contentRows_ = std::move(fresh);
}

void GuiRenderer::renderListCommon(std::vector<ListLine> lines,
                                       const ChromeData& chrome,
                                       StyleRole accent, const Layout& layout,
                                       const FrameCursor& next, int selectedRow,
                                       int selSnapshot, int scrollSnapshot) {
    const bool havePrevList = listHasCache_;
    const FrameCursor prevList = listCursor_;
    lastChrome_ = chrome;
    lastAccent_ = accent;
    lastLayout_ = layout;
    lastContentRows_.clear();
    // P2-copias: `lines` (parámetro por valor) se conserva hasta terminar el
    // pintado; el snapshot y el move al caché van al final (ver abajo).
    lastListSelected_ = selSnapshot;
    lastListScroll_ = scrollSnapshot;
    noteCursorForBlink(next);
    lastCursor_ = next;
#ifdef HAVE_SDL2
    const bool shown = cursorShown();
#endif

    const int listH = static_cast<int>(lines.size());
    const int lcw = font_.cellW();
    const int lch = font_.cellH();
    const bool chromeSame = listHasCache_ && listChrome_ == chrome &&
                            listAccent_ == accent;
    const bool layoutSame =
        listHasCache_ && sameLayout(listLayout_, layout);
    // P2-resize: igual que en el contenido (ver renderScreenDiff).
    const bool listMetricsSame = listHasCache_ && listCellW_ == lcw &&
                                 listCellH_ == lch;
    const bool full = !listHasCache_ || !layoutSame || listDark_ != dark_ ||
                      !listMetricsSame;
    bool chromeDirty = full || !chromeSame;
    std::vector<char> dirty(static_cast<size_t>(std::max(0, listH)), 0);
    int repainted = 0, skipped = 0;
    if (full) {
        std::fill(dirty.begin(), dirty.end(), 1);
        repainted = listH;
    } else {
        for (int i = 0; i < listH; ++i) {
            bool same = i < static_cast<int>(listLines_.size()) &&
                        listLines_[static_cast<size_t>(i)] == lines[static_cast<size_t>(i)];
            if (same && i != listSelectedRow_ && i != selectedRow)
                continue;  // ni texto ni destacado cambiaron
            if (same && i == listSelectedRow_ && i == selectedRow) continue;
            dirty[static_cast<size_t>(i)] = 1;
        }
        // Cursor Block fijo (abrir/buffers): borrar la vieja + dibujar la
        // nueva dentro de la MISMA superficie (prevList). Bar (SaveAs, en el
        // chrome): su animación la cubre paintChrome de abajo.
        const bool listCursorChanged =
            !havePrevList || prevList.visible != next.visible ||
            prevList.shape != next.shape || !(prevList.cell == next.cell);
        if (next.shape == FrameCursorShape::Block && listCursorChanged) {
            if (havePrevList) markCursorRow(dirty, layout, prevList);
            markCursorRow(dirty, layout, next);
        }
        for (char d : dirty) (d ? repainted : skipped) += 1;
    }
    noteStats(full, repainted, skipped, chromeDirty);
    listChrome_ = chrome;
    listAccent_ = accent;
    listLayout_ = layout;
    listDark_ = dark_;
    listCellW_ = lcw;
    listCellH_ = lch;
    listSelectedRow_ = selectedRow;
    listCursor_ = next;
    listHasCache_ = true;
    lastIsList_ = true;
#ifdef HAVE_SDL2
    if (sdlRenderer_) {
        lastCaptureValid_ = false;
        SDL_Renderer* r = static_cast<SDL_Renderer*>(sdlRenderer_);
        const GuiColor bg = guichrome::background(dark_);
        // P1: igual que el contenido (ver renderScreenDiff): el parcial pinta
        // sobre el framebuffer persistente y compone con clear+copia+Present.
        // Lee `lines` (aún no movido).
        int wPx = 0, hPx = 0, capW = 0, capH = 0;
        bool fbFresh = false;
        SDL_Texture* fb = nullptr;
        if (resolveFramePixels(layout, wPx, hPx, capW, capH)) {
            bool fr = false;
            fb = static_cast<SDL_Texture*>(
                acquireFb(listFb_, sdlRenderer_, wPx, hPx, capW, capH, fr));
            fbFresh = (fb != nullptr) && fr;
        }
        if (!fb) {
            // Fallback sin render targets: composición completa directa en
            // ventana (el parcial no es seguro sin superficie persistente).
            presentWindow(r, bg, layout, lch, lastChrome_, lastAccent_,
                          lastCursor_, shown, nullptr, &lines, selectedRow,
                          /*withScrollbar=*/false);
        } else {
            if (!prepareFramebufferTarget(r, fb)) {
                // Fallback seguro: composición completa directa en ventana
                // cuando no se puede preparar el target del framebuffer (B.1).
                presentWindow(r, bg, layout, lch, lastChrome_, lastAccent_,
                              lastCursor_, shown, nullptr, &lines, selectedRow,
                              /*withScrollbar=*/false);
            } else {
                const auto fg = guichrome::framePixelGeometry(
                    layout, drawablePixelW_, drawablePixelH_ - contentTopInset_,
                    font_.cellW(), font_.cellH());
                const int activeRightPx = fg.logicalWidth + fg.rightSpacerPx;
                // Paso A.2/E: si listFb_ no está válida para el activeRightPx
                // actual, forzar render completo para no dejar filas con gap
                // obsoleto.
                const bool paintAll =
                    full || fbFresh || listFb_.validActiveRightPx_ != activeRightPx;
                if (paintAll) {
                    SDL_SetRenderDrawColor(r, bg.r, bg.g, bg.b, bg.a);
                    SDL_RenderClear(r);
                    paintListContent(r, font_, dark_, layout, lines, selectedRow,
                                     activeRightPx);
                    paintContentCursor(r, font_, dark_, layout, lastCursor_,
                                       shown, nullptr, &lines, selectedRow);
                    listFb_.validActiveRightPx_ = activeRightPx;
                } else {
                    for (int i = 0; i < listH; ++i)
                        if (dirty[static_cast<size_t>(i)])
                            paintSnapshotListRow(r, font_, dark_, layout, i,
                                                 lines[static_cast<size_t>(i)],
                                                 i == selectedRow,
                                                 activeRightPx);
                    paintContentCursor(r, font_, dark_, layout, lastCursor_,
                                       shown, nullptr, &lines, selectedRow);
                }
                presentFramebuf(r, fb, bg, layout, lch, lastChrome_,
                                lastCursor_, shown);
            }
        }
    }
#else
    // Sin SDL2: no-op.
#endif
    // P2-copias: `lines` sirvió al diff y al pintado; recién acá se publica
    // el snapshot de observabilidad (ÚNICA copia profunda) y se transfiere
    // al caché por movimiento. Todos los caminos lo guardan (con/sin SDL).
    lastListLines_ = lines;
    listLines_ = std::move(lines);
}

void GuiRenderer::renderNameList(const std::vector<std::string>& names,
                                 int selected, int scroll,
                                 const ChromeData& chrome, StyleRole accent,
                                 int width, int height) {
    const Layout baseLayout = frameBuilder_.calculateLayout(height, width);
    const int total = static_cast<int>(names.size());
    // `visible` es la altura de contenido del layout base; el rail del
    // scrollbar es un overlay horizontal que no reduce la cantidad de filas
    // visibles, por lo que content.height no cambia al reservarlo.
    const int visible = std::max(0, baseLayout.content.height);
    // Regla de oro del scrollbar, calculada desde los datos de este listado
    // (no desde scrollInfo_ residual de un frame o modo anterior).
    const bool hasOverflow = visible > 0 && total > visible;
    const Layout layout = listLayoutForScrollbar(baseLayout, hasOverflow);
    // Cursor en la lista (igual que TTY: fila relativa del seleccionado,
    // col 0). `scroll` es la primera fila visible (desacoplada del indice
    // seleccionado), asi arrastrar el thumb mueve el contenido y no solo el
    // indice. Esto arregla el bug del multibuffer: el scrollbar representa
    // una posicion real del viewport y la seleccion viaja dentro de el.
    const bool ok = total > 0 && selected >= 0 && selected < total;
    const int top = std::clamp(scroll, 0, std::max(0, total - visible));
    // Las lineas visibles arrancan en `top`.
    const std::vector<ListLine> lines =
        buildBufferListLines(names, visible, top);
    const int rowRel = selected - top;
    const bool okRow = ok && rowRel >= 0 && rowRel < visible;
    const int selectedRow = okRow ? rowRel : -1;
    FrameCursor next;
    if (okRow) {
        next.visible = true;
        next.shape = FrameCursorShape::Block;
        next.cell = CellPos(layout.content.col, layout.content.row + rowRel);
    } else {
        next.visible = false;
        next.cell = CellPos{};
    }
    renderListCommon(std::move(lines), chrome, accent, layout, next,
                     selectedRow, ok ? selected : -1, top);
}

void GuiRenderer::renderBufferList(const std::vector<std::string>& names,
                                   int selected, int scroll, int width,
                                   int height, Sink& sink) {
    (void)sink;
    renderNameList(names, selected, scroll, bufferListChrome(names, selected),
                   StyleRole::AccentBuffers, width, height);
}

void GuiRenderer::renderGitStatusList(const std::vector<std::string>& names,
                                      int selected, int scroll,
                                      const std::string& root,
                                      const MessageBarData& message, int width,
                                      int height, Sink& sink) {
    (void)sink;
    // Misma lista y navegación que el selector de buffers; solo cambia el
    // chrome (raíz del repo + "GIT STATUS" + MessageBar).
    renderNameList(names, selected, scroll,
                   gitStatusListChrome(names, selected, root, message),
                   StyleRole::AccentBuffers, width, height);
}

void GuiRenderer::renderFileList(const std::vector<FileListItem>& items,
                                 int selected, int scroll,
                                 const std::string& path,
                                 const MessageBarData& message, int width,
                                 int height, Sink& sink) {
    (void)sink;
    const Layout baseLayout = frameBuilder_.calculateLayout(height, width);
    const int total = static_cast<int>(items.size());
    const int visible = std::max(0, baseLayout.content.height);
    const bool hasOverflow = visible > 0 && total > visible;
    const Layout layout = listLayoutForScrollbar(baseLayout, hasOverflow);
    // Cursor en la lista (abrir), nunca en el MessageBar.
    // Defensivo: ante args fuera de contrato (selected < scroll o
    // selected-scroll >= viewport) no se pinta un cursor arbitrario
    // por encima/fuera del contenido: se oculta. En rango válido
    // es idéntico a TTY. El snapshot publica el mismo contrato.
    const int row = selected - scroll;
    const bool ok = total > 0 && selected >= 0 && selected < total &&
                    scroll >= 0 && scroll <= total && row >= 0 &&
                    row < visible;
    const int selectedRow = ok ? row : -1;
    FrameCursor next;
    if (ok) {
        next.visible = true;
        next.shape = FrameCursorShape::Block;
        next.cell = CellPos(layout.content.col, layout.content.row + row);
    } else {
        next.visible = false;
        next.cell = CellPos{};
    }
    renderListCommon(
        buildFileListLines(items, scroll, visible),
        fileListChrome(path, message, items, selected, scroll, "ABRIR ARCHIVO"),
        StyleRole::AccentAbrir, layout, next, selectedRow,
        ok ? selected : -1, scroll);
}

void GuiRenderer::renderSaveAsFileList(
    const std::vector<FileListItem>& items, int selected, int scroll,
    const std::string& path, const MessageBarData& message, int width,
    int height, Sink& sink) {
    (void)sink;
    const Layout baseLayout = frameBuilder_.calculateLayout(height, width);
    const int total = static_cast<int>(items.size());
    const int visible = std::max(0, baseLayout.content.height);
    const bool hasOverflow = visible > 0 && total > visible;
    const Layout layout = listLayoutForScrollbar(baseLayout, hasOverflow);
    // SaveAs pinta la MISMA lista que abrir (solo cambian etiqueta/accent
    // y el cursor al MessageBar): el snapshot comparte constructor.
    // La fila destacada sigue siendo la navegada (selected-scroll), aunque
    // el cursor parpadee en el input: igual que TTY (fondo ListSelected).
    const int row = selected - scroll;
    const bool okRow = total > 0 && selected >= 0 && selected < total &&
                       scroll >= 0 && scroll <= total && row >= 0 &&
                       row < visible;
    const int selectedRow = okRow ? row : -1;
    // Cursor DENTRO del input del MessageBar (igual que TTY: al final del
    // nombre, antes del sufijo decorativo via msg.cursor), nunca en la lista.
    const CellPos mbar = chrome::messageBarCursorCell(layout.chrome, message);
    FrameCursor next;
    if (mbar.valid()) {
        next.visible = true;
        next.shape = FrameCursorShape::Bar;
        next.cell = mbar;
    } else {
        next.visible = false;
        next.cell = CellPos{};
    }
    renderListCommon(
        buildFileListLines(items, scroll, visible),
        fileListChrome(path, message, items, selected, scroll, "GUARDAR COMO"),
        StyleRole::AccentGuardar, layout, next, selectedRow,
        okRow ? selected : -1, scroll);
}

void GuiRenderer::setScrollInfo(GuiScrollInfo info) {
    scrollInfo_ = info;
}

int GuiRenderer::scrollbarMaxTop() const {
    if (scrollInfo_.visible <= 0) {
        return 0;
    }
    return std::max(0, scrollInfo_.total - scrollInfo_.visible);
}

int GuiRenderer::contentReserveCols(const Layout& baseLayout,
                                    bool wrapEnabled) const {
    // Columnas del area de contenido reservadas al scrollbar overlay (rail del
    // borde derecho) cuando esta visible (overflow real, sin soft-wrap). Se
    // calcula sobre el layout original del frame que se va a renderizar y se
    // reusa contentLayoutForRail() (fuente unica de la geometria del rail) para
    // obtener el ancho efectivo: la reserva es exactamente la diferencia entre
    // el contenido original y el reducido por la reserva.
    //
    // `wrapEnabled` viene del Editor (isWrapEnabledFor del buffer ACTUAL): el
    // renderer no consulta wrapIndex_, que puede seguir apuntando al indice del
    // buffer anterior (Markdown con wrap -> TXT sin wrap) y devolveria 0 en el
    // primer frame del nuevo buffer.
    if (wrapEnabled) {
        return 0;
    }
    // Regla de oro del scrollbar: solo con overflow real (total > visible).
    if (!scrollbarEnabled()) {
        return 0;
    }
    if (font_.cellW() <= 0) {
        return 0;
    }
    const Layout effective = contentLayoutForRail(baseLayout, /*railVisible=*/true);
    return std::max(0, baseLayout.content.width - effective.content.width);
}

bool GuiRenderer::scrollbarEnabled() const {
    // Regla de oro del scrollbar: solo aparece cuando el contenido no
    // alcanza para llenar el viewport (total > visible).
    if (scrollInfo_.visible <= 0) {
        return false;
    }
    return scrollbarMaxTop() > 0;
}

Layout GuiRenderer::contentLayoutForRail(const Layout& layout,
                                         bool railVisible) const {
    // Reserva el rail del scrollbar sobre el area de contenido: descuenta
    // columnas completas que cubren el ancho del track; en el caso limite
    // reduce content.width hasta 0 para evitar solapamiento con el track.
    // La geometria del borde activo usa la MISMA funcion que
    // scrollbarTrackRect (guichrome::activeRightPx), para que ambas no
    // diverjan si cambia la regla del gap horizontal.
    if (!railVisible) {
        return layout;
    }
    Layout eff = layout;
    const int cw = font_.cellW();
    if (cw <= 0) {
        return eff;
    }
    const int railPx = scrollbarWidthPx(cw);
    const int reserveCols = (railPx + cw - 1) / cw;
    const int newWidth = std::max(0, eff.content.width - reserveCols);
    if (newWidth < eff.content.width) {
        eff.content.width = newWidth;
    }
    const int fullCols =
        std::max(layout.chrome.col + layout.chrome.width,
                 layout.content.col + layout.content.width);
    const int trackX =
        guichrome::activeRightPx(fullCols * cw, drawablePixelW_, cw) - railPx;
    while (eff.content.width > 0 &&
           (eff.content.col + eff.content.width) * cw > trackX) {
        --eff.content.width;
    }
    return eff;
}

Layout GuiRenderer::listLayoutForScrollbar(const Layout& layout, bool hasOverflow) const {
    // Se aplica solo cuando el listado realmente tiene overflow (total >
    // visible), calculado desde sus propios datos, no desde scrollInfo_
    // residual.
    if (!hasOverflow) {
        return layout;
    }
    return contentLayoutForRail(layout, /*railVisible=*/true);
}

// rectángulo de la pista del scrollbar en PÍXELES DEL DRAWABLE.
// `resizeBorderPx` es el margen de redimensionado en píxeles del drawable
// (p. ej., a HiDPI 2×, 8 puntos de ventana = 16 px del drawable).
// Valor por defecto 0 para compatibilidad con tests sin SDL.
GuiPixelRect GuiRenderer::scrollbarTrackRect(const Layout& layout, int resizeBorderPx) const {
    const int cw = font_.cellW();
    const int ch = font_.cellH();

    if (cw <= 0 || ch <= 0) {
        return {};
    }

    const int w = scrollbarWidthPx(cw);
    // El ancho lógico del frame es el de la ventana (chrome), no el del área
    // de contenido: cuando el scrollbar está visible, renderScreenDiff reduce
    // content.width para que el texto/cursor no invadan el track. El track
    // debe seguir anclado al borde derecho real de la ventana, no al borde
    // del contenido reducido.
    const int fullCols =
        std::max(layout.content.col + layout.content.width,
                 layout.chrome.col + layout.chrome.width);
    // activeRightPx = borde derecho REAL del área activa (incluye el gap
    // horizontal rightSpacerPx cuando el modo es "exact"; en modo legacy
    // coincide con logicalWidth). El track se ancla a este extremo activo
    // en lugar del borde lógico, de modo que el gap quede a la izquierda del
    // track (dentro del área activa) y sea rellenado por los pintores de filas
    // (Paso D). La regla vive en guichrome::activeRightPx para compartirla con
    // la reserva del scrollbar en renderScreenDiff.
    const int activeRightPx =
        guichrome::activeRightPx(fullCols * cw, drawablePixelW_, cw);
    const int x = activeRightPx - w - resizeBorderPx;
    const int y = contentTopInset_ + layout.content.row * ch;
    // Altura del track: distancia física entre el inicio del contenido y el
    // inicio del chrome inferior. Usamos lastChromeGeometry_.statusTop cuando
    // las métricas del drawable están inicializadas y el chrome está anclado;
    // si las métricas están inicializadas pero el chrome no está anclado
    // (gap mayor a una celda), calculamos chromeTop desde drawablePixelH_.
    // Sin métricas de drawable (tests sin SDL), conservamos el comportamiento
    // previo (solo altura del contenido).
    int h;
    if (drawableMetricsInitialized_) {
        int chromeTop;
        if (lastChromeGeometry_.anchored) {
            chromeTop = contentTopInset_ + lastChromeGeometry_.statusTop;
        } else {
            chromeTop = drawablePixelH_ - layout.chrome.height * ch;
        }
        h = std::max(0, chromeTop - y);
    } else {
        h = layout.content.height * ch;
    }

    if (x < 0 || y < 0 || w <= 0 || h <= 0) {
        return {};
    }

    GuiPixelRect r;
    r.x = x; r.y = y; r.w = w; r.h = h; r.valid = true;
    return r;
}

GuiPixelRect GuiRenderer::scrollbarHitRect(const Layout& layout,
                                           int resizeBorderPx) const {
    GuiPixelRect r = scrollbarTrackRect(layout, resizeBorderPx);
    if (!r.valid) {
        return r;
    }
    const int cw = font_.cellW();
    if (cw <= 0) {
        return r;
    }
    // Borde derecho del contenido pintado. La reserva descuenta columnas
    // completas, así que el contenido puede terminar antes del track: la
    // franja intermedia no es texto ni track pintado y debe consumirla el
    // scrollbar para que el Editor no reciba un clic en una celda invisible.
    const int contentRightPx =
        (layout.content.col + layout.content.width) * cw;
    if (contentRightPx < r.x) {
        const int newX = std::max(0, contentRightPx);
        r.w += r.x - newX;
        r.x = newX;
    }
    return r;
}

int GuiRenderer::scrollbarThumbHeightPx(int trackH) const {
    if (trackH <= 0) {
        return 0;
    }
    if (scrollInfo_.total <= 0 || scrollInfo_.visible <= 0) {
        return 0;
    }

    const float ratio = static_cast<float>(scrollInfo_.visible) / static_cast<float>(scrollInfo_.total);
    int h = static_cast<int>(ratio * static_cast<float>(trackH) + 0.5f);
    h = std::max(kScrollbarMinThumbPx, h);
    h = std::min(h, trackH);

    return h;
}

GuiPixelRect GuiRenderer::scrollbarThumbRect(const Layout& layout,
                                             int resizeBorderPx) const {
    if (!scrollbarEnabled()) {
        return {};
    }

    const GuiPixelRect track = scrollbarTrackRect(layout, resizeBorderPx);
    if (track.h <= 0) {
        return {};
    }

    const int thumbH = scrollbarThumbHeightPx(track.h);
    if (thumbH <= 0) {
        return {};
    }

    const int travel = track.h - thumbH;
    const int maxTop = scrollbarMaxTop();
    const int top = std::clamp(scrollInfo_.top, 0, maxTop);

    int thumbY = track.y;
    if (travel > 0 && maxTop > 0) {
        const float pct = static_cast<float>(top) / static_cast<float>(maxTop);
        thumbY = track.y + static_cast<int>(pct * static_cast<float>(travel) + 0.5f);
    }

    GuiPixelRect r;
    r.x = track.x; r.y = thumbY; r.w = track.w; r.h = thumbH; r.valid = true;
    return r;
}

GuiScrollbarPress GuiRenderer::scrollbarPress(int pxX, int pxY,
                                              int resizeBorderPx) {
    GuiScrollbarPress res;

    if (!scrollbarEnabled()) {
        return res;
    }

    const GuiPixelRect track = scrollbarTrackRect(lastLayout_, resizeBorderPx);
    const GuiPixelRect hit = scrollbarHitRect(lastLayout_, resizeBorderPx);
    const GuiPixelRect thumb = scrollbarThumbRect(lastLayout_, resizeBorderPx);

    if (track.h <= 0 || thumb.h <= 0 || hit.w <= 0) {
        return res;
    }

    if (pxX < hit.x || pxX >= hit.x + hit.w) {
        return res;
    }
    if (pxY < track.y || pxY >= track.y + track.h) {
        return res;
    }

    res.handled = true;
    res.onThumb = (pxY >= thumb.y && pxY < thumb.y + thumb.h);

    if (res.onThumb) {
        res.grabOffsetPx = pxY - thumb.y;
    } else {
        res.grabOffsetPx = thumb.h / 2;
    }

    res.top = scrollbarTopFromY(pxY, res.grabOffsetPx, resizeBorderPx);
    return res;
}

int GuiRenderer::scrollbarTopFromY(int pxY, int grabOffsetPx,
                                   int resizeBorderPx) const {
    if (!scrollbarEnabled()) {
        return std::clamp(scrollInfo_.top, 0, scrollbarMaxTop());
    }

    const GuiPixelRect track = scrollbarTrackRect(lastLayout_, resizeBorderPx);
    const int thumbH = scrollbarThumbHeightPx(track.h);
    const int travel = track.h - thumbH;
    const int maxTop = scrollbarMaxTop();

    if (track.h <= 0 || thumbH <= 0 || travel <= 0 || maxTop <= 0) {
        return 0;
    }

    const int desiredThumbY = pxY - grabOffsetPx;
    const int rel = desiredThumbY - track.y;

    int top = static_cast<int>(
        (static_cast<float>(rel) / static_cast<float>(travel)) *
        static_cast<float>(maxTop) + 0.5f
    );

    return std::clamp(top, 0, maxTop);
}

#ifdef HAVE_SDL2
void GuiRenderer::paintVerticalScrollbar(SDL_Renderer* r, const Layout& layout,
                                         int resizeBorderPx) {
    if (!r || !scrollbarEnabled()) {
        return;
    }

    // Asegurar que no haya un clip rect previo limitando el área de pintado
    // del scrollbar. El track debe poder ocupar todo el espacio entre el
    // inicio del contenido y el inicio del chrome inferior.
    SDL_RenderSetClipRect(r, nullptr);

    // resizeBorderPx = 0 en el camino de producción: el track llega hasta el
    // borde derecho de la ventana. El borde de resize (kResizeBorderPts =
    // 3) se solapa con los últimos píxeles pero el scrollbar tiene prioridad
    // (se chequea primero en el hit-test nativo y en el hover).
    const GuiPixelRect track = scrollbarTrackRect(layout, resizeBorderPx);
    const GuiPixelRect thumb = scrollbarThumbRect(layout, resizeBorderPx);

    if (track.w <= 0 || track.h <= 0 || thumb.h <= 0) {
        return;
    }

    SDL_BlendMode previousBlend;
    Uint8 previousR, previousG, previousB, previousA;
    SDL_GetRenderDrawBlendMode(r, &previousBlend);
    SDL_GetRenderDrawColor(r, &previousR, &previousG, &previousB, &previousA);

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    // Track opaco, mismo color que el fondo del status bar (sin alpha:
    // el fondo del editor no se filtra a través).
    const GuiColor trackBg = guichrome::statusBackground(dark_);
    SDL_SetRenderDrawColor(r, trackBg.r, trackBg.g, trackBg.b, trackBg.a);
    SDL_Rect trackRect{static_cast<int>(track.x), static_cast<int>(track.y),
                       static_cast<int>(track.w), static_cast<int>(track.h)};
    SDL_RenderFillRect(r, &trackRect);

    const GuiColor thumbBg = dark_ ? GuiColor{0xFF, 0xFF, 0xFF, 0xFF}
                                   : GuiColor{0x40, 0x40, 0x40, 0xFF};
    SDL_SetRenderDrawColor(r, thumbBg.r, thumbBg.g, thumbBg.b, thumbBg.a);
    SDL_Rect thumbRect{static_cast<int>(thumb.x), static_cast<int>(thumb.y),
                       static_cast<int>(thumb.w), static_cast<int>(thumb.h)};
    SDL_RenderFillRect(r, &thumbRect);

    SDL_SetRenderDrawColor(r, previousR, previousG, previousB, previousA);
    SDL_SetRenderDrawBlendMode(r, previousBlend);
}
#endif

#ifdef HAVE_SDL2
void GuiRenderer::presentFramebuf(SDL_Renderer* r, SDL_Texture* fb,
                                  const GuiColor& bg, const Layout& layout, int ch,
                                  const ChromeData& chromeData,
                                  const FrameCursor& cursor, bool cursorShown) {
    // Precondición explícita: el target activo debe ser fb (los callers hacen
    // SDL_SetRenderTarget(r, fb) justo antes de invocar esta función).
    // La geometría física se resuelve UNA vez con las métricas ya medidas del
    // drawable; la misma instantánea decide el relleno del framebuffer, el
    // rectángulo de copia y el overlay del chrome (sin consultas SDL nuevas).
    assert(drawableMetricsInitialized_);
    updateChromeGeometry(layout, drawablePixelW_, drawablePixelH_);
    const guichrome::FramePixelGeometry frame = lastFrameGeometry_;

    int texW = 0, texH = 0;
    SDL_QueryTexture(fb, nullptr, nullptr, &texW, &texH);
    const int copyW = std::min(frame.width > 0 ? frame.width : texW, texW);
    const int copyH = std::min(frame.height > 0 ? frame.height : texH, texH);

    // Normalizar en el framebuffer las regiones que NO son contenido:
    //  - camino exacto: pseudo columna (derecha) + pseudo fila y chrome
    //    (debajo del contenido), de modo que el framebuffer represente
    //    exactamente el frame activo también en repintados parciales;
    //  - camino legacy: las filas lógicas del chrome (comportamiento previo).
    // El chrome real se pinta por el overlay tras la copia a ventana.
    SDL_Texture* currentTarget = SDL_GetRenderTarget(r);
    assert(currentTarget == fb);
    if (currentTarget == fb && ch > 0) {
        SDL_SetRenderDrawColor(r, bg.r, bg.g, bg.b, bg.a);
        if (frame.valid && frame.exact) {
            const int contentBottom = layout.content.height * ch;
            // Pseudo fila: espacio físico entre contenido y chrome, rellenado
            // con fondo. preChromeSpacerPx es la fuente única de este valor
            // (no se recalcula: no desplaza el anclaje inferior del chrome).
            const int gapH = std::min(frame.preChromeSpacerPx,
                                      copyH - contentBottom);
            if (gapH > 0) {
                SDL_Rect gapRect{0, contentBottom, copyW, gapH};
                SDL_RenderFillRect(r, &gapRect);
            }
            // Filas de chrome: se normalizan con fondo (el overlay las pinta
            // después). El inicio físico del chrome es contentBottom + gapH,
            // manteniendo el anclaje inferior intacto.
            const int chromeTopPx = contentBottom + gapH;
            if (chromeTopPx < copyH) {
                SDL_Rect chromeRect{0, chromeTopPx, copyW,
                                    copyH - chromeTopPx};
                SDL_RenderFillRect(r, &chromeRect);
            }
            // Pseudo columna: no se rellena acá. Los pintores de filas
            // (paintFrameContent, paintSnapshotRow, paintListContent,
            // paintSnapshotListRow) ya extienden sus fondos hasta
            // activeRightPx (logicalWidth + rightSpacerPx) con el estilo
            // correspondiente, incluido CurrentLine. Rellenar acá con el
            // fondo general destruiría el fondo de la línea actual.
        } else if (layout.chrome.height > 0) {
            const int chromeStartY = layout.chrome.row * ch;
            const int chromeHeightPx = layout.chrome.height * ch;
            if (chromeStartY < copyH && chromeHeightPx > 0) {
                const int fillH = std::min(chromeHeightPx, copyH - chromeStartY);
                SDL_Rect crect{0, chromeStartY, copyW, fillH};
                SDL_RenderFillRect(r, &crect);
            }
        }
    }

    // Límites físicos del chrome para el overlay.
    //  - En modo exacto: ancho incluye rightSpacerPx, alto comienza tras la
    //    pseudo fila y termina en el borde inferior del frame activo.
    //  - En modo legacy: ancho lógico sin rightSpacer, alto comienza en la
    //    fila lógica del chrome.
    // El texto y las celdas del chrome siguen limitados al ancho lógico;
    // solo el fondo del chrome se extiende hasta chromeRightPx.
    int chromeLeftPx = 0;
    int chromeRightPx = 0;
    int chromeTopPx = 0;
    int chromeBottomPx = 0;
    if (frame.valid && frame.exact) {
        const int contentBottom = layout.content.height * ch;
        const int gapH = std::min(frame.preChromeSpacerPx,
                                  copyH - contentBottom);
        chromeLeftPx = 0;
        chromeRightPx = frame.logicalWidth + frame.rightSpacerPx;
        chromeTopPx = contentBottom + gapH;
        chromeBottomPx = copyH;
    } else if (layout.chrome.height > 0) {
        const int cw = font_.cellW();
        chromeLeftPx = layout.chrome.col * cw;
        chromeRightPx = layout.chrome.width * cw;
        chromeTopPx = layout.chrome.row * ch;
        chromeBottomPx = copyH;
    }

    // Copiar SOLO el rectángulo activo, 1:1 (nunca escalar celdas). La
    // capacidad reservada puede ser mayor; el viewport/clip del target de
    // ventana y los rects fuente/destino evitan mostrar píxeles sobrantes.
    SDL_SetRenderTarget(r, nullptr);
    SDL_SetRenderDrawColor(r, bg.r, bg.g, bg.b, bg.a);
    SDL_RenderClear(r);
    SDL_Rect src{0, 0, copyW, copyH};
    SDL_Rect dst{0, contentTopInset_, copyW, copyH};
    SDL_RenderCopy(r, fb, &src, &dst);

    SDL_RenderSetViewport(r, nullptr);

    // Primero: composición del chrome y relleno del gap (incluye la columna
    // del scrollbar). Luego el scrollbar se pinta por encima.
    paintWindowChromeOverlays(r, font_, dark_, layout, chromeData,
                              /*accent=*/lastAccent_, cursor, cursorShown,
                              ch, contentTopInset_, titleBar_,
                              lastChromeGeometry_,
                              chromePaintCalls_, messageBarCursorPaints_,
                              drawablePixelW_, drawablePixelH_,
                              chromeLeftPx, chromeRightPx,
                              chromeTopPx, chromeBottomPx);
    paintVerticalScrollbar(r, layout);
    if (captureEnabled_) captureBackbuffer_(r);
    SDL_RenderPresent(r);
}

void GuiRenderer::presentWindow(SDL_Renderer* r, const GuiColor& bg,
                                const Layout& layout, int ch,
                                const ChromeData& chromeData,
                                StyleRole accent, const FrameCursor& cursor,
                                bool cursorShown, const Frame* contentFrame,
                                const std::vector<ListLine>* listLines,
                                int listSelectedRow, bool withScrollbar) {
    // Composición final del fallback sin render targets: clear + contenido +
    // cursor + (scrollbar) + chrome + Present. Sin segundo clear que borre el
    // contenido; el chrome se pinta exactamente una vez.
    SDL_SetRenderTarget(r, nullptr);
    SDL_SetRenderDrawColor(r, bg.r, bg.g, bg.b, bg.a);
    SDL_RenderClear(r);

    assert(drawableMetricsInitialized_);
    beginContentViewport(r, contentTopInset_, drawablePixelW_, drawablePixelH_);

    // Pintar contenido (luego de clear y viewport). El cursor de contenido
    // se pinta tras el contenido pero antes del chrome overlay.
    if (contentFrame) {
        const int activeRightPx =
            lastFrameGeometry_.logicalWidth + lastFrameGeometry_.rightSpacerPx;
        paintFrameContent(r, font_, dark_, layout, *contentFrame,
                          activeRightPx);
        paintContentCursor(r, font_, dark_, layout, cursor, cursorShown,
                           contentFrame, nullptr, -1);
    } else if (listLines) {
        const int activeRightPx =
            lastFrameGeometry_.logicalWidth + lastFrameGeometry_.rightSpacerPx;
        paintListContent(r, font_, dark_, layout, *listLines, listSelectedRow,
                         activeRightPx);
        paintContentCursor(r, font_, dark_, layout, cursor, cursorShown,
                           nullptr, listLines, listSelectedRow);
    }

    SDL_RenderSetViewport(r, nullptr);

    // Geometría de pintado del chrome para este drawable. Con las métricas ya
    // medidas por el dueño del ciclo (setDrawableMetrics / WindowSize):
    // única fuente, sin SDL_GetRendererOutputSize en el camino de pintado.
    assert(drawableMetricsInitialized_);
    const int outW = drawablePixelW_;
    const int outH = drawablePixelH_;
    updateChromeGeometry(layout, outW, outH);

    // Límites físicos del chrome para el overlay (fallback sin framebuffer).
    const guichrome::FramePixelGeometry& frame = lastFrameGeometry_;
    int chromeLeftPx = 0;
    int chromeRightPx = outW;
    int chromeTopPx = 0;
    int chromeBottomPx = outH - contentTopInset_;
    if (frame.valid && frame.exact) {
        const int contentBottom = layout.content.height * ch;
        const int gapH = std::min(frame.preChromeSpacerPx,
                                  chromeBottomPx - contentBottom);
        chromeLeftPx = 0;
        chromeRightPx = frame.logicalWidth + frame.rightSpacerPx;
        chromeTopPx = contentBottom + gapH;
        // chromeBottomPx ya está seteado a usableH
    } else if (layout.chrome.height > 0) {
        const int cw = font_.cellW();
        chromeLeftPx = layout.chrome.col * cw;
        chromeRightPx = layout.chrome.width * cw;
        chromeTopPx = layout.chrome.row * ch;
        // chromeBottomPx ya está seteado a usableH
    }

    // Primero: composición del chrome y relleno del gap.
    paintWindowChromeOverlays(r, font_, dark_, layout, chromeData,
                              accent, cursor, cursorShown, ch,
                              contentTopInset_, titleBar_,
                              lastChromeGeometry_,
                              chromePaintCalls_, messageBarCursorPaints_,
                              drawablePixelW_, drawablePixelH_,
                              chromeLeftPx, chromeRightPx,
                              chromeTopPx, chromeBottomPx);

    // Después: scrollbar por encima del fondo del gap.
    if (withScrollbar) paintVerticalScrollbar(r, layout);

    if (captureEnabled_) captureBackbuffer_(r);
    SDL_RenderPresent(r);
}
#endif
