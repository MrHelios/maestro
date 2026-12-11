#pragma once

#include <functional>
#include <map>
#include <string>

// Registro central de comandos nombrados.
//
// Cada comando es un nombre ("navegacion.interaccion", "buffer.nuevo", ...) ligado a un handler. 
// El Editor REGISTRA los handlers bajo esos nombres en su constructor, 
// y el despacho por modo resuelve la tecla -> nombre -> handler a traves de CommandMap. 

class CommandMap {
public:
    using Handler = std::function<void()>;

    // Registra (o reemplaza) el handler para `name`.
    void registerCommand(const std::string& name, Handler handler);

    // true si existe un comando con ese nombre.
    bool has(const std::string& name) const;

    // Ejecuta el comando. Si no existe, no-op.
    void execute(const std::string& name);

    // Devuelve los nombres de todos los comandos registrados.
    // Útil para tests que quieren verificar el catálogo sin duplicar strings.
    std::vector<std::string> registeredNames() const;

private:
    std::map<std::string, Handler> commands_;
};