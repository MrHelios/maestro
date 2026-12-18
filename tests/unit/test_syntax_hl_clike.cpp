#include <string>
#include <string_view>
#include <vector>
#include <cstring>
#include <cctype>
#include <algorithm>

#include "test_framework.h"
#include "helpers/test_tty_renderer.h"

#include "syntax/SyntaxHighlighter.h"
#include "syntax/SyntaxCache.h"
#include "syntax/SyntaxLanguage.h"
#include "syntax/SyntaxSpan.h"
#include "syntax/SyntaxToken.h"
#include "app/Editor.h"
#include "document/Document.h"
#include "rendering/Sink.h"

namespace {

// @TODO esta funcion esta repetida varias veces
struct CaptureSink : public Sink {
    std::string data;
    bool writeStdout(const std::string& s) override {
        data += s;
        return true;
    };
};

// crea la cantidad de linea de codigo que le pasemos por parametros
std::vector<std::string> makeCodeLines(int n) {
    std::vector<std::string> lines;
    lines.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        lines.push_back("int var" + std::to_string(i) + " = " + std::to_string(i) + ";");
    }
    return lines;
}

} // namespace

// -----------------------------------------------------------------------------
// tokens básicos y comentarios
// -----------------------------------------------------------------------------

TEST(Clike_EmptyLine) {
    SyntaxHighlighter hl;
    
    hl.setLanguage(SyntaxLanguage::Cpp);
    auto spans = hl.highlight("");
    
    CHECK(spans.empty());
}

TEST(Clike_SimpleKeywordsAndTypes) {
    SyntaxHighlighter hl; 
    
    hl.setLanguage(SyntaxLanguage::Cpp);
    std::string line = "int x = 0; return x;";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 8 && s.end == 9 && s.token == SyntaxToken::Number;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 11 && s.end == 17 && s.token == SyntaxToken::Keyword;
    }));
}

TEST(Clike_BoolTrueFalse) {
    SyntaxHighlighter hl; 
    
    hl.setLanguage(SyntaxLanguage::Cpp);
    std::string line = "bool a = true; bool b = false;";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Type;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 9 && s.end == 13 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 15 && s.end == 19 && s.token == SyntaxToken::Type;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 24 && s.end == 29 && s.token == SyntaxToken::Keyword;
    }));
}

TEST(Clike_StringWithEscapes) {
    SyntaxHighlighter hl;

    hl.setLanguage(SyntaxLanguage::Cpp);
    std::string line = "const char* s = \"hello \\\"world\\\"\";";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 6 && s.end == 10 && s.token == SyntaxToken::Type;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 16 && s.end == 33 && s.token == SyntaxToken::String;
    }));
}

TEST(Clike_UnclosedString) {
    SyntaxHighlighter hl;

    hl.setLanguage(SyntaxLanguage::Cpp);
    std::string line = "const char* s = \"unclosed";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 6 && s.end == 10 && s.token == SyntaxToken::Type;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 16 && s.end == 25 && s.token == SyntaxToken::String;
    }));
}

TEST(Clike_LineComment) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "int x; // comment";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 7 && s.token == SyntaxToken::Comment;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 7 && s.end == 17 && s.token == SyntaxToken::Comment;
    }));
}

TEST(Clike_BlockCommentSingleLine) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "/* comment */ int x;";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 13 && s.token == SyntaxToken::Comment;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 14 && s.end == 17 && s.token == SyntaxToken::Type;
    }));
}

TEST(Clike_Preprocessor) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line1 = "#include <iostream>";
    auto spans = hl.highlight(line1);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::Preprocessor;
    }));
    
    std::string line2 = "  #define FOO 1";
    auto spans2 = hl.highlight(line2);
    prevEnd = 0;
    for (const auto& s : spans2) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 2 && s.end == 9 && s.token == SyntaxToken::Preprocessor;
    }));
}

TEST(Clike_PreprocessorStopsAtFirstSpace) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Cpp);

    // Solo la directiva se pinta; el resto sigue el highlight normal.
    std::string line1 = "#include \"data.cpp\"";
    auto spans1 = hl.highlight(line1);
    size_t prevEnd = 0;
    for (const auto& s : spans1) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans1.begin(), spans1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::Preprocessor;
    }));
    CHECK(std::any_of(spans1.begin(), spans1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 9 && s.end == 19 && s.token == SyntaxToken::String;
    }));

    std::string line2 = "#define INFORMATION 42";
    auto spans2 = hl.highlight(line2);
    prevEnd = 0;
    for (const auto& s : spans2) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 7 && s.token == SyntaxToken::Preprocessor;
    }));
    CHECK(!std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == line2.size() && s.token == SyntaxToken::Preprocessor;
    }));
    CHECK(std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 20 && s.end == 22 && s.token == SyntaxToken::Number;
    }));

    // Con espacios tras '#', la directiva es solo '#'.
    std::string line3 = "#  include <x>";
    auto spans3 = hl.highlight(line3);
    prevEnd = 0;
    for (const auto& s : spans3) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line3).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans3.begin(), spans3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 1 && s.token == SyntaxToken::Preprocessor;
    }));

    // Sin espacio, se pinta hasta fin de línea.
    std::string line4 = "#endif";
    auto spans4 = hl.highlight(line4);
    prevEnd = 0;
    for (const auto& s : spans4) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line4).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans4.begin(), spans4.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Preprocessor;
    }));
}

