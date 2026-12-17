#include "layout/Gutter.h"
#include "test_framework.h"

#include <optional>
#include <string>
#include <vector>

#include "app/ChromePresentation.h"
#include "document/Document.h"
#include "layout/Layout.h"
#include "layout/ScreenToCursor.h"
#include "layout/Viewport.h"
#include "platform/CellPos.h"
#include "rendering/GitMarks.h"
#include "rendering/frame/FrameBuilder.h"

// Fuente unica: layout/Gutter.h. 
// Cubre el minimo de 5 columnas para el campo numerico (hasta 10000), 
// el separador de 2 columnas

// casos de 0 lineas hasta 100k
// mas los casos de un viewport con 0 hasta 80
TEST(gutter_invariant_range) {
    for (int total : {0, 1, 9, 10, 99, 100, 999, 1000, 9999, 10000, 99999, 100000}) {
        for (int w : {0, 1, 2, 3, 4, 5, 6, 7, 10, 80}) {
            GutterMetrics m = gutterMetrics(total, w);
            
            CHECK(m.markerField >= 0);
            CHECK(m.numberField >= 0);
            CHECK(m.gap >= 0);
            CHECK(m.total >= 0);
            CHECK_EQ(m.total, m.markerField + m.numberField + m.gap);
            CHECK(m.total <= w);
            
            CHECK_EQ(gutterWidth(total, w), m.total);
        }
    }
}

// caso extremo donde el viewport tiene las misma dimesion que el gutter.
TEST(gutter_clamped_to_viewport) {
    CHECK_EQ(gutterWidth(1000, 7), 7);
    CHECK_EQ(gutterWidth(1000, 6), 6);
    CHECK_EQ(gutterWidth(1000, 5), 5);
    CHECK_EQ(gutterWidth(9999, 2), 2);
}

// Se prioriza el campo numerico, luego el marcador permanente y por último
// el gap usa lo que sobra.
TEST(gutter_narrow_prioritizes_number_field) {
    GutterMetrics m = gutterMetrics(1, 6);
    CHECK_EQ(m.numberField, 5);
    CHECK_EQ(m.markerField, 1);
    CHECK_EQ(m.gap, 0);
    CHECK_EQ(m.total, 6);

    m = gutterMetrics(1, 5);
    CHECK_EQ(m.numberField, 5);
    CHECK_EQ(m.gap, 0);
    CHECK_EQ(m.total, 5);

    m = gutterMetrics(1, 4);
    CHECK_EQ(m.numberField, 4);
    CHECK_EQ(m.gap, 0);
    CHECK_EQ(m.total, 4);
}

// ---- Marcador Git (markerCols) ----
// La política por defecto reserva siempre la columna; 0 queda disponible solo
// para pruebas explícitas de la geometría sin marcador.
TEST(gutter_git_marker_is_reserved_by_default) {
    for (int total : {1, 100, 100000}) {
        for (int w : {0, 4, 7, 10, 80}) {
            CHECK_EQ(gutterMetrics(total, w).total,
                     gutterMetrics(total, w, kGutterGitMarkerCols).total);
            CHECK_EQ(gutterMetrics(total, w).markerField,
                     gutterMetrics(total, w, kGutterGitMarkerCols).markerField);
            CHECK_EQ(gutterMetrics(total, w, 0).markerField, 0);
        }
    }
}

TEST(gutter_git_marker_adds_one_column) {
    // 100 líneas: número 5 + gap 2 = 7. Con marcador: 1 + 5 + 2 = 8.
    GutterMetrics plain = gutterMetrics(100, 20, 0);
    GutterMetrics marked = gutterMetrics(100, 20, 1);
    CHECK_EQ(plain.markerField, 0);
    CHECK_EQ(marked.markerField, 1);
    CHECK_EQ(marked.total, plain.total + 1);
    CHECK_EQ(marked.total,
             marked.markerField + marked.numberField + marked.gap);
}

