#pragma once

#include <cerrno>
#include <cstddef>
#include <unistd.h>

// Escribe una secuencia de control completa cuando el fd lo permite.
// Reintenta ante EINTR y avanza correctamente tras escrituras parciales.
// Estas secuencias son best-effort: si el fd falla, no hay una accion util
// que pueda hacer el caller (especialmente durante teardown o una señal).
// Solo llama a write(), sin stdio ni reservas, para poder usarla tambien
// desde los signal handlers de Terminal.cpp.
inline void writeTtyAllBestEffort(int fd, const char* data, std::size_t size) noexcept {
    while (size > 0) {
        const ssize_t written = ::write(fd, data, size);
        if (written > 0) {
            const auto count = static_cast<std::size_t>(written);
            data += count;
            size -= count;
            continue;
        }
        if (written < 0 && errno == EINTR) continue;
        return;
    }
}
