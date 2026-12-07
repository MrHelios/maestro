// Integracion GUI: interaccion con el contenido y selector de buffers.
//
// Cubre dos flujos que atraviesan Editor + GuiRenderer:
//  - Clics de mouse en columnas de texto visible: verifican que el mapeo
//    pantalla -> documento no se solapa con el track del scrollbar. Los
//    tests de geometria viven en tests/rendering/test_gui_scrollbar.cpp.
//  - Selector de buffers: el resaltado y la activacion con Enter siguen la
//    MRU compartida (no se duplica esa logica; solo se verifica que el
//    estado del Editor y lo pintado por GuiRenderer coinciden).
//
// Los clics en la franja reservada al scrollbar NO llegan a Editor: el
// GuiRunLoop llama a GuiRenderer::scrollbarPress() antes de traducir el
// evento a MousePress y corta el dispatch si handled == true. Ese contrato
// (incluida la franja muerta entre el contenido y el track) se verifica en
// GuiScrollbar_ReservedStripIsConsumedByHitTest; aqui solo se prueban
// columnas que si son texto pintado.
//
// Prefijo: gui_interaction_*

#include "test_support.h"

#include "layout/Gutter.h"
#include "layout/Layout.h"
#include "platform/CellPos.h"
#include "platform/MouseEvent.h"
#include "rendering/Sink.h"
#include "rendering/gui/GuiRenderer.h"

namespace {

class NullGuiSink : public Sink {
public:
    bool writeStdout(const std::string&) override { return true; }
};

// Carga un documento con lineas largas y suficiente scroll vertical para
// que el scrollbar esté habilitado, renderiza y deja el estado en `gui`.
void setupDocWithScrollbar(Editor& ed, GuiRenderer& gui, int vpW, int vpH) {
    ed.resize(vpH, vpW);

    ed.active().filename = "/tmp/test.txt";
    std::vector<std::string> lines;
    for (int i = 0; i < 30; ++i) lines.push_back(std::string(200, 'x'));
    ed.active().document.restore(lines);

    // Forzar scrollbar visible (como hace GuiRunLoop::syncScrollbarInfo).
    gui.setScrollInfo({0, vpH, 30});

    ed.renderFrame();
}

// Verifica que un clic en `clickCol` (columna de pantalla, 0-based)
// mapee correctamente a la posicion logica del documento.
void checkMouseClickMapsToDoc(Editor& ed, int clickCol, int clickRow,
                              int expectedLine, int expectedCol) {
    InputEvent e = makeMousePressEvent(CellPos{clickCol, clickRow});
    ed.handleEvent(e);

    CHECK_EQ(ed.active().cursor.line, expectedLine);
    CHECK_EQ(ed.active().cursor.col, expectedCol);
}

// Abre el selector y baja hasta la posicion MRU `pos` antes de confirmar.
void activateAtMruPosition(Editor& ed, int pos) {
    openSelector(ed);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);
    for (int i = 1; i < pos; ++i) press(ed, InputEventType::MoveDown);
    press(ed, InputEventType::InsertNewline);
}

} // namespace

// Clic en columna dentro del area util: mapea correctamente.
TEST(gui_interaction_mouse_click_inside_useful_area) {
    auto gui = std::make_unique<GuiRenderer>();
    GuiRenderer& guiRef = *gui;
    Editor ed(std::move(gui));
    NullGuiSink sink;
    ed.setSink(sink);

    const int vpW = 80;
    const int vpH = 10;
    setupDocWithScrollbar(ed, guiRef, vpW, vpH);
    CHECK(guiRef.scrollbarEnabled());

    const Layout layout = guiRef.lastLayout();
    CHECK(layout.content.width < vpW);  // area reducida por el scrollbar

    const int gutter = gutterWidth(ed.active().document.lineCount(), vpW);
    const int clickCol = gutter;  // primera columna de texto (dentro del area util)
    // Clic en la primera columna de texto, linea 0 -> posicion (0, 0).
    checkMouseClickMapsToDoc(ed, clickCol, 0, 0, 0);
}