TEST(Clike_PreprocessorAfterBlockComment) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line1 = "/* comment */ #define FOO";
    auto spans = hl.highlight(line1);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 13 && s.token == SyntaxToken::Comment;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 14 && s.end == 21 && s.token == SyntaxToken::Preprocessor;
    }));
}

TEST(Clike_PreprocessorWithCodeBefore) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "/* comment */ foo #define BAR";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 13 && s.token == SyntaxToken::Comment;
    }));
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 14 && s.end == 25 && s.token == SyntaxToken::Preprocessor;
    }));
    
    bool hasPP=false;
    for(auto &s:spans) 
        if(s.token==SyntaxToken::Preprocessor) hasPP=true;
    CHECK(!hasPP);
}

TEST(Clike_PreprocessorMultipleLeadingComments) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "/**/ /* */ #define X";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Comment;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 5 && s.end == 10 && s.token == SyntaxToken::Comment;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 11 && s.end == 18 && s.token == SyntaxToken::Preprocessor;
    }));
}

TEST(Clike_Numbers) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "42 0xFF 0b1010 3.14 1e10";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 2 && s.token == SyntaxToken::Number;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 3 && s.end == 7 && s.token == SyntaxToken::Number;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 8 && s.end == 14 && s.token == SyntaxToken::Number;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 15 && s.end == 19 && s.token == SyntaxToken::Number;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 20 && s.end == 24 && s.token == SyntaxToken::Number;
    }));
}

TEST(Clike_InvalidHexBin) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line1 = "0xG";
    auto spans = hl.highlight(line1);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 1 && s.token == SyntaxToken::Number;
    }));
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Number;
    }));
    
    std::string line2 = "0b2";
    auto spans2 = hl.highlight(line2);
    prevEnd = 0;
    for (const auto& s : spans2) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 1 && s.token == SyntaxToken::Number;
    }));
    
    std::string line3 = "0xFFu";
    auto spans3 = hl.highlight(line3);
    prevEnd = 0;
    for (const auto& s : spans3) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line3).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans3.begin(), spans3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Number;
    }));
}

TEST(Clike_RawString) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Cpp);

    std::string line = R"(auto s = R"(hello "world")";
    auto spans = hl.highlight(line);

    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 9 && s.end == line.size() && s.token == SyntaxToken::String;
    }));
}

TEST(Clike_RawString_CustomDelimiter) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Cpp);

    std::string line = R"(auto s = R"delim(Hello "world")delim";)";
    auto spans = hl.highlight(line);

    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 9 && s.end == line.size() - 1 && s.token == SyntaxToken::String;
    }));
}

TEST(Clike_StringVsComment_Interaction) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "\"/* not a comment */\"";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 21 && s.token == SyntaxToken::String;
    }));
    CHECK(spans.size()==1);
}

TEST(Clike_CMode) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::C);
    
    std::string line = "class template restrict _Bool int";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 6 && s.end == 14 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 15 && s.end == 23 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 24 && s.end == 29 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 30 && s.end == 33 && s.token == SyntaxToken::Type;
    }));
    
    SyntaxHighlighter hlCpp; 
    hlCpp.setLanguage(SyntaxLanguage::Cpp);
    
    auto spansCpp = hlCpp.highlight(line);
    
    prevEnd = 0;
    for (const auto& s : spansCpp) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spansCpp.begin(), spansCpp.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spansCpp.begin(), spansCpp.end(), [&](const SyntaxSpan& s) {
        return s.begin == 6 && s.end == 14 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spansCpp.begin(), spansCpp.end(), [&](const SyntaxSpan& s) {
        return s.begin == 15 && s.end == 23 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spansCpp.begin(), spansCpp.end(), [&](const SyntaxSpan& s) {
        return s.begin == 24 && s.end == 29 && s.token == SyntaxToken::Keyword;
    }));
    CHECK(std::any_of(spansCpp.begin(), spansCpp.end(), [&](const SyntaxSpan& s) {
        return s.begin == 30 && s.end == 33 && s.token == SyntaxToken::Type;
    }));
}

TEST(Clike_CharacterLiteral) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string l1 = "'a'";
    auto s1 = hl.highlight(l1);
    size_t prevEnd = 0;
    for (const auto& s : s1) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Character;
    }));
    
    std::string l2 = "'\\n'"; 
    auto s2 = hl.highlight(l2);
    prevEnd = 0;
    for (const auto& s : s2) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Character;
    }));
    
    std::string l3 = "'\\''";
    auto s3 = hl.highlight(l3);
    prevEnd = 0;
    for (const auto& s : s3) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l3).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(s3.begin(), s3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Character;
    }));
    
    std::string l4 = "'\\\\'";
    auto s4 = hl.highlight(l4);
    prevEnd = 0;
    for (const auto& s : s4) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l4).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(s4.begin(), s4.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Character;
    }));
}

