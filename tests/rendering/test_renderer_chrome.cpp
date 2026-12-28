// ---------------------------------------------------------------------------
// Chrome / barra de estado de dos filas.
// Prefijo de tests: rchrome_
//
// Resumen:
//   Verifica los bytes ANSI y el layout de la barra fija y de la fila de
//   mensajes: formato nombre-ruta-ESTADO, indicador de modificado, bloques
//   fijos (Ln,Col) y porcentaje, y la politica de sacrificio en terminales
//   angostas.
//
// Casos que cubre:
//   - presencia de las dos filas y estilo de la barra fija;
//   - formato "nombre - ruta - ESTADO" y los cuatro estados;
//   - la rama con su icono git delante (y su truncado de cola) entre la ruta
//     y el estado; sin rama (fuera de git) no hay icono ni separadores vacios;
//   - asignación por presupuesto REAL (sin topes fijos): nombre y ruta enteros
//     cuando entran; la rama entera si cabe y truncada desde el final si no;
//   - indicador [*] (reserva, ajuste exacto y sin espacio disponible);
//   - relleno hasta el ancho completo y terminales muy angostas;
//   - bloque derecho (fila,columna) y porcentaje vertical;
//   - sacrificio de la ruta antes que el nombre;
//   - la fila de mensajes no compite con la barra fija.
//
// Invariantes:
//   - la barra nunca desborda viewport.width;
//   - nombre y estado se reservan antes que la ruta; el nombre no se corta
//     para dejar entrar la ruta;
//   - [*] se reserva entero cuando hay lugar y no se parte;
//   - el bloque derecho permanece visible aunque el ancho sea minimo;
//   - la segunda fila (mensajes) se trunca de forma independiente.
//
// Ejecutar solo este grupo:  make test-one FILTER='rchrome_*'
// ---------------------------------------------------------------------------
#include "test_framework.h"
#include "helpers/renderer_test_fixtures.h"
#include "rendering/ChromeLayout.h"

using namespace renderertest;

// Icono git de la rama: glifo powerline U+E0A0 que ChromeLayout antepone a
// la rama (chrome::kStatusBranchIcon) solo cuando hay rama (archivo bajo
// git). Se replica aqui como literal para que el test congele el byte.
constexpr const char* kBranchIcon = "\xEE\x82\xA0";  // U+E0A0

// Debe haber exactamente una fila fija (fondo gris 60%) y una fila de mensajes (sin estilo). 
// El texto del mensaje no debe estar estilizado.
TEST(rchrome_two_rows_present) {
    std::string out = barFrame("/a/b.txt", false, "hola", State::Navegacion, 200);
    CHECK(out.find("\x1b[38;2;140;140;140m\x1b[48;2;25;26;27m") != std::string::npos);
    CHECK(out.find("hola") != std::string::npos);
    CHECK(!(out.find(std::string("\x1b[38;2;140;140;140m\x1b[48;2;25;26;27m") + "hola") != std::string::npos));
}

// <nombre> - <ruta> - <ESTADO>, en ese orden. Se compara sobre el texto plano (stripAnsi): 
// los fragmentos llevan colores distintos
// (nombre blanco, estado dorado) que rompen la contiguedad cruda.
TEST(rchrome_left_format_name_path_estado) {
    std::string out = barFrame("/home/alice/proyecto/odo.txt", false, "", State::Navegacion, 200);
    CHECK(stripAnsi(out).find("odo.txt - /home/alice/proyecto - NAVEGACION") != std::string::npos);
}

// La rama se intercala entre la ruta y el estado, con su ícono git delante
// (" <rama>"). Sin rama la composición histórica queda intacta (sin
// separadores vacíos ni ícono).
TEST(rchrome_branch_appears_between_path_and_estado) {
    std::string out = barFrame("/home/a/x.cc", false, "", State::Navegacion, 200, "main");
    const std::string expected =
        std::string("x.cc - /home/a - ") + kBranchIcon + " main - NAVEGACION";
    CHECK(stripAnsi(out).find(expected) != std::string::npos);
}

TEST(rchrome_branch_without_path) {
    std::string out = barFrame("x.cc", false, "", State::Navegacion, 200, "feature/x");
    const std::string expected =
        std::string("x.cc - ") + kBranchIcon + " feature/x - NAVEGACION";
    CHECK(stripAnsi(out).find(expected) != std::string::npos);
}

