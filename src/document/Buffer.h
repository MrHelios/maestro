#pragma once

#include <optional>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <vector>

#include "document/Document.h"
#include "document/Cursor.h"
#include "document/Selection.h"
#include "base/SmallVec.h"
#include "layout/Viewport.h"
#include "syntax/SyntaxCache.h"

// Tipo de operacion atomica registrada en una entrada de historial.
// Cada Edit es REVERSIBLE: guarda que hacer y como deshacerlo, sin copiar el documento
//
//   Insert    : se inserto `text` en [start, end)
//   Delete    : se borro `text` de [start, end)
//   SplitLine : Enter partio la linea en `start` ('\n' insertado ahi)
//   MergeLine : se fundio start.line con la linea siguiente ('\n' borrado)
enum class EditType {
    Insert,
    Delete,
    SplitLine,
    MergeLine,
};

struct Edit {
    EditType type;
    Position start;
    Position end;
    std::string text;
};

// Una operacion de undo/redo: 
// la lista de edits aplicadas (en orden) mas el estado de cursor/seleccion/'\n' final ANTES y DESPUES del grupo.
// Undo aplica las edits en reversa y restaura el "antes"; 
// redo las reaplica y restaura el "despues".
struct HistoryEntry {
    // El caso dominante es UNA edit por entrada (cada tecla):
    // el primer Edit vive INLINE en la propia entrada y solo las operaciones multi-edit
    // (reemplazo de seleccion, indentacion, pegado sobre seleccion, ...) 
    // piden memoria al heap.
    SmallVec<Edit, 1> edits;

    Position cursorBefore{0, 0};
    Position cursorAfter{0, 0};

    std::optional<Selection> selectionBefore;
    std::optional<Selection> selectionAfter;

    // Estado del '\n' final antes/despues. 
    // El flag no se puede deducir del vector de lineas, 
    // asi que viaja junto a las edits para que undo/redo no lo desincronice.
    bool endsWithNewlineBefore = false;
    bool endsWithNewlineAfter = false;
};

// Buffer representa el estado completo y AUTOCONTENIDO de un archivo
// que el usuario esta editando. (puede estar guardado o no)
//
// Cada buffer tiene SU PROPIO Documento, Cursor, Viewport, seleccion,
// historial de undo/redo, nombre de archivo, bandera modified_ y
// estado de "seleccion total".
//
// El Editor mantiene una coleccion de Buffer y un buffer activo
class Buffer {
public:
    static constexpr size_t MAX_UNDO = 1000;

    Buffer();
    Buffer(const Buffer& other);
    Buffer(Buffer&& other) noexcept;

    Buffer& operator=(const Buffer& other);
    Buffer& operator=(Buffer&& other) noexcept;

    Document document;
    Cursor cursor;
    Viewport viewport;

    // Scroll manual: si true, el viewport se desplazó por UI
    // y NO debe seguirse el cursor hasta que este cambie de posición.
    bool manualScroll = false;
    Position manualScrollCursor{0, 0};

    // Ruta absoluta del archivo
    // vacia => aun no se guardo el archivo
    std::string filename;

    // Nombre asignado al buffer sin nombre 
    // ("SinNombre", "SinNombre1", "SinNombre2", ...). 
    // Solo tiene sentido cuando filename esta vacio.
    std::string unnamedName;

    int id = 0;

    // si se ha modificado el buffer
    bool modified = false;

    std::optional<Selection> selection;

    // 'a' (seleccion total): selecciona el archivo entero sin mover el cursor
    bool selectAllActive = false;

    std::optional<Selection> selectAllPrevious;

    struct WatcherEntry {
        int rowStart;
        int rowEnd;
    };
    std::vector<std::string> originalSnapshot_;
    std::vector<WatcherEntry> watcher_;
    void recordWatch(int rowStart, int rowEnd);

    // Estado guardado (para isModified): originalSnapshot_ + savedEndsWithNewline.
    // modified = (lines != originalSnapshot_) || (endsWithNewline != savedEndsWithNewline).
    bool savedEndsWithNewline = false;

