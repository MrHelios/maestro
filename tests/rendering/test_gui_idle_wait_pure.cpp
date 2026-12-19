// Resumen:
//   Comprueba, sin abrir ninguna ventana, que el editor se queda tranquilo
//   cuando el usuario no hace nada: el cursor parpadea a su ritmo, los
//   mensajes se borran solos al vencer su plazo, los cambios hechos por otro
//   programa se reflejan en pantalla y el editor no redibuja de más mientras
//   solo consulta si hay novedades.
//
// Prefijo de los casos: "idle_" (y "cursor_view_" para la identidad del
// buffer en la detección de actividad; "sdl_dummy_" para el helper de
// variables de entorno, que no usa la API de SDL).
//
// Casos:
//   idle_blink_deadline_bar_timeline
//   idle_blink_deadline_block_sin_animacion
//   idle_blink_deadline_sin_primer_render
//   idle_blink_deadline_resetea_al_mover_cursor
//   idle_blink_mark_cursor_activity_fuerza_reset
//   idle_blink_deadline_cursor_invisible
//   idle_wait_bloque_sin_timers_es_la_cota
//   idle_wait_no_tapa_blink_con_indefinido
//   idle_wait_editor_cerca_vencimiento
//   idle_wait_autoscroll_armado
//   idle_watcher_periodicidad_propia
//   idle_timeout_polling_quieto_no_renderiza
//   idle_timeout_blink_renderiza_solo_al_cambiar_fase
//   idle_timeout_deadline_coincide_con_cambio_de_forma
//   idle_timeout_expira_mensaje
//   idle_timeout_watcher_por_periodicidad
//   idle_timeout_cambio_externo_en_bloque_renderiza
//   cursor_view_snapshot_incluye_identidad_de_buffer
//   sdl_dummy_drivers_restaura_entorno_al_salir
//
// Invariantes:
//   - No requiere SDL2 ni ventana: todos los casos corren en modo headless.
//   - El cursor Block es fijo; el Bar alterna cada 530 ms y cualquier
//     actividad de cursor reinicia el ciclo (aunque la celda final coincida
//     con la inicial o cambie de buffer).
//   - Un cursor invisible no tiene deadline de parpadeo.
//   - El -1 del Editor (sin timers) nunca tapa el deadline del blink, y la
//     espera idle nunca supera kMaxIdleWaitMs.
//   - Un wake de polling sin deadline vencido no provoca ningún render; solo
//     un deadline real o un timeout del Editor renderiza.
//   - El watcher se sirve por su propia periodicidad (30 ms), no en cada
//     wake, y un cambio externo recarga y renderiza sin esperar otro evento.
//   - Al vencer un deadline que coincide con un cambio de forma del cursor,
//     el ancla del blink se resetea y no quedan renders extra.
//   - La restauración de variables de entorno es RAII: se cumple también al
//     salir por return temprano o excepción.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "test_framework.h"
#include "test_tempfile.h"

#define private public
#include "app/Editor.h"
#undef private

#include "helpers/test_gui_idle_wait_common.h"

#include "filesystem/InotifyFileWatcher.h"
#include "filesystem/NullFileWatcher.h"

using namespace guiidlewait;

// ---------------------------------------------------------------------------
// msUntilBlinkToggle
// ---------------------------------------------------------------------------

TEST(idle_blink_deadline_bar_timeline) {
    Harness h = makeHarness();
    h.ed->handleEvent(insertCharEv("i"));  // Navegacion -> Interaccion (Bar)
    const auto t0 = clk::now();
    h.loop->idleStep(t0);
    CHECK(h.gui->lastCursor().shape == FrameCursorShape::Bar);

    auto rest = [&](int ms) { return h.gui->msUntilBlinkToggle(t0 + std::chrono::milliseconds(ms)); };
    CHECK(rest(0).has_value());
    CHECK(*rest(0) == 530);
    CHECK(*rest(200) == 330);
    CHECK(*rest(529) == 1);
    CHECK(*rest(530) == 530);
    CHECK(*rest(800) == 260);
    CHECK(*rest(1059) == 1);
    CHECK(*rest(1060) == 530);
    CHECK(*rest(1590) == 530);
}

