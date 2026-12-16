// Prefijo: page_batch_*
//
// coalescing de ráfagas de página.
// Verifica que aplicar N páginas con handlePageEvent() produce exactamente el
// mismo estado final que aplicar N handleEvent(PageUp/PageDown) individuales,
// y que una ráfaga con soft-wrap reconstruye la ventana del índice una sola vez
// en el destino en lugar de una vez por página.

#include <algorithm>
#include <climits>
#include <memory>
#include <string>
#include <vector>

#include "test_support.h"

#include "app/EditorHandlersCommon.h"

namespace {

struct StateSnapshot {
    int state = 0;
    int top = 0;
    int topOffset = 0;
    int cursorLine = 0;
    int cursorCol = 0;
    int preferredCol = 0;
    bool hasPreferredVisualCol = false;
    int preferredVisualCol = 0;
    bool suppressScrollToCursor = false;
    bool hasSelection = false;
    Position selectionAnchor{};
    Position selectionPosition{};
    bool selectAllActive = false;
};

static StateSnapshot snapshotOf(const Editor& ed) {
    const Buffer& b = ed.active();
    StateSnapshot s;
    s.state = static_cast<int>(ed.state_);
    s.top = b.viewport.top;
    s.topOffset = b.viewport.topOffset;
    s.cursorLine = b.cursor.line;
    s.cursorCol = b.cursor.col;
    s.preferredCol = b.cursor.preferredCol_;
    s.hasPreferredVisualCol = ed.preferredVisualCol_.has_value();
    if (s.hasPreferredVisualCol) s.preferredVisualCol = *ed.preferredVisualCol_;
    s.suppressScrollToCursor = ed.suppressScrollToCursor_;
    s.hasSelection = b.selection.has_value();
    if (s.hasSelection) {
        s.selectionAnchor = b.selection->anchor;
        s.selectionPosition = b.selection->position;
    }
    s.selectAllActive = b.selectAllActive;
    return s;
}

static void expectSameState(const Editor& got, const Editor& expected) {
    const StateSnapshot a = snapshotOf(got);
    const StateSnapshot b = snapshotOf(expected);
    CHECK_EQ(a.state, b.state);
    CHECK_EQ(a.top, b.top);
    CHECK_EQ(a.topOffset, b.topOffset);
    CHECK_EQ(a.cursorLine, b.cursorLine);
    CHECK_EQ(a.cursorCol, b.cursorCol);
    CHECK_EQ(a.preferredCol, b.preferredCol);
    CHECK_EQ(a.hasPreferredVisualCol, b.hasPreferredVisualCol);
    if (a.hasPreferredVisualCol && b.hasPreferredVisualCol)
        CHECK_EQ(a.preferredVisualCol, b.preferredVisualCol);
    CHECK_EQ(a.suppressScrollToCursor, b.suppressScrollToCursor);
    CHECK_EQ(a.hasSelection, b.hasSelection);
    if (a.hasSelection && b.hasSelection) {
        CHECK(a.selectionAnchor == b.selectionAnchor);
        CHECK(a.selectionPosition == b.selectionPosition);
    }
    CHECK_EQ(a.selectAllActive, b.selectAllActive);
}

static InputEvent pageEvent(InputEventType type) {
    InputEvent e;
    e.type = type;
    return e;
}

static std::vector<std::string> numberedLines(int count) {
    std::vector<std::string> lines;
    lines.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) lines.push_back("linea " + std::to_string(i));
    return lines;
}

static void setupNoWrap(Editor& ed, int lineCount, int height, int top,
                        int cursorLine, int cursorCol) {
    ed.active().filename = "prueba.cpp";
    ed.active().document.restore(numberedLines(lineCount));
    ed.active().viewport.height = height;
    ed.active().viewport.top = top;
    ed.active().viewport.topOffset = 0;
    ed.active().cursor.line = cursorLine;
    ed.active().cursor.col = cursorCol;
    ed.active().cursor.clampToLine(ed.active().document);
    ed.active().cursor.preferredCol_ = cursorCol;
    ed.preferredVisualCol_.reset();
    ed.suppressScrollToCursor_ = false;
    ed.active().selection.reset();
    ed.active().selectAllActive = false;
}

