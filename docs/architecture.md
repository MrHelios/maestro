# Maestro — Reglas de arquitectura

## 1. Separación `InputEvent` / `CommandMap`

Son dos niveles distintos y no deben colapsarse en una abstracción genérica.

- **`InputEvent`** (`src/platform/InputEvent.h`) = representación semántica
  de entrada ("el usuario hizo click en esta celda", "mover a la derecha").
  Lo producen los keymaps; lo consume el *semantic handling* del Editor.
- ***Semantic handling*** (`Editor::handleEvent` por modo) = traducción
  `InputEvent + State -> nombre de comando`.
- **`CommandMap`** (`src/app/CommandMap.h`) = traducción de
  intención/comando a acción de aplicación (`nombre -> handler`). No sabe
  nada de teclas, secuencias ni prefijos.

Flujo común (teclado):

```text
                   ┌── TTY Keymap ──┐
keyboard ──────────┤                ├── InputEvent ──┐
                   └── GUI Keymap ──┘                │
                                                     ↓
                                              semantic handling
                                                     ↓
                                                CommandMap
                                                     ↓
                                                   Editor
```

Atajo GUI (sin fingir teclado): un botón "Nuevo buffer" llama directo a
`Editor::executeCommand("buffer.nuevo")`, sin fabricar artificialmente
`KeyEvent(Prefix)` + `KeyEvent(...)`:

```text
GUI button
   ↓
CommandMap
   ↓
Editor
```

## 2. Neutralidad de backend de `InputEvent`

**Regla:** los backends convierten su representación física a la
representación semántica de `InputEvent`. `InputEvent` no debe exponer
formatos de transporte propios de TTY, GUI, SGR, keycodes, etc.

- `InputEvent` = "el usuario hizo click en esta celda" (común).
- Bytes de control, contenidos de secuencias ESC, keycodes crudos,
  `pollfd`/`fd()` = transporte del backend (TTY). Nunca suben al
  vocabulario común. Las coordenadas viajan como `CellPos` 0-based: en
  entrada el decoder TTY (`decodeMouseSgr` en `platform/tty/TtyMouse.h`)
  convierte SGR 1-based restando 1 (único lugar que conoce el offset SGR
  en entrada); en salida `FrameBuilder` resta 1 al producir `CellPos` y
  `TtyEncoder` suma 1 al emitir CUP 1-based ANSI.

### Deuda conocida (no bloquea; parche futuro)

POSIX transport leak — tolerated during migration: `FileWatcher::fd()`
(`int`, `-1` si no hay nada que sondear) expone transporte POSIX en la
interfaz común, igual que `SystemClipboard::fd()`. Es la misma clase de
fuga que los antiguos `int` SGR de `InputEvent` (ya eliminados), y contrasta con `IEventSource`,
que deliberadamente no expone `fd`. El camino neutral ya existe
(`pollEvents()`); `fd()` lo consume solo el loop TTY
(`TtyRunLoop`, vía `ppoll`). No bloquea FASE B; en un parche futuro el
loop debe depender solo de `pollEvents()` (o de una abstracción de
wake-up neutral) y `fd()` debe salir de la interfaz común.

## 3. Keymaps por backend, no compartidos

- `platform/tty/ITtyKeymap.h` = interfaz TTY-only
  (`byte de control / secuencia ESC -> InputEventType`). `TtyKeymap` la
  implementa; `Terminal` la expone.
- La futura `GuiKeymap` (`keycode + modifiers -> InputEventType`) tendrá su
  propia interfaz: nunca reutiliza la TTY. Ambas emiten el mismo `InputEvent`.
- `platform/` no depende de `platform/tty/` (`platform/IKeymap.h` fue
  eliminada por introducir exactamente esa dependencia).

## 4. `assert` como contrato: no compilar con NDEBUG

La app no está prevista para compilar con `-DNDEBUG`: los `assert` son
precondiciones necesarias (`Editor`, `BufferManager`, `sink()`, etc.) y
NDEBUG los desactiva. A futuro se pueden reemplazar por una guarda
activa; hoy simplemente no se usa NDEBUG.

## 5. Anti-patrones prohibidos

