// VisibleRowLayout: recorte y construccion de filas visibles.
// Prefijo de tests: vrow_
//
// Resumen:
//   Verifica que el texto de una fila visible se recorte y se pinte igual que
//   con los recorridos UTF-8 anteriores, incluyendo filas que vienen de un
//   salto de linea visual (soft-wrap). Cubre tabs, caracteres anchos, emoji,
//   bytes invalidos, selecciones, busquedas y brackets.
//
// Casos que cubre:
//   - tabla byte->columna exacta dentro de la region registrada y recortada
//     de forma conservadora fuera de ella, para varios tamanos de ventana;
//   - conversion columna->bytes del rango visible;
//   - uso del hint de soft-wrap (byteBegin/columnBegin) sin cambiar el
//     resultado;
//   - buildContentRow contra la implementacion de referencia, con seleccion,
//     busqueda, brackets, solapamientos y cortes dentro de celdas UTF-8;
//   - filas obtenidas de un softwrap::Index real, validando los campos de
//     VisualRow en vez de geometrias de continuacion sinteticas.
//
// Invariantes:
//   - clampedColumnOfByte() coincide con utf8::columnOf() dentro de la region
//     registrada y no cruza los extremos de la ventana fuera de ella;
//   - byteRange() coincide con utf8::range() para el rango visible;
//   - usar el hint de soft-wrap no altera la tabla ni los bytes visibles;
//   - buildContentRow() produce el mismo texto y los mismos roles que la
//     implementacion de referencia para cada fila visible.

#include <optional>
#include <string>
#include <vector>
#include <cstdio>
#include <set>

#include "test_framework.h"
#include "helpers/FrameBuilderReference.h"

#include "base/utf8.h"
#include "document/Cursor.h"
#include "document/Document.h"
#include "document/Selection.h"
#include "layout/Gutter.h"
#include "layout/SoftWrap.h"
#include "layout/Viewport.h"
#include "rendering/frame/FrameBuilder.h"
#include "rendering/frame/Frame.h"
#include "rendering/frame/VisibleRowLayout.h"
#include "rendering/RenderUtil.h"
#include "rendering/Style.h"
#include "syntax/SyntaxLanguage.h"
#include "syntax/SyntaxSpan.h"
#include "syntax/SyntaxToken.h"

