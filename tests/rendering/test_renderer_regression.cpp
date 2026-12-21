// Tests de regresion del renderer
// Cubren las combinaciones de tamaño de documento y de terminal que la suite existente
// no recorre de forma sistematica, y verifican el invariante central del cambio visual
// Suite principalmente geometrica: verifica cotas de ancho y UTF-8 valido.
//
// Casos cubiertos:
//   - tamano del documento: vacio, 1, 9, 10, 99, 100, 999 y 1000 lineas
//     (incl. el cambio de digito del gutter en 9->10 y 99->100);
//   - contenido UTF-8 (acentos, guiones largos, emoji);
//   - seleccion: simple, multilinea, y linea vacia seleccionada;
//   - terminal pequena (muy angosta) y terminal grande.
//
// El invariante que se chequea para cada frame es:
//   1. el numero de filas visibles es exactamente `content + kChromeRows`;
//   2. ninguna fila visible supera `width` columnas;
//   3. la fila fija de la barra llena EXACTAMENTE `width` columnas;
//   4. la MessageBar jamas supera `width`;
//   5. el frame produce UTF-8 valido (ningun multibyte partido).

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "test_framework.h"
#include "helpers/test_render_utils.h"

#include "document/Document.h"
#include "document/Cursor.h"
#include "layout/Gutter.h"
#include "layout/Layout.h"
#include "base/utf8.h"
#include "layout/Viewport.h"
#include "app/ChromePresentation.h"
#include "app/Message.h"
#include "rendering/tty/TtyRenderer.h"

namespace {

using testutil::stripAnsi;
using testutil::validUtf8;
using testutil::visibleRows;

// -- Frames de cada pantalla

// Editor: documento de `lines`, `content` filas de contenido, `width` cols.
std::string frameEditor(const std::vector<std::string>& lines,
                        int content, int width,
                        const std::optional<Selection>& sel = std::nullopt,
                        const std::string& msg = "") {
    Document doc;
    doc.restore(lines);
    Viewport vp;
    vp.top = 0;
    vp.height = content;
    vp.width = width;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;
    TtyRenderer r;
    return r.buildScreen(doc, cur, vp, "/ruta/proyecto/archivo.txt",
                         false, makeChromeRequest(Message(msg), State::Navegacion), sel);
}

// BufferSelector: lista de `n` nombres.
std::string frameBuffer(int n, int content, int width, int selected = 0) {
    std::vector<std::string> names;
    for (int i = 0; i < n; ++i)
        names.push_back("buffer_" + std::to_string(i) + ".txt");
    TtyRenderer tr;
    return tr.buildBufferListScreen(names, selected, 0, width, content);
}

// FileBrowser: lista de `n` archivos con una ruta y un mensaje de ayuda.
std::string frameFile(int n, int content, int width) {
    std::vector<FileListItem> items;
    for (int i = 0; i < n; ++i)
        items.push_back({"archivo_" + std::to_string(i) + ".cpp", false});
    TtyRenderer tr;
    return tr.buildFileListScreen(items, 0, 0, "/datos/proyecto",
                                     MessageBarData("ayuda: direcc de naveg"), width, content);
}

// -- Invariante global de regresion

// Verifica los 5 puntos del encabezado del archivo sobre un frame armado con
// `content` filas de contenido y `width` columnas.
// Es el corazon de la suite:
// cada caso lo llama y asi se garantiza que NINGUN tamano de documento o de
// terminal rompe la cota de ancho ni la validez UTF-8.
void checkFrameWithinBounds(const std::string& frame, int content, int width) {
    const auto rows = visibleRows(frame);

    // 1. El frame tiene exactamente content + kChromeRows filas visibles.
    CHECK_EQ((int)rows.size(), content + kChromeRows);

    // 2. Ninguna fila (contenido, barra fija ni mensajes) supera `width`.
    for (const std::string& r : rows) {
        int col = 0;
        for (unsigned char c : r) if ((c & 0xC0) != 0x80) col++;
        CHECK(col <= width);
        CHECK(validUtf8(r));
    }

    // 3/4. La fila fija llena exactamente el ancho; la de mensajes no lo pasa.
    CHECK((int)rows.size() >= kChromeRows);
    const int barRow = static_cast<int>(rows.size()) - kChromeRows;
    int col = 0;
    for (unsigned char c : rows[barRow]) if ((c & 0xC0) != 0x80) col++;
    CHECK_EQ(col, width);

    col = 0;
    for (unsigned char c : rows[static_cast<int>(rows.size()) - 1]) if ((c & 0xC0) != 0x80) col++;
    CHECK(col <= width);
}

} // namespace

