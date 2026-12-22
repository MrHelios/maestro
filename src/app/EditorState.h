#pragma once

#include <array>

//   Navegacion:  (estado por defecto) 
//                No se puede escribir. Tecla 'i' entra a Interaccion (edicion), 's' a Seleccion.
//                Las flechas se mueven libremente sin iniciar seleccion.
//   Interaccion: (activo con 'i')
//                Edicion libre de texto (todo se inserta tal cual).
//                ESC vuelve a Navegacion. Antes era el comportamiento "Normal".
//   Seleccion:   (activo con 's')
//                Las flechas/Home/End extienden la seleccion; 
//                ESC o 'c'/'x' la terminan y vuelven a Navegacion.
//                Un caracter ya NO la reemplaza.
//   Prefix       (Ctrl+K) 
//                esperar el siguiente evento decide
//   BufferSelector (Ctrl+k t)
//                pantalla modal de listado de buffers.
//                Solo se aceptan ↑/↓, Enter y ESC; todo lo demas es no-op.
//   GitStatusList (Ctrl+k g)
//                pantalla modal con los archivos que git status reporta como
//                modificados (trackeados y untracked) del repo del archivo
//                activo. Mismo contrato que BufferSelector: la navegación es
//                solo ↑/↓ (la rueda del mouse equivale a las flechas, como en
//                el resto de los modales de lista), Enter abre el archivo (o
//                redirige al buffer que ya lo tenga abierto) y ESC vuelve al
//                modo anterior; todo lo demas es no-op. Si el archivo no esta
//                bajo ningun git, no se entra al modo y se avisa.
//   FileBrowser  (Ctrol+k o)
//                explorador de archivos modal tras Ctrl+K (comando)
//                Se navega desde el directorio de trabajo (cwd()).
//                Solo se aceptan ↑/↓, Enter y ESC (Ctrl+K tambien cancela).
//                Enter sobre una carpeta entra; sobre ".." sube un nivel
//                sobre un archivo lo abre (o activa el buffer existente) y sale.
//   Busqueda:    (activo con 'f')
//                activa el prompt donde el usuario puede buscar coincidencias de caracter o plaabras en el archivo
//   Ir a Fila:   (activo con 'g')
//                activa el prompt donde el usuario puede escribir a la fila que quiere ir siempre y cuando sea valida
//   SaveAsFileBrowser (Crtl+k Ctrl+s)
//                explorador de archivos modal para "Guardar como" se navega el directorio destino con ↑/↓ 
//                (Enter solo entra a carpetas, nunca abre archivos)
//                y se escribe el nombre en el input inferior; Ctrl+S guarda, ESC cancela. Modal puro.
//   Renombrar    (Ctrl+k r) 
//                prompt "Nombre del archivo:" para renombrar el archivo del buffer activo en su mismo directorio (solo
//                (solo basename, sin rutas ni creacion de directorios).
//                Enter confirma, ESC cancela a Navegacion.
//                Solo valido si el buffer ya tiene nombre; si no, se cancela solo.

enum class State {
    Navegacion,
    Interaccion,
    Seleccion,
    Prefix,
    BufferSelector,
    GitStatusList,
    FileBrowser,
    Busqueda,
    IrAFila,
    SaveAsFileBrowser,
    Renombrar,
};

constexpr auto getStateEditor() {
    return std::array{
        State::Navegacion,
        State::Interaccion,
        State::Seleccion,
        State::Prefix,
        State::BufferSelector,
        State::GitStatusList,
        State::FileBrowser,
        State::Busqueda,
        State::IrAFila,
        State::SaveAsFileBrowser,
        State::Renombrar,
    };
}