static std::vector<std::string> mixedWrapLines() {
    std::vector<std::string> lines;
    lines.reserve(32);
    for (int i = 0; i < 32; ++i) {
        if (i % 5 == 0)
            lines.push_back(std::string(50, 'a'));
        else if (i % 3 == 0)
            lines.push_back("short");
        else
            lines.push_back(std::string(20 + (i % 4) * 7, 'b'));
    }
    return lines;
}

// Configura un editor con soft-wrap en un estado reproducible: `relRow` es la
// fila visual relativa del cursor dentro de la vista y `visualCol` la columna
// visual deseada (preferredVisualCol_ queda sin fijar, como al empezar).
static void setupWrap(Editor& ed, const std::vector<std::string>& lines,
                      int rows, int cols, int top, int topOffset,
                      int relRow, int visualCol) {
    ed.active().filename = "notas.md";
    ed.active().document.restore(lines);
    ed.resize(rows, cols);
    Buffer& b = ed.active();
    b.viewport.top = std::max(0, std::min(top, b.document.lineCount() - 1));
    b.viewport.topOffset = std::max(0, topOffset);
    b.cursor.line = b.viewport.top;
    b.cursor.col = 0;
    b.cursor.preferredCol_ = 0;
    ed.preferredVisualCol_.reset();
    ed.suppressScrollToCursor_ = false;
    b.selection.reset();
    b.selectAllActive = false;
    ed.wrapIndex().invalidate();
    const softwrap::Index& idx = editor_internal::wrapFor(&ed, b);
    int topRow = idx.firstRowOfViewport(b.viewport.top, b.viewport.topOffset);
    if (topRow < 0) topRow = 0;
    const int maxRow = std::max(0, idx.rowCount() - 1);
    const int targetRow = std::min(maxRow, topRow + std::max(0, relRow));
    const Position p = idx.positionAt(b.document, targetRow, std::max(0, visualCol));
    b.cursor.line = p.line;
    b.cursor.col = p.col;
    b.cursor.clampToLine(b.document);
    b.cursor.preferredCol_ = p.col;
}

static void enterSelectAll(Editor& ed) {
    enterSeleccion(ed);
    ed.handleEvent(insert('a'));
}

} // namespace

TEST(page_batch_nowrap_matches_sequential_runs) {
    struct Scenario {
        int lines;
        int height;
        int top;
        int cursorLine;
        int cursorCol;
    };
    const Scenario scenarios[] = {
        {120, 20, 30, 37, 3},   // medio: incluye llegada exacta y página extra al borde
        {120, 20, 100, 90, 1},  // ya pegado al fondo
        {120, 20, 0, 8, 2},     // ya pegado al tope
        {12, 20, 0, 5, 1},      // archivo más chico que una página
    };
    const int stepCounts[] = {1, 2, 3, 4, 5, 8};

    for (const Scenario& sc : scenarios) {
        for (InputEventType type :
             {InputEventType::PageDown, InputEventType::PageUp}) {
            for (int steps : stepCounts) {
                Editor seq;
                Editor batch;
                setupNoWrap(seq, sc.lines, sc.height, sc.top,
                            sc.cursorLine, sc.cursorCol);
                setupNoWrap(batch, sc.lines, sc.height, sc.top,
                            sc.cursorLine, sc.cursorCol);

                for (int i = 0; i < steps; ++i) press(seq, type);
                batch.handlePageEvent(pageEvent(type), steps);
                expectSameState(batch, seq);
            }
        }
    }
}

TEST(page_batch_nowrap_selection_anchor_preserved) {
    Editor seq;
    Editor batch;
    setupNoWrap(seq, 200, 20, 40, 47, 4);
    setupNoWrap(batch, 200, 20, 40, 47, 4);
    enterSeleccion(seq);
    enterSeleccion(batch);
    CHECK(seq.active().selection.has_value());
    CHECK(batch.active().selection.has_value());

    for (int i = 0; i < 4; ++i) press(seq, InputEventType::PageDown);
    batch.handlePageEvent(pageEvent(InputEventType::PageDown), 4);
    expectSameState(batch, seq);
    // La selección no degenera (segundo extremo distinto del ancla).
    CHECK(batch.active().selection->anchor != batch.active().selection->position);
}

