#pragma once

#include <deque>
#include <optional>
#include <string>
#include <vector>

#include "document/Cursor.h"
#include "document/Document.h"
#include "document/Selection.h"
#include "layout/BracketMatcher.h"
#include "layout/Layout.h"
#include "layout/Viewport.h"
#include "rendering/ChromeData.h"
#include "rendering/ChromeRequest.h"
#include "rendering/frame/FrameBuilder.h"
#include "rendering/tty/TtyEncoder.h"

// ---------------------------------------------------------------------------
// TtyDiff: render diferencial del backend TTY. Zona pura: no incluye nada
// de app/; la presentación (mensaje + etiqueta + acento + forma del cursor
// + visibilidad por modo) llega ya resuelta en ChromeRequest.
//
// Dueño EXCLUSIVO de los caches codificados (rowCache_/chromeCache_ + estado
// de viewport/cursor/versión). El contrato común (Frame) nunca los ve:
// el diff compara filas YA codificadas por TtyEncoder y emite solo CSI
// puntuales (scroll de región, rewrites de fila, cursor).
//
// La lógica es la del viejo Renderer::buildDiffFrame & cía., movida acá sin
// cambios de comportamiento.
//
// EXCEPCION ARQUITECTONICA (documentada, no un bug): el contrato comun
// FrameCursor { cell, visible, shape } solo lo materializa
// FrameBuilder::buildFrame(). Los fast paths de este diff
// (buildCursorMoveFrame / buildScrollFrame / rebuild / slow path) no
// construyen un Frame: resuelven el cursor directamente con
// FrameBuilder::editorCursorPos() —el mismo resolver, sin clamp duplicado—
// y traducen su bool a "posicionar+mostrar" o "dejar oculto".
// Modelo mental:
//
//   FrameBuilder::buildFrame()
//       └─ contrato FrameCursor comun (TTY/GUI)
//
//   TtyDiff fast paths
//       └─ bypass de Frame por performance,
//          pero usan el mismo resolver de posicion/visibilidad
//
// No posee FrameBuilder ni TtyEncoder: los comparte por referencia con el
// dueño (TtyRenderer los conecta al builder único del Renderer puro).
// Un solo dueño del estado de sintaxis y del tema en todo el backend.
// ---------------------------------------------------------------------------
class TtyDiff {
public:
    TtyDiff(FrameBuilder& builder, TtyEncoder& encoder)
        : builder_(builder), encoder_(encoder) {}

    void invalidateCache() {
        hasCache_ = false;
        hasLastChromeData_ = false;
        lastGutterW_ = -1;
        lastWrapEnabled_ = false;
        lastViewportTopOffset_ = 0;   // ← nuevo
        lastGitEpoch_ = 0;
        lastMarkerCols_ = 0;
    }

    // Observabilidad para tests (solo lectura): estado del cache diferencial.
    bool hasCache() const { return hasCache_; }
    int lastViewportW() const { return lastViewportW_; }
    int lastViewportH() const { return lastViewportH_; }
    int lastGutterW() const { return lastGutterW_; }

    std::string buildDiffFrame(const Document& doc,
                               const Cursor& cursor,
                               const Viewport& viewport,
                               const std::string& filename,
                               bool modified,
                               const ChromeRequest& chrome,
                               const std::optional<Selection>& selection = std::nullopt,
                               const std::optional<Selection>& searchHighlight = std::nullopt,
                               const std::optional<BracketPair>& bracketPair = std::nullopt,
                               const softwrap::Index* wrapIndex = nullptr,
                               const GitMarks* gitMarks = nullptr);

    // Variante con layout ya resuelto (fuente unica: Editor -> computeLayout).
    // Propaga el layout completo a FrameBuilder sin reconstruirlo desde
    // viewport.height + kChromeRows, preservando la geometria de chrome.
    std::string buildDiffFrame(const Document& doc,
                               const Cursor& cursor,
                               const Viewport& viewport,
                               const std::string& filename,
                               bool modified,
                               const ChromeRequest& chrome,
                               const std::optional<Selection>& selection,
                               const std::optional<Selection>& searchHighlight,
                               const std::optional<BracketPair>& bracketPair,
                               const softwrap::Index* wrapIndex,
                               const Layout& layout,
                               const GitMarks* gitMarks = nullptr);

    // Requiere rowCache_[i] <=> línea viewport.top+i y size==contentH.
    std::string buildScrollFrame(const Document& doc,
                                 const Cursor& cursor,
                                 const Viewport& viewport,
                                 const std::string& filename,
                                 bool modified,
                                 const ChromeRequest& chrome,
                                 const std::optional<Selection>& selection,
                                 const std::optional<Selection>& searchHighlight,
                                 const std::optional<BracketPair>& bracketPair,
                                 int deltaTop,
                                 const Layout& layout,
                                 const GitMarks* gitMarks);

    static void splitRows(const std::string& body,
                          std::vector<std::string_view>* rows);

private:
    FrameBuilder& builder_;
    TtyEncoder& encoder_;