TEST(idle_blink_deadline_block_sin_animacion) {
    Harness h = makeHarness();
    const auto t0 = clk::now();
    h.loop->idleStep(t0);       // Navegacion: Bloque fijo
    CHECK(h.gui->lastCursor().shape == FrameCursorShape::Block);
    for (int ms : {0, 200, 530, 800, 1060, 5000})
        CHECK(!h.gui->msUntilBlinkToggle(t0 + std::chrono::milliseconds(ms)).has_value());
}

TEST(idle_blink_deadline_sin_primer_render) {
    Harness h = makeHarness();
    // Sin ningún render con tiempo inyectado no hay ancla: sin deadline.
    CHECK(!h.gui->msUntilBlinkToggle(clk::now()).has_value());
}

TEST(idle_blink_deadline_resetea_al_mover_cursor) {
    Harness h = makeHarness();
    h.ed->handleEvent(insertCharEv("i"));
    const auto t0 = clk::now();
    h.loop->idleStep(t0);
    // Fase OFF a los 800ms.
    h.gui->setBlinkNow(t0 + std::chrono::milliseconds(800));
    CHECK(!h.gui->blinkPhaseOn());

    // Mover el cursor (insertar mueve a la celda siguiente) resetea el ancla:
    // la barra vuelve a ON completo aunque la fase anterior era OFF.
    h.ed->handleEvent(insertCharEv("x"));
    h.loop->idleStep(t0 + std::chrono::milliseconds(800));
    CHECK(h.gui->blinkPhaseOn());
    auto rest = [&](int ms) {
        return h.gui->msUntilBlinkToggle(t0 + std::chrono::milliseconds(800 + ms));
    };
    CHECK(rest(0).has_value());
    CHECK(*rest(0) == 530);
    CHECK(*rest(529) == 1);
    CHECK(*rest(530) == 530);
}

// El loop GUI marca actividad de lote aunque la celda final coincida con la anterior (AvPág + RePág).
// Sin la marca, el ancla vieja mantendría la fase OFF; con ella, el render vuelve a ON.
TEST(idle_blink_mark_cursor_activity_fuerza_reset) {
    Harness h = makeHarness();
    h.ed->handleEvent(insertCharEv("i"));
    const auto t0 = clk::now();
    h.loop->idleStep(t0);
    h.gui->setBlinkNow(t0 + std::chrono::milliseconds(800));
    CHECK(!h.gui->blinkPhaseOn());

    h.gui->markCursorActivity();
    h.loop->idleStep(t0 + std::chrono::milliseconds(800));
    CHECK(h.gui->blinkPhaseOn());

    auto rest = h.gui->msUntilBlinkToggle(t0 + std::chrono::milliseconds(800));
    CHECK(rest.has_value());
    CHECK(*rest == 530);
}

