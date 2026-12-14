#include "rendering/tty/TtyEncoder.h"

#include <algorithm>

#include "rendering/tty/TtyChrome.h"

const std::string& TtyEncoder::ansiFor(StyleRole role) const {
    return themeAnsiFor(theme_, role);
}

// NOTA: la política de fondos (qué familia toca a cada rol en la línea
// actual) vive una sola vez en rendering/Style.h::rowBgKindFor y el mapeo
// rol/familia -> color en rendering/Theme.h. Estas ramas solo deciden cómo
// emitir cada rol; el test de paridad TTY↔GUI congela que ambas coinciden.

std::string TtyEncoder::encodeRow(const StyledRow& row) const {
    std::string out;
    size_t est = 4;
    for (const auto& seg : row.segs) est += seg.text.size() + 16;
    out.reserve(est);
    appendRow(out, row);
    return out;
}

void TtyEncoder::appendClearLine(std::string& out) const { out += "\x1b[K"; }

void TtyEncoder::appendRow(std::string& out, const StyledRow& row) const {
    const TtyTheme& T = theme_;
    out += "\x1b[K";
    for (const auto& seg : row.segs) {
        const std::string& st = ansiFor(seg.role);
        switch (seg.role) {
            case StyleRole::Default:
            case StyleRole::GutterBlank:
                out += seg.text; // sin estilo (viejo camino plano)
                break;
            case StyleRole::Gutter:
            case StyleRole::GutterCurrent:
            case StyleRole::Marker:
            case StyleRole::CurrentLine:
            case StyleRole::Selection:
            case StyleRole::BracketMatch:
            case StyleRole::ListSelected:
                out += st;
                out += seg.text;
                out += T.reset;
                break;
            case StyleRole::GitAdded:
            case StyleRole::GitModified:
            case StyleRole::GitDeleted: {
                // Barra fina ▏ (U+258F) y triángulo ▼ (U+25BC). El texto del
                // segmento es la celda placeholder; el glifo lo decide el rol.
                if (row.isCurrentLine) out += T.currentLine;
                if (!st.empty()) out += st;
                if (seg.role == StyleRole::GitDeleted)
                    out += "\xE2\x96\xBC";
                else
                    out += "\xE2\x96\x8F";
                out += T.reset;
                break;
            }
            default:
                if (isSyntaxRole(seg.role)) {
                    if (row.isCurrentLine) {
                        out += T.currentLine;
                        if (!st.empty()) out += st;
                        out += seg.text;
                        out += T.reset;
                    } else {
                        if (!st.empty()) out += st;
                        out += seg.text;
                        if (!st.empty()) out += T.reset;
                    }
                } else {
                    out += st;
                    out += seg.text;
                    out += T.reset;
                }
                break;
        }
    }
}

std::string TtyEncoder::encodeChrome(const Rect& area,
                                     const ChromeData& data,
                                     StyleRole accent) const {
    std::string out;
    appendChrome(out, area, data, accent);
    return out;
}

void TtyEncoder::appendChrome(std::string& out, const Rect& area,
                              const ChromeData& data,
                              StyleRole accent) const {
    TtyChrome bar;
    bar.setTheme(theme_);
    // Camino caliente: escritura directa sobre `out`, sin el string
    // intermedio del viejo `out += bar.render(...)`.
    bar.append(out, area, data, accent);
}

std::string TtyEncoder::encodeFrame(const Frame& f) const {
    std::string out;
    appendFrame(out, f);
    return out;
}

void TtyEncoder::appendFrame(std::string& out, const Frame& f) const {
    // Una sola reserva para todo el frame (camino caliente): filas
    // (contenido + ANSI) + barra + cursor. Evita el regrowth del viejo
    // `out` tanto como el de una fila por string intermedio.
    size_t est = 64 + theme_.background.size() + theme_.foreground.size();
    const size_t rowEst =
        static_cast<size_t>(std::max(0, f.layout.content.width)) + 96;
    est += f.contentRows.size() * rowEst + 1024;
    out.reserve(out.size() + est);
    beginFrame(out);
    for (const auto& row : f.contentRows) {
        appendRow(out, row);
        out += "\r\n";
    }
    appendChrome(out, f.layout.chrome, f.chrome, f.statusAccent);
    // Contrato visual: visible==false -> cell invalida, no pintar cursor.
    // Cubre Busqueda y cursor fuera del viewport (rueda con
    // suppressScrollToCursor_): se deja oculto (beginFrame hizo hide).
    if (!f.cursor.visible) return;
    // FrameCursor.cell es 0-based; CUP es 1-based ANSI: el +1 vive acá.
    moveCursorTo(out, f.cursor.cell);
    setCursorStyle(out, f.cursor.shape);
    endFrame(out);
}

void TtyEncoder::moveCursorTo(std::string& out, CellPos cell) const {
    moveCursorToRaw(out, cell.row + 1, cell.col + 1);
}

void TtyEncoder::moveCursorToRaw(std::string& out, int row, int col) const {
    out += "\x1b[";
    out += std::to_string(row);
    out += ";";
    out += std::to_string(col);
    out += "H";
}

void TtyEncoder::hideCursor(std::string& out) const { out += "\x1b[?25l"; }
void TtyEncoder::showCursor(std::string& out) const { out += "\x1b[?25h"; }
void TtyEncoder::setCursorStyle(std::string& out, FrameCursorShape shape) const {
    if (shape == FrameCursorShape::Bar) out += "\x1b[1 q";
    else out += "\x1b[2 q";
}

void TtyEncoder::beginFrame(std::string& out) const {
    hideCursor(out);
    if (!theme_.background.empty()) out += theme_.background;
    if (!theme_.foreground.empty()) out += theme_.foreground;
    out += "\x1b[2J";
    out += "\x1b[H";
}

void TtyEncoder::endFrame(std::string& out) const {
    showCursor(out);
}
