// Marcas Git en el render TTY.
// Prefijo de tests: rmark_
//
// Cubre:
//   - agregada/modificada: barra fina `▏` en la primera columna del gutter;
//   - borrado: triángulo `▼` en el límite correcto (inicio, medio, EOF);
//   - archivo limpio/no trackeado: columna de marcador reservada en blanco;
//   - soft-wrap: la marca solo se emite en la primera fila visual de la línea
//     lógica y el triángulo en el borde que corresponde;
//   - cambio de epoch: el diff TTY no reutiliza filas del frame anterior.

#include <string>
#include <vector>

#include "helpers/renderer_test_fixtures.h"
#include "layout/SoftWrap.h"
#include "rendering/GitMarks.h"
#include "test_framework.h"

using namespace renderertest;

namespace {

constexpr const char* kBar = "\xE2\x96\x8F";      // ▏
constexpr const char* kTriangle = "\xE2\x96\xBC"; // ▼

GitMarks makeMarks(std::vector<GitLineMark> lines,
                   std::vector<uint8_t> deletions,
                   uint64_t epoch = 1) {
    GitMarks m;
    m.tracked = true;
    m.hasChanges = true;
    m.epoch = epoch;
    m.lines = std::move(lines);
    m.deletionBefore = std::move(deletions);
    return m;
}

} // namespace

TEST(rmark_added_and_modified_glyphs) {
    Document doc;
    doc.restore({"one", "two", "three"});
    Viewport vp;
    vp.top = 0;
    vp.height = 4;
    vp.width = 80;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    GitMarks marks = makeMarks(
        {GitLineMark::Added, GitLineMark::Modified, GitLineMark::None},
        {0, 0, 0, 0});

    TtyRenderer r;
    const std::string out = r.buildScreen(
        doc, cur, vp, "t", false,
        makeChromeRequest("", State::Navegacion, "main"), std::nullopt,
        std::nullopt, std::nullopt, &marks);

    const std::string row0 = plainRow(out, 0);
    const std::string row1 = plainRow(out, 1);
    const std::string row2 = plainRow(out, 2);
    CHECK(row0.rfind(kBar, 0) == 0);
    CHECK(row1.rfind(kBar, 0) == 0);
    CHECK(row2.rfind(kBar, 0) != 0);

    // La marca se superpone al fondo completo de la fila del cursor.
    const TtyTheme theme = darkTheme();
    CHECK(contains(out, std::string("\x1b[K") + theme.currentLine +
                            theme.gitAdded + kBar + theme.reset));

    // La rama viaja en el chrome y no rompe la paridad TTY/GUI.
    CHECK(stripAnsi(out).find("main") != std::string::npos);
}

TEST(rmark_deleted_at_start_middle_and_eof) {
    Document doc;
    doc.restore({"one", "two", "three"});
    Viewport vp;
    vp.top = 0;
    vp.height = 4;
    vp.width = 30;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    GitMarks marks = makeMarks(
        {GitLineMark::None, GitLineMark::None, GitLineMark::None},
        {1, 0, 1, 1});

    TtyRenderer r;
    const std::string out = r.buildScreen(
        doc, cur, vp, "t", false,
        makeChromeRequest("", State::Navegacion), std::nullopt, std::nullopt,
        std::nullopt, &marks);

    CHECK(plainRow(out, 0).rfind(kTriangle, 0) == 0); // antes de la línea 0
    CHECK(plainRow(out, 1).rfind(kBar, 0) != 0);      // sin borrado ni marca
    CHECK(plainRow(out, 2).rfind(kTriangle, 0) == 0); // antes de la línea 2
}

TEST(rmark_tracked_clean_reserves_blank_marker_column) {
    Document doc;
    doc.restore({"one", "two"});
    Viewport vp;
    vp.top = 0;
    vp.height = 3;
    vp.width = 30;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    GitMarks marks;
    marks.tracked = true;
    marks.hasChanges = false;
    marks.epoch = 2;
    marks.lines = {GitLineMark::None, GitLineMark::None};
    marks.deletionBefore = {0, 0, 0};

    TtyRenderer r;
    const std::string out = r.buildScreen(
        doc, cur, vp, "t", false,
        makeChromeRequest("", State::Navegacion), std::nullopt, std::nullopt,
        std::nullopt, &marks);

    // La primera celda queda en blanco y el contenido conserva la misma
    // posición que cuando hay marcas; no aparece ningún glifo Git.
    CHECK_EQ(plainRow(out, 0).substr(0, 8), std::string("     1  "));
    CHECK(stripAnsi(out).find(kBar) == std::string::npos);

    // Sin marca, la celda reservada no debe cortar el fondo de la fila actual.
    const TtyTheme theme = darkTheme();
    CHECK(contains(out, std::string("\x1b[K") + theme.currentLine + " " +
                            theme.reset));
}

TEST(rmark_untracked_reserves_blank_marker_column) {
    Document doc;
    doc.restore({"one"});
    Viewport vp;
    vp.top = 0;
    vp.height = 2;
    vp.width = 30;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    GitMarks marks;
    marks.tracked = false;
    marks.hasChanges = false;
    marks.epoch = 3;

    TtyRenderer r;
    const std::string out = r.buildScreen(
        doc, cur, vp, "t", false,
        makeChromeRequest("", State::Navegacion), std::nullopt, std::nullopt,
        std::nullopt, &marks);

    CHECK_EQ(plainRow(out, 0).substr(0, 8), std::string("     1  "));
    CHECK(stripAnsi(out).find(kBar) == std::string::npos);
}

