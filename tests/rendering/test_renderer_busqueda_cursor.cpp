// Búsqueda: dónde se dibuja el cursor
// Al buscar dentro de un documento, el cursor de texto deja de estar en el
// archivo y pasa a estar en la barra de mensajes, donde se escribe el término
// buscado. 
// Estos tests comprueban que el cursor aparece en el lugar correcto,
// que el resaltado de las coincidencias se mantiene y que al entrar y salir de
// la búsqueda el cursor vuelve al documento sin saltos ni parpadeos raros.
//
// Casos
// -----
// - renderer_busqueda_posiciona_cursor_en_messagebar:
//   Al abrir la búsqueda, el cursor se mueve del texto a la barra de búsqueda y parpadea.
// - renderer_busqueda_navegacion_sigue_posicionando_cursor:
//   Fuera de la búsqueda (navegación normal), el cursor sigue en el documento.
// - renderer_busqueda_highlight_sigue_apareciendo:
//   Con la búsqueda abierta, las coincidencias se siguen resaltando y el cursor permanece en la barra.
// - renderer_busqueda_diff_posiciona_cursor_en_messagebar:
//   Igual que el caso anterior, pero cuando la pantalla se actualiza por diferencias, tanto con caché previa como sin ella.
// - renderer_busqueda_transicion_messagebar_y_documento:
//   Al entrar en búsqueda el cursor va a la barra, y al salir vuelve al documento; 
//   se comprueba en redibujado completo y por diferencias.
// - renderer_busqueda_diff_cache_con_modificacion:
//   Si el documento cambia mientras se actualiza por diferencias, se muestra el texto nuevo, 
//   se quita el resaltado viejo y el cursor vuelve bien.
// - renderer_busqueda_navegacion_cursor_steady: En navegación el cursor está fijo (no parpadea).
// - renderer_busqueda_interaccion_cursor_blinking: En interacción el cursor parpadea.
// - renderer_busqueda_seleccion_cursor_steady: Con una selección el cursor está fijo.
// - renderer_busqueda_interaccion_diff_blinking:
//   Al pasar por diferencias de navegación a interacción, el cursor pasa de fijo a parpadeante.
// - renderer_busqueda_navegacion_diff_steady_after_interaccion:
//   Y al revés: de interacción a navegación, de parpadeante a fijo.
// - renderer_busqueda_documento_vacio_no_falla:
//   Un documento vacío no rompe el dibujado y el cursor se coloca bien tanto en navegación como en búsqueda.
// - renderer_busqueda_cursor_fuera_viewport_seguro:
//   Si el cursor del documento queda fuera de la zona visible se oculta (sin pegarlo al borde), 
//   pero el cursor de la barra de búsqueda se sigue viendo.
// - renderer_busqueda_resaltado_multilinea:
//   Las selecciones de varias líneas se resaltan completas y el cursor de la barra de búsqueda no interfiere.
//
// Invariantes
// -----------
// 1. En búsqueda hay un único cursor visible: el de la barra de mensajes.
// 2. En navegación, interacción o selección el cursor está en el documento
//    (siempre que esté dentro de la zona visible).
// 3. El cursor del documento nunca se dibuja fuera del área visible: si queda
//    fuera, se oculta en lugar de recortarse al borde.
// 4. El cursor de la barra de búsqueda no depende de la posición del cursor
//    del documento.
// 5. El resaltado de coincidencias/selección se mantiene al buscar, también
//    en selecciones multilínea y en actualizaciones por diferencias.
// 6. El parpadeo depende del estado: navegación/selección = fijo;
//    interacción = parpadeante; búsqueda = parpadeante en la barra.
// 7. La actualización por diferencias coincide con el redibujado completo en
//    posición del cursor y resaltados.
// 8. Documento vacío y cursor fuera del viewport son casos válidos que no
//    deben fallar ni producir frames vacíos.

