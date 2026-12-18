#include <algorithm>
#include <climits>
#include <string>
#include <vector>

#include "test_framework.h"

#include "base/utf8.h"
#include "document/Document.h"
#include "document/Position.h"
#include "layout/SoftWrap.h"

namespace {

// Garantia que consume el render: byteBegin/byteEnd delimitan exactamente la
// fila visual, empiezan/terminan en celdas UTF-8 validas, son contiguos entre
// filas de la misma linea y columnBegin/columnEnd corresponden a esos bytes.
// Un rango no vacio (byteEnd > byteBegin) es la convencion que indica que los
// offsets vienen del indice y son utilizables.
void checkVisualRowByteGuarantee(const Document& doc,
                                 const softwrap::Index& idx,
                                 int& rows, int& continuations) {
    for (int lineIdx = 0; lineIdx < doc.lineCount(); ++lineIdx) {
        const std::string& line = doc.lineAt(lineIdx);
        const int n = static_cast<int>(line.size());
        const int totalCols = utf8::columnOf(line, n);

        CHECK(idx.coversLine(lineIdx));
        const int first = idx.firstRowOfLine(lineIdx);
        const int count = idx.rowsInLine(lineIdx);
        CHECK(first >= 0);
        CHECK(count >= 1);

        int prevEndByte = 0;
        int prevEndCol = 0;
        for (int k = 0; k < count; ++k) {
            const softwrap::VisualRow& vr = idx.rowAt(first + k);
            CHECK_EQ(vr.docLine, lineIdx);
            CHECK(vr.byteBegin >= 0);
            CHECK(vr.byteEnd >= vr.byteBegin);
            CHECK(vr.byteEnd <= n);
            CHECK(utf8::isCellStart(line, vr.byteBegin) || vr.byteBegin == n);
            CHECK(utf8::isCellStart(line, vr.byteEnd) || vr.byteEnd == n);
            CHECK_EQ(utf8::columnOf(line, vr.byteBegin), vr.columnBegin);
            CHECK_EQ(utf8::columnOf(line, vr.byteEnd), vr.columnEnd);
            CHECK_EQ(vr.firstOfLine, k == 0);
            CHECK_EQ(vr.lastOfLine, k == count - 1);

            if (k == 0) {
                CHECK_EQ(vr.byteBegin, 0);
                CHECK_EQ(vr.columnBegin, 0);
            } else {
                CHECK_EQ(vr.byteBegin, prevEndByte);
                CHECK_EQ(vr.columnBegin, prevEndCol);
            }
            if (k + 1 == count) {
                CHECK_EQ(vr.byteEnd, n);
                CHECK_EQ(vr.columnEnd, totalCols);
            }

            // La convencion solo es valida si las filas no vacias traen rango.
            if (n > 0) CHECK(vr.byteEnd > vr.byteBegin);

            // El texto por bytes debe coincidir con el que resolverian las
            // columnas (camino anterior del render).
            CHECK_EQ(
                std::string(line.substr(
                    static_cast<size_t>(vr.byteBegin),
                    static_cast<size_t>(vr.byteEnd - vr.byteBegin))),
                std::string(utf8::range(line, vr.columnBegin, vr.columnEnd)));

            prevEndByte = vr.byteEnd;
            prevEndCol = vr.columnEnd;
            ++rows;
            if (vr.byteBegin > 0) ++continuations;
        }
    }
}

} // namespace

TEST(softwrap_identity_without_wrap) {
    Document d;
    d.restore({"abcdefghij", "xy"});
    softwrap::Index idx;

    CHECK(!idx.ensure(d, 5, false, 0, 3));
    CHECK(!idx.enabled());

    CHECK_EQ(idx.visualRowOf({0, 4}), 0);
    CHECK_EQ(idx.visualRowOf({0, 9}), 0);
    CHECK_EQ(idx.visualRowOf({1, 1}), 1);
}

TEST(softwrap_wrap_rows_are_relative_to_window) {
    Document d;
    d.restore({"abcdefghij", "xy"});
    softwrap::Index idx;

    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK(idx.enabled());
    // Ventana [0, 2): L0 ocupa 2 filas y L1, 1 => total 3 dentro de la ventana.
    CHECK_EQ(idx.rowCount(), 3);
    CHECK(idx.coversLine(0));
    CHECK(idx.coversLine(1));
    CHECK(!idx.coversLine(2));

    CHECK_EQ(idx.rowsInLine(0), 2);
    CHECK_EQ(idx.firstRowOfLine(0), 0);
    CHECK_EQ(idx.firstRowOfLine(1), 2);
}

