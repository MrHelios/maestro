# Maestro

Editor de texto modal, liviano — pensado para usarse con o sin entorno gráfico en Linux/Ubuntu X11. 
Mayoritariamente *vibecode* con supervisión del creador.

> **La idea del editor es que tenga la mayor cantidad de funcionalidades posibles pero que a su vez sea lo más liviana posible.**

## Estado actual

- **Versión:** `v0.11` (alpha)
- **Estado:** Activo
- **Plataforma:** Linux/Ubuntu X11

## Cambios: v0.11

- se implemento la gui
- ahora se puede hacer ~/.local/bin/maestro --gui
- el undo agrupa la escritura continua en corridas de caracteres no
  separadores (todo lo que no sea espacio/tab —letras, numeros y puntuacion—
  se agrupa igual): deshacer borra la corrida completa en vez de caracter por
  caracter; cada espacio/tab y cualquier interrupcion (movimiento, cambio de
  modo o de buffer) corta la corrida

## Características

- Editor modal (Navegación / Interacción / Selección / Prefijo / BufferSelector / GitStatusList / SaveAs / FileBrowser / Búsqueda)
- Multi-buffer 
- Lista de cambios de Git (`Ctrl+K g`: archivos modificados según `git status`, con acceso rápido)
- File browser
- Búsqueda incremental (`Busqueda`)
- Undo/Redo (la escritura continua se deshace por corrida de caracteres no separadores)
- UTF-8 byte-safe
- Clipboard X11

## Compilar

```bash
make
```

Genera `build/maestro`. Requiere `g++` C++17, `libX11` y `pthread`.

### Compilación con GUI

```bash
make WITH_SDL2=1              # GUI con texto (requiere libsdl2-dev y libsdl2-ttf-dev)
make WITH_SDL2=0              # Solo TTY (binario menor, sin dependencia SDL)
```

SDL_ttf es **obligatorio** para una GUI utilizable: sin texto no se ve el
documento y el editor queda ciego, así que `WITH_SDL2=1` sin
`libsdl2-ttf-dev` (o sin `libsdl2-dev`) falla el build con error explícito
que nombra el paquete faltante. `WITH_SDL2_TTF=0` no está permitido con
GUI. Además se necesita una fuente en runtime (`MAESTRO_FONT` o una del
sistema como DejaVuSansMono, ver "Selección de fuente").

**Versión mínima: SDL_ttf >= 2.0.18.** Es un requisito de compilación, no
solo una recomendación: el editor asume avance constante por celda y
desactiva el kerning al abrir la fuente (`TTF_SetFontKerning`, disponible
desde 2.0.18). Con versiones anteriores el agrupamiento de texto podría
desalinear glifos dentro de una celda, por lo que el build falla con un
`#error` que indica la versión requerida. Para comprobar la instalada:

```bash
pkg-config --modversion SDL2_ttf
```

En un binario compilado `WITH_SDL2=0`, ejecutar `./build/maestro --gui`
**no** abre ventana ni degrada en silencio: informa
`maestro: --gui requiere compilar con SDL2 (WITH_SDL2=1, falta
libsdl2-dev).` y termina con código de salida `1`.

## Ejecutar

```bash
./build/maestro
./build/maestro archivo.txt
./build/maestro /ruta/absoluta/archivo.txt
```

Si el archivo no existe se crea en memoria (guardar con `Ctrl+K s`). Las carpetas no se abren como archivo.
Wrapper opcional `./maestro` (si existe en la raíz) delega en `make`/`build/maestro`.

### Modo GUI (--gui)

```bash
./build/maestro --gui [opciones-gui] [archivo]
```

#### Ayuda

`--help` (o `-h`) funciona **en cualquier posición** de la línea de
comandos, incluso conviviendo con argumentos que serían inválidos: imprime
la ayuda y sale con código `0` sin inicializar SDL ni abrir ventana.

#### Opciones GUI

