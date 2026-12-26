#pragma once

// Es un struct de datos puro, sin logica.
// line representa la fila y col la columna.
struct Position {
    int line = 0;
    int col = 0;
};

inline bool operator==(const Position& a, const Position& b) {
    return a.line == b.line && a.col == b.col;
}

inline bool operator!=(const Position& a, const Position& b) {
    return !(a == b);
}

// Sirve para comparar dos posiciones.
// Primero se verifica si la linea a es menor que la linea b
// Segundo si ambas posiciones comparten misma fila, se comparan columnas
inline bool operator<(const Position& a, const Position& b) {
    return a.line < b.line || (a.line == b.line && a.col < b.col);
}