TEST(softwrap_ensure_scrolls_window) {
    Document d;
    d.restore({"abcdefghij", "xy"});
    softwrap::Index idx;

    CHECK(idx.ensure(d, 5, true, 1, 3));
    // Ventana: top=1 => start = max(0, 1-5) = 0, end = min(2, 1+3+5+1=10) = 2.
    CHECK(idx.coversLine(1));
    // L0 ocupa las filas 0-1 y L1, la fila 2: el top logico 1 arranca en su
    // primera fila visual, que es la fila 2 de la ventana.
    CHECK_EQ(idx.firstRowOfLine(1), 2);
}

TEST(softwrap_rows_and_boundary_affinity) {
    Document d;
    d.restore({"abcdefghij"});
    softwrap::Index idx;

    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK(idx.enabled());
    CHECK_EQ(idx.rowCount(), 2);
    CHECK_EQ(idx.rowsInLine(0), 2);

    const softwrap::VisualRow& r0 = idx.rowAt(0);
    const softwrap::VisualRow& r1 = idx.rowAt(1);
    CHECK_EQ(r0.byteBegin, 0);
    CHECK_EQ(r0.byteEnd, 5);
    CHECK_EQ(r1.byteBegin, 5);
    CHECK_EQ(r1.byteEnd, 10);

    // La posición 5 es simultáneamente fin de la fila 0 e inicio de la 1.
    CHECK_EQ(idx.visualRowOf({0, 5}, softwrap::VisualAffinity::Start), 1);
    CHECK_EQ(idx.visualRowOf({0, 5}, softwrap::VisualAffinity::End), 0);
    CHECK_EQ(idx.visualColumnOf(d, {0, 5}, softwrap::VisualAffinity::Start), 0);
    CHECK_EQ(idx.visualColumnOf(d, {0, 5}, softwrap::VisualAffinity::End), 5);

    CHECK(idx.positionAt(d, 0, 5) == (Position{0, 4}));
    // ultima fila visual, pero primera fila logica
    CHECK(idx.positionAt(d, 1, 0) == (Position{0, 5}));
    // En la última fila de la línea sí se alcanza el fin exclusivo.
    CHECK(idx.positionAt(d, 1, 5) == (Position{0, 10}));
}

TEST(softwrap_ascii_breaks_on_spaces_fast_path) {
    Document d;
    d.restore({"aaaa bbbb cccc dddd"});
    softwrap::Index idx;

    CHECK(idx.ensure(d, 9, true, 0, 100));
    CHECK(idx.enabled());
    CHECK_EQ(idx.rowsInLine(0), 3);

    // Los cortes conservan el espacio final de cada fila (misma politica que
    // el recorrido previo) y los offsets siguen siendo contiguos.
    const softwrap::VisualRow& r0 = idx.rowAt(0);
    const softwrap::VisualRow& r1 = idx.rowAt(1);
    const softwrap::VisualRow& r2 = idx.rowAt(2);
    CHECK_EQ(r0.byteBegin, 0);
    CHECK_EQ(r0.byteEnd, 5);
    CHECK_EQ(r0.columnEnd, 5);
    CHECK_EQ(r1.byteBegin, 5);
    CHECK_EQ(r1.byteEnd, 10);
    CHECK_EQ(r1.columnEnd, 10);
    CHECK_EQ(r2.byteBegin, 10);
    CHECK_EQ(r2.byteEnd, 19);
    CHECK_EQ(r2.columnEnd, 19);

    int rows = 0;
    int continuations = 0;
    checkVisualRowByteGuarantee(d, idx, rows, continuations);
}

TEST(softwrap_visual_row_byte_ranges_are_exact) {
    Document d;
    d.restore({
        "int main() { return 42; }",
        "  return \u00e1\u00e9\tfin;",
        "",
        "\t\tx = 1; // \u4e2d\u6587",
        "\u4e2d\u6587\u5b57\u7b26\u6d4b\u8bd5",
        "\U0001F600 emoji \U0001F600",
        std::string("bad ") + '\xFF' + '\xFE' + '\x80' + '\xC3' + '\x28',
        "    \t  wide\tand\tmore",
    });

    for (int width : {1, 2, 3, 5, 7, 12, 20}) {
        softwrap::Index idx;
        CHECK(idx.ensure(d, width, true, 0, 1000));
        CHECK(idx.enabled());

        int rows = 0;
        int continuations = 0;
        checkVisualRowByteGuarantee(d, idx, rows, continuations);

        CHECK(rows >= d.lineCount());
        if (width <= 12) CHECK(continuations > 0);
    }
}

