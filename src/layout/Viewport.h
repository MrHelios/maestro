#pragma once

#include "document/Cursor.h"
#include "document/Document.h"

// Porción visible del documento y desplazamiento actual.
// Mantiene el cursor dentro de la vista.
class Viewport {
public:
    int top = 0;          // primera línea lógica visible (wrap) / fila visual (no-wrap)
    int topOffset = 0;    // desplazamiento visual dentro de la línea `top` (wrap): 0..filas_de_línea-1
    int left = 0;         // primera columna visible
    int height = 24;      // filas visibles
    int width = 80;       // columnas visibles

    // Ajusta la vista en vertical para que el cursor quede visible.
    void scrollToCursor(const Cursor& cursor) {
        if (cursor.line < top) {
            top = cursor.line;
        } else if (cursor.line >= top + height) {
            top = cursor.line - height + 1;
        }
        if (top < 0) top = 0;
        if (left < 0) left = 0;
    }

    // Ajusta la vista en vertical y horizontal para que el cursor quede visible.
    void scrollToCursor(const Cursor& cursor, int absoluteCol, int textWidth) {
        if (cursor.line < top) {
            top = cursor.line;
        } else if (cursor.line >= top + height) {
            top = cursor.line - height + 1;
        }
        if (top < 0) top = 0;
        if (textWidth <= 0) {
            left = 0;
            return;
        }

        if (absoluteCol < left) {
            left = absoluteCol;
        } else if (absoluteCol >= left + textWidth) {
            left = absoluteCol - textWidth + 1;
        }
        if (left < 0) left = 0;
    }

    // Ajusta la vista usando la columna visual del cursor.
    void scrollToCursor(const Cursor& cursor, const Document& doc, int textWidth) {
        int absoluteCol = cursor.visualColumn(doc);
        scrollToCursor(cursor, absoluteCol, textWidth);
    }
};
