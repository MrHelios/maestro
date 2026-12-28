#pragma once

#include <string_view>
#include <string>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cassert>

#include "base/utf8.h"

// Mapea posiciones de una línea a columnas visuales.
// Ofrece una tabla completa y otra con puntos de control para
// equilibrar memoria y velocidad.

namespace rowlayout {

// Estrategia 1: tabla completa.
// Mapeo completo de la línea para responder consultas rápido.
class RowLayoutFull {
public:
    // Construye la tabla de la línea.
    explicit RowLayoutFull(std::string_view line) : line_(line) {
        int n = static_cast<int>(line.size());
        // Guarda la columna de cada byte de la línea.
        byteToCol_.resize(n + 1);
        // Primero se cuentan las columnas para reservar el mapeo inverso.
        int col = 0;
        int i = 0;
        // Reserva inicial para las celdas de la línea.
        std::vector<std::pair<int,int>> cells; // (bytePos, col)
        cells.reserve(n);
        while (i < n) {
            cells.emplace_back(i, col);
            int w = utf8::cellWidth(line_, i, n);
            if (line_[i] == '\t') 
                w = ((col / utf8::TAB_WIDTH) + 1) * utf8::TAB_WIDTH - col;
            int len = utf8::cellLen(line_, i, n);
            // Asigna la misma columna a todos los bytes de una celda.
            for (int b = i; b < i + len && b <= n; ++b) {
                byteToCol_[b] = col;
            }
            col += w;
            i += len;
        }
        byteToCol_[n] = col;
        totalCols_ = col;
        // Columna a byte: tamaño total de columnas más uno.
        colToByte_.assign(totalCols_ + 1, n);
        // Completa el mapeo de columnas a bytes.
        col = 0; i = 0;
        // Recorre las celdas para llenar el mapeo inverso.
        for (auto &c : cells) {
            int b = c.first;
            int ccol = c.second;
            int w = utf8::cellWidth(line_, b, n);
            if (line_[b] == '\t') 
                w = ((ccol / utf8::TAB_WIDTH) + 1) * utf8::TAB_WIDTH - ccol;
            for (int cc = ccol; cc < ccol + w && cc <= totalCols_; ++cc) {
                colToByte_[cc] = b;
            }
        }
        // La columna final apunta al final de la línea.
        if (totalCols_ >= 0 && totalCols_ < (int)colToByte_.size())
            colToByte_[totalCols_] = n;
        // Todas las columnas quedan cubiertas por su celda.
    }

    // Devuelve la columna visual de la celda que contiene un byte.
    int columnAt(int byte) const {
        // Si el byte cae dentro de una celda, devuelve la columna de su inicio.
        if (byte <= 0) 
            return 0;

        int n = static_cast<int>(line_.size());
        if (byte >= n) 
            return totalCols_;

        return byteToCol_[byte];
    }

    // Devuelve el texto comprendido entre dos columnas visuales.
    std::string_view range(int fromCol, int toCol) const {
        if (toCol <= fromCol) 
            return {};

        if (fromCol >= totalCols_) 
            return {};

        if (fromCol < 0) fromCol = 0;
        if (toCol > totalCols_) toCol = totalCols_;
        int startByte = colToByte_[fromCol];
        int endByte = colToByte_[toCol];
        // Ajusta el final para incluir solo el texto visible del rango.
        if (startByte < 0) startByte = 0;
        if (endByte < startByte) endByte = startByte;
        if (endByte > (int)line_.size()) endByte = line_.size();
        return line_.substr(startByte, endByte - startByte);
    }

    // Devuelve el texto del rango con los tabuladores expandidos.
    std::string expandVisible(int fromCol, int toCol) const {
        auto v = range(fromCol, toCol);
        // El rango ya está recortado; solo hay que convertir los tabuladores.
        return utf8::expandTabs(v);
    }

    // Cantidad de columnas visuales de la línea.
    int totalCols() const { 
        return totalCols_;
    }

    // Cantidad de bytes de la línea.
    int totalBytes() const { 
        return static_cast<int>(line_.size());
    }