| Opción | Descripción |
|--------|-------------|
| `--font <ruta>` | Fuente TTF monoespaciada (precede a `MAESTRO_FONT` y a los candidatos del sistema; si no abre, **error terminal sin fallback**). `--font=ruta` también es válido y es la forma para rutas con guion inicial (ej. `--font=-mi-fuente.ttf`) |
| `--font-size <px>` | Píxeles lógicos base (default 16; misma altura visual en cualquier monitor). Solo dígitos decimales entre 1 y 200 |
| `--theme dark\|light` | Tema inicial (default `dark`) |
| `--no-hidpi` | Desactiva `SDL_WINDOW_ALLOW_HIGHDPI` |
| `--geometry WxH` | Coords iniciales de ventana, no píxeles físicos (ej. `1200x800`; ancho 1–3840, alto 1–2160) |

Un valor de opción que empieza con `-` se interpreta como otra opción
(por ejemplo `--font --theme` es error, no la ruta `--theme`); para esos
valores use la forma `--opt=VALOR`. Cada argumento inválido produce un
diagnóstico que nombra la opción y el valor recibido.

#### Variables de entorno y selección de fuente

Orden (única fuente de verdad, `src/rendering/gui/FontOrder.h`):

1. `--font` (CLI) — si la fuente explícita no abre: **error y salida ≠ 0,
   sin fallback** (una fuente explícita nunca cae silenciosamente a otra).
2. `MAESTRO_FONT` — si no abre: **aviso por stderr (una sola vez por
   proceso)** y se continúa con el siguiente candidato.
3. Candidatos del sistema: DejaVuSansMono, LiberationMono, NotoSansMono.
4. `$HOME/.local/share/fonts/JetBrainsMono-Regular.ttf` y
   `$HOME/.fonts/JetBrainsMono-Regular.ttf`.

`MAESTRO_FONT` vacía o sin definir usa el comportamiento predeterminado.
La fuente (cualquier origen) debe ser monoespaciada: la celda se mide con
el avance de `'M'`.

#### Otras variables de entorno

- `SDL_VIDEODRIVER` — Fuerza driver SDL (`x11`, `wayland`, `dummy` para tests)
- `MAESTRO_BRANCH_ICON` — Glifo del ícono git delante de la rama en la
  StatusBar (TTY). Default:  (U+E0A0, glifo Nerd Font; un terminal sin
  Nerd Font muestra su `.notdef`). `plain`: `├` (U+251C, box-drawing
  presente en toda fuente monoespaciada). La app no puede detectar la fuente
  del terminal, así que el fallback se declara acá. La GUI ignora esta
  variable: su fallback es de píxeles (`paintBranchIconPixels`) e
  independiente de la fuente.

#### Atajos GUI adicionales

| Tecla | Acción |
|-------|--------|
| Click izq | Posicionar cursor / Seleccionar (drag) |
| Rueda | Scroll ±3 líneas |
| Doble click | Seleccionar palabra |
| `Ctrl+K` luego `l` | Toggle tema (dark/light). Es una **secuencia**: prefijo `Ctrl+K`, seguido de `l` |

#### Tema de la barra de título

La barra de título es **client-side**: Maestro crea la ventana sin
decoraciones del WM y dibuja su propia barra (icono, título centrado y
botones minimizar/maximizar/cerrar) con los colores del tema activo. Se
actualiza con `--theme` y con `Ctrl+K l` junto con el resto de la GUI, sin
depender de que el gestor de ventanas respete `_GTK_THEME_VARIANT`.

La franja de la barra se reserva en la grilla (el contenido y el cursor IME
se desplazan debajo) y arrastrarla mueve la ventana. Los bordes y esquinas
siguen redimensionando. En X11/XWayland se usa `SDL_SetWindowHitTest`; si el
driver devuelve `-1`, el loop implementa arrastre y redimensionado manuales
sobre los bordes de la ventana borderless. En Wayland nativo el compositor
no permite mover ni redimensionar por posición absoluta de forma fiable: los
botones funcionan, pero el arrastre/redimensionado manual puede no hacerlo.

#### Ejemplos

