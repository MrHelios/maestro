#include <string>

#include "test_framework.h"
#include "helpers/FakeClipboard.h"

#include "app/Editor.h"
#include "platform/InputEvent.h"
#include "document/Document.h"

TEST(go_to_line_enter) {
    Editor editor;
    InputEvent e;
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    editor.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    editor.processEventForTesting(e);
    CHECK_EQ(static_cast<int>(editor.getStateForTesting()), static_cast<int>(State::IrAFila));
    CHECK_EQ(editor.getGoToLineQueryForTesting(), std::string(""));
}

TEST(go_to_line_digits) {
    Editor editor;
    InputEvent e;
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    editor.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "1";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "2";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "3";
    editor.processEventForTesting(e);
    CHECK_EQ(static_cast<int>(editor.getStateForTesting()), static_cast<int>(State::IrAFila));
    CHECK_EQ(editor.getGoToLineQueryForTesting(), std::string("123"));
}

TEST(go_to_line_invalid_chars) {
    Editor editor;
    InputEvent e;
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    editor.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "a";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "x";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "-";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = ".";
    editor.processEventForTesting(e);
    CHECK_EQ(static_cast<int>(editor.getStateForTesting()), static_cast<int>(State::IrAFila));
    CHECK_EQ(editor.getGoToLineQueryForTesting(), std::string(""));
}

TEST(go_to_line_backspace) {
    Editor editor;
    InputEvent e;
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    editor.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "1";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "2";
    editor.processEventForTesting(e);
    e.type = InputEventType::Backspace;
    editor.processEventForTesting(e);
    CHECK_EQ(static_cast<int>(editor.getStateForTesting()), static_cast<int>(State::IrAFila));
    CHECK_EQ(editor.getGoToLineQueryForTesting(), std::string("1"));
}

