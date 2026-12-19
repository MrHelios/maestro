// Tests de GuiFont — elegir fuente, abrirla y medir texto.
//
// Esta parte funciona sin ventana ni pantalla: prueba la fuente por dentro,
// sin dibujar nada. Corre igual si el programa se compiló con soporte de texto
// o sin él.
//
// Qué se prueba:
//   - Sin soporte de texto, la fuente queda apagada: no carga, no mide y no
//     dibuja, pero tampoco falla ni se cae.
//   - No se abre una fuente con un tamaño inválido, y un intento fallido deja intacta la que ya estaba funcionando.
//   - Una fuente válida se abre, informa su ruta y el tamaño de una celda.
//   - Las letras no se acercan entre sí: cada carácter ocupa una celda y un
//     texto de N caracteres mide N celdas, también en sus prefijos.
//   - Vaciar los textos ya preparados o cerrar la fuente se puede repetir sin problemas.
//   - El orden de preferencia es: la ruta que indica el usuario, luego la
//     variable de entorno y por último las fuentes del sistema.
//   - Si la variable de entorno apunta a una fuente inexistente, se avisa una
//     sola vez y se sigue con las del sistema.
//   - Si el usuario indica una ruta inválida, el intento falla sin buscar alternativas.
//   - Un intento fallido de recarga conserva la fuente, el tamaño y las medidas anteriores.
//   - Un archivo que existe pero no es una fuente también falla.
//   - Se puede medir un fragmento de texto aunque no termine en fin de cadena.
//
// Lo que siempre debe cumplirse:
//   - Un intento fallido no cambia nada; la fuente anterior sigue sirviendo.
//   - La ruta del usuario manda sobre la variable de entorno y sobre el
//     sistema, y una ruta inválida no cae en alternativas.
//   - El aviso por una variable de entorno inválida aparece una sola vez por proceso.
//   - Cada carácter ocupa exactamente una celda, también en los prefijos.
//   - Medir un fragmento respeta su longitud aunque no haya fin de cadena.
//   - Sin soporte de texto todo queda apagado y las operaciones no rompen nada.
//   - Repetir el vaciado o el cierre no libera nada dos veces.

#include <cstdlib>
#include <string>
#include <string_view>

#include "test_framework.h"
#include "test_tempfile.h"

#include "rendering/gui/GuiFont.h"

#ifdef HAVE_SDL2_TTF

namespace {
struct FontEnvGuard {
    bool hadFont = false;
    std::string fontOld;
    
    FontEnvGuard() {
        if (const char* f = std::getenv("MAESTRO_FONT")) {
            hadFont = true;
            fontOld = f;
        }
        // El runner de tests no emite diagnósticos: 
        // el aviso de env sigue CONTANDO (envFontWarnings) pero no imprime 
        // (restaurado al salir, aunque el test falle antes).
        GuiFont::setEnvWarnPrintForTests(false);
        
        // Aislamiento del estado global de la política (ya-avisó + contador): 
        // cada test de política arranca en cero y mide SOLO
        // sus propias cargas, independientemente de qué tests corrieron
        // antes en el mismo proceso.
        GuiFont::resetEnvWarnStateForTests();
    }
    
    ~FontEnvGuard() {
        if (hadFont) setenv("MAESTRO_FONT", fontOld.c_str(), 1);
        else unsetenv("MAESTRO_FONT");
        GuiFont::setEnvWarnPrintForTests(true);
    }
};

const char* kDejaVuMono     = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf";
const char* kLiberationMono = "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf";

bool fontFileExists(const char* p) {
    FILE* fp = fopen(p, "rb");
    if (!fp) return false;
    fclose(fp);
    return true;
}
}  // namespace

#endif  // HAVE_SDL2_TTF

#ifndef HAVE_SDL2_TTF

