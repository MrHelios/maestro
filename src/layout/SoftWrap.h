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

// Una fila visual del documento: una línea lógica puede ocupar varias filas.
struct VisualRow {
    int docLine = 0;            // línea del documento (0-based)
    // Rango de bytes de la fila; en modo sin ajuste queda en cero.
    // Si hay rango, el render lo usa directamente sin recalcular columnas.
    int byteBegin = 0;          // byte inicial en la línea (inclusive)
    int byteEnd = 0;            // byte final en la línea (exclusive)
    int columnBegin = 0;        // columna visual absoluta en la línea (inclusive)
    int columnEnd = 0;          // columna visual absoluta en la línea (exclusive)
    bool firstOfLine = true;    // primera fila visual de la línea lógica
    bool lastOfLine = true;     // última fila visual de la línea lógica
};

// Indica a qué fila pertenece una posición en el límite entre dos filas.
// Start: pertenece a la fila siguiente; End: a la anterior.
enum class VisualAffinity { Start, End };

// Indica si el archivo tiene extensión markdown.
inline bool isMarkdownFilename(const std::string& filename) {
    if (filename.empty()) return false;

    auto dot = filename.find_last_of('.');
    if (dot == std::string::npos) return false;

    std::string ext = filename.substr(dot);
    for (auto& c : ext) 
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".md";
}

// Indica si el archivo usa ajuste de línea: Markdown o archivos sin extensión.
// El resto de los archivos conserva una fila por línea.
inline bool isWrapEnabledForFilename(const std::string& filename) {
    if (isMarkdownFilename(filename)) return true;

    // Sin "." => sin extension (o filename vacio: buffer sin nombre).
    if (filename.find_last_of('.') == std::string::npos) return true;

    return false;
}

// Índice de ajuste limitado a la ventana visible y un margen de líneas.
// Las posiciones que expone son relativas a esa ventana, no al documento completo.
// En modo de ajuste, `viewport.top` es la primera línea lógica visible.
class Index {
public:
    // Líneas lógicas extra que se conservan a cada lado de la ventana visible.
    static constexpr int kMarginLines = 5;

    Index() = default;

