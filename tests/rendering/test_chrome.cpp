// Tests del chrome inferior:
// el chrome (StatusBar + MessageBar) es un componente propio que solo recibe
// texto/numeros y devuelve la secuencia ANSI.
//
// Casos del plan:
//   - left corto / center corto / right corto                     -> cada bloque cabe
//   - left demasiado largo / path demasiado largo                 -> no desbordar
//   - todos demasiado largos                                      -> (path , nombre , estado , mensaje)
//   - terminal extremadamente angosto                             -> nada desborda
//   - bloque derecho: casos limite (totalLines 0 / varias lineas) -> ancho respetado
//   - accent de estado viaja como StyleRole (rol vs default)
//   - pantallas de listas usan sus propios roles (buffers / abrir)
//   - indicador "[*]" pintado con statusBarModified
//   - mensaje tipo Prompt se pinta con theme.prompt; Info no
//   - contrato de composicion: filas de statusBar y message independientes
//   - contrato de altura: height==1 solo statusBar; height==0 sin chrome
//   - glifo del icono de rama desde el tema (plain: ├ en vez de U+E0A0)
//
// Invariante central de todos los casos: 
// la barra NUNCA escribe fuera del ancho del area 
// cada fila visible mide a lo sumo `area.width` columnas.

#include <algorithm>
#include <string>
#include <vector>

#include "test_framework.h"
#include "helpers/test_render_utils.h"

#include "layout/Layout.h"
#include "app/Message.h"
#include "rendering/tty/TtyChrome.h"
#include "rendering/tty/TtyRenderer.h"

namespace {

using testutil::stripAnsi;

// Fila superior (StatusBar) e inferior (MessageBar) del texto ya sin ANSI, separadas por \r\n.
struct Rows {
    std::string fixed;   // barra de estado superior
    std::string message; // MessageBar (fila inferior)
};

} // namespace

// left corto: 
// nombre, ruta y estado cortos en una terminal generosa. 
// El bloque izquierdo cabe entero y el derecho queda anclado a la derecha.
TEST(chrome_left_corto) {
    ChromeData d;
    d.statusBar.name = "archivo.txt";
    d.statusBar.path = "/home/usuario";
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.totalLines = 1;

    std::string plain = stripAnsi(TtyChrome().render({0, 0, 80, 2}, d));
    size_t sep = plain.find("\r\n");
    Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
    
    // La fila fija ocupa exactamente el ancho del area 
    // (anclado a la derecha: el bloque "pct% (fila,col)" termina en el ultimo caracter).
    int col = 0;
    for (unsigned char c : r.fixed) if ((c & 0xC0) != 0x80) col++;
    CHECK_EQ(col, 80);
    CHECK(r.fixed.find("archivo.txt") != std::string::npos);
    CHECK(r.fixed.find("/home/usuario") != std::string::npos);
    CHECK(r.fixed.find("NAVEGACION") != std::string::npos);
    CHECK(r.fixed.find("0% (1,1)") != std::string::npos);
    
    // El bloque derecho queda pegado al borde derecho: 
    // tras el ultimo espacio no hay texto, el ")" del (1,1) es lo ultimo.
    CHECK_EQ(r.fixed.back(), ')');
}


// center corto: 
// en un ancho ajustado el relleno central es minimo/cero 
// y el bloque derecho sigue anclado a la derecha sin pisarse con el izquierdo.
TEST(chrome_center_corto) {
    ChromeData d;
    d.statusBar.name = "archivo.txt"; // 11 columnas
    d.statusBar.estado = "SELECCION"; // 9 columnas
    d.statusBar.totalLines = 1;

    // Presupuesto del bloque izquierdo en w=35:
    //   35 - (padL 1 + padR 3 + right 8) = 23 
    // -> caben nombre + " - " + estado.
    // El relleno central queda en cero o una columna de sobra.
    for (int w = 35; w <= 37; ++w) {
        std::string plain = stripAnsi(TtyChrome().render({0, 0, w, 2}, d));
        size_t sep = plain.find("\r\n");
        Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
        // la fila ocupa todo el ancho y nunca lo excede
        int col = 0;
        for (unsigned char c : r.fixed) if ((c & 0xC0) != 0x80) col++;
        CHECK_EQ(col, w);

        col = 0;
        for (unsigned char c : r.message) if ((c & 0xC0) != 0x80) col++;
        CHECK(col <= w);
    }
    
    // El bloque derecho nunca se pisa con el izquierdo: (1,1) pegado al borde.
    std::string plain = stripAnsi(TtyChrome().render({0, 0, 35, 2}, d));
    size_t sep = plain.find("\r\n");
    Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
    CHECK(r.fixed.find("archivo.txt - SELECCION") != std::string::npos);
    CHECK(r.fixed.find("0% (1,1)") != std::string::npos);
    CHECK_EQ(r.fixed.back(), ')');
}