    // Memoria aproximada ocupada por el mapeo.
    size_t memoryBytes() const {
        return line_.size() + byteToCol_.size()*sizeof(int) + colToByte_.size()*sizeof(int);
    }

private:
    std::string_view line_;      // Texto de la línea.
    std::vector<int> byteToCol_; // Columna de cada byte.
    std::vector<int> colToByte_; // Byte inicial de cada columna.
    int totalCols_ = 0;          // Total de columnas visuales.
};

// Estrategia 2: checkpoints incrementales.
// Mapeo por puntos de control que calcula solo lo necesario en cada consulta.
class RowLayoutCheckpoint {
public:
    static constexpr int kIntervalBytes = 1024; // separación entre checkpoints
    // Construye los puntos de control de la línea.
    explicit RowLayoutCheckpoint(std::string_view line, int intervalBytes = kIntervalBytes)
        : line_(line), intervalBytes_(intervalBytes) {
        int n = static_cast<int>(line.size());
        int col = 0;
        int i = 0;
        // Punto de control inicial.
        chkByte_.push_back(0);
        chkCol_.push_back(0);
        int nextChk = intervalBytes_;
        while (i < n) {
            if (i >= nextChk) {
                chkByte_.push_back(i);
                chkCol_.push_back(col);
                nextChk += intervalBytes_;
            }
            int w = utf8::cellWidth(line_, i, n);
            if (line_[i] == '\t') w = ((col / utf8::TAB_WIDTH) + 1) * utf8::TAB_WIDTH - col;
            int len = utf8::cellLen(line_, i, n);
            col += w;
            i += len;
        }
        totalCols_ = col;
        // El final se resuelve al consultar; no hace falta otro checkpoint.
    }

    // Devuelve la columna visual correspondiente a un byte.
    int columnAt(int byte) const {
        if (byte <= 0) return 0;

        int n = static_cast<int>(line_.size());
        if (byte >= n) return totalCols_;

        // Busca el checkpoint anterior al byte.
        int idx = int(std::upper_bound(chkByte_.begin(), chkByte_.end(), byte) - chkByte_.begin()) - 1;
        if (idx < 0) idx = 0;
        int col = chkCol_[idx];
        int i = chkByte_[idx];
        // Recorre desde el checkpoint hasta el byte pedido.
        while (i < byte) {
            int w = utf8::cellWidth(line_, i, n);
            if (line_[i] == '\t') w = ((col / utf8::TAB_WIDTH) + 1) * utf8::TAB_WIDTH - col;
            int len = utf8::cellLen(line_, i, n);
            // Si el byte cae dentro de una celda, devuelve su columna de inicio.
            if (i + len > byte) break;
            col += w;
            i += len;
        }
        return col;
    }

    // Devuelve el texto comprendido entre dos columnas visuales.
    std::string_view range(int fromCol, int toCol) const {
        if (toCol <= fromCol) return {};

        if (fromCol >= totalCols_) return {};

        if (fromCol < 0) fromCol = 0;
        if (toCol > totalCols_) toCol = totalCols_;
        int n = static_cast<int>(line_.size());
        // Busca el checkpoint anterior a la columna inicial.
        int idx = int(std::upper_bound(chkCol_.begin(), chkCol_.end(), fromCol) - chkCol_.begin()) - 1;
        if (idx < 0) idx = 0;
        int col = chkCol_[idx];
        int i = chkByte_[idx];
        // Avanza hasta la columna inicial.
        while (col < fromCol && i < n) {
            int w = utf8::cellWidth(line_, i, n);
            if (line_[i] == '\t') 
                w = ((col / utf8::TAB_WIDTH) + 1) * utf8::TAB_WIDTH - col;
            int len = utf8::cellLen(line_, i, n);
            if (col + w > fromCol) 
                break; // la columna cae dentro de esta celda
            col += w;
            i += len;
        }

        int startByte = i;
        // Avanza hasta la columna final.
        while (col < toCol && i < n) {
            int w = utf8::cellWidth(line_, i, n);
            if (line_[i] == '\t') 
                w = ((col / utf8::TAB_WIDTH) + 1) * utf8::TAB_WIDTH - col;
            int len = utf8::cellLen(line_, i, n);
            if (col + w > toCol) 
                break;
            col += w;
            i += len;
        }
        int endByte = i;
        if (endByte < startByte) endByte = startByte;
        return line_.substr(startByte, endByte - startByte);
    }

    // Devuelve el texto del rango con los tabuladores expandidos.
    std::string expandVisible(int fromCol, int toCol) const {
        return utf8::expandTabs(range(fromCol, toCol));
    }

    // Cantidad de columnas visuales de la línea.
    int totalCols() const { 
        return totalCols_;
    }

    // Memoria aproximada ocupada por el mapeo.
    size_t memoryBytes() const {
        return line_.size() + chkByte_.size()*sizeof(int)*2 + sizeof(*this);
    }

    // Cantidad de checkpoints guardados.
    int checkpointCount() const { 
        return static_cast<int>(chkByte_.size());
    }

private:
    std::string_view line_;    // Texto de la línea.
    int intervalBytes_;        // Separación entre checkpoints.
    std::vector<int> chkByte_; // Byte de cada checkpoint.
    std::vector<int> chkCol_;  // Columna de cada checkpoint.
    int totalCols_ = 0;        // Total de columnas visuales.
};

} // namespace rowlayout
