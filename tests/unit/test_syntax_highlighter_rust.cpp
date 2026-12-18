#include <string>
#include <vector>
#include <cstring>
#include <algorithm>

#include "test_framework.h"

#include "syntax/SyntaxHighlighter.h"
#include "syntax/SyntaxLanguage.h"
#include "syntax/SyntaxSpan.h"
#include "syntax/SyntaxCache.h"
#include "syntax/RustHighlighter.h"
#include "document/Document.h"

// -----------------------------------------------------------------------------
// Selección de lenguaje
// -----------------------------------------------------------------------------

TEST(RustHighlighter_RustLanguage_FromFilename) {
    CHECK(languageFromFilename("main.rs") == SyntaxLanguage::Rust);
    CHECK(languageFromFilename("MAIN.RS") == SyntaxLanguage::Rust);
    CHECK(languageFromFilename("dir.with.dot/main.rs") == SyntaxLanguage::Rust);
    CHECK(languageFromFilename("main.rs.bak") == SyntaxLanguage::None);

    CHECK(languageFromFilename("main.c") == SyntaxLanguage::C);
    CHECK(languageFromFilename("main.cpp") == SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("README.md") == SyntaxLanguage::Markdown);
}

// -----------------------------------------------------------------------------
// Estado Rust en SyntaxState
// -----------------------------------------------------------------------------

TEST(RustHighlighter_SyntaxState_RustFieldsParticipateInEquality) {
    SyntaxState a{};
    SyntaxState b{};

    CHECK(a == b);

    b.rustBlockCommentDepth = 1;
    CHECK(a != b);

    b.rustBlockCommentDepth = 0;
    b.rustInRawString = true;
    CHECK(a != b);

    b.rustInRawString = false;
    b.rustRawHashCount = 2;
    CHECK(a != b);
}

// -----------------------------------------------------------------------------
// tokens básicos
// -----------------------------------------------------------------------------

TEST(RustHighlighter_EmptyLine) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    CHECK(hl.highlight("").empty());
    CHECK(hl.highlight("   ").empty());
}

TEST(RustHighlighter_BasicKeywordsTypesNumbers) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = "let x: i32 = 42;";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));   // let
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 7 && s.end == 10 && s.token == SyntaxToken::Type;
    }));     // i32
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 13 && s.end == 15 && s.token == SyntaxToken::Number;
    }));  // 42
}

TEST(RustHighlighter_KeywordBoundaries) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    // Identificadores que contienen keywords no deben resaltarse como keywords.
    CHECK(hl.highlight("return_value").empty());
    CHECK(hl.highlight("function_name").empty());
    CHECK(hl.highlight("let_return").empty());

    std::string line = "let return_value";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(spans.size() == 1);
}

TEST(RustHighlighter_StrictKeywords) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    auto spans = hl.highlight("fn");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 2 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("let");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("mut");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("pub");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("use");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("mod");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("struct");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("enum");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("impl");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("trait");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("match");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("if");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 2 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("else");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("loop");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("while");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("for");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("in");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 2 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("return");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("break");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("continue");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("async");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("await");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("dyn");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("unsafe");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("const");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("static");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("Self");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("self");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("super");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("crate");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
}

TEST(RustHighlighter_ReservedKeywords) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    auto spans = hl.highlight("abstract");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("become");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("box");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("do");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 2 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("final");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("gen");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("macro");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("override");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("priv");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("try");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("typeof");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("unsized");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 7 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("virtual");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 7 && s.token == SyntaxToken::Keyword;
    }));
    spans = hl.highlight("yield");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
}

TEST(RustHighlighter_WeakKeywordsNotHighlightedInV1) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    // Weak keywords son contextuales. En esta primera versión no se resaltan
    // incondicionalmente para evitar falsos positivos.
    CHECK(hl.highlight("union").empty());
    CHECK(hl.highlight("safe").empty());
    CHECK(hl.highlight("raw").empty());
    CHECK(hl.highlight("macro_rules").empty());

    std::string line = "union safe raw macro_rules";
    CHECK(hl.highlight(line).empty());
}

TEST(RustHighlighter_BooleansAreKeywords) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = "true false";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Keyword;
    }));  // true
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 5 && s.end == 10 && s.token == SyntaxToken::Keyword;
    })); // false
}

TEST(RustHighlighter_PrimitiveTypes) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    auto spans = hl.highlight("bool");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("char");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("str");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("i8");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 2 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("i16");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("i32");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("i64");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("i128");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("isize");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("u8");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 2 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("u16");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("u32");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("u64");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("u128");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("usize");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("f32");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
    spans = hl.highlight("f64");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
}