TEST(Clike_LineCommentWithKeyword) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "int x; // int y; class foo";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 7 && s.end == line.size() && s.token == SyntaxToken::Comment;
    }));
    for (auto &s : spans)
        if (s.token==SyntaxToken::Type || s.token==SyntaxToken::Keyword) 
            CHECK(s.end <= 7);
}

// -----------------------------------------------------------------------------
// Identificadores y Palabras Reservadas
// -----------------------------------------------------------------------------

TEST(Clike_IdentifierBoundaries_NoPartialKeywords) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);

    auto checkNoPartial = [&](const char* text, size_t badBegin, size_t badEnd, SyntaxToken tok) {
        std::string line = text;
        auto spans = hl.highlight(line);
        size_t prevEnd = 0;
        for (const auto& s : spans) {
            CHECK(s.begin < s.end);
            CHECK(s.end <= std::string_view(line).size());
            // Asumimos contrato de no solapamiento y orden
            CHECK(s.begin >= prevEnd);
            prevEnd = s.end;
        }
        CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
            return s.begin == badBegin && s.end == badEnd && s.token == tok;
        }));
    };

    checkNoPartial("integer", 0, 3, SyntaxToken::Type);        // "int" dentro de "integer"
    checkNoPartial("returnValue", 0, 6, SyntaxToken::Keyword); // "return" dentro de "returnValue"
    checkNoPartial("className", 0, 5, SyntaxToken::Keyword);   // "class" dentro de "className"
    checkNoPartial("namespace2", 0, 9, SyntaxToken::Keyword);  // "namespace" dentro de "namespace2"
    checkNoPartial("sizeofx", 0, 6, SyntaxToken::Keyword);     // "sizeof" dentro de "sizeofx"
    checkNoPartial("INT", 0, 3, SyntaxToken::Type);            // Case sensitive
    checkNoPartial("Return", 0, 6, SyntaxToken::Keyword);      // Case sensitive
}

TEST(Clike_IdentifierBoundaries_StandaloneKeywordsStillWork) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);

    auto spansInt = hl.highlight("int");
    CHECK(std::any_of(spansInt.begin(), spansInt.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
    }));

    auto spansReturn = hl.highlight("return");
    CHECK(std::any_of(spansReturn.begin(), spansReturn.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 6 && s.token == SyntaxToken::Keyword;
    }));

    auto spansClass = hl.highlight("class");
    CHECK(std::any_of(spansClass.begin(), spansClass.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Keyword;
    }));
}

// -----------------------------------------------------------------------------
// Variantes de Números
// -----------------------------------------------------------------------------

TEST(Clike_NumberVariants_BasicFloatingAndHexFloat) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    auto expectWholeNumber = [&](const char* text) {
        std::string line = text;
        auto spans = hl.highlight(line);
        size_t prevEnd = 0;
        for (const auto& s : spans) {
            CHECK(s.begin < s.end);
            CHECK(s.end <= std::string_view(line).size());
            // Asumimos contrato de no solapamiento y orden
            CHECK(s.begin >= prevEnd);
            prevEnd = s.end;
        }
        CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
            return s.begin == 0 && s.end == line.size() && s.token == SyntaxToken::Number;
        }));
    };

    expectWholeNumber(".5");
    expectWholeNumber("1.");
    expectWholeNumber("1e+10");
    expectWholeNumber("1e-10");
    expectWholeNumber("0x1.fp+2");
    expectWholeNumber("42ULL");
    expectWholeNumber("3.14f");
    expectWholeNumber("3.14F");
    expectWholeNumber("42ull");
    expectWholeNumber("42LL");
    expectWholeNumber("42ll");
}

TEST(Clike_NumberVariants_DigitSeparators) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);

    auto spans1 = hl.highlight("1'000");
    size_t prevEnd = 0;
    for (const auto& s : spans1) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view("1'000").size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans1.begin(), spans1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::Number;
    }));
    CHECK(!std::any_of(spans1.begin(), spans1.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::Character;
    }));

    auto spans2 = hl.highlight("1'000'000");
    prevEnd = 0;
    for (const auto& s : spans2) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view("1'000'000").size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 9 && s.token == SyntaxToken::Number;
    }));
    CHECK(!std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::Character;
    }));

    auto spans3 = hl.highlight("0x1F'FF");
    prevEnd = 0;
    for (const auto& s : spans3) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view("0x1F'FF").size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans3.begin(), spans3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 7 && s.token == SyntaxToken::Number;
    }));
    CHECK(!std::any_of(spans3.begin(), spans3.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::Character;
    }));
}

// -----------------------------------------------------------------------------
// Prefijos de Strings/Chars Ordinarios
// -----------------------------------------------------------------------------