// right corto: 
// sobreescritura explicita del bloque derecho (valor forzado, pantallas sin documento) de pocas columnas; 
// se usa tal cual y se ancla a la derecha.
TEST(chrome_right_corto) {
    ChromeData d;
    d.statusBar.name = "archivo.txt";
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.right = "2/5";               // override: sin documento no hay (fila,col)
    d.statusBar.totalLines = 0;

    std::string plain = stripAnsi(TtyChrome().render({0, 0, 40, 2}, d));
    size_t sep = plain.find("\r\n");
    Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
    int col = 0;
    for (unsigned char c : r.fixed) if ((c & 0xC0) != 0x80) col++;
    CHECK_EQ(col, 40);
    CHECK(r.fixed.find("2/5") != std::string::npos);
    CHECK(!(r.fixed.find("% (") != std::string::npos));
    CHECK(!(r.fixed.find("(1,1)") != std::string::npos));
    CHECK_EQ(r.fixed.back(), '5');
}


// left demasiado largo: 
// el nombre solo no cabe ni con el maximo fijo (kNameMax=30); 
// se trunca y nunca desborda el ancho.
TEST(chrome_left_demasiado_largo) {
    ChromeData d;
    d.statusBar.name = std::string(80, 'n');     // muy por encima de kNameMax
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.totalLines = 1;

    for (int w = 12; w <= 80; w += 7) {
        std::string plain = stripAnsi(TtyChrome().render({0, 0, w, 2}, d));
        size_t sep = plain.find("\r\n");
        Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
        // ocupa todo el ancho sin excederlo
        int col = 0;
        for (unsigned char c : r.fixed) if ((c & 0xC0) != 0x80) col++;
        CHECK_EQ(col, w);

        col = 0;
        for (unsigned char c : r.message) if ((c & 0xC0) != 0x80) col++;
        CHECK(col <= w);
    }
    
    // El estado NO se sacrifica antes que el nombre: se ve entero.
    std::string plain = stripAnsi(TtyChrome().render({0, 0, 80, 2}, d));
    size_t sep = plain.find("\r\n");
    Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
    CHECK(r.fixed.find("NAVEGACION") != std::string::npos);
    CHECK(r.fixed.find("0% (1,1)") != std::string::npos);
    CHECK(!(r.fixed.find(std::string(80, 'n')) != std::string::npos)); // el nombre completo no aparece
}

// path demasiado largo:
// la ruta se sacrifica ANTES que el nombre (truncada por la IZQUIERDA con "..." al inicio) 
// y el derecho queda intacto.
TEST(chrome_path_demasiado_largo) {
    ChromeData d;
    d.statusBar.name = "archivo.txt";
    d.statusBar.path = "/" + std::string(80, 'n') + "/cola_final.txt"; // muy larga
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.totalLines = 1;

    for (int w = 20; w <= 80; w += 5) {
        std::string plain = stripAnsi(TtyChrome().render({0, 0, w, 2}, d));
        size_t sep = plain.find("\r\n");
        Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
        // ocupa todo el ancho sin excederlo
        int col = 0;
        for (unsigned char c : r.fixed) if ((c & 0xC0) != 0x80) col++;
        CHECK_EQ(col, w);

        col = 0;
        for (unsigned char c : r.message) if ((c & 0xC0) != 0x80) col++;
        CHECK(col <= w);
    }
    
    // En ancho generoso el nombre queda entero y la ruta truncada al frente.
    std::string plain = stripAnsi(TtyChrome().render({0, 0, 80, 2}, d));
    size_t sep = plain.find("\r\n");
    Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
    CHECK(r.fixed.find("archivo.txt") != std::string::npos);
    CHECK(r.fixed.find("...") != std::string::npos);            // la ruta se corto por la izquierda
    CHECK(r.fixed.find("cola_final.txt") != std::string::npos); // se conserva la cola de la ruta
    CHECK(r.fixed.find("NAVEGACION") != std::string::npos);
    CHECK(r.fixed.find("0% (1,1)") != std::string::npos);
}

