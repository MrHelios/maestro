#pragma once

#include <optional>
#include <string>
#include <vector>

#include "document/Cursor.h"
#include "document/Document.h"
#include "document/Selection.h"
#include "layout/BracketMatcher.h"
#include "layout/Layout.h"
#include "layout/SoftWrap.h"
#include "layout/Viewport.h"
#include "platform/CellPos.h"
#include "rendering/ChromeRequest.h"
#include "rendering/GitMarks.h"
#include "rendering/frame/Frame.h"
#include "rendering/frame/VisibleRowLayout.h"
#include "syntax/SyntaxCache.h"
#include "syntax/SyntaxHighlighter.h"
#include "syntax/SyntaxSpan.h"
#include "syntax/SyntaxToken.h"

// ---------------------------------------------------------------------------
// FrameBuilder (Fase B/C-1): construye el Frame puro desde parámetros puros.
//
// ZONA PURA: no incluye nada de app/. Recibe la presentación ya resuelta
// (rendering/ChromeRequest.h: mensaje + etiqueta + acento + forma del cursor
// + visibilidad por modo); app/ la arma con app/ChromePresentation.h antes
// de invocar. Los DTOs que produce (Frame, ChromeData, StyleRole) tampoco
// incluyen nada de app/.
//
// No emite ANSI/CSI, no toca la terminal, no guarda filas codificadas.
// Solo resuelve geometría, visibilidad, selección, brackets y sintaxis en
// segmentos {texto visible, rol semántico}. El backend (TtyEncoder/GUI)
// decide la representación concreta.
// ---------------------------------------------------------------------------
class FrameBuilder {
public:
    struct EditorGeometry {
        Layout layout;
        GutterMetrics gutter;
        int gutterW = 0;
        bool wrapEnabled = false;
        const softwrap::Index* wrapIndex = nullptr;
    };

    Frame buildFrame(const Document& doc,
                     const Cursor& cursor,
                     const Viewport& viewport,
                     const std::string& filename,
                     bool modified,
                     const ChromeRequest& chrome,
                     const std::optional<Selection>& selection = std::nullopt,
                     const std::optional<Selection>& searchHighlight = std::nullopt,
                     const std::optional<BracketPair>& bracketPair = std::nullopt,
                     const softwrap::Index* wrapIndex = nullptr,
                     const GitMarks* gitMarks = nullptr) const;

    // Variante con layout ya resuelto (fuente unica: Editor -> computeLayout).
    Frame buildFrame(const Document& doc,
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
                     const GitMarks* gitMarks = nullptr) const;

    // Una sola fila de contenido (para patches incrementales del backend).
    // Las selecciones ya vienen normalizadas (ver normalizeBracketPair).
    // Sobrecarga histórica: markerCols = 0 y sin marcas Git.
    StyledRow buildContentRow(const Document& doc,
                              const Cursor& cursor,
                              const Viewport& viewport,
                              const std::optional<Normalized>& sel,
                              const std::optional<Normalized>& searchSel,
                              const std::optional<Normalized>& bracketOpen,
                              const std::optional<Normalized>& bracketClose,
                              int docLine,
                              int gutterW,
                              int textWidth) const;

    // Variante con fila visual (para soft-wrap), histórica.
    StyledRow buildContentRow(const Document& doc,
                              const Cursor& cursor,
                              const Viewport& viewport,
                              const std::optional<Normalized>& sel,
                              const std::optional<Normalized>& searchSel,
                              const std::optional<Normalized>& bracketOpen,
                              const std::optional<Normalized>& bracketClose,
                              const softwrap::VisualRow& vrow,
                              int gutterW,
                              int textWidth) const;

    StyledRow buildContentRow(const Document& doc,
                              const Cursor& cursor,
                              const Viewport& viewport,
                              const std::optional<Normalized>& sel,
                              const std::optional<Normalized>& searchSel,
                              const std::optional<Normalized>& bracketOpen,
                              const std::optional<Normalized>& bracketClose,
                              int docLine,
                              const GutterMetrics& gutter,
                              int textWidth,
                              const GitMarks* gitMarks) const;

    StyledRow buildContentRow(const Document& doc,
                              const Cursor& cursor,
                              const Viewport& viewport,
                              const std::optional<Normalized>& sel,
                              const std::optional<Normalized>& searchSel,
                              const std::optional<Normalized>& bracketOpen,
                              const std::optional<Normalized>& bracketClose,
                              const softwrap::VisualRow& vrow,
                              const GutterMetrics& gutter,
                              int textWidth,
                              const GitMarks* gitMarks) const;

