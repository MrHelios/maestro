#include <string>
#include <vector>

#include "test_framework.h"

#include "document/Buffer.h"
#include "document/Document.h"
#include "syntax/SyntaxCache.h"
#include "syntax/SyntaxLanguage.h"
#include "syntax/SyntaxSpan.h"
#include "syntax/SyntaxToken.h"

namespace {

// Compara spans elemento a elemento (SyntaxSpan no define operator==).
bool spansEqual(const std::vector<SyntaxSpan>& a, const std::vector<SyntaxSpan>& b) {
    if (a.size() != b.size()) 
        return false;

    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].begin != b[i].begin || a[i].end != b[i].end || a[i].token != b[i].token)
            return false;
    }
    return true;
}

} // namespace

// Inserción multilínea. 
// La primera línea modificada debe quedar dirty inmediatamente después de insertBlock 
// (sin esperar una edicion extra).
TEST(syntax_hl_insert_block_marks_first_line_dirty) {
    Buffer b;
    b.filename = "archivo.cpp";

    // Documento con varias líneas (C++).
    b.document.restore({
        "int a = 1;",
        "int b = 2;",
        "int c = 3;",
        "int d = 4;",
        "int e = 5;",
    });

    // Lenguaje C++ por el nombre de archivo.
    b.syntaxCache.setLanguage(SyntaxLanguage::Cpp);

    // Calentar el caché: analizar todo el documento.
    b.syntaxCache.ensureValid(b.document, b.document.lineCount());

    // Antes de insertar, la línea 0 está validada.
    CHECK(b.syntaxCache.isValidThrough(1));

    // Insertar un bloque de DOS líneas en la línea 0 (columna 0).
    // Esto simula pegar código copiado.
    std::vector<std::string> block = {
        "/* comentario abierto",
        "   línea pegada",
        "*/",
    };
    b.document.insertBlock(0, 0, block);

    // Después de insertar multilínea, la línea 0 (modificada) debe estar dirty.
    CHECK(!b.syntaxCache.isValidThrough(1));
}

// Después de ensureValid, la primera línea modificada se re-analiza
// con el nuevo contenido y las líneas insertadas reciben el resaltado correcto,
// incluyendo la propagación del estado sintáctico (comentario multilínea).
TEST(syntax_hl_insert_block_rehighlights_and_propagates_state) {
    Buffer b;
    b.filename = "archivo.cpp";

    b.document.restore({
        "int a = 1;",
        "int b = 2;",
        "int c = 3;",
    });

    b.syntaxCache.setLanguage(SyntaxLanguage::Cpp);
    b.syntaxCache.ensureValid(b.document, b.document.lineCount());

    // Bloque que abre un comentario en la primera línea insertada y lo cierra
    // en la última. Esto obliga a que el estado inBlockComment se propague.
    std::vector<std::string> block = {
        "/* comentario",
        "   contenido del comentario",
        "*/",
        "int d = 4;",
    };
    b.document.insertBlock(0, 0, block);

    // Re-analizar hasta convergencia (como haría el render).
    b.syntaxCache.ensureValid(b.document, b.document.lineCount());

    // Línea 0: ahora empieza con "/*", debe generar un span de Comment.
    const auto& spans0 = b.syntaxCache.spansFor(0);
    bool hasCommentOnFirstLine = false;
    for (const auto& s : spans0) {
        if (s.token == SyntaxToken::Comment) { hasCommentOnFirstLine = true; break; }
    }
    CHECK(hasCommentOnFirstLine);

    // Estado antes de la línea 1 (después de la línea 0): dentro de comentario.
    CHECK(b.syntaxCache.stateBefore(1).inBlockComment);

    // Estado antes de la línea 3 (después de cerrar en la línea 2): fuera de comentario.
    CHECK(!b.syntaxCache.stateBefore(3).inBlockComment);

    // Comparar con caché independiente para asegurar paridad total de spans y estados.
    SyntaxCache sCache;
    sCache.setLanguage(SyntaxLanguage::Cpp);
    sCache.ensureValid(b.document, static_cast<int>(b.document.lineCount()));
    int stateMismatch = 0, spanMismatch = 0;
    for (int l = 0; l < b.document.lineCount(); ++l) {
        if (b.syntaxCache.stateBefore(l) != sCache.stateBefore(l)) ++stateMismatch;
        if (!spansEqual(b.syntaxCache.spansFor(l), sCache.spansFor(l))) ++spanMismatch;
    }
    CHECK_EQ(stateMismatch, 0);
    CHECK_EQ(spanMismatch, 0);
    CHECK(b.syntaxCache.dirtyFrom() == INT_MAX);
}

// Eliminación multilínea (revisión de regresión equivalente).
// deleteRange que borra varias líneas y modifica el contenido de la primera.
TEST(syntax_hl_delete_range_marks_first_line_dirty) {
    Buffer b;
    b.filename = "archivo.cpp";

    b.document.restore({
        "int a = 1;",
        "int b = 2;",
        "int c = 3;",
        "int d = 4;",
    });

    b.syntaxCache.setLanguage(SyntaxLanguage::Cpp);
    b.syntaxCache.ensureValid(b.document, b.document.lineCount());

    // Antes de borrar, la línea 0 está validada.
    CHECK(b.syntaxCache.isValidThrough(1));

    // Borrar las líneas 1 y 2 (de "int b" a "int c"), dejando:
    //   "int a = 1;"
    //   "int d = 4;"
    b.document.deleteRange(1,0,3,0);

    // Después de eliminar multilínea, la línea 1 (primera afectada por el
    // cambio estructural) debe quedar dirty.
    CHECK(!b.syntaxCache.isValidThrough(2));

    // Re-analizar y verificar paridad con caché independiente.
    b.syntaxCache.ensureValid(b.document, b.document.lineCount());
    SyntaxCache sCache;
    sCache.setLanguage(SyntaxLanguage::Cpp);
    sCache.ensureValid(b.document, static_cast<int>(b.document.lineCount()));
    int stateMismatch = 0, spanMismatch = 0;
    for (int l = 0; l < b.document.lineCount(); ++l) {
        if (b.syntaxCache.stateBefore(l) != sCache.stateBefore(l)) ++stateMismatch;
        if (!spansEqual(b.syntaxCache.spansFor(l), sCache.spansFor(l))) ++spanMismatch;
    }
    CHECK_EQ(stateMismatch, 0);
    CHECK_EQ(spanMismatch, 0);
    CHECK(b.syntaxCache.dirtyFrom() == INT_MAX);
}