TEST(page_batch_selection_all_pages_are_noop) {
    Editor seq;
    Editor batch;
    setupNoWrap(seq, 200, 20, 40, 47, 4);
    setupNoWrap(batch, 200, 20, 40, 47, 4);
    enterSelectAll(seq);
    enterSelectAll(batch);
    CHECK(seq.active().selectAllActive);
    CHECK(batch.active().selectAllActive);

    for (int i = 0; i < 3; ++i) press(seq, InputEventType::PageDown);
    batch.handlePageEvent(pageEvent(InputEventType::PageDown), 3);
    expectSameState(batch, seq);
}

TEST(page_batch_wrap_matches_sequential_runs) {
    const std::vector<std::string> lines = mixedWrapLines();
    struct Scenario {
        int top;
        int topOffset;
        int relRow;
        int visualCol;
    };
    const Scenario scenarios[] = {
        {0, 0, 3, 7},   // inicio, cursor en fila visual intermedia
        {6, 1, 4, 9},   // topOffset != 0
        {25, 0, 2, 4},  // cerca del final
    };
    const int stepCounts[] = {1, 2, 3, 4, 5, 7, 10, 14};

    for (const Scenario& sc : scenarios) {
        for (InputEventType type :
             {InputEventType::PageDown, InputEventType::PageUp}) {
            for (int steps : stepCounts) {
                Editor seq;
                Editor batch;
                setupWrap(seq, lines, 14, 19, sc.top, sc.topOffset,
                          sc.relRow, sc.visualCol);
                setupWrap(batch, lines, 14, 19, sc.top, sc.topOffset,
                          sc.relRow, sc.visualCol);

                for (int i = 0; i < steps; ++i) press(seq, type);
                batch.handlePageEvent(pageEvent(type), steps);
                expectSameState(batch, seq);
            }
        }
    }
}

TEST(page_batch_wrap_selection_matches_sequential) {
    const std::vector<std::string> lines = mixedWrapLines();
    Editor seq;
    Editor batch;
    setupWrap(seq, lines, 14, 19, 6, 1, 4, 9);
    setupWrap(batch, lines, 14, 19, 6, 1, 4, 9);
    enterSeleccion(seq);
    enterSeleccion(batch);

    for (int i = 0; i < 4; ++i) press(seq, InputEventType::PageDown);
    batch.handlePageEvent(pageEvent(InputEventType::PageDown), 4);
    expectSameState(batch, seq);
    CHECK(batch.active().selection->anchor != batch.active().selection->position);
}

TEST(page_batch_modal_transition_matches_sequential) {
    // En Prefix, la primera página cancela el prefijo y vuelve al modo
    // anterior; las páginas restantes ya se interpretan en Navegacion.
    Editor seq;
    Editor batch;
    setupNoWrap(seq, 200, 20, 30, 37, 3);
    setupNoWrap(batch, 200, 20, 30, 37, 3);
    press(seq, InputEventType::Prefix);
    press(batch, InputEventType::Prefix);
    CHECK_EQ(static_cast<int>(seq.getStateForTesting()), static_cast<int>(State::Prefix));
    CHECK_EQ(static_cast<int>(batch.getStateForTesting()), static_cast<int>(State::Prefix));

    for (int i = 0; i < 3; ++i) press(seq, InputEventType::PageDown);
    batch.handlePageEvent(pageEvent(InputEventType::PageDown), 3);
    CHECK_EQ(static_cast<int>(batch.getStateForTesting()), static_cast<int>(State::Navegacion));
    expectSameState(batch, seq);
}

TEST(page_batch_wrap_burst_rebuilds_window_once) {
    Editor ed;
    NullSink sink;
    ed.setSink(sink);
    ed.active().filename = "notas.md";
    ed.active().document.restore(std::vector<std::string>(400, "linea"));
    ed.resize(50, 120);
    Buffer& b = ed.active();
    b.viewport.top = 0;
    b.viewport.topOffset = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;
    ed.preferredVisualCol_.reset();
    ed.suppressScrollToCursor_ = false;
    ed.wrapIndex().invalidate();
    ed.renderFrame();

    const int h = b.viewport.height;
    CHECK(h > 0);
    const unsigned long long before = ed.wrapIndex().windowRebuilds();
    ed.handlePageEvent(pageEvent(InputEventType::PageDown), 5);
    const unsigned long long afterEvent = ed.wrapIndex().windowRebuilds();
    ed.renderFrame();
    const unsigned long long afterRender = ed.wrapIndex().windowRebuilds();

    CHECK_EQ(afterEvent - before, 1ULL);
    CHECK_EQ(afterRender - before, 1ULL);
    CHECK_EQ(b.viewport.top, 5 * h);
    CHECK_EQ(b.viewport.topOffset, 0);
    CHECK_EQ(b.cursor.line, 5 * h);
}

