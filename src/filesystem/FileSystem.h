#pragma once

#include <functional>
#include <optional>
#include <string>

#include "document/Document.h"

// Permite interceptar la carga de archivos para controlar o simular
// su resultado, por ejemplo durante las pruebas.

namespace filesystem {

// Función opcional que decide el resultado de cargar un archivo.
using LoadHook = std::function<std::optional<LoadResult>(const std::string&)>;

// Configura la función que intercepta las cargas.
void setLoadHook(LoadHook hook);

// Desactiva la intercepción de cargas.
void clearLoadHook();

// Consulta el resultado de cargar una ruta según la intercepción actual.
// Devuelve vacío si no hay ninguna configurada.
std::optional<LoadResult> callLoadHook(const std::string& path);

}
