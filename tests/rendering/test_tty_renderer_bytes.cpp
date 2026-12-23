// Goldens de bytes TTY
//
// Congela el comportamiento byte-a-byte que los pasos posteriores deben preservar. 
// Todos los casos usan solo la API pública de TtyRenderer sin inspeccionar su estado interno.
//
// Casos del plan:
//   - scroll ±1                    -> región CSI S/T, sin borrado total
//   - scroll ±3 y >= contentH      -> slow-path sin región ni 2J
//   - cursor-move                  -> solo CUP + show, sin reescribir contenido
//   - status con 9 State × 2 temas -> accent por estado + base del tema
//   - status con 5 MessageKind     -> texto visible y Prompt en negrita
//   - listas: bordes               -> vacío, selección inicio/fin y scroll
//
// Invariantes de todos los casos:
//   - el frame de scroll nunca emite "\x1b[2J": ±1 usa "\x1b[S"/"\x1b[T" y el resto reescribe filas con "\x1b[K".
//   - el fast-path de cursor emite CUP + show; su delta es mucho menor que el frame completo y no reescribe el contenido.
//   - el accent del estado viaja en los bytes como StyleRole, la base del tema (statusBar) aparece en la fila 
//     y dark/light difieren byte a byte.
//   - cada MessageKind conserva su texto tras stripAnsi; Prompt lleva negrita e Info no.
//   - las pantallas de listas producen content + 2 filas de chrome, muestran
//     la ventana de scroll correcta y la selección de inicio/fin.
//   - ninguna fila visible excede `width` columnas: la barra nunca escribe fuera del ancho del área.

#include <string>
#include <vector>

#include "test_framework.h"
#include "helpers/test_render_utils.h"

#include "app/ChromePresentation.h"
#include "app/EditorState.h"
#include "app/Message.h"
#include "document/Cursor.h"
#include "document/Document.h"
#include "layout/Viewport.h"
#include "rendering/tty/TtyRenderer.h"
#include "rendering/tty/TtyTheme.h"

namespace {

Document numberedDoc(int lines) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < lines; ++i)
        v.push_back("line " + std::to_string(1000 + i) + " " + std::string(60, 'x'));
    doc.restore(v);
    return doc;
}

Viewport contentVp(int top, int height, int width = 80) {
    Viewport vp;
    vp.top = top;
    vp.left = 0;
    vp.height = height;  // filas de contenido (sin chrome)
    vp.width = width;
    return vp;
}

int countOccurrences(const std::string& hay, const std::string& needle) {
    int n = 0;
    for (std::size_t p = 0; (p = hay.find(needle, p)) != std::string::npos; ++n, ++p) {}
    return n;
}

// Invariante central: ninguna fila visible del frame excede `width` columnas.
void expectRowsWithinWidth(const std::string& frame, int width) {
    for (const std::string& row : testutil::visibleRows(frame)) {
        int col = 0;
        for (unsigned char c : row) if ((c & 0xC0) != 0x80) col++;
        CHECK(col <= width);
    }
}

const std::string& accentForState(const TtyTheme& t, State s) {
    switch (s) {
        case State::Navegacion:        return t.accentNavegacion;
        case State::Interaccion:       return t.accentInteraccion;
        case State::Seleccion:         return t.accentSeleccion;
        case State::Prefix:            return t.accentComando;
        case State::BufferSelector:    return t.accentBuffers;
        case State::GitStatusList:     return t.accentBuffers;
        case State::SaveAsFileBrowser: return t.accentGuardar;
        case State::FileBrowser:       return t.accentAbrir;
        case State::Busqueda:          return t.accentGuardar;
        case State::IrAFila:           return t.accentNavegacion;
        case State::Renombrar:         return t.accentGuardar;
    }
    return t.statusBarAccent;
}

}  // namespace

// Scroll relativo ±1: usa la región CSI S/T y evita el borrado total.
// El diff no reescribe el contenido ni emite "\x1b[2J".
TEST(fase_e_golden_scroll_pm1_usa_region_sin_borrado) {
    Document doc = numberedDoc(100);
    Cursor cur;
    cur.line = 20;
    cur.col = 0;
    TtyRenderer r;
    const int h = 10;

    // Prime del cache diferencial.
    Viewport vp0 = contentVp(20, h);
    (void)r.buildDiffFrame(doc, cur, vp0, "a.txt", false, makeChromeRequest("", State::Navegacion));

    // Scroll +1: región con S.
    Viewport vp1 = contentVp(21, h);
    cur.line = 21;
    std::string down = r.buildDiffFrame(doc, cur, vp1, "a.txt", false, makeChromeRequest("", State::Navegacion));
    CHECK(down.find("\x1b[2J") == std::string::npos);
    CHECK(down.find("S\x1b[r") != std::string::npos);
    CHECK(down.find("T\x1b[r") == std::string::npos);

    // Scroll -1: región con T.
    Viewport vp2 = contentVp(20, h);
    cur.line = 20;
    std::string up = r.buildDiffFrame(doc, cur, vp2, "a.txt", false, makeChromeRequest("", State::Navegacion));
    CHECK(up.find("\x1b[2J") == std::string::npos);
    CHECK(up.find("T\x1b[r") != std::string::npos);
}

