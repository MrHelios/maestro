#pragma once

#include <string>
#include <vector>

// Vocabulario neutro para combinaciones físicas de teclado usadas por la
// configuración de hotkeys. No conoce TTY, SDL ni el Editor: los backends
// traducen su entrada física a este tipo y el dispatcher compartido lo usa.
//
// `key` es un token canónico en minúsculas: letras ("a".."z"), dígitos,
// signos de un carácter ("}" etc.) o teclas nombradas ("up", "down",
// "left", "right", "home", "end", "pageup", "pagedown", "enter", "esc",
// "tab", "space", "backspace", "delete", "insert", "f1".."f12").
struct HotkeyChord {
    bool ctrl = false;
    bool alt = false;
    bool shift = false;
    std::string key;

    bool valid() const { return !key.empty(); }

    std::string canonical() const {
        if (key.empty()) return {};
        std::string out;
        if (ctrl) out += "ctrl+";
        if (alt) out += "alt+";
        if (shift) out += "shift+";
        out += key;
        return out;
    }

    bool operator==(const HotkeyChord& o) const {
        return ctrl == o.ctrl && alt == o.alt && shift == o.shift &&
               key == o.key;
    }
    bool operator!=(const HotkeyChord& o) const { return !(*this == o); }
    bool operator<(const HotkeyChord& o) const {
        if (key != o.key) return key < o.key;
        if (ctrl != o.ctrl) return ctrl < o.ctrl;
        if (alt != o.alt) return alt < o.alt;
        return shift < o.shift;
    }
};

struct HotkeySequence {
    std::vector<HotkeyChord> chords;

    bool empty() const { return chords.empty(); }
    std::size_t size() const { return chords.size(); }

    std::string canonical() const {
        std::string out;
        for (const HotkeyChord& c : chords) {
            if (!out.empty()) out += ' ';
            out += c.canonical();
        }
        return out;
    }

    bool operator==(const HotkeySequence& o) const {
        return canonical() == o.canonical();
    }
    bool operator!=(const HotkeySequence& o) const { return !(*this == o); }
    bool operator<(const HotkeySequence& o) const {
        return canonical() < o.canonical();
    }
};
