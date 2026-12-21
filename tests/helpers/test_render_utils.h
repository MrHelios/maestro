#pragma once

#include <string>
#include <vector>

namespace testutil {

// La función elimina las secuencias de escape ANSI y conserva únicamente los caracteres normales del texto
// Ejemplo: "\x1b[31mHola\x1b[0m" en "Hola"
inline std::string stripAnsi(const std::string& s) {
    std::string out;
    bool inEsc = false;
    size_t i = 0;

    while (i < s.size()) {
        // Detectamos el inicio de una secuencia de escape ANSI (ESC).
        if (s[i] == '\x1b') {
            inEsc = true;
            // Si el siguiente carácter es '[', comienza una secuencia CSI.
            // Avanzamos sobre '[' para continuar leyendo sus parámetros.
            if (i + 1 < s.size() && s[i + 1] == '[')
                i++;
        // Mientras estamos dentro de una secuencia de escape,
        // buscamos su carácter final (entre 0x40 y 0x7E).
        } else if (inEsc) {
            unsigned char c = static_cast<unsigned char>(s[i]);

            // Encontramos el carácter final: la secuencia ANSI terminó.
            if (c >= 0x40 && c <= 0x7E)
                inEsc = false;
        // Si no estamos dentro de una secuencia de escape, conservamos el carácter en el resultado.
        } else {
            out += s[i];
        }
        i++;
    }
    return out;
}

// removemos las secuencias de escape
// y despues en un vector guardamos todas las filas
// que hay almacenado en el frame
// con el separador de '\n'
inline std::vector<std::string> visibleRows(const std::string& frame) {
    std::string plain = stripAnsi(frame);
    std::vector<std::string> out;
    std::string cur;
    for (char c : plain) {
        if (c == '\n') {
            out.push_back(cur);
            cur.clear();
        } else if (c != '\r') {
            cur += c;
        }
    }
    if (!cur.empty() || plain.empty() || plain.back() != '\n')
        out.push_back(cur);
    return out;
}

// Valida estructura basica UTF-8 para tests: 
// detecta truncamientos y bytes de continuacion invalidos. 
// No pretende validar todos los casos Unicode (overlong/surrogates/>U+10FFFF)
inline bool validUtf8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        int need;
        if ((c & 0x80) == 0) need = 0;
        else if ((c & 0xE0) == 0xC0) need = 1;
        else if ((c & 0xF0) == 0xE0) need = 2;
        else if ((c & 0xF8) == 0xF0) need = 3;
        else return false;

        if (i + static_cast<size_t>(need) >= s.size()) 
            return false;

        for (int k = 1; k <= need; ++k)
            if ((static_cast<unsigned char>(s[i + static_cast<size_t>(k)]) & 0xC0) != 0x80)
                return false;
        i += static_cast<size_t>(need) + 1;
    }
    return true;
}

}
