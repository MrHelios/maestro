// Tests del tema de colores:
// el tema es un único conjunto de estilos que define cómo se ve la interfaz
// Estos tests comprueban que todas las pantallas usan ese mismo tema:
// si el tema cambia, el dibujo cambia; no hay colores fijos escondidos en cada componente.
//
// Casos del plan:
//   - tema por defecto igual al anterior        -> mismos colores ANSI
//   - lenguaje visual nuevo                     -> gutter, marcador, lista activa, prompt, [*] y accents
//   - editor: fila actual y selección           -> usan currentLine / selection
//   - lista de buffers: item activo             -> usa listSelected, no selection
//   - lista de archivos: item activo            -> usa listSelected, no selection
//   - chrome: un color por segmento             -> base, nombre, estado y mensaje
//   - tema claro: indicador [*]                 -> se pinta con statusBarModified
//   - propagación a todas las pantallas         -> editor, buffers y archivos
//   - fondo de la barra de estado               -> cada reset restaura el fondo
//   - MAESTRO_BRANCH_ICON -> plain: ├ (U+251C); otros/sin definir: U+E0A0
//
// Invariantes de todos los casos:
//   - mismo tema + mismos datos == mismos bytes: el dibujo depende solo del
//     tema y del contenido, sin colores fijos escondidos en los componentes.
//   - cambiar un campo del tema cambia únicamente lo que lo usa.
//   - selection y listSelected son roles distintos
//   - en el chrome, cada reset reafirma el fondo: la fila queda cubierta de borde a borde, sin franjas sin fondo.
//   - ninguna fila visible excede el ancho del área y la fila de la barra lo llena exactamente.

#include <cstdlib>
#include <string>
#include <vector>

#include "test_framework.h"
#include "helpers/test_render_utils.h"

#include "app/ChromePresentation.h"
#include "document/Document.h"
#include "document/Cursor.h"
#include "layout/Layout.h"
#include "layout/Viewport.h"
#include "rendering/tty/TtyTheme.h"
#include "rendering/tty/TtyRenderer.h"
#include "rendering/tty/TtyChrome.h"

namespace {

constexpr const char* kTestBgMagenta = "\x1b[45m";
constexpr const char* kTestBgRed     = "\x1b[41m";
constexpr const char* kTestBgBlue    = "\x1b[44m";
constexpr const char* kTestBgGreen   = "\x1b[42m";
constexpr const char* kTestFgRed     = "\x1b[31m";
constexpr const char* kTestFgMagenta = "\x1b[35m";
constexpr const char* kTestFgYellow  = "\x1b[33m";
constexpr const char* kTestFgWhite   = "\x1b[37m";
constexpr const char* kTestFgBlack   = "\x1b[30m";
constexpr const char* kTestReset     = "\x1b[0m";

using testutil::visibleRows;

// Invariante del chrome: 
// la fila fija llena exactamente el ancho del área y ninguna fila visible lo excede.
void checkChromeWidth(const std::string& out, int width) {
    const std::vector<std::string> rows = visibleRows(out);
    CHECK(!rows.empty());
    if (rows.empty()) return;
    int col = 0;
    for (unsigned char c : rows.front()) if ((c & 0xC0) != 0x80) col++;
    CHECK_EQ(col, width);

    for (const std::string& row : rows) {
        col = 0;
        for (unsigned char c : row) if ((c & 0xC0) != 0x80) col++;
        CHECK(col <= width);
    }
}

// Mismo invariante para un frame completo: ninguna fila visible lo excede.
void checkRowsWithinWidth(const std::string& out, int width) {
    for (const std::string& row : visibleRows(out)) {
        int col = 0;
        for (unsigned char c : row) if ((c & 0xC0) != 0x80) col++;
        CHECK(col <= width);
    }
}

// Construye un frame minimo que ejercita currentLine y selection.
std::string editorFrameWithSelection(const TtyTheme& theme, int width = 200) {
    Document doc;
    Viewport vp;
    Cursor cur;
    TtyRenderer r;
    Selection sel;

    doc.restore({"hello world"});
    vp.top = 0;
    vp.height = 2;
    vp.width = width;
    cur.line = 0;
    cur.col = 0;
    r.setTheme(theme);
    sel.anchor = Position{0, 0};
    sel.position = Position{0, 5};
    return r.buildScreen(doc, cur, vp, "/a/b.txt", false,
                         makeChromeRequest("", State::Navegacion), sel);
}

// Monta el frame del selector de buffers con el primer elemento seleccionado
std::string bufferFrameWithSelection(const TtyTheme& theme, int width = 200) {
    TtyRenderer tr;

    tr.setTheme(theme);
    return tr.buildBufferListScreen({"aa.txt", "bb.txt"}, 0, 0, width, 5);
}

std::string fileFrameWithSelection(const TtyTheme& theme, int width = 200) {
    TtyRenderer tr;

    tr.setTheme(theme);
    return tr.buildFileListScreen(
        std::vector<FileListItem>{{"aa.txt", false}, {"bb.txt", false}}, 0, 0,
        "/tmp", MessageBarData{}, width, 5);
}

} // namespace

