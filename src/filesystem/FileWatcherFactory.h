#pragma once

#include <memory>

#include "filesystem/FileWatcher.h"

// Crea watchers sin que el editor conozca el mecanismo concreto de vigilancia.

// Crea el watcher adecuado para la plataforma.
std::unique_ptr<FileWatcher> makeFileWatcher();

// Crea un watcher que no vigila nada.
// Útil cuando no hace falta monitoreo o en pruebas.
std::unique_ptr<FileWatcher> makeNullFileWatcher();