TEST(rchrome_branch_empty_keeps_historical_format) {
    std::string out = barFrame("/home/a/x.cc", false, "", State::Navegacion, 200, "");
    CHECK(stripAnsi(out).find("x.cc - /home/a - NAVEGACION") != std::string::npos);
    CHECK(!(stripAnsi(out).find("-  -") != std::string::npos));
    // Sin rama (archivo fuera de git) no se antepone ícono alguno.
    CHECK(!(stripAnsi(out).find(kBranchIcon) != std::string::npos));
}

// Rama que entra entera en el presupuesto: se muestra COMPLETA. Ya no hay un
// tope fijo para la rama: la cota es el ancho real de la barra (lo que sobra
// después de nombre + estado + bloque derecho).
TEST(rchrome_branch_fits_shown_whole) {
    const std::string rama = std::string(60, 'r');
    std::string out = barFrame("/home/a/x.cc", false, "", State::Navegacion, 200, rama);
    const std::string plain = stripAnsi(out);
    const std::string head = std::string("x.cc - /home/a - ") + kBranchIcon + " ";
    CHECK(plain.find(head) != std::string::npos);
    // La rama completa (60 caracteres) aparece entera: antes se truncaba a
    // 38 por un tope fijo de 40 columnas que ya no existe.
    CHECK(plain.find(head + rama) != std::string::npos);
    CHECK_EQ(barVisibleCols(out), 200);
}

// Rama larga: el ícono queda al frente y el nombre se trunca desde el final
// contra el presupuesto REAL restante (no hay tope fijo para la rama). En
// ancho 60, después de nombre + estado quedan 28 columnas para el fragmento
// completo icono+espacio+nombre: entra icono + espacio + 26 'r'.
TEST(rchrome_branch_long_name_truncates_tail_keeps_icon) {
    const std::string rama = std::string(60, 'r');
    std::string out = barFrame("/home/a/x.cc", false, "", State::Navegacion, 60, rama);
    const std::string plain = stripAnsi(out);
    const std::string head = std::string("x.cc - ") + kBranchIcon + " ";
    CHECK(plain.find(head) != std::string::npos);
    // El fragmento queda recortado a 28 columnas (el remanente real):
    // icono + espacio + 26 'r'; el fragmento no supera lo que queda.
    CHECK(plain.find(std::string(26, 'r')) != std::string::npos);
    CHECK(plain.find(std::string(27, 'r')) == std::string::npos);
    // La ruta se sacrifica (la rama tiene más prioridad que la ruta) y la
    // barra sigue midiendo exactamente el ancho pedido.
    CHECK(plain.find("/home/a") == std::string::npos);
    CHECK_EQ(barVisibleCols(out), 60);
}

// Nombre largo en ancho generoso: se muestra COMPLETO. Ya no hay tope fijo
// para el nombre (antes: 30 columnas); la cota es el ancho real de la barra.
TEST(rchrome_name_not_capped_when_it_fits) {
    const std::string nombre = std::string(50, 'n') + ".txt";
    std::string out = barFrame("/dir/" + nombre, false, "", State::Navegacion, 200);
    CHECK(stripAnsi(out).find(nombre) != std::string::npos);
    CHECK_EQ(barVisibleCols(out), 200);
}

// Ruta larga en ancho generoso: se muestra COMPLETA (con lo que sobra del
// ancho, no con un tope fijo de 40/60 columnas como antes).
TEST(rchrome_path_not_capped_when_it_fits) {
    const std::string dir = "/home/alice/proyecto/con/un/directorio/bastante/largo/de/verificacion";
    std::string out = barFrame(dir + "/archivo.txt", false, "", State::Navegacion, 200);
    const std::string plain = stripAnsi(out);
    CHECK(plain.find("archivo.txt - " + dir + " - NAVEGACION") != std::string::npos);
    CHECK(plain.find("...") == std::string::npos);  // no hubo truncado
    CHECK_EQ(barVisibleCols(out), 200);
}

