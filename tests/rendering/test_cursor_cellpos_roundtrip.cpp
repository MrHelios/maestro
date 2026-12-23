// Este archivo cierra el lazo CellPos -> CUP -> SGR -> CellPos y 
// fija los bordes del resolver de cursor (viewport, columna visible y UTF-8/tabs).
//
// Casos del plan:
//   - CUP directo en bordes (0,0) y (79,23)       -> 1-based exacto
//   - primera fila visible / última fila visible  -> fila visual 0 / h-1
//   - columna no-cero                             -> +N columnas visuales
//   - resolver acuerda con Frame                  -> misma celda y visible
//   - borde derecho (colHi)                       -> colHi entra; colHi+1 no
//   - columna visual siempre en inicio de celda   -> UTF-8 ancho + tabs
//   - cursor fuera del viewport                   -> no se pinta
//
// Invariantes de todos los casos:
//   - CellPos es 0-based y CUP 1-based: moveCursorTo suma +1 en fila y columna; 
//     decodeMouseSgr resta el mismo +1 (roundtrip exacto).
//   - editorCursorPos y Frame.cursor usan la MISMA celda; 
//     si una es válida la otra también, y fuera del viewport ambas quedan invisibles.
//   - colHi = content.width - 1 (con left=0); una columna más no es visible
//   - toda columna visual del cursor cae en inicio de celda
//   - un cursor no visible no emite la secuencia de mostrar cursor.

#include <algorithm>
#include <string>
#include <vector>

#include "test_framework.h"

#include "app/ChromePresentation.h"
#include "app/EditorState.h"
#include "app/Message.h"
#include "base/utf8.h"
#include "document/Cursor.h"
#include "document/Document.h"
#include "layout/Viewport.h"
#include "platform/CellPos.h"
#include "platform/InputEvent.h"
#include "platform/tty/TtyMouse.h"
#include "rendering/frame/Frame.h"
#include "rendering/frame/FrameBuilder.h"
#include "rendering/tty/TtyEncoder.h"

namespace {

// CUP: Cursor Position
// Busca y extrae la última secuencia CUP ("\x1b[{Y};{X}H") del buffer.
// Devuelve la fila y columna en formato 1-based.
// Retorna false si no encuentra una secuencia válida o si sus coordenadas
// no pueden convertirse a enteros positivos.
bool lastCup(const std::string& out, int& row1, int& col1) {
    // Busca el último 'H', que marca el final de una secuencia CUP.
    const std::size_t h = out.rfind('H');
    if (h == std::string::npos)
        return false;

    // Busca el inicio de la secuencia de escape correspondiente.
    const std::size_t e = out.rfind("\x1b[", h);
    if (e == std::string::npos)
        return false;

    // Busca el separador entre la fila (Y) y la columna (X).
    const std::size_t semi = out.find(';', e);
    if (semi == std::string::npos || semi > h)
        return false;

    try {
        // Extrae y convierte la fila (Y) y la columna (X).
        row1 = std::stoi(out.substr(e + 2, semi - e - 2));
        col1 = std::stoi(out.substr(semi + 1, h - semi - 1));
    } catch (const std::exception&) {
        // Alguno de los valores no contiene un entero válido.
        return false;
    }

    // Las coordenadas CUP son 1-based: ambas deben ser positivas.
    return row1 >= 1 && col1 >= 1;
}

// Vuelta completa: celda -> CUP -> SGR press -> celda.
// Devuevle la celda decodificada y exige paridad CUP == cell+1 en el camino.
CellPos roundtrip(CellPos cell) {
    TtyEncoder enc;
    std::string out;
    enc.moveCursorTo(out, cell);
    int row1 = 0, col1 = 0;
    CHECK(lastCup(out, row1, col1));
    CHECK_EQ(row1, cell.row + 1);
    CHECK_EQ(col1, cell.col + 1);

    // Mismo 1-based por el camino inverso (press, sin modificadores).
    const std::string sgr = "[<0;" + std::to_string(col1) + ";" + std::to_string(row1) + "M";
    InputEvent e;
    CellPos back;
    CHECK(decodeMouseSgr(sgr, e, back));
    CHECK(e.type == InputEventType::MousePress);
    CHECK(e.cell == back);
    return back;
}

}  // namespace

