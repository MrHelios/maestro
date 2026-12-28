#pragma once

#include <algorithm>

// Gutter de números de línea: reserva espacio para números, marcas Git y separador.
// En espacios angostos prioriza los números, luego las marcas y finalmente el separador.

inline constexpr int kGutterMinNumberCols = 5; // columnas mínimas para números
inline constexpr int kGutterGap = 2;           // espacios entre números y contenido
// El editor reserva una columna para las marcas Git aunque no haya cambios.
inline constexpr int kGutterGitMarkerCols = 1;

// Medidas del gutter usadas para dibujar y detectar clics.
struct GutterMetrics {
    int markerField = 0; // columnas reservadas a las marcas Git (0 o 1)
    int numberField = 0; // columnas del campo donde se centra el numero
    int gap = 0;         // espacios entre el campo y el contenido
    int total = 0;       // markerField + numberField + gap (<= viewportWidth)
};

// Calcula las medidas del gutter para las líneas y el ancho disponibles.
inline GutterMetrics gutterMetrics(int totalLines, int viewportWidth, int markerCols = kGutterGitMarkerCols) {
    int digits = 1;
    for (int n = totalLines; n >= 10; n /= 10) 
        ++digits;
    const int desiredField = std::max(kGutterMinNumberCols, digits);
    const int avail = std::max(0, viewportWidth);

    GutterMetrics m;
    m.numberField = std::min(desiredField, avail);
    m.markerField = std::min(std::max(0, markerCols), avail - m.numberField);
    m.gap = std::min(kGutterGap, avail - m.numberField - m.markerField);
    m.total = m.markerField + m.numberField + m.gap;
    return m;
}

// Ancho visible total del gutter (marcador + campo numerico + separador).
inline int gutterWidth(int totalLines, int viewportWidth, int markerCols = kGutterGitMarkerCols) {
    return gutterMetrics(totalLines, viewportWidth, markerCols).total;
}