// Rueda (scroll solo-viewport, cursor quieto):
// el viewport se aleja del cursor y el render lo deja invisible (suppressScrollToCursor_)
// Una barra invisible no se pinta nunca -> nada que animar, aunque el shape sea Bar
// (cubre el guard de visibilidad, no el de Block).
TEST(idle_blink_deadline_cursor_invisible) {
    Harness h = makeHarness();
    h.ed->getActiveBufferForTesting().filename = "test.cpp";  // sin soft-wrap: scroll por lineas
    std::vector<std::string> lines;
    for (int i = 0; i < 20; ++i)
        lines.push_back("l" + std::to_string(i));
    h.ed->getActiveBufferForTesting().document.restore(lines);
    h.ed->getActiveBufferForTesting().viewport.height = 4;
    h.ed->getActiveBufferForTesting().viewport.width = 20;
    h.ed->getActiveBufferForTesting().viewport.top = 0;
    h.ed->getActiveBufferForTesting().viewport.left = 0;
    h.ed->getActiveBufferForTesting().cursor.line = 1;
    h.ed->getActiveBufferForTesting().cursor.col = 0;
    h.ed->handleEvent(insertCharEv("i"));  // Interaccion: Bar visible

    const auto t0 = clk::now();
    h.loop->idleStep(t0);
    CHECK(h.gui->lastCursor().shape == FrameCursorShape::Bar);
    CHECK(h.gui->lastCursor().visible);
    CHECK(h.gui->msUntilBlinkToggle(t0).has_value());

    InputEvent scroll;
    scroll.type = InputEventType::ScrollDown;
    h.ed->handleEvent(scroll);
    h.ed->handleEvent(scroll);  // top 0 -> 6, cursor (línea 1) fuera
    const auto t1 = t0 + std::chrono::milliseconds(100);
    h.loop->idleStep(t1);
    CHECK(!h.gui->lastCursor().visible);
    CHECK(!h.gui->msUntilBlinkToggle(t1).has_value());
    CHECK(!h.gui->msUntilBlinkToggle(t1 + std::chrono::milliseconds(800)).has_value());
}

// ---------------------------------------------------------------------------
// computeIdleWaitMs
// ---------------------------------------------------------------------------

TEST(idle_wait_bloque_sin_timers_es_la_cota) {
    Harness h = makeHarness();
    const auto t0 = clk::now();
    h.loop->idleStep(t0);                // Bloque, sin timers
    CHECK(h.ed->nextTimeoutMs(t0) < 0);  // precondición: nada pendiente
    CHECK(h.loop->computeIdleWaitMs(t0) == GuiRunLoop::kMaxIdleWaitMs);
    CHECK(h.loop->idleDelayMs(t0) == GuiRunLoop::kMaxIdleWaitMs);
}

// editor en -1 (indefinido) + blink en 10ms ->
// la espera es 10, no 30 (clamp viejo) ni indefinida
// (min ingenuo con -1).
TEST(idle_wait_no_tapa_blink_con_indefinido) {

    Harness h = makeHarness();
    h.ed->handleEvent(insertCharEv("i"));
    const auto t0 = clk::now();
    h.loop->idleStep(t0);
    const auto q = t0 + std::chrono::milliseconds(520);
    CHECK(h.ed->nextTimeoutMs(q) < 0);

    const auto blink = h.gui->msUntilBlinkToggle(q);
    CHECK(blink.has_value());
    CHECK(*blink == 10);
    CHECK(h.loop->computeIdleWaitMs(q) == *blink);
}

// Mensaje de acción con timeout (undo sin historial)
// cerca del vencimiento manda el deadline del Editor, no la cota.
TEST(idle_wait_editor_cerca_vencimiento) {
    Harness h = makeHarness();
    InputEvent undo;
    undo.type = InputEventType::Undo;
    const auto tMsg = clk::now();
    h.ed->handleEvent(undo);
    h.loop->idleStep(tMsg);           // Navegacion: Bloque, blink ausente
    const auto q = tMsg + Editor::kActionMessageTimeout - std::chrono::milliseconds(10);
    const int editorMs = h.ed->nextTimeoutMs(q);
    CHECK(editorMs >= 0);
    CHECK(editorMs < GuiRunLoop::kMaxIdleWaitMs);
    CHECK(h.loop->computeIdleWaitMs(q) == editorMs);
}