TEST(softwrap_visual_row_byte_ranges_survive_incremental_update) {
    Document d;
    d.restore({"abc", "x"});
    softwrap::Index idx;
    CHECK(idx.ensure(d, 5, true, 0, 1000));

    int rows = 0;
    int continuations = 0;
    checkVisualRowByteGuarantee(d, idx, rows, continuations);
    CHECK(continuations == 0);

    // La linea crece con UTF-8, tab y emoji: updateLine debe mantener la
    // misma garantia de offsets que la construccion inicial.
    d.restore({"\u00e1\u00e9\t\u4e2d\u6587 \U0001F600 incremental", "x"});
    idx.markLineDirty(0);
    CHECK(idx.ensure(d, 5, true, 0, 1000));

    rows = 0;
    continuations = 0;
    checkVisualRowByteGuarantee(d, idx, rows, continuations);
    CHECK(continuations > 0);
}

TEST(softwrap_incremental_update_shifts_later_lines) {
    Document d;
    d.restore({"abcdefghij"});
    softwrap::Index idx;
    
    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK_EQ(idx.rowsInLine(0), 2);
    CHECK_EQ(idx.rowCount(), 2);

    d.restore({"abcdefghijKLMNO"});
    idx.markLineDirty(0);
    
    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK_EQ(idx.rowsInLine(0), 3);
    CHECK_EQ(idx.rowCount(), 3);

    // Sin cambios de versión ni marcas, no hay trabajo.
    CHECK(!idx.ensure(d, 5, true, 0, 3));
}

TEST(softwrap_incremental_multiplelines_update_shifts_later_lines) {
    Document d;
    d.restore({"abcdefghij", "xy"});
    softwrap::Index idx;
    
    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK_EQ(idx.rowsInLine(0), 2);
    CHECK_EQ(idx.rowsInLine(1), 1);
    CHECK_EQ(idx.rowCount(), 3);

    d.restore({"abcdefghijKLMNO", "xy"});
    idx.markLineDirty(0);
    
    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK_EQ(idx.rowsInLine(0), 3);
    CHECK_EQ(idx.rowsInLine(1), 1);
    CHECK_EQ(idx.rowCount(), 4);
    CHECK(idx.positionAt(d, 3, 0) == (Position{1, 0}));

    // Sin cambios de versión ni marcas, no hay trabajo.
    CHECK(!idx.ensure(d, 5, true, 0, 3));
}

TEST(softwrap_same_row_count_updates_in_place) {
    Document d;
    d.restore({"abcdefghij", "xy"});
    softwrap::Index idx;
    
    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK_EQ(idx.rowsInLine(0), 2);
    CHECK_EQ(idx.rowAt(1).byteEnd, 10);
    CHECK_EQ(idx.rowCount(), 3);

    // La línea cambia de longitud pero sigue ocupando dos filas: 
    // los metadatos posteriores no deben moverse.
    d.restore({"abcdefghi", "xy"});
    idx.markLineDirty(0);
    
    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK_EQ(idx.rowsInLine(0), 2);
    CHECK_EQ(idx.rowAt(1).byteEnd, 9);
    CHECK_EQ(idx.firstRowOfLine(1), 2);
    CHECK_EQ(idx.rowCount(), 3);
}

TEST(softwrap_duplicate_dirty_marks_are_idempotent) {
    Document d;
    d.restore({"abcdefghij", "xy"});
    softwrap::Index idx;
    
    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK_EQ(idx.rowsInLine(0), 2);
    CHECK_EQ(idx.rowCount(), 3);
    
    d.restore({"abc", "xy"});
    idx.markLineDirty(0);
    
    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK_EQ(idx.rowsInLine(0), 1);
    CHECK_EQ(idx.rowCount(), 2);
}

// Cambio de versión sin markLineDirty
// debe reconstruirse, nunca devolver filas obsoletas.
TEST(softwrap_unmarked_change_forces_rebuild) {
    Document d;
    d.restore({"abcdefghij", "xy"});
    softwrap::Index idx;
    
    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK_EQ(idx.rowsInLine(1), 1);
    CHECK_EQ(idx.rowCount(), 3);
    
    d.restore({"abcdefghij", "xyzw123456789"});
    
    CHECK(idx.ensure(d, 5, true, 0, 3));
    CHECK_EQ(idx.rowsInLine(1), 3);
    CHECK_EQ(idx.rowCount(), 5);
}

TEST(softwrap_zero_width_does_not_rebuild_forever) {
    Document d;
    d.restore({"abcdefghij", "xy"});
    softwrap::Index idx;

    CHECK(!idx.ensure(d, 0, true, 0, 3));
    CHECK(!idx.enabled());
}

