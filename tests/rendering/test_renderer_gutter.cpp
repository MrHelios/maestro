// Gutter de numeros de linea.
// Prefijo de tests: rgutter_
//
// Resumen:
//   Verifica la numeracion visible, el gutter en blanco de las filas fuera
//   del documento, el desplazamiento del cursor tras el gutter y el cambio de
//   ancho al cruzar el umbral de digitos.
//
// Casos que cubre:
//   - documento de 100 lineas desplazado (numeros 50, 51 correctos);
//   - filas "~" con gutter en blanco del mismo ancho;
//   - cursor en columna visual 0 posicionado en la columna de terminal
//     posterior al gutter;
//   - umbral 99999 -> 100000 lineas (campo de 5 -> 6 digitos).
//
// Invariantes:
//   - ancho del gutter = 1 marcador + max(5, digitos) + 2 espacios;
//   - las filas fuera del documento llevan espacios del mismo ancho, sin
//     numero;
//   - columna visual 0 = columna de terminal gutterW + 1;
//   - al cruzar el umbral, TODAS las filas se re-renderizan con el nuevo
//     ancho.

#include "test_framework.h"
#include "helpers/renderer_test_fixtures.h"

using namespace renderertest;

TEST(rgutter_shows_correct_numbers_when_scrolled) {
    // Documento de 100 líneas. El viewport muestra desde la línea 50 (índice 49).
    Document doc; 
    doc.restore(std::vector<std::string>(100, "linea"));
    
    Viewport vp; 
    vp.top = 49;       // Empezar a mostrar en la línea 50 del documento
    vp.height = 3;     // Mostrar 3 líneas
    vp.width = 20;     // Ancho total del viewport (incluye gutter)
    
    Cursor cur; 
    cur.line = 49; 
    cur.col = 0;
    
    TtyRenderer r;
    std::string out = r.buildScreen(doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion), std::nullopt);

    // Para 100 líneas, gutterWidth(100, 20) devuelve 8:
    // marcador en blanco + campo de 5 columnas + 2 espacios de separación.
    // Para la línea 50: " " + "   50" + "  " -> "    50  ".

    std::string row0 = plainRow(out, 0);
    CHECK(row0.substr(0, 8) == "    50  ");

    // Comparamos solo los 5 caracteres de "linea", ignorando el relleno de espacios
    // que el renderer agrega hasta llegar a vp.width (20 columnas).
    CHECK(row0.substr(8, 5) == "linea");

    // La segunda fila visible debe mostrar la línea 51
    std::string row1 = plainRow(out, 1);
    CHECK(row1.substr(0, 8) == "    51  ");
}

TEST(rgutter_tilde_rows_blank) {
    // Filas fuera del documento: gutter en blanco del mismo ancho y "~".
    Document doc; doc.restore({"aaa"});
    Viewport vp; vp.top = 0; vp.height = 3; vp.width = 20;
    Cursor cur; cur.line = 0; cur.col = 0;
    TtyRenderer r;
    std::string out = r.buildScreen(doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion), std::nullopt);
    CHECK(plainRow(out, 1) == std::string(8, ' ') + "~");
    CHECK(plainRow(out, 2) == std::string(8, ' ') + "~");
}

TEST(rgutter_cursor_col_starts_after_gutter) {
    // Con gutter de ancho 8 y cursor en la columna visual 0, el cursor real
    // de terminal se posiciona en la columna 9 (no en la 1).
    Document doc; doc.restore({"hello"});
    Viewport vp; vp.top = 0; vp.height = 1; vp.width = 20;
    Cursor cur; cur.line = 0; cur.col = 0;
    TtyRenderer r;
    
    std::string out = r.buildScreen(doc, cur, vp, "t", false, makeChromeRequest("", State::Navegacion), std::nullopt);
    size_t pos = out.rfind("\x1b[1;");
    CHECK(pos != std::string::npos);
    
    size_t end = out.find('H', pos);
    CHECK(out.substr(pos + 4, end - pos - 4) == "9");
}

TEST(rgutter_width_grows_at_digit_threshold) {
    // Hasta 99999 lineas el gutter se mantiene en el minimo (marcador 1 + campo 5 + gap 2).
    // Al pasar a 100000 lineas el campo crece a 6 digitos (total 9).
    Viewport vp; vp.width = 40;
    Cursor cur; cur.col = 0;
    TtyRenderer r;

    Document doc99999; doc99999.restore(std::vector<std::string>(99999, "x"));
    vp.top = 99996;
    vp.height = 4;
    cur.line = vp.top;
    std::string out99999 = r.buildScreen(doc99999, cur, vp, "t", false, makeChromeRequest("", State::Navegacion),
                                         std::nullopt);
    CHECK(plainRow(out99999, 2).substr(0, 8) == " 99999  ");
    // La fila 3 ya es "~" (fuera del documento): gutter en blanco de 8.
    CHECK(plainRow(out99999, 3) == std::string(8, ' ') + "~");

    Document doc100000; doc100000.restore(std::vector<std::string>(100000, "x"));
    vp.top = 99997;
    cur.line = vp.top;
    std::string out100000 = r.buildScreen(doc100000, cur, vp, "t", false, makeChromeRequest("", State::Navegacion),
                                          std::nullopt);
    // 100000 lineas -> gutter 9: marcador, campo de 6 y gap.
    CHECK(plainRow(out100000, 2).substr(0, 9) == " 100000  ");
    CHECK(plainRow(out100000, 3) == std::string(9, ' ') + "~");
}
