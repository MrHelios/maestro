#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <vector>
#include <optional>

#include "document/Document.h"
#include "document/Position.h"
#include "base/utf8.h"

namespace softwrap {

// ---------------------------------------------------------------------------
// Proyección visual: una línea lógica puede ocupar varias filas visuales.
// ---------------------------------------------------------------------------
struct VisualRow {
    int docLine = 0;            // línea del documento (0-based)
    // Rango de bytes de la fila visual, válido cuando lo proporciona SoftWrap:Index.
    // En el modo sin wrap ambos campos permanecen en cero.
    // Un rango no vacío (byteEnd > byteBegin) indica que los offsets están disponibles
    // el render lo usa directamente (line.substr) en vez de volver a resolverlo por columnas.
    // El índice garantiza que ambos son límites de celda UTF-8, que son contiguos entre filas de la misma
    // línea y que columnBegin/columnEnd corresponden a esos bytes.
    int byteBegin = 0;          // byte inicial en la línea (inclusive)
    int byteEnd = 0;            // byte final en la línea (exclusive)
    int columnBegin = 0;        // columna visual absoluta en la línea (inclusive)
    int columnEnd = 0;          // columna visual absoluta en la línea (exclusive)
    bool firstOfLine = true;    // primera fila visual de la línea lógica
    bool lastOfLine = true;     // última fila visual de la línea lógica
};

// Afinidad visual en los límites del wrap.
// Una misma Position logica puede representar el final de una fila visual 
// y el comienzo de la siguiente.
//   Start: en un límite pertenece a la fila siguiente (cursor que avanza).
//   End:   en un límite pertenece a la fila anterior  (cursor al final).
enum class VisualAffinity { Start, End };

inline bool isMarkdownFilename(const std::string& filename) {
    if (filename.empty()) return false;
    auto dot = filename.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = filename.substr(dot);
    for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".md";
}

// Soft-wrap habilitado para un filename: Markdown siempre, y cualquier
// buffer SIN extension (o sin nombre: p.ej. "SinNombre1", el buffer nuevo,
// o un archivo sin sufijo). Se extiende el wrap a esos buffers para que el
// usuario vea las filas completas sin scroll horizontal, igual que en .md.
// Un filename con extension conocida y NO markdown (ej. .txt, .cpp) no usa
// soft-wrap (modo identidad).
inline bool isWrapEnabledForFilename(const std::string& filename) {
    if (isMarkdownFilename(filename)) return true;
    // Sin "." => sin extension (o filename vacio: buffer sin nombre).
    if (filename.find_last_of('.') == std::string::npos) return true;
    return false;
}

// ---------------------------------------------------------------------------
// Índice de wrap ACOTADO A UNA VENTANA de líneas lógicas.
//
// En vez de proyectar el documento completo, el índice mantiene las filas
// visuales de [firstLine(), endLine()) — la ventana visible más un margen de
// líneas. Las posiciones visuales que expone (rowAt/visualRowOf/firstRowOfLine)
// son RELATIVAS A LA VENTANA, no filas globales del documento: un índice
// acotado no puede conocer el total de filas visuales sin recorrer todo el
// documento, y no debe aparentar que lo hace.
//
// `viewport.top` en modo wrap es la primera LÍNEA LÓGICA visible. La fila
// visual 0 de la ventana es la primera fila visual de firstLine(); para
// renderizar desde `top` se usa firstRowOfLine(top) como base y se suman las
// filas de la ventana.
// ---------------------------------------------------------------------------
class Index {
public:
    // Líneas lógicas extra que se conservan a cada lado de la ventana visible.
    static constexpr int kMarginLines = 5;

    Index() = default;