// Ruta que EXCEDE el espacio disponible: aquí se verifica el reparto
// dinámico en sí (no sólo que no haya topes fijos). En ancho 80:
//   - pads: 1 izq + 3 der = 4;
//   - bloque derecho "0% (1,1)" = 8 -> presupuesto izquierdo = 80-4-8 = 68;
//   - nombre "archivo.txt" (11) y modo "NAVEGACION" (10) completos;
//   - rama: icono + espacio + "main" = 6, entera (conserva su espacio);
//   - separadores: 3 (" - ") por cada segmento presente, 3 en total = 9;
//   - ruta: recibe EXACTAMENTE lo que queda = 68 - (11+10+6+9) = 32.
// La ruta se trunca desde el FRENTE con "..." y conserva el componente final
// ("componente/final"); la barra mide exactamente las 80 columnas pedidas.
TEST(rchrome_path_overflow_uses_exact_remaining_and_truncates_front) {
    const std::string nombre = "archivo.txt";
    const std::string dir =
        "/home/alice/proyecto/un/directorio/muy/largo/con/componente/final";
    const std::string rama = "main";
    const int width = 80;

    std::string out = barFrame(dir + "/" + nombre, false, "", State::Navegacion,
                               width, rama);
    const std::string plain = stripAnsi(out);

    // La ruta ocupa las 32 columnas restantes: "..." + los últimos 29 chars.
    const std::string expectedPath = "...uy/largo/con/componente/final";
    CHECK_EQ(chrome::colCount(expectedPath), 32);
    // Nombre, rama y modo completos, con el reparto exacto (68 columnas).
    const std::string expectedLeft =
        nombre + " - " + expectedPath + " - " +
        kBranchIcon + " " + rama + " - NAVEGACION";
    CHECK_EQ(chrome::colCount(expectedLeft), 68);
    CHECK(plain.find(expectedLeft) != std::string::npos);

    // Truncado real desde el frente: la ruta original no aparece entera, el
    // "..." está al inicio del fragmento y el componente final se conserva.
    CHECK(plain.find(dir) == std::string::npos);
    CHECK(plain.find("...uy/largo/con/componente/final") != std::string::npos);
    // El nombre y el modo no se recortaron.
    CHECK(plain.find(nombre) != std::string::npos);
    CHECK(plain.find("NAVEGACION") != std::string::npos);
    // El bloque derecho sigue intacto y la barra tiene el ancho exacto.
    CHECK(plain.find("0% (1,1)") != std::string::npos);
    CHECK_EQ(barVisibleCols(out), width);
}

// En terminales angostas la rama se sacrifica (como la ruta) pero la barra
// nunca desborda: el ancho visible sigue siendo exactamente `width`.
TEST(rchrome_branch_narrow_width_never_overflows) {
    for (int w : {4, 8, 12, 20, 30, 40, 80}) {
        std::string out = barFrame("/home/a/x.cc", false, "", State::Navegacion, w, "main");
        CHECK_EQ(barVisibleCols(out), w);
    }
}

TEST(rchrome_modified_indicator) {
    // Un cambio sin guardar agrega [*] junto al nombre
    std::string out = barFrame("/home/a/x.cc", true, "", State::Navegacion, 200);
    CHECK(stripAnsi(out).find("x.cc [*] - /home/a - NAVEGACION") != std::string::npos);
}

// Un nombre de archivo largo + modified=true: el sufijo [*]
// se RESERVA entero y NO debe perderse ni cortarse.
// La parte del nombre es la que cede (se trunca), nunca el indicador,
// para que el usuario siempre sepa que hay cambios sin guardar.
TEST(rchrome_modified_indicator_survives_long_name) {
    const std::string nombre = "un_archivo_muy_muy_largo_para_verificar_"
                               "el_indicador_de_modificado_en_la_barra.txt";
    std::string out = barFrame("/dir/" + nombre, true, "", State::Navegacion, 200);
    CHECK(out.find("[*]") != std::string::npos);
    CHECK(!(out.find("[*" ANSI_RESET) != std::string::npos));

    // Con el mismo nombre pero sin cambios, el indicador no debe estar.
    std::string limpio = barFrame("/dir/" + nombre, false, "", State::Navegacion, 200);
    CHECK(!(limpio.find("[*]") != std::string::npos));
}

TEST(rchrome_modified_marker_exact_fit) {
    std::string out = barFrame("/a/x.cc", true, "", State::Navegacion, 29);
    CHECK(out.find(" [*]") != std::string::npos);
    CHECK(stripAnsi(out).find("NAVEGACION") != std::string::npos);
    CHECK_EQ(barVisibleCols(out), 29);
}

TEST(rchrome_modified_marker_no_room_uses_modified_color) {
    std::string out = barFrame("/a/x.cc", true, "", State::Navegacion, 28);
    CHECK(!(stripAnsi(out).find(" [*]") != std::string::npos));
    CHECK(out.find(std::string("\x1b[1m\x1b[38;2;221;221;0m")) != std::string::npos);
    CHECK_EQ(barVisibleCols(out), 28);
}

