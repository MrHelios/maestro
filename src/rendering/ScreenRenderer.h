#pragma once

#include <optional>
#include <string>
#include <vector>

#include "document/Cursor.h"
#include "document/Document.h"
#include "document/Selection.h"
#include "layout/BracketMatcher.h"
#include "layout/Layout.h"
#include "layout/SoftWrap.h"
#include "layout/Viewport.h"
#include "rendering/ChromeRequest.h"
#include "rendering/GitMarks.h"
#include "rendering/Sink.h"
#include "syntax/SyntaxCache.h"

// Item estructurado de la lista de archivos: `name` es el nombre base sin
// sufijos; `isDirectory` dice si es carpeta. El sufijo visual "/" lo pone
// cada backend al pintar, no app/. Vive acá (zona neutra) para que ni
// app/ ni los futuros backends dependan de rendering/tty/.
struct FileListItem {
    std::string name;
    bool isDirectory = false;
};

// ---------------------------------------------------------------------------
// ScreenRenderer: puerto neutro de presentación.
//
// Es la única cosa de rendering que app/ conoce: una interfaz pura con las
// operaciones que el Editor necesita (pintar pantalla/listas vía un Sink,
// invalidar el cache diferencial, enganchar el SyntaxCache externo y
// conmutar el tema). No nombra ningún backend, no emite bytes, no conoce
// ANSI, terminales ni temas concretos (el tema se maneja como estado
// opaco: solo conmutar + preguntar oscuro/claro para el mensaje).
//
// Implementaciones:
//   - TtyRenderer  (rendering/tty/): backend real de terminal.
//   - NullScreenRenderer (acá al lado): no-op neutro para el default del
//     Editor en tests de lógica y builds sin backend (ver Editor.h).
//
// REGLA: nada de lo que devuelva bytes crudos del backend (buildScreen,
// buildDiffFrame, theme(), primitivas del encoder) pertenece a este puerto:
// eso es API observacional propia de cada backend y la usan sus tests y
// benches directamente, nunca a través del Editor.
//
// FRONTERA app -> rendering: app/ arma la presentación ya resuelta
// (rendering/ChromeRequest.h vía app/ChromePresentation.h::makeChromeRequest;
// Message -> MessageBarData vía toMessageBar) y el rendering solo recibe
// tipos puros: ningún header de rendering/ incluye app/. Los DTOs que
// circulan por dentro (Frame, ChromeData con MessageBarData, StyleRole)
// tampoco incluyen nada de app/.
// ---------------------------------------------------------------------------
class ScreenRenderer {
public:
    virtual ~ScreenRenderer() = default;

    // Invalida el cache diferencial: el próximo render es frame completo.
    virtual void invalidateCache() = 0;

    // Engancha/desengancha el SyntaxCache externo del buffer activo.
    virtual void setExternalSyntaxCache(SyntaxCache* c) = 0;

    // Tema como estado opaco del backend.
    virtual void toggleTheme() = 0;
    virtual bool isDarkTheme() const = 0;

    // Establece el índice de soft-wrap para el buffer activo.
    // Se usa por FrameBuilder para renderizado con wrap.
    // El índice debe estar actualizado (ensure()) a la versión actual de
    // `doc` y a la ventana del `viewport` del render; el Editor lo garantiza
    // con wrapFor() inmediatamente antes de renderScreenDiff().
    virtual void setWrapIndex(const softwrap::Index* idx) = 0;

    // Columnas del área de contenido reservadas al scrollbar overlay (rail
    // del borde derecho) cuando está VISIBLE, calculadas sobre el layout del
    // frame que se va a renderizar. El Editor las descuenta del ancho de texto
    // al calcular el viewport horizontal que sigue al cursor
    // (scrollToCursor, centrado en el cursor, autoscroll por drag): si no, el
    // cursor puede quedar pintado en la celda que el rail cubre y "desaparece"
    // sin que el viewport se desplace.
    //   - Sin rail (backend sin overlay o sin overflow real) -> 0.
    //   - Con soft-wrap el índice ya se arma con el ancho completo (el wrap no
    //     usa scroll horizontal) -> 0.
    // `wrapEnabled` es la ÚNICA fuente de verdad del modo wrap del buffer
    // actual, resuelta por el Editor (isWrapEnabledFor) antes de pedir la
    // reserva. El backend NO consulta su propio estado de wrap: ese estado
    // puede ser el del buffer anterior (p. ej. Markdown con wrap -> TXT sin
    // wrap) y produciría una reserva incorrecta en el primer frame.
    // Implementaciones: GuiRenderer calcula el valor real (regla de oro del
    // scrollbar + contenido del layout); TtyRenderer/NullScreenRenderer -> 0.
    virtual int contentReserveCols(const Layout& layout,
                                   bool wrapEnabled) const {
        (void)layout;
        (void)wrapEnabled;
        return 0;
    }

    // Presentación: frame/listas ya resueltos, entregados vía Sink.
    virtual void renderScreenDiff(const Document& doc,
                                  const Cursor& cursor,
                                  const Viewport& viewport,
                                  const std::string& filename,
                                  bool modified,
                                  const ChromeRequest& chrome,
                                  Sink& sink,
                                  const std::optional<Selection>& selection,
                                  const std::optional<Selection>& searchHighlight,
                                  const std::optional<BracketPair>& bracketPair,
                                  const Layout& layout,
                                  const GitMarks* gitMarks) = 0;

    virtual void renderBufferList(const std::vector<std::string>& names,
                                  int selected,
                                  int scroll,
                                  int width,
                                  int height,
                                  Sink& sink) = 0;

    // Lista de archivos con cambios de Git (Ctrl+K g): la MISMA lista que el
    // selector de buffers, con chrome propio (raíz del repo como nombre y
    // etiqueta "GIT STATUS"). `names` son rutas relativas a la raíz del repo.
    // A diferencia del selector, SÍ pinta el MessageBar (`message`, igual que
    // renderFileList): la vista tiene feedback propio (ayuda al entrar y
    // avisos como "el archivo ya no existe"), que sin MessageBar quedaría
    // invisible hasta salir del modo. Mismas precondiciones de scroll/
    // selected que renderBufferList.
    virtual void renderGitStatusList(const std::vector<std::string>& names,
                                     int selected,
                                     int scroll,
                                     const std::string& root,
                                     const MessageBarData& message,
                                     int width,
                                     int height,
                                     Sink& sink) = 0;

    // Precondición FileBrowser: 0 <= scroll <= items.size(),
    // 0 <= selected < items.size() (si no vacío) y
    // selected en [scroll, scroll+height). El caller (Editor) debe
    // clampear antes de renderizar.
    virtual void renderFileList(const std::vector<FileListItem>& items,
                                int selected,
                                int scroll,
                                const std::string& path,
                                const MessageBarData& message,
                                int width,
                                int height,
                                Sink& sink) = 0;

    // Igual que renderFileList pero para "Guardar como": misma lista y
    // mismo chrome; solo cambian etiqueta ("GUARDAR COMO") y accent.
    // El input del nombre viaja compuesto en `message` (lo arma el caller:
    // linea de input si no hay mensaje activo), en el MessageBar
    // debajo del StatusBar, como el resto de los prompts modales.
    virtual void renderSaveAsFileList(const std::vector<FileListItem>& items,
                                      int selected,
                                      int scroll,
                                      const std::string& path,
                                      const MessageBarData& message,
                                      int width,
                                      int height,
                                      Sink& sink) = 0;
};