TEST(RustHighlighter_PrimitiveTypesAreNotKeywords) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    auto spans = hl.highlight("i32");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::Keyword;
    }));
}

TEST(RustHighlighter_RawIdentifierNotHighlighted) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    // r#fn es un raw identifier, no la keyword fn.
    CHECK(hl.highlight(R"(r#fn)").empty());
    CHECK(hl.highlight(R"(r#foo)").empty());

    // br sin comilla no es raw byte string.
    CHECK(hl.highlight(R"(br)").empty());
}

// -----------------------------------------------------------------------------
// comentarios
// -----------------------------------------------------------------------------

TEST(RustHighlighter_LineComment) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    auto tmp = hl.highlight("// hello");
    CHECK(std::any_of(tmp.begin(), tmp.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::Comment;
    }));
    tmp = hl.highlight("/// doc");
    CHECK(std::any_of(tmp.begin(), tmp.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 7 && s.token == SyntaxToken::Comment;
    }));
    tmp = hl.highlight("//! inner");
    CHECK(std::any_of(tmp.begin(), tmp.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 9 && s.token == SyntaxToken::Comment;
    }));

    std::string line = "let x; // y";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 7 && s.end == line.size() && s.token == SyntaxToken::Comment;
    }));
}

TEST(RustHighlighter_BlockCommentSingleLine) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = "/* c */ let x;";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 7 && s.token == SyntaxToken::Comment;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 8 && s.end == 11 && s.token == SyntaxToken::Keyword;
    }));
}

TEST(RustHighlighter_DocBlockCommentSingleLine) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = "/** doc */";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == line.size() && s.token == SyntaxToken::Comment;
    }));
    CHECK(spans.size() == 1);
}

TEST(RustHighlighter_NestedBlockCommentSameLine) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = "/* a /* b */ c */ let x;";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 17 && s.token == SyntaxToken::Comment;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 18 && s.end == 21 && s.token == SyntaxToken::Keyword;
    }));
}

TEST(RustHighlighter_NestedBlockCommentMultiLineState) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    SyntaxState st{};
    SyntaxState out;

    std::string l1 = "/* a /* b";
    auto s1 = hl.highlight(l1, st, out);
    st = out;

    CHECK(std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == l1.size() && s.token == SyntaxToken::Comment;
    }));
    CHECK(st.rustBlockCommentDepth == 2);

    std::string l2 = " c */";
    auto s2 = hl.highlight(l2, st, out);
    st = out;

    CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == l2.size() && s.token == SyntaxToken::Comment;
    }));
    CHECK(st.rustBlockCommentDepth == 1);

    std::string l3 = " d */ let x;";
    auto s3 = hl.highlight(l3, st, out);
    st = out;

    CHECK(std::any_of(s3.begin(), s3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Comment;
    }));
    CHECK(std::any_of(s3.begin(), s3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 6 && s.end == 9 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(st.rustBlockCommentDepth == 0);
}

TEST(RustHighlighter_BlockCommentIgnoresQuotesAndSlashes) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"(/* " // */)";
    auto spans = hl.highlight(line);

    CHECK(spans.size() == 1);
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == line.size() && s.token == SyntaxToken::Comment;
    }));
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::String;
    }));
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::Character;
    }));
}

TEST(RustHighlighter_CommentHidesStringMarkers) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"(/* " */ let x;)";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 7 && s.token == SyntaxToken::Comment;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 8 && s.end == 11 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::String;
    }));
}

// -----------------------------------------------------------------------------
// strings, caracteres y lifetimes
// -----------------------------------------------------------------------------

TEST(RustHighlighter_NormalString) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"(let s = "hi";)";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 8 && s.end == 12 && s.token == SyntaxToken::String;
    }));
}

TEST(RustHighlighter_StringWithEscapes) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"(let s = "a\"b";)";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 8 && s.end == 14 && s.token == SyntaxToken::String;
    }));
}

TEST(RustHighlighter_UnclosedStringDoesNotPropagateState) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"(let s = "unclosed)";
    SyntaxState st{};
    SyntaxState out;

    auto spans = hl.highlight(line, st, out);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 8 && s.end == line.size() && s.token == SyntaxToken::String;
    }));
    CHECK(!out.rustInRawString);
    CHECK(out.rustRawHashCount == 0);
    CHECK(out.rustBlockCommentDepth == 0);
}

TEST(RustHighlighter_ByteString) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"(b"hi";)";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::String;
    }));
}

TEST(RustHighlighter_CString) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"(c"ho";)";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::String;
    }));
}

