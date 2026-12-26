#include "platform/HotkeyDispatcher.h"

namespace {

bool sequenceStartsWith(const HotkeySequence& seq,
                        const std::vector<HotkeyChord>& prefix) {
    if (seq.size() <= prefix.size()) return false;
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (seq.chords[i] != prefix[i]) return false;
    }
    return true;
}

bool sequenceEquals(const HotkeySequence& seq,
                    const std::vector<HotkeyChord>& chords) {
    if (seq.size() != chords.size()) return false;
    for (std::size_t i = 0; i < chords.size(); ++i) {
        if (seq.chords[i] != chords[i]) return false;
    }
    return true;
}

}  // namespace

void HotkeyDispatcher::setHotkeys(const config::EffectiveHotkeys& hotkeys) {
    hotkeys_ = hotkeys;
    pending_.clear();
}

void HotkeyDispatcher::reset() { pending_.clear(); }

std::vector<std::string> HotkeyDispatcher::pendingCandidates() const {
    std::vector<std::string> out;
    if (pending_.empty()) return out;
    for (const auto& kv : hotkeys_.bindings()) {
        if (sequenceStartsWith(kv.second.sequence, pending_))
            out.push_back(kv.first);
    }
    return out;
}

HotkeyDispatcher::Result HotkeyDispatcher::feed(const HotkeyChord& chord) {
    Result result;

    if (pending_.empty()) {
        // ¿Es el inicio de alguna secuencia efectiva? Incluye el pseudo
        // comando "prefix" (aunque no tenga secuencias, se consume como
        // prefijo pendiente para que el siguiente evento cancele).
        bool startsSequence = false;
        for (const auto& kv : hotkeys_.bindings()) {
            const HotkeySequence& seq = kv.second.sequence;
            if (seq.size() > 1 && seq.chords[0] == chord) {
                startsSequence = true;
                break;
            }
        }
        if (!startsSequence) {
            const config::HotkeyBinding* prefixBinding =
                hotkeys_.findCommand("prefix");
            if (prefixBinding && prefixBinding->sequence.size() == 1 &&
                prefixBinding->sequence.chords[0] == chord) {
                startsSequence = true;
            }
        }
        if (startsSequence) {
            pending_.push_back(chord);
            result.kind = Kind::Pending;
            return result;
        }

        HotkeySequence single;
        single.chords.push_back(chord);
        if (const config::HotkeyBinding* b =
                hotkeys_.findBySequence(single)) {
            if (b->command == "prefix") {
                pending_.push_back(chord);
                result.kind = Kind::Pending;
                return result;
            }
            result.kind = Kind::Command;
            result.command = b->command;
            result.source = b->source;
            result.multiChord = false;
            return result;
        }

        if (hotkeys_.isSuppressedDefault(chord)) {
            result.kind = Kind::Suppressed;
            result.source = config::HotkeySource::Default;
            if (const config::HotkeyBinding* sb =
                    hotkeys_.findSuppressedDefault(chord)) {
                result.command = sb->command;
            }
            return result;
        }
        result.kind = Kind::NoMatch;
        return result;
    }

    // Repetir exactamente la tecla prefijo mientras está pendiente no
    // cancela ni encola otra secuencia (paridad con la repetición filtrada
    // del keymap GUI): se mantiene el prefijo a la espera del comando.
    if (pending_.size() == 1) {
        if (const config::HotkeyBinding* pb =
                hotkeys_.findCommand("prefix")) {
            if (pb->sequence.size() == 1 &&
                pb->sequence.chords[0] == pending_[0] &&
                chord == pending_[0]) {
                result.kind = Kind::Pending;
                return result;
            }
        }
    }

    // Hay una secuencia pendiente: probar completarla o extenderla.
    pending_.push_back(chord);

    for (const auto& kv : hotkeys_.bindings()) {
        const HotkeySequence& seq = kv.second.sequence;
        if (sequenceEquals(seq, pending_)) {
            if (kv.first == "prefix") {
                pending_.clear();
                result.kind = Kind::Cancelled;
                return result;
            }
            result.kind = Kind::Command;
            result.command = kv.first;
            result.source = kv.second.source;
            result.multiChord = pending_.size() > 1;
            pending_.clear();
            return result;
        }
    }
    for (const auto& kv : hotkeys_.bindings()) {
        if (sequenceStartsWith(kv.second.sequence, pending_)) {
            result.kind = Kind::Pending;
            return result;
        }
    }

    pending_.clear();
    result.kind = Kind::Cancelled;
    return result;
}