    // La geometría incorpora el índice de wrap desde el inicio, de modo que
    // todos los consumidores (contenido, cursor, cache de sintaxis) usen la
    // misma proyección visual sin depender de que el caller complete campos.
    EditorGeometry editorGeometry(const Document& doc,
                                   const Viewport& viewport,
                                   const softwrap::Index* wrapIndex = nullptr,
                                   int markerCols = kGutterGitMarkerCols) const;

    // Variante con layout ya resuelto: usa el layout pasado directamente
    // (no lo recalcula desde viewport). Para fast paths de GuiRenderer que
    // ya recibieron el layout completo del Editor.
    EditorGeometry editorGeometry(const Document& doc,
                                   const Layout& layout,
                                   const softwrap::Index* wrapIndex = nullptr,
                                   int markerCols = kGutterGitMarkerCols) const;
    // Resuelve el cursor lógico a CellPos 0-based (col=X, row=Y).
    // Contrato explícito (sin clamp silencioso):
    //   return true  -> `out` es la posición visual real (válida).
    //   return false -> cursor fuera del viewport; `out` queda inválida
    //                   (-1,-1) y NO debe usarse para pintar.
    // El llamador (buildFrame / TtyDiff) traduce false a
    // FrameCursor{visible=false} u ocultar el cursor.
    // El +1 a CUP 1-based vive solo en el borde TTY
    // (TtyEncoder::moveCursorTo(CellPos)); el -1 simétrico, en decodeMouseSgr.
    // Nota: los fast paths de TtyDiff consumen este bool directamente sin
    // construir un Frame (bypass documentado en TtyDiff.h); buildFrame es el
    // unico que materializa el FrameCursor comun.
    bool editorCursorPos(const Document& doc,
                         const Cursor& cursor,
                         const Viewport& viewport,
                         CellPos& out,
                         const softwrap::Index* wrapIndex = nullptr) const;
    bool editorCursorPos(const Document& doc,
                         const Cursor& cursor,
                         const Viewport& viewport,
                         const EditorGeometry& g,
                         CellPos& out) const;

    // Soft-wrap: acceso al índice y mapeo de cursor (usa índice externo si se provee)
    bool isWrapEnabled(const softwrap::Index* external) const { return external && external->enabled(); }
    const softwrap::Index& wrapIndex(const softwrap::Index* external) const { return *external; }

    Layout calculateLayout(int contentRows, int width) const;

    // Sincroniza el lenguaje de sintaxis con el filename. Devuelve true si
    // cambió (el backend debe tratarlo como rebuild total, como hacía el
    // viejo Renderer::updateSyntaxLanguage al limpiar hasCache_).
    bool updateSyntaxLanguage(const std::string& filename) const;

    void setExternalSyntaxCache(SyntaxCache* c) { externalCache_ = c; }
    SyntaxCache* externalSyntaxCache() const { return externalCache_; }
    SyntaxCache& activeCache() const {
        return externalCache_ ? *externalCache_ : syntaxCache_;
    }

    static void normalizeBracketPair(const std::optional<BracketPair>& pair,
                                     std::optional<Normalized>& outOpen,
                                     std::optional<Normalized>& outClose);
    static StyleRole syntaxRoleFor(SyntaxToken tok);

    // Payload puro del chrome (barato: sin filas). Lo usan buildFrame y el
    // backend para patches del chrome sin reconstruir contenido.
    //   data.statusBar -> StatusBar (fila superior fija)
    //   data.message -> MessageBar (fila inferior, MessageBarData: texto+tipo)
    struct ChromePayload {
        ChromeData data;
        StyleRole statusAccent = StyleRole::StatusAccentDefault;
    };
    ChromePayload buildChrome(const std::string& filename, bool modified,
                              const Cursor& cursor, int totalLines,
                              const ChromeRequest& chrome) const;

private:
    struct SynVis {
        int s;
        int e;
        SyntaxToken tok;
    };

    // Buffers de trabajo por fila: clear() conserva la capacidad.
    mutable std::vector<SynVis> synVis_;
    mutable std::vector<int> bounds_;

    mutable SyntaxHighlighter syntaxHighlighter_;
    mutable SyntaxCache syntaxCache_;
    mutable SyntaxCache* externalCache_ = nullptr;
    // Tabla byte->columna reutilizada entre filas (mismo criterio de mutable
    // que syntaxCache_: el cache muta entre filas, no por hilo nuevo).
    mutable VisibleRowLayout layout_;

    SyntaxState syntaxStateAt(const Document& doc, int targetLine) const;
};