    // Asegura que la ventana cubra la vista que empieza en `topLine` (línea
    // lógica) y ocupa `height` filas visuales, más el margen.
    //
    // Distingue tres casos:
    //   (a) sin cambios              -> no hace nada, devuelve false.
    //   (b) edición dentro de ventana -> recalcula solo las líneas sucias.
    //   (c) cambio estructural, de ancho/instancia o ventana distinta ->
    //       reconstruye SOLO la ventana (nunca el documento completo).
    bool ensure(const Document& doc, int textWidth, bool enabled, int topLine,
                int height) {
        // El ancho efectivo se normaliza UNA sola vez: así ensure() compara
        // exactamente el mismo valor que almacena (evita reconstrucciones
        // repetidas con textWidth == 0).
        const int width = std::max(1, textWidth);
        const bool wantWrap = enabled && textWidth > 0;
        const int count = std::max(0, doc.lineCount());
        const int clampedTop =
            count > 0 ? std::clamp(topLine, 0, count - 1) : 0;
        const int h = std::max(1, height);

        const bool sameParams =
            instance_ == doc.instanceId() && lineCount_ == count &&
            width_ == width && enabled_ == wantWrap &&
            topLine_ == clampedTop && height_ == h;

        if (!forceRebuild_ && built_ && sameParams &&
            version_ == doc.version()) {
            if (enabled_ && !dirtyLines_.empty()) {
                flushDirty(doc);
                return true;
            }
            return false; // sin cambios
        }

        const bool wasEnabled = enabled_;

        if (!wantWrap) {
            // Modo identidad: no construir índice, usar mapeo directo.
            enabled_ = false;
            width_ = width;
            lineCount_ = count;
            instance_ = doc.instanceId();
            version_ = doc.version();
            topLine_ = clampedTop;
            height_ = h;
            firstLine_ = clampedTop;
            endLine_ = std::min(count, clampedTop + 1);
            visualRows_.clear(); // liberar memoria
            lineMeta_.clear();
            dirtyLines_.clear();
            built_ = true;
            forceRebuild_ = false;
            return wasEnabled;
        }

        // Ventana deseada: la vista completa (height filas => a lo sumo
        // height líneas, porque cada línea aporta >= 1 fila) más margen.
        // Si el documento cabe entero en la altura (count <= h), la ventana
        // debe cubrir todo el documento desde la línea 0, no una ventana
        // parcial desplazada por top. Así maxTop() puede decidir si hay
        // scroll posible.
        const int wantFirst =
            (count <= h) ? 0 : std::max(0, clampedTop - kMarginLines);
        const int wantEnd = std::min(
            count, clampedTop + h + kMarginLines + 1);

        // Sin marcas dirty no se puede actualizar de forma incremental con
        // seguridad: cualquier cambio de versión no reportado fuerza rebuild.
        const bool fullRebuild =
            forceRebuild_ || !built_ || !enabled_ || version_ == 0 ||
            instance_ != doc.instanceId() || width_ != width ||
            lineCount_ != count || firstLine_ != wantFirst ||
            endLine_ != wantEnd ||
            (version_ != doc.version() && dirtyLines_.empty());

        enabled_ = true;
        width_ = width;
        lineCount_ = count;
        instance_ = doc.instanceId();
        version_ = doc.version();
        topLine_ = clampedTop;
        height_ = h;

        forceRebuild_ = false;
        built_ = true;
        if (fullRebuild) {
            rebuildWindow(doc, wantFirst, wantEnd);
        } else {
            flushDirty(doc);
        }
        return true;
    }

    // Marca una línea como modificada para actualización incremental. Solo
    // tiene efecto si la línea pertenece a la ventana actual: fuera de ella
    // el próximo ensure() reconstruirá la ventana cuando haga falta.
    void markLineDirty(int line) {
        if (enabled_ && coversLine(line)) {
            dirtyLines_.push_back(line);
        }
    }

    // Limpia la marca de líneas sucias (útil tras reconstrucción completa).
    void clearDirtyLines() { dirtyLines_.clear(); }

    // Invalida el índice (fuerza reconstrucción de la ventana en próximo ensure).
    void invalidate() {
        version_ = 0;
        forceRebuild_ = true;
    }

    // Estado
    bool enabled() const { return enabled_; }
    int textWidth() const { return width_; }
    int lineCount() const { return lineCount_; }
    uint64_t instanceId() const { return instance_; }

    // Versión del documento con la que se construyó/actualizó la ventana.
    // Un índice solo es válido para proyecciones del documento si coincide con Document::version()
    uint64_t version() const { return version_; }

    // Ventana de líneas lógicas cubierta por el índice: [firstLine, endLine).
    int firstLine() const { return firstLine_; }
    int endLine() const { return endLine_; }
    bool coversLine(int line) const {
        return line >= firstLine_ && line < endLine_;
    }

    // Total de filas visuales EN LA VENTANA (no del documento).
    int rowCount() const {
        return static_cast<int>(visualRows_.size());
    }

    // Número de líneas lógicas que caben en `height` filas visuales a partir
    // de `topLine` y `topOffset`. Para la primera línea solo se cuentan las
    // filas restantes desde el offset (rowsInLine - topOffset); las demás
    // líneas cuentan todas sus filas. Acotado: recorre como máximo `height`
    // líneas (cada una aporta >= 1 fila). Se usa para el scrollbar y los
    // clamps de scroll, donde la unidad es la línea lógica.
    int visibleLines(int topLine, int height, int topOffset = 0) const {
        if (height <= 0) return 1;
        if (!enabled_) return height;
        const int count = lineCount_;
        if (count <= 0) return 1;
        const int top = std::clamp(topLine, 0, count - 1);
        int rows = 0;
        int lines = 0;
        for (int l = top; l < count && rows < height; ++l) {
            int lineRows = (l == top)
                ? std::max(0, rowsInLine(l) - topOffset)
                : rowsInLineOrCompute(l);
            rows += lineRows;
            ++lines;
        }
        return std::max(1, lines);
    }

    // Máximo `top` lógico para que el final del documento siga alcanzable.
    // Solo podemos saber si el documento cabe completo cuando la ventana
    // cubre todas las líneas (firstLine_ == 0 && endLine_ == lineCount_):
    // entonces visibleLines(0, height) es exacta. Fuera de la ventana no
    // conocemos las filas reales de cada línea, así que asumimos
    // conservadoramente que hay scroll posible (top hasta lineCount - 1).
    int maxTop(int topLine, int height) const {
        (void)topLine;  // se conserva el parámetro por firma.
        if (lineCount_ <= 0) return 0;
        if (firstLine_ == 0 && endLine_ == lineCount_ &&
            visibleLines(0, height) >= lineCount_)
            return 0;
        return std::max(0, lineCount_ - 1);
    }