TEST(guifont_sin_ttf_modo_degradado) {
    GuiFont f;
    CHECK(!f.load(16));
    CHECK(!f.ok());
    CHECK(f.cellW() == 9);
    CHECK(f.cellH() == 18);
    CHECK(f.textTexture(nullptr, "abc", 0xD4, 0xD4, 0xD4) == nullptr);
    
    // string_view tampoco crea nada (y no crashea aunque no haya NUL).
    const std::string big = "xxHELLOyy";
    CHECK(f.textTexture(nullptr, std::string_view(big.data() + 2, 5), 0xD4,0xD4, 0xD4) == nullptr);
    CHECK(f.textWidth(std::string_view(big.data() + 2, 5)) == 0);
    // Tope testeable en el stub (sin recorte real, pero consistente).
    CHECK(f.maxCacheSize() == 512u);
    
    f.setMaxCacheSizeForTests(3);
    CHECK(f.maxCacheSize() == 3u);
    
    f.setMaxCacheSizeForTests(0);
    CHECK(f.maxCacheSize() == 512u);
    CHECK(f.cacheDestroys() == 0u);
    
    f.clearCache();  // no crash
    f.clearCache();  // repetible
    f.unload();
    CHECK(!f.ok());
    CHECK(f.path().empty());
    CHECK(f.textWidth("abc") == 0);
}

#else  // HAVE_SDL2_TTF

TEST(guifont_load_invalido_no_altera_estado) {
    GuiFont f;
    CHECK(!f.load(0));
    CHECK(!f.load(-10));
    CHECK(!f.ok());
    CHECK(f.path().empty());
    CHECK(f.pixelSize() == 16);  // intacto (valor por defecto)
}

TEST(guifont_load_exitoso_metricas) {
    GuiFont f;
    if (!f.load(16)) SKIP("sin fuentes del sistema para GuiFont");
    CHECK(f.ok());
    CHECK(f.cellW() > 0);
    CHECK(f.cellH() > 0);
    CHECK(!f.path().empty());
}

// La agrupación de paintGridText renderiza una cadena completa en una sola textura.
// Para no desplazar glifos internos, GuiFont desactiva kerning al abrir: 
// cada PREFIJO debe avanzar exactamente una celda por carácter, no solo el ancho total
// AV/To/WA son pares clásicos con kerning.
// El comportamiento se verifica por la API pública (textWidth); 
// la equivalencia visual con el pintado celda a celda está cubierta en
// gui_paintgridtext_agrupado_alinea_glifos_igual_que_por_celda.
TEST(guifont_kerning_desactivado_avance_por_celda) {
    GuiFont f;
    if (!f.load(16)) SKIP("sin fuentes del sistema para GuiFont");
    const int cw = f.cellW();
    CHECK(cw > 0);
    
    for (const char* seq : {"AVATAR", "ToTo", "WMWM", ".,;:!?()[]{}"}) {
        const std::string s(seq);
        for (size_t i = 1; i <= s.size(); ++i) {
            const std::string_view prefix(s.data(), i);
            CHECK_EQ(f.textWidth(prefix), static_cast<int>(i) * cw);
        }
    }
    CHECK_EQ(f.textWidth("AV"), 2 * cw);
    CHECK_EQ(f.textWidth("To"), 2 * cw);
    CHECK_EQ(f.textWidth("WA"), 2 * cw);
    f.unload();
}

TEST(guifont_clearCache_repetido_no_falla) {
    GuiFont f;
    f.clearCache();      // sin fuente: no crash
    f.clearCache();      // repetible
    if (f.load(16)) {
        f.clearCache();  // con fuente (caché vacío): no crash
        f.clearCache();
    }
}

TEST(guifont_unload_libera_fuente) {
    GuiFont f;
    if (!f.load(16)) SKIP("sin fuentes del sistema para GuiFont");
    CHECK(f.ok());
    
    f.unload();
    CHECK(!f.ok());
    CHECK(f.path().empty());
    
    f.unload();          // repetible, no crash
    CHECK(!f.ok());
}