    std::deque<std::string> rowCache_; // una entrada por fila: "\x1b[K" + bytes
    std::string chromeCache_;          // chrome codificado (StatusBar + MessageBar), filas con "\r\n"
    bool hasCache_ = false;
    int cachedContentH_ = -1;
    Layout cachedLayout_;       // Layout completo usado para construir el caché
    int lastViewportW_ = -1;
    int lastViewportH_ = -1;
    int lastViewportTop_ = 0;
    int lastViewportTopOffset_ = 0;   // ← topOffset usado al construir rowCache_
    int lastViewportLeft_ = 0;
    int lastCursorLine_ = 0;
    int lastCursorCol_ = 0;
    uint64_t lastVersion_ = 0;
    int lastLineCount_ = 0;
    // Ancho del gutter usado al construir rowCache_. Si cambia (p.ej. al
    // cruzar 99->100 lineas) TODO el viewport queda con numeros desalineados:
    // los fast paths (scroll de region) solo repintan filas puntuales, asi
    // que el cambio de ancho fuerza rebuild total (ver buildDiffFrame).
    int lastGutterW_ = -1;
    bool lastWrapEnabled_ = false;
    // Epoch de las marcas Git y columnas de marcador usadas al construir el
    // caché. Un commit externo/cambio de rama puede cambiar las marcas sin
    // tocar Document::version(); sin este gate quedarían marcas viejas.
    uint64_t lastGitEpoch_ = 0;
    int lastMarkerCols_ = 0;
    ChromeData lastChromeData_;
    bool hasLastChromeData_ = false;
    std::optional<BracketPair> lastBracketPair_;
    bool hasLastBracketPair_ = false;

    std::string buildCursorMoveFrame(const Document& doc,
                                     const Cursor& cursor,
                                     const Viewport& viewport,
                                     const std::string& filename,
                                     bool modified,
                                     const ChromeRequest& chrome,
                                     const Layout& layout,
                                     const GitMarks* gitMarks);

    // Variante con layout ya resuelto: usa totalRows = content.height +
    // chrome.height para editorGeometry, preservando la geometria de chrome.
    void rebuildCache(const Document& doc, const Cursor& cursor,
                      const Viewport& viewport, const std::string& filename,
                      bool modified, const ChromeRequest& chrome,
                      const std::optional<Selection>& selection,
                      const std::optional<Selection>& searchHighlight,
                      const std::optional<BracketPair>& bracketPair,
                      const softwrap::Index* wrapIndex,
                      const Layout& layout, const GitMarks* gitMarks);

    bool patchContentRow(std::string& out, const Document& doc,
                         const Cursor& cursor, const Viewport& viewport,
                         const std::optional<Normalized>& sel,
                         const std::optional<Normalized>& searchSel,
                         const std::optional<Normalized>& bracketOpen,
                         const std::optional<Normalized>& bracketClose,
                         int docLine, const GutterMetrics& gutter,
                         int textWidth, int contentH,
                         const GitMarks* gitMarks);

    void patchChrome(std::string& out, const Document& doc,
                       const Cursor& cursor, const std::string& filename,
                       bool modified, const ChromeRequest& chrome,
                       const Layout& layout, int contentH);

    // Única operación conceptual para emitir el cursor del frame
    // diferencial. TODOS los caminos del diff pasan por acá (un camino nuevo
    // que llame directo a placeCursor() dejaría sin cursor al MessageBar):
    //   cursorInMessageBar -> cursor parpadeante al final del texto visible
    //                         del MessageBar (desactiva el del contenido);
    //   resto              -> cursor del documento (placeCursor: resolver
    //                         común, sin clamp).
    // `g` es la geometría ya resuelta del frame (los fast paths la tienen;
    // los caminos de rebuild la calculan con editorGeometry: costo
    // despreciable frente al re-encode total).
    void emitCurrentCursor(std::string& out, const Document& doc,
                          const Cursor& cursor, const Viewport& viewport,
                          const FrameBuilder::EditorGeometry& g,
                          const ChromeRequest& chrome, bool endFrame);

    // Resuelve el cursor con el resolver común (sin clamp duplicado) y lo
    // posiciona/muestra. visibleByMode==false o fuera de viewport => lo deja
    // oculto (contrato visible==false). endFrame=true cierra con endFrame en
    // vez de showCursor (camino de frame completo). Única versión con el
    // bloque resolve -> CUP -> style -> show/end (la usa emitCurrentCursor).
    void placeCursor(std::string& out, const Document& doc,
                     const Cursor& cursor, const Viewport& viewport,
                     FrameCursorShape shape, bool visibleByMode, bool endFrame);
    void placeCursor(std::string& out, const Document& doc,
                     const Cursor& cursor, const Viewport& viewport,
                     const FrameBuilder::EditorGeometry& g,
                     FrameCursorShape shape, bool visibleByMode,
                     bool endFrame);
    void emitCursor(std::string& out, CellPos pos, FrameCursorShape shape,
                    bool visible, bool endFrame);

    void updateCacheState(const Viewport& viewport, const Cursor& cursor,
                          const Document& doc, int topOffset);
};
