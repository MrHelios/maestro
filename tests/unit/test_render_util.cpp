// Tests de los helpers puros de RenderUtil.h: splitStatusPath (composición
// nombre/ruta del StatusBar de las vistas de lista) y el colapso de HOME.
// Regresión: con la ruta igual a HOME el ~ se perdía si se dividía antes de
// colapsar ("alice - /home" en vez de "~").

#include <cstdlib>
#include <string>

#include "test_framework.h"
#include "rendering/RenderUtil.h"

namespace {

// Fija HOME durante el test y restaura el valor anterior al salir (aunque
// falle una aserción). Mismo patrón que el guard de SDL en test_gui_revision.
struct HomeGuard {
    std::string prev;
    bool hadPrev = false;
    explicit HomeGuard(const std::string& home) {
        if (const char* p = std::getenv("HOME")) {
            prev = p;
            hadPrev = true;
        }
        ::setenv("HOME", home.c_str(), 1);
    }
    ~HomeGuard() {
        if (hadPrev)
            ::setenv("HOME", prev.c_str(), 1);
        else
            ::unsetenv("HOME");
    }
};

// Comprueba el par {nombre, ruta} devuelto por splitStatusPath.
void checkSplit(const std::string& path, const std::string& name,
                const std::string& dir) {
    const auto split = chrome::splitStatusPath(path);
    CHECK_EQ(split.first, name);
    CHECK_EQ(split.second, dir);
}

}  // namespace

// Ruta exactamente igual a HOME: se colapsa a "~" y no hay padre que mostrar.
// Antes: baseName("/home/alice") = "alice", dir = "/home" -> "alice - /home".
TEST(renderutil_split_home_exact_keeps_tilde) {
    HomeGuard home("/home/alice");
    checkSplit("/home/alice", "~", "");
}

// Subdirectorio directo de HOME: nombre = último componente, ruta = "~".
TEST(renderutil_split_home_subdir) {
    HomeGuard home("/home/alice");
    checkSplit("/home/alice/proyecto", "proyecto", "~");
}

// Subdirectorio más profundo: ruta colapsada con ~ y padre relativo a ella.
TEST(renderutil_split_home_deeper) {
    HomeGuard home("/home/alice");
    checkSplit("/home/alice/proyecto/sub", "sub", "~/proyecto");
}

// Ruta fuera de HOME: sin colapso; nombre = último componente, ruta = padre.
TEST(renderutil_split_outside_home) {
    HomeGuard home("/home/alice");
    checkSplit("/etc/hosts", "hosts", "/etc");
    // Prefijo parecido pero no dentro de HOME (sin separador): no colapsa.
    checkSplit("/home/alice2/x", "x", "/home/alice2");
}

// Raíz "/" y ruta vacía: sin componente que mostrar, nombre "/" y sin ruta.
TEST(renderutil_split_root_and_empty) {
    HomeGuard home("/home/alice");
    checkSplit("/", "/", "");
    checkSplit("", "/", "");
}

// Sin HOME en el entorno: la ruta queda intacta (solo se divide).
TEST(renderutil_split_without_home) {
    const char* prev = std::getenv("HOME");
    const std::string prevCopy = prev ? prev : "";
    const bool hadPrev = prev != nullptr;
    ::unsetenv("HOME");
    checkSplit("/home/alice", "alice", "/home");
    checkSplit("/home/alice/proyecto", "proyecto", "/home/alice");
    if (hadPrev)
        ::setenv("HOME", prevCopy.c_str(), 1);
    else
        ::unsetenv("HOME");
}