TEST(Clike_OrdinaryStringPrefixes) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);

    std::string l1 = "u8\"x\"";
    auto spansU8 = hl.highlight(l1);
    size_t prevEnd = 0;
    for (const auto& s : spansU8) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spansU8.begin(), spansU8.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::String;
    }));

    std::string l2 = "u\"x\"";
    auto spansu = hl.highlight(l2);
    prevEnd = 0;
    for (const auto& s : spansu) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spansu.begin(), spansu.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::String;
    }));

    std::string l3 = "U\"x\"";
    auto spansU = hl.highlight(l3);
    prevEnd = 0;
    for (const auto& s : spansU) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l3).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spansU.begin(), spansU.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::String;
    }));

    std::string l4 = "L\"x\"";
    auto spansL = hl.highlight(l4);
    prevEnd = 0;
    for (const auto& s : spansL) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l4).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spansL.begin(), spansL.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::String;
    }));
}

TEST(Clike_CharacterLiteralPrefixes) {
    SyntaxHighlighter hl;
    hl.setLanguage(SyntaxLanguage::Cpp);

    std::string l1 = "u'x'";
    auto spansu = hl.highlight(l1);
    size_t prevEnd = 0;
    for (const auto& s : spansu) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spansu.begin(), spansu.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Character;
    }));

    std::string l2 = "U'x'";
    auto spansU = hl.highlight(l2);
    prevEnd = 0;
    for (const auto& s : spansU) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spansU.begin(), spansU.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Character;
    }));

    std::string l3 = "L'x'";
    auto spansL = hl.highlight(l3);
    prevEnd = 0;
    for (const auto& s : spansL) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l3).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spansL.begin(), spansL.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::Character;
    }));
}

TEST(Clike_PrefixedStringDoesNotSwallowFollowingCode) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "L\"x\" int y;";
    auto spans = hl.highlight(line);
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 4 && s.token == SyntaxToken::String;
    }));
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 5 && s.end == 8 && s.token == SyntaxToken::Type;
    }));
}

// -----------------------------------------------------------------------------
// Transiciones de Estado Límite
// -----------------------------------------------------------------------------

TEST(Clike_BlockComment_EmptyLineKeepsState) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    SyntaxState st{};
    SyntaxState out;
    
    st.inBlockComment = true;
    auto spans = hl.highlight("", st, out);
    
    CHECK(spans.empty());
    CHECK(out.inBlockComment);
}

TEST(Clike_BlockComment_CloseReopenSameLine) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    SyntaxState st{};
    SyntaxState out;
    
    st.inBlockComment = true;
    std::string line = "*/ int x; /* y */";
    auto spans = hl.highlight(line, st, out);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 2 && s.token == SyntaxToken::Comment;
    }));   // Cierre previo
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 3 && s.end == 6 && s.token == SyntaxToken::Type;
    }));      // Código normal
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 10 && s.end == 17 && s.token == SyntaxToken::Comment;
    })); // Nuevo comentario
    CHECK(!out.inBlockComment);
}

TEST(Clike_RawString_WrongDelimiterDoesNotCloseEarly) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    SyntaxState st{};
    SyntaxState out;
    
    // Delimitador es "foo", cierre debe ser ")foo"". 
    // El texto contiene ")bar"", que NO cierra el raw string.
    std::string line = "R\"foo(x)bar\")foo\"";
    auto spans = hl.highlight(line, st, out);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == line.size() && s.token == SyntaxToken::String;
    }));
    CHECK(!out.inRawString);
    CHECK(out.rawDelimLen == 0);
}

// -----------------------------------------------------------------------------
// Interacciones Cruzadas
// -----------------------------------------------------------------------------

TEST(Clike_MarkersInsideStringAreNotTokens) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "const char* url = \"http://example.com/*x*/\";";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::String && line.substr(s.begin, s.end - s.begin) == "\"http://example.com/*x*/\"";
    }));
    for (const auto& s : spans) {
        CHECK(s.token != SyntaxToken::Comment);
        CHECK(s.token != SyntaxToken::Preprocessor);
    }
}

TEST(Clike_StringMarkersInsideLineCommentAreNotStrings) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "// \"esto no abre un string\"";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::Comment && line.substr(s.begin, s.end - s.begin) == line;
    }));
    for (const auto& s : spans) {
        CHECK(s.token != SyntaxToken::String);
        CHECK(s.token != SyntaxToken::Character);
    }
}

TEST(Clike_PreprocessorMarkersInsideStringAreNotPreprocessor) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "const char* directive = \"#include <x>\";";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::String && line.substr(s.begin, s.end - s.begin) == "\"#include <x>\"";
    }));
    for (const auto& s : spans) 
        CHECK(s.token != SyntaxToken::Preprocessor);
}

TEST(Clike_MarkersInsideRawStringAreNotTokens) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line = "auto raw = R\"(// /* #define FOO)\";";
    auto spans = hl.highlight(line);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.token == SyntaxToken::String && line.substr(s.begin, s.end - s.begin) == "R\"(// /* #define FOO)\"";
    }));
    for (const auto& s : spans) {
        CHECK(s.token != SyntaxToken::Comment);
        CHECK(s.token != SyntaxToken::Preprocessor);
    }
}

// -----------------------------------------------------------------------------
// Fortalecimiento de Assertions Existentes
// -----------------------------------------------------------------------------

