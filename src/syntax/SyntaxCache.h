#pragma once
#include <climits>
#include <vector>
#include "syntax/SyntaxSpan.h"
#include "syntax/SyntaxLanguage.h"
#include "syntax/SyntaxHighlighter.h"
#include "document/Document.h"

// Cache incremental para highlight sintáctico.
// Mantiene before[N+1] (estado antes de cada línea) y spans[N].
// El rango sucio es [dirtyFrom_, dirtyMax_]: before_[dirtyFrom_] es válido
// y desde ahí todo es sospechoso hasta cubrir dirtyMax_. La convergencia
// solo cuenta pasado dirtyMax_; sin ese extremo derecho, un break temprano
// puede saltear una segunda región dirty y declarar limpio en falso.
// Invalida solo desde dirtyFromLine y reparsea hasta convergencia
// (nuevo stateOut == cacheado stateOut) preservando suffix.
// Contrato de ensure parcial: ensureValid(doc, upTo < n) sin convergencia
// en el borde deja el cache dirty desde upTo (aunque upTo > dirtyMax_),
// porque el sufijo más allá del borde es sospechoso. Solo un ensure
// completo (upTo >= n) o una convergencia real declara limpio.
class SyntaxCache {
public:
    void setLanguage(SyntaxLanguage lang);
    SyntaxLanguage language() const { return language_; }

    // Invalida todo (load/restore/cambio de documento o lenguaje)
    void invalidateAll();
    // Idem, pero registra que la invalidación cubre `version`.
    // Un syncDocument() posterior no la repetirá mientras la versión no cambie.
    void invalidateAll(uint64_t version);

    // Marca dirty a partir de línea (inclusive). Usado para ediciones de
    // contenido SIN versión: se considera una notificación manual y el
    // próximo syncDocument() acepta un cambio de versión sin invalidar.
    // Preferir la sobrecarga con versión en caminos conectados a Document.
    void markDirty(int fromLine);
    // Marca dirty el rango [fromLine, toLine] como notificación manual.
    void markDirty(int fromLine, int toLine);
    // Marca dirty el rango [fromLine, toLine] cubierto por `version`.
    // Mientras doc.version() sea esa versión, syncDocument() conserva el
    // dirty incremental; una versión no cubierta invalida todo.
    void markDirty(int fromLine, int toLine, uint64_t version);

    // Cambios estructurales: splice de vectores para preservar alineación del sufijo.
    void onInsertLines(int at, int count);
    void onRemoveLines(int at, int count);

    // Sincroniza con el documento actual: detecta cambio de instancia y
    // cambios de versión. Una versión no cubierta por una notificación
    // (versionada o manual) invalida todo: nunca se deja un sufijo cacheado
    // como válido si pudo cambiar sin aviso.
    void syncDocument(const Document& doc);

    // Garantiza validez hasta upTo (exclusive, clamp a lineCount). No parsea más allá de convergencia.
    void ensureValid(const Document& doc, int upTo);

    // Accesos válidos tras ensureValid
    const SyntaxState& stateBefore(int line) const;
    const std::vector<SyntaxSpan>& spansFor(int line) const;
    const std::vector<std::vector<SyntaxSpan>>& allSpans() const { return spans_; }
    const std::vector<SyntaxState>& allBefore() const { return before_; }
    SyntaxState stateAt(int line, const Document& doc); // garantiza y devuelve

    // Evita llamar ensureValid cuando ya está válido
    bool isValidThrough(int line) const {
        if (language_ == SyntaxLanguage::None || line <= 0) return true;
        const auto n = static_cast<size_t>(line);
        if (n > spans_.size() || before_.size() <= n) return false;
        return parsedUpTo_ >= line && dirtyFrom_ >= line;
    }

    // Para tests/debug
    int dirtyFrom() const { return dirtyFrom_; }
    int dirtyMax() const { return dirtyMax_; }
    int parsedUpTo() const { return parsedUpTo_; }
    size_t size() const { return spans_.size(); }

private:
    SyntaxLanguage language_ = SyntaxLanguage::None;
    SyntaxHighlighter highlighter_;

    std::vector<SyntaxState> before_; // size N+1
    std::vector<std::vector<SyntaxSpan>> spans_; // size N

    int dirtyFrom_ = INT_MAX;
    int dirtyMax_ = -1; // última línea editada (inclusive); -1 == limpio

    const Document* docPtr_ = nullptr;
    uint64_t docInstanceId_ = 0;
    uint64_t docVersion_ = UINT64_MAX;
    // Versión del documento cubierta por la última notificación versionada.
    // Si syncDocument() ve una versión distinta y no hubo notificación
    // manual/versionada que la cubra, el cache se invalida completo.
    uint64_t notifiedVersion_ = 0;
    // Rango dirty fijado sin versión (markDirty manual de tests/standalone).
    // Acepta el próximo cambio de versión sin invalidar,
    // preservando el contrato histórico de los llamadores que no pasan versión.
    bool manualDirty_ = false;
    int parsedUpTo_ = 0;  // Líneas [
    void ensureSize(const Document& doc);
    void markDirtyRange(int fromLine, int toLine);
};