// no basta un timeout no negativo menor que la cota (podría venir de otro timer)
// se prueba el efecto observable del deadline de autoscroll
// Gesto armado (drag fuera del viewport) con intervalo de 100ms
// antes del deadline el viewport NO avanza;
// tras vencerlo, idleOnTimeout hace tick y el viewport avanza un paso.
TEST(idle_wait_autoscroll_armado) {
    Harness h = makeHarness();
    h.ed->getActiveBufferForTesting().filename = "test.cpp";  // sin soft-wrap: autoscroll por lineas
    std::vector<std::string> lines;
    for (int i = 0; i < 20; ++i)
        lines.push_back("l" + std::to_string(i));
    h.ed->getActiveBufferForTesting().document.restore(lines);
    h.ed->getActiveBufferForTesting().viewport.height = 4;
    h.ed->getActiveBufferForTesting().viewport.width = 20;
    h.ed->getActiveBufferForTesting().viewport.top = 10;
    h.ed->getActiveBufferForTesting().viewport.left = 0;
    h.ed->getActiveBufferForTesting().cursor.line = 11;
    h.ed->getActiveBufferForTesting().cursor.col = 0;
    h.ed->resize(6, 20);
    h.ed->handleEvent(mousePressAt(4, 2));
    h.ed->handleEvent(mouseDragAt(4, 5));  // fuera por abajo: arma + paso
    const auto t0 = clk::now();
    h.loop->idleStep(t0);
    // Premisa de armado, observable: el drag dio el paso del evento.
    const int top0 = h.ed->getActiveBufferForTesting().viewport.top;
    CHECK(top0 == 11);

    const int renders0 = h.gui->renderCount;
    // ANTES del deadline (intervalo 100ms, margen 50ms)
    // el wake no tiene nada vencido -> ni tick ni render, viewport quieto.
    CHECK(!h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(50)));
    CHECK(h.gui->renderCount == renders0);
    CHECK(h.ed->getActiveBufferForTesting().viewport.top == top0);

    // El deadline vencido se despacha sin esperar (espera 0, no cota).
    const auto late = t0 + std::chrono::milliseconds(150);
    CHECK(h.ed->nextTimeoutMs(late) == 0);
    CHECK(h.loop->computeIdleWaitMs(late) == 0);
    // DESPUÉS del deadline: tick + render, el viewport avanza un paso.
    CHECK(h.loop->idleOnTimeout(late));
    CHECK(h.gui->renderCount == renders0 + 1);
    CHECK(h.ed->getActiveBufferForTesting().viewport.top == top0 + 1);
}

// ---------------------------------------------------------------------------
// watcherServiceDue
// ---------------------------------------------------------------------------

TEST(idle_watcher_periodicidad_propia) {
    const auto t0 = clk::now();
    // Nunca servido (epoch): debido de inmediato.
    CHECK(GuiRunLoop::watcherServiceDue(std::chrono::steady_clock::time_point{}, t0));
    CHECK(!GuiRunLoop::watcherServiceDue(t0, t0 + std::chrono::milliseconds(29)));
    CHECK(GuiRunLoop::watcherServiceDue(t0, t0 + std::chrono::milliseconds(30)));
    CHECK(GuiRunLoop::watcherServiceDue(t0, t0 + std::chrono::milliseconds(100)));
}

// ---------------------------------------------------------------------------
// idleOnTimeout: solo renderiza al vencer un deadline real
// ---------------------------------------------------------------------------

// Bloque sin timers:
// wake de polling -> false y CERO renders añadidos
// (observación directa del contador, no comparación de snapshots).
TEST(idle_timeout_polling_quieto_no_renderiza) {
    Harness h = makeHarness();
    const auto t0 = clk::now();
    h.loop->idleStep(t0);
    const int base = h.gui->renderCount;
    CHECK(base > 0);
    CHECK(!h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(10)));
    CHECK(h.gui->renderCount == base);
    CHECK(!h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(30)));
    CHECK(h.gui->renderCount == base);
}