TEST(Clike_RawStringOnlyCpp_Strong) {
    SyntaxHighlighter hlC; 
    hlC.setLanguage(SyntaxLanguage::C);
    
    SyntaxHighlighter hlCpp; 
    hlCpp.setLanguage(SyntaxLanguage::Cpp);
    
    std::string line1 = R"TEST(R"(hello)")TEST";
    
    // En C++: Raw string válido
    SyntaxState stCpp{}; SyntaxState outCpp;
    auto spansCpp1 = hlCpp.highlight(line1, stCpp, outCpp);
    
    size_t prevEnd = 0;
    for (const auto& s : spansCpp1) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spansCpp1.begin(), spansCpp1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == line1.size() && s.token == SyntaxToken::String;
    }));
    CHECK(!outCpp.inRawString);
    
    // En C: No es raw string. Debe degradar.
    SyntaxState stC{}; SyntaxState outC;
    auto spansC1 = hlC.highlight(line1, stC, outC);
    
    prevEnd = 0;
    for (const auto& s : spansC1) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(!outC.inRawString);
    CHECK(outC.rawDelimLen==0);
    // No debe haber un span String que cubra todo (incluyendo la R inicial como parte del string raw)
    CHECK(!std::any_of(spansC1.begin(), spansC1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == line1.size() && s.token == SyntaxToken::String;
    }));
    // Debería haber un string que empiece en la comilla (pos 1)
    CHECK(std::any_of(spansC1.begin(), spansC1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 1 && s.end == line1.size() && s.token == SyntaxToken::String;
    }));

    std::string line2 = R"TEST(u8R"(x)")TEST";
    
    // En C++: Raw string válido con prefijo
    SyntaxState stCpp2{}; SyntaxState outCpp2;
    auto spansCpp2 = hlCpp.highlight(line2, stCpp2, outCpp2);
    
    prevEnd = 0;
    for (const auto& s : spansCpp2) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spansCpp2.begin(), spansCpp2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == line2.size() && s.token == SyntaxToken::String;
    }));
    
    // En C: No raw. "u8R" es plano/ident, "(x)" es string.
    SyntaxState stC2{}; SyntaxState outC2;
    auto spansC2 = hlC.highlight(line2, stC2, outC2);
    
    prevEnd = 0;
    for (const auto& s : spansC2) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(!outC2.inRawString);
    CHECK(!std::any_of(spansC2.begin(), spansC2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == line2.size() && s.token == SyntaxToken::String;
    }));
    CHECK(std::any_of(spansC2.begin(), spansC2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 3 && s.end == line2.size() && s.token == SyntaxToken::String;
    }));  // Empieza en la comilla tras u8R
}

TEST(Clike_RawStringInvalidDelim_Strong) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    auto checkValidRaw = [&](std::string line){
        SyntaxState st{}; 
        SyntaxState out;
        auto spans = hl.highlight(line, st, out);
        
        size_t prevEnd = 0;
        for (const auto& s : spans) {
            CHECK(s.begin < s.end);
            CHECK(s.end <= std::string_view(line).size());
            // Asumimos contrato de no solapamiento y orden
            CHECK(s.begin >= prevEnd);
            prevEnd = s.end;
        }
        CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
            return s.begin == 0 && s.end == line.size() && s.token == SyntaxToken::String;
        }));
        CHECK(!out.inRawString);
        CHECK(out.rawDelimLen == 0);
    };

    auto checkInvalidRawFallbackToString = [&](std::string line){
        SyntaxState st{}; 
        SyntaxState out;
        auto spans = hl.highlight(line, st, out);
        
        size_t prevEnd = 0;
        for (const auto& s : spans) {
            CHECK(s.begin < s.end);
            CHECK(s.end <= std::string_view(line).size());
            // Asumimos contrato de no solapamiento y orden
            CHECK(s.begin >= prevEnd);
            prevEnd = s.end;
        }
        
        // 1. No debe quedar estado raw
        CHECK(!out.inRawString);
        CHECK(out.rawDelimLen == 0);
        
        // 2. No debe ser un raw string que cubra toda la línea
        CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
            return s.begin == 0 && s.end == line.size() && s.token == SyntaxToken::String;
        }));
        
        // 3. El prefijo R no debe ser parte del string
        CHECK(!std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
            return s.begin == 0 && s.end == 1 && s.token == SyntaxToken::String;
        }));
        
        // 4. Contrato propuesto: degrada a string ordinario desde la primera comilla
        size_t quotePos = line.find('"');
        if (quotePos != std::string::npos) {
             // Buscamos un span String que empiece en la comilla
             bool foundOrdinaryString = false;
             for(const auto& s : spans) {
                 if(s.token == SyntaxToken::String && s.begin == quotePos) {
                     foundOrdinaryString = true;
                     break;
                 }
             }
             CHECK(foundOrdinaryString);
        }
    };

    checkValidRaw(R"TEST(R"(x)")TEST");
    checkValidRaw(R"TEST(R"foo(x)foo")TEST");
    checkValidRaw("R\"123(x)123\"");
    checkValidRaw("R\"(x)\"");

    std::string delim16 = "1234567890123456";
    std::string l16 = "R\"" + delim16 + "(x)" + delim16 + "\"";
    checkValidRaw(l16);

    std::string delim17 = "12345678901234567";
    std::string l17 = "R\"" + delim17 + "(x)" + delim17 + "\"";
    checkInvalidRawFallbackToString(l17);
    checkInvalidRawFallbackToString("R\"a b(x)a b\"");
    checkInvalidRawFallbackToString("R\"a)b(x)a)b\"");
    checkInvalidRawFallbackToString("R\"a\\b(x)a\\b\"");
}

