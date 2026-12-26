CXX := g++

.DEFAULT_GOAL := all

# Flags por defecto de compilacion. -Wpedantic agrega chequeos del
# estandar; se dejan en "modo aviso" (sin -Werror) para no cortar el build
# ante un aviso de un GCC/Clang nuevo en CI.
# -Isrc : los includes son rutas relativas a src/ ("document/Document.h",
# "app/Editor.h", "platform/tty/Terminal.h"), asi que se compila desde la raiz.
CXXFLAGS := -std=c++17 -Wall -Wextra -Wpedantic -Isrc -MMD -MP -pthread

# --- Portabilidad X11 (build sin X11) ---
# WITH_X11=1 (default si hay headers de X11) compila X11Clipboard y linkea
# -lX11. WITH_X11=0 excluye X11Clipboard.cpp/tests x11 y el factory cae a
# NullClipboard; MouseButton.cpp compila su stub sin X11 (ver #ifdef
# HAVE_X11). Override: make WITH_X11=0 / make WITH_X11=1.
WITH_X11 ?= $(shell test -f /usr/include/X11/Xlib.h && echo 1 || echo 0)
ifeq ($(WITH_X11),1)
CXXFLAGS += -DHAVE_X11
X11_LIBS := -lX11
else
X11_LIBS :=
endif

# --- GUI SDL2 (binario único con --gui) ---
# WITH_SDL2=1 (default si hay headers de SDL2) compila platform/gui +
# rendering/gui y linkea -lSDL2. WITH_SDL2=0 deja los stubs compilados
# en modo no-op: `maestro --gui` avisa por stderr y sale 1.
# Override: make WITH_SDL2=0 / make WITH_SDL2=1.
WITH_SDL2 ?= $(shell test -f /usr/include/SDL2/SDL.h && echo 1 || echo 0)
ifeq ($(WITH_SDL2),1)
CXXFLAGS += -DHAVE_SDL2
SDL_LIBS := -lSDL2
else
SDL_LIBS :=
endif

# --- Texto GUI (SDL_ttf) ---
# WITH_SDL2_TTF: opción pública del usuario (1). Sin especificar vale 1 si
# WITH_SDL2=1. Solo se acepta 1: con GUI, SDL_ttf es obligatorio.
# HAVE_SDL2_TTF: definición interna (0/1) que indica si se compila el
# soporte de texto. No pasar HAVE_SDL2_TTF=... por línea de comandos;
# usar WITH_SDL2_TTF. El código usa #ifdef HAVE_SDL2_TTF y linkea
# -lSDL2_ttf solo cuando HAVE_SDL2_TTF=1.
# SDL_ttf es OBLIGATORIO para una GUI utilizable: sin texto no se ve el
# documento y el editor queda ciego (los fills/cursor se pintan, los glifos
# no). Por eso WITH_SDL2=1 exige libsdl2-dev y libsdl2-ttf-dev y el build
# falla con $(error ...) si faltan, en vez de degradar en silencio; ni
# siquiera hay opt-out (WITH_SDL2_TTF=0 con GUI es error). La fuente se
# busca en runtime (ver GuiFont: MAESTRO_FONT o candidatos del sistema
# como DejaVuSansMono).
HAVE_SDL2_HDR := $(shell test -f /usr/include/SDL2/SDL.h && echo 1 || echo 0)
HAVE_SDL2_TTF_HDR := $(shell test -f /usr/include/SDL2/SDL_ttf.h && echo 1 || echo 0)
HAVE_SDL2_TTF := 0
ifeq ($(WITH_SDL2),1)
# Sin headers SDL no hay GUI: se nombran AMBAS librerías (la ttf depende de
# la base; en Debian/Ubuntu un solo `apt install libsdl2-ttf-dev` trae todo).
ifneq ($(HAVE_SDL2_HDR),1)
$(error WITH_SDL2=1 requiere libsdl2-dev y libsdl2-ttf-dev (falta /usr/include/SDL2/SDL.h). Sin SDL no hay GUI y sin SDL_ttf la GUI no muestra texto)
endif
ifeq ($(origin WITH_SDL2_TTF),undefined)
ifneq ($(HAVE_SDL2_TTF_HDR),1)
$(error WITH_SDL2=1 requiere libsdl2-ttf-dev (falta /usr/include/SDL2/SDL_ttf.h). Sin SDL_ttf la GUI no muestra texto y no sirve para editar)
endif
WITH_SDL2_TTF := 1
endif
ifeq ($(WITH_SDL2_TTF),1)
ifneq ($(HAVE_SDL2_TTF_HDR),1)
$(error WITH_SDL2_TTF=1 requiere libsdl2-ttf-dev (falta /usr/include/SDL2/SDL_ttf.h))
endif
HAVE_SDL2_TTF := 1
CXXFLAGS += -DHAVE_SDL2_TTF
SDL_LIBS += -lSDL2_ttf
else ifneq ($(WITH_SDL2_TTF),0)
$(error WITH_SDL2_TTF debe ser 0 o 1 (recibido '$(WITH_SDL2_TTF)'))
else
$(error WITH_SDL2_TTF=0 no permitido con WITH_SDL2=1: la GUI requiere SDL_ttf (sin texto no muestra el documento))
endif
else
# Sin SDL2 no hay GUI ni texto; se acepta 0 o sin especificar.
ifneq ($(origin WITH_SDL2_TTF),undefined)
ifneq ($(WITH_SDL2_TTF),0)
$(error WITH_SDL2_TTF=1 requiere WITH_SDL2=1 (SDL_ttf depende de SDL2))
endif
endif
endif

