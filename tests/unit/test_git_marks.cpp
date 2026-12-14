#include <string>
#include <vector>

#include "test_framework.h"

#include "app/GitMarksBuilder.h"

namespace {

std::vector<std::string> lines(std::initializer_list<const char*> v) {
    std::vector<std::string> out;
    for (const char* s : v) 
        out.emplace_back(s);
    return out;
}

GitMarks build(const std::vector<std::string>& cur, const std::vector<std::string>& base, bool hasBase = true) {
    return buildGitMarks(cur, base, hasBase, true, 0);
}

} // namespace

TEST(gitmarks_no_changes) {
    auto m = build(lines({"a", "b", "c"}), lines({"a", "b", "c"}));
    CHECK(!m.hasChanges);
    for (auto l : m.lines) 
        CHECK(l == GitLineMark::None);
}

TEST(gitmarks_insert_middle) {
    auto m = build(lines({"a", "x", "b"}), lines({"a", "b"}));
    CHECK(m.hasChanges);
    CHECK(m.lines[0] == GitLineMark::None);
    CHECK(m.lines[1] == GitLineMark::Added);
    CHECK(m.lines[2] == GitLineMark::None);
    CHECK_EQ(m.deletionBefore[1], 0);
}

TEST(gitmarks_insert_start_and_end) {
    auto m = build(lines({"x", "a", "b", "y"}), lines({"a", "b"}));
    CHECK(m.lines[0] == GitLineMark::Added);
    CHECK(m.lines[1] == GitLineMark::None);
    CHECK(m.lines[2] == GitLineMark::None);
    CHECK(m.lines[3] == GitLineMark::Added);
}

TEST(gitmarks_delete_middle) {
    auto m = build(lines({"a", "c"}), lines({"a", "b", "c"}));
    CHECK(m.hasChanges);
    CHECK_EQ(m.deletionBefore[1], 1); // límite entre a y c
    CHECK(m.lines[0] == GitLineMark::None);
    CHECK(m.lines[1] == GitLineMark::None);
}

TEST(gitmarks_delete_start) {
    auto m = build(lines({"c"}), lines({"a", "b", "c"}));
    CHECK(m.hasChanges);
    CHECK_EQ(m.deletionBefore[0], 1);
}

TEST(gitmarks_delete_eof) {
    auto m = build(lines({"a"}), lines({"a", "b"}));
    CHECK(m.hasChanges);
    CHECK_EQ(m.deletionBefore[1], 1); // después de la última línea
}

TEST(gitmarks_replace_same_count_modified) {
    auto m = build(lines({"a", "B", "c"}), lines({"a", "b", "c"}));
    CHECK(m.lines[1] == GitLineMark::Modified);
    CHECK_EQ(m.deletionBefore[1], 0);
}

TEST(gitmarks_replace_fewer_lines) {
    auto m = build(lines({"a", "B"}), lines({"a", "b1", "b2", "c"}));
    CHECK(m.lines[1] == GitLineMark::Modified);
    CHECK(m.hasChanges);
}

TEST(gitmarks_replace_more_lines) {
    auto m = build(lines({"a", "B1", "B2"}), lines({"a", "b"}));
    CHECK(m.lines[1] == GitLineMark::Modified);
    CHECK(m.lines[2] == GitLineMark::Added);
}

TEST(gitmarks_multiple_hunks) {
    auto m = build(lines({"a", "X", "b", "c", "Y", "d"}), lines({"a", "b", "c", "d"}));
    CHECK(m.lines[1] == GitLineMark::Added);
    CHECK(m.lines[4] == GitLineMark::Added);
    CHECK(m.hasChanges);
}

TEST(gitmarks_baseline_empty_added) {
    auto m = build(lines({"a", "b"}), {}, false);
    CHECK(m.lines[0] == GitLineMark::Added);
    CHECK(m.lines[1] == GitLineMark::Added);
    CHECK(m.hasChanges);
}

TEST(gitmarks_document_empty_deletes) {
    auto m = build(lines({""}), lines({"a", "b"}));
    CHECK(m.hasChanges);
    CHECK_EQ(m.deletionBefore[0], 1);
}

