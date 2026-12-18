// Tests de integracion del Editor contra la interfaz SystemClipboard, usando FakeClipboard.
//
// El Editor depende de la interfaz abstracta SystemClipboard y lo inyecta por el constructor. 
// Estos tests ejercitan el camino de copia/pega del Editor 
// (setClipboardBlock -> clipboard_->copy, getClipboardBlock -> clipboard_->paste) 
// pero sustituyen el backend real (SDL/X11) por un FakeClipboard.

#include <cstdlib>
#include <memory>
#include <string>

#include "test_framework.h"
#include "helpers/FakeClipboard.h"

#include "platform/InputEvent.h"  // usa InputEvent comun
#include "platform/clipboard/SystemClipboard.h"

#define private public
#include "app/Editor.h"
#undef private

TEST(editor_clipboard_copy_paste_simple) {
    FakeClipboard::resetGlobal();
    InputEvent e;

    auto fc = std::make_unique<FakeClipboard>();
    FakeClipboard* raw = fc.get();
    Editor ed(std::move(fc));

    if (ed.state_ != State::Interaccion) {
        if (ed.state_ == State::Seleccion) {
            e.type = InputEventType::Escape;
            ed.handleEvent(e);
        }
        e.type = InputEventType::InsertChar;
        e.text = "i";
        ed.handleEvent(e);
    }
    for (unsigned char c : std::string("hola")) {
        e.type = InputEventType::InsertChar;
        e.text = std::string(1, (char)c);
        ed.handleEvent(e);
    }
    e.type = InputEventType::Escape;
    ed.handleEvent(e);
    e.type = InputEventType::MoveHome;
    ed.handleEvent(e);
    e.type = InputEventType::InsertChar;
    e.text = "s";
    ed.handleEvent(e);
    e.type = InputEventType::MoveRight;
    ed.handleEvent(e);
    e.type = InputEventType::MoveRight;
    ed.handleEvent(e);
    e.type = InputEventType::InsertChar;
    e.text = "c";
    ed.handleEvent(e);
    CHECK_EQ(raw->paste().value(), "ho");
    CHECK(!ed.hasSelection());

    e.type = InputEventType::MoveEnd;
    ed.handleEvent(e);
    e.type = InputEventType::InsertChar;
    e.text = "p";
    ed.handleEvent(e);
    CHECK_EQ(ed.active().document.lineAt(0), "holaho");
}

TEST(editor_clipboard_paste_empty) {
    FakeClipboard::resetGlobal();
    InputEvent e;
    auto fc = std::make_unique<FakeClipboard>();
    Editor ed(std::move(fc));

    if (ed.state_ != State::Interaccion) {
        if (ed.state_ == State::Seleccion) {
            e.type = InputEventType::Escape;
            ed.handleEvent(e);
        }
        e.type = InputEventType::InsertChar;
        e.text = "i";
        ed.handleEvent(e);
    }
    for (unsigned char c : std::string("abc")) {
        e.type = InputEventType::InsertChar;
        e.text = std::string(1, (char)c);
        ed.handleEvent(e);
    }
    e.type = InputEventType::Escape;
    ed.handleEvent(e);

    size_t undoBefore = ed.active().undoStack.size();
    e.type = InputEventType::InsertChar;
    e.text = "p";
    ed.handleEvent(e);
    CHECK_EQ(ed.active().undoStack.size(), undoBefore);
    CHECK_EQ(ed.active().document.lineAt(0), "abc");
}

TEST(editor_clipboard_utf8) {
    FakeClipboard::resetGlobal();
    InputEvent e;
    auto fc = std::make_unique<FakeClipboard>();
    Editor ed(std::move(fc));

    ed.active().document.restore({std::string("caf\xC3\xA9")});
    ed.active().cursor.col = 0;
    e.type = InputEventType::MoveHome;
    ed.handleEvent(e);

    e.type = InputEventType::InsertChar;
    e.text = "s";
    ed.handleEvent(e);
    e.type = InputEventType::MoveEnd;
    ed.handleEvent(e);

    e.type = InputEventType::InsertChar;
    e.text = "c";
    ed.handleEvent(e);
    e.type = InputEventType::MoveEnd;
    ed.handleEvent(e);

    e.type = InputEventType::InsertChar;
    e.text = "p";
    ed.handleEvent(e);
    CHECK_EQ(ed.active().document.lineAt(0), std::string("caf\xC3\xA9")+std::string("caf\xC3\xA9"));
}

TEST(editor_clipboard_multiline) {
    FakeClipboard::resetGlobal();
    InputEvent e;
    auto fc = std::make_unique<FakeClipboard>();
    Editor ed(std::move(fc));

    ed.active().document.restore({"linea 1", "linea 2", "linea 3"});
    ed.active().cursor.line = 0; 
    ed.active().cursor.col = 0;
    e.type = InputEventType::MoveHome;
    ed.handleEvent(e);

    e.type = InputEventType::InsertChar;
    e.text = "s";
    ed.handleEvent(e);
    e.type = InputEventType::MoveEnd;
    ed.handleEvent(e);
    e.type = InputEventType::MoveDown;
    ed.handleEvent(e);
    e.type = InputEventType::MoveDown;
    ed.handleEvent(e);
    e.type = InputEventType::InsertChar;
    e.text = "c";
    ed.handleEvent(e);

    auto block = ed.getClipboardBlock();
    CHECK(block == (std::vector<std::string>{"linea 1","linea 2","linea 3"}));

    ed.active().document.restore({"X"});
    ed.active().cursor.line = 0; 
    ed.active().cursor.col = 1;
    e.type = InputEventType::InsertChar;
    e.text = "p";
    ed.handleEvent(e);
    CHECK(ed.active().document.snapshot() == (std::vector<std::string>{"Xlinea 1","linea 2","linea 3"}));
}

