#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "helpers/test_render_utils.h"

#include "rendering/tty/TtyRenderer.h"
#include "rendering/tty/TtyTheme.h"
#include "app/Editor.h"
#include "app/ChromePresentation.h"
#include "base/utf8.h"
#include "layout/Gutter.h"

// Secuencias ANSI usadas por el renderer. Se usan como literales pegados
// (`ANSI_INV "texto"`), por eso quedan como macros y no como constexpr.
#define ANSI_INV   "\x1b[38;2;255;255;255m\x1b[48;2;95;95;135m"       // seleccion (kSelectionStyle)
#define ANSI_RESET "\x1b[0m\x1b[48;2;18;19;20m\x1b[38;2;212;212;212m" // reset + fondo dark #121314 (kDarkReset)

namespace renderertest {

using testutil::stripAnsi;
using testutil::validUtf8;

// Monta un frame con el contenido dado y devuelve la secuencia ANSI.
// `sel` opcional; si es std::nullopt, sin seleccion.
inline std::string frame(const std::vector<std::string>& lines, const std::optional<Selection>& sel) {
    Document doc;
    doc.restore(lines);

    Viewport viewport;
    viewport.top = 0;
    viewport.height = static_cast<int>(lines.size()) + 1;
    viewport.width = 200;

    Cursor cursor;
    cursor.line = 0;
    cursor.col = 0;

    TtyRenderer r;
    return r.buildScreen(doc, cursor, viewport, "test.txt", false, makeChromeRequest("", State::Navegacion), sel);
}

inline Selection selAt(Position a, Position p) {
    Selection s;
    s.anchor = a;
    s.position = p;
    return s;
}

// Monta un frame de una unica linea con el cursor en `byteCol`
// (offset de BYTES, como lo modela Document/Cursor)
// y devuelve la secuencia ANSI.
inline std::string curFrame(const std::string& line, int byteCol) {
    Document doc;
    doc.restore({line});

    Viewport viewport;
    viewport.top = 0;
    viewport.height = 1;
    viewport.width = 200;

    Cursor cursor;
    cursor.line = 0;
    cursor.col = byteCol;

    TtyRenderer r;
    return r.buildScreen(doc, cursor, viewport, "test.txt", false, makeChromeRequest("", State::Navegacion), std::nullopt);
}

// Extrae la columna VISUAL del texto a la que el renderer mueve el cursor al final del frame.
// La secuencia es "\x1b[<fila>;<col>H" (fila 1 en un frame de una sola linea);
// de esa columna de terminal se resta el gutter de numeros de linea (3 para un frame de 1 linea),
// porque el texto ya no arranca en la columna 1 de la terminal. Devuelve -1 si no la encuentra.
inline int cursorVisibleCol(const std::string& frame) {
    size_t pos = frame.rfind("\x1b[1;");
    if (pos == std::string::npos) return -1;

    size_t end = frame.find('H', pos);
    if (end == std::string::npos) return -1;

    int terminalCol = std::stoi(frame.substr(pos + 4, end - pos - 4));
    // Los frames medidos aqui usan viewport.width = 200 (frame(),
    // curFrame(), selCurFrame()): ese es el ancho real que corresponde.
    return terminalCol - gutterWidth(1, 200);
}

// Fila del documento (la primera, antes del primer \r\n)
// ya sin ANSI y con  el gutter de numeros de linea restado.
// `lineCount` es el numero de lineas del documento con que se (re)calcula el ancho del gutter.
inline std::string rowText(const std::string& frame, int lineCount) {
    std::string plain = stripAnsi(frame);
    size_t nl = plain.find("\r\n");
    if (nl == std::string::npos) 
        nl = plain.size();
    std::string row = plain.substr(0, nl);
    int gw = gutterWidth(lineCount, static_cast<int>(row.size()));
    row.erase(0, std::min(gw, static_cast<int>(row.size())));
    return row;
}

// Renderiza la fila de un documento de 2 lineas
// (el cursor va en la linea 2, asi la fila probada no lleva resaltado de "fila actual")
// con `cols` columnas de ANCHO DE TEXTO (el gutter se resta del viewport)
// y devuelve solo el TEXTO visible, sin ANSI y sin el gutter.
inline std::string textRow(const std::string& line, int cols) {
    Document doc; doc.restore({line, ""});
    Viewport vp; vp.top = 0; vp.height = 1; vp.width = cols;
    while (vp.width - gutterWidth(2, vp.width) != cols)
        vp.width = cols + gutterWidth(2, vp.width);

    Cursor cur; cur.line = 1; cur.col = 0;
    TtyRenderer r;
    std::string f = r.buildScreen(doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion), std::nullopt);
    return rowText(f, 2);
}

// Seleccion de texto UTF-8: los offsets de bytes del `Selection`
// (anchor/position.col) se traducen a COLUMNAS VISUALES antes de pintar,
// de forma que el bloque en video inverso sea exactamente el caracter
// (o grupo de caracteres) pedido, sin partir ningun multibyte.
inline constexpr const char* cafe  = "caf\xc3\xa9";
inline constexpr const char* dash  = "abc\xe2\x80\x94" "def";
inline constexpr const char* emoji = "abc\xf0\x9f\x98\x80" "def";

