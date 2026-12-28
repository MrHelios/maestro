#pragma once

#include <climits>
#include <vector>

#include "syntax/SyntaxSpan.h"
#include "syntax/SyntaxLanguage.h"
#include "syntax/SyntaxHighlighter.h"
#include "document/Document.h"

/**
 * @brief Guarda el resultado de colorear la sintaxis para no recalcular todo
 *        el documento después de cada edición.
 *
 * Conserva el estado del resaltado antes de cada línea y los colores de cada
 * una. Cuando una edición cambia solo una parte, vuelve a calcular desde la
 * primera línea afectada y se detiene cuando el resultado coincide con lo que
 * ya estaba guardado; el resto del documento se reutiliza.
 *
 * El tramo pendiente se representa con [dirtyFrom_, dirtyMax_]: se sabe que
 * el estado before_[dirtyFrom_] es válido, y desde ahí se considera
 * sospechoso todo hasta cubrir dirtyMax_.
 */
class SyntaxCache {
public:
    /// Cambia el lenguaje de resaltado y descarta lo calculado para el anterior.
    void setLanguage(SyntaxLanguage lang);

    /// Devuelve el lenguaje de resaltado configurado actualmente.
    SyntaxLanguage language() const {
        return language_;
    }

    // Descarta todo el resaltado guardado (al cargar, restaurar o cambiar de
    // documento o lenguaje).
    void invalidateAll();

    // Igual que la anterior, pero recuerda que el cambio corresponde a esta
    // versión del documento. Así una sincronización posterior no lo descarta
    // otra vez mientras la versión no cambie.
    void invalidateAll(uint64_t version);

    // Marca como desactualizado desde la línea indicada (incluida). Se usa
    // cuando hubo una edición sin número de versión, por lo que se toma como
    // un aviso manual; la próxima sincronización con el documento aceptará el
    // cambio de versión sin descartar todo el resaltado. Conviene usar la
    // versión con número de versión cuando se trabaja con Document.
    void markDirty(int fromLine);

    // Marca como desactualizado el tramo entre ambas líneas (incluidas) como
    // aviso manual de una edición.
    void markDirty(int fromLine, int toLine);

    // Marca como desactualizado el tramo entre ambas líneas (incluidas),
    // indicando la versión del documento que produjo el cambio. Mientras el
    // documento siga en esa versión, se conserva el resaltado anterior; si
    // cambia sin este aviso, se descarta todo.
    void markDirty(int fromLine, int toLine, uint64_t version);

    // Acompaña la caché cuando se insertan líneas: reserva espacio para las
    // nuevas y corre los datos guardados para que sigan correspondiendo a las
    // mismas líneas.
    void onInsertLines(int at, int count);

    // Acompaña la caché cuando se borran líneas: quita los datos guardados de
    // esas líneas.
    void onRemoveLines(int at, int count);

    // Compara con el documento actual y detecta si cambió la instancia o la
    // versión. Si cambió sin un aviso previo, descarta todo el resaltado para
    // no conservar resultados viejos.
    void syncDocument(const Document& doc);

    // Asegura que el resaltado esté calculado hasta la línea indicada (sin
    // incluirla, ajustada al total de líneas del documento). Deja de calcular
    // en cuanto el resultado vuelve a coincidir con lo guardado.
    void ensureValid(const Document& doc, int upTo);

    // Los siguientes métodos devuelven datos válidos solo después de
    // ensureValid.

    // Estado del resaltado justo antes de la línea indicada.
    const SyntaxState& stateBefore(int line) const;

    // Colores calculados para la línea indicada.
    const std::vector<SyntaxSpan>& spansFor(int line) const;

    // Colores calculados para todas las líneas.
    const std::vector<std::vector<SyntaxSpan>>& allSpans() const {
        return spans_;
    }

    // Estado del resaltado justo antes de cada línea.
    const std::vector<SyntaxState>& allBefore() const {
        return before_;
    }

    // Asegura que la línea esté calculada y devuelve el estado previo a ella.
    SyntaxState stateAt(int line, const Document& doc);

    // Indica si el resaltado ya está válido hasta la línea indicada, para no
    // volver a asegurarlo cuando no hace falta.
    bool isValidThrough(int line) const {
        if (language_ == SyntaxLanguage::None || line <= 0)
            return true;

        const auto n = static_cast<size_t>(line);
        if (n > spans_.size() || before_.size() <= n)
            return false;

        return parsedUpTo_ >= line && dirtyFrom_ >= line;
    }

    // Métodos pensados para pruebas y depuración.

    // Primera línea marcada como desactualizada.
    int dirtyFrom() const {
        return dirtyFrom_;
    }

    // Última línea marcada como desactualizada.
    int dirtyMax() const {
        return dirtyMax_;
    }

    // Cantidad de líneas ya calculadas desde el comienzo del documento.
    int parsedUpTo() const {
        return parsedUpTo_;
    }

    // Cantidad de líneas guardadas en la caché.
    size_t size() const {
        return spans_.size();
    }

private:
    SyntaxLanguage language_ = SyntaxLanguage::None;
    SyntaxHighlighter highlighter_;

    std::vector<SyntaxState> before_;            // estado antes de cada línea; tamaño N+1
    std::vector<std::vector<SyntaxSpan>> spans_; // colores de cada línea; tamaño N

    int dirtyFrom_ = INT_MAX;
    int dirtyMax_ = -1; // última línea editada (incluida); -1 significa todo limpio

    const Document* docPtr_ = nullptr;
    uint64_t docInstanceId_ = 0;
    uint64_t docVersion_ = UINT64_MAX;

    // Versión del documento a la que corresponde el último aviso de cambio.
    // Si syncDocument() ve una versión distinta y no hubo un aviso manual o
    // con versión que la cubra, se descarta toda la caché.
    uint64_t notifiedVersion_ = 0;

    // Tramo pendiente marcado sin número de versión (aviso manual usado por
    // pruebas o llamadas sueltas). Permite aceptar el próximo cambio de versión
    // sin descartar todo, como ya se hacía antes de usar versiones.
    bool manualDirty_ = false;
    // Cantidad de líneas ya calculadas desde el comienzo del documento.
    int parsedUpTo_ = 0;

    // Ajusta el tamaño de los datos guardados para que coincida con el documento.
    void ensureSize(const Document& doc);

    // Marca como desactualizado el tramo entre ambas líneas (incluidas).
    void markDirtyRange(int fromLine, int toLine);
};