- Sintetizar `Prefix` + letra desde GUI para invocar comandos.
- Exponer en `InputEvent` bytes crudos, keycodes, secuencias ESC, fds o
  structs de `termios`.
- Resolver `InputEvent -> acción` fuera del *semantic handling* del Editor
  (los keymaps solo traducen; no conocen modos ni estado).

## 6. Frontera `app/` / `rendering/` (tipos puros, traducción en `app/`)

**Regla:** ningún header de `rendering/` incluye nada de `app/`.
`Frame` (`rendering/frame/Frame.h`), `ChromeData`/`MessageBarData`
(`rendering/ChromeData.h`), `ChromeRequest` (`rendering/ChromeRequest.h`),
`StatusBarData` y `StyleRole` (`rendering/Style.h`) más `MessageKind`
(`rendering/MessageKind.h`) son zona pura: ni `expiry` temporal ni `State`
del Editor viajan en ellos, ni siquiera como parámetros (los puertos
`ScreenRenderer`, `FrameBuilder`, `TtyDiff` y `TtyRenderer` reciben
`ChromeRequest`/`MessageBarData` ya resueltos).

El `app::Message` (texto + tipo + `expiry`) y el `State` se traducen en
`app/ChromePresentation.h`, punto común de traducción:

- `toMessageBar`: `Message -> MessageBarData` (solo texto + tipo; el `expiry`
  nunca entra al rendering porque no es estado visual).
- `makeChromeRequest`: `(Message, State) -> ChromeRequest` (mensaje +
  etiqueta + acento + forma del cursor + visibilidad por modo). `app/`
  (hoy: `Editor::renderFrame`) la invoca antes de llamar al rendering.

Los tests que ejercitan el rendering directamente arman el `ChromeRequest`
con `makeChromeRequest` (pueden incluir `app/`: son tests, no la frontera).

## 7. Orden MRU de buffers (`BufferManager`)

La lista de buffers separa el almacenamiento del orden de uso:

- `buffers_` conserva el **orden físico** de creación (índices estables para
  escaneos internos y para los IDs de `Buffer`).
- `mru_` conserva el **orden de uso** como lista de IDs (no de índices):
  el frente es el buffer más reciente y la posición 1 el anterior.
- `mru_.front()` identifica al **buffer activo**; es la fuente de verdad del
  orden. Toda activación pasa por `BufferManager::activateId()`, el único
  punto que mueve un ID al frente (una sola vez, no-op si ya era el activo).
- Las posiciones del **selector** de buffers (`bufferSelectorIndex_`,
  `activateMruPosition()`, `previousMruPosition()`) son **posiciones MRU**,
  nunca índices físicos. El cursor abre en la posición `1` (el anterior).

Cerrar el buffer activo elimina su ID y activa el nuevo frente de `mru_`
(normalmente el anterior); reiniciar el último buffer conserva su ID y deja
`mru_` con ese único ID. TUI y GUI comparten este estado: el render solo
traduce `mruNames()` + la posición MRU.

## 8. Integración Git (inspección y marcas por línea)

La detección de Git vive fuera de `rendering/` y respeta la frontera de §6:

- `filesystem/ProcessRunner`: `posix_spawn` con pipe/stdout/stderr drenados,
  timeout y límite de salida. Nunca usa shell. La variante con stdin prepara
  la entrada literal en un `memfd` (sin pipe interactivo); `check-ignore` la
  usa con `--stdin -z` porque ese subcomando no admite `--literal-pathspecs`.