TEST(theme_default_matches_legacy_colors) {
    const TtyTheme t = defaultTheme();

    CHECK_EQ(t.background, std::string("\x1b[48;2;18;19;20m"));
    CHECK_EQ(t.currentLine, std::string("\x1b[38;2;212;212;212m\x1b[48;2;58;58;58m"));
    CHECK_EQ(t.selection, std::string("\x1b[38;2;255;255;255m\x1b[48;2;95;95;135m"));
    CHECK_EQ(t.statusBar, std::string("\x1b[38;2;140;140;140m\x1b[48;2;25;26;27m"));
    CHECK_EQ(t.statusBarName, std::string("\x1b[38;2;140;140;140m"));
    CHECK_EQ(t.statusBarPath, std::string("\x1b[38;2;140;140;140m"));
    CHECK_EQ(t.statusBarAccent, std::string("\x1b[1m\x1b[38;2;81;175;239m"));
    CHECK_EQ(t.message, std::string("\x1b[38;2;212;212;212m"));
    CHECK_EQ(t.success, std::string("\x1b[38;2;212;212;212m"));
    CHECK_EQ(t.warning, std::string("\x1b[38;2;212;212;212m"));
    CHECK_EQ(t.error, std::string("\x1b[38;2;212;212;212m"));
    CHECK_EQ(t.reset, std::string("\x1b[0m\x1b[48;2;18;19;20m\x1b[38;2;212;212;212m"));
}

// El TtyTheme por defecto define los estilos del lenguaje visual
// gutter, marcador, item activo de listas, prompts, indicador y los accents por estado.
TEST(theme_defaults_new_visual_language) {
    const TtyTheme t = defaultTheme();

    CHECK_EQ(t.lineNumber, std::string("\x1b[38;2;108;108;108m"));
    CHECK_EQ(t.gutterCurrent, std::string("\x1b[1m\x1b[38;2;81;175;239m\x1b[48;2;58;58;58m"));
    CHECK_EQ(t.marker, std::string("\x1b[38;2;95;135;95m"));
    CHECK_EQ(t.listSelected, std::string("\x1b[38;2;255;255;255m\x1b[48;2;58;58;58m"));
    CHECK_EQ(t.prompt, std::string("\x1b[1m\x1b[38;2;255;255;255m"));
    CHECK_EQ(t.statusBarModified, std::string("\x1b[1m\x1b[38;2;221;221;0m"));
    CHECK_EQ(t.accentNavegacion, std::string("\x1b[1m\x1b[38;2;81;175;239m"));
    CHECK_EQ(t.accentInteraccion, std::string("\x1b[1m\x1b[38;2;81;175;239m"));
    CHECK_EQ(t.accentSeleccion, std::string("\x1b[1m\x1b[38;2;81;175;239m"));
    CHECK_EQ(t.accentComando, std::string("\x1b[1m\x1b[38;2;81;175;239m"));
    CHECK_EQ(t.accentBuffers, std::string("\x1b[1m\x1b[38;2;81;175;239m"));
    CHECK_EQ(t.accentGuardar, std::string("\x1b[1m\x1b[38;2;81;175;239m"));
    CHECK_EQ(t.accentAbrir, std::string("\x1b[1m\x1b[38;2;81;175;239m"));

    // comparamos el background color de la linea seleccionada
    auto bgOf = [](const std::string& s) {
        const size_t p = s.find("\x1b[48;");
        return p == std::string::npos ? std::string() : s.substr(p);
    };
    CHECK_EQ(bgOf(t.listSelected), bgOf(t.currentLine));
}

TEST(theme_renderer_uses_theme_for_selection_and_currentline) {
    TtyTheme t = defaultTheme();
    t.currentLine = kTestBgMagenta;
    t.selection = kTestBgRed;

    const std::string frame = editorFrameWithSelection(t);

    // la linea actual utiliza el color definido
    CHECK(frame.find(t.currentLine) != std::string::npos);

    // el texto actual utiliza el estilo de seleccion del tema
    CHECK(frame.find(t.selection + "hello") != std::string::npos);

    // los frames son de difente color
    CHECK(frame != editorFrameWithSelection(defaultTheme()));
}

TEST(theme_lists_use_listselected_not_selection) {
    const std::string base = bufferFrameWithSelection(defaultTheme());

    TtyTheme t1 = defaultTheme();
    t1.selection = kTestBgRed;
    CHECK_EQ(bufferFrameWithSelection(t1), base);

    TtyTheme t2 = defaultTheme();
    t2.listSelected = kTestBgRed;
    CHECK(bufferFrameWithSelection(t2) != base);
    CHECK(base.find(defaultTheme().listSelected) != std::string::npos);
}