    // Acceso a filas visuales de la ventana (O(1)).
    // Para índices >= rowCount() devuelve una fila "marcador" (~).
    VisualRow rowAt(int windowRow) const {
        if (!enabled_) {
            // Identidad: una fila visual por línea
            return {windowRow, 0, 0, 0, 0, true, true};
        }
        if (windowRow >= 0 && windowRow < rowCount())
            return visualRows_[static_cast<size_t>(windowRow)];
        if (windowRow >= rowCount()) {
            // Marcador más allá del EOF (solo válido si la ventana llega al
            // final del documento; ensure() garantiza filas suficientes).
            const int extra = windowRow - rowCount();
            return {lineCount_ + extra, 0, 0, 0, 0, true, true};
        }
        // Fila anterior a la ventana: no debería consultarse.
        return {firstLine_ + windowRow, 0, 0, 0, 0, true, true};
    }

    // Mapeo: posición lógica -> fila visual RELATIVA A LA VENTANA.
    // Devuelve -1 si la línea no está cubierta por la ventana.
    // La afinidad define a qué fila pertenece una posición exactamente en el
    // límite entre dos filas visuales de la misma línea lógica.
    int visualRowOf(const Position& pos,
                    VisualAffinity affinity = VisualAffinity::Start) const {
        if (!enabled_ || pos.line < 0) return pos.line;
        if (!coversLine(pos.line) || lineMeta_.empty()) return -1;

        const LineMeta& lm = lineMeta_[static_cast<size_t>(pos.line - firstLine_)];
        const int firstRow = lm.firstVisualRow;
        const int rowCount = lm.rowCount;
        const int byte = std::max(0, pos.col);
        for (int i = 0; i < rowCount; ++i) {
            const VisualRow& vr = visualRows_[static_cast<size_t>(firstRow + i)];
            if (byte < vr.byteEnd) return firstRow + i;
            if (byte == vr.byteEnd) {
                if (i + 1 < rowCount && affinity == VisualAffinity::Start)
                    return firstRow + i + 1;
                return firstRow + i;
            }
        }
        return firstRow + rowCount - 1;
    }

    // Columna visual relativa dentro de la fila visual (0..columns-1).
    // Funciona para cualquier línea: si no está en la ventana, calcula sus
    // filas al vuelo (uso de navegación, no de render).
    int visualColumnOf(const Document& doc, const Position& pos,
                       VisualAffinity affinity = VisualAffinity::Start) const {
        if (!enabled_) return utf8::columnOf(doc.lineAt(pos.line), pos.col);
        const VisualRow* row = nullptr;
        std::vector<VisualRow> tmp;
        if (coversLine(pos.line)) {
            int vr = visualRowOf(pos, affinity);
            if (vr >= 0) row = &visualRows_[static_cast<size_t>(vr)];
        }
        if (!row) {
            makeRowsForLine(pos.line, doc.lineAt(pos.line), tmp);
            if (tmp.empty()) return 0;
            int idx = rowIndexForByte(tmp, std::max(0, pos.col), affinity);
            row = &tmp[static_cast<size_t>(idx)];
        }
        int absCol = utf8::columnOf(doc.lineAt(pos.line), pos.col);
        int rel = absCol - row->columnBegin;
        if (rel < 0) rel = 0;
        int width = row->columnEnd - row->columnBegin;
        if (rel > width) rel = width;
        return rel;
    }

    // Posición lógica desde fila visual (relativa a la ventana) + columna
    // relativa en esa fila.
    Position positionAt(const Document& doc, int windowRow, int colInRow) const {
        if (!enabled_) {
            const int line = std::clamp(windowRow, 0,
                                        std::max(0, lineCount_ - 1));
            const std::string& s = doc.lineAt(line);
            int byte = utf8::byteForColumn(s, std::max(0, colInRow));
            byte = utf8::alignStart(s, byte);
            byte = std::clamp(byte, 0, static_cast<int>(s.size()));
            return {line, byte};
        }
        VisualRow vr = rowAt(windowRow);
        if (vr.docLine >= lineCount_) {
            // Marker row beyond EOF
            return {std::max(0, lineCount_ - 1), 0};
        }
        return positionInVisualRow(doc, vr, colInRow);
    }

    // Posición en la PRIMERA fila visual de `line`, en la columna relativa
    // pedida. No requiere que `line` esté en la ventana: si no lo está,
    // calcula sus filas al vuelo. Es el mapeo que usan las navegaciones
    // verticales (Arriba/Abajo/Repág/AvPág), que siempre aterrizan en el
    // comienzo de una línea lógica.
    Position positionAtFirstRow(const Document& doc, int line, int colInRow) const {
        const int count = doc.lineCount();
        if (count <= 0) return {0, 0};
        line = std::clamp(line, 0, count - 1);
        const VisualRow* row = nullptr;
        std::vector<VisualRow> tmp;
        if (enabled_ && coversLine(line)) {
            int first = firstRowOfLine(line);
            if (first >= 0 && first < rowCount())
                row = &visualRows_[static_cast<size_t>(first)];
        }
        if (!row) {
            makeRowsForLine(line, doc.lineAt(line), tmp);
            if (tmp.empty()) return {line, 0};
            row = &tmp.front();
        }
        return positionInVisualRow(doc, *row, colInRow);
    }