```bash
# Ventana 1200x800 con tema claro y fuente personalizada
./build/maestro --gui --theme light --font /usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf --geometry 1200x800 archivo.cpp

# Sin HiDPI (útil en algunos entornos Wayland/XWayland)
./build/maestro --gui --no-hidpi archivo.txt

# Ayuda en cualquier posición (salida inmediata, sin ventana)
./build/maestro --gui --help
./build/maestro --font --help
```

#### Nota Wayland: captura de mouse y arrastre fuera de la ventana

`SDL_CaptureMouse(SDL_TRUE)` se pide en cada click como best-effort, pero
en Wayland el compositor puede denegarla (devuelve `-1`). Eso es una
**limitación del entorno, no un error fatal**: el editor sigue funcionando
con la selección coherente hasta la última celda válida.

- **Con captura (X11 / Wayland que la concede):** el `motion`/`up` fuera de
  la ventana igual llega: la selección se extiende al borde + autoscroll y
  el release cierra el gesto.
- **Sin captura (Wayland que la deniega):** el `motion` de fuera no llega y
  la selección **se congela en su último borde válido dentro** (sin rangos
  espurios ni crash). El gesto se cierra por el release entregado dentro al
  re-entrar, por el release sintético de `FOCUS_LOST`, o por el oráculo del
  tick (`SDL_GetGlobalMouseState`); el autoscroll por timer puede frenar
  antes donde el driver no pueda consultar el botón al OS (los pasos por
  evento de drag no se afectan).

## Instalación

Instalación local sin privilegios de administrador (no modifica archivos fuera del home del usuario):

```bash
make install      # modo normal
make install-opt  # modo optimizado (-O2, compila en build-opt/)
```

* Compila Maestro si es necesario.
* Crea `~/.local/bin` si no existe.
* Instala el ejecutable en `~/.local/bin/maestro` con permisos de ejecución.
* `make install-opt` compila con `-O2` en un directorio propio (`build-opt/`) para no mezclar objetos y deja ese binario en `~/.local/bin/maestro`.
* No requiere `sudo` ni escribe en `/usr/bin` o `/usr/local/bin`.

Ejecución tras instalar (agregar `~/.local/bin` al `PATH` si se desea invocarlo como `maestro`):

```bash
~/.local/bin/maestro
~/.local/bin/maestro archivo.txt
```

## Desinstalación

```bash
make uninstall
```

Elimina únicamente `~/.local/bin/maestro` y conserva `~/.local/bin` para no afectar otros binarios del usuario.

## Tests

```bash
make test            # suite completa
make test-sanitize   # con ASan+UBSan (lento, varios minutos)
```

Runner imprime cada caso y resumen `N tests, M failure(s)`; exit 0 solo si todo pasa.

## Modos

| Modo                  | Entrada                       | Descripción
---------------------------------------------------------------------------------------------------------------------------------------------
| **Navegación**        | por defecto                   | No se escribe. Comandos `i`/`s`/`j`/`k`/`c`/`x`/`p`. Flechas mueven sin seleccionar
| **Interacción**       | `i` en Navegación             | Edición libre, todo inserta. `Esc` vuelve a Navegación
| **Selección**         | `s` en Navegación             | Flechas/`j`/`k`/RePag/AvPag extienden selección (anchor fijo). `c`/`x`/`Esc` salen
| **Prefijo**           | `Ctrl+K`                      | Siguiente tecla decide: `s` guardar, `Ctrl+S` guardar en otra ubicación, `q` salir verificando guardado, `Ctrl+Q` salir forzado, `n`/`t`/`w`/`o`/`g`/`Ctrl+W` buffers/archivos/git (Ctrl+W cierra descartando cambios)
| **BufferSelector**    | `Ctrl+K t`                    | Lista modal de buffers (`↑`/`↓`, `Enter`, `Esc`, `w`/`Ctrl+W` cierran el buffer bajo el cursor)
| **GitStatusList**     | `Ctrl+K g`                    | Lista modal de los archivos con cambios según `git status` del archivo activo (trackeados y no trackeados). La navegación es solo con `↑`/`↓` (la rueda del mouse equivale a las flechas, como en el resto de los modales de lista), `Enter` abre el archivo —o redirige al buffer que ya lo tenga— y `Esc` cancela; todo lo demás es no-op. Si el archivo no está bajo ningún git, avisa y no entra al modo; un archivo eliminado del worktree avisa y no se abre. No reemplaza al multibuffer
| **SaveAs**            | `Ctrl+K s` sin nombre / `Ctrl+K Ctrl+S` | Prompt `Guardar archivo:` (`↑`/`↓`/RePag/AvPag en la lista, `Enter` guarda, `Esc` cancela; en `Ctrl+K Ctrl+S` la ruta inicial es editable)
| **FileBrowser**       | `Ctrl+K o`                    | Explorador modal (`↑`/`↓`/RePag/AvPag, `Enter` carpeta/archivo, `Esc`); arranca en el directorio del archivo activo o en el directorio de trabajo si el buffer no tiene ruta
| **Búsqueda**          | `Ctrl+K f` / `/`              | Búsqueda incremental, `Enter`/`Esc`

