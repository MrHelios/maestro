#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_tempfile.h"

#include "document/Document.h"

// Documento vacio
TEST(doc_new_empty) {
    Document d;

    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineLength(0), 0);
    CHECK_EQ(d.lineAt(0), "");
}

// abrir archivo tempora que existe
TEST(doc_load_empty_file) {
    Document d;
    testfw::TempFile f;

    f.write(""); // una mini prueba que el archivo existe.
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "");
}

TEST(doc_load_one_line) {
    testfw::TempFile f;
    Document d;
    f.write("hola");

    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "hola");
}

TEST(doc_load_multiple_lines) {
    testfw::TempFile f;
    Document d;

    f.write("uno\ndos\ntres");
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d.lineCount(), 3);
    CHECK_EQ(d.lineAt(0), "uno");
    CHECK_EQ(d.lineAt(1), "dos");
    CHECK_EQ(d.lineAt(2), "tres");
}

TEST(doc_load_trailing_newline) {
    testfw::TempFile f;
    Document d;

    f.write("a\nb\n");
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "a");
    CHECK_EQ(d.lineAt(1), "b");
}

TEST(doc_load_no_trailing_newline) {
    testfw::TempFile f;
    Document d;

    f.write("x\ny");
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(1), "y");
}

TEST(doc_load_crlf) {
    testfw::TempFile f;
    Document d;

    f.write("a\r\nb\r\n");
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "a");
    CHECK_EQ(d.lineAt(1), "b");
}

TEST(doc_load_large_file) {
    Document d;
    testfw::TempFile f;
    std::string big;

    big.reserve(1024 * 1024);
    for (int i = 0; i < 100000; ++i)
        big += "linea\n";
    f.write(big);

    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d.lineCount(), 100000);
    CHECK_EQ(d.lineAt(0), "linea");
    CHECK_EQ(d.lineAt(532), "linea");   // valor aleatorio
    CHECK_EQ(d.lineAt(3110), "linea");  // valor aleatorio
    CHECK_EQ(d.lineAt(99999), "linea");
}

TEST(doc_load_long_lines) {
    testfw::TempFile f;
    std::string line(100000, 'x');
    f.write(line + "\nfin");
    Document d;
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineLength(0), 100000);
    CHECK_EQ(d.lineAt(1), "fin");
}

// ---------------------------------------------------------------------------
// Archivo inexistente / errores
// ---------------------------------------------------------------------------

TEST(doc_load_nonexistent) {
    Document d;

    CHECK_EQ(d.loadFromFile("/no/such/file/xyz_editor_never"), LoadResult::NotFound);
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "");
}

// Abrir un directorio no debe crashear
TEST(doc_load_directory_no_crash) {
    Document d;

    d.loadFromFile("/tmp");
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "");
}

// no se puede cargar el contenido origina en el documento
// en memoria.
// eso es lo que verifica este test.
TEST(doc_load_permission_denied_does_not_touch_document) {
    if (::geteuid() == 0) return;

    testfw::TempFile f;
    Document d;

    f.write("contenido original\n");
    std::filesystem::permissions(f.path, std::filesystem::perms::none);

    d.restore(std::vector<std::string>({"texto previo", "no debe borrarse"}));
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::PermissionDenied);
    // El documento queda intacto, listo para seguir editando/guardando.
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "texto previo");
    CHECK_EQ(d.lineAt(1), "no debe borrarse");
}

// ---------------------------------------------------------------------------
// 2. Insertar un caracter
// ---------------------------------------------------------------------------

TEST(doc_insert_into_empty) {
    Document d;

    d.insertChar(0, 0, 'a');
    CHECK_EQ(d.lineAt(0), "a");
}

TEST(doc_insert_at_start) {
    Document d;
    d.restore(std::vector<std::string>({"bc"}));

    d.insertChar(0, 0, 'a');
    CHECK_EQ(d.lineAt(0), "abc");
}

TEST(doc_insert_middle) {
    Document d;
    d.restore(std::vector<std::string>({"ac"}));

    d.insertChar(0, 1, 'b');
    CHECK_EQ(d.lineAt(0), "abc");
}

TEST(doc_insert_at_end) {
    Document d;
    d.restore(std::vector<std::string>({"ab"}));

    d.insertChar(0, 2, 'c');
    CHECK_EQ(d.lineAt(0), "abc");
}

TEST(doc_insert_col_beyond_clamps) {
    Document d;
    d.restore(std::vector<std::string>({"ab"}));

    d.insertChar(0, 100, 'Z');
    CHECK_EQ(d.lineAt(0), "abZ");
}

TEST(doc_insert_col_negative_clamps_to_start) {
    Document d;
    d.restore(std::vector<std::string>({"bc"}));

    d.insertChar(0, -1, 'Z');
    CHECK_EQ(d.lineAt(0), "Zbc");
}

TEST(doc_insert_invalid_line_ignored) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    d.insertChar(50, 0, 'a');
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "abc");
}

TEST(doc_restore_empty_vector) {
    Document d;
    d.restore(std::vector<std::string>{});
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "");
}

TEST(doc_insert_many_characters) {
    Document d;
    const std::string word = "hola";

    for (size_t i = 0; i < word.size(); ++i)
        d.insertChar(0, static_cast<int>(i), word[i]);
    CHECK_EQ(d.lineAt(0), "hola");
}

TEST(doc_insert_thousands) {
    Document d;
    const int n = 5000;

    for (int i = 0; i < n; ++i)
        d.insertChar(0, i, 'x');
    CHECK_EQ(d.lineLength(0), n);
    CHECK_EQ(d.lineAt(0), std::string(n, 'x'));
}

TEST(doc_insert_special_chars) {
    Document d;

    d.insertChar(0, 0, ' ');
    d.insertChar(0, 1, '\t');
    d.insertChar(0, 2, ',');
    d.insertChar(0, 3, '.');
    d.insertChar(0, 4, '!');
    CHECK_EQ(d.lineAt(0), " \t,.!");
}

// ---------------------------------------------------------------------------
// 3. InsertNewline
// ---------------------------------------------------------------------------

TEST(doc_newline_empty) {
    Document d;

    d.splitLine(0, 0);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "");
    CHECK_EQ(d.lineAt(1), "");
}

TEST(doc_newline_start) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    d.splitLine(0, 0);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "");
    CHECK_EQ(d.lineAt(1), "abc");
}

TEST(doc_newline_middle) {
    Document d;
    d.restore(std::vector<std::string>({"abcd"}));

    d.splitLine(0, 2);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "ab");
    CHECK_EQ(d.lineAt(1), "cd");
}

TEST(doc_newline_end) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    d.splitLine(0, 3);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "abc");
    CHECK_EQ(d.lineAt(1), "");
}

TEST(doc_newline_repeated) {
    Document d;

    for (int i = 0; i < 5; ++i)
        d.splitLine(0, 0);
    CHECK_EQ(d.lineCount(), 6);
}

TEST(doc_newline_many_lines) {
    Document d;
    d.restore(std::vector<std::string>({"texto"}));

    for (int i = 0; i < 100; ++i)
        d.splitLine(0, 0);
    CHECK_EQ(d.lineCount(), 101);
    CHECK_EQ(d.lineAt(100), "texto");
}

// indice de linea invalido: no hace nada
TEST(doc_newline_oob_line_ignored) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    d.splitLine(5, 0);
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "abc");
}

// col fuera de rango se recorta al final de la linea: crea nueva linea vacia.
TEST(doc_newline_col_beyond_clamps_to_end) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    d.splitLine(0, 1000);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "abc");
    CHECK_EQ(d.lineAt(1), "");
}