    // Posición en la ÚLTIMA fila visual de `line`, en la columna relativa
    // pedida. Igual que positionAtFirstRow(), calcula las filas al vuelo si la
    // línea no está cubierta por la ventana: el resultado no depende de que la
    // ventana llegue al final del documento. Es el mapeo simétrico para el
    // acceso rápido al extremo inferior (AvPág).
    Position positionAtLastRow(const Document& doc, int line, int colInRow) const {
        const int count = doc.lineCount();
        if (count <= 0) return {0, 0};
        line = std::clamp(line, 0, count - 1);
        std::vector<VisualRow> tmp;
        int n = 0;
        const VisualRow* rows = lineRows(doc, line, tmp, n);
        if (rows && n > 0)
            return positionInVisualRow(doc, rows[n - 1], colInRow);
        // Modo identidad (o línea sin filas): la línea entera es una fila.
        const std::string& s = doc.lineAt(line);
        int byte = utf8::byteForColumn(s, std::max(0, colInRow));
        byte = utf8::alignStart(s, byte);
        byte = std::clamp(byte, 0, static_cast<int>(s.size()));
        return {line, byte};
    }

    // Indica si `pos` está en la primera / última fila visual de su línea
    // lógica. Calculan las filas al vuelo si la línea no está cubierta, así
    // que no dependen de la ventana actual. Se usan para decidir si la
    // navegación vertical todavía puede avanzar en los bordes del documento.
    bool isInFirstVisualRow(const Document& doc, const Position& pos) const {
        int n = 0;
        return rowInLineOf(doc, pos, n) == 0;
    }
    bool isInLastVisualRow(const Document& doc, const Position& pos) const {
        int n = 0;
        const int row = rowInLineOf(doc, pos, n);
        return n > 0 && row >= 0 && row == n - 1;
    }

    // Primera fila visual de `docLine` RELATIVA A LA VENTANA.
    // Devuelve -1 si la línea no está cubierta.
    int firstRowOfLine(int docLine) const {
        if (!enabled_) return docLine;
        if (!coversLine(docLine)) return -1;
        return lineMeta_[static_cast<size_t>(docLine - firstLine_)].firstVisualRow;
    }

    // Filas visuales de `docLine` (0 si no está cubierta por la ventana).
    int rowsInLine(int docLine) const {
        if (!enabled_) return 0;
        if (!coversLine(docLine)) return 0;
        return lineMeta_[static_cast<size_t>(docLine - firstLine_)].rowCount;
    }

    // Primera fila visual del viewport: firstRowOfLine(topLine) + topOffset.
    // Devuelve -1 si la línea no está cubierta.
    int firstRowOfViewport(int topLine, int topOffset) const {
        if (!enabled_) return topLine;
        if (!coversLine(topLine)) return -1;
        int first = firstRowOfLine(topLine);
        if (first < 0) return -1;
        return first + topOffset;
    }

    // Clampea topOffset al rango válido [0, rowsInLine(topLine) - 1].
    int clampTopOffset(int topLine, int topOffset) const {
        if (!enabled_) return 0;
        if (!coversLine(topLine)) return 0;
        int rows = rowsInLine(topLine);
        if (rows <= 0) return 0;
        return std::clamp(topOffset, 0, rows - 1);
    }

    // Resuelve un desplazamiento de `deltaRows` filas visuales desde el ancla logica
    // (fromLine, fromOffset) sin reconstruir ni modificar la ventana.
    //
    // `fromOffset` es la fila visual (0-based) dentro de `fromLine` donde
    // empieza el viewport; el resultado tiene la misma forma. Usa la ventana
    // actual para las líneas cubiertas y proyecta al vuelo las que hagan falta.
    //
    // El costo está acotado por O(|deltaRows| + viewportHeight) líneas lógicas
    // (cada línea aporta al menos una fila visual), nunca por el tamaño total
    // del documento. Respeta los límites reales de scroll:
    //   - arriba: clamp a la primera fila visual del documento;
    //   - abajo: el último inicio de página que permite ver `viewportHeight`
    //     filas (si el documento entero cabe, no hay movimiento hacia abajo).
    // Devuelve false si el desplazamiento no cambia el ancla.
    bool resolveVisualScroll(const Document& doc, int fromLine, int fromOffset,
                             int deltaRows, int viewportHeight,
                             int& outLine, int& outOffset) const {
        const int count = doc.lineCount();
        if (count <= 0 || deltaRows == 0 || viewportHeight <= 0) {
            outLine = fromLine;
            outOffset = fromOffset;
            return false;
        }
        const int h = viewportHeight;
        const int originLine = std::clamp(fromLine, 0, count - 1);
        std::vector<VisualRow> scratch;
        const int originRows = rowsForLine(doc, originLine, scratch);
        const int originOffset = std::clamp(fromOffset, 0, std::max(0, originRows - 1));

        if (deltaRows > 0) {
            int line = originLine;
            int offset = originOffset;
            int remaining = deltaRows;
            while (remaining > 0 && line < count) {
                const int rows = rowsForLine(doc, line, scratch);
                if (rows <= 0) {
                    line = count;
                    break;
                }
                const int avail = rows - offset;
                if (remaining < avail) {
                    offset += remaining;
                    remaining = 0;
                    break;
                }
                remaining -= avail;
                ++line;
                offset = 0;
            }
            if (line < count && remaining == 0 &&
                hasAtLeastRowsFrom(doc, line, offset, h, scratch)) {
                outLine = line;
                outOffset = offset;
                return true;
            }
            // El destino pidió más filas de las disponibles o quedó tan cerca
            // del EOF que no cabría una página: clamp al inicio de la última
            // página real.
            int lastLine = 0;
            int lastOffset = 0;
            lastPageStart(doc, h, lastLine, lastOffset, scratch);
            if (lastLine == originLine && lastOffset == originOffset) {
                // El origen ya está en el máximo válido: no hay cambio.
                outLine = originLine;
                outOffset = originOffset;
                return false;
            }
            // Si el origen está después del máximo (estado fuera de rango),
            // el desplazamiento lo corrige al máximo y sí hubo cambio.
            outLine = lastLine;
            outOffset = lastOffset;
            return lastLine != originLine || lastOffset != originOffset;
        }

        // deltaRows < 0: retrocede filas visuales. Se usa un tipo más amplio
        // para que -INT_MIN no desborde (el método es público y no depende de
        // los deltas acotados de applyPage()).
        int line = originLine;
        int offset = originOffset;
        std::int64_t remaining = -static_cast<std::int64_t>(deltaRows);
        if (remaining <= offset) {
            outLine = line;
            outOffset = offset - remaining;
            return true;
        }
        remaining -= offset;
        while (remaining > 0 && line > 0) {
            --line;
            const int rows = rowsForLine(doc, line, scratch);
            if (rows <= 0) {
                remaining = 0;
                offset = 0;
                break;
            }
            if (remaining <= rows) {
                offset = rows - remaining;
                remaining = 0;
                break;
            }
            remaining -= rows;
        }
        if (remaining > 0) {
            line = 0;
            offset = 0;
        }
        // Si el retroceso todavía deja el ancla después del último inicio de
        // página válido (origen fuera de rango), se corrige al máximo real.
        if (!hasAtLeastRowsFrom(doc, line, offset, h, scratch)) {
            lastPageStart(doc, h, line, offset, scratch);
        }
        outLine = line;
        outOffset = offset;
        return line != originLine || offset != originOffset;
    }