## Atajos principales

| Tecla                     | Acción
--------------------------------------------------------------------
| `i`                       | Navegación → Interacción
| `s`                       | Navegación → Selección
| Flechas / Home / End      | Mover cursor
| RePag / AvPag             | Página (cursor + viewport; también en exploradores de abrir/guardar)
| `j` / `k`                 | Bloque previo/siguiente palabra
| `a` (en Selección)        | Selección total
| `c` / `x` (en Selección)  | Copiar / cortar
| `}` / `{`                 | Indentar / desindentar línea actual (Navegación) o selección
| `Tab` / `Shift+Tab` (solo GUI) | Igual que `}` / `{`: indentar / desindentar línea o selección
| `p`                       | Pegar
| `Ctrl+U` / `Ctrl+Y`       | Deshacer / Rehacer
| `Ctrl+K s`                | Guardar (abre SaveAs si sin nombre)
| `Ctrl+K Ctrl+S`           | Guardar en otra ubicación (prompt con ruta editable; `Enter` crea una copia y conserva ambos buffers —si el destino existe pide un segundo `Enter` para sobrescribir—, `Esc` cancela)
| `Ctrl+K q`                | Salir verificando guardado (bloquea si hay archivos sin guardar)
| `Ctrl+K Ctrl+Q`           | Salir forzado (sin comprobar guardado)
| `Ctrl+K n`                | Buffer nuevo sin nombre
| `Ctrl+K o`                | Explorador de archivos (directorio del archivo activo, o cwd si sin ruta)
| `Ctrl+K t`                | Selector de buffers
| `Ctrl+K g`                | Lista de archivos modificados según `git status` del repo del archivo activo (vista tipo multibuffer; `Enter` abre el archivo bajo el cursor)
| `w` (en el selector)      | Cierra el buffer bajo el cursor (bloquea si tiene cambios sin guardar)
| `Ctrl+W` (en el selector) | Cierra el buffer bajo el cursor descartando cambios sin guardar; si solo queda uno, sale al único archivo abierto
| `Ctrl+K w`                | Cerrar buffer activo (bloquea si tiene cambios sin guardar)
| `Ctrl+K Ctrl+W`           | Cerrar buffer activo descartando cambios sin guardar
| `Esc`                     | Salir de Interacción/Selección/Busqueda
| `Backspace` / `Delete`    | Borrar (en Interacción)

## Configuración de hotkeys (maestro.conf)

Las hotkeys se pueden personalizar en:

- `$XDG_CONFIG_HOME/maestro/maestro.conf` (si `XDG_CONFIG_HOME` está definido) o
  en `~/.config/maestro/maestro.conf`.

Ese archivo (y su directorio) se crean automáticamente al ejecutar Maestro por
primera vez y durante `make` / `make install`. Un archivo existente nunca se
sobrescribe.

Al crearse, el archivo lista **todos los comandos con sus hotkeys por defecto,
comentadas**, agrupadas por categoría: para personalizar una, descomentá su
línea (quitá el `#`) y cambiá la tecla. Lo que no se descomente conserva el
valor por defecto.

### Formato