TEST(editor_clipboard_cut_failure_aborts) {
    FakeClipboard::resetGlobal();
    InputEvent e;
    auto fc = std::make_unique<FakeClipboard>();
    FakeClipboard* raw = fc.get();
    Editor ed(std::move(fc));

    if (ed.state_ != State::Interaccion) {
        if (ed.state_ == State::Seleccion) {
            e.type = InputEventType::Escape;
            ed.handleEvent(e);
        }
        e.type = InputEventType::InsertChar;
        e.text = "i";
        ed.handleEvent(e);
    }
    for (unsigned char c : std::string("hola")) {
        e.type = InputEventType::InsertChar;
        e.text = std::string(1, (char)c);
        ed.handleEvent(e);
    }

    e.type = InputEventType::Escape;
    ed.handleEvent(e);
    e.type = InputEventType::MoveHome;
    ed.handleEvent(e);

    e.type = InputEventType::InsertChar;
    e.text = "s";
    ed.handleEvent(e);
    e.type = InputEventType::MoveRight;
    ed.handleEvent(e);
    e.type = InputEventType::MoveRight;
    ed.handleEvent(e);
    raw->setFailCopy(true);
    size_t undoBefore = ed.active().undoStack.size();
    e.type = InputEventType::InsertChar;
    e.text = "x";
    ed.handleEvent(e);
    CHECK_EQ(ed.active().document.lineAt(0), "hola");
    CHECK_EQ(ed.active().undoStack.size(), undoBefore);
    CHECK(ed.hasSelection());
}

TEST(editor_clipboard_ownsClipboard) {
    FakeClipboard::resetGlobal();
    InputEvent e;
    auto fc = std::make_unique<FakeClipboard>();
    FakeClipboard* raw = fc.get();
    Editor ed(std::move(fc));

    CHECK(!raw->ownsClipboard());
    if (ed.state_ != State::Interaccion) {
        if (ed.state_ == State::Seleccion) {
            e.type = InputEventType::Escape;
            ed.handleEvent(e);
        }
        e.type = InputEventType::InsertChar;
        e.text = "i";
        ed.handleEvent(e);
    }
    for (unsigned char c : std::string("ab")) {
        e.type = InputEventType::InsertChar;
        e.text = std::string(1, (char)c);
        ed.handleEvent(e);
    }
    e.type = InputEventType::Escape;
    ed.handleEvent(e);
    e.type = InputEventType::MoveHome;
    ed.handleEvent(e);
    e.type = InputEventType::InsertChar;
    e.text = "s";
    ed.handleEvent(e);
    e.type = InputEventType::MoveEnd;
    ed.handleEvent(e);
    e.type = InputEventType::InsertChar;
    e.text = "c";
    ed.handleEvent(e);
    CHECK(raw->ownsClipboard());

    raw->simulateExternalCopy("external");
    CHECK(!raw->ownsClipboard());

    e.type = InputEventType::MoveEnd;
    ed.handleEvent(e);
    e.type = InputEventType::InsertChar;
    e.text = "p";
    ed.handleEvent(e);
    CHECK_EQ(ed.active().document.lineAt(0), "abexternal");
}

TEST(editor_clipboard_external_is_source_of_truth) {
    FakeClipboard::resetGlobal();
    InputEvent e;
    auto fc = std::make_unique<FakeClipboard>();
    FakeClipboard* raw = fc.get();
    Editor ed(std::move(fc));

    if (ed.state_ != State::Interaccion) {
        if (ed.state_ == State::Seleccion) {
            e.type = InputEventType::Escape;
            ed.handleEvent(e);
        }
        e.type = InputEventType::InsertChar;
        e.text = "i";
        ed.handleEvent(e);
    }
    for (unsigned char c : std::string("A")) {
        e.type = InputEventType::InsertChar;
        e.text = std::string(1, (char)c);
        ed.handleEvent(e);
    }
    e.type = InputEventType::Escape;
    ed.handleEvent(e);
    e.type = InputEventType::MoveHome;
    ed.handleEvent(e);
    e.type = InputEventType::InsertChar;
    e.text = "s";
    ed.handleEvent(e);
    e.type = InputEventType::MoveEnd;
    ed.handleEvent(e);
    e.type = InputEventType::InsertChar;
    e.text = "c";
    ed.handleEvent(e);
    CHECK_EQ(raw->paste().value(), "A");

    raw->simulateExternalCopy("B");
    e.type = InputEventType::MoveEnd;
    ed.handleEvent(e);
    e.type = InputEventType::InsertChar;
    e.text = "p";
    ed.handleEvent(e);
    CHECK_EQ(ed.active().document.lineAt(0), "AB");
}
