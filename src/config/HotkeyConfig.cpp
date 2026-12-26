#include "config/HotkeyConfig.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

namespace config {
namespace {

std::string trim(const std::string& s) {
    std::size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    std::size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(
            std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string normalizePlusSpacing(const std::string& raw) {
    std::string out;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const char c = raw[i];
        if (!std::isspace(static_cast<unsigned char>(c))) {
            out.push_back(c);
            continue;
        }
        std::size_t j = i;
        while (j < raw.size() &&
               std::isspace(static_cast<unsigned char>(raw[j]))) {
            ++j;
        }
        const char next = j < raw.size() ? raw[j] : '\0';
        char prev = '\0';
        for (std::size_t k = out.size(); k > 0; --k) {
            if (!std::isspace(static_cast<unsigned char>(out[k - 1]))) {
                prev = out[k - 1];
                break;
            }
        }
        if (next != '+' && prev != '+') out.push_back(' ');
        i = j - 1;
    }
    return trim(out);
}

std::vector<std::string> splitBy(const std::string& s, char sep) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos = s.find(sep, start);
        if (pos == std::string::npos) {
            parts.push_back(s.substr(start));
            break;
        }
        parts.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

bool isModifierToken(const std::string& tok) {
    return tok == "ctrl" || tok == "control" || tok == "ctl" ||
           tok == "alt" || tok == "shift";
}

std::string normalizeKeyToken(const std::string& rawKey) {
    const std::string k = lower(rawKey);
    if (k == "up" || k == "arrowup") return "up";
    if (k == "down" || k == "arrowdown") return "down";
    if (k == "left" || k == "arrowleft") return "left";
    if (k == "right" || k == "arrowright") return "right";
    if (k == "pageup" || k == "pgup" || k == "prior") return "pageup";
    if (k == "pagedown" || k == "pgdn" || k == "next") return "pagedown";
    if (k == "home") return "home";
    if (k == "end") return "end";
    if (k == "enter" || k == "return" || k == "kpenter" ||
        k == "keypadenter")
        return "enter";
    if (k == "esc" || k == "escape") return "esc";
    if (k == "tab") return "tab";
    if (k == "space" || k == "spacebar") return "space";
    if (k == "backspace" || k == "bs") return "backspace";
    if (k == "delete" || k == "del") return "delete";

    // Letras, dígitos y signos de un carácter (p.ej. "}", "{", "/").
    //
    // Catálogo cerrado a lo que TTY y GUI pueden representar de verdad:
    // "insert" y "f1".."f12" NO se incluyen porque ningún adaptador los
    // traduce a HotkeyChord (ningún backend los entrega de forma fiable).
    if (k.size() == 1) {
        const unsigned char c = static_cast<unsigned char>(k[0]);
        if (c >= 33 && c <= 126 && c != '+') return k;
    }
    return {};
}

bool isLetterKey(const std::string& key) {
    return key.size() == 1 && key[0] >= 'a' && key[0] <= 'z';
}

bool isNavigationKey(const std::string& key) {
    return key == "up" || key == "down" || key == "left" ||
           key == "right" || key == "home" || key == "end" ||
           key == "pageup" || key == "pagedown";
}

// Valida la combinación modificada+tecla contra el catálogo que AMBOS
// backends (TTY y GUI) pueden representar de forma fiable:
//
// - Letra: sin modificadores, shift, ctrl, alt, ctrl+alt o alt+shift.
//   ctrl con i, j, m, h NO: en el terminal esos bytes (0x09/0x0A/0x0D/
//   0x08) son indistinguibles de tab/enter/CR/backspace (también en
//   ctrl+alt, que llega como ESC+ese byte). alt SOLO con esas letras sí
//   vale: llega como ESC+letra y el prefijo ESC desambigua.
//   ctrl+shift+N O shift+ctrl+N NO: el terminal entrega el mismo byte de
//   control con o sin shift.
// - Teclas de navegación (up/down/left/right/home/end/pageup/pagedown):
//   sin modificadores, shift, ctrl, alt o ctrl+alt (secuencias xterm
//   "1;2/1;3/1;5/1;7" y su familia "~"; GUI entrega sym+mods).
//   shift+ctrl/alt NO (misma ambigüedad que con las letras).
// - tab: sola o con shift (shift+tab es un default; ESC[Z en TTY).
// - enter/esc/backspace/delete/space: solo sin modificadores
//   (alt+tab lo captura el gestor de ventanas; ctrl+space la GUI no lo
//   traduce; etc).
// - Dígitos y signos: solo sin modificadores (GUI no tiene símbolos de
//   puntuación/dígitos en su vocabulario GuiKeySym con mods; en TTY los
//   bytes de control colisionan, p.ej. ctrl+1 == 0x1F == ctrl+_).
bool isSupportedChord(const HotkeyChord& chord, std::string& error) {
    const bool ctrl = chord.ctrl;
    const bool alt = chord.alt;
    const bool shift = chord.shift;
    const std::string& key = chord.key;
    const std::string token = chord.canonical();

    if (!ctrl && !alt && !shift) return true;  // sin modificadores: ok

    const bool letter = isLetterKey(key);
    const bool nav = isNavigationKey(key);

    if (letter) {
        if (ctrl && shift) {
            error = "shift+ctrl no se puede distinguir en el terminal "
                    "(llega el mismo byte de control); no se admite "
                    "'" + token + "'";
            return false;
        }
        if (ctrl && (key == "i" || key == "j" || key == "m" ||
                     key == "h")) {
            error = "ctrl con i, j, m u h es indistinguible de "
                    "tab/enter/backspace en el terminal; no se admite '" +
                    token + "'";
            return false;
        }
        return true;  // shift | ctrl | alt | ctrl+alt | alt+shift
    }
    if (nav) {
        if ((ctrl || alt) && shift) {
            error = "shift con ctrl/alt en teclas de navegación no se puede "
                    "distinguir de forma fiable en TTY y GUI; no se admite "
                    "'" + token + "'";
            return false;
        }
        return true;  // shift | ctrl | alt | ctrl+alt
    }
    if (key == "tab") {
        if (shift && !ctrl && !alt) return true;
        error = "tab solo admite shift como modificador; no se admite '" +
                token + "'";
        return false;
    }
    // enter/esc/backspace/delete/space/dígitos/signos: sin modificadores.
    error = "los dígitos, signos y las teclas enter/esc/backspace/delete/"
            "space solo se admiten sin modificadores; no se admite '" +
            token + "'";
    return false;
}

bool parseChordToken(const std::string& token, HotkeyChord& out,
                     std::string& error) {
    const std::string t = lower(token);
    if (t.empty()) {
        error = "combinación vacía";
        return false;
    }
    const std::vector<std::string> parts = splitBy(t, '+');
    for (const std::string& p : parts) {
        if (p.empty()) {
            error = "falta una tecla o modificador alrededor de '+' en '" +
                    token + "'";
            return false;
        }
    }
    if (isModifierToken(parts.back())) {
        error = "falta la tecla final en '" + token + "'";
        return false;
    }
    HotkeyChord chord;
    for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
        const std::string& p = parts[i];
        if (p == "ctrl" || p == "control" || p == "ctl")
            chord.ctrl = true;
        else if (p == "alt")
            chord.alt = true;
        else if (p == "shift")
            chord.shift = true;
        else {
            error = "tecla o modificador desconocido '" + parts[i] +
                    "' en '" + token + "'";
            return false;
        }
    }
    const std::string key = normalizeKeyToken(parts.back());
    if (key.empty()) {
        error = "tecla desconocida '" + parts.back() + "' en '" + token + "'";
        return false;
    }
    chord.key = key;
    if (!isSupportedChord(chord, error)) return false;
    out = chord;
    return true;
}

bool rawUsesPrefixToken(const std::string& raw) {
    const std::string normalized = normalizePlusSpacing(raw);
    std::istringstream iss(normalized);
    std::string token;
    while (iss >> token) {
        const std::vector<std::string> parts = splitBy(lower(token), '+');
        for (const std::string& p : parts) {
            if (p == "prefix") return true;
        }
    }
    return false;
}

std::string joinDefaults(const std::map<std::string, HotkeyBinding>& defs,
                         const std::string& a, const std::string& b = {}) {
    std::string out;
    auto add = [&](const std::string& cmd) {
        if (cmd.empty()) return;
        auto it = defs.find(cmd);
        const std::string hot =
            it == defs.end() ? std::string("(sin default)") :
                               it->second.sequence.canonical();
        if (!out.empty()) out += ", ";
        out += cmd + "='" + hot + "'";
    };
    add(a);
    if (!b.empty() && b != a) add(b);
    return out;
}

bool replaceLeadingPrefix(const HotkeySequence& oldPrefix,
                          const HotkeySequence& newPrefix,
                          HotkeySequence& seq) {
    if (oldPrefix.empty() || newPrefix.empty()) return false;
    if (seq.size() <= oldPrefix.size()) return false;
    for (std::size_t i = 0; i < oldPrefix.size(); ++i) {
        if (seq.chords[i] != oldPrefix.chords[i]) return false;
    }
    HotkeySequence out = newPrefix;
    for (std::size_t i = oldPrefix.size(); i < seq.chords.size(); ++i)
        out.chords.push_back(seq.chords[i]);
    seq = std::move(out);
    return true;
}

std::map<std::string, HotkeyBinding> rebasedDefaults(
    const DefaultHotkeys& defaults, const HotkeySequence& newPrefix) {
    std::map<std::string, HotkeyBinding> out;
    const HotkeySequence oldPrefix = defaults.prefix();
    for (const auto& kv : defaults.bindings()) {
        HotkeyBinding b = kv.second;
        if (b.command == "prefix") {
            b.sequence = newPrefix;
        } else if (b.prefixRelative) {
            replaceLeadingPrefix(oldPrefix, newPrefix, b.sequence);
        }
        out[b.command] = b;
    }
    return out;
}

void addConflictDiagnostic(std::vector<ConfigDiagnostic>& diags,
                           const std::string& aCmd,
                           const std::string& bCmd,
                           const std::string& hotkey,
                           const std::string& kind,
                           int lineA, int lineB,
                           bool aUser, bool bUser) {
    ConfigDiagnostic d;
    d.type = ConfigDiagnosticType::Conflict;
    d.hotkey = hotkey;
    d.conflictKind = kind;
    if (kind == "user-user") {
        d.line = lineA;
        d.otherLine = lineB;
        d.command = aCmd;
        d.otherCommand = bCmd;
    } else {
        // En user-default el comando de usuario es el primero por contrato.
        const std::string& ucmd = aUser ? aCmd : bCmd;
        const std::string& dcmd = aUser ? bCmd : aCmd;
        d.line = aUser ? lineA : lineB;
        d.command = ucmd;
        d.otherCommand = dcmd;
    }
    (void)bUser;
    diags.push_back(std::move(d));
}

void finalizeConflictDescription(
    ConfigDiagnostic& d,
    const std::map<std::string, HotkeyBinding>& finalDefaults) {
    if (d.type != ConfigDiagnosticType::Conflict) return;
    d.fallback = joinDefaults(finalDefaults, d.command, d.otherCommand);
    if (d.conflictKind == "user-user") {
        d.description =
            "Línea " + std::to_string(d.line) + " ('" + d.command +
            "') y línea " + std::to_string(d.otherLine) + " ('" +
            d.otherCommand +
            "'): conflicto de hotkeys; ambas personalizaciones del usuario "
            "usan la misma combinación normalizada '" +
            d.hotkey + "'. Se anulan ambas personalizaciones y se usan los "
            "valores por defecto: " + d.fallback + ".";
    } else {
        d.description =
            "Línea " + std::to_string(d.line) + ": conflicto de hotkeys para '" +
            d.command + "' (personalizado por el usuario) contra el valor "
            "por defecto de '" +
            d.otherCommand + "' usando la misma combinación normalizada '" +
            d.hotkey + "'. Se ignora sólo la personalización de '" +
            d.command + "' y se usan los valores por defecto: " +
            d.fallback + ".";
    }
}

}  // namespace

const std::vector<std::string>& commandCatalog() {
    static const std::vector<std::string> kCommands = {
        "prefix",
        "app.salir",
        "app.salir.forzado",
        "archivo.renombrar",
        "bracket.jump",
        "buffer.abrir",
        "buffer.anterior",
        "buffer.cerrar",
        "buffer.cerrar.forzado",
        "buffer.guardar",
        "buffer.guardar.como",
        "buffer.nuevo",
        "buffer.selector",
        "cursor.mover.abajo",
        "cursor.mover.arriba",
        "cursor.mover.derecha",
        "cursor.mover.fin",
        "cursor.mover.inicio",
        "cursor.mover.izquierda",
        "cursor.pagina.abajo",
        "cursor.pagina.arriba",
        "edicion.deshacer",
        "edicion.rehacer",
        "git.status",
        "navegacion.buscar",
        "navegacion.desindentar",
        "navegacion.indentar",
        "navegacion.interaccion",
        "navegacion.ir_a_fila",
        "navegacion.palabra.adelante",
        "navegacion.palabra.atras",
        "navegacion.pegar",
        "navegacion.seleccion",
        "seleccion.copiar",
        "seleccion.cortar",
        "seleccion.desindentar",
        "seleccion.indentar",
        "seleccion.j",
        "seleccion.k",
        "seleccion.total",
        "theme.toggle",
        "vista.scroll.abajo",
        "vista.scroll.arriba",
    };
    return kCommands;
}

bool isKnownCommand(const std::string& name) {
    const auto& c = commandCatalog();
    return std::find(c.begin(), c.end(), name) != c.end();
}

// true si el hotkey por defecto del comando usa la tecla prefijo (app.salir,
// buffer.*, git.status, theme.toggle, bracket.jump, archivo.renombrar, ...).
// Esos comandos globales deben seguir usando el token "prefix" en sus
// asignaciones: así nunca pueden capturarse con una letra suelta (que en
// Interacción es texto) y siguen a la tecla prefijo si el usuario la cambia.
static bool commandRequiresPrefix(const std::string& command) {
    static const DefaultHotkeys defaults = DefaultHotkeys::build();
    const HotkeyBinding* b = defaults.find(command);
    return b != nullptr && b->prefixRelative;
}

HotkeySequence DefaultHotkeys::defaultPrefix() {
    HotkeySequence p;
    HotkeyChord c;
    c.ctrl = true;
    c.key = "k";
    p.chords.push_back(c);
    return p;
}

DefaultHotkeys DefaultHotkeys::build(const HotkeySequence& prefix) {
    DefaultHotkeys d;
    d.prefix_ = prefix.empty() ? defaultPrefix() : prefix;

    // El pseudo-comando "prefix" ocupa exactamente la tecla prefijo.
    d.add("prefix", d.prefix_);

    struct Def {
        const char* command;
        const char* hotkey;
    };
    static const Def kDefs[] = {
        {"app.salir", "prefix q"},
        {"app.salir.forzado", "prefix ctrl+q"},
        {"archivo.renombrar", "prefix r"},
        {"bracket.jump", "prefix m"},
        {"buffer.abrir", "prefix o"},
        {"buffer.anterior", "prefix b"},
        {"buffer.cerrar", "prefix w"},
        {"buffer.cerrar.forzado", "prefix ctrl+w"},
        {"buffer.guardar", "prefix s"},
        {"buffer.guardar.como", "prefix ctrl+s"},
        {"buffer.nuevo", "prefix n"},
        {"buffer.selector", "prefix t"},
        {"cursor.mover.abajo", "down"},
        {"cursor.mover.arriba", "up"},
        {"cursor.mover.derecha", "right"},
        {"cursor.mover.fin", "end"},
        {"cursor.mover.inicio", "home"},
        {"cursor.mover.izquierda", "left"},
        {"cursor.pagina.abajo", "pagedown"},
        {"cursor.pagina.arriba", "pageup"},
        {"edicion.deshacer", "ctrl+u"},
        {"edicion.rehacer", "ctrl+y"},
        {"git.status", "prefix g"},
        {"navegacion.buscar", "f"},
        {"navegacion.desindentar", "{"},
        {"navegacion.indentar", "}"},
        {"navegacion.interaccion", "i"},
        {"navegacion.ir_a_fila", "g"},
        {"navegacion.palabra.adelante", "k"},
        {"navegacion.palabra.atras", "j"},
        {"navegacion.pegar", "p"},
        {"navegacion.seleccion", "s"},
        {"seleccion.copiar", "c"},
        {"seleccion.cortar", "x"},
        {"seleccion.desindentar", "shift+tab"},
        {"seleccion.indentar", "tab"},
        {"seleccion.j", "shift+j"},
        {"seleccion.k", "shift+k"},
        {"seleccion.total", "a"},
        {"theme.toggle", "prefix l"},
        {"vista.scroll.abajo", "ctrl+down"},
        {"vista.scroll.arriba", "ctrl+up"},
    };
    for (const Def& def : kDefs) {
        HotkeySequence seq;
        std::string error;
        if (parseHotkeySequence(def.hotkey, d.prefix_, seq, error)) {
            d.add(def.command, seq);
            // Las definiciones con token "prefix" siguen a la tecla prefijo
            // cuando el usuario la cambia.
            auto it = d.bindings_.find(def.command);
            if (it != d.bindings_.end() &&
                rawUsesPrefixToken(def.hotkey)) {
                it->second.prefixRelative = true;
            }
        }
    }
    return d;
}

void DefaultHotkeys::add(const std::string& command,
                         const HotkeySequence& sequence) {
    HotkeyBinding b;
    b.command = command;
    b.sequence = sequence;
    b.source = HotkeySource::Default;
    b.line = 0;
    bindings_[command] = b;
}

const HotkeyBinding* DefaultHotkeys::find(const std::string& command) const {
    auto it = bindings_.find(command);
    return it == bindings_.end() ? nullptr : &it->second;
}

bool parseHotkeySequence(const std::string& raw,
                         const HotkeySequence& prefix,
                         HotkeySequence& out,
                         std::string& error) {
    out = HotkeySequence{};
    error.clear();
    const std::string spaced = normalizePlusSpacing(raw);
    if (spaced.empty()) {
        error = "la combinación está vacía";
        return false;
    }
    if (prefix.empty()) {
        return parseHotkeySequence(raw, DefaultHotkeys::defaultPrefix(), out,
                                   error);
    }

    std::istringstream iss(spaced);
    std::string token;
    while (iss >> token) {
        const std::string lowerTok = lower(token);
        if (lowerTok == "prefix") {
            for (const HotkeyChord& c : prefix.chords)
                out.chords.push_back(c);
            continue;
        }
        // Permitir "prefix+s" como forma compacta de "prefix s".
        const std::vector<std::string> parts = splitBy(lowerTok, '+');
        const auto pit = std::find(parts.begin(), parts.end(), "prefix");
        if (pit != parts.end()) {
            if (std::count(parts.begin(), parts.end(), "prefix") != 1) {
                error = "token 'prefix' repetido en '" + token + "'";
                return false;
            }
            for (const HotkeyChord& c : prefix.chords)
                out.chords.push_back(c);
            std::vector<std::string> rest;
            for (const std::string& p : parts)
                if (p != "prefix") rest.push_back(p);
            if (rest.empty()) continue;
            std::string joined;
            for (std::size_t i = 0; i < rest.size(); ++i) {
                if (i) joined += '+';
                joined += rest[i];
            }
            HotkeyChord extra;
            if (!parseChordToken(joined, extra, error)) return false;
            out.chords.push_back(extra);
            continue;
        }
        HotkeyChord chord;
        if (!parseChordToken(token, chord, error)) return false;
        out.chords.push_back(chord);
    }
    if (out.chords.empty()) {
        error = "no se encontró ninguna tecla en '" + raw + "'";
        return false;
    }
    if (out.chords.size() > 8) {
        error = "la secuencia tiene demasiadas combinaciones";
        return false;
    }
    return true;
}

std::vector<ConfigDiagnostic> parseHotkeyConfig(const std::string& text,
                                                UserHotkeys& out) {
    out = UserHotkeys{};
    struct RawEntry {
        int line = 0;
        std::string command;
        std::string rawHotkey;
    };
    std::vector<RawEntry> entries;
    std::vector<ConfigDiagnostic> diags;

    std::istringstream iss(text);
    std::string line;
    int lineNo = 0;
    while (std::getline(iss, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t hash = line.find('#');
        if (hash != std::string::npos) line = line.substr(0, hash);
        line = trim(line);
        if (line.empty()) continue;

        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) {
            ConfigDiagnostic d;
            d.type = ConfigDiagnosticType::InvalidLine;
            d.line = lineNo;
            d.description =
                "Línea " + std::to_string(lineNo) +
                ": formato inválido; se esperaba '<command>: <hotkey>' y se "
                "encontró '" +
                line + "'. Se ignora la línea.";
            diags.push_back(d);
            continue;
        }
        std::string cmd = trim(line.substr(0, colon));
        std::string hotkey = trim(line.substr(colon + 1));
        if (cmd.empty() || hotkey.empty()) {
            ConfigDiagnostic d;
            d.type = ConfigDiagnosticType::InvalidLine;
            d.line = lineNo;
            d.command = cmd;
            d.description =
                "Línea " + std::to_string(lineNo) +
                ": formato inválido; se esperaba '<command>: <hotkey>' con "
                "comando y hotkey no vacíos. Se ignora la línea.";
            diags.push_back(d);
            continue;
        }
        bool hasSpace = false;
        for (char c : cmd)
            if (std::isspace(static_cast<unsigned char>(c))) hasSpace = true;
        if (hasSpace) {
            ConfigDiagnostic d;
            d.type = ConfigDiagnosticType::InvalidLine;
            d.line = lineNo;
            d.command = cmd;
            d.description =
                "Línea " + std::to_string(lineNo) +
                ": formato inválido; se esperaba '<command>: <hotkey>' y el "
                "nombre de comando contiene espacios. Se ignora la línea.";
            diags.push_back(d);
            continue;
        }
        if (!isKnownCommand(cmd)) {
            ConfigDiagnostic d;
            d.type = ConfigDiagnosticType::UnknownCommand;
            d.line = lineNo;
            d.command = cmd;
            d.hotkey = hotkey;
            d.description =
                "Línea " + std::to_string(lineNo) + ": comando desconocido '" +
                cmd + "'. Se ignora la asignación '" + hotkey + "'.";
            diags.push_back(d);
            continue;
        }
        entries.push_back(RawEntry{lineNo, cmd, hotkey});
    }

    // Primero se resuelve la tecla prefijo propuesta por el usuario: todas
    // las secuencias con token "prefix" se expanden con ella antes de
    // normalizar/comparar conflictos. La primera aparición de cada comando
    // es la autoritativa: si es inválida, las posteriores se diagnostican
    // como duplicadas en vez de aplicarse en silencio.
    std::map<std::string, int> firstLine;
    HotkeySequence workingPrefix = DefaultHotkeys::defaultPrefix();
    std::optional<HotkeySequence> proposed;
    std::set<int> preDiagnosedPrefixLines;
    for (const RawEntry& e : entries) {
        if (e.command != "prefix") continue;
        if (firstLine.count("prefix")) continue;
        firstLine["prefix"] = e.line;
        HotkeySequence seq;
        std::string err;
        if (!parseHotkeySequence(e.rawHotkey, DefaultHotkeys::defaultPrefix(),
                                 seq, err)) {
            ConfigDiagnostic d;
            d.type = ConfigDiagnosticType::InvalidCombination;
            d.line = e.line;
            d.command = e.command;
            d.hotkey = e.rawHotkey;
            d.description =
                "Línea " + std::to_string(e.line) +
                ": combinación de teclas inválida '" + e.rawHotkey +
                "' para 'prefix': " + err +
                ". Se conserva la tecla prefijo por defecto 'ctrl+k'.";
            diags.push_back(d);
            preDiagnosedPrefixLines.insert(e.line);
            continue;
        }
        if (seq.size() != 1) {
            ConfigDiagnostic d;
            d.type = ConfigDiagnosticType::InvalidCombination;
            d.line = e.line;
            d.command = e.command;
            d.hotkey = e.rawHotkey;
            d.description =
                "Línea " + std::to_string(e.line) +
                ": combinación de teclas inválida '" + e.rawHotkey +
                "' para 'prefix': la tecla prefijo debe ser una única "
                "combinación. Se conserva 'ctrl+k'.";
            diags.push_back(d);
            preDiagnosedPrefixLines.insert(e.line);
            continue;
        }
        proposed = seq;
        workingPrefix = seq;
    }
    out.proposedPrefix_ = proposed;

    for (const RawEntry& e : entries) {
        if (preDiagnosedPrefixLines.count(e.line)) continue;
        if (firstLine.count(e.command) && firstLine[e.command] != e.line) {
            ConfigDiagnostic d;
            d.type = ConfigDiagnosticType::InvalidLine;
            d.line = e.line;
            d.command = e.command;
            d.hotkey = e.rawHotkey;
            d.description =
                "Línea " + std::to_string(e.line) +
                ": asignación repetida para '" + e.command +
                "' (la línea " + std::to_string(firstLine[e.command]) +
                " ya declaró este comando). Se ignora esta línea.";
            diags.push_back(d);
            continue;
        }
        if (!firstLine.count(e.command)) firstLine[e.command] = e.line;

        HotkeySequence seq;
        std::string err;
        const HotkeySequence parsePrefix =
            (e.command == "prefix") ? DefaultHotkeys::defaultPrefix()
                                    : workingPrefix;
        if (!parseHotkeySequence(e.rawHotkey, parsePrefix, seq, err)) {
            ConfigDiagnostic d;
            d.type = ConfigDiagnosticType::InvalidCombination;
            d.line = e.line;
            d.command = e.command;
            d.hotkey = e.rawHotkey;
            d.description =
                "Línea " + std::to_string(e.line) +
                ": combinación de teclas inválida '" + e.rawHotkey +
                "' para '" + e.command + "': " + err +
                ". Se conserva el valor por defecto.";
            diags.push_back(d);
            continue;
        }
        if (e.command == "prefix" && seq.size() != 1) {
            continue;  // ya diagnosticado en el pre-scan
        }
        // Gramática de asignaciones: una hotkey tiene un bloque o dos.
        // Dos bloques sólo se expresan con el token prefix
        // ("<comando>: prefix s"). Los comandos cuyo default arranca con la
        // tecla prefijo SIEMPRE deben usar el token (así no pueden capturar
        // una letra suelta ni desincronizarse si cambia el prefijo).
        auto grammarError = [&](const std::string& reason) {
            ConfigDiagnostic d;
            d.type = ConfigDiagnosticType::InvalidCombination;
            d.line = e.line;
            d.command = e.command;
            d.hotkey = e.rawHotkey;
            d.description =
                "Línea " + std::to_string(e.line) + ": asignación inválida '" +
                e.rawHotkey + "' para '" + e.command + "': " + reason +
                ". Se conserva el valor por defecto.";
            diags.push_back(d);
        };
        if (e.command != "prefix") {
            const bool usesToken = rawUsesPrefixToken(e.rawHotkey);
            if (commandRequiresPrefix(e.command) && !usesToken) {
                grammarError(
                    "su hotkey por defecto usa la tecla prefijo y debe "
                    "conservar el token prefix (p. ej. '" + e.command +
                    ": prefix s')");
                continue;
            }
            if (usesToken && seq.size() != 2) {
                grammarError(
                    "con el token prefix se requiere exactamente una "
                    "combinación final (p. ej. 'prefix s')");
                continue;
            }
            if (!usesToken && seq.size() != 1) {
                grammarError(
                    "más de una combinación sólo se admite con el token "
                    "prefix (p. ej. '" + e.command + ": prefix s')");
                continue;
            }
        }
        HotkeyBinding b;
        b.command = e.command;
        b.sequence = seq;
        b.source = HotkeySource::User;
        b.line = e.line;
        b.prefixRelative =
            (e.command != "prefix") && rawUsesPrefixToken(e.rawHotkey);
        b.rawHotkey = e.rawHotkey;
        out.bindings_[e.command] = b;
        firstLine[e.command] = e.line;
    }

    std::stable_sort(diags.begin(), diags.end(),
                     [](const ConfigDiagnostic& a, const ConfigDiagnostic& b) {
                         return a.line < b.line;
                     });
    out.diagnostics_ = diags;
    return diags;
}

const HotkeyBinding* EffectiveHotkeys::findCommand(
    const std::string& command) const {
    auto it = bindings_.find(command);
    return it == bindings_.end() ? nullptr : &it->second;
}

const HotkeyBinding* EffectiveHotkeys::findBySequence(
    const HotkeySequence& sequence) const {
    const std::string canonical = sequence.canonical();
    for (const auto& kv : bindings_) {
        if (kv.second.sequence.canonical() == canonical) return &kv.second;
    }
    return nullptr;
}

bool EffectiveHotkeys::hasSequencesStartingWith(
    const HotkeySequence& prefix) const {
    if (prefix.empty()) return false;
    for (const auto& kv : bindings_) {
        if (kv.first == "prefix") continue;
        const HotkeySequence& seq = kv.second.sequence;
        if (seq.size() <= prefix.size()) continue;
        bool ok = true;
        for (std::size_t i = 0; i < prefix.size(); ++i) {
            if (seq.chords[i] != prefix.chords[i]) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

void EffectiveHotkeys::setBindings(std::map<std::string, HotkeyBinding> b,
                                   HotkeySequence prefix,
                                   bool hasUserCustomization,
                                   std::vector<HotkeySequence> suppressedDefaults) {
    bindings_ = std::move(b);
    prefix_ = std::move(prefix);
    hasUserCustomization_ = hasUserCustomization;
    suppressedDefaults_ = std::move(suppressedDefaults);
    suppressedDefaultBindings_.clear();
}

bool EffectiveHotkeys::isSuppressedDefault(const HotkeyChord& chord) const {
    HotkeySequence seq;
    seq.chords.push_back(chord);
    const std::string canonical = seq.canonical();
    for (const HotkeySequence& s : suppressedDefaults_) {
        if (s.canonical() == canonical) return true;
    }
    return false;
}

const HotkeyBinding* EffectiveHotkeys::findSuppressedDefault(
    const HotkeyChord& chord) const {
    HotkeySequence seq;
    seq.chords.push_back(chord);
    const std::string canonical = seq.canonical();
    for (const HotkeyBinding& b : suppressedDefaultBindings_) {
        if (b.sequence.canonical() == canonical) return &b;
    }
    return nullptr;
}

void EffectiveHotkeys::setSuppressedDefaultBindings(
    std::vector<HotkeyBinding> bindings) {
    suppressedDefaultBindings_ = std::move(bindings);
    suppressedDefaults_.clear();
    suppressedDefaults_.reserve(suppressedDefaultBindings_.size());
    for (const HotkeyBinding& b : suppressedDefaultBindings_)
        suppressedDefaults_.push_back(b.sequence);
}

ResolveResult resolveHotkeys(const DefaultHotkeys& defaults,
                             const UserHotkeys& user) {
    ResolveResult result;
    result.diagnostics = user.parseDiagnostics();

    std::map<std::string, HotkeyBinding> survivingUser = user.bindings();
    HotkeySequence activePrefix = defaults.prefix();
    if (survivingUser.count("prefix")) {
        activePrefix = survivingUser["prefix"].sequence;
    }

    std::map<std::string, HotkeyBinding> effective;
    std::map<std::string, HotkeyBinding> defaultsMap;

    auto buildEffective = [&]() {
        defaultsMap = rebasedDefaults(defaults, activePrefix);
        effective = defaultsMap;
        for (auto& kv : survivingUser) {
            HotkeyBinding b = kv.second;
            if (b.command != "prefix" && b.prefixRelative &&
                !b.rawHotkey.empty()) {
                HotkeySequence reparsed;
                std::string err;
                if (parseHotkeySequence(b.rawHotkey, activePrefix, reparsed,
                                        err)) {
                    b.sequence = std::move(reparsed);
                }
            }
            auto dit = defaultsMap.find(b.command);
            if (dit == defaultsMap.end()) continue;
            effective[b.command] = std::move(b);
        }
    };

    while (true) {
        bool prefixChanged = false;
        while (true) {
            buildEffective();

            // Agrupar por secuencia canónica. El mapa effective está
            // ordenado por nombre de comando, así que la elección del primer
            // grupo conflictivo es determinística.
            std::map<std::string, std::vector<std::string>> groups;
            for (const auto& kv : effective) {
                if (kv.second.sequence.empty()) continue;
                groups[kv.second.sequence.canonical()].push_back(kv.first);
            }

            bool found = false;
            for (const auto& g : groups) {
                if (g.second.size() < 2) continue;
                std::vector<std::string> users;
                std::vector<std::string> defs;
                for (const std::string& cmd : g.second) {
                    if (effective[cmd].source == HotkeySource::User)
                        users.push_back(cmd);
                    else
                        defs.push_back(cmd);
                }
                if (users.empty()) continue;  // defaults no conflictúan entre sí
                found = true;

                if (users.size() >= 2) {
                    for (std::size_t i = 0; i < users.size(); ++i) {
                        for (std::size_t j = i + 1; j < users.size(); ++j) {
                            const HotkeyBinding& a = effective[users[i]];
                            const HotkeyBinding& b = effective[users[j]];
                            addConflictDiagnostic(
                                result.diagnostics,
                                users[i], users[j], g.first, "user-user",
                                a.line, b.line, true, true);
                        }
                    }
                }
                for (const std::string& ucmd : users) {
                    const HotkeyBinding& ub = effective[ucmd];
                    for (const std::string& dcmd : defs) {
                        const HotkeyBinding& db = effective[dcmd];
                        addConflictDiagnostic(
                            result.diagnostics, ucmd, dcmd,
                            g.first, "user-default", ub.line, db.line, true,
                            false);
                    }
                }
                for (const std::string& cmd : users) {
                    survivingUser.erase(cmd);
                    if (cmd == "prefix") {
                        activePrefix = defaults.prefix();
                        prefixChanged = true;
                    }
                }
                break;  // reconstruir effective tras quitar personalizaciones
            }
            if (!found) break;
            if (prefixChanged) break;
        }
        if (prefixChanged) continue;
        break;
    }

    // Última construcción por si el bucle salió sin rebuild tras cambios.
    buildEffective();

    HotkeySequence finalPrefix = activePrefix;
    auto pit = effective.find("prefix");
    if (pit != effective.end() && !pit->second.sequence.empty())
        finalPrefix = pit->second.sequence;

    bool hasUser = false;
    for (const auto& kv : effective) {
        if (kv.second.source == HotkeySource::User) {
            hasUser = true;
            break;
        }
    }

    // Los diagnósticos de conflicto se completan con los defaults finales
    // (tras resolver la tecla prefijo efectiva), no con una tabla intermedia.
    const auto finalDefaults = rebasedDefaults(defaults, finalPrefix);
    for (ConfigDiagnostic& d : result.diagnostics) {
        if (d.type == ConfigDiagnosticType::Conflict)
            finalizeConflictDescription(d, finalDefaults);
    }

    // Defaults que la configuración efectiva reemplazó: el dispatcher los
    // consume para que el fallback semántico no ejecute el atajo viejo.
    std::vector<HotkeyBinding> suppressed;
    for (const auto& kv : defaults.bindings()) {
        auto eit = effective.find(kv.first);
        if (eit == effective.end()) continue;
        if (eit->second.sequence.canonical() !=
            kv.second.sequence.canonical()) {
            suppressed.push_back(kv.second);
        }
    }

    result.effective.setBindings(std::move(effective),
                                 std::move(finalPrefix), hasUser);
    result.effective.setSuppressedDefaultBindings(std::move(suppressed));
    return result;
}

ResolveResult loadHotkeysFromText(const std::string& text) {
    UserHotkeys user = UserHotkeys::parse(text);
    return resolveHotkeys(DefaultHotkeys::build(), user);
}

UserHotkeys UserHotkeys::parse(const std::string& text) {
    UserHotkeys out;
    parseHotkeyConfig(text, out);
    return out;
}

const char* diagnosticTypeName(ConfigDiagnosticType type) {
    switch (type) {
        case ConfigDiagnosticType::UnknownCommand: return "unknown-command";
        case ConfigDiagnosticType::InvalidLine: return "invalid-line";
        case ConfigDiagnosticType::InvalidCombination:
            return "invalid-combination";
        case ConfigDiagnosticType::Conflict: return "conflict";
        case ConfigDiagnosticType::ConfigIoError: return "config-io";
    }
    return "unknown";
}

std::string configWarningMessage(const std::vector<ConfigDiagnostic>& diags,
                                 const std::string& logError) {
    if (diags.empty() && logError.empty()) return {};
    std::string msg =
        "Error en la configuración | Se encontraron errores en maestro.conf. "
        "Algunas hotkeys no fueron inicializadas y se utilizarán los valores "
        "por defecto. | Revisá maestro.log para obtener más información.";
    if (!logError.empty()) {
        msg += " | No se pudo escribir maestro.log: " + logError;
    }
    return msg;
}

}  // namespace config