// rowCount() solo cuenta las filas visuales de la ventana [firstLine(), endLine()), 
// nunca las del documento completo. Para conocer el total real habría que recorrerlo.
TEST(softwrap_no_total_global_de_filas) {
    // 100 líneas lógicas de una sola fila visual cada una.
    Document d;
    d.restore(std::vector<std::string>(100, "abc"));
    softwrap::Index idx;

    CHECK(idx.ensure(d, 5, true, 0, 3));
    
    // Ventana: first = 0, end = min(100, 0+3+5+1) = 9.
    CHECK_EQ(idx.firstLine(), 0);
    CHECK_EQ(idx.endLine(), 9);
    
    // rowCount() refleja la ventana (9 filas), no el documento (100).
    CHECK_EQ(idx.rowCount(), 9);
    CHECK_EQ(idx.lineCount(), 100);
    CHECK(idx.coversLine(8));
    CHECK(!idx.coversLine(9));

    // Al desplazarse, la ventana se mueve y rowCount() cambia: no hay un
    // total global estable en ninguna de las dos posiciones.
    CHECK(idx.ensure(d, 5, true, 50, 3));
    // Ventana: first = 50-5 = 45, end = min(100, 50+3+5+1) = 59.
    CHECK_EQ(idx.firstLine(), 45);
    CHECK_EQ(idx.endLine(), 59);
    CHECK_EQ(idx.rowCount(), 14);
}

// visibleLines() debe considerar topOffset: 
// que son filas visuales de una fila logica arriba del viewport
TEST(softwrap_visibleLines_respects_topOffset) {
    Document d;
    d.restore({
        std::string(30, 'a'),  // 3 filas visuales con width=12 (12+12+6)
        "b",                   // 1 fila
        "c",                   // 1 fila
        "d",                   // 1 fila
    });
    
    softwrap::Index idx;
    CHECK(idx.ensure(d, 12, true, 0, 4));
    CHECK_EQ(idx.rowsInLine(0), 3);
    CHECK_EQ(idx.rowsInLine(1), 1);
    CHECK_EQ(idx.rowsInLine(2), 1);
    CHECK_EQ(idx.rowsInLine(3), 1);

    // viewport = fila cero
    // height   = 2 (espacio en el viewport)
    // topOffset= 2 (hay dos linea visuales arriba del viewport)
    // por lo tanto se ven dos filas logicas: 0 y 1
    CHECK_EQ(idx.visibleLines(0, 2, 2), 2);

    // viewport = fila cero
    // height   = 2 (espacio en el viewport)
    // topOffset= 0 (no hay lineas visuales arriba del viewport)
    // por lo tanto se ve la fila logica 0
    CHECK_EQ(idx.visibleLines(0, 2, 0), 1);

    // viewport = fila cero
    // height   = 5 (espacio en el viewport)
    // topOffset= 0 (no hay lineas visuales arriba del viewport)
    // por lo tanto se ven 3 filas logicas
    CHECK_EQ(idx.visibleLines(0, 5, 0), 3);

    // viewport = fila cero
    // height   = 5 (espacio en el viewport)
    // topOffset= 1 (hay una lineas visual arriba del viewport)
    // por lo tanto se ven 4 filas logicas
    CHECK_EQ(idx.visibleLines(0, 5, 1), 4);
}

// positionAtLastRow() y los predicados de primera/última fila deben funcionar
// aunque la ventana del índice NO cubra la línea consultada: el contrato de
// navegación por filas visuales no puede depender de una ventana parcial.
TEST(softwrap_last_row_contract_outside_window) {
    // 30 chars con width=12 => 3 filas visuales (12 + 12 + 6).
    Document d;
    d.restore(std::vector<std::string>(20, std::string(30, 'a')));
    softwrap::Index idx;
    CHECK(idx.ensure(d, 12, true, 0, 2));

    const int last = d.lineCount() - 1;
    CHECK(!idx.coversLine(last));  // ventana parcial a propósito
    CHECK(!idx.coversLine(10));    // línea intermedia tampoco cubierta

    // Última fila visual de la última línea: empieza en la columna 24.
    CHECK(idx.positionAtLastRow(d, last, 0) == (Position{last, 24}));
    CHECK(idx.positionAtLastRow(d, last, 3) == (Position{last, 27}));
    // Pasarse del ancho de la fila cae en el fin exclusivo de la línea.
    CHECK(idx.positionAtLastRow(d, last, 99) == (Position{last, 30}));
    // La misma API debe funcionar para una línea intermedia no cubierta.
    CHECK(idx.positionAtLastRow(d, 10, 0) == (Position{10, 24}));

    // Predicados por fila visual, también fuera de ventana.
    CHECK(idx.isInFirstVisualRow(d, {0, 0}));
    CHECK(!idx.isInFirstVisualRow(d, {0, 12}));
    CHECK(!idx.isInFirstVisualRow(d, {0, 24}));
    CHECK(!idx.isInLastVisualRow(d, {last, 0}));
    CHECK(!idx.isInLastVisualRow(d, {last, 12}));
    CHECK(idx.isInLastVisualRow(d, {last, 24}));
    CHECK(idx.isInLastVisualRow(d, {last, 29}));
    CHECK(idx.isInLastVisualRow(d, {last, 30})); // fin exclusivo
}

