#pragma once

#include "filesystem/FileWatcher.h"

// Watcher que no vigila archivos ni genera eventos.
// Mantiene la misma interfaz para poder usarlo cuando no hace falta monitoreo.
class NullFileWatcher : public FileWatcher {
public:
    // No hace nada.
    void watch(const std::string&) override {}

    // No hace nada.
    void unwatch(const std::string&) override {}

    // No utiliza ningún identificador.
    int fd() const override {
        return -1;
    }

    // No hace nada.
    void pollEvents(const std::function<void(const FileChangeEvent&)>&) override {}
};