    // Asegura que la ventana cubra la vista indicada y su margen.
    // Recalcula solo las líneas modificadas o reconstruye la ventana si hace falta.
    // Devuelve true si hubo cambios en el índice.
    bool ensure(const Document& doc, int textWidth, bool enabled, int topLine, int height) {
        // Normaliza el ancho una sola vez para comparar el mismo valor guardado.
        const int width = std::max(1, textWidth);
        const bool wantWrap = enabled && textWidth > 0;
        const int count = std::max(0, doc.lineCount());
        const int clampedTop = count > 0 ? std::clamp(topLine, 0, count - 1) : 0;
        const int h = std::max(1, height);

        const bool sameParams = instance_ == doc.instanceId() && lineCount_ == count &&
                                width_ == width && enabled_ == wantWrap &&
                                topLine_ == clampedTop && height_ == h;

        if (!forceRebuild_ && built_ && sameParams && version_ == doc.version()) {
            if (enabled_ && !dirtyLines_.empty()) {
                flushDirty(doc);
                return true;
            }
            return false; // sin cambios
        }

        const bool wasEnabled = enabled_;
        if (!wantWrap) {
            // Sin ajuste: no hace falta índice.
            enabled_ = false;
            width_ = width;
            lineCount_ = count;
            instance_ = doc.instanceId();
            version_ = doc.version();
            topLine_ = clampedTop;
            height_ = h;
            firstLine_ = clampedTop;
            endLine_ = std::min(count, clampedTop + 1);
            visualRows_.clear(); // sin ajuste no se guardan filas
            lineMeta_.clear();
            dirtyLines_.clear();
            built_ = true;
            forceRebuild_ = false;
            return wasEnabled;
        }

        // La ventana cubre la vista completa con margen.
        // Si el documento entra entero en la altura, se toma desde la línea 0.
        const int wantFirst = (count <= h) ? 0 : std::max(0, clampedTop - kMarginLines);
        const int wantEnd = std::min(count, clampedTop + h + kMarginLines + 1);

        // Si hay cambios no registrados, se reconstruye la ventana completa.
        const bool fullRebuild = forceRebuild_ || !built_ || !enabled_ || version_ == 0 ||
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

    // Marca una línea como modificada para actualizarla sin reconstruir todo.
    // Solo tiene efecto si la línea está dentro de la ventana actual.
    void markLineDirty(int line) {
        if (enabled_ && coversLine(line)) {
            dirtyLines_.push_back(line);
        }
    }

    // Limpia la lista de líneas modificadas.
    void clearDirtyLines() { 
        dirtyLines_.clear();
    }

    // Fuerza que el índice se reconstruya en la próxima actualización.
    void invalidate() {
        version_ = 0;
        forceRebuild_ = true;
    }

    // Indica si el ajuste de línea está activo.
    bool enabled() const { 
        return enabled_;
    }

    // Ancho disponible para el texto.
    int textWidth() const { 
        return width_;
    }

    // Cantidad de líneas del documento.
    int lineCount() const { 
        return lineCount_;
    }

    // Identificador del documento con el que se construyó el índice.
    uint64_t instanceId() const { 
        return instance_;
    }

    // Versión del documento con la que se construyó la ventana.
    uint64_t version() const { 
        return version_;
    }

    // Ventana de líneas cubierta por el índice: [firstLine, endLine).
    int firstLine() const { 
        return firstLine_;
    }

    int endLine() const { 
        return endLine_;
    }

    // Indica si una línea está dentro de la ventana.
    bool coversLine(int line) const {
        return line >= firstLine_ && line < endLine_;
    }

    // Total de filas visuales en la ventana.
    int rowCount() const {
        return static_cast<int>(visualRows_.size());
    }

    // Cuenta cuántas líneas lógicas caben en la altura desde la posición indicada.
    // Se usa para la barra de desplazamiento y los límites de scroll.
    int visibleLines(int topLine, int height, int topOffset = 0) const {
        if (height <= 0) return 1;

        if (!enabled_) return height;

        const int count = lineCount_;
        if (count <= 0) return 1;

        const int top = std::clamp(topLine, 0, count - 1);
        int rows = 0;
        int lines = 0;
        for (int l = top; l < count && rows < height; ++l) {
            int lineRows = (l == top) ? std::max(0, rowsInLine(l) - topOffset) : rowsInLineOrCompute(l);
            rows += lineRows;
            ++lines;
        }
        return std::max(1, lines);
    }

    // Devuelve la línea superior máxima para que el final siga siendo alcanzable.
    // Si la ventana cubre todo el documento, no permite desplazamiento.
    int maxTop(int topLine, int height) const {
        (void)topLine;  // parámetro conservado por compatibilidad.
        if (lineCount_ <= 0) return 0;
        if (firstLine_ == 0 && endLine_ == lineCount_ && visibleLines(0, height) >= lineCount_)
            return 0;
        return std::max(0, lineCount_ - 1);
    }

    // Devuelve la fila visual indicada, relativa a la ventana.
    // Fuera de rango devuelve una fila marcadora.
    VisualRow rowAt(int windowRow) const {
        // Sin ajuste: una fila visual por línea.
        if (!enabled_) {
            return {windowRow, 0, 0, 0, 0, true, true};
        }

        if (windowRow >= 0 && windowRow < rowCount())
            return visualRows_[static_cast<size_t>(windowRow)];

        if (windowRow >= rowCount()) {
            // Fila marcadora después del final del documento.
            const int extra = windowRow - rowCount();
            return {lineCount_ + extra, 0, 0, 0, 0, true, true};
        }

        // Fila anterior a la ventana: no debería consultarse.
        return {firstLine_ + windowRow, 0, 0, 0, 0, true, true};
    }

    // Devuelve la fila visual de una posición, relativa a la ventana, o -1 si no está cubierta.
    // La afinidad decide el lado en los límites entre filas.
    int visualRowOf(const Position& pos, VisualAffinity affinity = VisualAffinity::Start) const {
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

    // Columna visual de una posición dentro de su fila visual.
    // Si la línea no está en la ventana, calcula sus filas al vuelo.
    int visualColumnOf(const Document& doc, const Position& pos, VisualAffinity affinity = VisualAffinity::Start) const {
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

    // Convierte una fila visual de la ventana y una columna en una posición.
    Position positionAt(const Document& doc, int windowRow, int colInRow) const {
        if (!enabled_) {
            const int line = std::clamp(windowRow, 0, std::max(0, lineCount_ - 1));
            const std::string& s = doc.lineAt(line);
            int byte = utf8::byteForColumn(s, std::max(0, colInRow));
            byte = utf8::alignStart(s, byte);
            byte = std::clamp(byte, 0, static_cast<int>(s.size()));
            return {line, byte};
        }

        VisualRow vr = rowAt(windowRow);
        if (vr.docLine >= lineCount_) {
            // Fila marcadora después del final del documento.
            return {std::max(0, lineCount_ - 1), 0};
        }

        return positionInVisualRow(doc, vr, colInRow);
    }

    // Devuelve la posición en la primera fila visual de una línea.
    // Calcula las filas al vuelo si la línea no está en la ventana.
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

    // Devuelve la posición en la última fila visual de una línea.
    // Calcula las filas al vuelo si la línea no está en la ventana.
    Position positionAtLastRow(const Document& doc, int line, int colInRow) const {
        const int count = doc.lineCount();
        if (count <= 0) return {0, 0};

        line = std::clamp(line, 0, count - 1);
        std::vector<VisualRow> tmp;
        int n = 0;
        const VisualRow* rows = lineRows(doc, line, tmp, n);
        if (rows && n > 0)
            return positionInVisualRow(doc, rows[n - 1], colInRow);

        // Sin ajuste, la línea entera es una sola fila.
        const std::string& s = doc.lineAt(line);
        int byte = utf8::byteForColumn(s, std::max(0, colInRow));
        byte = utf8::alignStart(s, byte);
        byte = std::clamp(byte, 0, static_cast<int>(s.size()));
        return {line, byte};
    }

    // Indica si una posición está en la primera o última fila visual de su línea.
    // Calculan las filas al vuelo si la línea no está en la ventana.
    bool isInFirstVisualRow(const Document& doc, const Position& pos) const {
        int n = 0;
        return rowInLineOf(doc, pos, n) == 0;
    }

    bool isInLastVisualRow(const Document& doc, const Position& pos) const {
        int n = 0;
        const int row = rowInLineOf(doc, pos, n);
        return n > 0 && row >= 0 && row == n - 1;
    }

    // Primera fila visual de una línea, relativa a la ventana.
    // Devuelve -1 si la línea no está cubierta.
    int firstRowOfLine(int docLine) const {
        if (!enabled_) return docLine;

        if (!coversLine(docLine)) return -1;

        return lineMeta_[static_cast<size_t>(docLine - firstLine_)].firstVisualRow;
    }

    // Cantidad de filas visuales de una línea (0 si está fuera de la ventana).
    int rowsInLine(int docLine) const {
        if (!enabled_) return 0;

        if (!coversLine(docLine)) return 0;

        return lineMeta_[static_cast<size_t>(docLine - firstLine_)].rowCount;
    }

    // Primera fila visual de la vista según la línea y el desplazamiento.
    // Devuelve -1 si la línea no está cubierta.
    int firstRowOfViewport(int topLine, int topOffset) const {
        if (!enabled_) return topLine;

        if (!coversLine(topLine)) return -1;

        int first = firstRowOfLine(topLine);
        if (first < 0) return -1;

        return first + topOffset;
    }

    // Limita el desplazamiento dentro de la línea indicada a un rango válido.
    int clampTopOffset(int topLine, int topOffset) const {
        if (!enabled_) return 0;

        if (!coversLine(topLine)) return 0;

        int rows = rowsInLine(topLine);
        if (rows <= 0) return 0;

        return std::clamp(topOffset, 0, rows - 1);
    }

    // Desplaza la vista un número de filas visuales desde la posición indicada,
    // respetando los límites del documento y sin reconstruir el índice.
    // Devuelve true si la posición visible cambia.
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

            // Si no caben filas suficientes, ajusta al inicio de la última página.
            int lastLine = 0;
            int lastOffset = 0;
            lastPageStart(doc, h, lastLine, lastOffset, scratch);
            if (lastLine == originLine && lastOffset == originOffset) {
                // El origen ya está en el máximo válido: no hay cambio.
                outLine = originLine;
                outOffset = originOffset;
                return false;
            }

            // Si el origen está fuera de rango, se corrige al máximo válido.
            outLine = lastLine;
            outOffset = lastOffset;
            return lastLine != originLine || lastOffset != originOffset;
        }

        // Al retroceder se usa un entero más amplio para evitar desbordes.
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

        // Si el origen queda fuera de rango, se corrige al máximo real.
        if (!hasAtLeastRowsFrom(doc, line, offset, h, scratch)) {
            lastPageStart(doc, h, line, offset, scratch);
        }
        outLine = line;
        outOffset = offset;
        return line != originLine || offset != originOffset;
    }

    // Calcula la distancia en filas visuales entre dos posiciones.
    // El resultado se limita a `limit` y nunca recorre todo el documento.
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
        const bool forward = fromLine < toLine;
        const int lowerLine = forward ? fromLine : toLine;
        const int upperLine = forward ? toLine : fromLine;
        const int rawLowerOffset = forward ? rawFromOffset : rawToOffset;
        const int rawUpperOffset = forward ? rawToOffset : rawFromOffset;

        // Para la primera línea basta contar las filas restantes hasta el límite.
        const int lowerRows = rowsForLineCount(doc, lowerLine, cappedAdd(rawLowerOffset, limit));
        const int lowerOffset = std::clamp(rawLowerOffset, 0, lowerRows - 1);
        std::int64_t distance = lowerRows - lowerOffset;
        if (distance >= limit) {
            return forward ? limit : -limit;
        }

        // Para la última línea solo hace falta conocer su desplazamiento.
        const int upperRows = rowsForLineCount(doc, upperLine, cappedAdd(rawUpperOffset, 1));
        const int upperOffset = std::clamp(rawUpperOffset, 0, upperRows - 1);

        for (int line = lowerLine + 1; line < upperLine && distance < limit; ++line) {
            const int need = static_cast<int>(limit - distance);
            distance += rowsForLineCount(doc, line, need);
        }

        if (distance < limit) distance += upperOffset;

        const int magnitude = static_cast<int>(std::min<std::int64_t>(distance, static_cast<std::int64_t>(limit)));
        return forward ? magnitude : -magnitude;
    }