#include <string>
#include <vector>
#include <optional>

#include "test_framework.h"
#include "helpers/test_render_utils.h"

#include "document/Document.h"
#include "document/Cursor.h"
#include "app/ChromePresentation.h"
#include "layout/Viewport.h"
#include "layout/Gutter.h"
#include "layout/Layout.h"
#include "base/utf8.h"
#include "rendering/RenderUtil.h"
#include "rendering/tty/TtyRenderer.h"

namespace {

namespace Ansi {
    constexpr const char* CURSOR_SHOW   = "\x1b[?25h";
    constexpr const char* CURSOR_HIDE   = "\x1b[?25l";
    constexpr const char* CURSOR_STEADY = "\x1b[2 q";
    constexpr const char* CURSOR_BLINK  = "\x1b[1 q";
    constexpr const char* HIGHLIGHT_BG  = "\x1b[38;2;255;255;255m\x1b[48;2;95;95;135m";
    constexpr const char* RESET         = "\x1b[0m";
}

std::string cursorMoveSeq(const Document& doc, const Cursor& cur, const Viewport& vp) {
    int gutterW = gutterWidth(doc.lineCount(), vp.width);
    Layout layout = computeLayout(vp.height, vp.width);

    int absCol = utf8::columnOf(doc.lineAt(cur.line), cur.col);
    int visCol = absCol - vp.left;

    int outRow = cur.line - vp.top + 1;
    int outCol = gutterW + visCol + 1 + layout.content.col;

    return "\x1b[" + std::to_string(outRow) + ";" + std::to_string(outCol) + "H";
}

std::string messageBarSeq(const MessageBarData& msg, const Viewport& vp) {
    Layout layout = computeLayout(vp.height + kChromeRows, vp.width);
    CellPos c = chrome::messageBarCursorCell(layout.chrome, msg);
    return "\x1b[" + std::to_string(c.row + 1) + ";" + std::to_string(c.col + 1) + "H";
}

} // namespace

