#pragma once

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

namespace testfw {

struct TempDir {
    std::string path;
    explicit TempDir(std::string p) : path(std::move(p)) {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

inline std::string tmpPath() {
    static std::atomic<int> n{0};
    return "/tmp/edit_test_" + std::to_string(static_cast<long>(::getpid())) + "_" +
           std::to_string(n++) + ".txt";
}

// Archivo temporal que se elimina en ~TempFile, aunque un CHECK falle antes.
struct TempFile {
    std::string path;

    TempFile() : path(tmpPath()) {}

    explicit TempFile(std::string p) : path(std::move(p)) {}

    ~TempFile() {
        std::remove(path.c_str());
    }

    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;

    void write(const std::string& content) const {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f << content;
    }
};

} // namespace testfw
