#include "app/GitMarksBuilder.h"

#include <algorithm>
#include <cstdint>

namespace {

bool isEffectivelyEmpty(const std::vector<std::string>& lines) {
    return lines.empty() || (lines.size() == 1 && lines.front().empty());
}

// Coste aproximado en bytes del modelo de líneas (contenido + separador).
// Se detiene en cuanto supera `limit`: para rechazar un diff demasiado grande
// no hace falta recorrer ni sumar el resto del archivo.
bool exceedsByteBudget(const std::vector<std::string>& lines, size_t limit) {
    size_t total = 0;
    for (const auto& line : lines) {
        total += line.size() + 1;
        if (total > limit) return true;
    }
    return false;
}

} // namespace

GitMarks buildGitMarks(const std::vector<std::string>& currentLines,
                       const std::vector<std::string>& baselineLines,
                       bool hasBaseline, bool tracked, uint64_t epoch,
                       const GitDiffLimits& limits) {
    GitMarks marks;
    marks.tracked = tracked;
    marks.epoch = epoch;
    marks.lines.assign(currentLines.size(), GitLineMark::None);
    marks.deletionBefore.assign(currentLines.size() + 1, 0);
    if (!tracked) return marks;

    // Los límites de líneas y celdas no acotan líneas individuales enormes.
    // Aplicar el presupuesto de bytes por lado antes de recortar o reservar la
    // matriz LCS. El documento ya está acotado por el Editor antes de copiarlo;
    // aquí se protege también la entrada directa del builder y el baseline.
    if (exceedsByteBudget(currentLines, limits.maxBaselineBytes) ||
        (hasBaseline && exceedsByteBudget(baselineLines, limits.maxBaselineBytes)))
        return marks;

    static const std::vector<std::string> kEmpty;
    const bool baseEmpty = !hasBaseline || isEffectivelyEmpty(baselineLines);
    const bool curEmpty = isEffectivelyEmpty(currentLines);
    const std::vector<std::string>& A = baseEmpty ? kEmpty : baselineLines;
    const std::vector<std::string>& B = curEmpty ? kEmpty : currentLines;

    if (A.size() + B.size() > static_cast<size_t>(std::max(0, limits.maxLines)))
        return marks;

    // Recorte de prefijo/sufijo iguales.
    size_t a0 = 0, b0 = 0, a1 = A.size(), b1 = B.size();
    while (a0 < a1 && b0 < b1 && A[a0] == B[b0]) {
        ++a0;
        ++b0;
    }
    while (a1 > a0 && b1 > b0 && A[a1 - 1] == B[b1 - 1]) {
        --a1;
        --b1;
    }

    const size_t nA = a1 - a0;
    const size_t nB = b1 - b0;

    if (nA == 0 && nB == 0) 
        return marks;

    // Bloques puros.
    if (nA == 0) {
        for (size_t j = 0; j < nB; ++j)
            marks.lines[b0 + j] = GitLineMark::Added;
    } else if (nB == 0) {
        marks.deletionBefore[b0] = 1;
    } else {
        const int64_t cells = static_cast<int64_t>(nA) * static_cast<int64_t>(nB);
        bool fallback = cells > limits.maxCells;

        if (!fallback) {
            const size_t stride = nB + 1;
            std::vector<int32_t> lcs((nA + 1) * stride, 0);
            for (size_t i = nA; i-- > 0;) {
                for (size_t j = nB; j-- > 0;) {
                    if (A[a0 + i] == B[b0 + j]) {
                        lcs[i * stride + j] = static_cast<int32_t>(
                            1 + lcs[(i + 1) * stride + (j + 1)]);
                    } else {
                        const int32_t down = lcs[(i + 1) * stride + j];
                        const int32_t right = lcs[i * stride + (j + 1)];
                        lcs[i * stride + j] = std::max(down, right);
                    }
                }
            }
            const int64_t common = lcs[0];
            const int64_t editDistance =
                (static_cast<int64_t>(nA) - common) +
                (static_cast<int64_t>(nB) - common);
            if (editDistance > limits.maxEditDistance) {
                fallback = true;
            } else {
                // 3. Recorrido con desempate fijo: ante empate se avanza A
                //    (borrado) siempre del mismo lado.
                size_t i = 0, j = 0;
                while (i < nA || j < nB) {
                    if (i < nA && j < nB && A[a0 + i] == B[b0 + j]) {
                        ++i;
                        ++j;
                        continue;
                    }
                    const size_t blockStart = j;
                    size_t deleted = 0, inserted = 0;
                    while (i < nA || j < nB) {
                        if (i < nA && j < nB && A[a0 + i] == B[b0 + j])
                            break;
                        const bool advanceA =
                            j >= nB ||
                            (i < nA &&
                             lcs[(i + 1) * stride + j] >=
                                 lcs[i * stride + (j + 1)]);
                        if (advanceA) {
                            ++i;
                            ++deleted;
                        } else {
                            ++j;
                            ++inserted;
                        }
                    }
                    const size_t paired = std::min(deleted, inserted);
                    for (size_t k = 0; k < paired; ++k)
                        marks.lines[b0 + blockStart + k] =
                            GitLineMark::Modified;
                    for (size_t k = paired; k < inserted; ++k)
                        marks.lines[b0 + blockStart + k] =
                            GitLineMark::Added;
                    if (deleted > inserted)
                        marks.deletionBefore[b0 + blockStart + inserted] = 1;
                }
            }
        }

        if (fallback) {
            for (size_t k = 0; k < nB; ++k)
                marks.lines[b0 + k] = GitLineMark::Modified;
            if (nA > nB) marks.deletionBefore[b0 + nB] = 1;
        }
    }

    for (auto m : marks.lines) {
        if (m != GitLineMark::None) {
            marks.hasChanges = true;
            break;
        }
    }
    if (!marks.hasChanges) {
        for (auto d : marks.deletionBefore) {
            if (d) {
                marks.hasChanges = true;
                break;
            }
        }
    }
    return marks;
}