TEST(gutter_git_marker_priority_at_minimal_widths) {
    // El campo numérico tiene prioridad; el marcador solo usa lo que sobra.
    GutterMetrics m = gutterMetrics(1, 8, 1);
    CHECK_EQ(m.numberField, 5);
    CHECK_EQ(m.markerField, 1);
    CHECK_EQ(m.gap, 2);
    CHECK_EQ(m.total, 8);

    m = gutterMetrics(1, 7, 1);
    CHECK_EQ(m.numberField, 5);
    CHECK_EQ(m.markerField, 1);
    CHECK_EQ(m.gap, 1);
    CHECK_EQ(m.total, 7);

    m = gutterMetrics(1, 6, 1);
    CHECK_EQ(m.numberField, 5);
    CHECK_EQ(m.markerField, 1);
    CHECK_EQ(m.gap, 0);
    CHECK_EQ(m.total, 6);

    m = gutterMetrics(1, 5, 1);
    CHECK_EQ(m.numberField, 5);
    CHECK_EQ(m.markerField, 0);
    CHECK_EQ(m.total, 5);
}

// ---- Alineación cursor/click/texto con la columna del marcador ----
// La misma celda física apunta una columna de texto antes cuando el gutter
// reserva el marcador: render, hit-test y cursor comparten la geometría.
TEST(gutter_git_screen_to_cursor_alignment) {
    Document doc;
    doc.restore({"abcdef", "ghijkl"});
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 2;
    vp.width = 80;
    const Layout layout = computeLayout(vp.height + kChromeRows, vp.width);
    const int g0 = gutterWidth(doc.lineCount(), vp.width, 0);
    const int g1 = gutterWidth(doc.lineCount(), vp.width, 1);
    CHECK_EQ(g1, g0 + 1);

    // Una celda dentro del gutter (incluido el marcador) va al inicio de línea.
    auto p = screenToCursor(CellPos(g1 - 1, 0), layout, vp, doc, 1);
    CHECK(p.has_value());
    CHECK_EQ(p->line, 0);
    CHECK_EQ(p->col, 0);

    // Primera columna de texto tras el gutter marcado.
    p = screenToCursor(CellPos(g1, 0), layout, vp, doc, 1);
    CHECK(p.has_value());
    CHECK_EQ(p->col, 0);

    // Segunda columna de texto.
    p = screenToCursor(CellPos(g1 + 1, 0), layout, vp, doc, 1);
    CHECK(p.has_value());
    CHECK_EQ(p->col, 1);

    // La MISMA celda sin marcador cae una columna más adentro: la diferencia
    // es exactamente la columna reservada.
    p = screenToCursor(CellPos(g1 + 1, 0), layout, vp, doc, 0);
    CHECK(p.has_value());
    CHECK_EQ(p->col, 2);
}

TEST(gutter_git_frame_cursor_starts_after_marker_column) {
    Document doc;
    doc.restore({"abcdef", "ghijkl"});
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 2;
    vp.width = 80;
    Cursor cur;
    cur.line = 1;
    cur.col = 2;

    GitMarks marks;
    marks.tracked = true;
    marks.hasChanges = true;
    marks.epoch = 1;
    marks.lines = {GitLineMark::None, GitLineMark::Modified};
    marks.deletionBefore = {0, 0, 0};

    FrameBuilder fb;
    Frame marked = fb.buildFrame(doc, cur, vp, "t", false,
                                 makeChromeRequest("", State::Navegacion),
                                 std::nullopt, std::nullopt, std::nullopt,
                                 nullptr, &marks);
    CHECK(marked.cursor.visible);
    CHECK_EQ(marked.gutter.markerField, 1);
    CHECK_EQ(marked.gutterW, gutterWidth(doc.lineCount(), vp.width, 1));
    CHECK_EQ(marked.cursor.cell.col,
             marked.layout.content.col + marked.gutterW + 2);

    // Sin marcas que pintar, la columna queda en blanco pero conserva exactamente
    // la misma geometría y posición del cursor.
    Frame plain = fb.buildFrame(doc, cur, vp, "t", false,
                                makeChromeRequest("", State::Navegacion),
                                std::nullopt, std::nullopt, std::nullopt);
    CHECK(plain.cursor.visible);
    CHECK_EQ(plain.gutter.markerField, 1);
    CHECK_EQ(plain.gutterW, marked.gutterW);
    CHECK_EQ(plain.cursor.cell.col, marked.cursor.cell.col);
}