TEST(idle_timeout_blink_renderiza_solo_al_cambiar_fase) {
    Harness h = makeHarness();
    h.ed->handleEvent(insertCharEv("i"));
    const auto t0 = clk::now();
    h.loop->idleStep(t0);
    const int base = h.gui->renderCount;
    // A los 100ms la fase sigue ON: sin render.
    CHECK(!h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(100)));
    CHECK(h.gui->renderCount == base);
    CHECK(h.gui->cursorShown());
    // A los 600ms la fase cambió a OFF: un render, y el cursor se apaga.
    CHECK(h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(600)));
    CHECK(h.gui->renderCount == base + 1);
    CHECK(!h.gui->cursorShown());
    // Wake posterior sin cambio (aún OFF): sin render.
    CHECK(!h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(700)));
    CHECK(h.gui->renderCount == base + 1);
}

// Un render por deadline que coincide con un cambio de forma del cursor
// (Bar -> Block) resetea el ancla durante el render.
// La fase debe registrarse DESPUÉS (contra la nueva ancla)
// el wake siguiente no provoca render adicional ni deja el blink desincronizado.
TEST(idle_timeout_deadline_coincide_con_cambio_de_forma) {
    Harness h = makeHarness();
    h.ed->handleEvent(insertCharEv("i"));  // Interaccion: Bar
    const auto t0 = clk::now();
    h.loop->idleStep(t0);
    CHECK(h.gui->lastCursor().shape == FrameCursorShape::Bar);

    const int base = h.gui->renderCount;
    // A los 600ms la fase está OFF;
    // antes del wake el cursor cambia de forma
    // (Escape -> Navegacion = Block) sin render intermedio.
    InputEvent esc;
    esc.type = InputEventType::Escape;
    h.ed->handleEvent(esc);
    CHECK(h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(600)));
    CHECK(h.gui->renderCount == base + 1);
    CHECK(h.gui->lastCursor().shape == FrameCursorShape::Block);
    CHECK(h.gui->cursorShown());  // Block: fijo, siempre visible
    // El ancla se reseteó al cambiar de forma:
    // sin animacion pendiente y sin renders adicionales en los wakes siguientes.
    CHECK(!h.gui->msUntilBlinkToggle(t0 + std::chrono::milliseconds(600)).has_value());
    CHECK(!h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(630)));
    CHECK(h.gui->renderCount == base + 1);
    CHECK(!h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(1200)));
    CHECK(h.gui->renderCount == base + 1);
    CHECK(h.gui->cursorShown());
}

TEST(idle_timeout_expira_mensaje) {
    Harness h = makeHarness();
    InputEvent undo;
    undo.type = InputEventType::Undo;
    const auto t0 = clk::now();
    h.ed->handleEvent(undo);
    h.loop->idleStep(t0);
    CHECK(!h.gui->lastChrome().message.text.empty());

    const int base = h.gui->renderCount;
    // Antes del vencimiento: polling quieto, sin render.
    CHECK(!h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(30)));
    CHECK(h.gui->renderCount == base);

    // Tras el timeout: tick + render y el MessageBar queda vacío.
    const auto later = t0 + Editor::kActionMessageTimeout + std::chrono::milliseconds(50);
    CHECK(h.loop->idleOnTimeout(later));
    CHECK(h.gui->renderCount == base + 1);
    CHECK(h.gui->lastChrome().message.text.empty());
}

TEST(idle_timeout_watcher_por_periodicidad) {
    auto watcher = std::make_unique<CountingWatcher>();
    CountingWatcher* raw = watcher.get();
    Harness h = makeHarness(std::move(watcher));
    const auto t0 = clk::now();
    h.loop->idleStep(t0);
    // Primer servicio: debido (nunca servido).
    CHECK(!h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(1)));
    CHECK(raw->pollCount.load() == 1);
    // Servicio reciente: no se repite en cada wake.
    CHECK(!h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(2)));
    CHECK(raw->pollCount.load() == 1);
    // Vencida la periodicidad: se sirve de nuevo.
    CHECK(!h.loop->idleOnTimeout(t0 + std::chrono::milliseconds(31)));
    CHECK(raw->pollCount.load() == 2);
}

