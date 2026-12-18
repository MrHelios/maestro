#pragma once

#include <string>

#include "platform/CellPos.h"

// Vocabulario semántico de entrada (decisión 1: nombre canónico).
//
// En vez de razonar en terminos de "teclas", el Engine razona en
// terminos de EVENTOS. Esto hace que Editor sea completamente
// reutilizable: podria alimentarse desde un teclado real, desde un
// test automatizado, desde una macro grabada, etc.
// Diseño: InputEvent transporta un único InputEventType, sin campo "shift".
// Desde v0.5 la selección se activa con la letra 's' en modo Navegación
// (un InsertChar que el Editor interpreta), no con un evento propio ni
// con modificador Shift. No existe InputEventType::Select; Prefix (Ctrl+K) y
// Save (Ctrl+S) modelan el guardado con prefijo.
//
// Regla arquitectónica InputEvent/CommandMap:
//   InputEvent = representación semántica de entrada (lo producen los
//     keymaps TTY/GUI, lo consume el handling semántico del Editor).
//   CommandMap = traducción de intención/comando a acción de aplicación.
//   El teclado siempre pasa por InputEvent; un botón GUI llama a
//   Editor::executeCommand(nombre) sin sintetizar Prefix ni teclas.
enum class InputEventType {
    None,
    InsertChar,
    InsertNewline,
    MoveLeft,
    MoveRight,
    MoveUp,
    MoveDown,
    MoveHome,
    MoveEnd,
    // RePag / AvPag (Page Up / Page Down): el viewport se desplaza una
    // pagina y el cursor la misma cantidad, conservando su posicion
    // relativa dentro del viewport. Trabajan en Navegacion, Interaccion
    // (movimiento libre) y Seleccion (extienden la seleccion como una
    // flecha). Se ignoran durante el prefijo 'a'.
    PageUp,
    PageDown,
    Backspace,
    Delete,
    Undo,
    Redo,
    Quit,
    // Ctrl+K: entra en "modo prefijo"; el siguiente evento decide
    // (Ctrl+S guarda, Ctrl+Q sale, cualquier otra cosa lo cancela).
    // Evento solo-TTY: la GUI nunca lo produce (usa CommandMap directo).
    Prefix,
    // Ctrl+S: guardar. Solo tiene efecto tras el prefijo (Ctrl+K); fuera
    // de el se ignora. La entrada a seleccion ya NO es por Ctrl+S: desde
    // v0.5 se hace con la letra 's' dentro del modo Navegacion.
    Save,
    // Ctrl+Shift+S (GUI): guardar como DIRECTO, sin prefijo. El handling
    // semántico del Editor lo traduce a `buffer.guardar.como` (el mismo
    // comando que Ctrl+K Ctrl+S y que el botón GUI), sin sintetizar
    // secuencias de teclas TTY ni pasar por Prefix. Solo lo produce el
    // keymap GUI (el TTY no distingue Shift en los bytes de control);
    // en TTY este evento nunca llega. Dentro del prefijo equivale a Save;
    // en el explorador SaveAs confirma igual que Save.
    SaveAs,
    // Ctrl+K Ctrl+W: cerrar el buffer activo aunque tenga cambios sin
    // guardar (se descartan). El TTY lo produce como byte de control 23
    // (Ctrl+W) tras el prefijo; la GUI como Ctrl+W. Solo tiene efecto en
    // State::Prefix; fuera de el se ignora como cualquier otra tecla.
    ForceCloseBuffer,
    // Ctrl+Z: pedir suspensión (job control, como vim). El Editor solo
    // marca la petición (vale en cualquier modo, incluidos los modales);
    // el loop de plataforma la consume y se auto-envía SIGTSTP, cuyos
    // handlers ya restauran/recomponen la terminal. Evento solo-TTY: la
    // GUI nunca lo produce (no hay job control que suspender).
    Suspend,
    // ESC suelto (no seguido de una secuencia de flecha/Home/...).
    // Tipico uso: cancelar la seleccion activa o salir de Interaccion.
    Escape,
    // Rueda del mouse. Mueve exclusivamente el viewport (±3 lineas) sin
    // cambiar la posicion del cursor. No reutiliza navegacion de cursor
    // (MoveUp/Down/PageUp) y debe mantener cursor quieto. Clampeado en
    // BOF/EOF (top en [0, maxTop]), no configurable por ahora. Valido en
    // Navegacion/Interaccion/Seleccion (solo viewport, sin extender
    // seleccion); en FileBrowser/BufferSelector mueve indice y en
    // Busqueda se ignora (no rompe el modo).
    ScrollUp,
    ScrollDown,
    // Click izquierdo (press SGR `...M`). Botones medio/derecho y motion
    // se traducen a None. La celda va en `cell` (0-based), nunca en `text`.
    // En los modos lista (BufferSelector / FileBrowser / SaveAsFileBrowser)
    // el click mueve el cursor de la lista o activa la entrada ya
    // seleccionada (misma accion que Enter; en SaveAs nunca abre archivos).
    MousePress,
    // Arrastre con boton izquierdo (SGR Cb=32 + 'M', con ?1002h). Solo se
    // emite mientras un press previo lo armo (mouseGestureActive_); el Editor
    // lo usa para iniciar/extender la seleccion (1 linea / 1 celda por
    // evento, con autoscroll en bordes). Coordenadas igual que MousePress.
    MouseDrag,
    // Release del boton izquierdo (SGR Cb=3 + 'm'). Cierra el gesto:
    // sin drag previo aplica la conducta de click simple; con drag previo
    // permanece en Seleccion. No cambia el modo por si solo.
    MouseRelease,
    // Resize de ventana (SIGWINCH traducido por el loop TTY, o tamaño
    // enviado por la GUI). Payload AUTÓNOMO en resizeRows/resizeCols:
    // el Editor lo aplica tal cual (resize(rows, cols)) sin
    // consultar ningún backend ni provider.
    Resize,
    Copy,
    Cut,
    Paste,
    // Tab / Shift+Tab (GUI): indentar / desindentar. El Editor aplica la
    // misma accion que '}' / '{' segun el modo: linea actual en Navegacion
    // y rango en Seleccion. Solo los produce el keymap GUI; Tab sigue sin
    // enlace en TTY.
    Indent,
    Unindent,
};

// Botón físico del mouse (lo que SGR distingue en Cb).
enum class MouseButton { Left, Middle, Right, None };

struct InputEvent {
    InputEventType type = InputEventType::None;
    MouseButton button = MouseButton::None;
    // Texto a insertar (solo relevante para InsertChar). Guarda los
    // BYTES UTF-8 de un solo caracter: un ASCII (1 byte) o un caracter
    // multibyte (2-4 bytes, p.ej. "á", "ñ", "—", "😀"). Asi el Editor
    // recibee el caracter completo, no byte por byte.
    std::string text;
    // Celda del evento, solo válida si type == MousePress, MouseDrag o
    // MouseRelease. Dominio neutro 0-based (CellPos): el decoder TTY
    // convierte SGR restando 1; el código común nunca ve 1-based.
    // Para cualquier otro type conserva el default inválido CellPos{-1,-1}
    // (valid() == false): no usar `cell` salvo en eventos de mouse.
    CellPos cell;
    // Tamaño nuevo, solo válido si type == Resize.
    int resizeCols = 0;
    int resizeRows = 0;
    // Nota: desde v0.3 no hay campo "shift". La seleccion no depende del
    // modificador Shift (que cada terminal emite de forma distinta); la
    // entrada a seleccion se hace con la letra 's' en modo Navegacion.
};