- `filesystem/GitService` (`IGitService`): única capa que ejecuta la CLI de
  Git. `tracked = (en índice) OR (en HEAD)`; el baseline es el blob de `HEAD`
  y un error de proceso es `Unavailable`, nunca `Untracked`. Además expone
  `status()` (`git status --porcelain=v1 -z --untracked-files=all`): una
  consulta SÍNCRONA y sin estado (no toca el cache de `inspect()`) con los
  archivos modificados del work tree. La sirve al hilo de UI el Editor desde
  una instancia DEDICADA (`gitStatusService_`, la crea `enableGitIntegration()`)
  para la lista de cambios (`Ctrl+K g`, `State::GitStatusList`); la instancia
  del worker sigue siendo de uso exclusivo del worker. Un rename/copy del
  porcelain `-z` emite dos campos (ruta nueva y vieja): se conserva la nueva.
  CORTE CONOCIDO (diseño aceptado): al ser síncrona sobre el hilo de UI, en un
  repo grande (o con muchísimos untracked, que `-uall` lista archivo por
  archivo) la interfaz puede congelarse durante la consulta, hasta que termine
  o hasta las acotaciones del proceso (timeout `kGitTimeoutMs` o tope de salida
  `kGitMaxOutput`; este último devuelve `Unavailable`). Se elige a propósito
  sobre el worker asíncrono para mostrar la lista sin pantalla de carga; si el
  corte molesta en la práctica, la salida es encolar la consulta por
  `IGitInspector` con un estado "cargando" en la vista.
- `app/GitInspector` (`IGitInspector`): ejecuta `inspect()` en un worker
  (`AsyncGitInspector`) y despierta el run loop por `eventfd`. Los tests usan
  `InlineGitInspector` para la lógica síncrona y también ejercitan el worker
  real, su `eventfd` y `forget()` en vuelo (`gitasync_*`). El worker es el
  único que usa `IGitService`; el Editor
  aplica resultados por `token`/`path`/`generation` y descarta los viejos. La
  generación de cada solicitud sale de un contador global monotónico del
  `Editor` (no del estado por buffer), así un resultado pendiente no se acepta
  aunque el buffer se reinicie/reutilice su id y se reabra la misma ruta. Un
  cambio de ruta invalida el estado anterior al solicitar la inspección;
  render, geometría y debounce solo usan estado cuyo `inspectedPath` coincide
  con el `filename` actual. Al cerrar un buffer se borra su estado solo si el
  cierre se realizó: un `ModifiedBlocked` lo deja abierto con sus marcas y su
  rama. La
  integración se habilita desde el punto de composición (`main`) con
  `Editor::enableGitIntegration()`: un Editor sin inspector (el default en
  tests) no lanza procesos Git ni añade deadlines de idle.
- `app/GitMarksBuilder`: diff determinista entre las líneas del documento en
  memoria y el baseline. No conoce `Document`, `Editor` ni rendering. Aplica un
  presupuesto de bytes por lado además de los límites de líneas/celdas; el
  Editor comprueba el documento antes de copiarlo para el diff.
- `rendering/GitMarks`: DTO puro (`lines`, `deletionBefore`, `epoch`) que
  `FrameBuilder` inyecta explícitamente en el frame. `markersVisible()` depende
  solo de `hasChanges` y decide si hay indicadores que pintar, no la geometría:
  un archivo nuevo guardado pero todavía no trackeado muestra todas sus líneas
  `Added` (verde), para que el usuario vea que existe y no está en Git. Los
  ignorados, binarios, symlinks y filtros/LFS
  no generan marcas. La ruta relativa canonicaliza solo los directorios padres
  (conserva el último componente) para inspeccionar el symlink y no su destino;
  si el blob de HEAD existe pero no se puede leer, el resultado es
  `Unavailable` (nunca un baseline vacío que pintaría todo como agregado).
- La rama se muestra en el `StatusBar` para archivos dentro de un repo no
  ignorados (trackeados o nuevos sin trackear); se oculta en modales y fuera
  de Git. La composición `nombre [*] - ruta - rama - ESTADO` es compartida por
  `ChromeLayout` para TTY y GUI. El fragmento de la rama antepone el ícono git
  `chrome::kStatusBranchIcon` (glifo powerline de rama U+E0A0, Nerd Font;
  cuenta 1 columna dentro del presupuesto de la rama que calcula
  `layoutStatusLeft`); sin rama no hay ícono. La asignación del ancho no usa
  topes fijos por segmento: la única cota es el ancho real de la barra. Se
  reserva nombre (+[*]) y estado (siempre completos), luego la rama git
  (entera si cabe; si no, truncada desde el final conservando el ícono), luego
  el bloque derecho (% y fila,columna, lo descuenta el backend) y la ruta se
  queda con TODO lo que sobra (truncada desde el frente con "..." si excede,
  para conservar el componente más profundo). El orden de display no cambia;
  lo que se calcula por presupuesto es la asignación. Fuentes sin el glifo: la GUI lo degrada a un mini grafo de rama de
  píxeles (`paintBranchIconPixels`, mismo precedente que los marcadores del
  gutter) sin romper la grilla; el fallback está acotado al StatusBar
  (`chromeIcons` en `paintGridText`, que solo habilita `paintStatusBarAt`) —
  un U+E0A0 dentro del contenido de un documento o del texto del usuario del
  MessageBar (prompts) queda como cualquier glifo ausente (celda en blanco),
  no como el ícono git. El TTY no puede detectar la fuente del
  terminal: emite U+E0A0 por default y `MAESTRO_BRANCH_ICON=plain` lo
  reemplaza por `├` (U+251C, box-drawing presente en toda fuente monoespaciada)
  vía `TtyTheme::statusBranchIconGlyph` (1 columna, así el presupuesto de
  `layoutStatusLeft` no cambia).