// "abcédef": a b c é d e f  (é = \xc3\xa9). 7 cols, 8 bytes.
// "éde" ocupa los bytes [3,7) y las columnas visuales 3..6.
inline constexpr const char* abcedef = "abc\xc3\xa9" "def";

// barra de estado de dos filas
// Monta un frame solo con la barra de estado, controlando la ruta,
// el estado de guardado, el estado de la maquina de estados, el mensaje y el ancho de la terminal.
// El documento es una unica linea vacia.
inline std::string barFrame(const std::string& file, bool modified,
                            const std::string& msg, State state, int width,
                            const std::string& branch = {}) {
    Document doc;
    doc.restore({""});
    Viewport v;
    v.top = 0;
    v.height = 1;
    v.width = width;
    Cursor c;
    c.line = 0;
    c.col = 0;
    TtyRenderer r;
    return r.buildScreen(doc, c, v, file, modified, makeChromeRequest(msg, state, branch), std::nullopt);
}

// Anchura VISIBLE de la fila de la barra de estado
// (la 2da fila, tras la unica fila de documento del frame armado con barFrame).
// Las filas estan separadas por \r\n; la barra es la segunda.
inline int barVisibleCols(const std::string& frame) {
    std::string plain = stripAnsi(frame);
    size_t start = plain.find("\r\n");
    if (start == std::string::npos) {
        int col = 0;
        for (unsigned char c : plain) if ((c & 0xC0) != 0x80) col++;
        return col;
    }

    size_t end = plain.find('\r', start + 2);
    std::string bar = plain.substr(start + 2, end - start - 2);
    int col = 0;
    for (unsigned char c : bar) if ((c & 0xC0) != 0x80) col++;
    return col;
}

// Caracteres UTF-8 CONSECUTIVOS (sin ASCII que separe): "éééé", "😀😀😀" y "———". 
// Cada caracter es un bloque multibyte adyacente al otro,
// lo que delata errores que un texto con contexto ASCII ("café") oculta.
struct Consecutive {
    const char* utf8; // bytes del caracter repetido
    int nchars;       // cuantos se repiten
    int nbytes;       // bytes de un caracter
};

inline constexpr Consecutive kConsecutive[] = {
    {"\xc3\xa9",         4, 2}, // é  x4
    {"\xf0\x9f\x98\x80", 3, 4}, // 😀 x3
    {"\xe2\x80\x94",     3, 3}, // —  x3
};

inline std::string repeatChar(const Consecutive& c, int count) {
    std::string out;
    for (int i = 0; i < count; ++i) 
        out += c.utf8;
    return out;
}

// textRow aislA el recorte a columnas del resaltado de "fila actual" y del gutter:
// estos tests solo verifican el truncado de columnas, no el resaltado ni la numeracion.
inline std::string renderRow(const std::string& line, int width) {
    return textRow(line, width);
}

// Mezcla EXTREMA de tamaños UTF-8: "aé—😀bé—😀c"
//   a     é    —     😀    b     é    —     😀    c
//   ASCII 2B    3B    4B    ASCII 2B    3B    4B    ASCII
// bytes: [0,1) [1,3) [3,6) [6,10)[10,11)[11,13)[13,16)[16,20)[20,21)
// cols:  0     1     2     3     4      5      6      7      8
// 21 bytes, 9 columnas visuales. Es el mejor delator de confusion
// byte/columna: cada caracter tiene un ancho distinto.
inline constexpr const char* kMix = "a\xc3\xa9\xe2\x80\x94\xf0\x9f\x98\x80"
                                    "b\xc3\xa9\xe2\x80\x94\xf0\x9f\x98\x80" 
                                    "c";

// Monta un frame de una unica linea con cursor en `byteCol` y una seleccion dada (ambos en ofset de bytes).
inline std::string selCurFrame(const std::string& line, int byteCol,
                               const std::optional<Selection>& sel) {
    Document doc;
    doc.restore({line});
    Viewport viewport;
    viewport.top = 0;
    viewport.height = 1;
    viewport.width = 200;
    Cursor cursor;
    cursor.line = 0;
    cursor.col = byteCol;
    TtyRenderer r;
    return r.buildScreen(doc, cursor, viewport, "test.txt", false, makeChromeRequest("", State::Navegacion), sel);
}

// Monta un frame de una unica linea con ancho y fila de cursor controlables.
inline std::string curRowFrame(const std::string& line, int width, int cursorLine,
                               const std::optional<Selection>& sel = std::nullopt) {
    Document doc; 
    doc.restore({line});
    Viewport vp; 
    vp.top = 0; 
    vp.height = 1; 
    vp.width = width;
    Cursor cur; cur.line = cursorLine; 
    cur.col = 0;
    TtyRenderer r;
    return r.buildScreen(doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion), sel);
}

// Fila `index` (0-based) del frame ya sin ANSI (con su gutter y contenido).
inline std::string plainRow(const std::string& frame, int index) {
    std::string plain = stripAnsi(frame);
    size_t start = 0;
    for (int i = 0; i < index; ++i) {
        size_t pos = plain.find("\r\n", start);
        if (pos == std::string::npos) 
            return "";
        start = pos + 2;
    }
    size_t end = plain.find("\r\n", start);
    if (end == std::string::npos) 
        end = plain.size();
    return plain.substr(start, end - start);
}

} // namespace renderertest
