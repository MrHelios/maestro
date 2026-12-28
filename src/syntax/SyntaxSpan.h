#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "syntax/SyntaxToken.h"

/// Tramo de una línea que recibe un mismo color o estilo (por ejemplo, una
/// palabra clave o un comentario).
struct SyntaxSpan {
    size_t begin = 0; ///< Posición donde empieza el tramo.
    size_t end = 0;   ///< Posición donde termina (sin incluir).
    SyntaxToken token = SyntaxToken::Keyword; ///< Color o estilo que le corresponde.
};

/**
 * @brief Recuerda cómo quedó el resaltado al terminar una línea, para poder
 *        continuar en la siguiente sin volver a analizar el documento entero.
 *
 * Guarda lo que puede quedar "abierto" entre líneas: comentarios de bloque,
 * textos literales especiales (raw strings), bloques de código de Markdown,
 * etc.
 */
struct SyntaxState {
    // C/C++ y lenguajes de estilo C.
    bool inBlockComment = false;
    bool inRawString = false;
    char rawDelim[16] = {};
    uint8_t rawDelimLen = 0;

    // Markdown.
    bool inCodeBlock = false;
    char codeBlockDelimChar = 0;
    uint16_t codeBlockDelimLen = 0;

    // Rust.
    std::uint32_t rustBlockCommentDepth = 0;
    bool rustInRawString = false;
    std::uint32_t rustRawHashCount = 0;

    // Devuelve el delimitador del texto literal especial (raw string) que está
    // abierto, o una vista vacía si no hay ninguno.
    std::string_view rawDelimView() const {
        return std::string_view(rawDelim, rawDelimLen);
    }

    // Guarda el delimitador del texto literal especial. Si ocupa más de 16
    // bytes, lo recorta; además deja el buffer terminado en '\0' para poder
    // usarlo como texto normal.
    void setRawDelim(std::string_view v) {
        rawDelimLen = static_cast<uint8_t>(v.size() > 16 ? 16 : v.size());
        if (rawDelimLen) std::memcpy(rawDelim, v.data(), rawDelimLen);
        if (rawDelimLen < 16) rawDelim[rawDelimLen] = '\0';
    }

    // Indica que ya no hay ningún texto literal especial abierto: deja la
    // longitud en cero y el buffer terminado en '\0'.
    void clearRawDelim() {
        rawDelimLen = 0;
        rawDelim[0] = '\0';
    }

    // Vuelve todo a su estado inicial, como si se empezara a analizar el
    // documento desde el principio (por ejemplo, tras un reinicio o un cambio
    // de lenguaje).
    void resetAll() noexcept {
        inBlockComment = false;
        inRawString = false;
        clearRawDelim();

        inCodeBlock = false;
        codeBlockDelimChar = 0;
        codeBlockDelimLen = 0;

        rustBlockCommentDepth = 0;
        rustInRawString = false;
        rustRawHashCount = 0;
    }

    // Indica si dos estados representan la misma situación. Compara siempre
    // los indicadores y las longitudes; el contenido del delimitador solo se
    // compara cuando hay uno guardado, porque el resto del buffer puede tener
    // datos viejos.
    bool operator==(const SyntaxState& o) const {
        if (inBlockComment != o.inBlockComment ||
            inRawString != o.inRawString ||
            rawDelimLen != o.rawDelimLen) {
            return false;
        }

        if (inCodeBlock != o.inCodeBlock ||
            codeBlockDelimChar != o.codeBlockDelimChar ||
            codeBlockDelimLen != o.codeBlockDelimLen) {
            return false;
        }

        if (rustBlockCommentDepth != o.rustBlockCommentDepth ||
            rustInRawString != o.rustInRawString ||
            rustRawHashCount != o.rustRawHashCount) {
            return false;
        }

        // Comparar el contenido del delimitador solo si hay uno guardado.
        if (rawDelimLen > 0) {
            if (std::memcmp(rawDelim, o.rawDelim, rawDelimLen) != 0) {
                return false;
            }
        }

        return true;
    }

    // Lo contrario de la comparación anterior: indica si los estados son
    // distintos.
    bool operator!=(const SyntaxState& o) const {
        return !(*this == o);
    }
};