    // Distancia con signo en filas visuales entre dos anclas del documento.
    // Positivo si `to` está después de `from`; negativo si está antes.
    // El resultado se satura a [-limit, limit]: al llegar a `limit` ya no hay
    // solape reutilizable y no hace falta seguir proyectando líneas.
    // Usa la ventana actual cuando cubre una línea y conteo al vuelo para el
    // resto, sin modificar el índice ni materializar VisualRow.
    // Cada linea proyectada se escanea solo hasta el tope necesario para decidir la
    // saturación; el costo queda acotado por O(limit) líneas lógicas
    // (cada una aporta al menos una fila visual).
    int visualDistance(const Document& doc,
                       int fromLine, int fromOffset,
                       int toLine, int toOffset,
                       int limit) const {
        const int count = doc.lineCount();
        if (count <= 0 || limit <= 0) return 0;

        fromLine = std::clamp(fromLine, 0, count - 1);
        toLine = std::clamp(toLine, 0, count - 1);
        const int rawFromOffset = std::max(0, fromOffset);
        const int rawToOffset = std::max(0, toOffset);

        if (fromLine == toLine) {
            const int cap = cappedAdd(std::max(rawFromOffset, rawToOffset), 1);
            const int rows = rowsForLineCount(doc, fromLine, cap);
            const int fromOff = std::clamp(rawFromOffset, 0, rows - 1);
            const int toOff = std::clamp(rawToOffset, 0, rows - 1);
            return static_cast<int>(std::clamp<std::int64_t>(
                static_cast<std::int64_t>(toOff) - fromOff,
                -static_cast<std::int64_t>(limit),
                static_cast<std::int64_t>(limit)));
        }

        // Se acumula siempre hacia adelante y se aplica el signo al final.
        // Así ambos sentidos comparten exactamente la misma contabilidad:
        // filas restantes de la primera línea + líneas intermedias completas
        // + filas ya consumidas de la última línea.
        const bool forward = fromLine < toLine;
        const int lowerLine = forward ? fromLine : toLine;
        const int upperLine = forward ? toLine : fromLine;
        const int rawLowerOffset = forward ? rawFromOffset : rawToOffset;
        const int rawUpperOffset = forward ? rawToOffset : rawFromOffset;

        // Para la línea inferior basta conocer las filas restantes hasta
        // saturar en `limit`; el tope incluye el offset para que, si la línea
        // es más corta que el offset pedido, el conteo termine exacto y se
        // pueda clampear igual que con el total real.
        const int lowerRows = rowsForLineCount(doc, lowerLine, cappedAdd(rawLowerOffset, limit));
        const int lowerOffset = std::clamp(rawLowerOffset, 0, lowerRows - 1);
        std::int64_t distance = lowerRows - lowerOffset;
        if (distance >= limit) {
            return forward ? limit : -limit;
        }

        // `rawUpperOffset + 1` filas bastan para saber cuántas filas de la
        // última línea se suman (o para detectar que el offset se clampea).
        const int upperRows = rowsForLineCount(doc, upperLine, cappedAdd(rawUpperOffset, 1));
        const int upperOffset = std::clamp(rawUpperOffset, 0, upperRows - 1);

        for (int line = lowerLine + 1; line < upperLine && distance < limit; ++line) {
            const int need = static_cast<int>(limit - distance);
            distance += rowsForLineCount(doc, line, need);
        }
        if (distance < limit) distance += upperOffset;

        const int magnitude = static_cast<int>(std::min<std::int64_t>(
            distance, static_cast<std::int64_t>(limit)));
        return forward ? magnitude : -magnitude;
    }