// Clic en columna cerca del extremo derecho (dentro del area util):
// mapea a la ultima columna de texto del area reducida.
TEST(gui_interaction_mouse_click_near_right_edge_inside_useful_area) {
    auto gui = std::make_unique<GuiRenderer>();
    GuiRenderer& guiRef = *gui;
    Editor ed(std::move(gui));
    NullGuiSink sink;
    ed.setSink(sink);

    const int vpW = 80;
    const int vpH = 10;
    setupDocWithScrollbar(ed, guiRef, vpW, vpH);
    CHECK(guiRef.scrollbarEnabled());

    const Layout layout = guiRef.lastLayout();
    CHECK(layout.content.width < vpW);

    const int gutter = gutterWidth(ed.active().document.lineCount(), vpW);
    // Ultima columna de pantalla dentro del area reducida
    // (content.width ya incluye el gutter, asi que content.width - 1 es la ultima columna
    // de pantalla del contenido pintado).
    const int lastUsefulCol = layout.content.width - 1;
    // Clic en la ultima columna util -> ultima columna de texto (linea 0).
    checkMouseClickMapsToDoc(ed, lastUsefulCol, 0, 0, lastUsefulCol - gutter);
}

// Clic en el gutter: mapea al inicio de la linea.
TEST(gui_interaction_mouse_click_in_gutter) {
    auto gui = std::make_unique<GuiRenderer>();
    GuiRenderer& guiRef = *gui;
    Editor ed(std::move(gui));
    NullGuiSink sink;
    ed.setSink(sink);

    const int vpW = 80;
    const int vpH = 10;
    setupDocWithScrollbar(ed, guiRef, vpW, vpH);
    // Clic en el gutter (columna 0) -> inicio de la linea (col 0).
    checkMouseClickMapsToDoc(ed, 0, 0, 0, 0);
}

// El selector GUI presenta la lista en orden MRU, resalta al buffer anterior
// y Enter activa exactamente el resaltado.
TEST(gui_interaction_buffer_selector_highlight_and_activation_follow_mru) {
    auto gui = std::make_unique<GuiRenderer>();
    GuiRenderer& guiRef = *gui;
    Editor ed(std::move(gui));
    NullGuiSink sink;
    ed.setSink(sink);

    // Creacion a, b, c, d: la MRU queda [d, c, b, a] con d activo.
    ed.active().filename = "/tmp/a.txt";
    newBuffer(ed);
    ed.active().filename = "/tmp/b.txt";
    newBuffer(ed);
    ed.active().filename = "/tmp/c.txt";
    newBuffer(ed);
    ed.active().filename = "/tmp/d.txt";

    // Historial de uso b, d, a -> MRU [a, d, b, c].
    activateAtMruPosition(ed, 2);  // [d, c, b, a] -> b
    activateAtMruPosition(ed, 1);  // [b, d, c, a] -> d
    activateAtMruPosition(ed, 3);  // [d, b, c, a] -> a
    CHECK_EQ(ed.active().displayName(), "a.txt");

    const std::vector<std::string> names = ed.bufferNames();
    CHECK_EQ(names.size(), 4u);
    CHECK_EQ(names[0], "a.txt");
    CHECK_EQ(names[1], "d.txt");
    CHECK_EQ(names[2], "b.txt");
    CHECK_EQ(names[3], "c.txt");

    // El selector GUI presenta la lista MRU y resalta al anterior (d).
    openSelector(ed);
    CHECK_EQ(ed.bufferSelectorIndex_, 1);

    ed.renderFrame();
    const auto& lines = guiRef.lastListLines();
    CHECK_EQ(lines[0].text, "  a.txt");
    CHECK_EQ(lines[1].text, "  d.txt");
    CHECK_EQ(lines[2].text, "  b.txt");
    CHECK_EQ(lines[3].text, "  c.txt");
    CHECK_EQ(guiRef.lastListSelected(), ed.bufferSelectorIndex_);
    CHECK_EQ(guiRef.lastListSelected(), 1);

    // Enter activa el buffer resaltado por la GUI (d), no otro.
    press(ed, InputEventType::InsertNewline);
    CHECK_EQ(ed.active().displayName(), "d.txt");
}
