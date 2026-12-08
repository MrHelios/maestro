// Prefijo: bracket_*

#include "test_support.h"

#include "rendering/tty/TtyRenderer.h"

// Test directo de la máquina de estados del bracket jump:
TEST(bracket_jump_toggle_preserves_after_render) {
    Editor ed;
    ed.active().document.restore({"(a)"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 1;
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 40;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
    CHECK_EQ(ed.bracketPair_->open.line, 0);
    CHECK_EQ(ed.bracketPair_->open.col, 0);
    CHECK_EQ(ed.bracketPair_->close.col, 2);
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Open);

    ed.handleEvent(ev(InputEventType::Prefix));
    CHECK(ed.getStateForTesting() == State::Prefix);

    ed.handleEvent(insert('m'));
    CHECK_EQ(ed.active().cursor.col, 0);
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Close);
    CHECK(ed.bracketJumpPendingPreserve_);

    ed.refreshBracketAfterJump();
    ed.bracketJumpPendingPreserve_ = false;
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Close);
    CHECK(ed.bracketPair_.has_value());
    CHECK_EQ(ed.bracketPair_->open.col, 0);
    CHECK_EQ(ed.bracketPair_->close.col, 2);

    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));
    CHECK_EQ(ed.active().cursor.col, 2);
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Open);
    CHECK(ed.bracketJumpPendingPreserve_);

    ed.refreshBracketAfterJump();
    ed.bracketJumpPendingPreserve_ = false;
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Open);
    CHECK_EQ(ed.active().cursor.col, 2);

    ed.updateBracketHighlight();
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Open);
}

TEST(bracket_jump_second_render_preserves_close) {
    Editor ed;
    ed.active().document.restore({"({[]})"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 2;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
    CHECK_EQ(ed.bracketPair_->open.col, 2);
    CHECK_EQ(ed.bracketPair_->close.col, 3);
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Open);

    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));
    CHECK_EQ(ed.active().cursor.col, 2);
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Close);

    ed.refreshBracketAfterJump();
    ed.bracketJumpPendingPreserve_ = false;
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Close);

    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));
    CHECK_EQ(ed.active().cursor.col, 3);
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Open);

    ed.refreshBracketAfterJump();
    ed.bracketJumpPendingPreserve_ = false;
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Open);

    ed.updateBracketHighlight();
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Open);
}

TEST(bracket_jump_manual_move_resets) {
    Editor ed;
    ed.active().document.restore({"(a)"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 1;
    ed.updateBracketHighlight();
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Open);

    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Close);

    ed.refreshBracketAfterJump();
    ed.bracketJumpPendingPreserve_ = false;
    ed.handleEvent(ev(InputEventType::MoveRight));
    ed.updateBracketHighlight();
    CHECK(ed.nextBracketJump_ == Editor::BracketJumpTarget::Open);
}

// Highlight persistente
TEST(bracket_highlight_persistent) {
    Editor ed;
    ed.active().document.restore({"{" ,"    foo();" ,"}"});
    ed.active().cursor.line = 1; ed.active().cursor.col = 4;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
    CHECK_EQ(ed.bracketPair_->open.line, 0);
    CHECK_EQ(ed.bracketPair_->close.line, 2);

    ed.active().cursor.col = 5;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
    CHECK_EQ(ed.bracketPair_->open.line, 0);

    ed.active().cursor.line = 0; ed.active().cursor.col = 0;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());

    ed.active().cursor.line = 2; ed.active().cursor.col = 0;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());

    ed.active().document.restore({"a b c"});
    ed.active().cursor.line = 0; ed.active().cursor.col = 1;
    ed.updateBracketHighlight();
    CHECK(!ed.bracketPair_.has_value());
}