    // Cantidad de reconstrucciones completas de ventana realizadas por el indice
    // Útil para tests de navegación (no afecta la lógica).
    unsigned long long windowRebuilds() const { 
        return windowRebuilds_; 
    }

private:
    struct LineMeta {
        int firstVisualRow = 0; // relativa a la ventana
        int rowCount = 0;
    };

    static int cappedAdd(int a, int b) {
        const std::int64_t sum = static_cast<std::int64_t>(a) + static_cast<std::int64_t>(b);
        const int maxInt = std::numeric_limits<int>::max();
        return sum > maxInt ? maxInt : static_cast<int>(sum);
    }

    // Calcula fin de la fila visual que empieza en `start`/`startCol`.
    // Devuelve true si esa fila es la última de la línea lógica.
    // Comparte la misma política de cortes (ASCII rápido, tabs, UTF-8 y espacios)
    // entre makeRowsForLine() y rowsForLineCount().
    bool scanRow(const std::string& line, int start, int startCol, int& endByte, int& endCol) const {
        const int n = static_cast<int>(line.size());
        const int limitCol = startCol + width_;
        int i = start;
        int col = startCol;
        int lastBreakByte = -1;
        int lastBreakCol = -1;

        while (i < n) {
            // Fast-path ASCII sin tabs: 8 columnas = 8 bytes. Si el bloque
            // tiene espacios, el ultimo sigue siendo un punto de corte valido
            // (se resuelve por offset dentro del bloque).
            if (i + 8 <= n && col + 8 <= limitCol) {
                uint64_t v;
                std::memcpy(&v, line.data() + i, 8);
                if (utf8::detail::asciiNoTab8(v)) {
                    // spaces8 puede dar falsos positivos por el borrow del
                    // truco haszero; se usa solo como prefiltro y se
                    // confirma el byte exacto antes de mover el corte.
                    if (utf8::detail::spaces8(v) != 0) {
                        for (int p = 7; p >= 0; --p) {
                            if (line[i + p] == ' ') {
                                lastBreakByte = i + p + 1;
                                lastBreakCol = col + p + 1;
                                break;
                            }
                        }
                    }
                    col += 8;
                    i += 8;
                    continue;
                }
            }
            int w = utf8::cellWidth(line, i, n);
            if (line[i] == '\t') {
                w = ((col / utf8::TAB_WIDTH) + 1) * utf8::TAB_WIDTH - col;
            }
            if (col + w > limitCol) break;

            col += w;
            int next = i + utf8::cellLen(line, i, n);

            if (line[i] == ' ' || line[i] == '\t') {
                lastBreakByte = next;
                lastBreakCol = col;
            }
            i = next;
        }

        if (i >= n) {
            endByte = n;
            endCol = col;
        } else if (lastBreakByte > start) {
            endByte = lastBreakByte;
            endCol = lastBreakCol;
        } else {
            if (i == start) {
                int w = utf8::cellWidth(line, i, n);
                if (line[i] == '\t') {
                    w = ((col / utf8::TAB_WIDTH) + 1) * utf8::TAB_WIDTH - col;
                }
                endByte = i + utf8::cellLen(line, i, n);
                endCol = col + w;
            } else {
                endByte = i;
                endCol = col;
            }
        }
        return endByte >= n;
    }

    // Construye las filas visuales de UNA línea lógica escribiendo directamente
    // en `rows` (se limpia primero). No toca el estado del índice:
    // lo usan rebuildWindow(), updateLine() y los cálculos al vuelo.
    // Escribir sobre un vector reutilizable evita una asignación por línea proyectada.
    void makeRowsForLine(int lineIdx, const std::string& line, std::vector<VisualRow>& rows) const {
        rows.clear();
        const int n = static_cast<int>(line.size());
        if (n == 0) {
            rows.push_back(VisualRow{lineIdx, 0, 0, 0, 0, true, true});
            return;
        }

        int start = 0;
        int startCol = 0;
        bool first = true;

        while (start < n) {
            int endByte, endCol;
            const bool last =
                scanRow(line, start, startCol, endByte, endCol);
            rows.push_back(VisualRow{lineIdx, start, endByte, startCol, endCol,
                                     first, last});
            start = endByte;
            startCol = endCol;
            first = false;
        }
    }

    // Cuenta filas visuales de `line` sin materializar VisualRow. Si la línea
    // tiene al menos `cap` filas devuelve `cap` y deja de escanear;
    // si no, devuelve el total exacto. `cap` debe ser >= 1.
    int rowsForLineCount(const Document& doc, int line, int cap) const {
        if (line < 0 || line >= doc.lineCount()) return 0;
        if (!enabled_) return 1;
        cap = std::max(1, cap);
        if (coversLine(line)) return std::min(rowsInLine(line), cap);
        const std::string& s = doc.lineAt(line);
        if (s.empty()) return 1;
        const int n = static_cast<int>(s.size());
        int rows = 0;
        int start = 0;
        int startCol = 0;
        while (start < n) {
            ++rows;
            if (rows >= cap) return rows;
            int endByte, endCol;
            const bool last = scanRow(s, start, startCol, endByte, endCol);
            if (last) break;
            start = endByte;
            startCol = endCol;
        }
        return rows;
    }

