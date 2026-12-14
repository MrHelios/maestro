#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "rendering/GitMarks.h"

// ---------------------------------------------------------------------------
// GitMarksBuilder: diff determinista entre el documento en memoria y el baseline de HEAD.
// Reglas:
//   - recorte de prefijo/sufijo;
//   - bloques puros de inserción/borrado;
//   - LCS con desempate fijo para el resto;
//   - emparejamiento determinista de reemplazos;
//   - límites con fallback conservador.
// ---------------------------------------------------------------------------

struct GitDiffLimits {
    // Presupuesto aproximado por lado (contenido + separadores),
    // tanto para el baseline como para el documento actual. 
    // Se conserva el nombre histórico.
    size_t maxBaselineBytes = 2 * 1024 * 1024;
    int maxLines = 100000;
    int64_t maxCells = 4000000;
    int maxEditDistance = 4000;
};

GitMarks buildGitMarks(const std::vector<std::string>& currentLines,
                       const std::vector<std::string>& baselineLines,
                       bool hasBaseline, bool tracked, uint64_t epoch, 
                       const GitDiffLimits& limits = {});