Geometría: `kGutterGitMarkerCols` fija una columna permanente para el marcador,
haya o no cambios y aunque la inspección todavía no haya terminado. Así el borde
del contenido no se desplaza al cambiar de buffer o actualizar las marcas.
`Editor::gitMarkerColsFor()` expone esa política al Editor; `FrameBuilder` y los
caminos rápidos TTY/GUI usan la misma constante. `gutterMetrics` reparte
marcador, número y gap, y lo usan render, cursor, clicks, soft-wrap y scroll. La
marca va antes del número. TTY dibuja `▏` (agregada/modificada) y `▼` (borrado)
en una celda; GUI dibuja una barra de píxeles (3–6 px según la celda) y un
triángulo en los límites de borrado.

Frescura: debounce de 200 ms (máx. 800 ms con edición continua) para recalcular
marcas contra el baseline ya inspeccionado, y polling cada 3 s del buffer
activo para detectar commits/cambios de rama externos. Recuperar el foco en GUI
o reanudar el editor en TTY fuerza una reinspección inmediata: un commit no
modifica el archivo y no produce eventos del watcher. Cerrar o renombrar un
buffer libera el cache del servicio (`forget`).

## 9. Configuración de hotkeys y dispatcher compartido

La personalización de hotkeys (`maestro.conf`) vive en `src/config/` y no
depende de GUI/TTY, de `InputEvent` ni del Editor: parsea y resuelve en tests
sin backend.

- **Capas**: `DefaultHotkeys` (defaults completos y sin conflictos entre sí) →
  `UserHotkeys` (personalizaciones parseadas + diagnósticos
  `ConfigDiagnostic` estructurados; el parser NO escribe logs) →
  `EffectiveHotkeys` (tabla resuelta, prefijo efectivo y defaults reemplazados
  suprimidos). `resolveHotkeys` resuelve conflictos de forma iterativa y
  determinística: user-vs-user (se anulan ambas personalizaciones) y
  user-vs-default (cede la personalización; nunca se anula un default).
  Restaurar un default puede crear un conflicto nuevo: el bucle continua hasta
  estabilizarse. Las combinaciones se comparan normalizadas (sinónimos
  `control`/`ctrl`/`ctl`, mayúsculas y espacios; el token `prefix` se resuelve
  antes de comparar secuencias completas).
- **Gramática de asignaciones**: una hotkey tiene una o dos combinaciones
  (bloques). Dos bloques sólo se expresan con el token `prefix`
  (`"<comando>: prefix s"`); los comandos cuyo default arranca con la tecla
  prefijo (`app.salir`, `buffer.*`, `git.status`, `theme.toggle`,
  `bracket.jump`, `archivo.renombrar`) deben conservar siempre el token. Esto
  tiene dos invariantes de runtime: (a) los comandos globales nunca pueden
  capturarse con una letra suelta (en Interacción las letras son texto) ni
  repetir peligro por auto-repeat de teclas planas; (b) toda secuencia larga
  empieza por la tecla prefijo efectiva, así que una tecla de texto jamás
  inicia una secuencia pendiente por accidente. Con esta gramática el
  solapamiento de prefijos entre asignaciones es imposible por construcción
  (una secuencia de 2 bloques siempre comienza con la tecla `prefix`, que es
  un binding propio), por lo que el resolver no necesita arbitrarlo.