// todos demasiado largos: 
// nombre, ruta, estado, mensaje y bloque derecho juntos
// cada uno cede lo suyo sin que ninguna fila desborde el ancho.
TEST(chrome_todos_demasiado_largos) {
    ChromeData d;
    
    d.statusBar.name = std::string(80, 'n');
    d.statusBar.path = "/" + std::string(80, 'n') + "/x.txt";
    d.statusBar.estado = std::string(40, 'n');
    d.message = std::string(120, 'm');
    d.statusBar.right = std::string(40, 'n');
    d.statusBar.totalLines = 1000;
    d.statusBar.cursorLine = 256;
    d.statusBar.cursorCol = 512;

    for (int w = 1; w <= 100; ++w) {
        std::string plain = stripAnsi(TtyChrome().render({0, 0, w, 2}, d));
        size_t sep = plain.find("\r\n");
        Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
        // la barra fija SIEMPRE llena el ancho
        int col = 0;
        for (unsigned char c : r.fixed) if ((c & 0xC0) != 0x80) col++;
        CHECK_EQ(col, w);

        col = 0;
        for (unsigned char c : r.message) if ((c & 0xC0) != 0x80) col++;
        CHECK(col <= w);
    }
}

// terminal extremadamente angosto: 
// desde 1 columna en adelante la barra nunca escribe fuera del ancho, por mas largo que sea el contenido. 
TEST(chrome_terminal_extremadamente_angosta) {
    ChromeData d;
    
    d.statusBar.name = std::string(80, 'n');
    d.statusBar.path = "/" + std::string(80, 'n');
    d.statusBar.estado = std::string(30, 'n');
    d.message = std::string(120, 'm');
    d.statusBar.totalLines = 1;

    for (int w = 1; w <= 11; ++w) {
        std::string plain = stripAnsi(TtyChrome().render({0, 0, w, 2}, d));
        size_t sep = plain.find("\r\n");
        Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
        // llena exactamente y nunca desborda
        int col = 0;
        for (unsigned char c : r.fixed) if ((c & 0xC0) != 0x80) col++;
        CHECK_EQ(col, w);

        col = 0;
        for (unsigned char c : r.message) if ((c & 0xC0) != 0x80) col++;
        CHECK(col <= w);
        CHECK(!r.fixed.empty());
    }
}

// Casos limite del bloque derecho: 
// sin totalLines (0 lineas) no hay porcentual; con varias lineas el pct se calcula. 
// En ambos el ancho se respeta y el bloque queda a la derecha.
TEST(chrome_right_block_edge_layout) {
    for (int w = 15; w <= 40; w += 5) {
        ChromeData d;
        
        d.statusBar.name = "a.txt";
        d.statusBar.estado = "NAVEGACION";
        d.statusBar.totalLines = 5;
        d.statusBar.cursorLine = 2; // 2/(5-1) = 50%
        
        std::string plain = stripAnsi(TtyChrome().render({0, 0, w, 2}, d));
        size_t sep = plain.find("\r\n");
        Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
        int col = 0;
        for (unsigned char c : r.fixed) if ((c & 0xC0) != 0x80) col++;
        CHECK_EQ(col, w);
        // el (fila,col) cabe entero aca
        CHECK_EQ(r.fixed.back(), ')');
    }
    
    // Sin documento (totalLines=0): 
    // el bloque derecho se calcula igual
    // (pct 0, (1,1)) si no hay override; 
    // 0% -> 1 columna, ancho respetado.
    ChromeData d;
    d.statusBar.name = "a.txt";
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.totalLines = 0;
    std::string plain = stripAnsi(TtyChrome().render({0, 0, 30, 2}, d));
    size_t sep = plain.find("\r\n");
    Rows r = sep == std::string::npos ? Rows{plain, ""} : Rows{plain.substr(0, sep), plain.substr(sep + 2)};
    int col = 0;
    for (unsigned char c : r.fixed) if ((c & 0xC0) != 0x80) col++;
    CHECK_EQ(col, 30);
    CHECK(r.fixed.find("0% (1,1)") != std::string::npos);
    CHECK_EQ(r.fixed.back(), ')');
}

