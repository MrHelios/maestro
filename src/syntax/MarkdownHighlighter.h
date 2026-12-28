#pragma once

#include <string_view>
#include <vector>

#include "syntax/SyntaxLanguage.h"
#include "syntax/SyntaxSpan.h"

/**
 * @brief Resaltador para archivos Markdown.
 *
 * Analiza una línea por vez. Solo necesita recordar entre líneas si quedó
 * abierto un bloque de código (con ``` o ~~~). El resto se resuelve dentro de
 * la misma línea: títulos, negrita, cursiva, código en línea, enlaces,
 * imágenes, citas, separadores y listas.
 *
 * Lo que está dentro de código en línea o de un bloque de código no activa
 * las demás reglas.
 */
class MarkdownHighlighter {
public:
    /**
     * @brief Resalta una línea reutilizando el buffer de salida.
     * @param line     Línea a resaltar (sin '\n').
     * @param state    Estado que viene de la línea anterior.
     * @param outNext  Estado que continúa en la siguiente línea.
     * @param out      Buffer reutilizable para los resultados; se vacía al inicio.
     */
    void highlight(std::string_view line, const SyntaxState& state, SyntaxState& outNext, std::vector<SyntaxSpan>& out) const;

    /**
     * @brief Igual que la versión anterior, pero crea y devuelve un vector nuevo.
     */
    std::vector<SyntaxSpan> highlight(std::string_view line, const SyntaxState& state, SyntaxState& outNext) const;
};
