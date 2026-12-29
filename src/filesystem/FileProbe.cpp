#include "filesystem/FileProbe.h"

#include <fstream>
#include <unistd.h>

namespace filesystem {

namespace {

// Bytes maximales que se sondean para la heuristica de binario: la misma
// ventana de 8KB que usaba la inspeccion Git.
constexpr std::streamsize kBinaryProbeBytes = 8192;

} // namespace

bool isRootUser() {
    return ::geteuid() == 0;
}

bool fileReadable(const std::string& path) {
    return ::access(path.c_str(), R_OK) == 0;
}

bool fileWritable(const std::string& path) {
    return ::access(path.c_str(), W_OK) == 0;
}

bool fileLooksBinary(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    std::string buf(static_cast<size_t>(kBinaryProbeBytes), '\0');
    in.read(buf.data(), kBinaryProbeBytes);
    buf.resize(static_cast<size_t>(in.gcount()));
    return buf.find('\0') != std::string::npos;
}

} // namespace filesystem