// Aislado: 
// el guard reinicia ya-avisó + contador, así que el ==1 de abajo prueba que ESTE test 
// disparó el aviso (no depende de cargas previas del proceso).
TEST(guifont_env_invalido_avisa_una_vez_y_falla_al_siguiente) { 
    FontEnvGuard g;
    setenv("MAESTRO_FONT", "/no/existe/maestro-test.ttf", 1);
    GuiFont f;
    
    // La env inválida es un AVISO (una vez) y se continúa: 
    // algún candidato del sistema abre y el estado queda utilizable.
    if (!f.load(16)) SKIP("sin fuentes del sistema para GuiFont");
    CHECK(f.ok());
    CHECK(!f.path().empty());
    CHECK(f.path() != std::string("/no/existe/maestro-test.ttf"));
    CHECK_EQ(f.envFontWarnings(), 1u);
    
    // Recarga/cambio de talla (lo que hace cada resize): NO re-avisa.
    if (f.load(18)) CHECK_EQ(f.envFontWarnings(), 1u);
    
    // Otro GuiFont en el mismo proceso tampoco re-avisa (por proceso).
    GuiFont f2;
    if (f2.load(16)) CHECK_EQ(f2.envFontWarnings(), 1u);
}

// La env debe ser DISTINTA del primer candidato del sistema: 
// si la env apuntara a DejaVu (primer System), el test pasaría aunque load()
// ignorara MAESTRO_FONT por completo. 
// Con Liberation (segundo candidato) la única forma de que path() sea la env es la precedencia.
TEST(guifont_env_valido_precede_al_sistema) {
    FontEnvGuard g;

    if (!fontFileExists(kLiberationMono))
        SKIP("falta LiberationMono en este sistema");
    setenv("MAESTRO_FONT", kLiberationMono, 1);
    
    GuiFont f;
    // El load con env válida NO emite avisos (solo la falla de la env).
    const unsigned long long antes = f.envFontWarnings();
    
    if (!f.load(16)) SKIP("TTF no abrió la env en este entorno");
    CHECK_EQ(f.path(), std::string(kLiberationMono));
    CHECK_EQ(f.envFontWarnings(), antes);
}

TEST(guifont_cli_prevalece_sobre_env_y_recarga_vuelve_a_resolver) {
    FontEnvGuard g;
    if (!fontFileExists(kDejaVuMono)) SKIP("falta DejaVuSansMono en este sistema");
    if (!fontFileExists(kLiberationMono))
        SKIP("falta LiberationMono en este sistema");
        
    // Env DISTINTA del primer candidato del sistema 
    // (Liberation, no DejaVu): así cada tramo del test discrimina precedencia real.
    setenv("MAESTRO_FONT", kLiberationMono, 1);
    
    GuiFont f;
    // env simple: MAESTRO_FONT precede al sistema 
    // (sin env habría caído a DejaVu, el primer System).
    if (!f.load(16)) SKIP("sin fuentes del sistema para GuiFont");
    CHECK_EQ(f.path(), std::string(kLiberationMono));
    
    // --font (ruta explícita) SIEMPRE gana: 
    // el orden de resolución es CLI > env loadWithPath no consulta env.
    if (!f.loadWithPath(20, kDejaVuMono))
        SKIP("TTF no abrió DejaVuSansMono en este entorno");
    CHECK_EQ(f.path(), std::string(kDejaVuMono));
    CHECK(f.pixelSize() == 20);
    
    // Recarga normal (sin explícita): 
    // se re-resuelve y la env vuelve a preceder a los candidatos del sistema.
    if (f.load(14)) CHECK_EQ(f.path(), std::string(kLiberationMono));
}

TEST(guifont_cli_invalida_error_sin_fallback) {
    FontEnvGuard g;
    if (!fontFileExists(kDejaVuMono)) SKIP("falta DejaVuSansMono en este sistema");
    if (!fontFileExists(kLiberationMono))
        SKIP("falta LiberationMono en este sistema");
        
    // Env válida (Liberation) DISTINTA de la fuente en uso (DejaVu, puesta por CLI): 
    // si una --font inválida cayera al env, path() pasaría de DejaVu a Liberation y el test lo detectaría.
    setenv("MAESTRO_FONT", kLiberationMono, 1);
    
    GuiFont f;
    // Estado inicial sano vía CLI explícita (no env).
    if (!f.loadWithPath(16, kDejaVuMono)) SKIP("TTF no abrió DejaVuMono en este entorno");
    CHECK(f.ok());
    CHECK_EQ(f.path(), std::string(kDejaVuMono));
    
    const int cw = f.cellW();
    const int ch = f.cellH();
    const unsigned long long warnings = f.envFontWarnings();
    // La explícita NO abre: 
    // false y SIN caída al env 
    // (que está sano y habría "salvado" la carga si hubiera fallback). 
    // Estado intacto.
    CHECK(!f.loadWithPath(18, "/no/existe/maestro-test.ttf"));
    CHECK(f.ok());
    CHECK_EQ(f.path(), std::string(kDejaVuMono));  // NO es la env (Liberation)
    CHECK_EQ(f.cellW(), cw);
    CHECK_EQ(f.cellH(), ch);
    CHECK(f.pixelSize() == 16);                    // la talla pedida tampoco se adoptó
    CHECK_EQ(f.envFontWarnings(), warnings);       // ni siquiera avisó
}