// Resuelve un desplazamiento visual y verifica que no toca la ventana del indice.
TEST(softwrap_resolve_visual_scroll_basics_and_limits) {
    Document d;
    d.restore({
        "abcdefghij",        // width 5 -> 2 filas (0..1)
        "xy",                // 1 fila (2)
        "",                  // 1 fila (3)
        "123456789012",      // 3 filas (4..6)
        "z",                 // 1 fila (7)
    });
    const int width = 5;
    const int h = 3;
    softwrap::Index idx;
    CHECK(idx.ensure(d, width, true, 0, h));
    const unsigned long long rebuilds = idx.windowRebuilds();

    int line = -1, off = -1;
    CHECK(idx.resolveVisualScroll(d, 0, 0, 3, h, line, off));
    CHECK_EQ(line, 2);
    CHECK_EQ(off, 0);

    CHECK(idx.resolveVisualScroll(d, 3, 1, -7, h, line, off));
    CHECK_EQ(line, 0);
    CHECK_EQ(off, 0);

    // Deltas extremos: negar INT_MIN no debe desbordar y ambos clamps son finitos.
    CHECK(idx.resolveVisualScroll(d, 3, 1, INT_MIN, h, line, off));
    CHECK_EQ(line, 0);
    CHECK_EQ(off, 0);
    CHECK(idx.resolveVisualScroll(d, 0, 0, INT_MAX, h, line, off));
    CHECK_EQ(line, 3);
    CHECK_EQ(off, 1);
    // El delta saturado también debe ser seguro desde una fila visual de
    // origen no cero: una hipotética suma startRow + INT_MAX desbordaría.
    CHECK(idx.resolveVisualScroll(d, 2, 0, INT_MAX, h, line, off));
    CHECK_EQ(line, 3);
    CHECK_EQ(off, 1);
    CHECK(!idx.resolveVisualScroll(d, 3, 1, INT_MAX, h, line, off));
    CHECK_EQ(line, 3);
    CHECK_EQ(off, 1);

    // Borde superior: ya en la primera fila no hay cambio.
    CHECK(!idx.resolveVisualScroll(d, 0, 0, -1, h, line, off));
    CHECK_EQ(line, 0);
    CHECK_EQ(off, 0);

    // Borde inferior: ultimo inicio de pagina (8 filas totales - h = fila 5).
    CHECK(idx.resolveVisualScroll(d, 0, 0, 8, h, line, off));
    CHECK_EQ(line, 3);
    CHECK_EQ(off, 1);
    CHECK(idx.resolveVisualScroll(d, 0, 0, 1000, h, line, off));
    CHECK_EQ(line, 3);
    CHECK_EQ(off, 1);
    CHECK(!idx.resolveVisualScroll(d, 3, 1, 1, h, line, off));
    CHECK_EQ(line, 3);
    CHECK_EQ(off, 1);

    // topOffset dentro de una linea larga (hay filas suficientes para una pagina).
    CHECK(idx.resolveVisualScroll(d, 3, 0, 2, h, line, off));
    CHECK_EQ(line, 3);
    CHECK_EQ(off, 1);
    CHECK(idx.resolveVisualScroll(d, 0, 1, 1, h, line, off));
    CHECK_EQ(line, 1);
    CHECK_EQ(off, 0);

    Document wide;
    wide.restore(std::vector<std::string>(6, std::string(30, 'a')));
    softwrap::Index widx;
    CHECK(widx.ensure(wide, 12, true, 0, 5));
    CHECK(widx.resolveVisualScroll(wide, 2, 0, 2, 5, line, off));
    CHECK_EQ(line, 2);
    CHECK_EQ(off, 2);
    CHECK(widx.resolveVisualScroll(wide, 2, 2, -2, 5, line, off));
    CHECK_EQ(line, 2);
    CHECK_EQ(off, 0);

    // Documento mas chico que el viewport: el unico inicio valido es (0,0).
    Document small;
    small.restore({"abc", "def"});
    softwrap::Index sidx;
    CHECK(sidx.ensure(small, width, true, 0, 10));
    // Origen exactamente en el maximo: sin cambio.
    CHECK(!sidx.resolveVisualScroll(small, 0, 0, 1, 10, line, off));
    CHECK_EQ(line, 0);
    CHECK_EQ(off, 0);
    // Origen despues del maximo: se corrige al unico inicio valido.
    CHECK(sidx.resolveVisualScroll(small, 1, 0, 1, 10, line, off));
    CHECK_EQ(line, 0);
    CHECK_EQ(off, 0);

    // Origen despues del maximo dentro de la misma linea.
    Document longLine;
    longLine.restore({std::string(10, 'a')}); // width 3 -> 4 filas
    softwrap::Index lidx;
    CHECK(lidx.ensure(longLine, 3, true, 0, 2));
    CHECK(lidx.resolveVisualScroll(longLine, 0, 3, 1, 2, line, off));
    CHECK_EQ(line, 0);
    CHECK_EQ(off, 2);
    // Ya en el maximo: sin cambio.
    CHECK(!lidx.resolveVisualScroll(longLine, 0, 2, 1, 2, line, off));
    CHECK_EQ(line, 0);
    CHECK_EQ(off, 2);

    // Retroceso desde un origen posterior al maximo: sin salir del rango.
    // 100 lineas, h=10 => ultimo inicio valido (90,0).
    Document tall;
    tall.restore(std::vector<std::string>(100, "abc"));
    softwrap::Index tidx;
    CHECK(tidx.ensure(tall, width, true, 90, 10));
    CHECK(tidx.resolveVisualScroll(tall, 95, 0, -1, 10, line, off));
    CHECK_EQ(line, 90);
    CHECK_EQ(off, 0);
    // Ya en el maximo, retroceder normalmente no necesita clamp.
    CHECK(tidx.resolveVisualScroll(tall, 90, 0, -1, 10, line, off));
    CHECK_EQ(line, 89);
    CHECK_EQ(off, 0);
    // Desde el origen fuera de rango, un delta grande vuelve a una posicion
    // valida sin clamp adicional.
    CHECK(tidx.resolveVisualScroll(tall, 95, 0, -6, 10, line, off));
    CHECK_EQ(line, 89);
    CHECK_EQ(off, 0);

    // resolveVisualScroll nunca reconstruye por si solo.
    CHECK_EQ(idx.windowRebuilds(), rebuilds);
}