// cambio externo en disco con cursor Bloque quieto, sin timers ni eventos SDL.
// El procesamiento del watcher recarga y renderiza sincrónicamente (Editor::handleFileChange):
// la pantalla debe reflejar el cambio sin necesidad de deadlines visuales ni de
// render periódico.
TEST(idle_timeout_cambio_externo_en_bloque_renderiza) {
    testfw::TempFile tmp;
    tmp.write("linea uno\n");
    Harness h = makeHarness(std::make_unique<InotifyFileWatcher>());
    CHECK(h.ed->loadIntoActiveBuffer(tmp.path));
    CHECK(h.ed->getStateForTesting() == State::Navegacion);

    h.loop->idleStep(clk::now());
    CHECK(h.gui->lastCursor().shape == FrameCursorShape::Block);

    const int base = h.gui->renderCount;
    // Asienta el reloj de servicio del watcher (primera llamada: epoch -> debida)
    // sin cambios pendientes: no renderiza.
    CHECK(!h.loop->idleOnTimeout(clk::now()));
    CHECK(h.gui->renderCount == base);

    // Cambio externo (distinto tamaño para no depender de la granularidad deñ mtime)
    // mas espera de entrega inotify con reintentos.
    tmp.write("linea uno modificada desde otro programa\nexterna dos\n");
    bool reloaded = false;
    for (int i = 0; i < 200 && !reloaded; ++i) {
        h.loop->idleOnTimeout(clk::now());
        reloaded = h.gui->lastChrome().message.text.find("recargado") != std::string::npos;
        if (!reloaded) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(reloaded);
    CHECK(h.gui->renderCount > base);

    // La pantalla (snapshot del último frame) refleja el contenido externo.
    bool seen = false;
    for (const auto& row : h.gui->lastContentRows())
        if (row.plain().find("modificada") != std::string::npos) seen = true;
    CHECK(seen);
}

// Cambio de buffer con las MISMAS coordenadas/estado (otro buffer en 0,0):
// el snapshot debe diferir por la identidad del buffer,
// para que el lote registre actividad intermedia y resetee el blink.
TEST(cursor_view_snapshot_incluye_identidad_de_buffer) {
    Harness h = makeHarness();
    const Editor::CursorViewSnapshot a = h.ed->cursorViewSnapshot();
    CHECK(a.state == State::Navegacion);
    CHECK(a.cursorLine == 0);
    CHECK(a.cursorCol == 0);

    h.ed->executeCommand("buffer.nuevo");
    const Editor::CursorViewSnapshot b = h.ed->cursorViewSnapshot();
    CHECK(a != b);
    CHECK(a.bufferId != b.bufferId);

    // Volver al anterior: coordenadas/estado iguales al inicial y mismo
    // buffer, así que el snapshot coincide (la actividad intermedia ya se
    // registró al comparar paso a paso en el lote).
    h.ed->executeCommand("buffer.anterior");
    const Editor::CursorViewSnapshot c = h.ed->cursorViewSnapshot();
    CHECK(c == a);
    CHECK(c.bufferId == a.bufferId);
}

TEST(sdl_dummy_drivers_restaura_entorno_al_salir) {
    // La limpieza RAII restaura el entorno aunque el scope termine por
    // return/return temprano o excepción, sin depender del flujo normal.
    ::setenv("SDL_VIDEODRIVER", "orig_video", 1);
    ::unsetenv("SDL_AUDIODRIVER");
    {
        SdlDummyDrivers env;
        CHECK(std::string(std::getenv("SDL_VIDEODRIVER")) == "dummy");
        CHECK(std::string(std::getenv("SDL_AUDIODRIVER")) == "dummy");
    }
    const char* video = std::getenv("SDL_VIDEODRIVER");
    CHECK(video && std::string(video) == "orig_video");
    CHECK(std::getenv("SDL_AUDIODRIVER") == nullptr);
}