// Cursor dentro de string / comentario: el par envolvente sigue visible
TEST(bracket_highlight_inside_string_keeps_enclosing_pair) {
    Editor ed;
    ed.active().document.restore({"(\"hola\")"});
    ed.active().filename = "test.cpp";
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 40;
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 3; // dentro del string
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());

    if (ed.bracketPair_.has_value()) {
        CHECK_EQ(ed.bracketPair_->open.line, 0);
        CHECK_EQ(ed.bracketPair_->open.col, 0);
        CHECK_EQ(ed.bracketPair_->close.line, 0);
        CHECK_EQ(ed.bracketPair_->close.col, 7);
    }
}

TEST(bracket_highlight_inside_string_bracket_keeps_enclosing_pair) {
    Editor ed;
    ed.active().document.restore({"(\"[\")"});
    ed.active().filename = "test.cpp";
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 40;
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 2; // '[' dentro del string
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());

    if (ed.bracketPair_.has_value()) {
        CHECK_EQ(ed.bracketPair_->open.col, 0);
        CHECK_EQ(ed.bracketPair_->close.col, 4);
    }
}

TEST(bracket_highlight_inside_comment_keeps_enclosing_pair) {
    Editor ed;
    ed.active().document.restore({"{", "// hola", "}"});
    ed.active().filename = "test.cpp";
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 40;
    ed.active().cursor.line = 1;
    ed.active().cursor.col = 3; // dentro del comentario
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());

    if (ed.bracketPair_.has_value()) {
        CHECK_EQ(ed.bracketPair_->open.line, 0);
        CHECK_EQ(ed.bracketPair_->open.col, 0);
        CHECK_EQ(ed.bracketPair_->close.line, 2);
        CHECK_EQ(ed.bracketPair_->close.col, 0);
    }
}

// ---------------------------------------------------------------------------
// Viewport
// ---------------------------------------------------------------------------

TEST(bracket_viewport_open_visible_close_outside) {
    Editor ed;
    std::vector<std::string> big;

    big.push_back("{");
    for(int i=0 ; i<50; i++)
        big.push_back("  line");
    big.push_back("}");

    ed.active().document.restore(big);
    ed.active().viewport.height = 5;
    ed.active().viewport.width = 40;
    ed.active().viewport.top = 0;
    ed.active().viewport.left = 0;
    ed.active().cursor.line = 0; ed.active().cursor.col = 0;
    ed.updateBracketHighlight();

    // Nuevo diseño viewport-only: el close está fuera del viewport, no hay highlight.
    CHECK(!ed.bracketPair_.has_value());

    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));
    CHECK_EQ(ed.active().cursor.line, 0);

    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));
    CHECK(ed.active().cursor.line == 51);
    CHECK(ed.active().viewport.top <= 51 && 51 < ed.active().viewport.top + ed.active().viewport.height);
}

TEST(bracket_viewport_open_outside_close_visible) {
    Editor ed;
    std::vector<std::string> big;

    big.push_back("{");
    for(int i=0;i<50;i++)
        big.push_back("  line");
    big.push_back("}");

    ed.active().document.restore(big);
    ed.active().viewport.height = 5;
    ed.active().viewport.width = 40;
    ed.active().viewport.top = 48;
    ed.active().cursor.line = 51; ed.active().cursor.col = 0;
    ed.updateBracketHighlight();

    // Nuevo diseño viewport-only: el open está fuera del viewport, no hay highlight.
    CHECK(!ed.bracketPair_.has_value());

    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));
    CHECK_EQ(ed.active().cursor.line, 0);
    CHECK(ed.active().viewport.top <= 0);
}

TEST(bracket_viewport_both_outside_initially) {
    Editor ed;
    std::vector<std::string> big;

    big.push_back("{");
    for(int i=0; i<100; i++)
        big.push_back("  x");
    big.push_back("}");

    ed.active().document.restore(big);
    ed.active().viewport.height = 5;
    ed.active().viewport.width = 40;
    ed.active().viewport.top = 40;
    ed.active().cursor.line = 40; ed.active().cursor.col = 2;
    ed.updateBracketHighlight();

    // Envolvente real existe, pero el open está fuera del viewport: sin highlight.
    CHECK(!ed.bracketPair_.has_value());

    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));
    CHECK_EQ(ed.active().cursor.line, 0);
}

