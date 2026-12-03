// ===========================================================================
// Benchmark standalone: costo del prefijo en VisibleRowLayout::build().
//
// Compara tres escenarios para una ventana de 80 columnas:
//   start -> visStart = 0 (linea vacia de prefijo; construccion de ventana)
//   end   -> visStart cerca del final, escaneando el prefijo desde byte 0
//   hint  -> visStart cerca del final, arrancando en byteBegin/columnBegin
//            (el checkpoint que ya expone softwrap::VisualRow)
//
// Compilar manualmente (no forma parte de la suite):
//   g++ -O2 -std=c++17 -Isrc tests/performance/bench_VisibleRowLayout.cpp \
//       src/diagnostics/Instrument.cpp -o build/bench_VisibleRowLayout
//   ./build/bench_VisibleRowLayout
// ===========================================================================

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>

#include "base/utf8.h"
#include "rendering/frame/VisibleRowLayout.h"

namespace {

volatile long long g_sink = 0;

std::string makeAscii(int bytes) {
    std::string s;
    s.reserve(static_cast<size_t>(bytes));
    const char* pat = "int x() { return 42; } // abcdefghijklmnopqrstuvwxyz";
    while (static_cast<int>(s.size()) < bytes) s += pat;
    s.resize(static_cast<size_t>(bytes));
    return s;
}

std::string makeTabs(int bytes) {
    std::string s;
    s.reserve(static_cast<size_t>(bytes));
    const char* pat = "a\tbc\tdef\tghij\tklmno\tpqrst\tuvwxyz\t";
    while (static_cast<int>(s.size()) < bytes) s += pat;
    s.resize(static_cast<size_t>(bytes));
    return s;
}

std::string makeCjk(int bytes) {
    std::string s;
    s.reserve(static_cast<size_t>(bytes));
    const char* pat = "\xE4\xB8\xAD\xE6\x96\x87\xE5\xAD\x97\xE7\xAC\xA6\xF0\x9F\x98\x80";
    while (static_cast<int>(s.size()) < bytes) s += pat;
    while (static_cast<int>(s.size()) > bytes) s.pop_back();
    int n = static_cast<int>(s.size());
    while (n > 0 && !utf8::isCellStart(s, n)) --n;
    if (n > 0 && n < static_cast<int>(s.size())) s.resize(static_cast<size_t>(n));
    return s;
}

std::string makeMixed(int bytes) {
    std::string s;
    s.reserve(static_cast<size_t>(bytes));
    const char* pat = "abc\tdef \xE4\xB8\xAD\xE6\x96\x87 \xF0\x9F\x98\x80 ghi\tjkl ";
    while (static_cast<int>(s.size()) < bytes) s += pat;
    while (static_cast<int>(s.size()) > bytes) s.pop_back();
    int n = static_cast<int>(s.size());
    while (n > 0 && !utf8::isCellStart(s, n)) --n;
    if (n > 0 && n < static_cast<int>(s.size())) s.resize(static_cast<size_t>(n));
    return s;
}

double timeBuilds(const std::string& line, int visStart, int width, int iters,
                  int hintByte, int hintCol) {
    VisibleRowLayout layout;
    layout.build(line, visStart, visStart + width, hintByte, hintCol);
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < iters; ++i) {
        layout.build(line, visStart, visStart + width, hintByte, hintCol);
        g_sink += static_cast<long long>(layout.cellByte.size()) +
                  layout.cellCol.back() + layout.cellByte.back();
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double ns =
        static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    return ns / iters;
}

struct Case {
    const char* name;
    std::string line;
};

void benchLine(const Case& c) {
    const int n = static_cast<int>(c.line.size());
    if (n == 0) return;
    const int totalCols = utf8::columnOf(c.line, n);
    const int width = 80;
    const int endStart = std::max(0, totalCols - width);
    int iters = 2000;
    if (n > 16 * 1024) iters = 500;
    if (n > 64 * 1024) iters = 100;
    if (n > 256 * 1024) iters = 40;

    const int hintByte = utf8::byteForColumn(c.line, endStart);
    const int hintCol = utf8::columnOf(c.line, hintByte);

    const double startNs = timeBuilds(c.line, 0, width, iters, 0, 0);
    const double endNs = timeBuilds(c.line, endStart, width, iters, 0, 0);
    const double hintNs = timeBuilds(c.line, endStart, width, iters, hintByte, hintCol);
    const double extraNs = std::max(0.0, endNs - startNs);
    const double nsPerByte = n > 0 ? extraNs / n : 0.0;

    std::printf("%-10s %8d B %8d cols | start %9.1f ns | end %10.1f ns | hint %9.1f ns | extra %9.1f ns | %6.2f ns/B\n",
                c.name, n, totalCols, startNs, endNs, hintNs, extraNs, nsPerByte);
}

std::string longestLine(const char* path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::string line, best;
    while (std::getline(f, line)) {
        if (line.size() > best.size()) best = line;
    }
    return best;
}

} // namespace

int main() {
    const int sizes[] = {1024, 4096, 16 * 1024, 64 * 1024, 256 * 1024};
    std::printf("VisibleRowLayout::build(): ventana de 80 columnas, visStart=0 vs visStart al final\n");
    std::printf("hint = build con byteBegin/columnBegin conocidos; extra = end - start\n\n");
    for (int sz : sizes) {
        std::printf("--- %d bytes ---\n", sz);
        benchLine({"ascii", makeAscii(sz)});
        benchLine({"tabs", makeTabs(sz)});
        benchLine({"cjk+emoji", makeCjk(sz)});
        benchLine({"mixed", makeMixed(sz)});
    }

    const std::string md = longestLine("tests/temp/TextEditor.md");
    if (!md.empty()) {
        std::printf("\n--- linea mas larga de TextEditor.md ---\n");
        benchLine({"md max", md});
    }
    return g_sink == 0 ? 1 : 0;
}
