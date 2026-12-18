#include <string>

#include "test_framework.h"

#include "platform/clipboard/ClipboardFactory.h"
#include "filesystem/FileWatcherFactory.h"

// Clipboard y FileWatcher ??
// factories devuelven interfaces sin conocer concretos.
TEST(frontier_factories_return_interfaces) {
    auto cb = makeSystemClipboard();
    
    CHECK(cb != nullptr);
    CHECK(cb->copy("hola"));
    
    auto pasted = cb->paste();
    CHECK(pasted.has_value());
    
    auto nullCb = makeNullClipboard();
    CHECK(nullCb != nullptr);
    
    auto w = makeFileWatcher();
    CHECK(w != nullptr);
    
    auto nullW = makeNullFileWatcher();
    CHECK(nullW != nullptr);
}