// el accent de la etiqueta de estado viaja como StyleRole
// el default usa statusBarAccent.
TEST(chrome_estado_accent_from_role) {
    TtyTheme t = defaultTheme();
    TtyChrome bar;
    Rect area;
    
    t.statusBarAccent = "\x1b[34m";      // azul (default)
    t.accentNavegacion = "\x1b[33m";     // amarillo (estado activo)
    bar.setTheme(t);
    area.width = 40; area.height = 2;

    ChromeData d;
    d.statusBar.name = "a.txt";
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.totalLines = 1;

    const std::string fallback = bar.render(area, d);
    CHECK(fallback.find(t.statusBarAccent) != std::string::npos);

    const std::string withAccent = bar.render(area, d, StyleRole::AccentNavegacion);
    CHECK(withAccent.find(t.accentNavegacion) != std::string::npos);
    CHECK(withAccent.find(t.statusBarAccent) == std::string::npos);
    CHECK(withAccent != fallback);
}


// las pantallas de listas usan sus roles (no el default).
// Antes lo garantizaba el campo estadoAccent del DTO
// ahora el rol viaja como parámetro. 
// Tema custom con los tres ANSI distintos para que el test distinga rol vs default.
TEST(chrome_list_screens_use_their_roles) {
    TtyTheme t = defaultTheme();
    t.statusBarAccent = "\x1b[34m";
    t.accentBuffers = "\x1b[31m";
    t.accentAbrir = "\x1b[32m";
    TtyRenderer tr;
    tr.setTheme(t);

    const std::string buf = tr.buildBufferListScreen({"a.txt"}, 0, 0, 80, 5);
    CHECK(buf.find(t.accentBuffers) != std::string::npos);
    CHECK(buf.find(t.statusBarAccent) == std::string::npos);

    const std::string file = tr.buildFileListScreen(
        std::vector<FileListItem>{{"a.txt", false}}, 0, 0, "/ruta",
        MessageBarData("ayuda"), 80, 5);
    CHECK(file.find(t.accentAbrir) != std::string::npos);
    CHECK(file.find(t.statusBarAccent) == std::string::npos);
}

// La lista de cambios de git (Ctrl+K g) tiene chrome propio: la raíz del repo
// componentida como en el editor (nombre = último componente, ruta = padre),
// etiqueta "GIT STATUS", el mismo accent de las listas y MessageBar poblado
// (a diferencia del selector de buffers, que no lo pinta).
TEST(chrome_git_status_list_screen_chrome) {
    TtyTheme t = defaultTheme();
    t.accentBuffers = "\x1b[31m";
    TtyRenderer tr;
    tr.setTheme(t);

    const MessageBarData msg{std::string("El archivo ya no existe: /repo/x"),
                             MessageKind::Warning};
    const std::string buf = tr.buildGitStatusListScreen(
        {"a.txt", "sub/b.txt"}, 1, 0, "/repo", msg, 80, 5);
    CHECK(buf.find("GIT STATUS") != std::string::npos);
    // Raíz "/repo": nombre = "repo", ruta = padre "/". Los fragmentos llevan
    // ANSI entre medios: la composición se verifica sobre el texto plano.
    CHECK(stripAnsi(buf).find("repo - / - GIT STATUS") != std::string::npos);
    CHECK(buf.find("2/2") != std::string::npos);
    CHECK(buf.find("a.txt") != std::string::npos);
    CHECK(buf.find("sub/b.txt") != std::string::npos);
    CHECK(buf.find(t.accentBuffers) != std::string::npos);
    // No es el chrome del selector de buffers.
    CHECK(buf.find("SELECCIONAR") == std::string::npos);
    // El aviso de la vista se pinta en el MessageBar.
    CHECK(buf.find("El archivo ya no existe: /repo/x") != std::string::npos);
}