    std::vector<HistoryEntry> undoStack;
    std::vector<HistoryEntry> redoStack;

    SyntaxCache syntaxCache;

    // verifica si el archivo es el mismo analizando los metadatos
    struct FileIdentity {
        bool valid = false;
        dev_t dev  = 0; // device ID
        ino_t ino  = 0; // numero de inodo
        off_t size = 0; // tamaño en bytes
        struct timespec mtime = {0, 0};
        // ctime (ultimo cambio de METADATOS del inodo: chmod/chown) no es
        // contenido: entra en operator== para no perder eventos de atributos,
        // pero sameContent() lo ignora para distinguir un chmod de una edicion.
        struct timespec ctime = {0, 0};

        bool operator==(const FileIdentity& o) const {
            if (valid != o.valid) return false;
            if (!valid)           return true;
            return dev == o.dev && ino == o.ino && size == o.size &&
                   mtime.tv_sec == o.mtime.tv_sec && mtime.tv_nsec == o.mtime.tv_nsec &&
                   ctime.tv_sec == o.ctime.tv_sec && ctime.tv_nsec == o.ctime.tv_nsec;
        }

        bool operator!=(const FileIdentity& o) const { 
            return !(*this == o); 
        }

        // true si los campos de CONTENIDO (dev/ino/size/mtime) coinciden.
        // operator()==false con sameContent()==true significa que solo
        // cambiaron los metadatos del inodo (p.ej. un chmod mueve ctime sin
        // tocar mtime/size): hay que reevaluar los permisos, pero el
        // documento no tiene nada que recargar.
        bool sameContent(const FileIdentity& o) const {
            if (!valid || !o.valid) return false;
            return dev == o.dev && ino == o.ino && size == o.size &&
                   mtime.tv_sec == o.mtime.tv_sec && mtime.tv_nsec == o.mtime.tv_nsec;
        }
    } savedIdentity;

    void syncSavedState();
    bool isModified() const;
    void recalcModified();

    // Reinicia el buffer a un documento vacio conservando su identidad (id).
    void resetEmpty();

    // Nombre visible del buffer para la barra de estado y el selector:
    // el nombre del archivo (sin directorio) si tiene uno, 
    // o el nombre de buffer sin nombre (p.ej. "SinNombre2").
    std::string displayName() const;

    // Captura el estado ANTES de una mutacion 
    // (cursor, seleccion y '\n' final). 
    // Se llama ANTES de tocar el documento;
    // las edits se agregan al entry devuelto mientras se muta.
    HistoryEntry beginHistoryEntry() const;

    // Completa el estado DESPUES de la mutacion y apila la entrada en undoStack
    // (limpiando el redo, respetando MAX_UNDO).
    // Una entrada sin edits (mutacion no-op) se descarta: nunca hay entradas vacias.
    void commitHistoryEntry(HistoryEntry entry);

    // Coalescing (grupo de escritura tras un reemplazo de seleccion):
    // agrega una edicion a la ULTIMA entrada del historial en vez de
    // crear una nueva, refrescando su estado "despues".
    // Requiere una entrada previa (contrato del grupo de escritura).
    void extendLastEntry(Edit edit);

    // Deshace la ultima entrada: aplica sus edits en reversa, restaura
    // cursor/seleccion/'\n' del "antes", recalcula modified y mueve la
    // entrada al redoStack. Devuelve false si no hay nada que deshacer.
    bool undo();

    // Rehace: reaplica forward la entrada tope de redoStack, restaura el
    // estado "despues", recalcula modified y devuelve la entrada al
    // undoStack. Devuelve false si no hay nada que rehacer.
    bool redo();

private:
    // Se le avisa a Buffer que hubo un cambio en el documento.
    void rebindCallback();

    // Aplica una edit hacia adelante / en reversa sobre el documento.
    void applyForward(const Edit& e);
    void applyBackward(const Edit& e);

    // Restaura una seleccion descartandola SOLO si quedo fuera de rango tras el undo/redo. 
    // Una seleccion degenerada dentro de rango se conserva tal cual (simetria undo/redo).
    void restoreSelection(std::optional<Selection> sel);
};