TEST(RustHighlighter_StringHidesCommentMarkers) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"(let s = "/* x */";)";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 8 && s.end == 17 && s.token == SyntaxToken::String;
    }));
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::Comment;
    }));
}

TEST(RustHighlighter_CharLiterals) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    auto spans = hl.highlight(R"('a')");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Character;
    }));
    spans = hl.highlight(R"('\n')");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Character;
    }));
    spans = hl.highlight(R"('\'')");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Character;
    }));
    spans = hl.highlight(R"('\x41')");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Character;
    }));
    spans = hl.highlight(R"('\u{1F600}')");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 11 && s.token == SyntaxToken::Character;
    }));
    spans = hl.highlight(R"(b'a')");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Character;
    }));
}

TEST(RustHighlighter_LifetimesAreNotChars) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    // 'a' es char literal; 'a suelto es lifetime y en v1 no genera span.
    std::string line = R"('a' 'a)";
    auto spans = hl.highlight(line);

    CHECK(spans.size() == 1);
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Character;
    }));
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 4 && s.end == 6 && s.token == SyntaxToken::Character;
    }));

    CHECK(hl.highlight(R"('a)").empty());
    CHECK(hl.highlight(R"('_)").empty());
    CHECK(hl.highlight(R"('static)").empty());
}

TEST(RustHighlighter_StrayApostrophesDoNotSwallowLine) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"('' let x = 1;)";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 3 && s.end == 6 && s.token == SyntaxToken::Keyword;
    }));  // let
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 11 && s.end == 12 && s.token == SyntaxToken::Number;
    })); // 1
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::Character;
    }));
}

// -----------------------------------------------------------------------------
// raw strings
// -----------------------------------------------------------------------------

TEST(RustHighlighter_RawStringNoHash) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"(r"hi";)";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::String;
    }));
}

TEST(RustHighlighter_RawStringOneHash) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"(r#"hi"#;)";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 7 && s.token == SyntaxToken::String;
    }));
}

TEST(RustHighlighter_RawStringMultipleHash) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line = R"(r##"hi"##;)";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 9 && s.token == SyntaxToken::String;
    }));
}

TEST(RustHighlighter_RawStringExtraHashTerminator) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    // r#"hi"##; cierra con " seguido de UN #. El # extra queda fuera.
    std::string line = R"(r#"hi"##;)";
    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 7 && s.token == SyntaxToken::String;
    }));
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == line.size() && s.token == SyntaxToken::String;
    }));
}

TEST(RustHighlighter_RawStringUnterminatedPropagatesState) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    SyntaxState st{};
    SyntaxState out;

    std::string l1 = R"(r#"hi";)";
    auto s1 = hl.highlight(l1, st, out);
    st = out;

    CHECK(std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == l1.size() && s.token == SyntaxToken::String;
    }));
    CHECK(st.rustInRawString);
    CHECK(st.rustRawHashCount == 1);

    std::string l2 = R"(end"# let x;)";
    auto s2 = hl.highlight(l2, st, out);
    st = out;

    CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::String;
    }));
    CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 6 && s.end == 9 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(!st.rustInRawString);
    CHECK(st.rustRawHashCount == 0);
}

TEST(RustHighlighter_RawStringMultilineMultipleHash) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    SyntaxState st{};
    SyntaxState out;

    std::string l1 = R"(r##"start)";
    auto s1 = hl.highlight(l1, st, out);
    st = out;

    CHECK(std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == l1.size() && s.token == SyntaxToken::String;
    }));
    CHECK(st.rustInRawString);
    CHECK(st.rustRawHashCount == 2);

    std::string l2 = R"(end"## let x;)";
    auto s2 = hl.highlight(l2, st, out);
    st = out;

    CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::String;
    }));
    CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 7 && s.end == 10 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(!st.rustInRawString);
    CHECK(st.rustRawHashCount == 0);
}

TEST(RustHighlighter_RawByteAndCRawStrings) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    auto spans = hl.highlight(R"(br"hi";)");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::String;
    }));
    spans = hl.highlight(R"(br#"hi"#;)");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::String;
    }));
    spans = hl.highlight(R"(cr"hi";)");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::String;
    }));
    spans = hl.highlight(R"(cr#"hi"#;)");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::String;
    }));
}

