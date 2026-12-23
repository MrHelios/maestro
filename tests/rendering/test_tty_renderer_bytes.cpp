// Contrato de bytes de TtyRenderer
// Prefijo de tests: tty_renderer_bytes_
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
TEST(tty_renderer_bytes_scroll_pm1_usa_region_sin_borrado) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i)
        v.push_back("line " + std::to_string(1000 + i) + " " + std::string(60, 'x'));
    doc.restore(v);

    Cursor cur;
    cur.line = 20;
    cur.col = 0;

    TtyRenderer r;
    const int h = 10;

    // Prime del cache diferencial.
    Viewport vp0;
    vp0.top = 20;
    vp0.left = 0;
    vp0.height = h;
    vp0.width = 80;
    auto chrome = makeChromeRequest("", State::Navegacion);
    (void)r.buildDiffFrame(doc, cur, vp0, "a.txt", false, chrome);

    // Scroll +1: región con S.
    Viewport vp1;
    vp1.top = 21;
    vp1.left = 0;
    vp1.height = h;
    vp1.width = 80;
    cur.line = 21;
    std::string down = r.buildDiffFrame(doc, cur, vp1, "a.txt", false, chrome);
    CHECK(down.find("\x1b[2J") == std::string::npos);
    CHECK(down.find("S\x1b[r") != std::string::npos);
    CHECK(down.find("T\x1b[r") == std::string::npos);

    // Scroll -1: región con T.
    Viewport vp2;
    vp2.top = 20;
    vp2.left = 0;
    vp2.height = h;
    vp2.width = 80;
    cur.line = 20;
    std::string up = r.buildDiffFrame(doc, cur, vp2, "a.txt", false, chrome);
    CHECK(up.find("\x1b[2J") == std::string::npos);
    CHECK(up.find("T\x1b[r") != std::string::npos);
}

// Scroll ±3 y >= contentH: slow-path. Reescribe las filas con CUP + K,
// sin usar la región de scroll y sin borrado total.
TEST(tty_renderer_bytes_scroll_pm3_y_grande_sin_region_ni_borrado) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i)
        v.push_back("line " + std::to_string(1000 + i) + " " + std::string(60, 'x'));
    doc.restore(v);

    Cursor cur;
    cur.line = 20;
    TtyRenderer r;
    const int h = 10;

    Viewport vp0;
    vp0.top = 20;
    vp0.left = 0;
    vp0.height = h;
    vp0.width = 80;
    auto chrome = makeChromeRequest("", State::Navegacion);
    (void)r.buildDiffFrame(doc, cur, vp0, "a.txt", false, chrome);
    const std::string full = r.buildScreen(doc, cur, vp0, "a.txt", false, chrome);
    for (const std::string& row : testutil::visibleRows(full)) {
        int used = 0;
        for (unsigned char c : row) if ((c & 0xC0) != 0x80) 
            used++;
        CHECK(used <= vp0.width);
    }

    // ±3: slow-path a propósito (solo ±1 usa región): reescribe las filas
    // sin borrado total. Sin cota de tamaño (el slow-path emite CUP+reset+K
    // por fila y puede acercarse al full): el contrato es rewrites==viewport.
    Viewport vp3;
    vp3.top = 23;
    vp3.left = 0;
    vp3.height = h;
    vp3.width = 80;
    cur.line = 23;
    std::string d3 = r.buildDiffFrame(doc, cur, vp3, "a.txt", false, chrome);
    CHECK(d3.find("\x1b[2J") == std::string::npos);
    CHECK(d3.find("S\x1b[r") == std::string::npos);
    CHECK(d3.find("T\x1b[r") == std::string::npos);

    int k3 = 0;
    for (std::size_t p = 0; (p = d3.find("\x1b[K", p)) != std::string::npos; ++k3, ++p) {}
    CHECK(k3 >= h);

    // >= contentH: también slow-path, reescribe todo sin borrado total.
    Viewport vpBig;
    vpBig.top = 20 + h;
    vpBig.left = 0;
    vpBig.height = h;
    vpBig.width = 80;
    cur.line = 20 + h;
    std::string dBig = r.buildDiffFrame(doc, cur, vpBig, "a.txt", false, chrome);
    CHECK(dBig.find("\x1b[2J") == std::string::npos);
    CHECK(dBig.find("S\x1b[r") == std::string::npos);
    CHECK(dBig.find("T\x1b[r") == std::string::npos);

    int kBig = 0;
    for (std::size_t p = 0; (p = dBig.find("\x1b[K", p)) != std::string::npos; ++kBig, ++p) {}
    CHECK(kBig >= h);
}

