#pragma once

#include <string>
#include <algorithm>
#include <cctype>
#include <array>

/// Lenguajes que el editor sabe colorear actualmente.
enum class SyntaxLanguage {
    None,
    C,
    Cpp,
    Markdown,
    Rust
};

/// Devuelve la lista de todos los lenguajes de resaltado soportados.
constexpr auto getSyntaxLanguages() {
    return std::array{
        SyntaxLanguage::None,
        SyntaxLanguage::C,
        SyntaxLanguage::Cpp,
        SyntaxLanguage::Markdown,
        SyntaxLanguage::Rust
    };
}

/**
 * @brief Deduce el lenguaje a partir de la extensión del archivo.
 *
 * Limitación conocida: todos los archivos ".h" se tratan como C++ (nunca
 * como C). Un encabezado de C puro puede recibir colores de C++ (por ejemplo,
 * palabras como "class" o "template" se colorean aunque no sean propias de C).
 * Es una simplificación práctica del editor; más adelante podría distinguirse
 * mejor según el contenido del archivo o la configuración del proyecto.
 */
inline SyntaxLanguage languageFromFilename(const std::string& filename) {
    if (filename.empty())
        return SyntaxLanguage::None;

    auto dot = filename.find_last_of('.');
    if (dot == std::string::npos)
        return SyntaxLanguage::None;

    std::string ext = filename.substr(dot);
    for (auto& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }

    if (ext == ".c")
        return SyntaxLanguage::C;

    if (ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c++" ||
        ext == ".hpp" || ext == ".hh" || ext == ".hxx" || ext == ".h++" ||
        ext == ".h" || ext == ".ipp") {
        return SyntaxLanguage::Cpp;
    }

    if (ext == ".md" || ext == ".markdown")
        return SyntaxLanguage::Markdown;

    if (ext == ".rs")
        return SyntaxLanguage::Rust;

    return SyntaxLanguage::None;
}