// Proyectar lineas fuera de la ventana actual no debe modificarla ni forzar
// rebuilds; solo ensure() al destino reconstruye una vez.
TEST(softwrap_resolve_visual_scroll_outside_window_does_not_rebuild) {
    std::vector<std::string> lines(100, "abc");
    Document d;
    d.restore(lines);
    softwrap::Index idx;
    const int h = 3;
    CHECK(idx.ensure(d, 5, true, 0, h));
    const int firstBefore = idx.firstLine();
    const int endBefore = idx.endLine();
    const int rowsBefore = idx.rowCount();
    const unsigned long long rebuilds = idx.windowRebuilds();

    int line = -1, off = -1;
    CHECK(idx.resolveVisualScroll(d, 0, 0, 50, h, line, off));
    CHECK_EQ(line, 50);
    CHECK_EQ(off, 0);
    CHECK_EQ(idx.firstLine(), firstBefore);
    CHECK_EQ(idx.endLine(), endBefore);
    CHECK_EQ(idx.rowCount(), rowsBefore);
    CHECK_EQ(idx.windowRebuilds(), rebuilds);

    CHECK(idx.ensure(d, 5, true, line, h));
    CHECK_EQ(idx.windowRebuilds(), rebuilds + 1);
    CHECK(idx.resolveVisualScroll(d, line, off, -48, h, line, off));
    CHECK_EQ(line, 2);
    CHECK_EQ(off, 0);
}

