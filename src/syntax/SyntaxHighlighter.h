#pragma once

#include <string_view>
#include <vector>

#include "syntax/SyntaxLanguage.h"
#include "syntax/SyntaxSpan.h"
#include "syntax/CLikeHighlighter.h"
#include "syntax/MarkdownHighlighter.h"
#include "syntax/RustHighlighter.h"

/**
 * @brief Elige el resaltador adecuado según el lenguaje del documento.
 *
 * Si no hay un lenguaje configurado, no devuelve colores y termina enseguida.
 * Para C y C++ usa CLikeHighlighter, para Markdown usa MarkdownHighlighter y
 * para Rust usa RustHighlighter.
 *
 * Ofrece dos formas de uso: devolver los colores en un vector nuevo (cómodo
 * para casos aislados) o recibir un vector ya existente para reutilizarlo
 * (útil al dibujar el editor línea por línea).
 */
class SyntaxHighlighter {
public:
    /// Cambia el lenguaje usado para colorear la sintaxis.
    void setLanguage(SyntaxLanguage lang) {
        lang_ = lang;
    }

    /// Devuelve el lenguaje configurado actualmente.
    SyntaxLanguage language() const {
        return lang_;
    }

    /// Colorea una línea aislada, sin tener en cuenta las líneas anteriores.
    std::vector<SyntaxSpan> highlight(std::string_view line) const;

    /// Colorea una línea partiendo del estado anterior y devuelve el estado
    /// que continúa en la siguiente línea.
    std::vector<SyntaxSpan> highlight(std::string_view line,
                                      const SyntaxState& state,
                                      SyntaxState& outNext) const;

    /**
     * @brief Colorea una línea reutilizando `out` para no reservar memoria
     *        nueva en cada línea.
     *
     * Lo usan Renderer::syntaxStateAt y renderEditorContent al dibujar el
     * contenido del editor.
     */
    void highlight(std::string_view line,
                   const SyntaxState& state,
                   SyntaxState& outNext,
                   std::vector<SyntaxSpan>& out) const;

    /// Igual que la versión anterior, pero partiendo de un estado vacío.
    void highlight(std::string_view line, std::vector<SyntaxSpan>& out) const;

private:
    SyntaxLanguage lang_ = SyntaxLanguage::None;

    CLikeHighlighter cLike_;
    MarkdownHighlighter markdown_;
    RustHighlighter rust_;
};