// ---------------------------------------------------------------------------
// Selección
// ---------------------------------------------------------------------------

TEST(bracket_selection_highlight_hidden_but_jump_works) {
    Editor ed;

    ed.active().document.restore({"(a)"});
    ed.active().cursor.line = 0; ed.active().cursor.col = 1;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());

    ed.handleEvent(insert('s'));
    CHECK(ed.getStateForTesting() == State::Seleccion);

    TtyRenderer r;
    Document doc = ed.active().document;
    Cursor cur = ed.active().cursor;
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=40;

    std::string outSel = r.buildScreen(doc, cur, vp, "t.cpp", false,
                        makeChromeRequest(Message{}, State::Seleccion),
                        std::nullopt, std::nullopt, std::nullopt);
    std::string outNav = r.buildScreen(doc, cur, vp, "t.cpp", false,
                        makeChromeRequest(Message{}, State::Navegacion),
                        std::nullopt, std::nullopt, ed.bracketPair_);
    CHECK(outSel.find("\x1b[48;2;255;215;95m") == std::string::npos);
    CHECK(outNav.find("\x1b[48;2;255;215;95m") != std::string::npos);

    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));
    CHECK_EQ(ed.active().cursor.col, 0);

    ed.handleEvent(escapeEvent());
    CHECK(ed.getStateForTesting() == State::Navegacion);

    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
}

// ---------------------------------------------------------------------------
// Edición (doc.version)
// ---------------------------------------------------------------------------

TEST(bracket_edit_insert_invalidate) {
    Editor ed;
    ed.active().document.restore({"()"});
    ed.active().cursor.line=0;
    ed.active().cursor.col=1;

    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());

    enterInteraccion(ed);
    ed.handleEvent(insert('x'));
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
    CHECK_EQ(ed.bracketPair_->close.col, 2);
}

TEST(bracket_edit_delete) {
    Editor ed;
    ed.active().document.restore({"(a)"});
    ed.active().cursor.line=0;
    ed.active().cursor.col=1;

    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());

    enterInteraccion(ed);
    ed.active().cursor.col=0;
    ed.handleEvent(ev(InputEventType::Delete));
    ed.updateBracketHighlight();
    CHECK(!ed.bracketPair_.has_value());
}

TEST(bracket_edit_backspace) {
    Editor ed;
    ed.active().document.restore({"(a)"});
    ed.active().cursor.line=0;
    ed.active().cursor.col=3;

    ed.updateBracketHighlight();
    enterInteraccion(ed);
    ed.active().cursor.col=3;
    ed.handleEvent(ev(InputEventType::Backspace));
    ed.updateBracketHighlight();
    CHECK(!ed.bracketPair_.has_value());
}

TEST(bracket_edit_enter) {
    Editor ed;
    ed.active().document.restore({"{}"});
    ed.active().cursor.line=0; ed.active().cursor.col=1;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());

    enterInteraccion(ed);
    ed.handleEvent(ev(InputEventType::InsertNewline));
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
    CHECK(ed.bracketPair_->open.line==0 && ed.bracketPair_->close.line==1);
}

// ---------------------------------------------------------------------------
// Unicode / tabs
// ---------------------------------------------------------------------------

TEST(bracket_unicode_before) {
    Editor ed;
    ed.active().document.restore({"é[ ]"});
    // 'é' = 2 bytes (C3 A9), '[' en byte 2, ']' en byte 4:
    // col es byte column (Maestro usa byte column, no visual column)
    const std::string& line = ed.active().document.lineAt(0);
    CHECK_EQ((int)line.find('['), 2);
    CHECK_EQ((int)line.find(']'), 4);

    ed.active().cursor.line=0;
    ed.active().cursor.col=4;               // sobre ']' (byte 4) dentro de "é[ ]"
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
    CHECK_EQ(ed.bracketPair_->open.col, 2); // byte column

    TtyRenderer r;
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=40;
    Cursor cur = ed.active().cursor;
    std::string out = r.buildScreen(ed.active().document, cur, vp, "t.cpp", false,
                        makeChromeRequest(Message{}, State::Navegacion),
                        std::nullopt, std::nullopt, ed.bracketPair_);
    CHECK(out.find("\x1b[48;2;255;215;95m") != std::string::npos);
}