// CUP directo: CellPos 0-based -> secuencia CUP 1-based.
// Los dos extremos del área (0,0) y (79,23) deben sumar exactamente +1.
TEST(cursor_cellpos_cup_directo_bordes) {
    TtyEncoder enc;
    std::string out;
    enc.moveCursorTo(out, CellPos(0, 0));
    CHECK_EQ(out, std::string("\x1b[1;1H"));

    out.clear();
    enc.moveCursorTo(out, CellPos(79, 23));
    CHECK_EQ(out, std::string("\x1b[24;80H"));
}

// El cursor ubicado en la primera fila del viewport se resuelve
// en la fila visual 0 y la posición puede convertirse de ida y vuelta.
TEST(cursor_cellpos_roundtrip_primera_fila_visible) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i)
        v.push_back("line " + std::to_string(1000 + i));
    doc.restore(v);

    FrameBuilder b;
    Viewport vp;
    vp.top = 20;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;

    Cursor cur;
    cur.line = 20;
    cur.col = 0;

    CellPos cell;
    CHECK(b.editorCursorPos(doc, cur, vp, cell));
    CHECK(cell.valid());
    CHECK_EQ(cell.row, 0);
    CHECK(roundtrip(cell) == cell);
}

// El cursor ubicado en la última fila visible se resuelve
// en la última fila del viewport.
TEST(cursor_cellpos_roundtrip_ultima_fila_visible) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i)
        v.push_back("line " + std::to_string(1000 + i));
    doc.restore(v);

    FrameBuilder b;
    const int h = 10;
    Viewport vp;
    vp.top = 20;
    vp.left = 0;
    vp.height = h;
    vp.width = 80;

    Cursor cur;
    cur.line = 20 + h - 1;
    cur.col = 0;

    CellPos cell;
    CHECK(b.editorCursorPos(doc, cur, vp, cell));
    CHECK(cell.valid());
    CHECK_EQ(cell.row, h - 1);
    CHECK(roundtrip(cell) == cell);
}

// La posición horizontal del cursor aumenta según su columna,
// independientemente del ancho del gutter.
TEST(cursor_cellpos_columna_desplaza_posicion_horizontal) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i)
        v.push_back("line " + std::to_string(1000 + i));
    doc.restore(v);

    FrameBuilder b;
    Viewport vp;
    vp.top = 20;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;
    Cursor cur0;
    cur0.line = 20;
    cur0.col = 0;
    CellPos c0;
    CHECK(b.editorCursorPos(doc, cur0, vp, c0));
    CHECK(c0.valid());

    Cursor cur;
    cur.line = 20;
    cur.col = 3;

    CellPos cell;
    CHECK(b.editorCursorPos(doc, cur, vp, cell));
    CHECK(cell.valid());
    CHECK_EQ(cell.col, c0.col + 3);
    CHECK(roundtrip(cell) == cell);
}

// El resolver del cursor y buildFrame deben acordar la misma celda:
// si editorCursorPos da una celda válida, Frame.cursor es visible y la
// usa tal cual (no la recalcula por otro camino).
TEST(cursor_cellpos_resolver_acuerda_con_frame) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i)
        v.push_back("line " + std::to_string(1000 + i));
    doc.restore(v);

    FrameBuilder b;
    Viewport vp;
    vp.top = 20;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;
    Cursor cur;
    cur.line = 25;
    cur.col = 2;
    CellPos cell;
    CHECK(b.editorCursorPos(doc, cur, vp, cell));

    Frame f = b.buildFrame(doc, cur, vp, "t", false,
                           makeChromeRequest("", State::Navegacion), std::nullopt);
    CHECK(f.cursor.visible);
    CHECK(f.cursor.cell == cell);
    CHECK(roundtrip(f.cursor.cell) == cell);
}

// Última columna visible (colHi) -> true; una más -> false.
// Es el borde donde viven los off-by-one (colHi = width-1 con left=0).
TEST(cursor_cellpos_borde_derecho_resolver) {
    Document doc;
    std::vector<std::string> v;
    v.push_back(std::string(300, 'x'));
    for (int i = 1; i < 100; ++i) 
        v.push_back("line " + std::to_string(i));
    doc.restore(v);

    FrameBuilder b;
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;

    const auto g = b.editorGeometry(doc, vp);
    const int lastC = g.layout.content.width - 1 - g.gutterW;
    CHECK(lastC > 0);
    CHECK(lastC + 1 < static_cast<int>(v[0].size()));

    Cursor cur;
    cur.line = 0;
    cur.col = lastC;
    CellPos cell;
    CHECK(b.editorCursorPos(doc, cur, vp, cell));
    CHECK_EQ(cell.row, 0);
    CHECK_EQ(cell.col, vp.width - 1);  // colHi exacto
    CHECK(roundtrip(cell) == cell);

    cur.col = lastC + 1;
    CellPos invalid;
    CHECK(!b.editorCursorPos(doc, cur, vp, invalid));
    CHECK(!invalid.valid());
}

