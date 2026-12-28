#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "document/Document.h"
#include "document/Position.h"
#include "syntax/SyntaxLanguage.h"
#include "syntax/SyntaxSpan.h"

// Par de paréntesis o corchetes que coinciden.
// Cada extremo indica un único carácter del documento.
struct BracketPair {
    Position open;
    Position close;
};

// Compara dos pares para ver si tienen los mismos extremos.
inline bool operator==(const BracketPair& a, const BracketPair& b) {
    return a.open == b.open && a.close == b.close;
}

// Indica si dos pares son distintos.
inline bool operator!=(const BracketPair& a, const BracketPair& b) { 
    return !(a == b); 
}

// Datos de resaltado para emparejar paréntesis, pedidos cuando hacen falta.
struct BracketSpanSource {
    std::function<void(int)> ensure;                          // Asegura que la línea esté analizada.
    std::function<const std::vector<SyntaxSpan>&(int)> spans; // Devuelve los tramos de una línea.
};

// --- Versiones simples para compatibilidad y pruebas.

// Busca el par correspondiente usando el lenguaje indicado.
std::optional<BracketPair> findMatchingBracket(
    const Document& doc, Position pos, SyntaxLanguage lang = SyntaxLanguage::Cpp);

// Busca el par correspondiente según la extensión del archivo.
std::optional<BracketPair> findMatchingBracket(
    const Document& doc, Position pos, const std::string& filename);

// Busca el par correspondiente usando los tramos de resaltado ya calculados.
std::optional<BracketPair> findMatchingBracket(
    const Document& doc, Position pos, SyntaxLanguage lang,
    const std::vector<std::vector<SyntaxSpan>>& spansPerLine);

// --- Consultas acotadas a un rango de líneas para no analizar todo el documento.

// Busca el par dentro de un rango de líneas, pidiendo resaltado bajo demanda.
std::optional<BracketPair> findMatchingBracketBounded(
    const Document& doc, Position pos, SyntaxLanguage lang,
    BracketSpanSource& src, int firstLine, int lastLineExclusive);

// Busca el par ampliando el análisis a medida que hace falta.
std::optional<BracketPair> findMatchingBracketFrom(
    const Document& doc, Position pos, SyntaxLanguage lang,
    BracketSpanSource& src);

// Busca hacia atrás la apertura que corresponde a una posición.
std::optional<Position> findMatchingOpenBackward(
    const Document& doc, Position pos, SyntaxLanguage lang,
    BracketSpanSource& src, int firstLine);

// Busca hacia adelante el cierre que corresponde a una posición.
std::optional<Position> findMatchingCloseForward(
    const Document& doc, Position pos, SyntaxLanguage lang,
    BracketSpanSource& src, int lastLineExclusive);