// Regresión: un reemplazo total con la MISMA cantidad de líneas 
// (restore/recarga) debe invalidar el cache, no marcar solo la línea 0.
// Antes, el ensure parcial del viewport superior convergía en la línea 0, declaraba
// limpio todo el archivo y dejaba el sufijo con spans viejos.
TEST(syntax_hl_restore_same_line_count_does_not_leave_stale_suffix) {
    Buffer b;
    b.filename = "archivo.cpp";

    std::vector<std::string> lines;
    for (int i = 0; i < 120; ++i) lines.push_back("int a = 1;");
    b.document.restore(lines);
    b.syntaxCache.setLanguage(SyntaxLanguage::Cpp);
    b.syntaxCache.ensureValid(b.document, b.document.lineCount());
    CHECK(b.syntaxCache.dirtyFrom() == INT_MAX);

    std::vector<std::string> replacement = lines;
    replacement[40] = "/* bloque";
    replacement[90] = "*/ fin";
    CHECK_EQ(replacement.size(), lines.size());
    b.document.restore(replacement);

    // Ensure parcial como el viewport superior: 
    // no puede declarar limpio el sufijo que todavía no se reparseó.
    b.syntaxCache.ensureValid(b.document, 10);
    b.syntaxCache.ensureValid(b.document, b.document.lineCount());

    SyntaxCache sCache;
    sCache.setLanguage(SyntaxLanguage::Cpp);
    sCache.ensureValid(b.document, static_cast<int>(b.document.lineCount()));
    int stateMismatch = 0, spanMismatch = 0;
    for (int l = 0; l < b.document.lineCount(); ++l) {
        if (b.syntaxCache.stateBefore(l) != sCache.stateBefore(l)) ++stateMismatch;
        if (!spansEqual(b.syntaxCache.spansFor(l), sCache.spansFor(l))) ++spanMismatch;
    }
    CHECK_EQ(stateMismatch, 0);
    CHECK_EQ(spanMismatch, 0);
    CHECK(b.syntaxCache.stateBefore(60).inBlockComment);
    CHECK(b.syntaxCache.dirtyFrom() == INT_MAX);
}

// Regresión: 
// el callback de Buffer debe marcar el rango notificado completo [a, b], no solo la línea a. 
// Un insertBlock de 3 líneas en la línea 1 debe dejar dirty hasta la línea 3.
TEST(syntax_hl_callback_marks_notified_range_end) {
    Buffer b;
    b.filename = "archivo.cpp";
    b.document.restore({
        "int a = 1;",
        "int b = 2;",
        "int c = 3;",
        "int d = 4;",
    });
    b.syntaxCache.setLanguage(SyntaxLanguage::Cpp);
    b.syntaxCache.ensureValid(b.document, b.document.lineCount());

    b.document.insertBlock(1, 0, {"l1", "l2", "l3"});

    CHECK_EQ(b.syntaxCache.dirtyFrom(), 1);
    CHECK_EQ(b.syntaxCache.dirtyMax(), 3);
}

// Regresión: 
// un markDirty() manual seguido de un sync SIN cambio de versión debe consumir el indicador manual.
// Si sobrevive armado, una mutación silenciosa posterior se acepta como cubierta y deja el sufijo stale.
TEST(syntax_hl_manual_dirty_does_not_mask_later_silent_mutation) {
    Document doc;
    std::vector<std::string> lines;
    for (int i = 0; i < 120; ++i) lines.push_back("int a = 1;");
    doc.restore(lines);

    SyntaxCache c;
    c.setLanguage(SyntaxLanguage::Cpp);
    c.ensureValid(doc, doc.lineCount());
    CHECK(c.dirtyFrom() == INT_MAX);

    // markDirty sin versión y sync sin mutación: procesa el dirty y debe
    // consumir manualDirty_ aunque docVersion_ no cambie.
    c.markDirty(5, 5);
    c.ensureValid(doc, doc.lineCount());
    CHECK(c.dirtyFrom() == INT_MAX);

    // Mutación silenciosa (sin notificación): abre un comentario lejano.
    // Debe invalidar completo, no confiar en el dirty manual ya consumido.
    doc.insertText(40, 0, "/* ");
    c.ensureValid(doc, doc.lineCount());

    SyntaxCache sCache;
    sCache.setLanguage(SyntaxLanguage::Cpp);
    sCache.ensureValid(doc, static_cast<int>(doc.lineCount()));
    int stateMismatch = 0, spanMismatch = 0;
    for (int l = 0; l < doc.lineCount(); ++l) {
        if (c.stateBefore(l) != sCache.stateBefore(l)) ++stateMismatch;
        if (!spansEqual(c.spansFor(l), sCache.spansFor(l))) ++spanMismatch;
    }
    CHECK_EQ(stateMismatch, 0);
    CHECK_EQ(spanMismatch, 0);
    CHECK(c.stateBefore(60).inBlockComment);
}
