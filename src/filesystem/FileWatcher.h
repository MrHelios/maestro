#pragma once

#include <functional>
#include <string>

// Cambios que pueden detectarse en un archivo.
enum class FileChangeKind { Modified, Created, Deleted };

// Cambio detectado en un archivo.
struct FileChangeEvent {
    std::string path;
    FileChangeKind kind;
};

// Interfaz común para vigilar cambios en archivos y avisar cuando ocurren.
class FileWatcher {
public:
    // Identificador para integrar la espera de cambios al loop de terminal.
    // Los demás loops no deben depender de él.
    virtual int fd() const = 0;

    virtual ~FileWatcher() = default;

    // Comienza a vigilar una ruta.
    virtual void watch(const std::string& path) = 0;

    // Deja de vigilar una ruta.
    virtual void unwatch(const std::string& path) = 0;

    // Recoge los cambios pendientes y los comunica.
    // Permite usar el watcher sin depender de fd().
    virtual void pollEvents(const std::function<void(const FileChangeEvent&)>& cb) = 0;
};