TEST(doc_newline_col_negative_clamps_to_start) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    d.splitLine(0, -1);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "");
    CHECK_EQ(d.lineAt(1), "abc");
}

// ---------------------------------------------------------------------------
// 8. Backspace (deleteCharBefore)
// ---------------------------------------------------------------------------

TEST(doc_backspace_mid_line) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    CHECK(d.deleteCharBefore(0, 2));
    CHECK_EQ(d.lineAt(0), "ac");
}

// col fuera de rango se recorta al final: borra el ultimo caracter.
TEST(doc_backspace_col_beyond_clamps_to_last) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    CHECK(d.deleteCharBefore(0, 500));
    CHECK_EQ(d.lineAt(0), "ab");
}

// col negativa se recorta a 0: en la primera linea no hay nada que borrar.
TEST(doc_backspace_col_negative_clamps_to_start) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    CHECK(!d.deleteCharBefore(0, -1));
    CHECK_EQ(d.lineAt(0), "abc");
}

TEST(doc_backspace_several) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));

    while (d.lineAt(0).size() > 3)
        CHECK(d.deleteCharBefore(0, static_cast<int>(d.lineAt(0).size())));
    CHECK_EQ(d.lineAt(0), "abc");
}

TEST(doc_backspace_erase_whole_line) {
    Document d;
    d.restore(std::vector<std::string>({"zzz"}));

    while (!d.lineAt(0).empty())
        CHECK(d.deleteCharBefore(0, static_cast<int>(d.lineAt(0).size())));
    CHECK_EQ(d.lineAt(0), "");
    CHECK_EQ(d.lineCount(), 1);
}

// Fundir lineas no borra bytes dentro de una linea:
// devuelve 0, pero el efecto (unir ambas lineas) si ocurre.
TEST(doc_backspace_start_joins_previous) {
    Document d;
    d.restore(std::vector<std::string>({"aa", "bb"}));

    CHECK_EQ(d.deleteCharBefore(1, 0), 0);
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "aabb");
}

TEST(doc_backspace_first_line_noop) {
    Document d;
    d.restore(std::vector<std::string>({"ab"}));

    CHECK(!d.deleteCharBefore(0, 0));
    CHECK_EQ(d.lineAt(0), "ab");
}

TEST(doc_backspace_empty_doc_noop) {
    Document d;

    CHECK(!d.deleteCharBefore(0, 0));
    CHECK_EQ(d.lineCount(), 1);
}

// funde: 0 bytes dentro de la linea
TEST(doc_backspace_empty_line_merges) {
    Document d;
    d.restore(std::vector<std::string>({"a", "", "b"}));

    CHECK_EQ(d.deleteCharBefore(1, 0), 0);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "a");
    CHECK_EQ(d.lineAt(1), "b");
}

// ---------------------------------------------------------------------------
// Delete (deleteCharAt)
// ---------------------------------------------------------------------------

TEST(doc_delete_mid_line) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    CHECK(d.deleteCharAt(0, 1));
    CHECK_EQ(d.lineAt(0), "ac");
}

TEST(doc_delete_col_beyond_range_noop) {
    Document d;
    d.restore(std::vector<std::string>({"ab"}));

    CHECK(!d.deleteCharAt(0, 100));
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "ab");
}

TEST(doc_delete_col_negative_clamps_to_start) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    CHECK(d.deleteCharAt(0, -1));
    CHECK_EQ(d.lineAt(0), "bc");
}

// funde: 0 bytes dentro de la linea
TEST(doc_delete_end_joins_next) {
    Document d;
    d.restore(std::vector<std::string>({"ab", "cd"}));

    CHECK_EQ(d.deleteCharAt(0, 2), 0);
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "abcd");
}

TEST(doc_delete_last_line_noop) {
    Document d;
    d.restore(std::vector<std::string>({"ab"}));

    d.splitLine(0, 2);
    CHECK(!d.deleteCharAt(1, 2));
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(1), "");
}

TEST(doc_delete_empty_doc_noop) {
    Document d;

    CHECK(!d.deleteCharAt(0, 0));
    CHECK_EQ(d.lineCount(), 1);
}

TEST(doc_delete_till_whole_line) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    CHECK(d.deleteCharAt(0, 0));
    CHECK(d.deleteCharAt(0, 0));
    CHECK(d.deleteCharAt(0, 0));
    CHECK_EQ(d.lineAt(0), "");
}

// ---------------------------------------------------------------------------
// Guardado (nivel Document)
// ---------------------------------------------------------------------------

// este test crea un document en memoria
// lo guarda usando en un tempfile
// y despues lo carga en otro documento en memoria
TEST(doc_save_roundtrip) {
    testfw::TempFile f;
    Document d, d2;

    d.restore(std::vector<std::string>({"uno", "dos", "tres"}));
    CHECK(d.saveToFile(f.path));

    CHECK_EQ(d2.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d2.lineCount(), 3);
    CHECK_EQ(d2.lineAt(0), "uno");
    CHECK_EQ(d2.lineAt(1), "dos");
    CHECK_EQ(d2.lineAt(2), "tres");
}

// Representacion canonica:
// una linea vacia final serializa el '\n' final y se preserva en round-trip.
// {"a","b",""} -> "a\nb\n" en disco -> load devuelve {"a","b",""}.
// saveToFile y loadFromFile tratan el terminador de forma coordinada para conservarlo.
TEST(doc_save_preserves_trailing_empty_line) {
    testfw::TempFile f;
    Document d, d2;

    d.restore(std::vector<std::string>({"a", "b", ""}));
    CHECK(d.saveToFile(f.path));

    CHECK_EQ(d2.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d2.lineCount(), 3);
    CHECK_EQ(d2.lineAt(1), "b");
    CHECK_EQ(d2.lineAt(2), "");
}

TEST(doc_save_empty) {
    testfw::TempFile f;
    Document d, d2;

    CHECK(d.saveToFile(f.path));

    CHECK_EQ(d2.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d2.lineCount(), 1);
    CHECK_EQ(d2.lineAt(0), "");
}

TEST(doc_save_large) {
    testfw::TempFile f;
    Document d, d2;

    std::vector<std::string> big(50000, "linea grande de prueba");
    d.restore(big);
    CHECK(d.saveToFile(f.path));

    CHECK_EQ(d2.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d2.lineCount(), 50000);
    CHECK_EQ(d2.lineAt(0), "linea grande de prueba");
    CHECK_EQ(d2.lineAt(49999), "linea grande de prueba");
}

TEST(doc_save_to_directory_fails) {
    Document d;
    d.restore(std::vector<std::string>({"x"}));

    CHECK(!d.saveToFile("/tmp"));
}

// ---------------------------------------------------------------------------
// Newline final: abrir+guardar debe respetar el '\n' final
// ---------------------------------------------------------------------------

// Un archivo "bien formado" que termina en '\n' debe conservar ese
// '\n' tras abrirlo y guardarlo (antes se perdia silenciosamente).
TEST(doc_roundtrip_preserves_trailing_newline) {
    testfw::TempFile f;
    Document d;

    f.write("a\nb\n");
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "a");
    CHECK_EQ(d.lineAt(1), "b");
    CHECK(d.saveToFile(f.path));
    std::ifstream fc(f.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "a\nb\n");
}

// Un archivo SIN '\n' final no debe ganarse uno al guardar.
TEST(doc_roundtrip_preserves_no_trailing_newline) {
    testfw::TempFile f;
    Document d;

    f.write("a\nb");
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK(d.saveToFile(f.path));
    std::ifstream fc(f.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "a\nb");
}

TEST(doc_open_save_single_line_without_newline) {
    testfw::TempFile f;
    Document d;

    f.write("hola");
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK(d.saveToFile(f.path));
    std::ifstream fc(f.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "hola");
}