// el indicador "[*]" se pinta con statusBarModified, 
TEST(chrome_modified_indicator_styled) {
    TtyTheme t = defaultTheme();
    t.statusBarModified = "\x1b[1;38;5;200m";
    TtyChrome bar;
    bar.setTheme(t);
    Rect area; area.width = 60; area.height = 2;

    ChromeData d;
    d.statusBar.name = "x.cc";
    d.statusBar.modified = true;
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.totalLines = 1;

    const std::string out = bar.render(area, d);
    CHECK(out.find(t.statusBarModified + " [*]") != std::string::npos);

    ChromeData c = d;
    c.statusBar.modified = false;
    CHECK(bar.render(area, c).find(" [*]") == std::string::npos);
}

// un mensaje de tipo Prompt se pinta con theme.prompt
// los mensajes Info no llevan ese estilo.
TEST(chrome_prompt_message_styled) {
    TtyTheme t = defaultTheme();
    // Italica: distintiva, no colisiona con el bold de la etiqueta de estado.
    t.prompt = "\x1b[3m";
    TtyChrome bar;
    bar.setTheme(t);
    Rect area; area.width = 60; area.height = 2;

    ChromeData d;
    d.statusBar.name = "x";
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.totalLines = 1;
    d.message = MessageBarData("Guardar archivo: /tmp/x", MessageKind::Prompt);

    const std::string out = bar.render(area, d);
    CHECK(out.find(t.prompt + "Guardar archivo: /tmp/x") != std::string::npos);

    // Con boldPrefix solo la etiqueta va en negrita: el input/resto va sin
    // negrita (hay un reset entre ambos tramos, ya no son contiguos).
    ChromeData split = d;
    split.message.boldPrefix = 17;  // "Guardar archivo: ".size()
    const std::string outSplit = bar.render(area, split);
    CHECK(outSplit.find(t.prompt + "Guardar archivo: ") != std::string::npos);
    CHECK(outSplit.find(t.prompt + "Guardar archivo: /tmp/x") == std::string::npos);
    CHECK(outSplit.find("/tmp/x") != std::string::npos);

    ChromeData c = d;
    c.message = MessageBarData("ayuda", MessageKind::Info);
    CHECK(bar.render(area, c).find(t.prompt) == std::string::npos);
}

// Contrato de composicion: 
// ChromeData = StatusBar + MessageBar independientes.
// Cambio solo en statusBar -> solo fila superior
// cambio solo en message -> solo fila inferior.
TEST(chrome_status_and_message_change_isolated_rows) {
    TtyChrome bar;
    ChromeData base;
    base.statusBar.name = "a.txt";
    base.statusBar.path = "/ruta";
    base.statusBar.estado = "NAVEGACION";
    base.statusBar.totalLines = 3;
    base.message = MessageBarData("msg uno", MessageKind::Info);

    // Solo StatusBar: cambia el nombre, mismo Message.
    ChromeData onlyStatusBar = base;
    onlyStatusBar.statusBar.name = "b.txt";
    CHECK(bar.renderStatusBar(80, onlyStatusBar.statusBar) !=
          bar.renderStatusBar(80, base.statusBar));
    CHECK_EQ(bar.renderMessageBar(80, onlyStatusBar.message),
             bar.renderMessageBar(80, base.message));
             
    std::string plainRs = stripAnsi(bar.render({0, 0, 80, 2}, onlyStatusBar));
    size_t sepRs = plainRs.find("\r\n");
    Rows rs = sepRs == std::string::npos ? Rows{plainRs, ""} : Rows{plainRs.substr(0, sepRs), plainRs.substr(sepRs + 2)};
    std::string plainR0 = stripAnsi(bar.render({0, 0, 80, 2}, base));
    size_t sepR0 = plainR0.find("\r\n");
    Rows r0 = sepR0 == std::string::npos ? Rows{plainR0, ""} : Rows{plainR0.substr(0, sepR0), plainR0.substr(sepR0 + 2)};
    CHECK(rs.fixed != r0.fixed);
    CHECK_EQ(rs.message, r0.message);

    // Solo MessageBar: mismo StatusBar, cambia el texto.
    ChromeData onlyMsg = base;
    onlyMsg.message = MessageBarData("msg dos", MessageKind::Info);
    CHECK_EQ(bar.renderStatusBar(80, onlyMsg.statusBar),
             bar.renderStatusBar(80, base.statusBar));
    CHECK(bar.renderMessageBar(80, onlyMsg.message) !=
          bar.renderMessageBar(80, base.message));
          
    std::string plainRm = stripAnsi(bar.render({0, 0, 80, 2}, onlyMsg));
    size_t sepRm = plainRm.find("\r\n");
    Rows rm = sepRm == std::string::npos ? Rows{plainRm, ""} : Rows{plainRm.substr(0, sepRm), plainRm.substr(sepRm + 2)};
    CHECK_EQ(rm.fixed, r0.fixed);
    CHECK(rm.message != r0.message);
}

