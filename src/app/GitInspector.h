#pragma once

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "filesystem/GitService.h"

// ---------------------------------------------------------------------------
// IGitInspector: ejecución de la inspección Git FUERA del hilo de UI.
// El worker es el único que usa IGitService; nunca llama al Editor.
// Los resultados se recogen por polling (takeCompleted) y el Editor los aplica.
// ---------------------------------------------------------------------------
struct GitInspectResult {
    int token = 0;              // id estable del buffer
    std::string path;
    uint64_t generation = 0;
    GitFileInfo info;
};

class IGitInspector {
public:
    virtual ~IGitInspector() = default;

    virtual void request(int token, std::string path, uint64_t generation) = 0;
    // Libera el cache del servicio para `path` (cierre/renombrado)
    // En el inspector asíncrono se ejecuta en el worker, antes de la próxima inspeccion pendiente
    // Sin efecto sobre resultados en vuelo.
    virtual void forget(std::string path) = 0;

    virtual std::vector<GitInspectResult> takeCompleted() = 0;

    virtual bool busy() const = 0;

    // true si hay resultados completados sin recoger.
    // Los run loops lo usan para despertar y drenar sin esperar al próximo plazo de polling.
    virtual bool hasCompletedResults() const { 
        return false;
    }

    virtual int wakeFd() const { 
        return -1;
    }
};

// Producción: un worker thread + eventfd para despertar el loop TTY.
class AsyncGitInspector : public IGitInspector {
public:
    explicit AsyncGitInspector(std::unique_ptr<IGitService> service);
    ~AsyncGitInspector() override;

    AsyncGitInspector(const AsyncGitInspector&) = delete;
    AsyncGitInspector& operator=(const AsyncGitInspector&) = delete;

    void request(int token, std::string path, uint64_t generation) override;

    void forget(std::string path) override;

    std::vector<GitInspectResult> takeCompleted() override;

    bool busy() const override;

    bool hasCompletedResults() const override;

    int wakeFd() const override { 
        return eventFd_;
    }

private:
    struct Pending {
        std::string path;
        uint64_t generation = 0;
    };

    void loop();

    std::unique_ptr<IGitService> service_;

    mutable std::mutex mu_;

    std::condition_variable cv_;

    std::unordered_map<int, Pending> pending_;

    std::vector<std::string> pendingForgets_;

    std::vector<GitInspectResult> completed_;

    bool stop_ = false;

    bool processing_ = false;

    int eventFd_ = -1;

    std::thread worker_;
};

// Tests: inspección síncrona y determinista.
class InlineGitInspector : public IGitInspector {
public:
    explicit InlineGitInspector(std::unique_ptr<IGitService> service):service_(std::move(service)) {}

    void request(int token, std::string path, uint64_t generation) override {
        GitInspectResult r;
        r.token = token;
        r.path = path;
        r.generation = generation;
        r.info = service_->inspect(path);
        completed_.push_back(std::move(r));
    }

    void forget(std::string path) override { 
        service_->forget(path);
    }

    std::vector<GitInspectResult> takeCompleted() override {
        std::vector<GitInspectResult> out;
        out.swap(completed_);
        return out;
    }

    bool busy() const override { 
        return false;
    }
    
    bool hasCompletedResults() const override { 
        return !completed_.empty();
    }

private:
    std::unique_ptr<IGitService> service_;
    std::vector<GitInspectResult> completed_;
};