TEST(doc_open_save_single_line_with_newline) {
    testfw::TempFile f;
    Document d;

    f.write("hola\n");
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK(d.saveToFile(f.path));
    std::ifstream fc(f.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "hola\n");
}

// Editar (agregar una frase) no debe quitar el '\n' final original.
TEST(doc_roundtrip_trailing_newline_after_edit) {
    testfw::TempFile f;
    Document d;

    f.write("a\n");
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    d.insertChar(0, d.lineLength(0), 'b');
    CHECK_EQ(d.lineAt(0), "ab");
    CHECK(d.saveToFile(f.path));
    std::ifstream fc(f.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "ab\n");
}

// Enter al final de "a\n" crea ["a",""]:
// la linea vacia serializa el '\n' previo y la nueva linea vacia agrega un '\n'
// El flag queda en false (la linea vacia aporta el terminador).
TEST(doc_enter_at_end_of_newline_file_adds_blank_line) {
    testfw::TempFile f;
    Document d;

    f.write("a\n");
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK(d.endsWithNewline());

    d.splitLine(0, 1); // Enter al final de "a"
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(1), "");
    CHECK(!d.endsWithNewline());
    CHECK(d.saveToFile(f.path));
    std::ifstream fc(f.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "a\n\n");
}

// La linea vacia final (que serializa el '\n') se puede fundir con
// Delete/Backspace, y eso QUITA el '\n' final de verdad.
// El flag se mantiene consistente con el nuevo ultimo byte.
TEST(doc_fuse_trailing_empty_line_removes_newline) {
    testfw::TempFile f;
    Document d;
    d.restore(std::vector<std::string>({"a", ""}));

    CHECK(!d.endsWithNewline());     // la linea vacia final ya aporta el '\n'
    d.deleteCharAt(0, 1);            // fundir "a" con la linea vacia (devuelve 0)
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "a");
    CHECK(!d.endsWithNewline());
    CHECK(d.saveToFile(f.path));
    std::ifstream fc(f.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "a");
}

// insertBlock multilinea con ultima linea vacia:
// el flag no puede quedar en true junto con la linea vacia final
// (doble '\n' al guardar).
// La linea vacia final serializa el '\n', produciendo "ax\n\n".
TEST(doc_insert_block_trailing_empty_keeps_flag_consistent) {
    testfw::TempFile f;
    Document d;
    d.restore(std::vector<std::string>({"a"}));

    d.insertBlock(0, 1, {"x", ""}); // col 1: queda "ax" + linea vacia
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "ax");
    CHECK_EQ(d.lineAt(1), "");
    CHECK(!d.endsWithNewline());
    CHECK(d.saveToFile(f.path));
    std::ifstream fc(f.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "ax\n\n");
}

// ---------------------------------------------------------------------------
// deleteRange: guarda de invariante de orden en una sola linea
// ---------------------------------------------------------------------------

// Incluso si se llama con (sc > ec) en una sola linea
// (rango no normalizado), deleteRange debe rechazarlo y NO borrar nada.
// Antes el (ec - sc) negativo se convertia a size_t gigante y erase()
// borraba desde sc hasta el final de la linea, silenciosamente.
TEST(doc_delete_range_requires_ordered_columns) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));

    CHECK(!d.deleteRange(0, 4, 0, 1)); // sc > ec -> rechazado
    CHECK_EQ(d.lineAt(0), "abcdef");   // nada se borro
    CHECK_EQ(d.lineCount(), 1);
}

// La misma operacion con el rango bien ordenado (sc <= ec) si borra.
TEST(doc_delete_range_ordered_same_line_still_works) {

    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));

    CHECK(d.deleteRange(0, 1, 0, 4));
    CHECK_EQ(d.lineAt(0), "aef");
}

// Contrato de coordenadas del callback:
// a/b deben referirse al documento DESPUÉS de la mutación. En deleteRange multilínea,
// `el` pertenece a las coordenadas viejas y puede quedar fuera de rango en el documento nuevo.
TEST(doc_delete_range_multiline_touched_coords_are_new) {
    Document d;
    d.restore(std::vector<std::string>({"l0", "l1", "l2", "l3", "l4", "l5", "l6", "l7", "l8", "l9"}));

    int touchedA = -1;
    int touchedB = -1;
    d.setTouchedCallback([&](int a, int b) {
        touchedA = a;
        touchedB = b;
    });

    CHECK(d.deleteRange(2, 0, 6, 0));
    CHECK_EQ(d.lineCount(), 6);
    CHECK_EQ(touchedA, 2);
    CHECK_EQ(touchedB, 2);
    CHECK(touchedA >= 0);
    CHECK(touchedA <= touchedB);
    CHECK(touchedB < d.lineCount());
}

// Orden Document:
// la versión ya está incrementada cuando corre el callback,
// para que los caches puedan registrar markDirty(a, b, document.version()).
TEST(doc_touched_callback_sees_final_version) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    uint64_t seenVersion = 0;
    d.setTouchedCallback([&](int, int) { seenVersion = d.version(); });

    const uint64_t before = d.version();
    d.insertChar(0, 0, 'x');
    CHECK_EQ(seenVersion, d.version());
    CHECK(seenVersion > before);

    d.splitLine(0, 2);
    CHECK_EQ(seenVersion, d.version());

    d.mergeLine(0);
    CHECK_EQ(seenVersion, d.version());
}

// ---------------------------------------------------------------------------
// insertBlock: insertar un bloque de lineas en (line, col)
// ---------------------------------------------------------------------------

// Bloque de una linea al comienzo de la linea.
TEST(doc_insert_block_single_line_at_start) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));
    Position p = d.insertBlock(0, 0, {"xyz"});

    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "xyzabc");
    CHECK_EQ(p.line, 0);
    CHECK_EQ(p.col, 3);
}

// Bloque de una linea en el medio de la linea.
TEST(doc_insert_block_single_line_in_middle) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));
    Position p = d.insertBlock(0, 3, {"xyz"});

    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "abcxyzdef");
    CHECK_EQ(p.line, 0);
    CHECK_EQ(p.col, 6);
}

// Bloque de una linea al final de la linea.
TEST(doc_insert_block_single_line_at_end) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));
    Position p = d.insertBlock(0, 3, {"xyz"});

    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "abcxyz");
    CHECK_EQ(p.line, 0);
    CHECK_EQ(p.col, 6);
}

// Bloque de una linea sobre una linea vacia: queda como unica linea.
TEST(doc_insert_block_single_line_onto_empty_line) {
    Document d;
    d.restore(std::vector<std::string>({""}));
    Position p = d.insertBlock(0, 0, {"xyz"});

    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "xyz");
    CHECK_EQ(p.line, 0);
    CHECK_EQ(p.col, 3);
}

// Bloque vacio: no cambia nada y devuelve (line,col) sin modificar.
TEST(doc_insert_block_empty_block_is_noop) {
    Document d;
    d.restore(std::vector<std::string>({"abc", "def"}));
    Position p = d.insertBlock(1, 1, {});

    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "abc");
    CHECK_EQ(d.lineAt(1), "def");
    CHECK_EQ(p.line, 1);
    CHECK_EQ(p.col, 1);
}

// (line,col) fuera de rango:
// no cambia nada y devuelve la posicion.
TEST(doc_insert_block_invalid_position_is_noop) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));
    Position p = d.insertBlock(5, 0, {"xyz"});   // linea inexistente

    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "abc");
    CHECK_EQ(p.line, 5);
    CHECK_EQ(p.col, 0);
}

