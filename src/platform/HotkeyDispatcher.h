#pragma once

#include <string>
#include <vector>

#include "config/HotkeyConfig.h"
#include "platform/HotkeyChord.h"

// Dispatcher neutral de hotkeys compartido por TTY y GUI.
//
// Recibe combinaciones físicas normalizadas (HotkeyChord) y las resuelve
// contra la tabla efectiva (DefaultHotkeys -> UserHotkeys -> EffectiveHotkeys).
// No conoce SDL, termios, InputEvent ni el Editor: solo produce el nombre del
// comando a ejecutar (o el estado de una secuencia pendiente).
//
// Soporta secuencias de varias combinaciones (p. ej. "ctrl+k s") con estado
// pendiente. Si una secuencia pendiente no completa ningún comando, devuelve
// Cancelled para que el backend consuma el gesto y no caiga al fallback
// semántico histórico (evita que un default reemplazado siga funcionando).
class HotkeyDispatcher {
public:
    enum class Kind {
        NoMatch,    // la combinación no pertenece a ninguna hotkey
        Pending,    // primera parte de una secuencia; consumir y esperar
        Command,    // secuencia completa: ejecutar `command`
        Cancelled,  // secuencia pendiente que no completó ningún comando
        Suppressed, // default reemplazado por la configuración: consumir no-op
    };

    struct Result {
        Kind kind = Kind::NoMatch;
        std::string command;
        config::HotkeySource source = config::HotkeySource::Default;
        bool multiChord = false;
    };

    HotkeyDispatcher() = default;
    explicit HotkeyDispatcher(const config::EffectiveHotkeys& hotkeys) {
        setHotkeys(hotkeys);
    }

    void setHotkeys(const config::EffectiveHotkeys& hotkeys);
    const config::EffectiveHotkeys& hotkeys() const { return hotkeys_; }

    void reset();
    bool hasPending() const { return !pending_.empty(); }
    const std::vector<HotkeyChord>& pending() const { return pending_; }

    // Comandos cuya secuencia podría completarse o extenderse desde la
    // secuencia pendiente actual (vacío si no hay pendiente). El Editor lo
    // usa para no consumir una tecla como Pending cuando ningún candidato
    // podría ejecutarse en el estado actual (p. ej. texto en Interacción).
    std::vector<std::string> pendingCandidates() const;

    Result feed(const HotkeyChord& chord);

private:
    config::EffectiveHotkeys hotkeys_;
    std::vector<HotkeyChord> pending_;
};
