#pragma once

#include <cstdint>
#include <vector>

// ---------------------------------------------------------------------------
// GitMarks (zona pura): DTO que describe las marcas de Git por línea.
//
// Lo produce app/GitMarksBuilder (o el estado del Editor) y lo consume el
// rendering sin conocer Editor, Document ni Git. 
// `lines[i]` aplica a la línea lógica `i` del documento actual; 
// `deletionBefore[b]` indica líneas eliminadas en el límite entre `b-1` y `b` 
// (b == 0 antes de la primera, b == lines.size() después de la última / EOF).
// ---------------------------------------------------------------------------

enum class GitLineMark : uint8_t {
    None,
    Added,     // verde
    Modified,  // amarillo
};

struct GitMarks {
    bool tracked = false;    // el archivo pertenece a Git (índice o HEAD)
    bool hasChanges = false; // hay marcas que mostrar (incluye archivo nuevo)
    uint64_t epoch = 0;      // cambia cuando cambian rama/HEAD/marcas/columna

    std::vector<GitLineMark> lines;      // tamaño == lineCount
    std::vector<uint8_t> deletionBefore; // tamaño == lineCount + 1

    // Decide solo si hay indicadores que pintar; la columna del gutter se
    // reserva siempre para mantener estable la posición del contenido.
    // No exige `tracked`: un archivo nuevo guardado pero todavía no trackeado también se pinta
    // entero de verde (todas sus líneas Added) para que el usuario vea que existe y no está en Git.
    // La rama se decide aparte, en el Editor.
    bool markersVisible() const { return hasChanges; }
};