// Bloque de dos lineas al comienzo de la linea.
TEST(doc_insert_block_two_lines_at_start) {
    Document d;
    d.restore(std::vector<std::string>({"ghi"}));
    Position p = d.insertBlock(0, 0, {"abc", "def"});

    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "abc");
    CHECK_EQ(d.lineAt(1), "defghi");
    CHECK_EQ(p.line, 1);
    CHECK_EQ(p.col, 3);
}

// Bloque de dos lineas en el medio de la linea: la linea se parte en col;
// la cola derecha se une a la ultima linea del bloque.
TEST(doc_insert_block_two_lines_in_middle) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));
    Position p = d.insertBlock(0, 3, {"abc", "def"});

    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "abcabc");
    CHECK_EQ(d.lineAt(1), "defdef");
    CHECK_EQ(p.line, 1);
    CHECK_EQ(p.col, 3);
}

// Bloque de dos lineas al final de la linea.
TEST(doc_insert_block_two_lines_at_end) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));
    Position p = d.insertBlock(0, 3, {"abc", "def"});

    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "abcabc");
    CHECK_EQ(d.lineAt(1), "def");
    CHECK_EQ(p.line, 1);
    CHECK_EQ(p.col, 3);
}

// Caso CENTRAL:
// partir una linea en el cursor con un bloque de varias lineas.
// "abcdef" con | = abc|def + bloque {X,Y,Z} debe dar:
//   abcX
//   Y
//   Zdef
// La parte izquierda queda al inicio, las intermedias son lineas
// completas y la cola derecha se une a la ultima linea del bloque.
// El Position retornado apunta EXACTAMENTE despues de "Z".
TEST(doc_insert_block_splits_line_at_cursor) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));
    Position p = d.insertBlock(0, 3, {"X", "Y", "Z"});

    CHECK_EQ(d.lineCount(), 3);
    CHECK_EQ(d.lineAt(0), "abcX");   // izquierda + 1ra del bloque
    CHECK_EQ(d.lineAt(1), "Y");      // linea intermedia completa
    CHECK_EQ(d.lineAt(2), "Zdef");   // ultima del bloque + cola derecha
    CHECK_EQ(p.line, 2);             // ultima linea insertada del bloque
    CHECK_EQ(p.col, 1);              // inmediatamente despues de "Z"
}

// Bloque de cuatro lineas insertado en la linea 1 del documento.
TEST(doc_insert_block_many_lines) {
    Document d;
    d.restore(std::vector<std::string>({"cabecera", "fin"}));
    Position p = d.insertBlock(1, 0, {"uno", "dos", "tres", "cuatro"});

    CHECK_EQ(d.lineCount(), 5);
    CHECK_EQ(d.lineAt(0), "cabecera");
    CHECK_EQ(d.lineAt(1), "uno");
    CHECK_EQ(d.lineAt(2), "dos");
    CHECK_EQ(d.lineAt(3), "tres");
    CHECK_EQ(d.lineAt(4), "cuatrofin");
    CHECK_EQ(p.line, 4);              // ultima linea insertada del bloque
    CHECK_EQ(p.col, 6);               // largo de "cuatro"
}

// Bloque de cuatro lineas en el medio de una linea existente:
// la parte izquierda queda al inicio, la derecha se funde con la ultima linea.
TEST(doc_insert_block_many_lines_in_middle_preserves_edges) {
    Document d;
    d.restore(std::vector<std::string>({"XabY"}));
    Position p = d.insertBlock(0, 1, {"uno", "dos", "tres", "cuatro"});

    CHECK_EQ(d.lineCount(), 4);
    CHECK_EQ(d.lineAt(0), "Xuno");
    CHECK_EQ(d.lineAt(1), "dos");
    CHECK_EQ(d.lineAt(2), "tres");
    CHECK_EQ(d.lineAt(3), "cuatroabY");
    CHECK_EQ(p.line, 3);
    CHECK_EQ(p.col, 6);
}

// ---------------------------------------------------------------------------
// extractRange: extraer texto como bloque de lineas (solo lectura)
// ---------------------------------------------------------------------------

TEST(doc_extract_range_first_char) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));
    auto out = d.extractRange(0, 0, 0, 1);

    CHECK_EQ(out.size(), size_t{1});
    CHECK_EQ(out[0], "a");
}

TEST(doc_extract_range_last_char) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));
    auto out = d.extractRange(0, 5, 0, 6);

    CHECK_EQ(out.size(), size_t{1});
    CHECK_EQ(out[0], "f");
}

TEST(doc_extract_range_middle) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));
    auto out = d.extractRange(0, 1, 0, 4);

    CHECK_EQ(out.size(), size_t{1});
    CHECK_EQ(out[0], "bcd");
}

TEST(doc_extract_range_whole_line) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));
    auto out = d.extractRange(0, 0, 0, 6);

    CHECK_EQ(out.size(), size_t{1});
    CHECK_EQ(out[0], "abcdef");
}

// Rango vacio (sc == ec en una sola linea): vector vacio.
TEST(doc_extract_range_empty_range_rejected) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));
    auto out = d.extractRange(0, 2, 0, 2);

    CHECK(out.empty());
}

// Rango invertido en una sola linea (sc > ec): vector vacio.
TEST(doc_extract_range_reverse_single_line_rejected) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef"}));
    auto out = d.extractRange(0, 4, 0, 1);

    CHECK(out.empty());
}

// Rango invertido entre lineas (el < sl): vector vacio.
TEST(doc_extract_range_reverse_multiline_rejected) {
    Document d;
    d.restore(std::vector<std::string>({"abc", "def", "ghi"}));
    auto out = d.extractRange(2, 0, 0, 0);

    CHECK(out.empty());
}

// Columna fuera de linea: vector vacio.
TEST(doc_extract_range_out_of_bounds_rejected) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    auto out = d.extractRange(0, 0, 0, 9);
    CHECK(out.empty());

    auto out2 = d.extractRange(5, 0, 5, 1); // linea inexistente
    CHECK(out2.empty());
}

// Multilinea: desde mitad de la primera hasta mitad de la segunda.
// Cola de sl desde sc + cabeza de el hasta ec.
TEST(doc_extract_range_half_to_half) {
    Document d;
    d.restore(std::vector<std::string>({"abc", "def", "ghi"}));
    auto out = d.extractRange(0, 1, 1, 2);

    CHECK_EQ(out.size(), size_t{2});
    CHECK_EQ(out[0], "bc");
    CHECK_EQ(out[1], "de");
}

// Multilinea: desde el comienzo del doc hasta el final del doc.
TEST(doc_extract_range_start_to_end) {
    Document d;
    d.restore(std::vector<std::string>({"abc", "def", "ghi"}));
    auto out = d.extractRange(0, 0, 2, 3);

    CHECK_EQ(out.size(), size_t{3});
    CHECK_EQ(out[0], "abc");
    CHECK_EQ(out[1], "def");
    CHECK_EQ(out[2], "ghi");
}

// Multilinea: lineas completas del medio (col 0 a col len).
TEST(doc_extract_range_whole_lines) {
    Document d;
    d.restore(std::vector<std::string>({"abc", "def", "ghi"}));
    auto out = d.extractRange(1, 0, 2, 3);

    CHECK_EQ(out.size(), size_t{2});
    CHECK_EQ(out[0], "def");
    CHECK_EQ(out[1], "ghi");
}

// Multilinea: desde el inicio de la primera hasta el fin de la ultima.
TEST(doc_extract_range_first_to_last_line) {
    Document d;
    d.restore(std::vector<std::string>({"abc", "def", "ghi"}));
    auto out = d.extractRange(0, 0, 1, 3);

    CHECK_EQ(out.size(), size_t{2});
    CHECK_EQ(out[0], "abc");
    CHECK_EQ(out[1], "def");
}