TEST(Clike_Language_FromFilename) {
    CHECK(languageFromFilename("test.c")==SyntaxLanguage::C);
    CHECK(languageFromFilename("test.cpp")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("test.h")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("test.txt")==SyntaxLanguage::None);
    CHECK(languageFromFilename("")==SyntaxLanguage::None);
    CHECK(languageFromFilename("test.cc")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("test.cxx")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("test.hpp")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("test.hh")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("test.ipp")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("TEST.CPP")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("TEST.H")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("TeSt.Cc")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename(".cpp")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("foo.")==SyntaxLanguage::None);
    CHECK(languageFromFilename("foo.cpp.bak")==SyntaxLanguage::None);
    CHECK(languageFromFilename("dir.with.dot/test.cpp")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("TEST.HPP")==SyntaxLanguage::Cpp);
    CHECK(languageFromFilename("a.b/c")==SyntaxLanguage::None);
    CHECK(languageFromFilename("test.md")==SyntaxLanguage::Markdown);
    CHECK(languageFromFilename("test.markdown")==SyntaxLanguage::Markdown);
    CHECK(languageFromFilename("TEST.MD")==SyntaxLanguage::Markdown);
    CHECK(languageFromFilename("README")==SyntaxLanguage::None);
}

// -----------------------------------------------------------------------------
// Inyección tardía del renderer
// -----------------------------------------------------------------------------

// crea dos editores con el mismo documento pero con distinto momento de inyección del renderer
TEST(Clike_fase_c_late_setRenderer_matches_early_renderer_highlight) {
    auto makeDoc = [](Editor& ed) {
        ed.getActiveBufferForTesting().document.restore(
            {"int main() {", "  int x = 1;", "  return x;", "}"});
        ed.getActiveBufferForTesting().filename = "t.cpp";
        ed.resize(24, 80);
    };

    auto checkHighlight = [](Editor& ed) {
        SyntaxHighlighter hl;
        hl.setLanguage(SyntaxLanguage::Cpp);
        auto& doc = ed.getActiveBufferForTesting().document;

        // línea 0: "int main() {"  ->  int es Type en [0,3)
        auto s0 = hl.highlight(doc.lineAt(0));
        CHECK(std::any_of(s0.begin(), s0.end(), [&](const SyntaxSpan& s) {
            return s.begin == 0 && s.end == 3 && s.token == SyntaxToken::Type;
        }));

        // línea 1: "  int x = 1;"  ->  int es Type en [2,5), 1 es Number en [9,10)
        auto s1 = hl.highlight(doc.lineAt(1));
        CHECK(std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
            return s.begin == 2 && s.end == 5 && s.token == SyntaxToken::Type;
        }));
        CHECK(std::any_of(s1.begin(), s1.end(), [&](const SyntaxSpan& s) {
            return s.begin == 10 && s.end == 11 && s.token == SyntaxToken::Number;
        }));

        // línea 2: "  return x;"  ->  return es Keyword en [2,8)
        auto s2 = hl.highlight(doc.lineAt(2));
        CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
            return s.begin == 2 && s.end == 8 && s.token == SyntaxToken::Keyword;
        }));
    };

    // editor 1

    Editor early;
    CaptureSink ref;
    
    early.setRenderer(makeTtyTestRenderer());
    makeDoc(early);
    early.setSink(ref);
    early.renderFrame();
    CHECK(!ref.data.empty());
    
    checkHighlight(early);
    
    // editor 2

    Editor late;
    CaptureSink nullCap, got;
    
    makeDoc(late);
    late.setSink(nullCap);
    late.renderFrame();          // con Null: corre scroll/brackets pero no pinta
    CHECK(nullCap.data.empty());
    
    late.setRenderer(makeTtyTestRenderer());  // tardío (tests; main usa el ctor)
    late.setSink(got);
    late.renderFrame();
    CHECK_EQ(got.data, ref.data);
    
    checkHighlight(late);
}

// -----------------------------------------------------------------------------
// multilínea
// -----------------------------------------------------------------------------

