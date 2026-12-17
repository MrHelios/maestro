#pragma once

#include <algorithm>

// Gutter de numeros de linea (estilo vim): campo numerico centrado +
// separador antes del contenido.
//
// Unica fuente de verdad para Renderer, Editor y ScreenToCursor.
// `viewportWidth` es obligatorio: `total` es siempre el ancho realmente
// usado en pantalla/hit-test, nunca la formula intermedia.
//
// Politica:
//   - campo numerico: max(5, digitos del numero mas largo). El minimo 5
//     reserva espacio para archivos de hasta 10000 lineas;
//   - separador: 2 columnas (el doble del separador historico de 1);
//   - marcador Git: 1 columna permanente por defecto (0 solo si el caller lo
//     pide explícitamente o no queda espacio tras el campo numérico);
//   - `total` = marcador + campo + separador, clampleado a [0, viewportWidth].
//
// En viewports mas angostos que el total deseado se prioriza el campo
// numerico, luego el marcador y finalmente el separador. Ej.: ancho 6 ->
// campo 5 + marcador 1 + gap 0; ancho 4 -> campo 4; ancho 0 -> 0.
inline constexpr int kGutterMinNumberCols = 5;
inline constexpr int kGutterGap = 2;
// El editor reserva siempre una columna para las marcas Git, incluso cuando
// no hay cambios que mostrar, para que el contenido no cambie de posición.
inline constexpr int kGutterGitMarkerCols = 1;

struct GutterMetrics {
    int markerField = 0; // columnas reservadas a las marcas Git (0 o 1)
    int numberField = 0; // columnas del campo donde se centra el numero
    int gap = 0;         // espacios entre el campo y el contenido
    int total = 0;       // markerField + numberField + gap (<= viewportWidth)
};

inline GutterMetrics gutterMetrics(int totalLines, int viewportWidth,
                                   int markerCols = kGutterGitMarkerCols) {
    int digits = 1;
    for (int n = totalLines; n >= 10; n /= 10) ++digits;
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
inline int gutterWidth(int totalLines, int viewportWidth,
                       int markerCols = kGutterGitMarkerCols) {
    return gutterMetrics(totalLines, viewportWidth, markerCols).total;
}