// "é" (2 bytes UTF-8): el rango respeta el byte de inicio/fin.
TEST(doc_extract_range_utf8_single_char) {
    Document d;
    d.restore(std::vector<std::string>({std::string("\xC3\xA9")}));
    auto out = d.extractRange(0, 0, 0, 2);

    CHECK_EQ(out.size(), size_t{1});
    CHECK_EQ(out[0], std::string("\xC3\xA9"));
}

// "—" (3 bytes UTF-8).
TEST(doc_extract_range_utf8_em_dash) {
    Document d;
    d.restore(std::vector<std::string>({std::string("\xE2\x80\x94")}));
    auto out = d.extractRange(0, 0, 0, 3);

    CHECK_EQ(out.size(), size_t{1});
    CHECK_EQ(out[0], std::string("\xE2\x80\x94"));
}

// "😀" (4 bytes UTF-8).
TEST(doc_extract_range_utf8_emoji) {
    Document d;
    d.restore(std::vector<std::string>({std::string("\xF0\x9F\x98\x80")}));
    auto out = d.extractRange(0, 0, 0, 4);

    CHECK_EQ(out.size(), size_t{1});
    CHECK_EQ(out[0], std::string("\xF0\x9F\x98\x80"));
}

// Mezcla "é—😀" (2+3+4 bytes) y extraer subconjuntos por byte.
TEST(doc_extract_range_utf8_mixed) {
    Document d;
    d.restore(std::vector<std::string>({std::string("\xC3\xA9\xE2\x80\x94\xF0\x9F\x98\x80")}));

    auto e = d.extractRange(0, 0, 0, 2);       // "é"
    CHECK_EQ(e.size(), size_t{1});
    CHECK_EQ(e[0], std::string("\xC3\xA9"));

    auto em = d.extractRange(0, 2, 0, 5);      // "—"
    CHECK_EQ(em.size(), size_t{1});
    CHECK_EQ(em[0], std::string("\xE2\x80\x94"));

    auto emoji = d.extractRange(0, 5, 0, 9);   // "😀"
    CHECK_EQ(emoji.size(), size_t{1});
    CHECK_EQ(emoji[0], std::string("\xF0\x9F\x98\x80"));

    auto two = d.extractRange(0, 0, 0, 5);     // "é—"
    CHECK_EQ(two.size(), size_t{1});
    CHECK_EQ(two[0], std::string("\xC3\xA9\xE2\x80\x94"));
}

// Lo mas importante: extractRange es SOLO lectura. Snapshot antes y
// despues debe ser identico, para single-line, multilinea y UTF-8.
TEST(doc_extract_range_does_not_modify_document) {
    Document d;
    d.restore(std::vector<std::string>({"abcdef", "ghijkl"}));
    const auto before = d.snapshot();
    auto out = d.extractRange(0, 1, 1, 4);
    CHECK_EQ(out.size(), size_t{2});
    CHECK_EQ(out[0], "bcdef");
    CHECK_EQ(out[1], "ghij");      // cabeza de el hasta ec (exclusivo)
    CHECK(d.snapshot() == before); // el documento no cambio

    Document du;
    du.restore(std::vector<std::string>({std::string("a\xC3\xA9\xF0\x9F\x98\x80")}));
    const auto beforeU = du.snapshot();
    auto outU = du.extractRange(0, 1, 0, 3);
    CHECK_EQ(outU.size(), size_t{1});
    CHECK_EQ(outU[0], std::string("\xC3\xA9"));
    CHECK(du.snapshot() == beforeU); // ni con UTF-8
}

// ---------------------------------------------------------------------------
// extractRange() + insertBlock(): round-trip de integracion
// ---------------------------------------------------------------------------

// Extraer "mundo" de "hola mundo" y reinsertarlo al comienzo de una
// copia: el bloque aparece identico y el cursor apunta tras el.
TEST(doc_roundtrip_ascii) {
    Document src;
    src.restore(std::vector<std::string>({"hola mundo"}));
    auto block = src.extractRange(0, 5, 0, 10);
    CHECK(block == (std::vector<std::string>{"mundo"}));

    Document dst;
    dst.restore(std::vector<std::string>({"hola mundo"}));
    Position p = dst.insertBlock(0, 0, block);
    CHECK_EQ(dst.lineCount(), 1);
    CHECK_EQ(dst.lineAt(0), "mundohola mundo");
    CHECK_EQ(p.line, 0);
    CHECK_EQ(p.col, 5); // final de "mundo"
}

// Extraer "é — 😀" (bytes UTF-8 de 2/3/4 bytes) de un string mixto y
// reinsertarlo sobre una linea vacia: los bytes llegan intactos.
// "café é — 😀" = cafe(4B) + "é"(2B) + " "(1B) + "é"(2B) + " "(1B)
// + "—"(3B) + " "(1B) + "😀"(4B) => el bloque mixto empieza en la
// col 7 (4 + 2 + 1) y ocupa 11 bytes.
TEST(doc_roundtrip_utf8) {
    const std::string mixto = std::string("\xC3\xA9") + " " + "\xE2\x80\x94" + " " + "\xF0\x9F\x98\x80";
    const std::string full = std::string("cafe\xC3\xA9") + " " + mixto;
    Document src;
    src.restore(std::vector<std::string>({full}));

    auto block = src.extractRange(0, 7, 0, static_cast<int>(full.size()));
    CHECK(block.size() == size_t{1});
    CHECK_EQ(block[0], mixto);

    Document dst;
    Position p = dst.insertBlock(0, 0, block);
    CHECK_EQ(dst.lineCount(), 1);
    CHECK_EQ(dst.lineAt(0), mixto);   // byte a byte identico
    CHECK_EQ(p.line, 0);
    CHECK_EQ(p.col, static_cast<int>(mixto.size()));
}

// Extraer un bloque multilinea (con linea intermedia completa) y
// reinsertarlo en una linea vacia: las tres lineas salen exactas y el
// cursor queda al final de la ultima insertada.
TEST(doc_roundtrip_multiline) {
    Document src;
    src.restore(std::vector<std::string>({"aaa", "bbb", "ccc", "ddd"}));
    auto block = src.extractRange(1, 0, 3, 3);
    CHECK(block == (std::vector<std::string>{"bbb", "ccc", "ddd"}));

    Document dst;
    Position p = dst.insertBlock(0, 0, block);
    CHECK_EQ(dst.lineCount(), 3);
    CHECK_EQ(dst.lineAt(0), "bbb");
    CHECK_EQ(dst.lineAt(1), "ccc");
    CHECK_EQ(dst.lineAt(2), "ddd");
    CHECK_EQ(p.line, 2);              // ultima linea insertada
    CHECK_EQ(p.col, 3);               // final de "ddd"
}

// Extraer un bloque multilinea y reinsertarlo dentro de un documento
// existente: cada linea del bloque aparece verbatim (la ultima con la
// cola derecha del documento, segun contrato de insertBlock).
// {"aaaa","bbbb","cccc"} desde (0,1) hasta (2,3):
//   cola de line0 desde 1 = "aaa"; linea 1 completa = "bbbb";
//   cabeza de line2 hasta 3 = "ccc".
TEST(doc_roundtrip_multiline_into_document) {
    Document src;
    src.restore(std::vector<std::string>({"aaaa", "bbbb", "cccc"}));
    auto block = src.extractRange(0, 1, 2, 3);
    CHECK(block == (std::vector<std::string>{"aaa", "bbbb", "ccc"}));

    Document dst;
    dst.restore(std::vector<std::string>({"XabY"}));
    Position p = dst.insertBlock(0, 1, block);
    CHECK_EQ(dst.lineCount(), 3);
    CHECK_EQ(dst.lineAt(0), "Xaaa");
    CHECK_EQ(dst.lineAt(1), "bbbb");
    CHECK_EQ(dst.lineAt(2), "cccabY");
    CHECK_EQ(p.line, 2);
    CHECK_EQ(p.col, 3);
}