// Caso extremo de la revision: 
// ancho de terminal apenas mayor que la etiqueta de estado 
// (Seleccion -> "SELECCION", 9 columnas).
// Ahi partsBudget = budget - estadoW - sep podia volverse negativo y el
// bloque final (" - SELECCION") exceder viewport.width.
// El bloque Ln/Col fijo a la derecha tambien exige ancho: por eso recursemos la
// ventana de anchos donde el presupuesto izquierdo queda en esa banda.
TEST(rchrome_label_fills_whole_width_edge) {
    for (int width = 15; width <= 40; ++width) {
        std::string out = barFrame("/a/archivo.txt", false, "", State::Seleccion, width);
        int barW = barVisibleCols(out);
        CHECK(barW <= width); // nunca debe desbordar el ancho de la terminal
    }
}

TEST(rchrome_label_fills_whole_width_edge_normal) {
    // Mismo chequeo con NAVEGACION (10 cols), cuya banda desbordada cae en
    // anchos un poco menores.
    for (int width = 15; width <= 34; ++width) {
        std::string out = barFrame("/a/archivo.txt", false, "", State::Navegacion, width);
        int barW = barVisibleCols(out);
        CHECK(barW <= width);
    }
}

TEST(rchrome_state_labels) {
    // SELECCION y COMANDO se mapean 1 a 1 con los estados Seleccion y Prefix.
    std::string sel = barFrame("/a.txt", false, "", State::Seleccion, 200);
    CHECK(stripAnsi(sel).find("a.txt - / - SELECCION") != std::string::npos);

    std::string pre = barFrame("/a.txt", false, "", State::Prefix, 200);
    CHECK(stripAnsi(pre).find("a.txt - / - COMANDO") != std::string::npos);
}

TEST(rchrome_right_block_always_visible) {
    // (fila,columna) y el porcentaje de altura siempre se muestran, anclados
    // a la derecha, incluso en una terminal estrecha: no es un derrota del
    // sacrificio. Con un documento de una sola linea, la posicion del cursor
    // (linea 0) es 0% del archivo.
    std::string out = barFrame("/data/muy/largo/dir/de/archivos/nombre.txt", false, "",
                               State::Navegacion, 20);
    CHECK(out.find("(1,1)") != std::string::npos);
    CHECK(stripAnsi(out).find("0%") != std::string::npos);
}

// El bloque derecho conserva (fila,columna) y agrega la posicion vertical
// del cursor como porcentaje del archivo: 
// 0% en la primera linea, 100% en la ultima. 
// En un doc de 6 lineas, la linea 2 esta al 40% (2 / (6-1)).
TEST(rchrome_cursor_percentage_position) {
    const int lines = 6;
    for (int cursorLine : {0, 2, 5}) {
        Document doc;
        doc.restore(std::vector<std::string>(static_cast<size_t>(lines), "x"));
        Viewport v;
        v.top = 0;
        v.height = 1;
        v.width = 200;
        Cursor c;
        c.line = cursorLine;
        c.col = 0;
        TtyRenderer r;
        
        int expected = (cursorLine * 100) / (lines - 1);
        std::string out = r.buildScreen(doc, c, v, "/a.txt", false,
                                        makeChromeRequest("", State::Navegacion),
                                        std::nullopt);
        CHECK(stripAnsi(out).find(std::to_string(expected) + "%") != std::string::npos);
    }
}

// Terminal no muy ancha: 
// la ruta cede con "..." al inicio, el nombre y los bloques (linea,col) / % se mantienen enteros.
TEST(rchrome_path_sacrificed_before_name) {
    std::string out = barFrame(
        "/a/very/long/directory/chain/for/the/path/iz/archivo.txt", false, "", State::Navegacion, 55);
    CHECK(out.find("archivo.txt") != std::string::npos);     // nombre intacto
    CHECK(out.find("...") != std::string::npos);             // la ruta se corto con "..." al inicio
    CHECK(out.find("NAVEGACION") != std::string::npos);      // etiqueta de estado intacta
    CHECK(out.find("(1,1)") != std::string::npos);
}

// El nombre se reserva primero; 
// la ruta toma SOLO lo que sobra y se agota (hasta "..." ) antes de tocar el nombre. 
// En un presupuesto apretado, el nombre queda completo y la ruta se reduce a lo minimo.
// (El ancho considera el padding de la barra y el bloque %:
// con mas columnas la ruta mostraria mas alla de "...".)
TEST(rchrome_path_uses_rest_after_name_reserved) {
    std::string out = barFrame("/some/verylongdirectorychainloading/ending.txt", false, "", State::Navegacion, 41);
    CHECK(stripAnsi(out).find("ending.txt - ... - NAVEGACION") != std::string::npos);
    // La ruta casi no deja componente visible: su nombre de archivo no debe colarse en el recorte.
    CHECK(!(out.find("verylongdirectory") != std::string::npos));
}