    // Filas visuales de `line`: apunta a la ventana actual o a `tmp` si hay
    // que calcularlas al vuelo. `n` recibe el número de filas. Devuelve
    // nullptr con n == 0 para una línea inválida/sin filas; en modo identidad
    // devuelve nullptr con n == 1 (una fila por línea).
    const VisualRow* lineRows(const Document& doc, int line,
                              std::vector<VisualRow>& tmp, int& n) const {
        n = 0;
        if (line < 0 || line >= doc.lineCount()) return nullptr;
        if (!enabled_) {
            n = 1;
            return nullptr;
        }
        if (coversLine(line)) {
            const int first = firstRowOfLine(line);
            n = rowsInLine(line);
            if (first >= 0 && n > 0) return visualRows_.data() + first;
            return nullptr;
        }
        makeRowsForLine(line, doc.lineAt(line), tmp);
        n = static_cast<int>(tmp.size());
        return n > 0 ? tmp.data() : nullptr;
    }

    // Fila visual (0-based) de `pos` dentro de su línea lógica, con afinidad
    // Start (la misma que visualRowOf). `n` recibe el número de filas de la
    // línea. Devuelve -1 si no se puede determinar (línea sin filas en modo
    // wrap); en modo identidad devuelve 0.
    int rowInLineOf(const Document& doc, const Position& pos, int& n) const {
        n = 0;
        if (pos.line < 0 || pos.line >= doc.lineCount()) return -1;
        std::vector<VisualRow> tmp;
        const VisualRow* rows = lineRows(doc, pos.line, tmp, n);
        if (!enabled_) return 0;
        if (!rows || n <= 0) return -1;
        const int byte = std::max(0, pos.col);
        for (int i = 0; i < n; ++i) {
            if (byte < rows[i].byteEnd) return i;
            if (byte == rows[i].byteEnd)
                return (i + 1 < n) ? i + 1 : i;
        }
        return n - 1;
    }

    static int rowIndexForByte(const std::vector<VisualRow>& rows, int byte,
                               VisualAffinity affinity) {
        if (rows.empty()) return 0;
        for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
            const VisualRow& vr = rows[static_cast<size_t>(i)];
            if (byte < vr.byteEnd) return i;
            if (byte == vr.byteEnd) {
                if (i + 1 < static_cast<int>(rows.size()) &&
                    affinity == VisualAffinity::Start)
                    return i + 1;
                return i;
            }
        }
        return static_cast<int>(rows.size()) - 1;
    }

    static Position positionInVisualRow(const Document& doc,
                                        const VisualRow& vr, int colInRow) {
        const std::string& line = doc.lineAt(vr.docLine);
        int targetAbs = vr.columnBegin + colInRow;
        if (targetAbs <= vr.columnBegin) return {vr.docLine, vr.byteBegin};
        if (targetAbs >= vr.columnEnd) {
            // Fin de la línea lógica: el cursor puede quedar en la posición
            // exclusiva (lineLength), igual que sin soft-wrap.
            if (vr.lastOfLine) return {vr.docLine, vr.byteEnd};
            // Fin de una fila visual intermedia: no cruzar el límite, quedar
            // en la última posición válida de esta fila.
            int lastAbs = vr.columnEnd - 1;
            int byte = utf8::byteForColumn(line, lastAbs);
            byte = utf8::alignStart(line, byte);
            if (byte > vr.byteEnd) byte = vr.byteEnd;
            return {vr.docLine, byte};
        }
        int byte = utf8::byteForColumn(line, targetAbs);
        byte = utf8::alignStart(line, byte);
        if (byte < vr.byteBegin) byte = vr.byteBegin;
        if (byte > vr.byteEnd) byte = vr.byteEnd;
        return {vr.docLine, byte};
    }

    int rowsInLineOrCompute(int line) const {
        if (line < 0 || line >= lineCount_) return 0;
        if (coversLine(line))
            return lineMeta_[static_cast<size_t>(line - firstLine_)].rowCount;
        // Fuera de la ventana: mínimo seguro (toda línea aporta >= 1 fila).
        // visibleLines() solo recorre líneas dentro de la ventana, así que
        // este camino es defensivo.
        return 1;
    }

    // Filas visuales de una línea: O(1) si ya está indexada; solo proyecta
    // al vuelo (en `scratch`) cuando la línea cae fuera de la ventana.
    int rowsForLine(const Document& doc, int line,
                    std::vector<VisualRow>& scratch) const {
        if (line < 0 || line >= doc.lineCount()) return 0;
        if (!enabled_) return 1;  // modo identidad: una fila por línea
        if (coversLine(line)) return rowsInLine(line);
        makeRowsForLine(line, doc.lineAt(line), scratch);
        return static_cast<int>(scratch.size());
    }

    // Indica si desde el ancla (line, offset) hay al menos `h` filas visuales
    // hasta el EOF. Recorre a lo sumo `h` líneas (cada una aporta >= 1 fila).
    bool hasAtLeastRowsFrom(const Document& doc, int line, int offset, int h,
                            std::vector<VisualRow>& scratch) const {
        if (h <= 0) return true;
        const int count = doc.lineCount();
        if (line < 0 || line >= count) return false;
        int rows = rowsForLine(doc, line, scratch) - offset;
        if (rows >= h) return true;
        for (int l = line + 1; l < count && rows < h; ++l) {
            const int n = rowsForLine(doc, l, scratch);
            if (n <= 0) break;
            rows += n;
        }
        return rows >= h;
    }