// ---------------------------------------------------------------------------
// Invariantes / contenido correcto
// ---------------------------------------------------------------------------

TEST(doc_invariants_after_ops) {
    Document d;
    d.restore(std::vector<std::string>({"ab", "def"}));

    d.insertChar(0, 1, 'X');     // line0: "aXb"
    d.splitLine(0, 2);           // line0 "aX", line1 "b", line2 "def"
    d.deleteCharAt(1, 0);        // line1 "b" -> ""
    d.insertChar(1, 0, 'Z');     // line1 "Z"

    CHECK_EQ(d.lineCount(), 3);
    CHECK_EQ(d.lineAt(0), "aX");
    CHECK_EQ(d.lineAt(1), "Z");
    CHECK_EQ(d.lineAt(2), "def");
    CHECK_EQ(d.lineLength(0), 2);
    CHECK_EQ(d.lineLength(1), 1);
    CHECK_EQ(d.lineLength(2), 3);

    // No se pierde ni se duplica texto.
    std::string total;
    for (int i = 0; i < d.lineCount(); ++i)
        total += d.lineAt(i);
    CHECK_EQ(total, "aXZdef");
}

TEST(doc_no_unexpected_chars) {
    Document d;
    d.restore(std::vector<std::string>({"abc"}));

    d.insertChar(0, 1, 'X');
    CHECK(d.deleteCharBefore(0, 3));
    CHECK_EQ(d.lineAt(0), "aXc");
}

// ---------------------------------------------------------------------------
// Archivo grande (1 MB y 10 MB)
// ---------------------------------------------------------------------------

TEST(doc_large_1MB_operations) {
    const int target = 1 << 20;

    Document d;
    d.restore(std::vector<std::string>({std::string(target, 'z')}));
    CHECK(d.deleteCharAt(0, target / 2));
    CHECK_EQ(d.lineLength(0), target - 1);

    d.insertChar(0, 0, 'A');
    CHECK_EQ(d.lineLength(0), target);
    CHECK_EQ(d.lineAt(0)[0], 'A');

    testfw::TempFile f;
    CHECK(d.saveToFile(f.path));
    Document d2;
    CHECK_EQ(d2.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d2.lineCount(), 1);
    CHECK_EQ(d2.lineLength(0), target);
}

TEST(doc_large_10mb_roundtrip) {
    const int target = 10 * (1 << 20);
    testfw::TempFile f;
    {
        std::ofstream out(f.path, std::ios::binary | std::ios::trunc);
        CHECK(out.good());
        const std::string filler(65536, 'y');
        int written = 0;
        while (written < target) {
            out << filler;
            written += static_cast<int>(filler.size());
        }
        CHECK(out.good());
    }
    Document d;
    CHECK_EQ(d.loadFromFile(f.path), LoadResult::Success);
    CHECK_EQ(d.lineCount(), 1);
    CHECK(d.lineLength(0) >= target - 65536);
    d.insertChar(0, 0, 'Q');
    CHECK(d.saveToFile(f.path));
}

TEST(doc_large_newline_split) {
    Document d;
    d.restore(std::vector<std::string>({std::string(2000000, 'm')}));
    d.splitLine(0, 1000000);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineLength(0), 1000000);
    CHECK_EQ(d.lineLength(1), 1000000);
}

// ---------------------------------------------------------------------------
// Operaciones repetidas
// ---------------------------------------------------------------------------

TEST(doc_repeated_insert_delete) {
    Document d;

    for (int i = 0; i < 20000; ++i)
        d.insertChar(0, 0, 'a');
    for (int i = 0; i < 20000; ++i)
        d.deleteCharAt(0, 0);
    CHECK_EQ(d.lineAt(0), "");
    CHECK_EQ(d.lineCount(), 1);
}

TEST(doc_repeated_newline_merge) {
    Document d;

    for (int i = 0; i < 1000; ++i)
        d.splitLine(0, 0);
    for (int i = 0; i < 1000; ++i)
        d.deleteCharBefore(1, 0);
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "");
}

TEST(doc_repeated_edit_consistency) {
    Document d;

    for (int i = 0; i < 1000; ++i)
        d.insertChar(0, static_cast<int>(d.lineAt(0).size()), 'a');
    const int n = d.lineLength(0);
    for (int i = 0; i < 500; ++i)
        d.deleteCharBefore(0, static_cast<int>(d.lineAt(0).size()));
    CHECK_EQ(d.lineLength(0), n - 500);
    CHECK_EQ(d.lineAt(0).size(), std::size_t(n - 500));
}

// ---------------------------------------------------------------------------
// Stress: fuzzer deterministico sobre Document
// ---------------------------------------------------------------------------

// Elige operaciones (y lineas/columnas, algunas fuera de rango) al azar y
// comprueba los invariantes tras cada paso: nunca 0 lineas, lineLength
// consistente y flag endsWithNewline normalizado.
TEST(doc_stress_random_operations) {
    Document d;
    std::mt19937 rng(0xC0FFEE);

    const auto rnd = [&](int lo, int hi) {
        std::uniform_int_distribution<int> dist(lo, hi);
        return dist(rng);
    };
    auto randomString = [&](int maxLen) {
        int len = rnd(0, maxLen);
        std::string s;
        s.reserve(len);
        for (int i = 0; i < len; ++i) s.push_back(static_cast<char>('a' + rnd(0, 25)));
        return s;
    };

    const int maxLines = 400;
    const int totalOps = 100000;

    for (int step = 0; step < totalOps; ++step) {
        const int line = rnd(0, d.lineCount() + 5);
        int col;
        if (line < d.lineCount())
            col = rnd(0, d.lineLength(line) + 5);
        else
            col = rnd(0, 5);

        switch (rnd(0, 7)) {
            case 0:
                d.insertChar(line, col, static_cast<char>('a' + rnd(0, 25)));
                break;
            case 1:
                if (d.lineCount() < maxLines)
                    d.splitLine(line, col);
                break;
            case 2:
                d.deleteCharAt(line, col);
                break;
            case 3:
                d.deleteCharBefore(line, col);
                break;
            case 4: {
                int n = rnd(0, 4);
                std::vector<std::string> blk;
                blk.reserve(n);
                for (int i = 0; i < n; ++i) blk.push_back(randomString(6));
                if (d.lineCount() + (int)blk.size() <= maxLines + 5)
                    d.insertBlock(line, col, blk);
                break;
            }
            case 5: {
                int sl = rnd(0, d.lineCount() + 2);
                int el = rnd(0, d.lineCount() + 2);
                if (sl < d.lineCount() && el < d.lineCount() && sl > el && rnd(0, 1) == 0) std::swap(sl, el);
                int sc = (sl < d.lineCount()) ? rnd(0, d.lineLength(sl) + 3) : rnd(0, 5);
                int ec = (el < d.lineCount()) ? rnd(0, d.lineLength(el) + 3) : rnd(0, 5);
                if (sl == el && sc > ec && rnd(0, 1) == 0) std::swap(sc, ec);
                d.deleteRange(sl, sc, el, ec);
                break;
            }
            case 6: {
                int sl = rnd(0, d.lineCount() + 2);
                int el = rnd(0, d.lineCount() + 2);
                if (sl < d.lineCount() && el < d.lineCount() && sl > el && rnd(0, 1) == 0) std::swap(sl, el);
                int sc = (sl < d.lineCount()) ? rnd(0, d.lineLength(sl) + 3) : rnd(0, 5);
                int ec = (el < d.lineCount()) ? rnd(0, d.lineLength(el) + 3) : rnd(0, 5);
                if (sl == el && sc > ec && rnd(0, 1) == 0) std::swap(sc, ec);
                auto before = d.snapshot();
                auto out = d.extractRange(sl, sc, el, ec);
                (void)out;
                CHECK(d.snapshot() == before);
                break;
            }
            default: {
                int l = rnd(-2, d.lineCount() + 2);
                bool indent = rnd(0, 1);
                int len = rnd(-1, 8);
                d.indentLine(l, indent, len);
                break;
            }
        }

        CHECK(d.lineCount() >= 1);
        for (int i = 0; i < d.lineCount(); ++i)
            CHECK_EQ(d.lineLength(i), static_cast<int>(d.lineAt(i).size()));
        if (d.lineCount() > 1 && d.lineAt(d.lineCount() - 1).empty())
            CHECK(!d.endsWithNewline());
    }
}