TEST(renderer_busqueda_posiciona_cursor_en_messagebar) {
    Document doc; doc.restore({"hola mundo hola"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    
    Message prompt{std::string("Find: ho"), MessageKind::Prompt, std::nullopt};
    ChromeRequest chrome = makeChromeRequest(prompt, State::Busqueda);
    std::string frame = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    std::string docSeq = cursorMoveSeq(doc, cur, vp);
    std::string mbarSeq = messageBarSeq(chrome.message, vp);
    CHECK(!(frame.find(docSeq) != std::string::npos));
    CHECK(frame.find(mbarSeq) != std::string::npos);
    CHECK(frame.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(frame.find(Ansi::CURSOR_BLINK) != std::string::npos);
}

TEST(renderer_busqueda_navegacion_sigue_posicionando_cursor) {
    Document doc; doc.restore({"hola mundo hola"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    
    ChromeRequest chrome = makeChromeRequest("", State::Navegacion);
    std::string frame = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    std::string seq = cursorMoveSeq(doc, cur, vp);
    CHECK(frame.find(seq) != std::string::npos);
    CHECK(frame.find(Ansi::CURSOR_SHOW) != std::string::npos);
}

TEST(renderer_busqueda_highlight_sigue_apareciendo) {
    Document doc; doc.restore({"hola mundo hola"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    Selection sel; sel.anchor={0,0}; sel.position={0,4};
    
    std::optional<Selection> hl = sel;
    Message prompt{std::string("Find: ho"), MessageKind::Prompt, std::nullopt};
    ChromeRequest chrome = makeChromeRequest(prompt, State::Busqueda);
    std::string frame = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, hl);
    CHECK(frame.find(std::string(Ansi::HIGHLIGHT_BG) + "hola" + Ansi::RESET) != std::string::npos);
    // El cursor sigue en el MessageBar aunque haya highlight en el contenido.
    CHECK(frame.find(messageBarSeq(chrome.message, vp)) != std::string::npos);
    CHECK(frame.find(Ansi::CURSOR_SHOW) != std::string::npos);
}

TEST(renderer_busqueda_diff_posiciona_cursor_en_messagebar) {
    Document doc; doc.restore({"hola mundo hola"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    Selection sel; sel.anchor={0,0}; sel.position={0,4};
    
    std::optional<Selection> hl = sel;
    ChromeRequest chromeNav = makeChromeRequest("", State::Navegacion);
    // prime cache with Navegacion
    std::string f1 = r.buildDiffFrame(doc, cur, vp, "t", false, chromeNav, std::nullopt, std::nullopt);
    CHECK(f1.find(Ansi::CURSOR_SHOW) != std::string::npos);
    
    // diff a Busqueda mueve el cursor al MessageBar (no lo oculta)
    Message prompt{std::string("Find: ho"), MessageKind::Prompt, std::nullopt};
    ChromeRequest chrome = makeChromeRequest(prompt, State::Busqueda);
    std::string f2 = r.buildDiffFrame(doc, cur, vp, "t", false, chrome, std::nullopt, hl);
    std::string docSeq = cursorMoveSeq(doc, cur, vp);
    CHECK(!(f2.find(docSeq) != std::string::npos));
    CHECK(f2.find(messageBarSeq(chrome.message, vp)) != std::string::npos);
    CHECK(f2.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(f2.find(std::string(Ansi::HIGHLIGHT_BG) + "hola" + Ansi::RESET) != std::string::npos);
    
    // also test fresh Busqueda diff (cache miss path)
    TtyRenderer r2;
    std::string f3 = r2.buildDiffFrame(doc, cur, vp, "t", false, chrome, std::nullopt, hl);
    CHECK(!(f3.find(docSeq) != std::string::npos));
    CHECK(f3.find(messageBarSeq(chrome.message, vp)) != std::string::npos);
    CHECK(f3.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(f3.find(std::string(Ansi::HIGHLIGHT_BG) + "hola" + Ansi::RESET) != std::string::npos);
}

TEST(renderer_busqueda_transicion_messagebar_y_documento) {
    Document doc; doc.restore({"hola mundo hola"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    Selection sel; sel.anchor={0,0}; sel.position={0,4};
    ChromeRequest chrome = makeChromeRequest("", State::Navegacion);
    
    std::optional<Selection> hl = sel;
    Message prompt{std::string("Find: ho"), MessageKind::Prompt, std::nullopt};
    std::string fNav1 = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(fNav1.find(Ansi::CURSOR_SHOW) != std::string::npos);
    
    ChromeRequest chromeBus = makeChromeRequest(prompt, State::Busqueda);
    std::string fBus = r.buildScreen(doc, cur, vp, "t", false, chromeBus, std::nullopt, hl);
    CHECK(fBus.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(fBus.find(messageBarSeq(chromeBus.message, vp)) != std::string::npos);
    CHECK(fBus.find(std::string(Ansi::HIGHLIGHT_BG) + "hola" + Ansi::RESET) != std::string::npos);
    
    std::string fNav2 = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(fNav2.find(Ansi::CURSOR_SHOW) != std::string::npos);
    
    std::string seq = cursorMoveSeq(doc, cur, vp);
    CHECK(fNav2.find(seq) != std::string::npos);
    
    // diff version of transition
    TtyRenderer rd;
    std::string d1 = rd.buildDiffFrame(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(d1.find(Ansi::CURSOR_SHOW) != std::string::npos);
    
    std::string d2 = rd.buildDiffFrame(doc, cur, vp, "t", false, chromeBus, std::nullopt, hl);
    CHECK(d2.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(d2.find(messageBarSeq(chromeBus.message, vp)) != std::string::npos);
    
    std::string d3 = rd.buildDiffFrame(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(d3.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(d3.find(seq) != std::string::npos);
}

TEST(renderer_busqueda_diff_cache_con_modificacion) {
    Document doc; doc.restore({"hola mundo"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    Selection sel; sel.anchor={0,0}; sel.position={0,4};
    ChromeRequest chrome = makeChromeRequest("", State::Navegacion);
    
    std::optional<Selection> hl = sel;
    Message prompt{std::string("Find: ho"), MessageKind::Prompt, std::nullopt};
    ChromeRequest chromeBus = makeChromeRequest(prompt, State::Busqueda);
    TtyRenderer rd;
    std::string d1 = rd.buildDiffFrame(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(d1.find(Ansi::CURSOR_SHOW) != std::string::npos);
    
    std::string d2 = rd.buildDiffFrame(doc, cur, vp, "t", false, chromeBus, std::nullopt, hl);
    CHECK(d2.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(d2.find(messageBarSeq(chromeBus.message, vp)) != std::string::npos);
    CHECK(d2.find(std::string(Ansi::HIGHLIGHT_BG) + "hola" + Ansi::RESET) != std::string::npos);
    
    doc.restore({"hola mundo X"});
    std::string d3 = rd.buildDiffFrame(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(d3.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(d3.find("hola mundo X") != std::string::npos);
    CHECK(!(d3.find(std::string(Ansi::HIGHLIGHT_BG) + "hola" + Ansi::RESET) != std::string::npos));
    
    std::string seq = cursorMoveSeq(doc, cur, vp);
    CHECK(d3.find(seq) != std::string::npos);
    
    TtyRenderer ref;
    std::string expected = ref.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(d3.find("hola mundo X") != std::string::npos);
}

TEST(renderer_busqueda_navegacion_cursor_steady) {
    Document doc; doc.restore({"hola"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    ChromeRequest chrome = makeChromeRequest("", State::Navegacion);
    
    std::string f = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(f.find(Ansi::CURSOR_STEADY) != std::string::npos);
    CHECK(!(f.find(Ansi::CURSOR_BLINK) != std::string::npos));
}

TEST(renderer_busqueda_interaccion_cursor_blinking) {
    Document doc; doc.restore({"hola"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    ChromeRequest chrome = makeChromeRequest("", State::Interaccion);
    
    std::string f = r.buildScreen(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(f.find(Ansi::CURSOR_BLINK) != std::string::npos);
    CHECK(!(f.find(Ansi::CURSOR_STEADY) != std::string::npos));
}

TEST(renderer_busqueda_seleccion_cursor_steady) {
    Document doc; doc.restore({"hola"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    Selection sel; sel.anchor={0,0}; sel.position={0,2};
    ChromeRequest chrome = makeChromeRequest("", State::Seleccion);
    
    std::string f = r.buildScreen(doc, cur, vp, "t", false, chrome, sel, std::nullopt);
    CHECK(f.find(Ansi::CURSOR_STEADY) != std::string::npos);
    CHECK(!(f.find(Ansi::CURSOR_BLINK) != std::string::npos));
}

TEST(renderer_busqueda_interaccion_diff_blinking) {
    Document doc; doc.restore({"hola"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    ChromeRequest chrome = makeChromeRequest("", State::Navegacion);
    ChromeRequest chromeBus = makeChromeRequest("", State::Interaccion);
    
    std::string f1 = r.buildDiffFrame(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(f1.find(Ansi::CURSOR_STEADY) != std::string::npos);
    
    std::string f2 = r.buildDiffFrame(doc, cur, vp, "t", false, chromeBus, std::nullopt, std::nullopt);
    CHECK(f2.find(Ansi::CURSOR_BLINK) != std::string::npos);
    CHECK(!(f2.find(Ansi::CURSOR_STEADY) != std::string::npos));
}

TEST(renderer_busqueda_navegacion_diff_steady_after_interaccion) {
    Document doc; doc.restore({"hola"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    ChromeRequest chrome = makeChromeRequest("", State::Navegacion);
    ChromeRequest chromeBus = makeChromeRequest("", State::Interaccion);
    
    std::string f1 = r.buildDiffFrame(doc, cur, vp, "t", false, chromeBus, std::nullopt, std::nullopt);
    CHECK(f1.find(Ansi::CURSOR_BLINK) != std::string::npos);
    
    std::string f2 = r.buildDiffFrame(doc, cur, vp, "t", false, chrome, std::nullopt, std::nullopt);
    CHECK(f2.find(Ansi::CURSOR_STEADY) != std::string::npos);
    CHECK(!(f2.find(Ansi::CURSOR_BLINK) != std::string::npos));
}

TEST(renderer_busqueda_documento_vacio_no_falla){
    Document doc; doc.restore({""});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    ChromeRequest chromeN = makeChromeRequest("", State::Navegacion);
    
    std::string fNav = r.buildScreen(doc, cur, vp, "t", false, chromeN, std::nullopt, std::nullopt);
    CHECK(!fNav.empty());
    CHECK(fNav.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(fNav.find(Ansi::CURSOR_STEADY) != std::string::npos);
    CHECK(!(fNav.find(std::string(Ansi::HIGHLIGHT_BG) + "hola") != std::string::npos));
    
    std::string seq = cursorMoveSeq(doc, cur, vp);
    CHECK(fNav.find(seq) != std::string::npos);
    
    Message prompt{std::string("Find: "), MessageKind::Prompt, std::nullopt};
    ChromeRequest chromeBus = makeChromeRequest(prompt, State::Busqueda);
    std::string fBus = r.buildScreen(doc, cur, vp, "t", false, chromeBus, std::nullopt, std::nullopt);
    CHECK(!fBus.empty());
    CHECK(fBus.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(fBus.find(Ansi::CURSOR_BLINK) != std::string::npos);
    CHECK(fBus.find(messageBarSeq(chromeBus.message, vp)) != std::string::npos);
    CHECK(!(fBus.find(seq) != std::string::npos));
    
    TtyRenderer rd;
    std::string d1 = rd.buildDiffFrame(doc, cur, vp, "t", false, chromeN, std::nullopt, std::nullopt);
    CHECK(!d1.empty());
    CHECK(d1.find(Ansi::CURSOR_SHOW) != std::string::npos);
    
    std::string d2 = rd.buildDiffFrame(doc, cur, vp, "t", false, chromeBus, std::nullopt, std::nullopt);
    CHECK(!d2.empty());
    CHECK(d2.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(d2.find(messageBarSeq(chromeBus.message, vp)) != std::string::npos);
}

TEST(renderer_busqueda_cursor_fuera_viewport_seguro) {
    Document doc;
    doc.restore({
        "linea0", "linea1", "linea2", "linea3", "linea4", "linea5",
        "linea6", "linea7", "linea8", "linea9", "linea10", "linea11"
    });

    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 5;
    vp.width = 30;
    Cursor cur;
    cur.line = 10;
    cur.col = 0;
    TtyRenderer r;

    // Contrato visual explicito: cursor fuera del viewport => oculto,
    // no clampado al borde (vale tambien en Navegacion, no solo Busqueda).
    std::string fNav = r.buildScreen(
        doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion),
        std::nullopt, std::nullopt
    );
    CHECK(!fNav.empty());
    CHECK(!(fNav.find(Ansi::CURSOR_SHOW) != std::string::npos));
    CHECK(fNav.find(Ansi::CURSOR_HIDE) != std::string::npos);

    Message prompt{std::string("Find: ho"), MessageKind::Prompt, std::nullopt};
    ChromeRequest chromeBus = makeChromeRequest(prompt, State::Busqueda);
    std::string fBus = r.buildScreen(
        doc, cur, vp, "t", false, chromeBus,
        std::nullopt, std::nullopt
    );
    // Aunque el cursor del documento esté fuera del viewport, el cursor del
    // MessageBar sigue visible (no depende del viewport del documento).
    CHECK(!fBus.empty());
    CHECK(fBus.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(fBus.find(Ansi::CURSOR_BLINK) != std::string::npos);
    CHECK(fBus.find(messageBarSeq(chromeBus.message, vp)) != std::string::npos);

    TtyRenderer rd;
    std::string d1 = rd.buildDiffFrame(
        doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion),
        std::nullopt, std::nullopt
    );
    CHECK(!d1.empty());
    CHECK(!(d1.find(Ansi::CURSOR_SHOW) != std::string::npos));

    std::string d2 = rd.buildDiffFrame(
        doc, cur, vp, "t", false, chromeBus,
        std::nullopt, std::nullopt
    );
    CHECK(!d2.empty());
    CHECK(d2.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(d2.find(messageBarSeq(chromeBus.message, vp)) != std::string::npos);
}

TEST(renderer_busqueda_resaltado_multilinea){
    Document doc; doc.restore({"hola mundo","adios mundo","tercera linea"});
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=30;
    Cursor cur; cur.line=0; cur.col=0;
    TtyRenderer r;
    Selection sel; sel.anchor={0,2}; sel.position={1,3};
    
    std::optional<Selection> hl = sel;
    std::string fSel = r.buildScreen(doc, cur, vp, "t", false, makeChromeRequest("", State::Seleccion), hl, std::nullopt);
    CHECK(!fSel.empty());
    CHECK(fSel.find(Ansi::HIGHLIGHT_BG) != std::string::npos);
    CHECK(fSel.find(std::string(Ansi::HIGHLIGHT_BG) + "la mundo" + Ansi::RESET) != std::string::npos);
    CHECK(fSel.find(std::string(Ansi::HIGHLIGHT_BG) + "adi" + Ansi::RESET) != std::string::npos);
    
    Message promptBusMsg{std::string("Find: ho"), MessageKind::Prompt, std::nullopt};
    ChromeRequest chromeBus = makeChromeRequest(promptBusMsg, State::Busqueda);
    std::string fBus = r.buildScreen(doc, cur, vp, "t", false, chromeBus, std::nullopt, hl);
    CHECK(!fBus.empty());
    CHECK(fBus.find(Ansi::HIGHLIGHT_BG) != std::string::npos);
    CHECK(fBus.find(std::string(Ansi::HIGHLIGHT_BG) + "la mundo" + Ansi::RESET) != std::string::npos);
    CHECK(fBus.find(std::string(Ansi::HIGHLIGHT_BG) + "adi" + Ansi::RESET) != std::string::npos);
    CHECK(fBus.find(Ansi::CURSOR_SHOW) != std::string::npos);
    CHECK(fBus.find(messageBarSeq(chromeBus.message, vp)) != std::string::npos);
    
    Selection sel2; sel2.anchor={0,2}; sel2.position={2,4};
    std::optional<Selection> hl2 = sel2;
    std::string fMulti3 = r.buildScreen(doc, cur, vp, "t", false, chromeBus, std::nullopt, hl2);
    CHECK(fMulti3.find(Ansi::HIGHLIGHT_BG) != std::string::npos);
    CHECK(fMulti3.find(std::string(Ansi::HIGHLIGHT_BG) + "adios mundo" + Ansi::RESET) != std::string::npos);
    
    TtyRenderer rd;
    std::string d1 = rd.buildDiffFrame(doc, cur, vp, "t", false, chromeBus, std::nullopt, hl);
    CHECK(d1.find(Ansi::HIGHLIGHT_BG) != std::string::npos);
    CHECK(d1.find(std::string(Ansi::HIGHLIGHT_BG) + "adi" + Ansi::RESET) != std::string::npos);
    CHECK(d1.find(Ansi::CURSOR_SHOW) != std::string::npos);
}