TEST(RustHighlighter_RawStringHidesCommentMarkers) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    // r"/*" -> longitud 5. Span debe ser {0, 5}
    std::string line1 = R"(r"/*")";
    auto spans1 = hl.highlight(line1);
    CHECK(std::any_of(spans1.begin(), spans1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::String;
    })); // CORREGIDO: 5 en vez de 4
    CHECK(!std::any_of(spans1.begin(), spans1.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::Comment;
    }));

    // r"//" -> longitud 5. Span debe ser {0, 5}
    std::string line2 = R"(r"//")";
    auto spans2 = hl.highlight(line2);
    CHECK(std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::String;
    })); // CORREGIDO: 5 en vez de 4
    CHECK(!std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::Comment;
    }));
}

// -----------------------------------------------------------------------------
// números
// -----------------------------------------------------------------------------

TEST(RustHighlighter_Numbers) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::string line =
        "42 0xFF 0o755 0b1010 3.14 1e10 2.5e-3 42u32 3.0f64 1_000";

    auto spans = hl.highlight(line);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 2 && s.token == SyntaxToken::Number;
    }));    // 42
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 3 && s.end == 7 && s.token == SyntaxToken::Number;
    }));    // 0xFF
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 8 && s.end == 13 && s.token == SyntaxToken::Number;
    }));   // 0o755
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 14 && s.end == 20 && s.token == SyntaxToken::Number;
    }));  // 0b1010
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 21 && s.end == 25 && s.token == SyntaxToken::Number;
    }));  // 3.14
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 26 && s.end == 30 && s.token == SyntaxToken::Number;
    }));  // 1e10
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 31 && s.end == 37 && s.token == SyntaxToken::Number;
    }));  // 2.5e-3
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 38 && s.end == 43 && s.token == SyntaxToken::Number;
    }));  // 42u32
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 44 && s.end == 50 && s.token == SyntaxToken::Number;
    }));  // 3.0f64
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 51 && s.end == 56 && s.token == SyntaxToken::Number;
    }));  // 1_000
}

TEST(RustHighlighter_NumberRangeAndMethod) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    auto s1 = hl.highlight("1..2");
    CHECK(std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 1 && s.token == SyntaxToken::Number;
    }));
    CHECK(std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 3 && s.end == 4 && s.token == SyntaxToken::Number;
    }));
    CHECK(!std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Number;
    }));

    auto s2 = hl.highlight("1.max(2)");
    CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 1 && s.token == SyntaxToken::Number;
    }));
    CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 6 && s.end == 7 && s.token == SyntaxToken::Number;
    }));
    CHECK(!std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::Number;
    }));
}

TEST(RustHighlighter_InvalidNumericPrefixes) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    auto s1 = hl.highlight("0xG");
    CHECK(std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 1 && s.token == SyntaxToken::Number;
    }));
    CHECK(!std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Number;
    }));
    CHECK(s1.size() == 1);

    auto s2 = hl.highlight("0b2");
    CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 1 && s.token == SyntaxToken::Number;
    }));
    CHECK(!std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Number;
    }));

    auto s3 = hl.highlight("0o8");
    CHECK(std::any_of(s3.begin(), s3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 1 && s.token == SyntaxToken::Number;
    }));
    CHECK(!std::any_of(s3.begin(), s3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Number;
    }));

    auto s4 = hl.highlight("0x");
    CHECK(std::any_of(s4.begin(), s4.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 1 && s.token == SyntaxToken::Number;
    }));
}

TEST(RustHighlighter_NumericSuffixBoundary) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    auto s1 = hl.highlight("123abc");
    CHECK(std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Number;
    }));
    CHECK(!std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Number;
    }));
    CHECK(s1.size() == 1);

    auto s2 = hl.highlight("123u8x");
    CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Number;
    }));
    CHECK(!std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Number;
    }));
    CHECK(s2.size() == 1);

    auto spans = hl.highlight("0xFFu8");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Number;
    }));
    spans = hl.highlight("3.0f64");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Number;
    }));
    spans = hl.highlight("1f64");
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Number;
    }));
}

// -----------------------------------------------------------------------------
// invariantes básicas de spans
// -----------------------------------------------------------------------------

TEST(RustHighlighter_SpanInvariants) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Rust);

    std::vector<std::string> lines = {
        "",
        "   ",
        "let x: i32 = 42;",
        "// comment",
        "/* nested /* comment */ */ let y = 1;",
        R"(let s = "str";)",
        R"(let r = r#"raw"#;)",
        R"(let c = 'x';)",
        R"(let l = 'a;)",
        "1..2",
        "0xFFu8 3.14f64 1_000"
    };

    for (const auto& line : lines) {
        auto spans = hl.highlight(line);

        for (const auto& s : spans) {
            CHECK(s.begin <= s.end);
            CHECK(s.end <= line.size());
        }
    }
}

// -----------------------------------------------------------------------------
// Rust no reutiliza estado CLike
// -----------------------------------------------------------------------------