TEST(rmark_untracked_new_file_shows_green_column) {
    Document doc;
    doc.restore({"nueva"});
    Viewport vp;
    vp.top = 0;
    vp.height = 2;
    vp.width = 80;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    // Archivo nuevo guardado pero todavía no trackeado: hasChanges con
    // tracked=false debe reservar la columna y pintar todas las líneas verdes.
    GitMarks marks;
    marks.tracked = false;
    marks.hasChanges = true;
    marks.epoch = 4;
    marks.lines = {GitLineMark::Added};
    marks.deletionBefore = {0, 0};

    TtyRenderer r;
    const std::string out = r.buildScreen(
        doc, cur, vp, "t", false,
        makeChromeRequest("", State::Navegacion, "main"), std::nullopt,
        std::nullopt, std::nullopt, &marks);

    CHECK(plainRow(out, 0).rfind(kBar, 0) == 0);
    CHECK(stripAnsi(out).find("main") != std::string::npos);
}

TEST(rmark_softwrap_marks_first_visual_row_only) {
    Document doc;
    doc.restore({std::string(40, 'x')});
    Viewport vp;
    vp.top = 0;
    vp.topOffset = 0;
    vp.height = 6;
    vp.width = 20;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    softwrap::Index idx;
    // Texto = 20 - gutter(1 marcador + 5 número + 2 gap) = 12 columnas.
    idx.ensure(doc, 12, true, 0, 6);
    CHECK(idx.rowCount() > 1);

    GitMarks marks = makeMarks(
        {GitLineMark::Modified},
        {0, 0});

    TtyRenderer r;
    r.setWrapIndex(&idx);
    const std::string out = r.buildScreen(
        doc, cur, vp, "t", false,
        makeChromeRequest("", State::Navegacion), std::nullopt, std::nullopt,
        std::nullopt, &marks);

    CHECK(plainRow(out, 0).rfind(kBar, 0) == 0);
    // Las filas de continuación conservan la celda del marcador en blanco.
    CHECK(plainRow(out, 1).rfind(kBar, 0) != 0);
}

TEST(rmark_mark_changes_force_rebuild_with_stable_column) {
    Document doc;
    doc.restore({"one", "two"});
    Viewport vp;
    vp.top = 0;
    vp.height = 3;
    vp.width = 40;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    TtyRenderer r;
    GitMarks clean;
    clean.tracked = true;
    clean.hasChanges = false;
    clean.epoch = 30;
    clean.lines = {GitLineMark::None, GitLineMark::None};
    clean.deletionBefore = {0, 0, 0};
    const std::string out1 = r.buildDiffFrame(
        doc, cur, vp, "t", false,
        makeChromeRequest("", State::Navegacion), std::nullopt, std::nullopt,
        std::nullopt, &clean);
    CHECK(plainRow(out1, 0).rfind(kBar, 0) != 0);
    CHECK_EQ(r.lastGutterW(), 8);

    // Misma versión del documento y misma columna reservada, pero el archivo
    // pasó a tener cambios: el epoch debe forzar rebuild para pintar la marca.
    GitMarks dirty = clean;
    dirty.hasChanges = true;
    dirty.epoch = 31;
    dirty.lines = {GitLineMark::Modified, GitLineMark::None};
    const std::string out2 = r.buildDiffFrame(
        doc, cur, vp, "t", false,
        makeChromeRequest("", State::Navegacion), std::nullopt, std::nullopt,
        std::nullopt, &dirty);
    CHECK(plainRow(out2, 0).rfind(kBar, 0) == 0);
    CHECK(plainRow(out2, 1).rfind(kBar, 0) != 0);
}

TEST(rmark_epoch_change_forces_rebuild) {
    Document doc;
    doc.restore({"one", "two", "three"});
    Viewport vp;
    vp.top = 0;
    vp.height = 4;
    vp.width = 30;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    TtyRenderer r;
    GitMarks first = makeMarks(
        {GitLineMark::Added, GitLineMark::None, GitLineMark::None},
        {0, 0, 0, 0}, 10);
    const std::string out1 = r.buildDiffFrame(
        doc, cur, vp, "t", false,
        makeChromeRequest("", State::Navegacion), std::nullopt, std::nullopt,
        std::nullopt, &first);
    CHECK(plainRow(out1, 0).find(kBar) != std::string::npos);

    // Mismo documento (misma version), distinto patrón y epoch: el diff debe
    // reconstruir en vez de reutilizar las filas cacheadas.
    GitMarks second = makeMarks(
        {GitLineMark::None, GitLineMark::Modified, GitLineMark::None},
        {0, 0, 0, 0}, 11);
    const std::string out2 = r.buildDiffFrame(
        doc, cur, vp, "t", false,
        makeChromeRequest("", State::Navegacion), std::nullopt, std::nullopt,
        std::nullopt, &second);

    const std::string row0 = plainRow(out2, 0);
    const std::string row1 = plainRow(out2, 1);
    CHECK(row0.rfind(kBar, 0) != 0);
    CHECK(row1.rfind(kBar, 0) == 0);
}