namespace {

std::vector<std::string> buildCorpus() {
    std::vector<std::string> lines;
    lines.push_back("int main() {");
    lines.push_back("  return \u00e1\u00e9\tfin;");                      // multibyte + tab
    lines.push_back("");
    lines.push_back("(selecci\u00f3n)");
    lines.push_back("int x() { return 42; } // \u00e9\u2014\t");
    lines.push_back("\u4e2d\u6587\u5b57\u7b26\u6d4b\u8bd5");             // CJK ancho
    lines.push_back("\U0001F600 emoji \U0001F600");                      // emoji (surrogate-pair wide)
    lines.push_back("\t\tx = 1; // \u4e2d\u6587");                       // tabs al inicio + CJK
    lines.push_back("const char* s = \"h\u00e9llo\\t\"; // fin \u00e1"); // varios spans (string, comentario)
    {
        std::string bad = "bad ";
        bad += '\xFF';
        bad += '\xFE';
        bad += '\x80';
        bad += '\xC3';
        bad += '\x28'; // secuencia invalida: lead + no-continuacion
        lines.push_back(bad);
    }
    lines.push_back("    \t  wide\tand\tmore");
    return lines;
}


bool sameStyledRow(const StyledRow& a, const StyledRow& b) {
    if (a.isCurrentLine != b.isCurrentLine) return false;
    if (a.segs.size() != b.segs.size()) return false;
    auto ia = a.segs.begin();
    auto ib = b.segs.begin();
    while (ia != a.segs.end()) {
        if (ia->role != ib->role) return false;
        if (ia->text != ib->text) return false;
        ++ia;
        ++ib;
    }
    return true;
}

struct Geo { int begin; int end; int textWidth; bool first; };

std::vector<Geo> buildGeometries(const std::string& line) {
    std::vector<Geo> g;
    auto add = [&](int b, int e) {
        const int tw = (e > b) ? (e - b) : 20;   // columnEnd <= columnBegin => textWidth
        g.push_back({b, e, tw, b == 0});
    };
    add(0, 5); add(0, 20);
    add(3, 8); add(5, 10); add(6, 26);            // cortan celdas anchas y tabs
    add(40, 60);                                  // linea mas corta que visBegin
    add(7, 0);                                    // columnEnd invalido => visBegin + textWidth
    // Continuaciones reales de softwrap, ancho 5, hasta cubrir la linea.
    const int total = utf8::columnOf(line, static_cast<int>(line.size()));
    for (int b = 5; b < total; b += 5) add(b, b + 5);
    return g;
}

std::vector<int> candidateOffsets(const std::string& line) {
    const int n = static_cast<int>(line.size());
    std::set<int> s{0, 1, 2, 3, n / 2, n - 1, n};
    int mids = 0;
    for (int i = 1; i < n && mids < 3; ++i)       // offsets a mitad de celda
        if (!utf8::isCellStart(line, i)) { s.insert(i); ++mids; }
    std::vector<int> v;
    for (int x : s) if (x >= 0 && x <= n) v.push_back(x);
    return v;
}

struct Overlays {
    std::optional<Normalized> sel, search, brOpen, brClose;
    const char* name;
};

Normalized span1(int line, int a, int b) {
    return Normalized{Position{line, std::min(a, b)}, Position{line, std::max(a, b)}};
}

std::vector<Overlays> buildOverlays(const std::string& line, int li, int lineCount) {
    std::vector<Overlays> o;
    const auto c = candidateOffsets(line);
    const int k = static_cast<int>(c.size());
    const int n = static_cast<int>(line.size());
    auto at = [&](int i) { return c[static_cast<size_t>(((i % k) + k) % k)]; };

    o.push_back({std::nullopt, std::nullopt, std::nullopt, std::nullopt, "none"});
    o.push_back({span1(li, 2, 2), std::nullopt, std::nullopt, std::nullopt, "sel vacia"});

    for (int i = 0; i < k; ++i) {
        // Solo seleccion, solo busqueda, solo brackets (1 celda: [c, c+1)).
        o.push_back({span1(li, at(i), at(i + 3)), std::nullopt, std::nullopt, std::nullopt, "sel"});
        o.push_back({std::nullopt, span1(li, at(i), at(i + 2)), std::nullopt, std::nullopt, "search"});
        o.push_back({std::nullopt, std::nullopt,
                     span1(li, at(i), at(i) + 1), span1(li, at(i + 4), at(i + 4) + 1), "brackets"});
        // Solapes: sel + search (incluye search antes de sel => swap/merge).
        o.push_back({span1(li, at(i), at(i + 3)), span1(li, at(i + 1), at(i + 5)),
                     std::nullopt, std::nullopt, "sel+search"});
        o.push_back({span1(li, at(i + 4), at(i + 6)), span1(li, at(i), at(i + 2)),
                     std::nullopt, std::nullopt, "search<sel"});
        // Sel + bracket (precedencia Selection > BracketMatch).
        o.push_back({span1(li, at(i), at(i + 3)), std::nullopt,
                     span1(li, at(i + 1), at(i + 1) + 1), std::nullopt, "sel+bracket"});
        // Los tres a la vez.
        o.push_back({span1(li, at(i), at(i + 3)), span1(li, at(i + 2), at(i + 5)),
                     span1(li, at(i + 1), at(i + 1) + 1), span1(li, at(i + 4), at(i + 4) + 1),
                     "sel+search+brackets"});
    }
    // Solo brackets sin sintaxis ni seleccion, y bracket al final de linea.
    o.push_back({std::nullopt, std::nullopt, span1(li, n, n + 1), std::nullopt, "bracket EOL"});

    // Selecciones multilinea (extremos y linea completa).
    if (li > 0)
        o.push_back({Normalized{Position{li - 1, 0}, Position{li, std::min(n, 3)}},
                     std::nullopt, std::nullopt, std::nullopt, "multi: termina en li"});
    if (li + 1 < lineCount)
        o.push_back({Normalized{Position{li, std::min(n, 2)}, Position{li + 1, 0}},
                     std::nullopt, std::nullopt, std::nullopt, "multi: empieza en li"});
    if (li > 0 && li + 1 < lineCount) {
        o.push_back({Normalized{Position{li - 1, 0}, Position{li + 1, 1}},
                     std::nullopt, std::nullopt, std::nullopt, "multi: linea completa"});
        o.push_back({Normalized{Position{li - 1, 0}, Position{li + 1, 1}},
                     span1(li, at(2), at(5)), span1(li, at(1), at(1) + 1), std::nullopt,
                     "multi + search + bracket"});
    }
    return o;
}

} // namespace