TEST(rchrome_second_row_message_independent) {
    // La MessageBar es propia: se muestra tal cual y se trunca al
    // ancho de la terminal (descontando el padding de la barra superior)
    // sin competir con la barra fija.
    std::string out = barFrame("/a.txt", false, "mensaje de estado", State::Navegacion, 15);
    CHECK(out.find("mensaje de ") != std::string::npos);             // truncado a 11 columnas (15 - 1 izq - 3 der)
    CHECK(!(out.find("mensaje de estado") != std::string::npos));    // el texto sigue alineado con la barra
    // La barra fija tiene su propio ancho: en 15 columnas el bloque
    // (fila,col) cabe (no depende del mensaje).
    CHECK(out.find("(1,1)") != std::string::npos);
}

// Los 4 estados producen su etiqueta, mapeando State -> text.
TEST(rchrome_state_label_all_states) {
    struct Case { 
        State s;
        const char* label;
    };

    Case cases[] = {
        {State::Navegacion, "NAVEGACION"},
        {State::Interaccion, "INTERACCION"},
        {State::Seleccion, "SELECCION"},
        {State::Prefix, "COMANDO"},
    };

    for (const auto& c : cases) {
        std::string out = barFrame("/a.txt", false, "", c.s, 200);
        CHECK(out.find(" - " + std::string(c.label)) != std::string::npos);

        std::string expected = " - " + std::string(c.label);
        CHECK(out.find(expected) != std::string::npos);
    }
}

// La etiqueta de estado no se pierde ni se convierte en otra cosa
// cuando hay [*] ambos coexisten.
TEST(rchrome_state_label_persists_across_modified) {
    std::string out = barFrame("/a/b.txt", true, "", State::Interaccion, 200);
    CHECK(out.find("[*]") != std::string::npos);
    CHECK(out.find("INTERACCION") != std::string::npos);
}

// El mensaje de estado (MessageBar, sin inverso)
// no pisa la etiqueta de la barra fija: ambas filas coexisten.
TEST(rchrome_state_label_not_overwritten_by_message) {
    std::string out = barFrame("/a/b.txt", false, "mensaje de estado", State::Seleccion, 200);
    CHECK(out.find("SELECCION") != std::string::npos);
    CHECK(out.find("mensaje de estado") != std::string::npos);
}

// Terminal angosta: 
// la etiqueta de estado es de bajo sacrificio y, por encima de la cota minima del bloque Ln/Col, 
// la barra nunca debe desbordar la terminal.
TEST(rchrome_state_label_survives_narrow_terminal) {
    for (int width = 15; width <= 30; ++width) {
        std::string out = barFrame("/a/archivo.txt", false, "", State::Prefix, width);
        int barW = barVisibleCols(out);
        CHECK(barW <= width);
    }
}

TEST(rchrome_state_label_with_long_filename) {
    // Nombre de archivo largo: en ancho generoso el nombre se ve COMPLETO
    // (no hay tope fijo para el nombre); lo que nunca se trunca es el estado.
    const std::string nombre = "un_archivo_absurdamente_largo_para_la_barra_"
                               "de_estado_del_editor_de_texto_en_cpp.txt";
    std::string out = barFrame("/dir/" + nombre, false, "", State::Seleccion, 200);
    CHECK(stripAnsi(out).find(nombre) != std::string::npos);
    CHECK(out.find("SELECCION") != std::string::npos);
}

// Combinacion estado + modified: 
// con cualquiera de los 4 estados la barra muestra [*] y la etiqueta correcta a la vez.
TEST(rchrome_state_and_modified_each_state) {
    struct Case { 
        State s;
        const char* label;
    };
    
    Case cases[] = {
        {State::Navegacion, "NAVEGACION"},
        {State::Interaccion, "INTERACCION"},
        {State::Seleccion, "SELECCION"},
        {State::Prefix, "COMANDO"},
    };
    
    for (const auto& c : cases) {
        std::string out = barFrame("/a/b.txt", true, "", c.s, 200);
        CHECK(out.find("[*]") != std::string::npos);
        CHECK(out.find(" - " + std::string(c.label)) != std::string::npos);
    }
}