// Tamaño del documento: vacio, 1, 9, 10, 99, 100, 999 y 1000 lineas.
// Cada tamaño se dibuja con una terminal estrecha y una ancha, y el frame debe
// respetar la cota de ancho y producir UTF-8 valido.
TEST(regression_document_sizes_varied) {
    auto makeDocument = [](int lineCount) {
        std::vector<std::string> doc;
        doc.reserve(lineCount);

        for (int i = 0; i < lineCount; ++i) {
            doc.push_back("linea " + std::to_string(i + 1));
        }

        return doc;
    };

    auto checkDocumentBounds = [](const std::vector<std::string>& doc) {
        for (int width : {15, 40, 200}) {
            for (int content : {5, 22}) {
                auto f = frameEditor(doc, content, width);
                checkFrameWithinBounds(f, content, width);
            }
        }
    };

    checkDocumentBounds({""}); // Vacio: una linea vacia.

    for (int lineCount : {1, 9, 10, 99, 100, 999, 1000}) {
        checkDocumentBounds(makeDocument(lineCount));
    }
}

// Seleccion:
// simple dentro de una linea, multilinea, y linea vacia atravesada por la seleccion
// por la seleccion. Con y sin terminal estrecha, midiendo columna a columna.
// Seleccion (0,0)..(0,5) -> "hello" en la fila 0.
TEST(regression_selection_single_line) {
    const std::vector<std::string> lines = {"hello world", "segunda", "tercera"};
    Selection sel;

    sel.anchor = Position{0, 0};
    sel.position = Position{0, 5};
    for (int width : {15, 40}) {
        std::string f = frameEditor(lines, 6, width, sel);
        checkFrameWithinBounds(f, 6, width);
    }
}

// (0,0)..(3,2): atraviesa todas las filas.
TEST(regression_selection_multiline) {
    const std::vector<std::string> lines = {"hello", "world", "foo", "bar"};
    Selection sel;

    sel.anchor = Position{0, 0};
    sel.position = Position{3, 2};
    for (int width : {15, 40}) {
        std::string f = frameEditor(lines, 6, width, sel);
        checkFrameWithinBounds(f, 6, width);
    }
}

// Seleccion (0,1)..(2,1): la fila 1 es vacia y queda dentro del rango.
TEST(regression_selection_empty_line) {
    const std::vector<std::string> lines = {"a", "", "b"};
    Selection sel;

    sel.anchor = Position{0, 1};
    sel.position = Position{2, 1};
    for (int width : {15, 40}) {
        std::string f = frameEditor(lines, 6, width, sel);
        checkFrameWithinBounds(f, 6, width);
    }
}

// Seleccion "hacia atras" (cursor < anchor):
// normaliza y el resultado visual (contenido y barra, cursor en 0,0) no debe cambiar.
TEST(regression_selection_reverse_direction) {
    const std::vector<std::string> lines = {"hello world", "segunda"};
    Selection fwd; fwd.anchor = Position{0, 0}; fwd.position = Position{0, 5};
    Selection rev; rev.anchor = Position{0, 5}; rev.position = Position{0, 0};
    std::string a = frameEditor(lines, 6, 40, fwd);
    std::string b = frameEditor(lines, 6, 40, rev);
    checkFrameWithinBounds(a, 6, 40);
    checkFrameWithinBounds(b, 6, 40);
    auto ra = visibleRows(a);
    auto rb = visibleRows(b);
    CHECK_EQ((int)ra.size(), (int)rb.size());
    for (int i = 0; i < (int)ra.size(); ++i) CHECK_EQ(ra[i], rb[i]);
}

// Contenido UTF-8:
// acentos, guiones largos y emoji mezclados.
// El gutter se resta del ancho, asi que el recorte de columnas no debe partir multibyte.
// NOTA:
// los literales con secuencias hex seguidas de [a-f0-9]
// se dividen en trozos contiguos para que \x no "coma" los digitos hex
// del texto (greedy): "ma\xc3\xb1" + "ana", etc.
TEST(regression_utf8_content) {
    const std::vector<std::string> lines = {
        "caf\xc3\xa9 y \xe2\x80\x94 guion",
        "ma\xc3\xb1" "ana \xf0\x9f\x98\x80 emoji",
        "abc\xe2\x80\x94" "def",
        "\xc3\xa9\xc3\xa9\xc3\xa9",
    };

    for (int width : {10, 15, 25, 60}) {
        std::string f = frameEditor(lines, 6, width);
        checkFrameWithinBounds(f, 6, width);
        const auto rows = visibleRows(f);
        int gw = gutterWidth((int)lines.size(), width);
        int tw = std::max(0, width - gw);
        for (size_t i = 0; i < lines.size() && (int)i < 6; ++i) {
            std::string row = rows[i];
            CHECK(validUtf8(row));

            std::string textPart = row.size() > (size_t)gw ? row.substr(gw) : "";
            // La fila actual se trunca y se rellena; las demas usan
            // utf8::range, que puede incluir una celda ancha que empieza
            // antes del borde (misma semantica que FrameBuilder).
            std::string expected = ((int)i == 0)
                                       ? utf8::truncate(lines[i], tw)
                                       : std::string(utf8::range(lines[i], 0, tw));
            if ((int)i == 0) {
                std::string padded = expected;
                int col = 0;
                for (unsigned char c : expected) if ((c & 0xC0) != 0x80) col++;
                int pad = tw - col;
                if (pad > 0) padded.append(pad, ' ');
                CHECK_EQ(textPart, padded);
            } else {
                CHECK_EQ(textPart, expected);
            }
            CHECK(validUtf8(textPart));
            CHECK(validUtf8(expected));
        }
    }
}