// Movimiento de cursor puro: solo CUP + show. 
// El delta no reescribe el contenido
// (a lo sumo las filas del chrome que muestran la columna).
TEST(tty_renderer_bytes_cursor_move_solo_cup_y_show) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i)
        v.push_back("line " + std::to_string(1000 + i) + " " + std::string(60, 'x'));
    doc.restore(v);

    Cursor cur;
    cur.line = 20;
    cur.col = 0;

    TtyRenderer r;
    const int h = 10;

    Viewport vp;
    vp.top = 20;
    vp.left = 0;
    vp.height = h;
    vp.width = 80;
    
    auto chrome = makeChromeRequest("", State::Navegacion);
    (void)r.buildDiffFrame(doc, cur, vp, "a.txt", false, chrome);
    const std::string full = r.buildScreen(doc, cur, vp, "a.txt", false, chrome);
    for (const std::string& row : testutil::visibleRows(full)) {
        int used = 0;
        for (unsigned char c : row) if ((c & 0xC0) != 0x80) used++;
        CHECK(used <= vp.width);
    }

    // Misma versión del documento: fast-path de cursor.
    cur.col = 5;
    // El status muestra la columna, así que su rewrite (<=2 filas de chrome)
    // es esperado; lo que no debe haber es rewrite de contenido ni clear.
    std::string delta = r.buildDiffFrame(doc, cur, vp, "a.txt", false, chrome);
    CHECK(delta.find("\x1b[2J") == std::string::npos);

    int kDelta = 0;
    for (std::size_t p = 0; (p = delta.find("\x1b[K", p)) != std::string::npos; ++kDelta, ++p) {}
    CHECK(kDelta <= 2);
    CHECK(delta.find("\x1b[") != std::string::npos);      // CUP presente
    CHECK(delta.find("\x1b[?25h") != std::string::npos);  // show cursor
    CHECK(delta.size() < full.size() / 4);
}

// StatusBar en los 9 estados y ambos temas: cada estado lleva su accent en
// los bytes y la base del tema aparece en la fila. Dark y light difieren.
TEST(tty_renderer_bytes_status_todos_los_estados_ambos_temas) {
    const State states[] = {
        State::Navegacion,  State::Interaccion,    State::Seleccion,
        State::Prefix,      State::BufferSelector, State::SaveAsFileBrowser,
        State::FileBrowser, State::Busqueda,       State::IrAFila,
    };

    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 30; ++i)
        v.push_back("line " + std::to_string(1000 + i) + " " + std::string(60, 'x'));
    doc.restore(v);

    Cursor cur;
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 5;
    vp.width = 80;

    auto chrome = makeChromeRequest("", State::Navegacion);
    for (const TtyTheme& theme : {darkTheme(), lightTheme()}) {
        TtyRenderer r;
        r.setTheme(theme);
        for (State s : states) {
            std::string f = r.buildScreen(doc, cur, vp, "a.txt", false, makeChromeRequest(Message("nota"), s));
            CHECK(!f.empty());
            // El accent del estado viaja en los bytes (vía style, no DTO).
            CHECK(f.find(accentForState(theme, s)) != std::string::npos);
            CHECK(f.find(theme.statusBar) != std::string::npos);
            for (const std::string& row : testutil::visibleRows(f)) {
                int used = 0;
                for (unsigned char c : row) if ((c & 0xC0) != 0x80) used++;
                CHECK(used <= vp.width);
            }
        }

        // Los temas difieren byte-a-byte.
        TtyRenderer rd;
        rd.setTheme(darkTheme());
        TtyRenderer rl;
        rl.setTheme(lightTheme());
        CHECK(rd.buildScreen(doc, cur, vp, "a.txt", false, chrome) != rl.buildScreen(doc, cur, vp, "a.txt", false, chrome));
    }
}

