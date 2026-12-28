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

// ---- Política del StatusBar (bloque izquierdo): sin topes fijos ----
// No existe un tope fijo por segmento (ni nombre, ni ruta, ni rama):
// la ÚNICA cota es el ancho real de la barra (`budget` que recibe layoutStatusLeft). 
// El reparto es:
//   1. nombre (+[*]): SIEMPRE completo;
//   2. estado (modo): SIEMPRE completo;
//   3. rama git: entera si cabe (si no, truncada desde el final, icono al frente);
//   4. bloque derecho (% y fila,columna): lo reserva el backend antes de llamar (lo descuenta de `budget`);
//   5. ruta: TODO lo que sobra (truncada desde el frente con "..." si excede)
// El orden de DISPLAY no cambia (nombre - ruta - rama - estado);
inline constexpr std::string_view kStatusSeparator = " - ";
inline constexpr std::string_view kStatusModifiedMarker = " [*]";

// Ícono git delante de la rama: 
// glifo powerline de rama U+E0A0 (Nerd Font).
// Lo antepone layoutStatusLeft() SOLO cuando hay rama (archivo bajo git);
// sin rama la composición histórica queda intacta.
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

// Construye el bloque izquierdo con asignación calculada DEL PRESUPUESTO
// REAL (no con topes fijos por segmento). Orden de reserva, de mayor a menor
// prioridad:
//   nombre (+[*]) > estado > rama git > [bloque derecho] > ruta
// - nombre y estado se piden SIEMPRE completos (solo ceden en un presupuesto
//   degenerado: terminal demasiado angosto para nombre+estado+[*]).
// - la rama git se muestra entera si cabe; si no, se trunca desde el final
//   conservando el ícono al frente (nunca se parte el ícono).
// - la ruta es lo ÚLTIMO que se pide: se queda con TODO lo que sobra (su
//   tope es lo que queda del ancho, no un valor arbitrario) y, si excede, se
//   trunca desde el frente con "..." para conservar el final (el componente
//   más profundo es el que identifica al archivo/directorio).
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

    // Nombre COMPLETO: sin tope fijo. Solo cede en el caso degenerado de
    // terminal demasiado angosto (más abajo).
    std::string name = rawName;
    if (name.empty()) name = "[sin nombre]";

    // La rama viaja con su ícono git (política de ChromeLayout, no de los
    // backends): "ícono + espacio + nombre", COMPLETA. El ícono queda al
    // frente, así que el truncado por presupuesto (solo si no cabe entera)
    // come el final del nombre y nunca parte el ícono. Sin rama (archivo
    // fuera de git) no hay ícono: la composición histórica queda intacta.
    std::string branch;
    if (!rawBranch.empty())
        branch = std::string(kStatusBranchIcon) + " " + rawBranch;

    std::string path = rawPath;

    // Estado SIEMPRE completo: se reserva entero junto a su separador.
    int markerW = modified ? colCount(kStatusModifiedMarker) : 0;
    int statusW = colCount(status);
    int sepW = colCount(kStatusSeparator);
    int partsBudget = budget - statusW - sepW;
    if (budget <= statusW || partsBudget <= 0)
        return {"", "", "", utf8::truncate(status, budget), false, false, true};

    // Caso degenerado: ni nombre+[*]+estado+separador caben. El estado se protege
    // el nombre cede (con [*] entero si entra, si no sin marcador).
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

    // Presupuesto restante tras nombre (+[*]) y estado. La rama git tiene
    // más prioridad que la ruta: se le asigna primero (entera si cabe; si
    // no, lo que quede de este remanente, truncada desde el final).
    int rem = partsBudget - effectiveNameW;
    std::string keptBranch;
    if (!branch.empty() && rem > sepW) {
        int branchBudget = std::min(colCount(branch), rem - sepW);
        if (branchBudget > 0) {
            keptBranch = utf8::truncate(branch, branchBudget);
            rem -= sepW + colCount(keptBranch);
        }
    }

    // Ruta: TODO lo que sobra (sin tope fijo). Si excede, se trunca desde el
    // frente ("..." al inicio) para conservar el final: el componente más
    // profundo es el que identifica al archivo/directorio navegado.
    std::string keptPath;
    if (!path.empty() && rem > sepW) {
        int pathBudget = rem - sepW;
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