// Contrato de altura: 
// height == 1 -> solo StatusBar
// (byte a byte igual a renderStatusBar, sin separador de filas); 
TEST(chrome_height_one_renders_only_status) {
    TtyChrome bar;
    ChromeData d;
    
    d.statusBar.name = "a.txt";
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.totalLines = 3;
    d.message = MessageBarData("msg visible", MessageKind::Info);

    for (int w : {1, 20, 80}) {
        const std::string full = bar.render({0, 0, w, 1}, d);
        CHECK_EQ(full, bar.renderStatusBar(w, d.statusBar));
        CHECK(full.find("\r\n") == std::string::npos);
        CHECK(!full.empty());
    }
}

// height == 0 -> sin chrome (string vacio, append no toca el buffer).
TEST(chrome_height_zero_renders_empty) {
    TtyChrome bar;
    ChromeData d;
    d.statusBar.name = "a.txt";
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.totalLines = 3;
    d.message = MessageBarData("msg", MessageKind::Info);

    for (int w : {0, 1, 80}) {
        CHECK(bar.render({0, 0, w, 0}, d).empty());
        std::string out = "prefijo";
        bar.append(out, {0, 0, w, 0}, d);
        CHECK_EQ(out, "prefijo");
    }
}

// El glifo del ícono de rama es configurable por tema (en producción lo
// fija MAESTRO_BRANCH_ICON al construir el tema): con un glifo alternativo
// (├, U+251C, box-drawing presente en toda fuente monoespaciada) la
// StatusBar lo emite en vez de U+E0A0 — para terminales sin Nerd Font,
// donde U+E0A0 sería .notdef. Ambos glifos ocupan 1 columna: el ancho
// visible y la composición no cambian. Los temas se fijan explícitamente
// para que el test no dependa del entorno.
TEST(chrome_branch_icon_glyph_from_theme) {
    TtyTheme nerd = defaultTheme();
    nerd.statusBranchIconGlyph = std::string(chrome::kStatusBranchIcon);
    TtyTheme plain = defaultTheme();
    plain.statusBranchIconGlyph = "\xE2\x94\x9C";  // ├

    ChromeData d;
    d.statusBar.name = "x.cc";
    d.statusBar.path = "/home/a";
    d.statusBar.branch = "main";
    d.statusBar.estado = "NAVEGACION";
    d.statusBar.totalLines = 1;

    TtyChrome barNerd, barPlain;
    barNerd.setTheme(nerd);
    barPlain.setTheme(plain);

    const std::string outNerd = barNerd.renderStatusBar(80, d.statusBar);
    const std::string outPlain = barPlain.renderStatusBar(80, d.statusBar);

    // Tema default: U+E0A0 tal cual (paridad con la GUI).
    CHECK(outNerd.find(std::string(chrome::kStatusBranchIcon)) !=
          std::string::npos);
    // Tema con glifo alternativo: ├ delante de la rama y U+E0A0 ya no aparece.
    CHECK(outPlain.find("\xE2\x94\x9C main") != std::string::npos);
    CHECK(outPlain.find(std::string(chrome::kStatusBranchIcon)) ==
          std::string::npos);

    // El swap es 1 columna por 1 columna: misma composición y mismo ancho.
    // El ancho se mide con el mismo criterio que producción
    // (chrome::colCount -> utf8::columnOf), no con un conteo de codepoints
    // a mano: el contrato de ChromeLayout es en COLUMNAS VISUALES.
    const std::string expected =
        std::string("x.cc - /home/a - \xE2\x94\x9C main - NAVEGACION");
    CHECK(stripAnsi(outPlain).find(expected) != std::string::npos);
    CHECK_EQ(chrome::colCount(stripAnsi(outPlain)),
             chrome::colCount(stripAnsi(outNerd)));
    CHECK_EQ(chrome::colCount(stripAnsi(outPlain)), 80);
}