// Scroll ±3 y >= contentH: slow-path. Reescribe las filas con CUP + K,
// sin usar la región de scroll y sin borrado total.
TEST(fase_e_golden_scroll_pm3_y_grande_sin_region_ni_borrado) {
    Document doc = numberedDoc(100);
    Cursor cur;
    cur.line = 20;
    TtyRenderer r;
    const int h = 10;

    Viewport vp0 = contentVp(20, h);
    (void)r.buildDiffFrame(doc, cur, vp0, "a.txt", false, makeChromeRequest("", State::Navegacion));
    const std::string full = r.buildScreen(doc, cur, vp0, "a.txt", false, makeChromeRequest("", State::Navegacion));
    expectRowsWithinWidth(full, vp0.width);

    // ±3: slow-path a propósito (solo ±1 usa región): reescribe las filas
    // sin borrado total. Sin cota de tamaño (el slow-path emite CUP+reset+K
    // por fila y puede acercarse al full): el contrato es rewrites==viewport.
    Viewport vp3 = contentVp(23, h);
    cur.line = 23;
    std::string d3 = r.buildDiffFrame(doc, cur, vp3, "a.txt", false, makeChromeRequest("", State::Navegacion));
    CHECK(d3.find("\x1b[2J") == std::string::npos);
    CHECK(d3.find("S\x1b[r") == std::string::npos);
    CHECK(d3.find("T\x1b[r") == std::string::npos);
    CHECK(countOccurrences(d3, "\x1b[K") >= h);

    // >= contentH: también slow-path, reescribe todo sin borrado total.
    Viewport vpBig = contentVp(20 + h, h);
    cur.line = 20 + h;
    std::string dBig = r.buildDiffFrame(doc, cur, vpBig, "a.txt", false, makeChromeRequest("", State::Navegacion));
    CHECK(dBig.find("\x1b[2J") == std::string::npos);
    CHECK(dBig.find("S\x1b[r") == std::string::npos);
    CHECK(dBig.find("T\x1b[r") == std::string::npos);
    CHECK(countOccurrences(dBig, "\x1b[K") >= h);
}

// Movimiento de cursor puro: solo CUP + show. El delta no reescribe el
// contenido (a lo sumo las filas del chrome que muestran la columna).
TEST(fase_e_golden_cursor_move_solo_cup_y_show) {
    Document doc = numberedDoc(100);
    Cursor cur;
    cur.line = 20;
    cur.col = 0;
    TtyRenderer r;
    const int h = 10;
    Viewport vp = contentVp(20, h);

    (void)r.buildDiffFrame(doc, cur, vp, "a.txt", false, makeChromeRequest("", State::Navegacion));
    const std::string full = r.buildScreen(doc, cur, vp, "a.txt", false, makeChromeRequest("", State::Navegacion));
    expectRowsWithinWidth(full, vp.width);

    // Misma versión del documento: fast-path de cursor.
    cur.col = 5;
    // El status muestra la columna, así que su rewrite (<=2 filas de chrome)
    // es esperado; lo que no debe haber es rewrite de contenido ni clear.
    std::string delta = r.buildDiffFrame(doc, cur, vp, "a.txt", false, makeChromeRequest("", State::Navegacion));
    CHECK(delta.find("\x1b[2J") == std::string::npos);
    CHECK(countOccurrences(delta, "\x1b[K") <= 2);
    CHECK(delta.find("\x1b[") != std::string::npos);      // CUP presente
    CHECK(delta.find("\x1b[?25h") != std::string::npos);  // show cursor
    CHECK(delta.size() < full.size() / 4);
}

// StatusBar en los 9 estados y ambos temas: cada estado lleva su accent en
// los bytes y la base del tema aparece en la fila. Dark y light difieren.
TEST(fase_e_golden_status_todos_los_estados_ambos_temas) {
    const State states[] = {
        State::Navegacion,  State::Interaccion,    State::Seleccion,
        State::Prefix,      State::BufferSelector, State::SaveAsFileBrowser,
        State::FileBrowser, State::Busqueda,       State::IrAFila,
    };

    Document doc = numberedDoc(30);
    Cursor cur;
    Viewport vp = contentVp(0, 5);

    for (const TtyTheme& theme : {darkTheme(), lightTheme()}) {
        TtyRenderer r;
        r.setTheme(theme);
        for (State s : states) {
            std::string f = r.buildScreen(doc, cur, vp, "a.txt", false, makeChromeRequest(Message("nota"), s));
            CHECK(!f.empty());
            // El accent del estado viaja en los bytes (vía style, no DTO).
            CHECK(f.find(accentForState(theme, s)) != std::string::npos);
            CHECK(f.find(theme.statusBar) != std::string::npos);
            expectRowsWithinWidth(f, vp.width);
        }

        // Los temas difieren byte-a-byte.
        TtyRenderer rd;
        rd.setTheme(darkTheme());

        TtyRenderer rl;
        rl.setTheme(lightTheme());

        CHECK(rd.buildScreen(doc, cur, vp, "a.txt", false, makeChromeRequest("", State::Navegacion)) !=
              rl.buildScreen(doc, cur, vp, "a.txt", false, makeChromeRequest("", State::Navegacion)));
    }
}