// ---------------------------------------------------------------------------
// Terminadores de linea (CRLF) se conservan al abrir+guardar
// ---------------------------------------------------------------------------

// Un archivo Windows se detecta como CRLF, carga bien (sin '\r' en las
// lineas) y al guardar vuelve a escribirse con CRLF: no se traduce a LF.
TEST(doc_crlf_round_trip_preserved) {
    testfw::TempFile src;
    src.write("a\r\nb\r\n");
    testfw::TempFile dst;

    Document d;
    CHECK_EQ(d.loadFromFile(src.path), LoadResult::Success);
    CHECK_EQ(d.lineEnding(), Document::LineEnding::CRLF);
    CHECK_EQ(d.lineAt(0), "a"); // el '\r' se quito de la linea interna
    CHECK_EQ(d.lineAt(1), "b");
    CHECK(d.endsWithNewline());

    CHECK(d.saveToFile(dst.path));
    std::ifstream fc(dst.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "a\r\nb\r\n");
}

TEST(doc_crlf_no_trailing_newline_preserved) {
    testfw::TempFile src;
    src.write("x\r\ny");
    testfw::TempFile dst;

    Document d;
    CHECK_EQ(d.loadFromFile(src.path), LoadResult::Success);
    CHECK_EQ(d.lineEnding(), Document::LineEnding::CRLF);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "x");
    CHECK_EQ(d.lineAt(1), "y");
    CHECK(!d.endsWithNewline());
    CHECK(d.saveToFile(dst.path));
    std::ifstream fc(dst.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "x\r\ny");
}

TEST(doc_crlf_single_line_with_trailing_newline_preserved) {
    testfw::TempFile src;
    src.write("x\r\n");
    testfw::TempFile dst;

    Document d;
    CHECK_EQ(d.loadFromFile(src.path), LoadResult::Success);
    CHECK_EQ(d.lineEnding(), Document::LineEnding::CRLF);
    CHECK_EQ(d.lineCount(), 1);
    CHECK_EQ(d.lineAt(0), "x");
    CHECK(d.endsWithNewline());
    CHECK(d.saveToFile(dst.path));
    std::ifstream fc(dst.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "x\r\n");
}

// Un archivo Unix queda en LF; no se afecta por la logica de CRLF.
TEST(doc_lf_stays_lf) {
    testfw::TempFile src;
    src.write("a\nb");
    testfw::TempFile dst;

    Document d;
    CHECK_EQ(d.loadFromFile(src.path), LoadResult::Success);
    CHECK_EQ(d.lineEnding(), Document::LineEnding::LF);
    CHECK(!d.endsWithNewline()); // 'x\ny' no termina en salto
    CHECK(d.saveToFile(dst.path));
    std::ifstream fc(dst.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "a\nb");
}

TEST(doc_empty_file_is_lf) {
    testfw::TempFile src;
    src.write(""); // crear el archivo, aunque este vacio
    testfw::TempFile dst;

    Document d;
    CHECK_EQ(d.loadFromFile(src.path), LoadResult::Success);
    CHECK_EQ(d.lineEnding(), Document::LineEnding::LF);
    CHECK(d.saveToFile(dst.path));
    std::ifstream fc(dst.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "");
}

TEST(doc_new_document_defaults_lf) {
    Document d;

    CHECK_EQ(d.lineEnding(), Document::LineEnding::LF);
    d.setLineEnding(Document::LineEnding::CRLF);
    CHECK_EQ(d.lineEnding(), Document::LineEnding::CRLF);
}

// Editar un archivo CRLF (agregar texto) y guardar: sigue CRLF.
TEST(doc_crlf_edit_then_save_preserves) {
    testfw::TempFile src;
    src.write("a\r\nb\r\n");
    testfw::TempFile dst;

    Document d;
    CHECK_EQ(d.loadFromFile(src.path), LoadResult::Success);
    d.insertChar(0, 1, 'Z'); // "aZ"
    CHECK(d.saveToFile(dst.path));
    std::ifstream fc(dst.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "aZ\r\nb\r\n");
}

TEST(doc_mixed_line_endings_converts_all_to_crlf) {
    testfw::TempFile src;
    src.write("a\nb\r\nc");
    testfw::TempFile dst;

    Document d;
    CHECK_EQ(d.loadFromFile(src.path), LoadResult::Success);
    CHECK_EQ(d.lineEnding(), Document::LineEnding::CRLF);
    CHECK_EQ(d.lineCount(), 3);
    CHECK_EQ(d.lineAt(0), "a");
    CHECK_EQ(d.lineAt(1), "b");
    CHECK_EQ(d.lineAt(2), "c");
    CHECK(!d.endsWithNewline());
    CHECK(d.saveToFile(dst.path));
    std::ifstream fc(dst.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "a\r\nb\r\nc");
}

TEST(doc_trailing_legacy_cr_is_lost_on_save) {
    testfw::TempFile src;
    src.write("abc\ndef\r");
    testfw::TempFile dst;

    Document d;
    CHECK_EQ(d.loadFromFile(src.path), LoadResult::Success);
    CHECK_EQ(d.lineEnding(), Document::LineEnding::LF);
    CHECK_EQ(d.lineCount(), 2);
    CHECK_EQ(d.lineAt(0), "abc");
    CHECK_EQ(d.lineAt(1), "def");
    CHECK(!d.endsWithNewline());
    CHECK(d.saveToFile(dst.path));
    std::ifstream fc(dst.path, std::ios::binary);
    const std::string content = std::string(std::istreambuf_iterator<char>(fc), std::istreambuf_iterator<char>());
    CHECK_EQ(content, "abc\ndef");
}

TEST(doc_indent_line_adds_spaces_at_start) {
    Document d;
    d.restore(std::vector<std::string>({"if (x) {", "    foo();", "}", ""}));
    CHECK(d.indentLine(0, true, 4));
    CHECK_EQ(d.lineAt(0), "    if (x) {");
    CHECK_EQ(d.lineCount(), 4);   // no creo lineas
    CHECK(d.indentLine(2, true, 4));
    CHECK_EQ(d.lineAt(2), "    }");
}

TEST(doc_indent_line_empty_line) {
    Document d;
    d.restore(std::vector<std::string>({"", "x", ""}));
    CHECK(d.indentLine(0, true, 4));
    CHECK_EQ(d.lineAt(0), "    ");
}

TEST(doc_indent_line_bad_args_noop) {
    Document d;
    d.restore(std::vector<std::string>({"x", "y"}));
    CHECK(!d.indentLine(0, true, 0));    // indentLen <= 0
    CHECK(!d.indentLine(-1, true, 4));   // linea invalida
    CHECK(!d.indentLine(99, true, 4));   // fuera de rango
    CHECK_EQ(d.lineAt(0), "x");
}

