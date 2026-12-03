#pragma once
// VisibleRowLayout:
// tabla byte<->columna de una sola fila visible,
// construida en un solo barrido hasta `visEndCol` y reutilizada entre filas renderizadas
//
// Reemplaza los recorridos O(n) de utf8::columnOf / utf8::range por renderizar cada fila:
// build() escanea una sola vez hasta el final de la ventana visible y deja listas sorted
// (cellByte/cellCol con centinela) para:
//   - clampedColumnOfByte(b): utf8::columnOf(line, b) recortado al rango registrado.
//     Exacto dentro de [cellByte.front(), cellByte.back()]; para bytes anteriores
//     devuelve el extremo registrado mas cercano (>= la real, sin cruzar visStart).
//   - byteRange(from, to) == utf8::range(line, from, to) como {begin, end}
//   - beyondWindow(b)   prefiltro: corto por columna => byte >= centinela
//
// Modelo (ver src/base/utf8.h):
// una celda es lead + continuaciones validas o un byte invalido como celda propia
// cada celda ocupa >= 1 columna (tab = tabstop).

#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>
#include <cstring>

#include "base/utf8.h"

struct VisibleRowLayout {
    // Inicios de celda (bytes) y sus columnas, para celdas con
    // col < visEndCol + un centinela final (primer byte/columna no incluido).
    std::vector<int> cellByte;
    std::vector<int> cellCol;
    // true si build() corto por columna (visEndCol) antes de terminar la linea.
    bool stoppedAtWindow = false;



    void build(std::string_view line, int visStartCol, int visEndCol) {
        build(line, visStartCol, visEndCol, 0, 0);
    }

    // Igual que build(), pero arranca el escaneo en (startByte, startCol).
    // El caller debe garantizar que startByte es el inicio de una celda y que
    // startCol == utf8::columnOf(line, startByte). Con soft-wrap,
    // VisualRow::byteBegin/columnBegin cumplen exactamente eso: permite saltar
    // todo el prefijo anterior a la fila visual en vez de recorrerlo desde 0.
    // Si startByte == 0 y startCol == 0, el comportamiento es identico al
    // build() sin hint.
    void build(std::string_view line, int visStartCol, int visEndCol,
               int startByte, int startCol) {
        const int n = static_cast<int>(line.size());
        cellByte.clear();
        cellCol.clear();
        cellByte.reserve(static_cast<size_t>(std::max(visEndCol - visStartCol, 0)) + 2);
        cellCol.reserve(cellByte.capacity());

        int i = std::clamp(startByte, 0, n);
        int col = std::max(0, startCol);

        // 1) Prefijo: se recorre sin registrar celdas, con el fast-path ASCII de 8 bytes.
        //    Solo se conserva la ÚLTIMA celda con col < visStart (puede ser una
        //    celda ancha que cruza visStart), para que cualquier byte anterior
        //    quede clasificado como "antes de la ventana" sin guardar todo el prefijo.
        //    Con un hint valido de soft-wrap este bucle normalmente no itera:
        //    startCol ya es visStartCol.
        int lastB = 0, lastC = 0;
        bool hasLast = false;
        while (i < n && col < visStartCol) {
            if (i + 8 <= n && col + 8 < visStartCol) {   // '<' estricto: deja >=1 celda individual
                uint64_t v;
                std::memcpy(&v, line.data() + i, 8);
                if ((v & 0x8080808080808080ULL) == 0) {
                    const uint64_t x = v ^ 0x0909090909090909ULL;
                    const bool hasTab =
                        ((x - 0x0101010101010101ULL) & ~x & 0x8080808080808080ULL) != 0;
                    if (!hasTab) { col += 8; i += 8; continue; }
                }
            }
            lastB = i; lastC = col; hasLast = true;
            step(line, i, col, n);
        }
        if (hasLast) { cellByte.push_back(lastB); cellCol.push_back(lastC); }

        // 2) Ventana: se registra cada celda hasta visEnd.
        while (i < n && col < visEndCol) {
            cellByte.push_back(i);
            cellCol.push_back(col);
            step(line, i, col, n);
        }
        cellByte.push_back(i);   // centinela
        cellCol.push_back(col);
        stoppedAtWindow = i < n;
    }

    // Columna de b recortada al rango registrado por build():
    //   clampedColumnOfByte(b) == clamp(utf8::columnOf(line, b),
    //                                   cellCol.front(), cellCol.back())
    // Es exacta para b en [cellByte.front(), cellByte.back()]. Fuera de ese rango
    // devuelve el extremo registrado mas cercano:
    //   - prefijo omitido (b < cellByte.front()): columna del primer extremo
    //     registrado, >= la real y <= visStart. Sin hint suele ser la ultima
    //     celda anterior a la ventana; con hint puede ser el inicio de la fila.
    //   - cola no escaneada (b > cellByte.back()): columna del centinela, <= la
    //     real, pero siempre >= visEnd cuando build() corto por ventana.
    // Alcanza porque el llamador recorta los spans a [visStart, visEnd); no debe
    // usarse este valor como columna absoluta exacta fuera de la region registrada.
    int clampedColumnOfByte(int b) const {
        auto it = std::lower_bound(cellByte.begin(), cellByte.end(), b);
        if (it == cellByte.end()) return cellCol.back();
        return cellCol[static_cast<size_t>(it - cellByte.begin())];
    }

    // == utf8::range(line, fromCol, toCol), como {byteBegin, byteEnd}.
    std::pair<int, int> byteRange(int fromCol, int toCol) const {
        if (toCol <= fromCol) return {0, 0};
        auto s = std::lower_bound(cellCol.begin(), cellCol.end(), fromCol);
        if (s == cellCol.end()) return {0, 0};
        auto e = std::lower_bound(s, cellCol.end(), toCol);
        const int b = cellByte[static_cast<size_t>(s - cellCol.begin())];
        const int en = (e == cellCol.end())
                           ? cellByte.back()
                           : cellByte[static_cast<size_t>(e - cellCol.begin())];
        return {b, std::max(b, en)};
    }

    // Prefiltro exacto:
    // si cortamos por columna, todo byte >= centinela
    // tiene columna >= visEnd y el span seria descartado de todos modos.
    bool beyondWindow(int b) const {
        return stoppedAtWindow && b >= cellByte.back();
    }

    private:
    static void step(std::string_view line, int& i, int& col, int n) {
        const unsigned char c = static_cast<unsigned char>(line[i]);
        if (c < 0x80) {
            col = (c == '\t') ? ((col / utf8::TAB_WIDTH) + 1) * utf8::TAB_WIDTH : col + 1;
            ++i;
        } else {
            col += utf8::cellWidth(line, i, n);
            i   += utf8::cellLen(line, i, n);
        }
    }
};