TEST(bracket_tab_before) {
    Editor ed;
    ed.active().document.restore({"\t{", "\tfoo();", "\t}"});

    // '\t' = 1 byte, visual 4: '{' en byte 1, cursor en byte 1 (byte column)
    ed.active().cursor.line=1;
    ed.active().cursor.col=1;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
    CHECK_EQ(ed.bracketPair_->open.line, 0);
    CHECK_EQ(ed.bracketPair_->close.line, 2);

    TtyRenderer r;
    Viewport vp; vp.top=0; vp.left=0; vp.height=5; vp.width=40;
    Cursor cur = ed.active().cursor;
    std::string out = r.buildScreen(ed.active().document, cur, vp, "t.cpp", false,
                        makeChromeRequest(Message{}, State::Navegacion), std::nullopt, std::nullopt, ed.bracketPair_);
    CHECK(out.find("\x1b[48;2;255;215;95m") != std::string::npos);
}

// ---------------------------------------------------------------------------
// Nuevos tests viewport / incremental
// ---------------------------------------------------------------------------

TEST(bracket_no_highlight_when_match_outside_viewport) {
    Editor ed;
    std::vector<std::string> big;
    big.push_back("{");
    for (int i = 0; i < 30; ++i) big.push_back("  x");
    big.push_back("}");

    ed.active().document.restore(big);
    ed.active().viewport.height = 5;
    ed.active().viewport.width = 40;
    ed.active().viewport.top = 0;
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    ed.updateBracketHighlight();
    CHECK(!ed.bracketPair_.has_value());
}

TEST(bracket_no_enclosing_highlight_when_open_outside_viewport) {
    Editor ed;
    std::vector<std::string> big;
    big.push_back("{");
    for (int i = 0; i < 100; ++i) big.push_back("  x");
    big.push_back("}");

    ed.active().document.restore(big);
    ed.active().viewport.height = 5;
    ed.active().viewport.width = 40;
    ed.active().viewport.top = 40;
    ed.active().cursor.line = 40;
    ed.active().cursor.col = 2;

    ed.updateBracketHighlight();
    CHECK(!ed.bracketPair_.has_value());
}

TEST(bracket_jump_no_bracket_message) {
    Editor ed;
    ed.active().document.restore({"abc"});
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 1;

    ed.updateBracketHighlight();
    CHECK(!ed.bracketPair_.has_value());

    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));

    CHECK_EQ(ed.active().cursor.col, 1);
    CHECK(ed.statusMessage_.text == "Sin bracket.");
}

TEST(bracket_wheel_scroll_invalidates_fast_path) {
    Editor ed;

    std::vector<std::string> lines = {"{", " x", "}"};
    for (int i = 0; i < 30; ++i) lines.push_back("y");

    ed.active().document.restore(lines);
    ed.active().viewport.height = 5;
    ed.active().viewport.width = 40;
    ed.active().viewport.top = 0;
    ed.active().cursor.line = 1;
    ed.active().cursor.col = 1;

    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());

    // Wheel scroll mueve viewport sin mover cursor.
    ed.applyScroll(3);
    CHECK_EQ(ed.active().viewport.top, 3);

    // El fast path debe invalidarse por viewport.top distinto.
    ed.updateBracketHighlight();

    // El cursor quedó fuera del viewport: sin highlight.
    CHECK(!ed.bracketPair_.has_value());
}