TEST(go_to_line_valid_50) {
    Editor editor;
    InputEvent e;
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    editor.getActiveBufferForTesting().document.restore(lines);
    Buffer& buffer = editor.getActiveBufferForTesting();
    e.type = InputEventType::InsertChar;
    e.text = "g";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "5";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "0";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertNewline;
    editor.processEventForTesting(e);
    
    CHECK_EQ(static_cast<int>(editor.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK_EQ(buffer.cursor.line, 49);
    CHECK_EQ(buffer.cursor.col, 0);
}

TEST(go_to_line_first) {
    Editor editor;
    InputEvent e;
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    editor.getActiveBufferForTesting().document.restore(lines);
    Buffer& buffer = editor.getActiveBufferForTesting();
    e.type = InputEventType::InsertChar;
    e.text = "g";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "1";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertNewline;
    editor.processEventForTesting(e);
    
    CHECK_EQ(static_cast<int>(editor.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK_EQ(buffer.cursor.line, 0);
    CHECK_EQ(buffer.cursor.col, 0);
}

TEST(go_to_line_last) {
    Editor editor;
    InputEvent e;
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    editor.getActiveBufferForTesting().document.restore(lines);
    Buffer& buffer = editor.getActiveBufferForTesting();
    e.type = InputEventType::InsertChar;
    e.text = "g";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "1";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "0";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "0";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertNewline;
    editor.processEventForTesting(e);
    
    CHECK_EQ(static_cast<int>(editor.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK_EQ(buffer.cursor.line, 99);
    CHECK_EQ(buffer.cursor.col, 0);
}

TEST(go_to_line_paste_digits) {
    FakeClipboard::resetGlobal();
    auto clipboard = std::make_unique<FakeClipboard>();
    
    clipboard->simulateExternalCopy("42");
    Editor ed(std::move(clipboard));
    InputEvent e;
    Buffer& buffer = ed.getActiveBufferForTesting();
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    ed.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    ed.processEventForTesting(e);
    e.type = InputEventType::Paste;
    ed.processEventForTesting(e);
    CHECK_EQ(ed.getGoToLineQueryForTesting(), std::string("42"));
    e.type = InputEventType::InsertNewline;
    ed.processEventForTesting(e);
    
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK_EQ(buffer.cursor.line, 41);
    CHECK_EQ(buffer.cursor.col, 0);
}

TEST(go_to_line_paste_filters_non_digits) {
    FakeClipboard::resetGlobal();
    auto clipboard = std::make_unique<FakeClipboard>();
    
    clipboard->simulateExternalCopy("línea 42");
    Editor ed(std::move(clipboard));
    InputEvent e;
    Buffer& buffer = ed.getActiveBufferForTesting();
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    ed.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    ed.processEventForTesting(e);
    e.type = InputEventType::Paste;
    ed.processEventForTesting(e);
    CHECK_EQ(ed.getGoToLineQueryForTesting(), std::string("42"));
    e.type = InputEventType::InsertNewline;
    ed.processEventForTesting(e);
    
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK_EQ(buffer.cursor.line, 41);
    CHECK_EQ(buffer.cursor.col, 0);
}

TEST(go_to_line_paste_noop_on_no_digits) {
    FakeClipboard::resetGlobal();
    auto clipboard = std::make_unique<FakeClipboard>();
    
    clipboard->simulateExternalCopy("abc");
    Editor ed(std::move(clipboard));
    InputEvent e;
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    ed.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    ed.processEventForTesting(e);
    e.type = InputEventType::Paste;
    ed.processEventForTesting(e);
    CHECK_EQ(ed.getGoToLineQueryForTesting(), std::string(""));
}

TEST(go_to_line_paste_concatenates_digits) {
    FakeClipboard::resetGlobal();
    auto clipboard = std::make_unique<FakeClipboard>();
    
    clipboard->simulateExternalCopy("1\n2");
    Editor ed(std::move(clipboard));
    InputEvent e;
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    ed.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    ed.processEventForTesting(e);
    e.type = InputEventType::Paste;
    ed.processEventForTesting(e);
    CHECK_EQ(ed.getGoToLineQueryForTesting(), std::string("12"));
}

TEST(go_to_line_zero_invalid) {
    Editor editor;
    InputEvent e;
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    editor.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "0";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertNewline;
    editor.processEventForTesting(e);
    
    CHECK_EQ(static_cast<int>(editor.getStateForTesting()), static_cast<int>(State::IrAFila));
    CHECK_EQ(editor.getGoToLineQueryForTesting(), std::string(""));
}

TEST(go_to_line_cancel) {
    Editor editor;
    InputEvent e;
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    editor.getActiveBufferForTesting().document.restore(lines);
    Buffer& buffer = editor.getActiveBufferForTesting();
    e.type = InputEventType::InsertChar;
    e.text = "g";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "4";
    editor.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "2";
    editor.processEventForTesting(e);
    e.type = InputEventType::Escape;
    editor.processEventForTesting(e);
    
    CHECK_EQ(static_cast<int>(editor.getStateForTesting()), static_cast<int>(State::Navegacion));
    CHECK_EQ(editor.getGoToLineQueryForTesting(), std::string(""));
    CHECK_EQ(buffer.cursor.line, 0);
    CHECK_EQ(buffer.cursor.col, 0);
}

TEST(go_to_line_max_limit) {
    Editor editor;
    InputEvent e;
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    editor.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    editor.processEventForTesting(e);
    for (char digit : std::string("123456789012")) {
        e.type = InputEventType::InsertChar;
        e.text = std::string(1, digit);
        editor.processEventForTesting(e);
    }
    
    CHECK_EQ(static_cast<int>(editor.getStateForTesting()), static_cast<int>(State::IrAFila));
    CHECK_EQ(editor.getGoToLineQueryForTesting(), std::string("1234567890"));
}

TEST(go_to_line_paste_after_one_digit) {
    FakeClipboard::resetGlobal();
    auto clipboard = std::make_unique<FakeClipboard>();
    
    clipboard->simulateExternalCopy("1234567890");
    Editor ed(std::move(clipboard));
    InputEvent e;
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    ed.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    ed.processEventForTesting(e);
    e.type = InputEventType::InsertChar;
    e.text = "9";
    ed.processEventForTesting(e);
    e.type = InputEventType::Paste;
    ed.processEventForTesting(e);
    
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::IrAFila));
    CHECK_EQ(ed.getGoToLineQueryForTesting(), std::string("9123456789"));
}

TEST(go_to_line_paste_after_five_digits) {
    FakeClipboard::resetGlobal();
    auto clipboard = std::make_unique<FakeClipboard>();
    
    clipboard->simulateExternalCopy("1234567890");
    Editor ed(std::move(clipboard));
    InputEvent e;
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    ed.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    ed.processEventForTesting(e);
    for (char digit : std::string("54321")) {
        e.type = InputEventType::InsertChar;
        e.text = std::string(1, digit);
        ed.processEventForTesting(e);
    }
    e.type = InputEventType::Paste;
    ed.processEventForTesting(e);
    
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::IrAFila));
    CHECK_EQ(ed.getGoToLineQueryForTesting(), std::string("5432112345"));
}

TEST(go_to_line_paste_after_ten_digits) {
    FakeClipboard::resetGlobal();
    auto clipboard = std::make_unique<FakeClipboard>();
    
    clipboard->simulateExternalCopy("1234567890");
    Editor ed(std::move(clipboard));
    InputEvent e;
    
    std::vector<std::string> lines;
    for (int i = 0; i < 100; ++i) {
        lines.push_back("Line " + std::to_string(i + 1));
    }
    ed.getActiveBufferForTesting().document.restore(lines);
    e.type = InputEventType::InsertChar;
    e.text = "g";
    ed.processEventForTesting(e);
    for (char digit : std::string("9876543210")) {
        e.type = InputEventType::InsertChar;
        e.text = std::string(1, digit);
        ed.processEventForTesting(e);
    }
    e.type = InputEventType::Paste;
    ed.processEventForTesting(e);
    
    CHECK_EQ(static_cast<int>(ed.getStateForTesting()), static_cast<int>(State::IrAFila));
    CHECK_EQ(ed.getGoToLineQueryForTesting(), std::string("9876543210"));
}