TEST(guifont_recarga_transaccional_conserva_estado) {
    GuiFont f;
    if (!f.load(16)) SKIP("sin fuentes del sistema para GuiFont");
    CHECK(f.ok());
    
    const std::string path = f.path();
    const int cw = f.cellW();
    const int ch = f.cellH();
    const unsigned long long antesMiss = f.cacheMisses();
    // (El miss count cambia solo si textTexture corre; acá solo el estado.)
    CHECK(!f.loadWithPath(20, "/no/existe/maestro-test.ttf"));
    CHECK(f.ok());
    CHECK_EQ(f.path(), path);              // misma fuente
    CHECK_EQ(f.cellW(), cw);               // mismas métricas
    CHECK_EQ(f.cellH(), ch);
    CHECK(f.pixelSize() == 16);            // la talla anterior sigue la activa
    CHECK_EQ(f.cacheMisses(), antesMiss);  // el caché no se tocó
    
    // La fuente vieja sigue REALMENTE utilizable (no solo en los getters):
    // textWidth usa la TTF_Font* viva, no un puntero colgante.
    CHECK(f.textWidth("M") > 0);
    
    // Talla inválida tampoco degrada.
    CHECK(!f.load(0));
    CHECK(f.ok());
    CHECK_EQ(f.path(), path);
    f.unload();
}

// La existencia del archivo por sí sola no basta: un .txt (o cualquier no-TTF)
// falla al abrir como fuente y NO hay fallback silencioso.
TEST(guifont_archivo_existente_no_es_fuente_falla) {
    GuiFont f;
    if (!f.load(16)) SKIP("sin fuentes del sistema para GuiFont");
    
    const std::string path = f.path();
    const int cw = f.cellW();
    const testfw::TempFile txt;
    txt.write("esto no es una fuente valida");
    CHECK(!f.loadWithPath(18, txt.path));
    CHECK(f.ok());
    CHECK_EQ(f.path(), path);
    CHECK_EQ(f.cellW(), cw);
    f.unload();
}

// string_view no NUL-terminado: textWidth respeta la longitud.
// `view` apunta al medio de un buffer mayor (el byte siguiente NO es NUL)
// la implementación debe medir "HELLO", no "HELLOyy...".
TEST(guifont_stringview_no_nul_respeta_longitud) {
    GuiFont f;
    if (!f.load(16)) SKIP("sin fuentes del sistema para GuiFont");
    
    // Prefijo recortado: si se pasara view.data() directo, TTF mediría "abX".
    const std::string buf = "abX";
    const std::string_view viewAb(buf.data(), 2);  // "ab", seguida de 'X'
    CHECK(viewAb.size() == 2u);
    CHECK(buf.data()[2] == 'X');                   // garantiza que no hay NUL tras la vista
    
    const int wAb = f.textWidth(viewAb);
    const int wAbRef = f.textWidth("ab");
    const int wAbc = f.textWidth("abX");
    CHECK(wAb > 0);
    CHECK_EQ(wAb, wAbRef);
    CHECK(wAb != wAbc);

    // Segmento interior sin NUL al final de la vista.
    const std::string big = "xxHELLOyy";
    const std::string_view viewHello(big.data() + 2, 5);  // "HELLO"
    CHECK(big.data()[7] == 'y');                          // el byte tras la vista no es NUL
    CHECK_EQ(f.textWidth(viewHello), f.textWidth("HELLO"));
}

#endif  // HAVE_SDL2_TTF