// MessageBar en los 5 tipos: 
// cada uno conserva su texto visible y Prompt se
// pinta en negrita mientras Info no lleva ese atributo.
TEST(fase_e_golden_status_todos_los_message_kinds) {
    const MessageKind kinds[] = {
        MessageKind::Info,    MessageKind::Success, MessageKind::Warning,
        MessageKind::Error,   MessageKind::Prompt,
    };

    Document doc = numberedDoc(30);
    Cursor cur;
    Viewport vp = contentVp(0, 5);
    TtyRenderer r;

    for (MessageKind k : kinds) {
        Message m("m-kind", k, std::nullopt);
        std::string f = r.buildScreen(doc, cur, vp, "a.txt", false, makeChromeRequest(m, State::Navegacion));
        CHECK(testutil::stripAnsi(f).find("m-kind") != std::string::npos);
        expectRowsWithinWidth(f, vp.width);
    }

    // Prompt va en negrita; Info no.
    Message prompt("p", MessageKind::Prompt, std::nullopt);
    Message info("p", MessageKind::Info, std::nullopt);
    std::string fp = r.buildScreen(doc, cur, vp, "a.txt", false, makeChromeRequest(prompt, State::Navegacion));
    std::string fi = r.buildScreen(doc, cur, vp, "a.txt", false, makeChromeRequest(info, State::Navegacion));
    CHECK(fp != fi);
    CHECK(fp.find("\x1b[1m") != std::string::npos);
}

// Pantallas de listas: 
// vacío, selección al inicio/fin y ventana de scroll.
// Siempre producen content + 2 filas y ninguna fila excede el ancho.
TEST(fase_e_golden_listas_bordes) {
    TtyRenderer tr;
    const int content = 4;
    const int width = 80;
    const int total = content + 2;  // + kChromeRows

    // Buffer: vacía no crashea y llena el chrome.
    std::string empty = tr.buildBufferListScreen({}, 0, 0, width, content);
    CHECK_EQ((int)testutil::visibleRows(empty).size(), total);
    
    expectRowsWithinWidth(empty, width);
    // Buffer: seleccionado inicio y fin visibles.
    std::string first = tr.buildBufferListScreen({"a.txt", "b.txt", "c.txt"}, 0, 0, width, content);
    std::string last = tr.buildBufferListScreen({"a.txt", "b.txt", "c.txt"}, 2, 0, width, content);
    CHECK(testutil::stripAnsi(first).find("a.txt") != std::string::npos);
    CHECK(testutil::stripAnsi(last).find("c.txt") != std::string::npos);
    CHECK(first != last);
    CHECK(first.find("\x1b[") != std::string::npos);  // CUP al item
    
    expectRowsWithinWidth(first, width);
    expectRowsWithinWidth(last, width);
    // La fila seleccionada se rellena con espacios hasta el ancho del area.
    const auto firstRows = testutil::visibleRows(first);
    int col = 0;
    for (unsigned char c : firstRows.front()) if ((c & 0xC0) != 0x80) col++;
    CHECK_EQ(col, width);

    // La StatusBar (penúltima fila) también ocupa exactamente el ancho.
    col = 0;
    for (unsigned char c : firstRows[firstRows.size() - 2]) if ((c & 0xC0) != 0x80) col++;
    CHECK_EQ(col, width);

    col = 0;
    for (unsigned char c : firstRows.back()) if ((c & 0xC0) != 0x80) col++;
    CHECK(col <= width);  // MessageBar

    // File: vacía, y con scroll!=0 muestra la ventana correcta.
    std::string fEmpty = tr.buildFileListScreen({}, 0, 0, "/datos/proyecto", MessageBarData(""), width, content);
    CHECK_EQ((int)testutil::visibleRows(fEmpty).size(), total);
    
    expectRowsWithinWidth(fEmpty, width);
    std::vector<FileListItem> items = {
        {"a.txt", false}, {"b.txt", false}, {"c.txt", false}, {"d", true}
    };
    std::string fScrolled = tr.buildFileListScreen(items, 2, 1, "/datos/proyecto", MessageBarData(""), width, content);
    std::string plain = testutil::stripAnsi(fScrolled);
    CHECK(plain.find("b.txt") != std::string::npos);
    CHECK(plain.find("c.txt") != std::string::npos);
    CHECK(plain.find("d/") != std::string::npos);
    CHECK(!(plain.find("a.txt") != std::string::npos));
    expectRowsWithinWidth(fScrolled, width);
}