# El binario final se llama "maestro" y vive en build/: el punto de
# entrada del proyecto para el usuario es el script wrapper ./maestro en
# la raiz (ver README), que decide si compila+abre el editor o delega en
# `make test` / `make test-sanitize` / `make clean`. Compilar el binario
# DENTRO de build/ evita que colisione en el filesystem con ese script.
BIN := build/maestro
# Program sources por capa (app / document / layout / syntax / rendering /
# platform / filesystem / diagnostics, todas bajo src/).
SRC := $(wildcard src/app/*.cpp src/config/*.cpp src/document/*.cpp src/layout/*.cpp src/syntax/*.cpp src/rendering/*.cpp src/rendering/frame/*.cpp src/rendering/tty/*.cpp src/rendering/gui/*.cpp src/platform/*.cpp src/platform/tty/*.cpp src/platform/gui/*.cpp src/platform/clipboard/*.cpp src/filesystem/*.cpp src/diagnostics/*.cpp)
ifeq ($(WITH_X11),0)
SRC := $(filter-out src/platform/clipboard/X11Clipboard.cpp,$(SRC))
endif

# --- Tests ---
# Los tests se agrupan por nivel: unit/ (document/layout puros),
# interaction/ (usan app/), rendering/ (Renderer/StatusBar/Theme) y e2e/
# (flujo completo); los helpers (test_framework.h, FakeClipboard.h) viven en
# helpers/. test_main.cpp es el runner en la raiz de tests/.
TEST_DIR := tests
TEST_INC := -I$(TEST_DIR) -I$(TEST_DIR)/helpers
# bench_*.cpp son benchmarks standalone con main() propio: no forman parte
# de la suite TEST() y se excluyen para no duplicar main con test_main.cpp.
TEST_PERF_SRCS := $(filter-out $(TEST_DIR)/performance/bench_%.cpp, $(wildcard $(TEST_DIR)/performance/*.cpp))
TEST_SRC_ALL := $(TEST_DIR)/test_main.cpp \
            $(wildcard $(TEST_DIR)/unit/*.cpp) \
            $(wildcard $(TEST_DIR)/interaction/*.cpp) \
            $(TEST_PERF_SRCS) \
            $(wildcard $(TEST_DIR)/rendering/*.cpp) \
            $(wildcard $(TEST_DIR)/e2e/*.cpp) \
            $(wildcard $(TEST_DIR)/integration/*.cpp) \
            $(wildcard $(TEST_DIR)/integration/x11_clipboard/*.cpp)
# make test = todo menos performance (incluye rendering: ~2s, 175 tests).
# Performance queda solo en test-all / test-performance.
TEST_SRC := $(TEST_DIR)/test_main.cpp \
            $(wildcard $(TEST_DIR)/unit/*.cpp) \
            $(wildcard $(TEST_DIR)/interaction/*.cpp) \
            $(wildcard $(TEST_DIR)/rendering/*.cpp) \
            $(wildcard $(TEST_DIR)/e2e/*.cpp) \
            $(wildcard $(TEST_DIR)/integration/*.cpp) \
            $(wildcard $(TEST_DIR)/integration/x11_clipboard/*.cpp)
TEST_SRC_PERF := $(TEST_DIR)/test_main.cpp \
            $(TEST_PERF_SRCS)
TEST_SRC_TERM := $(TEST_DIR)/test_main.cpp \
            $(wildcard $(TEST_DIR)/rendering/*.cpp)
ifeq ($(WITH_X11),0)
TEST_SRC_ALL := $(filter-out $(TEST_DIR)/integration/x11_clipboard/%,$(TEST_SRC_ALL))
TEST_SRC := $(filter-out $(TEST_DIR)/integration/x11_clipboard/%,$(TEST_SRC))
endif
TEST_BIN := build/edit_tests
TEST_BIN_ALL := build/edit_tests_all
TEST_BIN_PERF := build/edit_tests_performance
TEST_BIN_TERM := build/edit_tests_terminal

# --- Build normal (build/) y sanitizado (build-san/) ---
# Compilar con -fsanitize requiere que TODOS los objetos (y el link) usen
# las flags de sanitizer. Reusar los .o limpios mezclaria objetos
# sanitizados y no-sanitizados, que es incorrecto e indefinido. Por eso
# cada configuración escribe sus .o/.d en su propio directorio.
#
# Los objetos son PLANOS en build/ (basename): los nombres de .cpp son
# unicos entre capas (Document.cpp solo en document/, Editor.cpp solo en
# app/, Terminal.cpp solo en platform/tty/), asi que no hay colisiones.
#
# Uso:
#   make            build normal: build/maestro
#   make test       compila y ejecuta la suite (build/)
#   make sanitize   build con -fsanitize=address,undefined (build-san/)
#   make test-sanitize  compila y ejecuta la suite sanitizada
#
# El uso recomendado para el dia a dia es el wrapper ./maestro (ver
# raiz del repo): ./maestro <archivo>, ./maestro test, ./maestro
# test-sanitize, ./maestro clean.
OBJ := $(addprefix build/,$(notdir $(SRC:.cpp=.o)))
TEST_OBJ := $(addprefix build/,$(notdir $(TEST_SRC:.cpp=.o)))
TEST_OBJ_ALL := $(addprefix build/,$(notdir $(TEST_SRC_ALL:.cpp=.o)))
TEST_OBJ_PERF := $(addprefix build/,$(notdir $(TEST_SRC_PERF:.cpp=.o)))
TEST_OBJ_TERM := $(addprefix build/,$(notdir $(TEST_SRC_TERM:.cpp=.o)))
# Fuentes del programa enlazadas en los tests (sin el main).
OBJ_NO_MAIN := $(filter-out build/main.o,$(OBJ))

SAN_BIN := build-san/maestro
SAN_TEST_BIN := build-san/edit_tests
SAN_TEST_BIN_ALL := build-san/edit_tests_all
SAN_TEST_BIN_PERF := build-san/edit_tests_performance
SAN_TEST_BIN_TERM := build-san/edit_tests_terminal
TEST_ONE_BIN_DEFAULT = $(if $(SAN),$(SAN_TEST_BIN),$(TEST_BIN))
TEST_ONE_BIN_ALL = $(if $(SAN),$(SAN_TEST_BIN_ALL),$(TEST_BIN_ALL))
TEST_ONE_BIN_TERM = $(if $(SAN),$(SAN_TEST_BIN_TERM),$(TEST_BIN_TERM))
TEST_ONE_BIN_PERF = $(if $(SAN),$(SAN_TEST_BIN_PERF),$(TEST_BIN_PERF))
TEST_ONE_BIN = $(if $(filter all,$(SUITE)),$(TEST_ONE_BIN_ALL),$(if $(filter term terminal,$(SUITE)),$(TEST_ONE_BIN_TERM),$(if $(filter perf performance,$(SUITE)),$(TEST_ONE_BIN_PERF),$(TEST_ONE_BIN_ALL))))
SAN_OBJ := $(addprefix build-san/,$(notdir $(SRC:.cpp=.o)))
SAN_TEST_OBJ := $(addprefix build-san/,$(notdir $(TEST_SRC:.cpp=.o)))
SAN_TEST_OBJ_ALL := $(addprefix build-san/,$(notdir $(TEST_SRC_ALL:.cpp=.o)))
SAN_TEST_OBJ_PERF := $(addprefix build-san/,$(notdir $(TEST_SRC_PERF:.cpp=.o)))
SAN_TEST_OBJ_TERM := $(addprefix build-san/,$(notdir $(TEST_SRC_TERM:.cpp=.o)))
SAN_OBJ_NO_MAIN := $(filter-out build-san/main.o,$(SAN_OBJ))

# Flags extra para el build sanitizado (compilacion y link).
SANFLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer -g

# --- Build optimizado (build-opt/) ---
# Igual que el build sanitizado, usa su propio directorio de objetos para no
# mezclar .o compilados con flags distintas (-O2 vs sin optimizar).
OPTFLAGS := -O2
OPT_BIN := build-opt/maestro
OPT_OBJ := $(addprefix build-opt/,$(notdir $(SRC:.cpp=.o)))

# Los directorios build/ y build-san/ se declaran como prerequisito
# ORDER-ONLY (| build): hacen falta para poder escribir los .o (y los
# binarios finales, que ahora tambien viven adentro), pero su mtime NO
# debe invalidar los objetos. Si fueran prerequisito normal, el
# directorio se actualiza al escribir cada .o y quedaria mas nuevo que los
# objetos anteriores, provocando un rebuild perpetuo en cada `make`.
build/%.o: src/app/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/config/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/document/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/layout/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/syntax/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/rendering/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/rendering/frame/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/rendering/tty/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/rendering/gui/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/platform/tty/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/platform/gui/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/platform/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/platform/clipboard/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/filesystem/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: src/diagnostics/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: tests/%.cpp | build
	$(CXX) $(CXXFLAGS) $(TEST_INC) -c $< -o $@

build/%.o: tests/unit/%.cpp | build
	$(CXX) $(CXXFLAGS) $(TEST_INC) -c $< -o $@

build/%.o: tests/interaction/%.cpp | build
	$(CXX) $(CXXFLAGS) $(TEST_INC) -c $< -o $@

build/%.o: tests/e2e/%.cpp | build
	$(CXX) $(CXXFLAGS) $(TEST_INC) -c $< -o $@

build/%.o: tests/performance/%.cpp | build
	$(CXX) $(CXXFLAGS) $(TEST_INC) -c $< -o $@

build/%.o: tests/rendering/%.cpp | build
	$(CXX) $(CXXFLAGS) $(TEST_INC) -c $< -o $@

build/%.o: tests/integration/%.cpp | build
	$(CXX) $(CXXFLAGS) $(TEST_INC) -c $< -o $@

build/%.o: tests/integration/x11_clipboard/%.cpp | build
	$(CXX) $(CXXFLAGS) $(TEST_INC) -c $< -o $@

build-san/%.o: src/app/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/config/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/document/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/layout/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/syntax/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/rendering/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/rendering/frame/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/rendering/tty/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/rendering/gui/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/platform/tty/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/platform/gui/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/platform/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/platform/clipboard/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/filesystem/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: src/diagnostics/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) -c $< -o $@

build-san/%.o: tests/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) $(TEST_INC) -c $< -o $@

build-san/%.o: tests/unit/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) $(TEST_INC) -c $< -o $@

build-san/%.o: tests/interaction/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) $(TEST_INC) -c $< -o $@

build-san/%.o: tests/e2e/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) $(TEST_INC) -c $< -o $@

build-san/%.o: tests/performance/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) $(TEST_INC) -c $< -o $@

build-san/%.o: tests/rendering/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) $(TEST_INC) -c $< -o $@

build-san/%.o: tests/integration/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) $(TEST_INC) -c $< -o $@

build-san/%.o: tests/integration/x11_clipboard/%.cpp | build-san
	$(CXX) $(CXXFLAGS) $(SANFLAGS) $(TEST_INC) -c $< -o $@

build-opt/%.o: src/app/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/config/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/document/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/layout/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/syntax/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/rendering/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/rendering/frame/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/rendering/tty/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/rendering/gui/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/platform/tty/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/platform/gui/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/platform/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/platform/clipboard/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/filesystem/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

build-opt/%.o: src/diagnostics/%.cpp | build-opt
	$(CXX) $(CXXFLAGS) $(OPTFLAGS) -c $< -o $@

# ---- Configuración de usuario (maestro.conf) ----
# TARGET_HOME: con sudo, el home del usuario que invocó (SUDO_USER), no
# /root. Si SUDO_USER no se puede resolver se usa HOME.
TARGET_HOME := $(shell if [ -n "$$SUDO_USER" ] && [ "$$SUDO_USER" != "root" ]; then getent passwd "$$SUDO_USER" 2>/dev/null | cut -d: -f6; else printf '%s' "$$HOME"; fi)

# Creación idempotente de $XDG_CONFIG_HOME/maestro/maestro.conf (o
# ~/.config/maestro/maestro.conf) sin sobrescribir nunca una existente.
# Con DESTDIR definido se difiere al primer inicio del binario instalado.
#
# Detalles de la receta (los comentarios shell NO van dentro: la receta es
# una sola invocación unida por backslashes y una línea de comentario sin
# backslash la partiría en varias, perdiendo las variables):
# - parent_existed: el directorio padre (.config o XDG_CONFIG_HOME) puede
#   haber sido creado por root bajo sudo; se registra si existía para
#   corregir su propiedad después (chown de todo lo creado).
# - La creación del archivo captura stderr: si falla y el archivo NO
#   apareció, es un error real (se aborta con mensaje); si el archivo
#   apareció entre medio, otra instancia lo creó en la carrera (set -C no
#   lo sobrescribe) y no es error.
# - Bajo sudo real, uid/gid de SUDO_USER son obligatorios y el chown de
#   cfg_dir, cfg_file y (si se creó) del padre no puede fallar en
#   silencio: un maestro.conf raíz impediría personalizarlo.
ensure-user-config:
	@if [ -n "$(strip $(DESTDIR))" ]; then exit 0; fi; \
	user_home="$(TARGET_HOME)"; \
	xdg="$$XDG_CONFIG_HOME"; \
	if [ -n "$$SUDO_USER" ] && [ "$$SUDO_USER" != "root" ]; then \
	  case "$$xdg" in /root|/root/*) xdg="";; esac; \
	fi; \
	if [ -n "$$xdg" ]; then cfg_dir="$$xdg/maestro"; parent_dir="$$xdg"; \
	else \
	  if [ -n "$$SUDO_USER" ] && [ "$$SUDO_USER" != "root" ] && \
	     { [ -z "$$user_home" ] || [ "$$user_home" = "/root" ]; }; then \
	    exit 0; \
	  fi; \
	  cfg_dir="$$user_home/.config/maestro"; parent_dir="$$user_home/.config"; \
	fi; \
	parent_existed=0; \
	if [ -d "$$parent_dir" ]; then parent_existed=1; fi; \
	mkdir -p "$$cfg_dir" || { \
	  echo "maestro: no se pudo crear $$cfg_dir" >&2; exit 1; }; \
	cfg_file="$$cfg_dir/maestro.conf"; \
	if [ ! -e "$$cfg_file" ] && [ ! -L "$$cfg_file" ]; then \
	  err=$$( { ( set -C; printf '%s\n' \
	    '# Configuración de hotkeys de Maestro' \
	    '#' \
	    '# Este archivo lista todos los comandos con su hotkey por defecto,' \
	    '# comentadas. Para personalizar uno: descomentá su línea (quitá el #' \
	    '# del inicio) y cambiá la hotkey. Lo que no se descomente conserva el' \
	    '# valor por defecto.' \
	    '#' \
	    '# Formato: <comando>: <hotkey>  (una asignación por línea)' \
	    '#' \
	    '# - Una hotkey tiene un bloque o dos; un bloque es una tecla con sus' \
	    '#   modificadores naturales (ctrl, también control/ctl; alt; shift).' \
	    '# - Dos bloques sólo con el token prefix: "buffer.guardar: prefix s".' \
	    '#   El token prefix se expande a la tecla prefijo (ver la línea' \
	    '#   prefix): los comandos escritos con él siguen al prefijo si lo' \
	    '#   cambiás. Los comandos cuyo atajo por defecto empieza con el' \
	    '#   prefijo (app.salir, buffer.*, git.status, theme.toggle, ...) deben' \
	    '#   seguir usándolo.' \
	    '# - Teclas: letras, dígitos, signos, space, tab, enter, esc,' \
	    '#   backspace, delete, up/down/left/right/home/end/pageup/pagedown.' \
	    '# - Modificadores admitidos (los que TTY y GUI pueden representar):' \
	    '#   ctrl/alt con letras y navegación; shift con letras, tab y' \
	    '#   navegación; ctrl+alt con letras y navegación. ctrl+i/j/m/h y' \
	    '#   ctrl+shift no se distinguen en el terminal; dígitos, signos y' \
	    '#   space/enter/esc/backspace/delete sólo van sin modificadores.' \
	    '# - Mayúsculas y espacios son cosméticos: CONTROL+K == ctrl+k.' \
	    '# - Las líneas que empiezan con # son comentarios.' \
	    '# - Los errores no impiden arrancar: se avisan en la barra de mensajes' \
	    '#   y el detalle queda en maestro.log (misma carpeta; se borra si la' \
	    '#   configuración está correcta).' \
	    '#' \
	    '# Comandos y hotkeys por defecto:' \
	    '' \
	    '# --- Tecla prefijo ---' \
	    '# prefix: ctrl+k' \
	    '' \
	    '# --- Aplicación y archivo ---' \
	    '# app.salir: prefix q' \
	    '# app.salir.forzado: prefix ctrl+q' \
	    '# archivo.renombrar: prefix r' \
	    '' \
	    '# --- Buffers ---' \
	    '# buffer.nuevo: prefix n' \
	    '# buffer.abrir: prefix o' \
	    '# buffer.guardar: prefix s' \
	    '# buffer.guardar.como: prefix ctrl+s' \
	    '# buffer.cerrar: prefix w' \
	    '# buffer.cerrar.forzado: prefix ctrl+w' \
	    '# buffer.anterior: prefix b' \
	    '# buffer.selector: prefix t' \
	    '' \
	    '# --- Cursor ---' \
	    '# cursor.mover.arriba: up' \
	    '# cursor.mover.abajo: down' \
	    '# cursor.mover.izquierda: left' \
	    '# cursor.mover.derecha: right' \
	    '# cursor.mover.inicio: home' \
	    '# cursor.mover.fin: end' \
	    '# cursor.pagina.arriba: pageup' \
	    '# cursor.pagina.abajo: pagedown' \
	    '' \
	    '# --- Navegación ---' \
	    '# navegacion.interaccion: i' \
	    '# navegacion.seleccion: s' \
	    '# navegacion.buscar: f' \
	    '# navegacion.ir_a_fila: g' \
	    '# navegacion.palabra.atras: j' \
	    '# navegacion.palabra.adelante: k' \
	    '# navegacion.pegar: p' \
	    '# navegacion.indentar: }' \
	    '# navegacion.desindentar: {' \
	    '' \
	    '# --- Selección ---' \
	    '# seleccion.total: a' \
	    '# seleccion.copiar: c' \
	    '# seleccion.cortar: x' \
	    '# seleccion.indentar: tab' \
	    '# seleccion.desindentar: shift+tab' \
	    '# seleccion.j: shift+j' \
	    '# seleccion.k: shift+k' \
	    '' \
	    '# --- Edición ---' \
	    '# edicion.deshacer: ctrl+u' \
	    '# edicion.rehacer: ctrl+y' \
	    '' \
	    '# --- Vista y tema ---' \
	    '# vista.scroll.arriba: ctrl+up' \
	    '# vista.scroll.abajo: ctrl+down' \
	    '# theme.toggle: prefix l' \
	    '' \
	    '# --- Otros ---' \
	    '# bracket.jump: prefix m' \
	    '# git.status: prefix g' \
	    > "$$cfg_file" ) 2>&1; } ); \
	  if [ -n "$$err" ]; then \
	    if [ ! -e "$$cfg_file" ] && [ ! -L "$$cfg_file" ]; then \
	      echo "maestro: no se pudo crear $$cfg_file: $$err" >&2; \
	      exit 1; \
	    fi; \
	  fi; \
	fi; \
	if [ -n "$$SUDO_USER" ] && [ "$$(id -u)" -eq 0 ]; then \
	  uid=$$(id -u "$$SUDO_USER" 2>/dev/null || true); \
	  gid=$$(id -g "$$SUDO_USER" 2>/dev/null || true); \
	  if [ -z "$$uid" ] || [ -z "$$gid" ]; then \
	    echo "maestro: no se pudo resolver uid/gid de '$$SUDO_USER'" >&2; \
	    exit 1; \
	  fi; \
	  chown "$$uid:$$gid" "$$cfg_dir" "$$cfg_file" || { \
	    echo "maestro: chown de $$cfg_dir falló" >&2; exit 1; }; \
	  if [ "$$parent_existed" = "0" ]; then \
	    chown "$$uid:$$gid" "$$parent_dir" || { \
	      echo "maestro: chown de $$parent_dir falló" >&2; exit 1; }; \
	  fi; \
	fi

# Default (make a secas): compila el editor y asegura maestro.conf.
all: $(BIN) ensure-user-config

.PHONY: ensure-user-config

build build-san build-opt:
	@mkdir -p $@

$(BIN): $(OBJ) | build
	$(CXX) $(OBJ) -o $(BIN) -pthread $(X11_LIBS) $(SDL_LIBS)

$(OPT_BIN): $(OPT_OBJ) | build-opt
	$(CXX) $(OPTFLAGS) $(OPT_OBJ) -o $(OPT_BIN) -pthread $(X11_LIBS) $(SDL_LIBS)

$(TEST_BIN): $(TEST_OBJ) $(OBJ_NO_MAIN) | build
	$(CXX) $(TEST_OBJ) $(OBJ_NO_MAIN) -o $(TEST_BIN) -pthread $(X11_LIBS) $(SDL_LIBS)

$(TEST_BIN_ALL): $(TEST_OBJ_ALL) $(OBJ_NO_MAIN) | build
	$(CXX) $(TEST_OBJ_ALL) $(OBJ_NO_MAIN) -o $(TEST_BIN_ALL) -pthread $(X11_LIBS) $(SDL_LIBS)

$(TEST_BIN_PERF): $(TEST_OBJ_PERF) $(OBJ_NO_MAIN) | build
	$(CXX) $(TEST_OBJ_PERF) $(OBJ_NO_MAIN) -o $(TEST_BIN_PERF) -pthread $(X11_LIBS) $(SDL_LIBS)

$(TEST_BIN_TERM): $(TEST_OBJ_TERM) $(OBJ_NO_MAIN) | build
	$(CXX) $(TEST_OBJ_TERM) $(OBJ_NO_MAIN) -o $(TEST_BIN_TERM) -pthread $(X11_LIBS) $(SDL_LIBS)

$(SAN_BIN): $(SAN_OBJ) | build-san
	$(CXX) $(SANFLAGS) $(SAN_OBJ) -o $(SAN_BIN) -pthread $(X11_LIBS) $(SDL_LIBS)

$(SAN_TEST_BIN): $(SAN_TEST_OBJ) $(SAN_OBJ_NO_MAIN) | build-san
	$(CXX) $(SANFLAGS) $(SAN_TEST_OBJ) $(SAN_OBJ_NO_MAIN) -o $(SAN_TEST_BIN) -pthread $(X11_LIBS) $(SDL_LIBS)

$(SAN_TEST_BIN_ALL): $(SAN_TEST_OBJ_ALL) $(SAN_OBJ_NO_MAIN) | build-san
	$(CXX) $(SANFLAGS) $(SAN_TEST_OBJ_ALL) $(SAN_OBJ_NO_MAIN) -o $(SAN_TEST_BIN_ALL) -pthread $(X11_LIBS) $(SDL_LIBS)

$(SAN_TEST_BIN_PERF): $(SAN_TEST_OBJ_PERF) $(SAN_OBJ_NO_MAIN) | build-san
	$(CXX) $(SANFLAGS) $(SAN_TEST_OBJ_PERF) $(SAN_OBJ_NO_MAIN) -o $(SAN_TEST_BIN_PERF) -pthread $(X11_LIBS) $(SDL_LIBS)

$(SAN_TEST_BIN_TERM): $(SAN_TEST_OBJ_TERM) $(SAN_OBJ_NO_MAIN) | build-san
	$(CXX) $(SANFLAGS) $(SAN_TEST_OBJ_TERM) $(SAN_OBJ_NO_MAIN) -o $(SAN_TEST_BIN_TERM) -pthread $(X11_LIBS) $(SDL_LIBS)

edit-san: $(SAN_BIN)

test-san: $(SAN_TEST_BIN)

test-san-all: $(SAN_TEST_BIN_ALL)

test-san-perf: $(SAN_TEST_BIN_PERF)

test-san-term: $(SAN_TEST_BIN_TERM)

sanitize: edit-san test-san

test: $(TEST_BIN)
	./$(TEST_BIN)

test-all: $(TEST_BIN_ALL)
	./$(TEST_BIN_ALL)

test-performance: $(TEST_BIN_PERF)
	./$(TEST_BIN_PERF)

test-terminal-graphics: $(TEST_BIN_TERM)
	./$(TEST_BIN_TERM)

# AVISO: compilar la suite sanitizada es LENTO (cada .o se compila dos
# veces, la segunda con ASan/UBSan). No correrlo por defecto; solo cuando
# lo pida el usuario o lo exija el CI.
test-sanitize: test-san
	./$(SAN_TEST_BIN)

test-sanitize-all: test-san-all
	./$(SAN_TEST_BIN_ALL)

test-sanitize-performance: test-san-perf
	./$(SAN_TEST_BIN_PERF)

test-sanitize-terminal-graphics: test-san-term
	./$(SAN_TEST_BIN_TERM)

test-one-one-bin = $(if $(SAN),build-san/edit_tests_one,build/edit_tests_one)
test-one-core-objs = $(if $(SAN),$(SAN_OBJ_NO_MAIN),$(OBJ_NO_MAIN))
test-one-build-dir = $(if $(SAN),build-san,build)
test-one-flags = $(if $(SAN),$(CXXFLAGS) $(SANFLAGS),$(CXXFLAGS))

test-one: $(test-one-core-objs) | $(test-one-build-dir)
	@if [ -z "$(FILTER)" ]; then \
		echo "Error: Debes especificar FILTER. Ejemplo: make test-one FILTER='rsel_no_selection'"; \
		echo "  FILTER usa patron gtest ( * : - ). Ej: '*renderer*', 'rsel_*:-*utf8*'"; \
		echo "  Opcional: SAN=1 para sanitizers"; \
		exit 1; \
	fi
	@set -e; \
	CORE="$$FILTER"; \
	KEY=$$(echo "$(FILTER)" | sed -E 's/[^a-zA-Z0-9_]+/ /g' | awk '{print $$1}'); \
	if [ -z "$$KEY" ]; then KEY="*"; fi; \
	FILES=""; \
	if [ "$$KEY" != "*" ]; then \
		FILES=$$(grep -rl "TEST[[:space:]]*($$KEY" tests --include="*.cpp" 2>/dev/null | tr '\n' ' '); \
		if [ -z "$$FILES" ]; then FILES=$$(grep -rl "$$KEY" tests --include="*.cpp" 2>/dev/null | tr '\n' ' '); fi; \
		if [ -z "$$FILES" ]; then FILES=$$(find tests -type f -name "*$$KEY*.cpp" 2>/dev/null | tr '\n' ' '); fi; \
	fi; \
	if [ -z "$$FILES" ]; then \
		echo "No se detecto archivo para '$$KEY', compilando suite completa..."; \
		$(MAKE) --no-print-directory $(TEST_ONE_BIN) SAN="$(SAN)" SUITE="$(SUITE)"; \
		./$(TEST_ONE_BIN) --gtest_filter="$(FILTER)"; \
		exit 0; \
	fi; \
	echo "Compilando solo: $$FILES"; \
	OBJS=""; \
	for f in $$FILES tests/test_main.cpp; do \
		o="$(test-one-build-dir)/$$(basename $${f%.cpp}.o)"; \
		echo "  CC $$f -> $$o"; \
		$(CXX) $(test-one-flags) $(TEST_INC) -c "$$f" -o "$$o"; \
		OBJS="$$OBJS $$o"; \
	done; \
	echo "  LINK $(test-one-one-bin)"; \
	$(CXX) $(if $(SAN),$(SANFLAGS),) $$OBJS $(test-one-core-objs) -o $(test-one-one-bin) -pthread $(X11_LIBS) $(SDL_LIBS); \
	./$(test-one-one-bin) --gtest_filter="$(FILTER)"

INSTALL_DIR ?= $(if $(strip $(TARGET_HOME)),$(TARGET_HOME)/.local/bin,$(if $(filter-out root,$(strip $(SUDO_USER))),,$(if $(strip $(HOME)),$(HOME)/.local/bin)))
# DESTDIR permite instalaciones staged (empaquetado): se antepone a la ruta
# de instalación y, como la config no debe crearse durante el build, la
# creación de maestro.conf se difiere al primer arranque (ver ensure-user-config).
INSTALL_BIN := $(DESTDIR)$(INSTALL_DIR)/maestro

install: $(BIN) ensure-user-config
	@if [ -z "$(strip $(INSTALL_DIR))" ]; then \
	  echo "maestro: no se pudo resolver el home del usuario de instalación" >&2; \
	  exit 1; \
	fi
	@mkdir -p $(DESTDIR)$(INSTALL_DIR)
	@install -m 755 $(BIN) $(INSTALL_BIN)
	@echo "Installed to $(INSTALL_BIN)"

# install-opt compila con -O2 en build-opt/ e instala ese binario.
install-opt: $(OPT_BIN) ensure-user-config
	@if [ -z "$(strip $(INSTALL_DIR))" ]; then \
	  echo "maestro: no se pudo resolver el home del usuario de instalación" >&2; \
	  exit 1; \
	fi
	@mkdir -p $(DESTDIR)$(INSTALL_DIR)
	@install -m 755 $(OPT_BIN) $(INSTALL_BIN)
	@echo "Installed optimized binary to $(INSTALL_BIN)"

# uninstall elimina solo $(INSTALL_BIN); no borra $(INSTALL_DIR) para
# no afectar otros binarios del usuario en ~/.local/bin
uninstall:
	@rm -f $(INSTALL_BIN)
	@echo "Uninstalled $(INSTALL_BIN)"

clean:
	rm -rf build build-san build-opt

-include $(OBJ:.o=.d) $(TEST_OBJ:.o=.d) $(TEST_OBJ_ALL:.o=.d) $(TEST_OBJ_PERF:.o=.d) $(TEST_OBJ_TERM:.o=.d) $(SAN_OBJ:.o=.d) $(SAN_TEST_OBJ:.o=.d) $(SAN_TEST_OBJ_ALL:.o=.d) $(SAN_TEST_OBJ_PERF:.o=.d) $(SAN_TEST_OBJ_TERM:.o=.d) $(OPT_OBJ:.o=.d)

.PHONY: all ensure-user-config test test-all test-performance test-terminal-graphics sanitize test-sanitize test-sanitize-all test-sanitize-performance test-sanitize-terminal-graphics clean edit-san test-san test-san-all test-san-perf test-san-term install install-opt uninstall test-one
