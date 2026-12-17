#pragma once

#include <algorithm>
#include <optional>

#include "base/utf8.h"
#include "document/Document.h"
#include "document/Position.h"
#include "layout/Gutter.h"
#include "layout/Layout.h"
#include "layout/Viewport.h"
#include "platform/CellPos.h"

// Mapeo inverso pantalla -> buffer para MousePress (funcion pura).
//
// Convierte una celda 0-based (dominio neutro CellPos) a una Position del
// documento, usando la MISMA geometria que el Renderer para buffer ->
// pantalla (Layout::content + gutter + viewport.top/left).
// No depende de Editor/Renderer: testeable sin construir el engine.
//
// Reglas:
//   - Click dentro de layout.content => mapea a Position del documento.
//   - Click fuera de layout.content (filas `~` y chrome anclado:
//     StatusBar / MessageBar) => nullopt. El chrome se maneja por separado
//     en Editor::handleMousePress() para armar el gesto sin mover el
//     cursor: el cursor nunca debe activarse por un click en el chrome.
//   - Fila `~` (docLine >= lineCount) => nullopt.
//   - Click en gutter (relCol < gutterW) => inicio de la fila (col 0).
//   - Click en texto o mas alla de EOL => utf8::byteForColumn + alignStart
//     (mas alla de EOL clampa naturalmente a EOL).
//
// El ancho del gutter es layout/Gutter.h (unica fuente de verdad).

inline std::optional<Position> screenToCursor(CellPos cell,
                                              const Layout& layout,
                                              const Viewport& viewport,
                                              const Document& doc,
                                              int markerCols = kGutterGitMarkerCols) {
    const int relRow = cell.row - layout.content.row;
    const int relCol = cell.col - layout.content.col;

    // Clicks fuera del area de contenido (filas `~` y chrome inferior) no
    // resuelven a una posicion de documento valida: se devuelve nullopt. El
    // chrome anclado (StatusBar / MessageBar) se maneja por separado en
    // Editor::handleMousePress() para armar el gesto sin mover el cursor.
    if (relRow < 0 || relRow >= layout.content.height) return std::nullopt;
    if (relCol < 0) return std::nullopt;

    const int count = doc.lineCount();
    if (count <= 0) return std::nullopt;
    const int docLine = viewport.top + relRow;
    if (docLine < 0 || docLine >= count) return std::nullopt;

    const int gutterW = gutterWidth(count, viewport.width, markerCols);
    if (relCol < gutterW) return Position{docLine, 0};

    const int visTarget = viewport.left + (relCol - gutterW);
    const std::string& line = doc.lineAt(docLine);
    const int target = visTarget < 0 ? 0 : visTarget;
    int byteCol = utf8::byteForColumn(line, target);
    byteCol = utf8::alignStart(line, byteCol);
    if (byteCol < 0) byteCol = 0;
    if (byteCol > static_cast<int>(line.size())) byteCol = static_cast<int>(line.size());
    return Position{docLine, byteCol};
}