- **Catálogo cerrado de combinaciones**: el parser rechaza cualquier
  combinación que TTY y GUI no puedan representar de forma fiable (lista en
  `isSupportedChord`, `src/config/HotkeyConfig.cpp`): `ctrl/alt` con letras
  (salvo i/j/m, indistinguibles de tab/enter en el terminal) y navegación;
  `shift` con letras, `tab` y navegación; `ctrl+alt` con letras y navegación;
  el resto de teclas (dígitos, signos, `space`, `enter`, `esc`, `tab`,
  `backspace`, `delete`) sólo sin modificadores. `insert` y `f1`–`f12` no se
  aceptan: ningún adaptador los traduce a `HotkeyChord`. Lo que no se puede
  representar se rechaza con diagnóstico, nunca se acepta en silencio.
- **Filesystem**: `ConfigStore` es el único componente que toca
  `maestro.conf`/`maestro.log`: creación idempotente que nunca sobrescribe
  (`O_CREAT|O_EXCL`, detecta directorios y enlaces rotos). El log refleja la
  corrida actual: con diagnósticos se escribe con temporal + `rename` (reemplazando
  el anterior); sin diagnósticos se ELIMINA un log viejo (best effort) para no
  sugerir problemas inexistentes, y nunca se crea uno vacío. `make`/`make
  install` también crean el archivo: resuelven el home del usuario que invocó
  `sudo` (`SUDO_USER`, nunca `/root`), con `DESTDIR` difieren la creación al
  primer arranque, y bajo `sudo` real el `chown` de todo lo creado (incluido
  el directorio padre si se creó) es obligatorio: un `maestro.conf` propiedad
  de root impediría personalizarlo y los fallos de creación/propiedad abortan
  `make` con mensaje en `stderr` en vez de ignorarse.
- **Acordes físicas**: `HotkeyChord` (`src/platform/HotkeyChord.h`) es el
  vocabulario neutral de combinaciones (modificadores + tecla), distinto de
  `InputEvent` (§1/§2): representa la pulsación física, no la intención
  semántica. Cada backend adapta en su límite: TTY
  (`Terminal::readEvent` desde bytes de control y secuencias ESC) y GUI
  (`GuiHotkey.h` desde `GuiKeyPress`/`SDL_TEXTINPUT`).
- **Dispatcher**: `HotkeyDispatcher` (`src/platform/`) resuelve acordes contra
  la tabla efectiva y mantiene el estado pendiente de secuencias
  (`Pending`/`Cancelled`), la repetición del prefijo y los defaults
  suprimidos (`Suppressed`, con el comando reemplazado). Expone
  `pendingCandidates()` (comandos que podrían completar/extender la secuencia
  pendiente). No conoce SDL, termios, modos ni `Editor`.
- **Integración**: `Editor::handleHotkeyChord` alimenta el dispatcher antes de
  la ruta semántica de keymaps y sólo se activa con
  `hasUserCustomization()`; sin personalización, la ruta histórica
  keymap/`InputEvent` resuelve todo (se conservan el batching de páginas, la
  repetición de prefijo, `Ctrl+Z`/Suspend en TTY, etc.). Los estados modales
  no se interceptan. Un `Suppressed` o un comando no aplicable en el modo
  actual no consumen teclas simples (caen al fallback histórico, p. ej. texto
  en Interacción). Un `Pending` tampoco se consume si NINGÚN candidato
  (`pendingCandidates()`) es aplicable en el estado actual: la tecla vuelve al
  fallback. La secuencia pendiente se invalida además ante eventos ajenos al
  teclado que cambian el contexto: `MousePress`/`MouseDrag`/`MouseRelease`/
  `ScrollUp`/`ScrollDown` (vía `Editor::handleEvent`) y la pérdida de foco GUI
  (que `GuiRunLoop` sintetiza como `MouseRelease`). Esto no viola §3: los
  keymaps por backend siguen separados y el dispatcher trabaja sobre acordes
  físicos normalizados, nunca sobre `InputEvent`.