// Invariancia que sostiene al cursor Block GUI:
// la columna visual del cursor siempre cae en inicio de celda, nunca en la segunda mitad de
// un carácter ancho ni en el interior de una expansión de tab.
// @later: este test puede mejorarse, muy confuso.
TEST(cursor_visual_siempre_en_inicio_de_celda) {
    const std::string line = std::string("a\xe6\xbc\xa2") + "\tb" + std::string("\xe4\xb8\xad") + "x";
    const int n = static_cast<int>(line.size());

    // Inicios de celda visuales con la misma expansión de tab que el pintor.
    std::vector<int> starts;
    int col = 0, i = 0;
    starts.push_back(0);
    while (i < n) {
        if (line[i] == '\t') {
            col += utf8::TAB_WIDTH - (col % utf8::TAB_WIDTH);
            ++i;
        } else {
            int w = utf8::cellWidth(line, i, n);
            if (w <= 0) w = 1;
            int len = utf8::cellLen(line, i, n);
            if (len <= 0) len = 1;
            col += w;
            i += len;
        }
        starts.push_back(col);
    }
    // La línea tiene segundas mitades e interiores de tab reales
    // (2 y 6 no son inicios; el tab interior tampoco)
    CHECK(std::find(starts.begin(), starts.end(), 2) == starts.end());
    CHECK(std::find(starts.begin(), starts.end(), 6) == starts.end());

    auto isStart = [&](int v) {
        return std::find(starts.begin(), starts.end(), v) != starts.end();
    };

    // Ida (teclado/programa): todo byte resuelve a inicio de celda.
    Cursor cur;
    cur.line = 0;
    for (int b = 0; b <= n; ++b) {
        cur.col = b;
        CHECK(isStart(cur.visualColumn(line)));
    }

    // Vuelta (mouse): todo target visual mapea a byte alineado...
    const int totalW = starts.back();
    for (int t = 0; t <= totalW + 1; ++t) {
        const int byte = utf8::byteForColumn(line, t);
        CHECK(byte == n || utf8::isCellStart(line, byte));
        // ...cuya columna visual vuelve a ser inicio de celda.
        cur.col = byte;
        CHECK(isStart(cur.visualColumn(line)));
    }

    // El resolver del cursor GUI consume esta misma columna (+ gutter).
    Document doc;
    doc.restore({line});
    FrameBuilder b;
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 5;
    vp.width = 80;
    const auto g = b.editorGeometry(doc, vp);
    for (int byte = 0; byte <= n; ++byte) {
        Cursor c;
        c.line = 0;
        c.col = byte;
        CellPos cell;
        if (!b.editorCursorPos(doc, c, vp, g, cell))
            continue;
        CHECK(isStart(cell.col - g.layout.content.col - g.gutterW));
    }
}

// Fuera del viewport: editorCursorPos devuelve false con celda inválida,
// buildFrame deja Frame.cursor invisible y el encoder no emite la
// secuencia de mostrar cursor.
TEST(cursor_cellpos_fuera_de_viewport_no_pinta) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i)
        v.push_back("line " + std::to_string(1000 + i));
    doc.restore(v);

    FrameBuilder b;
    Viewport vp;
    vp.top = 17;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;
    Cursor cur;
    cur.line = 29;  // debajo del viewport (caso rueda)
    cur.col = 0;
    CellPos cell;
    CHECK(!b.editorCursorPos(doc, cur, vp, cell));
    CHECK(!cell.valid());

    auto chrome = makeChromeRequest("", State::Navegacion);
    Frame f = b.buildFrame(doc, cur, vp, "t", false, chrome, std::nullopt);
    CHECK(!f.cursor.visible);

    TtyEncoder enc;
    const std::string out = enc.encodeFrame(f);
    CHECK(out.find("\x1b[?25h") == std::string::npos);
    CHECK(out.find(" q") == std::string::npos);
}