TEST(bracket_jump_incremental_long_distance) {
    Editor ed;
    std::vector<std::string> big;
    big.push_back("{");
    for (int i = 0; i < 100; ++i) big.push_back("  x");
    big.push_back("}");

    ed.active().document.restore(big);
    ed.active().viewport.height = 5;
    ed.active().viewport.width = 40;
    ed.active().viewport.top = 0;
    ed.active().cursor.line = 0;
    ed.active().cursor.col = 0;

    ed.updateBracketHighlight();
    CHECK(!ed.bracketPair_.has_value());

    // Forzamos jump hacia close para ejercitar el scan forward incremental.
    ed.nextBracketJump_ = Editor::BracketJumpTarget::Close;

    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));
    CHECK_EQ(ed.active().cursor.line, 101);
    CHECK(ed.active().viewport.top <= 101 && 101 < ed.active().viewport.top + ed.active().viewport.height);

    // El toggle quedó en Open; el segundo salto vuelve al open.
    ed.handleEvent(ev(InputEventType::Prefix));
    ed.handleEvent(insert('m'));
    CHECK_EQ(ed.active().cursor.line, 0);
}

// Regresión:
// el path de brackets forzaba Cpp sobre buf.syntaxCache mientras el renderer lo quería en el idioma real
// Cada frame hacía setLanguage(Cpp) -> invalidateAll + reparse 0..cursor,
// y el render lo devolvía a None con otro invalidateAll:
// lag progresivo al avanzar AvPag.
// Los brackets usan bracketCache_ propio; el caché del buffer queda en None.
TEST(bracket_md_paging_does_not_thrash_renderer_cache) {
    Editor ed;
    std::vector<std::string> lines;
    for (int i = 0; i < 200; ++i) {
        lines.push_back("# titulo " + std::to_string(i) + " {borrador}");
    }
    lines.push_back("{}");

    ed.active().document.restore(lines);
    ed.active().filename = "notes.md";
    ed.active().viewport.height = 24;
    ed.active().viewport.width = 80;

    CHECK(ed.active().syntaxCache.language() == SyntaxLanguage::None);

    // Simular AvPag: bajar viewport/cursor recalculando highlight por página.
    int prevParsed = -1;
    for (int top = 0; top + 24 <= (int)lines.size(); top += 24) {
        ed.active().viewport.top = top;
        ed.active().cursor.line = top + 10;
        ed.active().cursor.col = 0;
        ed.updateBracketHighlight();
        // El caché del renderer no debe ser tocado por el path de brackets.
        CHECK(ed.active().syntaxCache.language() == SyntaxLanguage::None);
        // Progreso monótono: sin resets a 0 (invalidateAll) por frame.
        int cur = ed.bracketCache_.parsedUpTo();
        CHECK(cur >= prevParsed);
        prevParsed = cur;
    }

    // El highlight sigue funcionando: '{}' real de la última línea matchea.
    const int last = (int)lines.size() - 1;
    ed.active().viewport.top = last - 23;
    ed.active().cursor.line = last;
    ed.active().cursor.col = 0;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
    if (ed.bracketPair_.has_value()) {
        CHECK_EQ(ed.bracketPair_->open.line, last);
        CHECK_EQ(ed.bracketPair_->close.line, last);
        CHECK_EQ(ed.bracketPair_->open.col, 0);
        CHECK_EQ(ed.bracketPair_->close.col, 1);
    }
}

// Regression:
// makeViewportSpanSource resaltaba cada linea con SyntaxState{} default,
// perdiendo inBlockComment / inRawString entre lineas.
// Un bracket dentro de un comentario multilinea o raw string multilinea no debe
// producir highlight/match.
TEST(bracket_viewport_ignores_multiline_block_comment) {
    Editor ed;
    ed.active().document.restore({
        "/*",
        "  {",
        "  }",
        "*/",
        "{}"
    });
    ed.active().filename = "test.cpp";
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 40;
    ed.active().viewport.top = 0;
    ed.active().viewport.left = 0;

    // '{' dentro de /* ... */ : debe ignorarse.
    ed.active().cursor.line = 1;
    ed.active().cursor.col = 2;
    ed.updateBracketHighlight();
    CHECK(!ed.bracketPair_.has_value());

    // '}' dentro de /* ... */ : debe ignorarse.
    ed.active().cursor.line = 2;
    ed.active().cursor.col = 2;
    ed.updateBracketHighlight();
    CHECK(!ed.bracketPair_.has_value());

    // Control: '{}' real fuera del comentario si matchea.
    ed.active().cursor.line = 4;
    ed.active().cursor.col = 0;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
    if (ed.bracketPair_.has_value()) {
        CHECK_EQ(ed.bracketPair_->open.line, 4);
        CHECK_EQ(ed.bracketPair_->close.line, 4);
    }
}

