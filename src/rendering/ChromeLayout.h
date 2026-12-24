#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

#include "base/utf8.h"
#include "rendering/RenderUtil.h"
#include "rendering/StatusBarData.h"

// ---------------------------------------------------------------------------
// ChromeLayout: política COMPARTIDA del StatusBar (zona pura, sin ANSI/RGB).
//
// Una sola implementación de la composición del bloque izquierdo
// (nombre/ruta/estado + [*]) y del bloque derecho (override o % + (fila,col))
// para los dos backends:
//
//   ChromeLayout (layout: fragmentos + presupuestos)
//       ├── TtyChrome  (presentación: fragmentos -> ANSI)
//       └── GuiChrome  (presentación: línea plana -> RGB)
//
// REGLA: ningún backend duplica topes ni presupuestos. Si cambia la política
// (topes, orden de sacrificio, pads), se cambia acá y ambos backends la
// heredan. El drift TTY/GUI queda bloqueado por el test de paridad
// (stripAnsi(TtyChrome) == guichrome::statusLine).
//
// No incluye nada de app/ (ver docs/architecture.md §6): solo tipos puros.
// ---------------------------------------------------------------------------

namespace chrome {

// ---- Topes fijos del StatusBar (bloque izquierdo) ----
inline constexpr int kStatusNameMax = 30;      // columnas máximas del nombre
inline constexpr int kStatusPathMax = 40;      // columnas máximas de la ruta
inline constexpr int kStatusBranchMax = 40;    // columnas máximas de la rama
                                               // (icono + espacio + nombre)
inline constexpr int kStatusNamePathMax = 60;  // tope combinado nombre + ruta
inline constexpr std::string_view kStatusSeparator = " - ";
inline constexpr std::string_view kStatusModifiedMarker = " [*]";

// Ícono git delante de la rama: glifo powerline de rama U+E0A0 (Nerd Font).
// Lo antepone layoutStatusLeft() SOLO cuando hay rama (archivo bajo git);
// sin rama la composición histórica queda intacta. Cuenta 1 columna visual
// (utf8::codepointWidth) y forma parte del presupuesto de kStatusBranchMax.
// Fuentes sin el glifo: la GUI lo degrada a un ícono de píxeles propio
// (paintBranchIconPixels en GuiRenderer.cpp) sin romper la grilla; el TTY no
// puede detectar la fuente del terminal, así que MAESTRO_BRANCH_ICON=plain
// lo reemplaza por ├ (U+251C) vía TtyTheme::statusBranchIconGlyph (1
// columna, mismo presupuesto).
inline constexpr std::string_view kStatusBranchIcon = "\xEE\x82\xA0";  // U+E0A0

// Codepoint de kStatusBranchIcon (U+E0A0). Lo consume el fallback de píxeles
// de la GUI cuando la fuente no trae el glifo, así la política del ícono
// (qué codepoints son íconos chrome) vive en un solo lugar.
inline constexpr char32_t kStatusBranchIconCp = U'\xE0A0';

// Fragmentos ya presupuestados del bloque izquierdo. `name`/`status`
// separados para que cada backend aplique su estilo (ANSI en TTY, RGB en
// GUI); el orden de emisión es siempre:
//   name [+marker si showMarker] [+sep+path] [+sep+branch] +sep+status
// o solo `status` si statusOnly.
// `branch` ya viene con el ícono git antepuesto (kStatusBranchIcon) cuando
// hay rama: los backends lo emiten tal cual, sin conocer el ícono.
struct StatusLeft {
    std::string name;
    std::string path;
    std::string branch;  // ícono + espacio + nombre; vacía si no hay rama
    std::string status;
    bool modified = false;
    bool showMarker = false;
    bool statusOnly = false;
};

// Construye el bloque izquierdo respetando los límites de nombre/ruta/rama y
// el presupuesto disponible. Prioridad de sacrificio:
//   estado > nombre > rama > ruta
// (la ruta se pierde primero, después la rama).
//
// CONTRATO DE ANCHO: garantiza que el bloque que el backend construya a
// partir de StatusLeft no supera `budget` columnas visibles.
inline StatusLeft layoutStatusLeft(const std::string& rawName,
                                   const std::string& rawPath,
                                   const std::string& rawBranch,
                                   const std::string& status, bool modified,
                                   int budget) {
    if (budget <= 0)
        return {"", "", "", utf8::truncate(status, 0), false, false, true};

    std::string name = rawName;
    if (name.empty()) name = "[sin nombre]";

    std::string path = rawPath;
    // La rama viaja con su ícono git (política de ChromeLayout, no de los
    // backends): "ícono + espacio + nombre", todo dentro de kStatusBranchMax.
    // El ícono queda al frente, así que el truncado por presupuesto come el
    // final del nombre y nunca parte el ícono. Sin rama (archivo fuera de
    // git) no hay ícono: la composición histórica queda intacta.
    std::string branch;
    if (!rawBranch.empty())
        branch = utf8::truncate(std::string(kStatusBranchIcon) + " " + rawBranch,
                                kStatusBranchMax);

    int markerW = modified ? colCount(kStatusModifiedMarker) : 0;
    int nameBudget = kStatusNameMax - markerW;
    name = utf8::truncate(name, nameBudget);
    if (colCount(path) > kStatusPathMax)
        path = utf8TruncateFront(path, kStatusPathMax);
    if (colCount(name) + markerW + colCount(path) > kStatusNamePathMax)
        path = utf8TruncateFront(
            path, std::max(0, kStatusNamePathMax - colCount(name) - markerW));

    int statusW = colCount(status);
    int sepW = colCount(kStatusSeparator);
    int partsBudget = budget - statusW - sepW;
    if (budget <= statusW || partsBudget <= 0)
        return {"", "", "", utf8::truncate(status, budget), false, false, true};

    int nameW = colCount(name);
    int effectiveNameW = nameW + markerW;
    if (effectiveNameW >= partsBudget) {
        if (modified) {
            if (partsBudget < markerW) {
                // Borde extremadamente angosto: no cabe [*] completo.
                name = utf8::truncate(name, partsBudget);
                return {name, "", "", status, true, false, false};
            }
            name = utf8::truncate(name, partsBudget - markerW);
            return {name, "", "", status, true, true, false};
        }
        name = utf8::truncate(name, partsBudget);
        return {name, "", "", status, false, false, false};
    }

    // Rama primero (mayor prioridad que la ruta).
    int rem = partsBudget - effectiveNameW;
    std::string keptBranch;
    if (!branch.empty() && rem > sepW) {
        int branchBudget = std::min(colCount(branch), rem - sepW);
        if (branchBudget > 0) {
            keptBranch = utf8::truncate(branch, branchBudget);
            rem -= sepW + colCount(keptBranch);
        }
    }

    // Ruta con lo que quede.
    std::string keptPath;
    if (!path.empty() && rem > sepW) {
        int pathBudget = std::min(colCount(path), rem - sepW);
        int combinedCap = std::max(0, kStatusNamePathMax - effectiveNameW);
        pathBudget = std::min(pathBudget, combinedCap);
        if (pathBudget > 0) keptPath = utf8TruncateFront(path, pathBudget);
    }

    return {name, keptPath, keptBranch, status, modified, modified, false};
}

// Bloque derecho del StatusBar: si hay un `right` explícito (pantallas sin
// documento: selector, explorador) se usa tal cual; si no, posición vertical
// del cursor como porcentaje (0% inicio, 100% final; una línea => 0%) y
// luego (fila,columna), anclado a la derecha.
inline std::string statusRightBlock(const StatusBarData& st) {
    if (!st.right.empty()) return st.right;
    const int pct = st.totalLines <= 1
                        ? 0
                        : (st.cursorLine * 100) / (st.totalLines - 1);
    return std::to_string(pct) + "% (" + std::to_string(st.cursorLine + 1) +
           "," + std::to_string(st.cursorCol + 1) + ")";
}

// Texto plano del bloque izquierdo en orden de emisión (sin pads ni fill).
// Es lo que TTY emite con ANSI entre fragmentos y lo que la GUI pinta como
// textura: la igualdad está congelada por el test de paridad.
inline std::string statusLeftPlainText(const StatusLeft& left) {
    if (left.statusOnly) return left.status;
    std::string out = left.name;
    if (left.showMarker) out.append(kStatusModifiedMarker.data(),
                                    kStatusModifiedMarker.size());
    if (!left.path.empty()) {
        out.append(kStatusSeparator.data(), kStatusSeparator.size());
        out += left.path;
    }
    if (!left.branch.empty()) {
        out.append(kStatusSeparator.data(), kStatusSeparator.size());
        out += left.branch;
    }
    out.append(kStatusSeparator.data(), kStatusSeparator.size());
    out += left.status;
    return out;
}

}  // namespace chrome