// El parseo del baseline ya quita '\r'; el builder compara líneas ya normalizadas.
// Un CRLF no debe generar marcas.
TEST(gitmarks_crlf_equivalent) {
    auto m = build(lines({"a", "b"}), lines({"a", "b"}));
    CHECK(!m.hasChanges);
}

TEST(gitmarks_repeated_lines_deterministic) {
    auto a = lines({"x", "a", "x", "a", "x"});
    auto b = lines({"a", "x", "a"});
    auto m1 = build(a, b);
    auto m2 = build(a, b);
    CHECK(m1.lines == m2.lines);
    CHECK(m1.deletionBefore == m2.deletionBefore);
}

// El parseo del baseline modela el newline final como flag, no como linea:
// un cambio solo del newline final produce vectores idénticos.
TEST(gitmarks_newline_only_no_marks) {
    auto m = build(lines({"a"}), lines({"a"}));
    CHECK(!m.hasChanges);
}

TEST(gitmarks_limits_fallback) {
    GitDiffLimits limits;
    limits.maxCells = 1;
    limits.maxEditDistance = 1;
    auto cur = lines({"a1", "b1", "c1"});
    auto base = lines({"a2", "b2", "c2"});
    auto m = buildGitMarks(cur, base, true, true, 0, limits);
    CHECK(m.hasChanges);
    for (auto l : m.lines) 
        CHECK(l == GitLineMark::Modified);
}

TEST(gitmarks_max_lines_returns_no_marks) {
    GitDiffLimits limits;
    limits.maxLines = 2;
    auto m = buildGitMarks(lines({"a", "b", "c"}), lines({"x", "y"}), true, true, 0, limits);
    CHECK(!m.hasChanges);
    for (auto l : m.lines) 
        CHECK(l == GitLineMark::None);
}

TEST(gitmarks_baseline_bytes_limit_returns_no_marks) {
    GitDiffLimits limits;
    limits.maxBaselineBytes = 8;
    // Una sola línea enorme no queda cubierta por maxLines ni maxCells.
    const std::vector<std::string> base{std::string(64, 'a')};
    auto m = buildGitMarks(lines({"actual"}), base, true, true, 0, limits);
    CHECK(!m.hasChanges);
    CHECK(!m.markersVisible());
}

TEST(gitmarks_current_bytes_limit_returns_no_marks) {
    GitDiffLimits limits;
    limits.maxBaselineBytes = 8;
    const std::vector<std::string> cur{std::string(64, 'b')};
    auto m = buildGitMarks(cur, lines({"base"}), true, true, 0, limits);
    CHECK(!m.hasChanges);
    CHECK(!m.markersVisible());
}

TEST(gitmarks_byte_budget_is_inclusive) {
    GitDiffLimits limits;
    limits.maxBaselineBytes = 4; // tres caracteres + separador
    auto m = buildGitMarks(lines({"abc"}), lines({"xbc"}), true, true, 0, limits);
    CHECK(m.hasChanges);
    CHECK(m.lines[0] == GitLineMark::Modified);
}

TEST(gitmarks_untracked_never_marks) {
    auto m = buildGitMarks(lines({"a"}), lines({"b"}), true, false, 0);
    CHECK(!m.hasChanges);
    CHECK(!m.tracked);
    CHECK(!m.markersVisible());
}

// Archivo nuevo todavía no trackeado: no está en Git (tracked=false)
// pero tiene marcas (todas Added) y por eso reserva la columna.
TEST(gitmarks_markers_visible_without_tracked_for_new_file) {
    GitMarks m;
    m.tracked = false;
    m.hasChanges = true;
    CHECK(m.markersVisible());

    m.hasChanges = false;
    CHECK(!m.markersVisible());
}

TEST(gitmarks_epoch_preserved) {
    auto m = buildGitMarks(lines({"a"}), lines({"b"}), true, true, 42);
    CHECK_EQ(m.epoch, 42u);
}