// Terminal MUY pequena:
// el gutter no puede desbordarse en anchos menores que el.
// Es el caso que antes del fix podia escribir fuera de la
// terminal en la fila de documentos con numeros de linea.
TEST(regression_terminal_extremely_narrow) {
    std::vector<std::string> doc;
    for (int i = 0; i < 100; ++i) doc.push_back("linea " + std::to_string(i + 1));
    for (int width = 1; width <= 5; ++width) {
        std::string f = frameEditor(doc, 6, width);
        checkFrameWithinBounds(f, 6, width);
    }
}

// Terminal peque/moderada, barriendo un rango de anchos donde el gutter se recorta contra el ancho.
TEST(regression_terminal_narrow_sweep) {
    std::vector<std::string> doc;
    for (int i = 0; i < 100; ++i) doc.push_back("linea " + std::to_string(i + 1));
    for (int width = 3; width <= 25; ++width) {
        std::string f = frameEditor(doc, 10, width);
        checkFrameWithinBounds(f, 10, width);
    }
}

TEST(regression_terminal_large) {
    std::vector<std::string> doc;
    for (int i = 0; i < 1000; ++i) doc.push_back("linea " + std::to_string(i + 1));
    std::string f = frameEditor(doc, 30, 400);
    checkFrameWithinBounds(f, 30, 400);
}

// Gutter y recorte de columnas:
// con 100 lineas y una terminal estrecha, el numero de linea no debe desbordar;
// el gutter se recorta al ancho disponible y la fila sigue dentro de la cota.
// Verifica especificamente el centrado y el recorte (cola del numero).
TEST(regression_gutter_clamped_at_narrow_width) {
    auto makeDocument = [](int count) {
        std::vector<std::string> lines;
        lines.reserve(count);

        for (int i = 0; i < count; ++i)
            lines.push_back("linea " + std::to_string(i + 1));

        return lines;
    };

    auto checkGutter = [](const std::string& frame,int top,int lineCount,int width) {
        const auto rows = visibleRows(frame);
        const GutterMetrics gm = gutterMetrics(lineCount, width);

        for (int row = 0; row < 6; ++row) {
            const int docLine = top + row + 1;

            std::string num = std::to_string(docLine);
            if ((int)num.size() > gm.numberField) num = num.substr(num.size() - gm.numberField);

            const int pad = std::max(0, gm.numberField - (int)num.size());

            const std::string expected = std::string(gm.markerField, ' ') +
                                         std::string(pad, ' ') + num +
                                         std::string(gm.gap, ' ');

            const std::string actual = rows[row].substr(0, std::min(rows[row].size(),(size_t)gm.total));
            CHECK_EQ(actual, expected);

            int col = 0;
            for (unsigned char c : rows[row]) if ((c & 0xC0) != 0x80) col++;
            CHECK(col <= width);
        }
    };

    auto checkFrameAt = [](const std::vector<std::string>& lines,int top,int width) {
        Document doc;
        doc.restore(lines);

        Viewport vp;
        vp.top = top;
        vp.height = 6;
        vp.width = width;

        Cursor cur;
        cur.line = top;

        TtyRenderer renderer;
        return renderer.buildScreen(
            doc, cur, vp, "/ruta/proyecto/archivo.txt", false,
            makeChromeRequest(Message(""), State::Navegacion),
            std::nullopt
        );
    };

    // 100 líneas: números recortados en terminales muy estrechas.
    const auto doc100 = makeDocument(100);

    for (int width = 2; width <= 8; ++width) {
        const auto frame = frameEditor(doc100, 6, width);

        checkFrameWithinBounds(frame, 6, width);
        checkGutter(frame, 0, 100, width);
    }

    // 1000 líneas: comprobar también los extremos del documento.
    const auto doc1000 = makeDocument(1000);
    const int lastTop = (int)doc1000.size() - 6;

    for (int width = 3; width <= 6; ++width) {
        for (int top : {0, lastTop}) {
            const auto frame = checkFrameAt(doc1000, top, width);

            checkFrameWithinBounds(frame, 6, width);

            if (top == lastTop)
                checkGutter(frame, top, 1000, width);
        }
    }
}

// BufferSelector y FileBrowser:
// para todos los tamaños de lista y anchos de terminal, incluidas las muy estrechas.
TEST(regression_list_selector_sizes) {
    for (int n : {0, 1, 5, 22, 100}) {
        for (int width : {5, 20, 80}) {
            for (int content : {5, 22}) {
                std::string f = frameBuffer(n, content, width);
                checkFrameWithinBounds(f, content, width);
            }
        }
    }
}

TEST(regression_list_filebrowser_sizes) {
    for (int n : {0, 1, 5, 22, 100}) {
        for (int width : {5, 20, 80}) {
            for (int content : {5, 22}) {
                std::string f = frameFile(n, content, width);
                checkFrameWithinBounds(f, content, width);
            }
        }
    }
}