TEST(page_batch_direction_changes_match_sequential) {
    const std::vector<std::string> lines = mixedWrapLines();
    struct Step {
        InputEventType type;
        int count;
    };
    const Step script[] = {
        {InputEventType::PageDown, 3},
        {InputEventType::PageUp, 2},
        {InputEventType::PageDown, 5},
        {InputEventType::PageUp, 7},
    };

    for (int wrap = 0; wrap < 2; ++wrap) {
        Editor seq;
        Editor batch;
        if (wrap) {
            setupWrap(seq, lines, 14, 19, 6, 1, 4, 9);
            setupWrap(batch, lines, 14, 19, 6, 1, 4, 9);
        } else {
            setupNoWrap(seq, 200, 20, 40, 47, 4);
            setupNoWrap(batch, 200, 20, 40, 47, 4);
        }
        enterSeleccion(seq);
        enterSeleccion(batch);

        for (const Step& st : script) {
            for (int i = 0; i < st.count; ++i) press(seq, st.type);
            batch.handlePageEvent(pageEvent(st.type), st.count);
            expectSameState(batch, seq);
        }
    }
}

TEST(page_batch_wrap_short_last_line_matches_sequential) {
    std::vector<std::string> lines = mixedWrapLines();
    lines.back() = "x";
    lines.push_back(std::string(45, 'z'));

    const int stepCounts[] = {1, 2, 4, 6, 10, 13};
    for (InputEventType type :
         {InputEventType::PageDown, InputEventType::PageUp}) {
        for (int steps : stepCounts) {
            Editor seq;
            Editor batch;
            setupWrap(seq, lines, 12, 17, 20, 2, 5, 11);
            setupWrap(batch, lines, 12, 17, 20, 2, 5, 11);

            for (int i = 0; i < steps; ++i) press(seq, type);
            batch.handlePageEvent(pageEvent(type), steps);
            expectSameState(batch, seq);
        }
    }
}

TEST(page_batch_count_zero_and_negative_are_noops) {
    Editor ed;
    setupNoWrap(ed, 100, 20, 30, 37, 3);
    const StateSnapshot before = snapshotOf(ed);
    ed.handlePageEvent(pageEvent(InputEventType::PageDown), 0);
    ed.handlePageEvent(pageEvent(InputEventType::PageDown), -5);
    const StateSnapshot after = snapshotOf(ed);
    CHECK_EQ(before.state, after.state);
    CHECK_EQ(before.top, after.top);
    CHECK_EQ(before.cursorLine, after.cursorLine);
    CHECK_EQ(before.cursorCol, after.cursorCol);
}

TEST(page_batch_extreme_count_clamps_without_overflow) {
    Editor noWrap;
    setupNoWrap(noWrap, 120, 20, 30, 37, 3);
    noWrap.handlePageEvent(pageEvent(InputEventType::PageDown), INT_MAX);
    CHECK_EQ(noWrap.active().viewport.top, 100);
    CHECK_EQ(noWrap.active().cursor.line, 119);
    noWrap.handlePageEvent(pageEvent(InputEventType::PageUp), INT_MAX);
    CHECK_EQ(noWrap.active().viewport.top, 0);
    CHECK_EQ(noWrap.active().cursor.line, 0);

    Editor wrap;
    setupWrap(wrap, mixedWrapLines(), 14, 19, 6, 1, 4, 9);
    wrap.handlePageEvent(pageEvent(InputEventType::PageDown), INT_MAX);
    const Buffer& b = wrap.active();
    const softwrap::Index& idx = editor_internal::wrapFor(&wrap, b);
    CHECK_EQ(b.cursor.line, b.document.lineCount() - 1);
    CHECK(idx.isInLastVisualRow(b.document, {b.cursor.line, b.cursor.col}));
    wrap.handlePageEvent(pageEvent(InputEventType::PageUp), INT_MAX);
    CHECK_EQ(b.viewport.top, 0);
    CHECK_EQ(b.viewport.topOffset, 0);
    CHECK_EQ(b.cursor.line, 0);
    CHECK(idx.isInFirstVisualRow(b.document, {b.cursor.line, b.cursor.col}));
}