TEST(bracket_viewport_ignores_multiline_raw_string) {
    Editor ed;
    ed.active().document.restore({
        "auto s = R\"foo(",
        "  {",
        "  }",
        ")foo\";",
        "{}"
    });
    ed.active().filename = "test.cpp";
    ed.active().viewport.height = 10;
    ed.active().viewport.width = 40;
    ed.active().viewport.top = 0;
    ed.active().viewport.left = 0;

    // '{' dentro del raw string: debe ignorarse.
    ed.active().cursor.line = 1;
    ed.active().cursor.col = 2;
    ed.updateBracketHighlight();
    CHECK(!ed.bracketPair_.has_value());

    // '}' dentro del raw string: debe ignorarse.
    ed.active().cursor.line = 2;
    ed.active().cursor.col = 2;
    ed.updateBracketHighlight();
    CHECK(!ed.bracketPair_.has_value());

    // Control: '{}' real fuera del raw string si matchea.
    ed.active().cursor.line = 4;
    ed.active().cursor.col = 0;
    ed.updateBracketHighlight();
    CHECK(ed.bracketPair_.has_value());
    if (ed.bracketPair_.has_value()) {
        CHECK_EQ(ed.bracketPair_->open.line, 4);
        CHECK_EQ(ed.bracketPair_->close.line, 4);
    }
}

// Regresión: bracketCache_ no recibe las ediciones del documento;
// solo se enteraba por doc.version(). El fallback viejo dejaba dirtyFrom_=0 pero
// dirtyMax_=-1, y un ensure parcial del viewport superior convergía en la
// línea 0 declarando limpio el resto. Con un cache caliente, una edición
// lejana (comentario de bloque) dejaba brackets stale dentro del comentario.
TEST(bracket_warm_cache_stale_after_distant_comment_edit) {
    Editor ed;
    Buffer& b = ed.active();
    std::vector<std::string> lines(100, "int a = (1);");
    b.document.restore(lines);
    b.filename = "stale.cpp";
    b.viewport.width = 80;
    b.viewport.height = 10;
    b.viewport.top = 0;
    b.viewport.left = 0;
    b.cursor.line = 0;
    b.cursor.col = 0;

    // Cache de brackets caliente hasta EOF con el contenido original.
    ed.bracketCache_.setLanguage(SyntaxLanguage::Cpp);
    ed.bracketCache_.ensureValid(b.document, b.document.lineCount());
    CHECK_EQ(ed.bracketCache_.parsedUpTo(), 100);

    // Abrir /* en la línea 40 y cerrar */ en la 90.
    b.document.insertText(40, 0, "/* ");
    b.document.insertText(90, 0, "*/ ");

    // Ensure parcial del viewport superior (cursor arriba).
    b.cursor.line = 0;
    b.cursor.col = 0;
    b.viewport.top = 0;
    ed.updateBracketHighlight();

    // Ir a la línea 60, dentro del bloque, sobre el paréntesis.
    b.cursor.line = 60;
    b.cursor.col = 8; // "int a = (1);" -> '(' en col 8
    b.viewport.top = 55;
    ed.updateBracketHighlight();

    // El paréntesis vive dentro de un comentario: no debe marcarse.
    CHECK(!ed.bracketPair_.has_value());
}

// Nota:
// no hay test para string normal "..." multilinea porque por diseño (CLikeHighlighter)
// los strings normales son intra-linea y no propagan estado entre lineas.
// Solo /* */ y raw strings cruzan lineas via SyntaxState.
