#pragma once

#include <string>

#include "platform/HotkeyChord.h"
#include "platform/gui/GuiKey.h"

// Adaptación neutral de la entrada GUI al vocabulario de hotkeys
// configurables. Vive separada de GuiRunLoop para poder probar el mapeo
// físico -> HotkeyChord sin SDL (los dos backends alimentan el mismo
// HotkeyDispatcher del Editor con estas combinaciones).

// Traduce una pulsación GUI normalizada al vocabulario neutral de hotkeys.
// Las letras sin Ctrl/Alt no se traducen aquí: su texto llega por
// SDL_TEXTINPUT (evita doble acción KEYDOWN + TEXTINPUT).
inline HotkeyChord guiHotkeyChordFromPress(const GuiKeyPress& press) {
    HotkeyChord chord;
    chord.ctrl = press.mods.ctrl;
    chord.alt = press.mods.alt;
    chord.shift = press.mods.shift;
    switch (press.sym) {
        case GuiKeySym::Escape: chord.key = "esc"; break;
        case GuiKeySym::Enter:
        case GuiKeySym::KeyPadEnter: chord.key = "enter"; break;
        case GuiKeySym::Tab: chord.key = "tab"; break;
        case GuiKeySym::Backspace: chord.key = "backspace"; break;
        case GuiKeySym::Delete: chord.key = "delete"; break;
        case GuiKeySym::Left: chord.key = "left"; break;
        case GuiKeySym::Right: chord.key = "right"; break;
        case GuiKeySym::Up: chord.key = "up"; break;
        case GuiKeySym::Down: chord.key = "down"; break;
        case GuiKeySym::Home: chord.key = "home"; break;
        case GuiKeySym::End: chord.key = "end"; break;
        case GuiKeySym::PageUp: chord.key = "pageup"; break;
        case GuiKeySym::PageDown: chord.key = "pagedown"; break;
        default: {
            if (press.sym >= GuiKeySym::KeyA && press.sym <= GuiKeySym::KeyZ &&
                (press.mods.ctrl || press.mods.alt)) {
                const int offset = static_cast<int>(press.sym) -
                                   static_cast<int>(GuiKeySym::KeyA);
                chord.key = std::string(1, static_cast<char>('a' + offset));
            }
            break;
        }
    }
    return chord;
}

// Combinación física para una celda de texto confirmada (SDL_TEXTINPUT).
// Solo ASCII de un byte: los caracteres multibyte siguen siendo texto.
inline HotkeyChord guiHotkeyChordFromText(const std::string& cell) {
    HotkeyChord chord;
    if (cell.size() != 1) return chord;
    const unsigned char ch = static_cast<unsigned char>(cell[0]);
    if (ch == ' ') {
        chord.key = "space";
    } else if (ch >= 'A' && ch <= 'Z') {
        chord.shift = true;
        chord.key = std::string(1, static_cast<char>(ch - 'A' + 'a'));
    } else if (ch >= 33 && ch <= 126) {
        chord.key = cell;
    }
    return chord;
}
