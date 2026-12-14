#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "base/SmallVec.h"
#include "layout/Gutter.h"
#include "layout/Layout.h"
#include "platform/CellPos.h"
#include "rendering/ChromeData.h"
#include "rendering/GitMarks.h"
#include "rendering/Style.h"

// ---------------------------------------------------------------------------
// Frame (Fase B/C-1): descripción pura de la pantalla, SIN ANSI/CSI.
//
// REGLA ARQUITECTÓNICA: Frame nunca contiene secuencias de escape ni
// operaciones de terminal. Los caches codificados (rowCache_, chromeCache_)
// pertenecen exclusivamente a rendering/tty (TtyDiff).
//
//   Editor -> FrameBuilder -> Frame -> TtyEncoder -> diff/scroll -> STDOUT
//                              \-> GuiPainter -> Qt/etc. (futuro)
//
// Los segmentos llevan texto visible + rol semántico; el backend decide la
// representación concreta (ANSI en TTY, colores Qt en GUI).
//
// PRESUPUESTO DE ALLOCATIONS (perf kRenderViewport, baseline 164/frame):
// cada fila posee UN solo buffer (`arena`, 1 alloc) y los segmentos son
// vistas sobre él (cero copias). `segs` es inline hasta 8 segmentos.
// Mover una fila preserva direcciones (std::string mueve el buffer sin
// copiar); copiar está prohibido para no colgar vistas del original.
// ---------------------------------------------------------------------------

// Tramo de texto visible con un rol semántico. `text` es UTF-8 visible
// (nunca contiene '\x1b') y referencia la arena de su propia fila.
struct FrameSegment {
    std::string_view text;
    StyleRole role = StyleRole::Default;
};

// Fila de contenido ya recortada al viewport. `isCurrentLine` indica la fila
// del cursor: el backend la usa para envolver segmentos Default/Syntax con
// el fondo de línea actual (igual que el viejo renderEditorRow).
struct StyledRow {
    StyledRow() = default;
    StyledRow(const StyledRow&) = delete;
    StyledRow& operator=(const StyledRow&) = delete;
    StyledRow(StyledRow&&) = default;
    StyledRow& operator=(StyledRow&&) = default;

    std::string arena; // único dueño de los bytes; 1 alloc por fila
    SmallVec<FrameSegment, 8> segs;
    bool isCurrentLine = false;

    // Marcas Git resueltas para esta fila visual. `gitMark` solo se emite en
    // la primera fila visual de la línea lógica; los triángulos de borrado
    // viven en los límites (arriba de la primera fila / abajo de la última).
    GitLineMark gitMark = GitLineMark::None;
    bool gitDeletedAbove = false;
    bool gitDeletedBelow = false;
};

// Forma visual del cursor para el contrato común TTY/GUI.
// NOTA: se llama FrameCursorShape (y no CursorShape) porque X11/X.h define
// `#define CursorShape 0` y cualquier uso del identificador rompe la
// compilación cuando los headers de X11 ya fueron incluidos (p. ej. via
// X11Clipboard.h antes que Frame.h).
//
// REGLA DE CAPAS: el DTO no conoce el modo del Editor (app::State). El
// adaptador (FrameBuilder, que sí conoce app/) traduce State -> shape
// (ver app/ChromePresentation.h::cursorShapeFor) antes de rellenar el
// Frame. El backend solo lee `shape`.
enum class FrameCursorShape {
    Block, // Navegacion/Seleccion/etc: bloque (ANSI en TtyEncoder)
    Bar,   // Interaccion: barra (ANSI en TtyEncoder)
};

// Cursor visual con contrato explícito (comun TTY/GUI):
//
//   visible == true  -> `cell` es la posicion visual real (0-based) y el
//                       backend debe pintar el cursor ahi con `shape`.
//   visible == false -> el cursor logico esta fuera del viewport (ej. rueda
//                       con suppressScrollToCursor_) o el modo lo oculta
//                       (Busqueda). `cell` NO debe utilizarse para pintar.
//
// El GUI no reproduce ningun clamp: solo mira `visible`. El backend TTY
// tampoco clampa: si no es visible deja el cursor oculto (hideCursor sin
// show posterior).
struct FrameCursor {
    CellPos cell; // 0-based (col=X, row=Y); valido solo si visible==true
    // Default seguro: oculto, consistente con celda invalida (-1,-1)
    // (la da el default de CellPos; no duplicar el {-1,-1} acá).
    // Todo Frame valido lo rellena FrameBuilder::buildFrame.
    // NOTA: sin campo `state`: el modo ya viene resuelto como `shape` +
    // `visible` (la politica "Busqueda oculta el cursor" la aplica el
    // adaptador). El backend nunca necesita el State.
    bool visible = false;
    FrameCursorShape shape = FrameCursorShape::Block;
};

struct Frame {
    Frame() = default;
    Frame(const Frame&) = delete;
    Frame& operator=(const Frame&) = delete;
    Frame(Frame&&) = default;
    Frame& operator=(Frame&&) = default;

    std::vector<StyledRow> contentRows; // contentH filas (sin chrome)
    ChromeData chrome;                // DTO puro del chrome (StatusBar + MessageBar)
    StyleRole statusAccent = StyleRole::StatusAccentDefault;
    FrameCursor cursor;
    Layout layout;
    GutterMetrics gutter;
    int gutterW = 0;

    // Validador de la regla arquitectónica (para tests/debug): ningún string
    // del Frame puede contener ESC.
    bool hasAnsi() const {
        auto hasEsc = [](const std::string& s) {
            return s.find('\x1b') != std::string::npos;
        };
        auto hasEscView = [](std::string_view s) {
            return s.find('\x1b') != std::string_view::npos;
        };
        for (const auto& r : contentRows) {
            if (hasEsc(r.arena)) return true;
            for (const auto& s : r.segs)
                if (hasEscView(s.text)) return true;
        }
        if (hasEsc(chrome.statusBar.name) || hasEsc(chrome.statusBar.path) ||
            hasEsc(chrome.statusBar.branch) ||
            hasEsc(chrome.statusBar.estado) ||
            hasEsc(chrome.statusBar.right) || hasEsc(chrome.message.text))
            return true;
        return false;
    }
};