TEST(softwrap_resolve_visual_scroll_equivale_al_loop_previo) {
    std::string cjk;
    for (int i = 0; i < 12; ++i) cjk += "\xe6\x97\xa5";

    std::vector<Document> docs;
    docs.emplace_back();
    docs.back().restore(std::vector<std::string>(25, "abc"));
    docs.emplace_back();
    docs.back().restore({
        "abcdefghij",
        "xy",
        "",
        "123456789012345",
        "z",
        std::string(30, 'a'),
        "fin",
    });
    docs.emplace_back();
    docs.back().restore(std::vector<std::string>(12, std::string(30, 'a')));
    docs.emplace_back();
    docs.back().restore(std::vector<std::string>(8, cjk));
    docs.emplace_back();
    docs.back().restore({"\t\tx", "abc\tdef", "1234567", "abcdefghijklm"});

    const int widths[] = {5, 8, 12};
    const int heights[] = {1, 2, 3, 5, 8};
    for (const Document& d : docs) {
        for (int width : widths) {
            for (int h : heights) {
                const int deltas[] = {
                    -100, -h - 3, -h, -4, -3, -1, 1, 3, 4, h, h + 5, 100
                };
                softwrap::Index full;
                full.ensure(d, width, true, 0, 100000);
                const int totalRows = full.rowCount();
                const int maxStartRow = std::max(0, totalRows - h);
                int globalRow = 0;
                for (int l = 0; l < d.lineCount(); ++l) {
                    const int lineRows = full.rowsInLine(l);
                    const int maxOff = std::min(lineRows - 1, maxStartRow - globalRow);
                    for (int o = 0; o <= maxOff; ++o) {
                        // Asegura la ventana en la linea de origen (estado
                        // valido: el ancla no supera el ultimo inicio de pagina).
                        softwrap::Index idx;
                        idx.ensure(d, width, true, l, h);
                        for (int delta : deltas) {
                            softwrap::Index legacyIdx;
                            int expectedLine = l;
                            int expectedOffset = o;
                            int remaining = delta;
                            while (remaining != 0) {
                                legacyIdx.ensure(d, width, true, expectedLine, h);
                                int curRow = legacyIdx.firstRowOfViewport(expectedLine, expectedOffset);
                                if (curRow < 0) curRow = 0;
                                int maxRow = legacyIdx.rowCount() - h;
                                if (maxRow < 0) maxRow = 0;
                                int target = std::clamp(curRow + remaining, 0, maxRow);
                                if (remaining > 0) target = std::max(target, curRow);
                                else               target = std::min(target, curRow);
                                const int moved = target - curRow;
                                if (moved == 0) break;
                                int curLine = expectedLine;
                                int first = legacyIdx.firstRowOfLine(curLine);
                                if (target < first) {
                                    while (curLine > legacyIdx.firstLine() && legacyIdx.firstRowOfLine(curLine) > target)
                                        --curLine;
                                    first = legacyIdx.firstRowOfLine(curLine);
                                } else {
                                    while (curLine + 1 < legacyIdx.endLine() &&
                                           target >= first + legacyIdx.rowsInLine(curLine)) {
                                        ++curLine;
                                        first = legacyIdx.firstRowOfLine(curLine);
                                    }
                                }
                                expectedLine = curLine;
                                expectedOffset = target - first;
                                remaining -= moved;
                            }
                            int newLine = -1, newOff = -1;
                            const bool changed = idx.resolveVisualScroll(d, l, o, delta, h, newLine, newOff);
                            CHECK_EQ(newLine, expectedLine);
                            CHECK_EQ(newOff, expectedOffset);
                            CHECK_EQ(changed, expectedLine != l || expectedOffset != o);
                        }
                    }
                    globalRow += lineRows;
                }
            }
        }
    }
}

