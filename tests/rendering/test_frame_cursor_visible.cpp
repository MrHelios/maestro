// Contrato visual explicito del cursor (suppressScrollToCursor_):
// visible==true -> cell es la posicion visual real
// visible==false -> cell no debe usarse (cursor fuera del viewport o Busqueda)
//
// Casos del plan:
//   - cursor dentro del viewport                   -> visible, celda real
//   - rueda: cursor debajo del viewport            -> oculto, celda invalida
//   - cursor arriba del viewport                   -> oculto, celda invalida
//   - cursor fuera por izquierda (viewport.left)   -> oculto
//   - cursor fuera por derecha (colHi)             -> oculto
//   - prompt de Busqueda                           -> cursor en el MessageBar
//   - forma del cursor segun el estado             -> Block vs Bar
//   - editorCursorPos sin clamp silencioso         -> false + celda invalida
//   - TTY con cursor oculto                        -> no emite secuencia de show
//
// Invariantes de todos los casos:
//   - visible==true  -> cell.valid() y dentro del area del layout (contenido o MessageBar).
//   - visible==false -> cell invalida (-1,-1); ningun backend la usa.
//   - Frame.cursor y editorCursorPos usan la MISMA celda: si el resolver
//     devuelve false, el Frame queda oculto (sin clamp al borde).
//   - el TTY nunca muestra el cursor si el Frame lo da por oculto.

#include <string>
#include <vector>

#include "test_framework.h"

#include "app/ChromePresentation.h"
#include "app/EditorState.h"
#include "app/Message.h"
#include "document/Cursor.h"
#include "document/Document.h"
#include "layout/Viewport.h"
#include "rendering/frame/Frame.h"
#include "rendering/frame/FrameBuilder.h"
#include "rendering/RenderUtil.h"
#include "rendering/tty/TtyEncoder.h"

namespace {

// Invariante comun a todos los casos: 
// visibilidad y validez de la celda son la misma cosa, 
// y una celda visible siempre cae dentro del contenido o del chrome del layout.
void checkCursorContract(const Frame& f) {
    CHECK_EQ(f.cursor.visible, f.cursor.cell.valid());
    if (!f.cursor.visible) return;

    const CellPos& c = f.cursor.cell;
    const Rect& content = f.layout.content;
    const Rect& chromeRect = f.layout.chrome;
    const bool inContent = c.row >= content.row &&
                           c.row < content.row + content.height &&
                           c.col >= content.col && c.col < content.col + content.width;
    const bool inChrome = c.row >= chromeRect.row &&
                          c.row < chromeRect.row + chromeRect.height &&
                          c.col >= chromeRect.col && c.col < chromeRect.col + chromeRect.width;
    CHECK(inContent || inChrome);
}

} // namespace

// Cursor dentro del viewport: 
// la fila visual es cursor.line - viewport.top y la celda coincide con el resolver. 
// En Navegacion la forma es bloque.
TEST(frame_cursor_visible_inside_viewport) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i) 
        v.push_back("line " + std::to_string(i));
    doc.restore(v);

    Viewport vp;
    vp.top = 20;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;
    Cursor cur;
    cur.line = 25;
    cur.col = 0;
    FrameBuilder b;

    Frame f = b.buildFrame(doc, cur, vp, "t", false,makeChromeRequest("", State::Navegacion),std::nullopt);
    CHECK(f.cursor.visible);
    CHECK(f.cursor.cell.valid());
    CHECK_EQ(f.cursor.cell.row, 25 - 20);
    CHECK(f.cursor.shape == FrameCursorShape::Block);

    checkCursorContract(f);
    // Misma celda que el resolver: una sola politica, sin clamp.
    CellPos pos;
    CHECK(b.editorCursorPos(doc, cur, vp, pos));
    CHECK(f.cursor.cell == pos);
}

// Rueda arriba con cursor abajo: 
// el viewport paso de 20 a 17 y el cursor queda fuera por abajo. 
// Debe ocultarse, no clamparse.
TEST(frame_cursor_hidden_below_viewport_wheel_case) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i) 
        v.push_back("line " + std::to_string(i));
    doc.restore(v);

    Viewport vp;
    vp.top = 17;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;
    Cursor cur;
    cur.line = 29;
    cur.col = 0;
    FrameBuilder b;

    Frame f = b.buildFrame(doc, cur, vp, "t", false,makeChromeRequest("", State::Navegacion),std::nullopt);
    CHECK(!f.cursor.visible);
    CHECK(!f.cursor.cell.valid());
    checkCursorContract(f);

    CellPos pos;
    CHECK(!b.editorCursorPos(doc, cur, vp, pos));
    CHECK(!pos.valid());
}

// Cursor arriba del viewport: 
// la fila visual seria negativa; se oculta en lugar de recortarse al borde superior.
TEST(frame_cursor_hidden_above_viewport) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i) 
        v.push_back("line " + std::to_string(i));
    doc.restore(v);

    Viewport vp;
    vp.top = 23;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;
    Cursor cur;
    cur.line = 20;
    cur.col = 0;
    FrameBuilder b;

    Frame f = b.buildFrame(doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion), std::nullopt);
    CHECK(!f.cursor.visible);
    CHECK(!f.cursor.cell.valid());
    checkCursorContract(f);

    CellPos pos;
    CHECK(!b.editorCursorPos(doc, cur, vp, pos));
    CHECK(!pos.valid());
}