TEST(RustHighlighter_IgnoresCLikeBlockCommentState) {
    RustHighlighter rust;

    SyntaxState st{};
    st.inBlockComment = true;
    st.inRawString = true;

    SyntaxState out;
    std::vector<SyntaxSpan> spans;

    rust.highlight("let x = 1;", st, out, spans);

    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 8 && s.end == 9 && s.token == SyntaxToken::Number;
    }));

    // El estado Rust propio no debe activarse por campos de CLike.
    CHECK(out.rustBlockCommentDepth == 0);
    CHECK(!out.rustInRawString);
    CHECK(out.rustRawHashCount == 0);
}

// -----------------------------------------------------------------------------
// Integración con SyntaxCache
// -----------------------------------------------------------------------------

TEST(RustHighlighter_SyntaxCache_NestedComment) {
    Document doc;
    doc.restore({
        "/* a",
        " b */ let x = 1;",
        "normal"
    });

    SyntaxCache cache;
    cache.setLanguage(SyntaxLanguage::Rust);
    cache.ensureValid(doc, doc.lineCount());

    CHECK(std::any_of(cache.spansFor(0).begin(), cache.spansFor(0).end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Comment;
    }));
    CHECK(cache.stateBefore(1).rustBlockCommentDepth == 1);

    CHECK(std::any_of(cache.spansFor(1).begin(), cache.spansFor(1).end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Comment;
    }));
    CHECK(std::any_of(cache.spansFor(1).begin(), cache.spansFor(1).end(), [&](const SyntaxSpan& s) {
        return s.begin == 6 && s.end == 9 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(cache.spansFor(1).begin(), cache.spansFor(1).end(), [&](const SyntaxSpan& s) {
        return s.begin == 14 && s.end == 15 && s.token == SyntaxToken::Number;
    }));
    CHECK(cache.stateBefore(2).rustBlockCommentDepth == 0);

    CHECK(!std::any_of(cache.spansFor(2).begin(), cache.spansFor(2).end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Comment;
    }));
}

TEST(RustHighlighter_SyntaxCache_RawString) {
    Document doc;
    doc.restore({
        R"(normal)",
        R"(r#"start)",
        R"(end"# let x = 1;)",
        R"(normal)"
    });

    SyntaxCache cache;
    cache.setLanguage(SyntaxLanguage::Rust);
    cache.ensureValid(doc, doc.lineCount());

    CHECK(!cache.stateBefore(1).rustInRawString);

    CHECK(std::any_of(cache.spansFor(1).begin(), cache.spansFor(1).end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::String;
    }));
    CHECK(cache.stateBefore(2).rustInRawString);
    CHECK(cache.stateBefore(2).rustRawHashCount == 1);

    CHECK(std::any_of(cache.spansFor(2).begin(), cache.spansFor(2).end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::String;
    }));
    CHECK(std::any_of(cache.spansFor(2).begin(), cache.spansFor(2).end(), [&](const SyntaxSpan& s) {
        return s.begin == 6 && s.end == 9 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(cache.spansFor(2).begin(), cache.spansFor(2).end(), [&](const SyntaxSpan& s) {
        return s.begin == 14 && s.end == 15 && s.token == SyntaxToken::Number;
    }));
    CHECK(!cache.stateBefore(3).rustInRawString);
    CHECK(cache.stateBefore(3).rustRawHashCount == 0);

    CHECK(!std::any_of(cache.spansFor(3).begin(), cache.spansFor(3).end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::String;
    }));
}

TEST(RustHighlighter_SyntaxCache_ConvergenceAfterEdit) {
    Document doc;
    // Estado inicial: Raw string abierto en linea 1, cierra en linea 2
    doc.restore({
        R"(normal)",           // Line 0
        R"(r#"start)",         // Line 1 -> Abre raw string
        R"(end"# let x = 1;)", // Line 2 -> Cierra raw string
        R"(normal)"            // Line 3
    });

    SyntaxCache cache;
    cache.setLanguage(SyntaxLanguage::Rust);
    cache.ensureValid(doc, doc.lineCount());

    // Verificación pre-edición
    CHECK(cache.stateBefore(2).rustInRawString); 

    // EDICIÓN: Todo normal
    doc.restore({
        R"(normal)",
        R"(normal)",
        R"(normal)",
        R"(normal)"
    });

    cache.markDirty(1);
    cache.ensureValid(doc, doc.lineCount());

    SyntaxCache fresh;
    fresh.setLanguage(SyntaxLanguage::Rust);
    fresh.ensureValid(doc, doc.lineCount());

    // Comparación
    for (int l = 0; l <= doc.lineCount(); ++l) {
        // Aquí falla
        CHECK(cache.stateBefore(l) == fresh.stateBefore(l));
    }
}