TEST(Clike_BlockCommentMultiLine_State) {
    SyntaxHighlighter hl; 
    SyntaxState st{};
    SyntaxState out;
    
    hl.setLanguage(SyntaxLanguage::Cpp);
    st.inBlockComment=false;
    
    // fila 1
    std::string l1 = "/* start";
    auto spans1 = hl.highlight(l1, st, out); 
    st=out;
    
    size_t prevEnd = 0;
    for (const auto& s : spans1) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans1.begin(), spans1.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::Comment;
    }));
    CHECK(st.inBlockComment);
    
    // fila 2
    std::string l2 = " middle ";
    auto spans2 = hl.highlight(l2, st, out); 
    st=out;
    
    prevEnd = 0;
    for (const auto& s : spans2) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 8 && s.token == SyntaxToken::Comment;
    }));
    CHECK(st.inBlockComment);
    
    // fila 3
    std::string l3 = " end */ int x;";
    auto spans3 = hl.highlight(l3, st, out); 
    st=out;
    
    prevEnd = 0;
    for (const auto& s : spans3) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l3).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans3.begin(), spans3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 7 && s.token == SyntaxToken::Comment;
    }));
    CHECK(!st.inBlockComment);
    CHECK(std::any_of(spans3.begin(), spans3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 8 && s.end == 11 && s.token == SyntaxToken::Type;
    }));
}

TEST(Clike_Preprocessor_Miltiline_AfterBlockComment) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    
    // fila 1
    std::string line1 = "/* comment";
    auto spans = hl.highlight(line1);
    
    size_t prevEnd = 0;
    for (const auto& s : spans) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans.begin(), spans.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == line1.size() && s.token == SyntaxToken::Comment;
    }));
    
    SyntaxState st{};
    SyntaxState out;
    st.inBlockComment=true;
    
    // fila 2
    std::string line2 = " still */ #define BAR";
    auto spans2 = hl.highlight(line2, st, out);
    
    prevEnd = 0;
    for (const auto& s : spans2) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 9 && s.token == SyntaxToken::Comment;
    }));
    CHECK(std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 10 && s.end == 17 && s.token == SyntaxToken::Preprocessor;
    }));
}

TEST(Clike_RawStringMultiline) {
    SyntaxHighlighter hl; 
    hl.setLanguage(SyntaxLanguage::Cpp);
    SyntaxState st{}; 
    SyntaxState out;
    
    // fila 1
    std::string l1 = "auto s = R\"foo(";
    auto s1 = hl.highlight(l1, st, out); 
    st=out;
    
    size_t prevEnd = 0;
    for (const auto& s : s1) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l1).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(st.inRawString);
    CHECK(std::string_view(st.rawDelim, st.rawDelimLen)=="foo");
    
    // fila 2
    std::string l2 = "still raw";
    auto s2 = hl.highlight(l2, st, out); 
    st=out;
    
    prevEnd = 0;
    for (const auto& s : s2) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(s2.begin(), s2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == l2.size() && s.token == SyntaxToken::String;
    }));
    CHECK(st.inRawString);
    
    // fila 3
    std::string l3 = ")foo\"; int x=1;";
    auto s3 = hl.highlight(l3, st, out); 
    st=out;
    
    prevEnd = 0;
    for (const auto& s : s3) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(l3).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(!st.inRawString);
    CHECK(st.rawDelimLen==0);
    CHECK(std::string_view(st.rawDelim, st.rawDelimLen).empty());
    CHECK(std::any_of(s3.begin(), s3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == 5 && s.token == SyntaxToken::String;
    }));
    CHECK(std::any_of(s3.begin(), s3.end(), [&](const SyntaxSpan& s) {
        return s.begin == 7 && s.end == 10 && s.token == SyntaxToken::Type;
    }));
}

TEST(Clike_RawString_UnclosedAtEofPreservesState) {
    SyntaxHighlighter hl; hl.setLanguage(SyntaxLanguage::Cpp);
    SyntaxState st{};
    SyntaxState out;

    std::string line1 = "R\"foo(";
    auto spans1 = hl.highlight(line1, st, out);
    st = out;
    
    CHECK(st.inRawString);
    CHECK(std::string_view(st.rawDelim, st.rawDelimLen) == "foo");

    std::string line2 = "still raw";
    auto spans2 = hl.highlight(line2, st, out);
    st = out;
    
    size_t prevEnd = 0;
    for (const auto& s : spans2) {
        CHECK(s.begin < s.end);
        CHECK(s.end <= std::string_view(line2).size());
        // Asumimos contrato de no solapamiento y orden
        CHECK(s.begin >= prevEnd);
        prevEnd = s.end;
    }
    CHECK(std::any_of(spans2.begin(), spans2.end(), [&](const SyntaxSpan& s) {
        return s.begin == 0 && s.end == line2.size() && s.token == SyntaxToken::String;
    }));
    CHECK(st.inRawString);
    CHECK(st.rawDelimLen == 3);
}

// -----------------------------------------------------------------------------
// Integración con SyntaxCache
// -----------------------------------------------------------------------------

TEST(Clike_syntax_cache_two_dirty_regions_partial_ensure) {
    Document doc;
    doc.restore(makeCodeLines(200));

    SyntaxCache c;
    c.setLanguage(SyntaxLanguage::Cpp);
    c.ensureValid(doc, 200);

    // Dos regiones dirty separadas.
    doc.insertText(5, 0, "/* ");
    c.markDirty(5);

    doc.insertText(100, 0, "*/");
    c.markDirty(100);

    c.ensureValid(doc, 200);

    SyntaxCache fresh;
    fresh.setLanguage(SyntaxLanguage::Cpp);
    fresh.ensureValid(doc, 200);

    for (int l = 0; l < 200; ++l) {
        CHECK(c.stateBefore(l) == fresh.stateBefore(l));
        CHECK(std::equal(c.spansFor(l).begin(), c.spansFor(l).end(),
                                   fresh.spansFor(l).begin(), fresh.spansFor(l).end(),
                                   [](const SyntaxSpan& x, const SyntaxSpan& y) {
                                       return x.begin == y.begin && x.end == y.end && x.token == y.token;
                                   }));
    }
}