TEST(vrow_build_content_row_referencia) {
    const auto lines = buildCorpus();
    int nSel = 0, nBracket = 0, nSyntax = 0, nDefault = 0, nCurrent = 0, nRows = 0;

    for (int li = 0; li < static_cast<int>(lines.size()); ++li) {
        Document doc;
        doc.restore(lines);
        FrameBuilder fb;
        fb.activeCache().setLanguage(SyntaxLanguage::Cpp);
        fb.activeCache().ensureValid(doc, doc.lineCount());
        const std::vector<SyntaxSpan>& spans = fb.activeCache().spansFor(li);

        Viewport vp;
        vp.top = 0; vp.left = 0; vp.height = 5; vp.width = 80;
        const int gutterW = gutterWidth(doc.lineCount(), vp.width);

        const auto geos = buildGeometries(lines[static_cast<size_t>(li)]);
        const auto overlays = buildOverlays(lines[static_cast<size_t>(li)], li, doc.lineCount());

        for (int cursorLine : {li, -1}) {              // fila actual y fila normal
            Cursor cur;
            cur.line = cursorLine;
            cur.col = 0;
            for (const auto& g : geos) {
                softwrap::VisualRow vrow{li, 0, 0, g.begin, g.end, g.first, true};
                for (const auto& ov : overlays) {
                    StyledRow neu = fb.buildContentRow(
                        doc, cur, vp, ov.sel, ov.search, ov.brOpen, ov.brClose,
                        vrow, gutterW, g.textWidth);
                    StyledRow ref = test_support::buildContentRowReference(
                        doc, cur, vp, ov.sel, ov.search, ov.brOpen, ov.brClose,
                        vrow, gutterW, g.textWidth, spans);
                    const bool ok = sameStyledRow(ref, neu);
                    if (!ok)
                        std::fprintf(stderr,
                            "DIFF line=%d cursor=%d vis=[%d,%d) tw=%d first=%d overlay=%s\n",
                            li, cursorLine, g.begin, g.end, g.textWidth, g.first, ov.name);
                    CHECK(ok);

                    ++nRows;
                    for (const auto& s : ref.segs) {
                        if (s.role == StyleRole::Selection) ++nSel;
                        else if (s.role == StyleRole::BracketMatch) ++nBracket;
                        else if (s.role == StyleRole::Default) ++nDefault;
                        else if (s.role == StyleRole::CurrentLine) ++nCurrent;
                        else if (isSyntaxRole(s.role)) ++nSyntax;
                    }
                }
            }
        }
    }
    // La matriz tiene que ejercitar de verdad cada rama.
    CHECK(nRows > 1000);
    CHECK(nSel > 0);
    CHECK(nBracket > 0);
    CHECK(nSyntax > 0);
    CHECK(nDefault > 0);
    CHECK(nCurrent > 0);
}

// Tabla byte->columna vs utf8::columnOf / utf8::range, con prefijo no registrado.
TEST(vrow_layout_equivalencia_utf8) {
    const auto lines = buildCorpus();
    for (const auto& line : lines) {
        for (int visStart : {0, 1, 2, 3, 5, 40}) {
            for (int width : {1, 5, 20, 80}) {
                const int visEnd = visStart + width;
                VisibleRowLayout lay;
                lay.build(line, visStart, visEnd);
                const int n = static_cast<int>(line.size());
                const int firstB = lay.cellByte.front();
                const int lastB = lay.cellByte.back();
                const int firstC = lay.cellCol.front();
                const int lastC = lay.cellCol.back();

                // 1) byte -> columna: exacta en la region registrada y recortada
                //    a sus extremos fuera de ella.
                for (int b = 0; b <= n + 2; ++b) {
                    const int want = utf8::columnOf(line, b);
                    const int got = lay.clampedColumnOfByte(b);

                    CHECK_EQ(got, std::clamp(want, firstC, lastC));

                    if (b >= firstB && b <= lastB) {
                        // Region registrada: equivalencia exacta con utf8::columnOf.
                        CHECK_EQ(got, want);
                    } else if (b < firstB) {
                        // Prefijo omitido: se conserva la ultima celda anterior a
                        // la ventana; nunca queda despues de visStart.
                        CHECK_EQ(got, firstC);
                        CHECK(got >= want);
                        CHECK(got < visStart);
                    } else {
                        // Cola no escaneada: columna del centinela.
                        CHECK_EQ(got, lastC);
                        CHECK(got <= want);
                    }
                }

                // 2) columna -> bytes: solo el rango que usa buildContentRow.
                const auto rb = lay.byteRange(visStart, visEnd);
                const std::string gotStr =
                    line.substr(static_cast<size_t>(rb.first),
                                static_cast<size_t>(rb.second - rb.first));
                const std::string wantStr =
                    std::string(utf8::range(line, visStart, visEnd));
                CHECK_EQ(gotStr, wantStr);
            }
        }
    }
}