    // Posición del último inicio de página válido: la fila visual global
    // `max(0, totalRows - h)`. Recorre hacia atrás desde el final acumulando
    // filas; el costo está acotado por O(h) líneas.
    void lastPageStart(const Document& doc, int h, int& outLine,
                       int& outOffset, std::vector<VisualRow>& scratch) const {
        const int count = doc.lineCount();
        if (count <= 0) {
            outLine = 0;
            outOffset = 0;
            return;
        }
        int need = h;
        for (int l = count - 1; l >= 0; --l) {
            const int rows = rowsForLine(doc, l, scratch);
            if (rows >= need) {
                outLine = l;
                outOffset = rows - need;
                return;
            }
            need -= rows;
        }
        outLine = 0;
        outOffset = 0;
    }

    // Reconstruye SOLO la ventana [first, end) de líneas lógicas.
    void rebuildWindow(const Document& doc, int first, int end) {
        ++windowRebuilds_;
        first = std::max(0, first);
        end = std::min(doc.lineCount(), std::max(first, end));
        visualRows_.clear();
        lineMeta_.clear();
        dirtyLines_.clear();
        firstLine_ = first;
        endLine_ = end;
        lineMeta_.reserve(static_cast<size_t>(end - first));

        int total = 0;
        for (int l = first; l < end; ++l) {
            std::vector<VisualRow> rows;
            makeRowsForLine(l, doc.lineAt(l), rows);
            LineMeta lm;
            lm.firstVisualRow = total;
            lm.rowCount = static_cast<int>(rows.size());
            total += lm.rowCount;
            visualRows_.insert(visualRows_.end(), rows.begin(), rows.end());
            lineMeta_.push_back(lm);
        }
    }

    // Recalcula una sola línea de la ventana. Si el número de filas no
    // cambia, reemplaza las filas en su lugar sin tocar los metadatos
    // posteriores. Si cambia, mueve la cola UNA sola vez.
    void updateLine(const Document& doc, int lineIdx) {
        if (!coversLine(lineIdx)) return;
        const int wi = lineIdx - firstLine_;
        if (wi < 0 || wi >= static_cast<int>(lineMeta_.size())) return;

        std::vector<VisualRow> rows;
        makeRowsForLine(lineIdx, doc.lineAt(lineIdx), rows);
        const int oldCount = lineMeta_[static_cast<size_t>(wi)].rowCount;
        const int first = lineMeta_[static_cast<size_t>(wi)].firstVisualRow;
        const int newCount = static_cast<int>(rows.size());
        const int delta = newCount - oldCount;

        if (delta == 0) {
            std::copy(rows.begin(), rows.end(),
                      visualRows_.begin() + first);
            return; // mismo número de filas: metadatos intactos
        }

        const size_t oldSize = visualRows_.size();
        if (delta > 0) {
            visualRows_.resize(oldSize + static_cast<size_t>(delta));
            std::move_backward(visualRows_.begin() + first + oldCount,
                               visualRows_.begin() + oldSize,
                               visualRows_.end());
        } else {
            std::move(visualRows_.begin() + first + oldCount,
                      visualRows_.end(),
                      visualRows_.begin() + first + newCount);
            visualRows_.resize(oldSize + static_cast<size_t>(delta));
        }
        std::copy(rows.begin(), rows.end(), visualRows_.begin() + first);

        lineMeta_[static_cast<size_t>(wi)].rowCount = newCount;
        for (int l = wi + 1; l < static_cast<int>(lineMeta_.size()); ++l)
            lineMeta_[static_cast<size_t>(l)].firstVisualRow += delta;
    }

    void flushDirty(const Document& doc) {
        if (dirtyLines_.empty()) return;

        // Varias ediciones pueden marcar la misma línea antes del próximo
        // render. Ordenar + unique evita recalcularla varias veces.
        std::sort(dirtyLines_.begin(), dirtyLines_.end());
        dirtyLines_.erase(std::unique(dirtyLines_.begin(), dirtyLines_.end()),
                          dirtyLines_.end());

        for (int dirtyLine : dirtyLines_) {
            if (dirtyLine >= 0 && dirtyLine < doc.lineCount())
                updateLine(doc, dirtyLine);
        }
        dirtyLines_.clear();
    }

    // Cache
    uint64_t instance_ = 0;
    uint64_t version_ = 0;
    int lineCount_ = 0;
    int width_ = 0;
    bool enabled_ = false;
    bool forceRebuild_ = false;
    bool built_ = false;

    // Ventana de líneas lógicas [firstLine_, endLine_) y parámetros de la
    // vista con los que se construyó.
    int firstLine_ = 0;
    int endLine_ = 0;
    int topLine_ = 0;
    int height_ = 0;
    unsigned long long windowRebuilds_ = 0;

    // Almacenamiento plano RELATIVO A LA VENTANA.
    std::vector<VisualRow> visualRows_;
    std::vector<LineMeta> lineMeta_;
    std::vector<int> dirtyLines_;
};

} // namespace softwrap