TEST(theme_file_lists_use_listselected_not_selection) {
    const std::string base = fileFrameWithSelection(defaultTheme());

    TtyTheme t1 = defaultTheme();
    t1.selection = kTestBgRed;
    CHECK_EQ(fileFrameWithSelection(t1), base);

    TtyTheme t2 = defaultTheme();
    t2.listSelected = kTestBgRed;
    CHECK(fileFrameWithSelection(t2) != base);

    CHECK(base.find(defaultTheme().listSelected) != std::string::npos);
}

TEST(theme_chrome_uses_theme_for_colors) {
    TtyTheme t = defaultTheme();
    t.statusBar = kTestBgBlue;
    t.statusBarName = kTestFgRed;
    t.statusBarAccent = kTestFgMagenta;
    t.error = kTestBgRed;
    t.reset = kTestReset;

    TtyChrome bar;
    bar.setTheme(t);

    Rect area;
    ChromeData d;

    area.row = 0;
    area.col = 0;
    area.width = 60;
    area.height = 2;
    d.statusBar.name = "archivo.txt";
    d.statusBar.path = "/ruta";
    d.statusBar.estado = "NAVEGACION";
    d.message = MessageBarData("error grave", MessageKind::Error);
    d.statusBar.totalLines = 1;

    const std::string out = bar.render(area, d);
    CHECK(out.find(t.statusBar) != std::string::npos);       // base del tema
    CHECK(out.find(t.statusBarName + "archivo.txt") != std::string::npos);
    CHECK(out.find(t.statusBarAccent) != std::string::npos); // - NAVEGACION
    CHECK(out.find(t.error + "error grave") != std::string::npos);
    checkChromeWidth(out, area.width);

    // Con default theme el output es distinto
    TtyChrome plainBar;
    CHECK(out != plainBar.render(area, d));
}

// en tema claro el indicador [*] debe ser rojo también en el backend TTY
TEST(theme_light_status_modified_marker_is_red) {
    const TtyTheme t = lightTheme();

    // \x1b[1m: activa negrita (bold).
    // \x1b[38;2;215;0;0m: establece el color del texto (foreground) rojo.
    CHECK_EQ(t.statusBarModified, "\x1b[1m\x1b[38;2;215;0;0m");
    CHECK(t.statusBarModified.find("221;221;0") == std::string::npos);

    TtyChrome bar;
    Rect area;
    ChromeData d;

    area.row = 0; area.col = 0; area.width = 60; area.height = 2;
    bar.setTheme(t);
    d.statusBar.name = "x.cc";
    d.statusBar.path = "/tmp";
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.modified = true;
    d.statusBar.totalLines = 1;
    const std::string out = bar.render(area, d);
    CHECK(out.find(t.statusBarModified + " [*]") != std::string::npos);
    checkChromeWidth(out, area.width);
}

// El backend propaga su TtyTheme a la barra de estado compartida:
// cambiar el tema altera la barra de todas las pantallas (editor y listas).
TEST(theme_renderer_propagates_to_chrome) {
    TtyTheme t = defaultTheme();
    t.statusBar = kTestBgGreen;
    t.statusBarAccent = kTestFgRed;
    t.reset = kTestReset;

    // Editor: la barra del frame usa el tema del backend.
    TtyRenderer r;
    r.setTheme(t);
    Document doc; doc.restore({"x"});
    Viewport vp; vp.top = 0; vp.height = 2; vp.width = 80;
    Cursor cur; cur.line = 0; cur.col = 0;
    std::string ed = r.buildScreen(doc, cur, vp, "/a/b.txt", false,
                                   makeChromeRequest("", State::Navegacion),
                                   std::nullopt);
    CHECK(ed.find(t.statusBar) != std::string::npos);
    checkRowsWithinWidth(ed, vp.width);

    // BufferSelector: mismo tema en el backend, misma barra.
    TtyRenderer tr;
    tr.setTheme(t);
    std::string buf = tr.buildBufferListScreen({"a.txt"}, 0, 0, 80, 5);
    CHECK(buf.find(t.statusBar) != std::string::npos);
    checkRowsWithinWidth(buf, 80);

    // FileBrowser: idem.
    std::string file = tr.buildFileListScreen(std::vector<FileListItem>{{"a.txt", false}}, 0, 0, "/ruta",
                                              MessageBarData("ayuda"), 80, 5);
    CHECK(file.find(t.statusBar) != std::string::npos);
    checkRowsWithinWidth(file, 80);

    // Con el default theme la barra usaria otro color:
    // Con el tema custom (barra verde) el frame NO contiene el gris del default theme
    // con un Renderer sin setTheme si.
    TtyRenderer r2;
    CHECK(ed.find(defaultTheme().statusBar) == std::string::npos);
    std::string edDefault = r2.buildScreen(doc, cur, vp, "/a/b.txt", false,makeChromeRequest("", State::Navegacion),
                                           std::nullopt);
    CHECK(edDefault.find(defaultTheme().statusBar) != std::string::npos);
    CHECK(ed != edDefault);
}