    // Cantidad de reconstrucciones completas de la ventana (útil en pruebas).
    unsigned long long windowRebuilds() const { 
        return windowRebuilds_; 
    }

private:
    // Datos de una línea dentro de la ventana.
    struct LineMeta {
        int firstVisualRow = 0; // primera fila, relativa a la ventana
        int rowCount = 0;       // cantidad de filas visuales
    };

    // Suma dos enteros con tope para evitar desbordar int.
    static int cappedAdd(int a, int b) {
        const std::int64_t sum = static_cast<std::int64_t>(a) + static_cast<std::int64_t>(b);
        const int maxInt = std::numeric_limits<int>::max();
        return sum > maxInt ? maxInt : static_cast<int>(sum);
    }

    // Calcula el final de la fila visual que empieza en la posición indicada.
    // Devuelve true si esa fila es la última de la línea.
    bool scanRow(const std::string& line, int start, int startCol, int& endByte, int& endCol) const {
        const int n = static_cast<int>(line.size());
        const int limitCol = startCol + width_;
        int i = start;
        int col = startCol;
        int lastBreakByte = -1;
        int lastBreakCol = -1;

        while (i < n) {
            // Atajo para ASCII sin tabuladores: ocho columnas son ocho bytes.
            // Si el bloque tiene espacios, el último sigue siendo un corte válido.
            if (i + 8 <= n && col + 8 <= limitCol) {
                uint64_t v;
                std::memcpy(&v, line.data() + i, 8);
                if (utf8::detail::asciiNoTab8(v)) {
                    // spaces8 puede dar falsos positivos; se confirma el byte exacto.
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

    // Construye las filas visuales de una línea en el vector indicado.
    // No modifica el estado del índice.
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
            const bool last = scanRow(line, start, startCol, endByte, endCol);
            rows.push_back(VisualRow{lineIdx, start, endByte, startCol, endCol, first, last});
            start = endByte;
            startCol = endCol;
            first = false;
        }
    }

    // Cuenta filas visuales de una línea sin crear las filas.
    // Si alcanza `cap`, devuelve `cap` y deja de contar.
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

    // Devuelve las filas visuales de una línea, desde la ventana o calculadas al vuelo.
    // `n` recibe la cantidad de filas.
    const VisualRow* lineRows(const Document& doc, int line, std::vector<VisualRow>& tmp, int& n) const {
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

    // Devuelve la fila visual de una posición dentro de su línea, o -1 si no se puede.
    // En modo sin ajuste devuelve 0.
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

    // Busca la fila visual que corresponde a un byte.
    static int rowIndexForByte(const std::vector<VisualRow>& rows, int byte, VisualAffinity affinity) {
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

    // Convierte una columna de una fila visual en una posición del documento.
    static Position positionInVisualRow(const Document& doc, const VisualRow& vr, int colInRow) {
        const std::string& line = doc.lineAt(vr.docLine);
        int targetAbs = vr.columnBegin + colInRow;
        if (targetAbs <= vr.columnBegin) return {vr.docLine, vr.byteBegin};

        if (targetAbs >= vr.columnEnd) {
            // Al final de la línea se permite la posición después del último carácter.
            if (vr.lastOfLine) return {vr.docLine, vr.byteEnd};

            // En una fila intermedia no se cruza el límite de la fila.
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

    // Devuelve las filas de una línea dentro de la ventana.
    int rowsInLineOrCompute(int line) const {
        if (line < 0 || line >= lineCount_) return 0;

        if (coversLine(line))
            return lineMeta_[static_cast<size_t>(line - firstLine_)].rowCount;
        // Fuera de la ventana se asume al menos una fila.
        return 1;
    }

    // Devuelve las filas visuales de una línea; las calcula al vuelo si hace falta.
    int rowsForLine(const Document& doc, int line, std::vector<VisualRow>& scratch) const {
        if (line < 0 || line >= doc.lineCount()) return 0;

        if (!enabled_) return 1;  // sin ajuste: una fila por línea

        if (coversLine(line)) return rowsInLine(line);

        makeRowsForLine(line, doc.lineAt(line), scratch);
        return static_cast<int>(scratch.size());
    }

    // Indica si desde una posición hay al menos `h` filas visuales hasta el final.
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

    // Calcula el inicio de la última página completa que cabe en la altura.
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

    // Reconstruye solo la ventana de líneas indicada.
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

    // Recalcula una línea de la ventana y ajusta las filas siguientes si cambia.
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
            std::copy(rows.begin(), rows.end(), visualRows_.begin() + first);
            return; // misma cantidad de filas: no hay que mover nada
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

    // Recalcula las líneas marcadas como modificadas y limpia la lista.
    void flushDirty(const Document& doc) {
        if (dirtyLines_.empty()) return;

        // Evita recalcular varias veces la misma línea marcada por varias ediciones.
        std::sort(dirtyLines_.begin(), dirtyLines_.end());
        dirtyLines_.erase(std::unique(dirtyLines_.begin(), dirtyLines_.end()), dirtyLines_.end());

        for (int dirtyLine : dirtyLines_) {
            if (dirtyLine >= 0 && dirtyLine < doc.lineCount())
                updateLine(doc, dirtyLine);
        }
        dirtyLines_.clear();
    }

    // Estado de la última construcción del índice.
    uint64_t instance_ = 0;
    uint64_t version_ = 0;
    int lineCount_ = 0;
    int width_ = 0;
    bool enabled_ = false;
    bool forceRebuild_ = false;
    bool built_ = false;

    // Ventana de líneas y parámetros de vista con los que se construyó.
    int firstLine_ = 0;
    int endLine_ = 0;
    int topLine_ = 0;
    int height_ = 0;
    unsigned long long windowRebuilds_ = 0;

    // Filas visuales almacenadas de forma relativa a la ventana.
    std::vector<VisualRow> visualRows_;
    std::vector<LineMeta> lineMeta_;
    std::vector<int> dirtyLines_;
};

} // namespace softwrap