TEST(doc_dedent_line_removes_up_to_level) {
    Document d;
    d.restore(std::vector<std::string>({"    foo();", "        inner();", "noindent", "\tTab", "  two", ""}));
    // Quita hasta 4 espacios.
    CHECK(d.indentLine(0, false, 4));
    CHECK_EQ(d.lineAt(0), "foo();");

    // Dedenta en dos pasos una indentacion mas profunda.
    CHECK(d.indentLine(1, false, 4));
    CHECK_EQ(d.lineAt(1), "    inner();");
    CHECK(d.indentLine(1, false, 4));
    CHECK_EQ(d.lineAt(1), "inner();");
}

TEST(doc_dedent_line_tab_counts_one_level) {
    Document d;
    d.restore(std::vector<std::string>({"\tfoo();", "  "}));
    CHECK(d.indentLine(0, false, 4));
    CHECK_EQ(d.lineAt(0), "foo();");     // un tab se quita entero
    CHECK(d.indentLine(1, false, 4));
    CHECK_EQ(d.lineAt(1), "");           // 2 espacios se quitan
}

TEST(doc_dedent_line_no_leading_whitespace_returns_false) {
    Document d;
    d.restore(std::vector<std::string>({"foo();", ""}));
    CHECK(!d.indentLine(0, false, 4));
    CHECK_EQ(d.lineAt(0), "foo();");
    CHECK(!d.indentLine(1, false, 4));   // linea vacia no cambia
}

// La linea arranca con MENOS de indentLen espacios seguidos de
// contenido: se quitan solo los que hay (no "mas alla" del contenido),
// el contenido queda intacto y el resultado nunca es negativo.
TEST(doc_dedent_line_fewer_than_level_spaces_removes_only_present) {
    Document d;
    d.restore(std::vector<std::string>({"  foo", "   bar"}));
    CHECK(d.indentLine(0, false, 4));
    CHECK_EQ(d.lineAt(0), "foo");
    CHECK(d.indentLine(1, false, 4));
    CHECK_EQ(d.lineAt(1), "bar");
}

// La linea arranca con MAS de indentLen espacios: un solo dedent quita
// exactamente indentLen, el resto (y el contenido) queda intacto.
TEST(doc_dedent_line_more_than_level_spaces_removes_only_level) {
    Document d;
    d.restore(std::vector<std::string>({"             foo"}));   // 13 espacios + "foo"
    CHECK(d.indentLine(0, false, 4));
    CHECK_EQ(d.lineAt(0), "         foo");    // 9 espacios + "foo"
}

// Un tab inicial se quita ENTERO (un solo caracter), NO como si valiera
// indentLen espacios ni se traduce a nada mas.
TEST(doc_dedent_line_leading_tab_removed_whole_is_not_spaces) {
    Document d;
    d.restore(std::vector<std::string>({"\tfoo"}));
    CHECK(d.indentLine(0, false, 4));
    CHECK_EQ(d.lineAt(0), "foo");
}

// Las lineas SIN indentacion (arrancan con texto o estan vacias)
// devuelven false y no se modifican.
TEST(doc_dedent_line_no_indentation_returns_false_untouched) {
    Document d;
    d.restore(std::vector<std::string>({"foo", "\t", ""}));
    CHECK(!d.indentLine(0, false, 4));
    CHECK_EQ(d.lineAt(0), "foo");
    CHECK(!d.indentLine(2, false, 4));
    CHECK_EQ(d.lineAt(2), "");
}

// " \tfoo": el criterio mira al primer caracter (un espacio), asi que
// un dedent quita SOLO la corrida de espacios inicial (el tab la corta)
// y deja "\tfoo"; un segundo dedent quita el tab y deja "foo". El tab
// nunca se traduce a indentLen espacios.
TEST(doc_dedent_line_mixed_space_tab_keys_off_first_char) {
    Document d;
    d.restore(std::vector<std::string>({" \tfoo"}));
    CHECK(d.indentLine(0, false, 4));
    CHECK_EQ(d.lineAt(0), "\tfoo");
    CHECK(d.indentLine(0, false, 4));
    CHECK_EQ(d.lineAt(0), "foo");
}

// line negativo o >= lineCount(): devuelve false sin crashear, para
// indent y dedent por igual.
TEST(doc_indent_line_out_of_range_safe) {
    Document d;
    d.restore(std::vector<std::string>({"x", "y"}));
    CHECK(!d.indentLine(-1, true, 4));
    CHECK(!d.indentLine(99, true, 4));
    CHECK(!d.indentLine(-1, false, 4));
    CHECK(!d.indentLine(99, false, 4));
    CHECK_EQ(d.lineAt(0), "x");
    CHECK_EQ(d.lineAt(1), "y");
}

// indentLen <= 0: false sin modificar, para indent=true Y indent=false.
TEST(doc_indent_line_invalid_indentlen_noop_both_directions) {
    Document d;
    d.restore(std::vector<std::string>({"  foo", "bar"}));
    CHECK(!d.indentLine(0, true, 0));
    CHECK(!d.indentLine(0, false, 0));
    CHECK(!d.indentLine(0, true, -2));
    CHECK(!d.indentLine(0, false, -2));
    CHECK_EQ(d.lineAt(0), "  foo");
    CHECK_EQ(d.lineAt(1), "bar");
}

// Indentar/desindentar inserta/quita bytes ASCII antes del contenido
// sin corromper un caracter UTF-8 multibyte que arranque la linea.
TEST(doc_indent_line_preserves_multibyte_content) {
    Document d;
    d.restore(std::vector<std::string>({std::string("\xC3\xA9x")}));        // "éx"
    CHECK(d.indentLine(0, true, 4));
    CHECK_EQ(d.lineAt(0), std::string("    \xC3\xA9x")); // "    éx"
    CHECK(d.indentLine(0, false, 4));
    CHECK_EQ(d.lineAt(0), std::string("\xC3\xA9x"));     // vuelve a "éx"
}

TEST(doc_preview_indent_delta_cases) {
    auto check = [](const std::string& line, bool indent, int expected) {
        Document d;
        d.restore(std::vector<std::string>({line}));
        int preview = d.previewIndentDelta(0, indent, 4);
        CHECK_EQ(preview, expected);
        std::string before = d.lineAt(0);
        int delta = d.indentLine(0, indent, 4);
        CHECK_EQ(delta, expected);
        if (expected == 0) {
            CHECK_EQ(d.lineAt(0), before);
        }
        // preview no muta: verificar que versión no cambió tras preview solo
        Document d2;
        d2.restore(std::vector<std::string>({line}));
        auto v0 = d2.version();
        int p = d2.previewIndentDelta(0, indent, 4);
        CHECK_EQ(p, expected);
        CHECK_EQ(d2.version(), v0);
        CHECK_EQ(d2.lineAt(0), line);
    };
    check("abc", true, 4);
    check("abc", false, 0);
    check("    abc", false, -4);
    check("  abc", false, -2);
    check("\tabc", false, -1);
    check(" \tabc", false, -1);
    check("", false, 0);

    // preview debe ser coherente con indentLine en out-of-range / indentLen invalido
    Document d;
    d.restore(std::vector<std::string>({"x"}));
    CHECK_EQ(d.previewIndentDelta(-1, true, 4), 0);
    CHECK_EQ(d.previewIndentDelta(99, true, 4), 0);
    CHECK_EQ(d.previewIndentDelta(0, true, 0), 0);
    CHECK_EQ(d.previewIndentDelta(0, false, 0), 0);
}