// Cada reset debe reestablecer el background de la status bar.
// Esto evita que segmentos con estilos propios dejen zonas de la fila sin el background
TEST(theme_chrome_background_covers_full_width) {
    TtyTheme t = defaultTheme();
    t.statusBar = kTestBgBlue;
    t.statusBarName = kTestFgWhite;
    t.statusBarPath = kTestFgBlack;
    t.statusBarAccent = kTestFgMagenta;
    t.statusBarModified = kTestFgYellow;
    t.reset = kTestReset;

    TtyChrome bar;
    bar.setTheme(t);
    Rect area;
    area.row = 0;
    area.col = 0;
    area.width = 60;
    area.height = 2;
    ChromeData d;
    d.statusBar.name = "archivo.txt";
    d.statusBar.path = "/ruta/larga/que/fuerza/varios/segmentos";
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.totalLines = 100;
    d.statusBar.cursorLine = 10;
    d.statusBar.cursorCol = 5;

    const std::string out = bar.render(area, d);
    size_t nl = out.find("\r\n");
    std::string row = (nl == std::string::npos) ? out : out.substr(0, nl);
    CHECK(row.find(t.statusBar) != std::string::npos);
    checkChromeWidth(out, area.width);

    int col = 0;
    for (unsigned char c : testutil::stripAnsi(row)) if ((c & 0xC0) != 0x80) col++;
    CHECK_EQ(col, area.width);

    size_t pos = 0;
    int resets = 0;
    while (true) {
        size_t f = row.find(t.reset, pos);
        if (f == std::string::npos) break;
        ++resets;
        size_t nxt = row.find(t.reset, f + t.reset.size());
        if (nxt == std::string::npos) {
            CHECK(f + t.reset.size() == row.size());
            break;
        }
        CHECK(row.compare(f + t.reset.size(), t.statusBar.size(), t.statusBar) == 0);
        pos = f + t.reset.size();
    }
    CHECK(resets >= 4);
}

namespace {

// Guarda/restaura MAESTRO_BRANCH_ICON (patrón EnvGuard de test_fontorder).
struct BranchIconEnvGuard {
    bool had = false;
    std::string old;
    BranchIconEnvGuard() {
        if (const char* e = std::getenv("MAESTRO_BRANCH_ICON")) {
            had = true;
            old = e;
        }
    }
    ~BranchIconEnvGuard() {
        if (had)
            setenv("MAESTRO_BRANCH_ICON", old.c_str(), 1);
        else
            unsetenv("MAESTRO_BRANCH_ICON");
    }
};

}  // namespace

// MAESTRO_BRANCH_ICON fija el glifo del ícono de rama al construir el tema
// TTY (la fuente del terminal no es detectable desde la app): "plain" ->
// ├ (U+251C, box-drawing en toda fuente monoespaciada); cualquier otro
// valor, vacío o sin definir -> default (U+E0A0, glifo Nerd Font). La GUI
// ignora la variable: su fallback es de píxeles, independiente de la fuente.
TEST(theme_branch_icon_env) {
    BranchIconEnvGuard g;

    // Sin definir -> default: el glifo compartido de ChromeLayout.
    unsetenv("MAESTRO_BRANCH_ICON");
    CHECK_EQ(defaultTheme().statusBranchIconGlyph,
             std::string(chrome::kStatusBranchIcon));
    CHECK_EQ(lightTheme().statusBranchIconGlyph,
             std::string(chrome::kStatusBranchIcon));

    // "plain" -> ├ (U+251C) en ambos temas.
    setenv("MAESTRO_BRANCH_ICON", "plain", 1);
    CHECK_EQ(defaultTheme().statusBranchIconGlyph, std::string("\xE2\x94\x9C"));
    CHECK_EQ(lightTheme().statusBranchIconGlyph, std::string("\xE2\x94\x9C"));

    // Cualquier otro valor -> default (no hay valores mágicos).
    setenv("MAESTRO_BRANCH_ICON", "ascii", 1);
    CHECK_EQ(defaultTheme().statusBranchIconGlyph,
             std::string(chrome::kStatusBranchIcon));

    // Vacía -> default.
    setenv("MAESTRO_BRANCH_ICON", "", 1);
    CHECK_EQ(defaultTheme().statusBranchIconGlyph,
             std::string(chrome::kStatusBranchIcon));
}