Una asignación por línea: `<comando>: <hotkey>`. Las líneas con `#` son
comentarios.

```ini
# Guardar con Ctrl+K Alt+S (el token prefix sigue a la tecla prefijo)
buffer.guardar: prefix alt+s
# Ir a inicio de línea con Alt+Left
cursor.mover.inicio: alt+left
# Cambiar la tecla prefijo: las secuencias `prefix ...` la siguen
prefix: ctrl+j
# Buscar con Ctrl+Alt+F (comando no global: una sola combinación)
navegacion.buscar: ctrl+alt+f
```

- Una hotkey tiene **una o dos combinaciones (bloques)**. Un bloque es una tecla
  con sus modificadores naturales: `ctrl` (sinónimos: `control`, `ctl`), `alt`,
  `shift`.
- Dos bloques **sólo con el token `prefix`**: `buffer.guardar: prefix s`
  (prefijo + `s`). El token se expande a la tecla prefijo efectiva (default
  `Ctrl+K`): los comandos escritos con este token siguen al prefijo si lo
  cambiás.
- Los comandos cuyo atajo por defecto empieza con el prefijo (`app.salir`,
  `buffer.*`, `git.status`, `theme.toggle`, `bracket.jump`,
  `archivo.renombrar`) **deben usar siempre el token**: así no pueden capturar
  una letra suelta (que en Interacción es texto) y siguen al prefijo.
- Teclas admitidas: letras, dígitos y signos, más `up`/`down`/`left`/`right`,
  `home`, `end`, `pageup`/`pagedown`, `enter`, `esc`, `tab`, `space`,
  `backspace`, `delete`.
- Modificadores limitados a lo que **TTY y GUI pueden representar de verdad**:
  `ctrl`/`alt` con letras y teclas de navegación; `shift` con letras, `tab` y
  navegación; `ctrl+alt` con letras y navegación. Se rechazan (con error en
  `maestro.log`) las combinaciones que ningún backend puede entregar de forma
  fiable: `ctrl+i/j/m` y `alt+i/j/m` (indistinguibles de Tab/Enter en el
  terminal), `ctrl+shift+…` (el terminal entrega el mismo byte de control),
  `alt+tab`/`alt+space`/`ctrl+space` (los captura el gestor de ventanas o la
  GUI no los traduce), y dígitos/signos/`enter`/`esc`/`tab`/`space`/`backspace`/
  `delete` con modificadores. `insert` y `f1`–`f12` no se admiten: ningún
  backend los traduce.
- Mayúsculas y espacios son cosméticos: `CONTROL+K` equivale a `ctrl+k`.
- Los comandos configurables son los del editor (`app.salir`, `buffer.guardar`,
  `cursor.mover.arriba`, `navegacion.seleccion`, `seleccion.total`, …) más el
  pseudo-comando `prefix`; el catálogo completo está en `commandCatalog()` de
  `src/config/HotkeyConfig.cpp`.

### Conflictos y errores

- Si dos personalizaciones usan la misma combinación, se anulan las dos y se
  usan los valores por defecto de esos comandos.
- Si una personalización choca con el default de otro comando, se anula sólo la
  personalización.
- Todo se resuelve iterativamente hasta que no quedan conflictos; los valores
  por defecto siempre son completos y válidos.
- Los errores (comando desconocido, línea con formato inválido, combinación
  inválida, conflictos) no impiden arrancar: las hotkeys afectadas usan los
  valores por defecto, la barra de mensajes muestra un único aviso y el detalle
  se escribe en `maestro.log`, en el mismo directorio. El log refleja la
  corrida actual: se crea/reemplaza sólo cuando hay errores y **se elimina si
  la configuración está correcta** (no quedan logs viejos que sugieran
  problemas inexistentes). Si falla la escritura del log también se avisa por
  `stderr`.

## Documentación

Ver `docs/architecture.md` (reglas InputEvent/CommandMap, neutralidad de
backend, keymaps por backend, configuración de hotkeys y dispatcher compartido).

## Licencia

De libre uso.
No nos hacemos responsables de los riesgos tomados por el usuario.