// El hint (byteBegin/columnBegin del indice de soft-wrap) debe saltar el
// prefijo sin cambiar la tabla dentro de la ventana ni el rango visible.
TEST(vrow_hint_softwrap) {
    const auto lines = buildCorpus();
    for (const auto& line : lines) {
        const int n = static_cast<int>(line.size());
        for (int visStart : {0, 1, 2, 3, 5, 40}) {
            for (int width : {1, 5, 20, 80}) {
                const int visEnd = visStart + width;
                const int hintByte = utf8::byteForColumn(line, visStart);
                const int hintCol = utf8::columnOf(line, hintByte);

                VisibleRowLayout full;
                full.build(line, visStart, visEnd);
                VisibleRowLayout hinted;
                hinted.build(line, visStart, visEnd, hintByte, hintCol);

                CHECK(hinted.byteRange(visStart, visEnd) ==
                      full.byteRange(visStart, visEnd));

                const int firstB = hinted.cellByte.front();
                const int lastB = hinted.cellByte.back();
                const int firstC = hinted.cellCol.front();
                const int lastC = hinted.cellCol.back();
                for (int b = 0; b <= n + 2; ++b) {
                    const int want = utf8::columnOf(line, b);
                    const int got = hinted.clampedColumnOfByte(b);

                    CHECK_EQ(got, std::clamp(want, firstC, lastC));
                    if (b >= firstB && b <= lastB) {
                        CHECK_EQ(got, want);
                    } else if (b < firstB) {
                        CHECK_EQ(got, firstC);
                        CHECK(got >= want);
                        CHECK(got <= visStart);
                    } else {
                        CHECK_EQ(got, lastC);
                        CHECK(got <= want);
                    }
                }
            }
        }
    }
}

// Integracion real:
// filas obtenidas de softwrap::Index, no geometrias sintecticas.
// Verifica ademas que el corpus produzca continuaciones reales.
TEST(vrow_integracion_softwrap_real) {
    const auto lines = buildCorpus();
    Document doc;
    doc.restore(lines);

    FrameBuilder fb;
    fb.activeCache().setLanguage(SyntaxLanguage::Cpp);
    fb.activeCache().ensureValid(doc, doc.lineCount());

    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 24;
    vp.width = 20;
    const int gutterW = gutterWidth(doc.lineCount(), vp.width);
    const int textWidth = std::max(0, vp.width - gutterW);
    CHECK(textWidth > 0);

    softwrap::Index idx;
    CHECK(idx.ensure(doc, textWidth, true, vp.top, 200));
    CHECK(idx.enabled());
    CHECK(idx.rowCount() > doc.lineCount());

    Cursor cur;
    cur.line = 0;
    cur.col = 0;

    int rows = 0;
    int continuations = 0;
    for (int r = 0; r < idx.rowCount(); ++r) {
        const softwrap::VisualRow& vr = idx.rowAt(r);
        if (vr.docLine >= doc.lineCount()) continue;

        const std::string& line = doc.lineAt(vr.docLine);
        const int n = static_cast<int>(line.size());
        CHECK(utf8::isCellStart(line, vr.byteBegin) || vr.byteBegin == n);
        CHECK(vr.byteEnd >= vr.byteBegin);
        CHECK(vr.byteEnd <= n);
        CHECK_EQ(utf8::columnOf(line, vr.byteBegin), vr.columnBegin);
        const int firstRow = idx.firstRowOfLine(vr.docLine);
        const int rowsInLine = idx.rowsInLine(vr.docLine);
        CHECK_EQ(vr.firstOfLine, r == firstRow);
        CHECK_EQ(vr.lastOfLine, r == firstRow + rowsInLine - 1);
        if (vr.byteBegin > 0) ++continuations;

        const auto& spans = fb.activeCache().spansFor(vr.docLine);
        auto compare = [&](const std::optional<Normalized>& sel,
                           const std::optional<Normalized>& search,
                           const std::optional<Normalized>& brOpen,
                           const std::optional<Normalized>& brClose,
                           const char* label) {
            StyledRow ref = test_support::buildContentRowReference(
                doc, cur, vp, sel, search, brOpen, brClose, vr, gutterW, textWidth,
                spans);
            StyledRow neu = fb.buildContentRow(
                doc, cur, vp, sel, search, brOpen, brClose, vr, gutterW, textWidth);
            const bool ok = sameStyledRow(ref, neu);
            if (!ok)
                std::fprintf(stderr,
                             "DIFF softwrap real row=%d line=%d bytes=[%d,%d) cols=[%d,%d) overlay=%s\n",
                             r, vr.docLine, vr.byteBegin, vr.byteEnd, vr.columnBegin,
                             vr.columnEnd, label);
            CHECK(ok);
        };

        compare(std::nullopt, std::nullopt, std::nullopt, std::nullopt, "none");
        if (!line.empty()) {
            compare(span1(vr.docLine, 0, n), std::nullopt,
                    span1(vr.docLine, vr.byteBegin,
                          std::min(n, vr.byteBegin + 1)),
                    std::nullopt, "sel linea + bracket");
        }
        ++rows;
    }
    CHECK(rows > 0);
    CHECK(continuations > 0);
}