#pragma once
#include <algorithm>

// Divide la pantalla entre el área de contenido y el chrome inferior
// (barra de estado y barra de mensajes). 
// El renderer usa esta división para dibujar y ubicar cada parte.

// Rectángulo de pantalla con posición y tamaño.
struct Rect {
    int row = 0;    // fila inicial (0-indexada)
    int col = 0;    // columna inicial (0-indexada)
    int width = 0;  // columnas
    int height = 0; // filas
};

// Regiones de contenido y chrome de la pantalla.
struct Layout {
    Rect content;  // area de contenido de la pantalla activa
    Rect chrome;   // chrome inferior: StatusBar (fila superior) + MessageBar (fila inferior)
};

// Filas reservadas para el chrome: barra de estado y barra de mensajes.
// Si falta espacio, primero se recorta la barra de mensajes.
inline constexpr int kChromeRows = 2;

// Calcula las regiones para un tamaño de terminal dado.
inline Layout computeLayout(int rows, int cols) {
    Layout layout;
    
    // 1. El contenido siempre tiene al menos 1 fila.
    // Si la terminal es más grande que el chrome, le restamos su espacio.
    const int contentRows = (rows > kChromeRows) ? (rows - kChromeRows) : 1;
    
    // 2. El chrome ocupa el espacio restante sin superar las filas reservadas.
    const int chromeRows = std::max(0, std::min(kChromeRows, rows - contentRows));
    
    layout.content = Rect{0, 0, cols, contentRows};
    layout.chrome  = Rect{contentRows, 0, cols, chromeRows};
    
    return layout;
}

// Indica si dos layouts tienen la misma geometría.
// Útil para evitar redibujar cuando solo cambia el tamaño del chrome.
inline bool sameLayout(const Layout& a, const Layout& b) {
    return a.content.row    == b.content.row &&
           a.content.col    == b.content.col &&
           a.content.width  == b.content.width &&
           a.content.height == b.content.height &&
           a.chrome.row     == b.chrome.row &&
           a.chrome.col     == b.chrome.col &&
           a.chrome.width   == b.chrome.width &&
           a.chrome.height  == b.chrome.height;
}
