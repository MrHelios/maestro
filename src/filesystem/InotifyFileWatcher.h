#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <queue>
#include <functional>

#include "filesystem/FileWatcher.h"

// Watcher para Linux basado en Inotify.
// Detecta cambios en archivos y directorios.
class InotifyFileWatcher : public FileWatcher {
public:
    InotifyFileWatcher();

    // Libera los recursos de vigilancia.
    ~InotifyFileWatcher() override;

    // Comienza a vigilar una ruta.
    void watch(const std::string& path) override;

    // Deja de vigilar una ruta.
    void unwatch(const std::string& path) override;

    // Identificador de la vigilancia para el loop de terminal.
    int fd() const override {
        return fd_;
    }

    // Recoge los cambios pendientes y los comunica.
    void pollEvents(const std::function<void(const FileChangeEvent&)>& cb) override;

private:
    // Datos de seguimiento de una ruta vigilada.
    struct Entry {
        std::string path;
        uint64_t gen = 0;
        bool isDir = false;
    };

    // Vigilancia interna de archivos y directorios.
    void watchFile(const std::string& path);
    void watchDir(const std::string& dir);
    void unwatchFile(const std::string& path);
    void unwatchDir(const std::string& dir);

    // Recurso que recibe los avisos de cambios.
    int fd_ = -1;

    // Contador para distinguir ciclos de vigilancia.
    uint64_t nextGen_ = 1;

    // Relación entre cada aviso y su ruta.
    std::unordered_map<int, Entry> wdToEntry_;

    // Conteo de referencias de cada aviso.
    std::unordered_map<int, std::pair<uint64_t, int>> refCount_;

    // Archivos vigilados y sus avisos asociados.
    std::unordered_map<std::string, std::pair<int, uint64_t>> fileWatches_;

    // Directorios vigilados y sus avisos asociados.
    std::unordered_map<std::string, std::pair<int, uint64_t>> dirWatches_;

    // Avisos pendientes de procesar.
    std::unordered_map<int, std::queue<uint64_t>> pending_;

    // Archivos que se están siguiendo en este momento.
    std::unordered_set<std::string> trackedFiles_;
};
