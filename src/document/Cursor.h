#pragma once

#include <cassert>
#include <string_view>

#include "document/Document.h"
#include "base/utf8.h"

class Cursor {
public:
    // @TODO: no deberia ser Position ??
    int line = 0;
    int col = 0;

    void moveLeft(const Document& doc);
    void moveRight(const Document& doc);
    void moveUp(const Document& doc);
    void moveDown(const Document& doc);

    void moveHome();
    void moveEnd(const Document& doc);

    void moveToNextWord(const Document& doc);
    void moveToPreviousWord(const Document& doc);

    void clampToLine(const Document& doc);

    int visualColumn(std::string_view line) const {
        int byteCol = utf8::alignStart(line, col);
        return columnOfCached(line, byteCol, columnCache_);
    }

    int visualColumn(const Document& doc) const {
        if (line < 0 || line >= doc.lineCount()) 
            return 0;
        return visualColumn(doc.lineAt(line));
    }

    void invalidateColumnCache() const { 
        columnCache_.invalidate();
    }

private:
    struct ColumnCache {
        const char* data = nullptr;
        int size = -1;
        int byteCol = -1;
        int col = -1;

        void invalidate() { 
            data = nullptr; 
            byteCol = -1; 
            col = -1; 
            size = -1; 
        }
    };
    
    int preferredCol_ = 0;
    mutable ColumnCache columnCache_;

    void applyPreferredCol(const Document& doc);
    
    // Devuelve la columna visual correspondiente a byteCol,
    // reutilzando el último resultado almacenado en cache cuando es posible.
    static inline int columnOfCached(std::string_view line, int byteCol, ColumnCache& cache) {
        int n = static_cast<int>(line.size());
        int limit = byteCol < n ? byteCol : n;
    
        // La posición debe coincidir con el inicio de una celda UTF-8,
        // o ser el final de la línea.
        assert(limit == 0 || limit == n || utf8::isCellStart(line, limit));
    
        // Una posición inicial siempre corresponde a la columna cero.
        if (limit <= 0) { 
            cache.data = line.data();
            cache.size = n;
            cache.byteCol = 0;
            cache.col = 0;
            return 0;
        }
    
        // La cache solo puede reutilizarse si pertenece a la misma línea
        // y su posición almacenada sigue dentro de los límites actuales.
        if (cache.data == line.data() && cache.size == n && cache.byteCol >= 0 && cache.byteCol <= n) {
            // La posición solicitada ya está calculada.
            if (limit == cache.byteCol) 
                return cache.col;
    
            // Si avanzamos, recorremos únicamente las celdas nuevas
            // desde la última posición calculada.
            if (limit > cache.byteCol) {
                int distance = limit - cache.byteCol;
    
                // Evitamos recorrer más bytes que los que recorrería
                // un cálculo completo desde el comienzo de la línea.
                if (distance < limit) {
                    int col = cache.col;
                    int i = cache.byteCol;
                    while (i < limit) {
                        // Los tabuladores avanzan hasta la siguiente
                        // posición múltiplo de TAB_WIDTH.
                        if (line[i] == '\t') col = ((col / utf8::TAB_WIDTH) + 1) * utf8::TAB_WIDTH;
                        else col += utf8::cellWidth(line, i, n);
    
                        // Avanzamos a la siguiente celda UTF-8.
                        i += utf8::cellLen(line, i, n);
                    }
                    cache.byteCol = limit; cache.col = col;
                    return col;
                }
            }
    
            // Si retrocedemos, intentamos calcular la columna restando
            // el ancho de las celdas recorridas en sentido inverso.
            if (limit < cache.byteCol && cache.byteCol - limit < limit) {
                int col = cache.col;
                int i = cache.byteCol;
                while (i > limit) {
                    // Buscamos el inicio de la celda UTF-8 anterior.
                    int prev = utf8::cellStartBefore(line, i);
    
                    // No podemos deshacer un TAB restando su ancho:
                    // su ancho depende de la columna desde la que se avanza.
                    // En ese caso recalculamos directamente hasta limit.
                    if (line[prev] == '\t') {
                        col = utf8::columnOf(line, limit);
                        i = limit;
                        break;
                    }
    
                    col -= utf8::cellWidth(line, prev, n);
                    i = prev;
                }
                cache.byteCol = limit; cache.col = col;
                return col;
            }
        }
    
        // Si la cache no sirve, o el recorrido incremental no resulta
        // conveniente, calculamos desde el comienzo de la línea y
        // actualizamos la cache con el nuevo resultado.
        int col = utf8::columnOf(line, limit);
        cache.data = line.data(); cache.size = n; cache.byteCol = limit; cache.col = col;
        return col;
    }
};