TEST(Clike_syntax_cache_dirty_regions_partial_ensure) {
    Document doc;
    doc.restore(makeCodeLines(200));

    SyntaxCache c;
    c.setLanguage(SyntaxLanguage::Cpp);
    // cache caliente
    c.ensureValid(doc, 200);

    // neutra: no cambia el estado propagado
    doc.insertText(5, 0, "x");      
    c.markDirty(5);
    
    // abre comentario: cambia before_[101+]
    doc.insertText(100, 0, "/* ");  
    c.markDirty(100);

    // no llega a la segunda edición
    c.ensureValid(doc, 30);
    CHECK(!c.stateBefore(101).inBlockComment);
    
    c.ensureValid(doc, 200);
    CHECK(c.stateBefore(101).inBlockComment);
}

TEST(Clike_syntax_cache_partial_without_convergence_stays_dirty) {
    Document doc;
    doc.restore({
        "int a = 1;",
        "int b = 2;",
        "int c = 3;",
        "int d = 4;",
        "int e = 5;",
        "int f = 6;",
    });

    SyntaxCache c;
    c.setLanguage(SyntaxLanguage::Cpp);
    c.ensureValid(doc, 6);
    
    // abre bloque sin cerrar
    doc.insertText(1, 0, "/* ");
    c.markDirty(1);
    
    // parcial: solo la fila editada
    c.ensureValid(doc, 2);
    
    // como ha sido parcial el final del archivo
    // no deberia haber detectado
    CHECK(c.dirtyFrom() != INT_MAX);
    CHECK(!c.isValidThrough(6));
    
    // el rango pedido sí quedó válido.
    CHECK(c.isValidThrough(2));
    CHECK(c.stateBefore(2).inBlockComment);

    // hacemos una validacion total
    c.ensureValid(doc, 6);
    
    CHECK(c.dirtyFrom() == INT_MAX);
    CHECK(c.isValidThrough(6));
}

// creamos un documento de 2k lineas, agregamos al inicio un comentario
// y se va a ir actualizando hasta el final del archivo.
TEST(Clike_syntax_cache_block_comment_2k_viewport_budget_and_tail) {
    const int n = 2000;
    const int viewport = 40;
    
    Document doc;
    doc.restore(makeCodeLines(n));

    SyntaxCache c;
    c.setLanguage(SyntaxLanguage::Cpp);
    c.ensureValid(doc, n);

    doc.insertText(0, 0, "/* "); // comentario hasta EOF
    c.markDirty(0);

    instrument::enable(true);
    instrument::resetFrame();
    c.ensureValid(doc, viewport); // lo que necesita una tecla interactiva
    
    auto m = instrument::snapshotAndReset();
    instrument::enable(false);

    // Budget:
    CHECK(m.syntaxHighlighterCalls <= 64);
    CHECK(m.syntaxHighlighterCalls >= 1);
    
    // Viewport correcto
    CHECK(c.stateBefore(1).inBlockComment);
    CHECK(c.stateBefore(viewport).inBlockComment);
    
    bool tailSpanComment = false;
    for (auto& s : c.spansFor(viewport - 1))
        if (s.token == SyntaxToken::Comment) tailSpanComment = true;
        
    CHECK(tailSpanComment);
    
    // todavia no se detecto que el inicio del comentario va hasta el final del archivo
    CHECK(c.dirtyFrom() != INT_MAX);
    CHECK(!c.isValidThrough(n));

    // validamos hasta el final del archivo
    c.ensureValid(doc, n);
    CHECK(c.stateBefore(n - 1).inBlockComment);
    
    bool lastComment = false;
    for (auto& s : c.spansFor(n - 1))
        if (s.token == SyntaxToken::Comment) lastComment = true;
        
    CHECK(lastComment);
    CHECK(c.dirtyFrom() == INT_MAX);
}

TEST(Clike_syntax_cache_neutral_edit_converges_fast) {
    const int n = 2000;
    
    Document doc;
    doc.restore(makeCodeLines(n));

    SyntaxCache c;
    c.setLanguage(SyntaxLanguage::Cpp);
    c.ensureValid(doc, n);

    // neutra: no cambia el estado propagado
    doc.insertText(100, 0, "x"); 
    c.markDirty(100);

    instrument::enable(true);
    instrument::resetFrame();
    
    c.ensureValid(doc, n);
    auto m = instrument::snapshotAndReset();
    instrument::enable(false);

    CHECK(m.syntaxHighlighterCalls <= 4);
    CHECK(c.dirtyFrom() == INT_MAX);
    
    // verificamos que no lo marque como comentario
    CHECK(!c.stateBefore(101).inBlockComment);
}