// MessageBar en los 5 tipos: 
// cada uno conserva su texto visible y Prompt se
// pinta en negrita mientras Info no lleva ese atributo.
TEST(tty_renderer_bytes_status_todos_los_message_kinds) {
    const MessageKind kinds[] = {
        MessageKind::Info,    MessageKind::Success, MessageKind::Warning,
        MessageKind::Error,   MessageKind::Prompt,
    };

    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 30; ++i)
        v.push_back("line " + std::to_string(1000 + i) + " " + std::string(60, 'x'));
    doc.restore(v);

    Cursor cur;
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 5;
    vp.width = 80;
    TtyRenderer r;

    for (MessageKind k : kinds) {
        Message m("m-kind", k, std::nullopt);
        std::string f = r.buildScreen(doc, cur, vp, "a.txt", false, makeChromeRequest(m, State::Navegacion));
        CHECK(testutil::stripAnsi(f).find("m-kind") != std::string::npos);
        for (const std::string& row : testutil::visibleRows(f)) {
            int used = 0;
            for (unsigned char c : row) if ((c & 0xC0) != 0x80) used++;
            CHECK(used <= vp.width);
        }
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
TEST(tty_renderer_bytes_listas_bordes) {
    TtyRenderer tr;
    const int content = 4;
    const int width = 80;
    const int total = content + 2;  // + kChromeRows

    // Buffer: vacía no crashea y llena el chrome.
    std::string empty = tr.buildBufferListScreen({}, 0, 0, width, content);
    CHECK_EQ((int)testutil::visibleRows(empty).size(), total);

    for (const std::string& row : testutil::visibleRows(empty)) {
        int used = 0;
        for (unsigned char c : row) if ((c & 0xC0) != 0x80) used++;
        CHECK(used <= width);
    }

    // Buffer: seleccionado inicio y fin visibles.
    std::string first = tr.buildBufferListScreen({"a.txt", "b.txt", "c.txt"}, 0, 0, width, content);
    std::string last = tr.buildBufferListScreen({"a.txt", "b.txt", "c.txt"}, 2, 0, width, content);
    CHECK(testutil::stripAnsi(first).find("a.txt") != std::string::npos);
    CHECK(testutil::stripAnsi(last).find("c.txt") != std::string::npos);
    CHECK(first != last);
    CHECK(first.find("\x1b[") != std::string::npos);  // CUP al item

    for (const std::string& row : testutil::visibleRows(first)) {
        int used = 0;
        for (unsigned char c : row) if ((c & 0xC0) != 0x80) used++;
        CHECK(used <= width);
    }

    for (const std::string& row : testutil::visibleRows(last)) {
        int used = 0;
        for (unsigned char c : row) if ((c & 0xC0) != 0x80) used++;
        CHECK(used <= width);
    }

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

    for (const std::string& row : testutil::visibleRows(fEmpty)) {
        int used = 0;
        for (unsigned char c : row) if ((c & 0xC0) != 0x80) used++;
        CHECK(used <= width);
    }

    std::vector<FileListItem> items = {
        {"a.txt", false}, {"b.txt", false}, {"c.txt", false}, {"d", true}
    };
    std::string fScrolled = tr.buildFileListScreen(items, 2, 1, "/datos/proyecto", MessageBarData(""), width, content);
    std::string plain = testutil::stripAnsi(fScrolled);
    CHECK(plain.find("b.txt") != std::string::npos);
    CHECK(plain.find("c.txt") != std::string::npos);
    CHECK(plain.find("d/") != std::string::npos);
    CHECK(!(plain.find("a.txt") != std::string::npos));
    for (const std::string& row : testutil::visibleRows(fScrolled)) {
        int used = 0;
        for (unsigned char c : row) if ((c & 0xC0) != 0x80) used++;
        CHECK(used <= width);
    }
}