TEST(softwrap_visual_distance_matches_global_rows_and_saturates) {
    Document d;
    d.restore({
        "abcdefghij",        // width 5 -> 2 filas
        "xy",                // 1 fila
        "",                  // 1 fila
        "123456789012",      // 3 filas
        "z",                 // 1 fila
        std::string(30, 'a') // 6 filas
    });
    softwrap::Index idx;
    CHECK(idx.ensure(d, 5, true, 0, 3));
    const unsigned long long rebuilds = idx.windowRebuilds();

    CHECK_EQ(idx.visualDistance(d, 0, 1, 3, 1, 20), 4);
    CHECK_EQ(idx.visualDistance(d, 3, 1, 0, 1, 20), -4);
    CHECK_EQ(idx.visualDistance(d, 3, 0, 3, 2, 20), 2);
    CHECK_EQ(idx.visualDistance(d, 3, 2, 3, 0, 20), -2);
    CHECK_EQ(idx.visualDistance(d, 0, 1, 3, 1, 3), 3);
    CHECK_EQ(idx.visualDistance(d, 3, 1, 0, 1, 3), -3);
    CHECK_EQ(idx.visualDistance(d, 2, 0, 2, 0, 3), 0);
    CHECK_EQ(idx.visualDistance(d, 0, 0, 5, 5, 0), 0);
    // Los offsets se normalizan igual que un ancla de viewport válida.
    CHECK_EQ(idx.visualDistance(d, 3, 99, 0, 0, 20), -6);
    CHECK_EQ(idx.visualDistance(d, 0, 0, 3, 99, 20), 6);
    // Normalización en ambos extremos, misma línea y líneas distintas
    // (incluye líneas fuera de la ventana y saturaciones en los bordes).
    CHECK_EQ(idx.visualDistance(d, 5, -5, 5, 99, 20), 5);
    CHECK_EQ(idx.visualDistance(d, 5, 99, 5, -5, 20), -5);
    CHECK_EQ(idx.visualDistance(d, 5, 99, 5, 0, 3), -3);
    CHECK_EQ(idx.visualDistance(d, 5, 99, 4, 50, 20), -6);
    CHECK_EQ(idx.visualDistance(d, 4, 50, 5, 99, 20), 6);

    softwrap::Index identity;
    identity.ensure(d, 5, false, 0, 3);
    CHECK(!identity.enabled());
    CHECK_EQ(identity.visualDistance(d, 0, 0, 3, 0, 20), 3);
    CHECK_EQ(identity.visualDistance(d, 3, 99, 0, 99, 20), -3);
    CHECK_EQ(identity.visualDistance(d, 3, 99, 3, 0, 20), 0);

    // Referencia independiente: filas globales materializadas en una ventana
    // que cubre todo el documento. Prueba todos los pares de anclas y cortes.
    softwrap::Index full;
    CHECK(full.ensure(d, 5, true, 0, 100000));
    std::vector<std::vector<int>> global(static_cast<size_t>(d.lineCount()));
    int row = 0;
    for (int line = 0; line < d.lineCount(); ++line) {
        for (int off = 0; off < full.rowsInLine(line); ++off) {
            global[static_cast<size_t>(line)].push_back(row++);
        }
    }
    for (int fromLine = 0; fromLine < d.lineCount(); ++fromLine) {
        for (int fromOffset = 0;
             fromOffset < full.rowsInLine(fromLine); ++fromOffset) {
            for (int toLine = 0; toLine < d.lineCount(); ++toLine) {
                for (int toOffset = 0;
                     toOffset < full.rowsInLine(toLine); ++toOffset) {
                    const int expected =
                        global[static_cast<size_t>(toLine)]
                              [static_cast<size_t>(toOffset)] -
                        global[static_cast<size_t>(fromLine)]
                              [static_cast<size_t>(fromOffset)];
                    for (int limit : {1, 2, 4, 100}) {
                        CHECK_EQ(idx.visualDistance(
                                     d, fromLine, fromOffset,
                                     toLine, toOffset, limit),
                                 std::clamp(expected, -limit, limit));
                    }
                }
            }
        }
    }
    CHECK_EQ(idx.windowRebuilds(), rebuilds);
}

TEST(softwrap_visual_distance_projects_outside_window_without_rebuild) {
    Document d;
    d.restore(std::vector<std::string>(100, std::string(30, 'a')));
    softwrap::Index idx;
    CHECK(idx.ensure(d, 12, true, 50, 3)); // 3 filas por línea
    const int first = idx.firstLine();
    const int end = idx.endLine();
    const unsigned long long rebuilds = idx.windowRebuilds();
    CHECK(!idx.coversLine(0));
    CHECK(!idx.coversLine(1));

    CHECK_EQ(idx.visualDistance(d, 0, 0, 1, 0, 4), 3);
    CHECK_EQ(idx.visualDistance(d, 1, 0, 0, 0, 4), -3);
    CHECK_EQ(idx.visualDistance(d, 0, 2, 1, 1, 4), 2);
    CHECK_EQ(idx.visualDistance(d, 0, 0, 99, 0, 4), 4);
    CHECK_EQ(idx.visualDistance(d, 99, 0, 0, 0, 4), -4);
    CHECK_EQ(idx.firstLine(), first);
    CHECK_EQ(idx.endLine(), end);
    CHECK_EQ(idx.windowRebuilds(), rebuilds);
}

// Con la ventana cubriendo la línea, los nuevos mapeos deben coincidir con
// rowAt()/firstRowOfLine() (no introducen una segunda semántica).
TEST(softwrap_last_row_contract_inside_window) {
    Document d;
    d.restore({std::string(30, 'a'), std::string(30, 'b')});
    softwrap::Index idx;
    CHECK(idx.ensure(d, 12, true, 1, 4));

    const int last = d.lineCount() - 1;
    CHECK(idx.coversLine(last));
    const int lastRow = idx.firstRowOfLine(last) + idx.rowsInLine(last) - 1;
    const softwrap::VisualRow& vr = idx.rowAt(lastRow);
    CHECK(idx.positionAtLastRow(d, last, 0) == (Position{last, vr.byteBegin}));
    CHECK(idx.isInLastVisualRow(d, {last, vr.byteBegin}));
    CHECK(!idx.isInLastVisualRow(d, {last, 0}));
}