// Cursor fuera por izquierda: 
// viewport.left=50 deja col 0 fuera del area visible. 
// No se recorta al borde; el Frame queda oculto.
TEST(frame_cursor_hidden_horizontal_offscreen) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i) 
        v.push_back("line " + std::to_string(i));
    doc.restore(v);

    Viewport vp;
    vp.top = 0;
    vp.left = 50;
    vp.height = 10;
    vp.width = 80;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;
    FrameBuilder b;

    Frame f = b.buildFrame(doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion), std::nullopt);
    CHECK(!f.cursor.visible);
    CHECK(!f.cursor.cell.valid());
    checkCursorContract(f);

    CellPos pos;
    CHECK(!b.editorCursorPos(doc, cur, vp, pos));
    CHECK(!pos.valid());
}

// Simetrico al caso izquierdo: 
// cursor mas alla de colHi (sin clamp horizontal). 
// Linea larga de 200 celdas, viewport angosto.
TEST(frame_cursor_hidden_right_offscreen) {
    Document doc;
    doc.restore({std::string(200, 'x')});
    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 30;
    Cursor cur;
    cur.line = 0;
    cur.col = 200; // final de la linea larga, fuera por derecha
    FrameBuilder b;

    Frame f = b.buildFrame(doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion), std::nullopt);
    CHECK(!f.cursor.visible);
    CHECK(!f.cursor.cell.valid());
    checkCursorContract(f);

    CellPos pos;
    CHECK(!b.editorCursorPos(doc, cur, vp, pos));
    CHECK(!pos.valid());
}

// Busqueda: 
// el cursor del contenido se desactiva aunque el documento sea visible; 
// el cursor vivo esta en el MessageBar, en la celda compartida con messageBarCursorCell, 
// y con forma de barra.
TEST(frame_cursor_busqueda_en_messagebar_aunque_documento_visible) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i) 
        v.push_back("line " + std::to_string(i));
    doc.restore(v);

    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;
    Cursor cur;
    cur.line = 0;
    cur.col = 0;
    FrameBuilder b;
    Message prompt{std::string("Find: ho"), MessageKind::Prompt, std::nullopt};

    Frame f = b.buildFrame(doc, cur, vp, "t", false, makeChromeRequest(prompt, State::Busqueda), std::nullopt);
    // El cursor del contenido se desactiva; el cursor va al MessageBar.
    CHECK(f.cursor.visible);
    CHECK(f.cursor.cell.valid());
    CHECK(f.cursor.shape == FrameCursorShape::Bar);
    checkCursorContract(f);

    const CellPos expected = chrome::messageBarCursorCell(f.layout.chrome,f.chrome.message);
    CHECK(expected.valid());
    CHECK(f.cursor.cell == expected);

    // La celda del contenido seguiria siendo valida, pero NO es la pintada.
    CellPos contentPos;
    CHECK(b.editorCursorPos(doc, cur, vp, contentPos));
    CHECK(contentPos.valid());
    CHECK(f.cursor.cell != contentPos);
}

// La forma la decide el estado: 
// Navegacion -> Block, Interaccion -> Bar.
// En ambos casos el cursor sigue visible dentro del viewport.
TEST(frame_cursor_shape_follows_state) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i) 
        v.push_back("line " + std::to_string(i));
    doc.restore(v);

    Viewport vp;
    vp.top = 0;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;
    Cursor cur;
    FrameBuilder b;

    Frame fNav = b.buildFrame(doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion), std::nullopt);
    CHECK(fNav.cursor.visible);
    CHECK(fNav.cursor.shape == FrameCursorShape::Block);
    checkCursorContract(fNav);

    Frame fInt = b.buildFrame(doc, cur, vp, "t", false, makeChromeRequest("", State::Interaccion), std::nullopt);
    CHECK(fInt.cursor.visible);
    CHECK(fInt.cursor.shape == FrameCursorShape::Bar);
    checkCursorContract(fInt);
}

// editorCursorPos no clampa en silencio: 
// fuera del viewport devuelve false y deja la salida invalida, incluso si el llamador la habia prellenado.
TEST(frame_cursor_editorCursorPos_no_silent_clamp) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i) 
        v.push_back("line " + std::to_string(i));
    doc.restore(v);

    Viewport vp;
    vp.top = 17;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;
    Cursor cur;
    cur.line = 29;
    cur.col = 0;
    FrameBuilder b;
    CellPos pos(7, 3); // prellenada: el resolver debe invalidarla

    const bool vis = b.editorCursorPos(doc, cur, vp, pos);
    CHECK(!vis);
    // Sin clamp: celda invalida, no borde del contenido.
    CHECK(!pos.valid());
}

// TTY: 
// un Frame con cursor oculto no emite ni estilo de cursor ni show;
// el cursor queda oculto (hide de beginFrame).
TEST(frame_cursor_tty_hides_when_not_visible) {
    Document doc;
    std::vector<std::string> v;
    for (int i = 0; i < 100; ++i) 
        v.push_back("line " + std::to_string(i));
    doc.restore(v);

    Viewport vp;
    vp.top = 17;
    vp.left = 0;
    vp.height = 10;
    vp.width = 80;
    Cursor cur;
    cur.line = 29;
    cur.col = 0;
    FrameBuilder b;
    Frame f = b.buildFrame(doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion), std::nullopt);
    CHECK(!f.cursor.visible);
    checkCursorContract(f);

    TtyEncoder enc;
    std::string out = enc.encodeFrame(f);
    // Sin estilo de cursor ni show: se deja oculto.
    CHECK(out.find(" q") == std::string::npos);
    CHECK(out.find("\x1b[?25h") == std::string::npos);
}
