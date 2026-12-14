#include "app/GitInspector.h"

#include <sys/eventfd.h>
#include <unistd.h>
#include <cerrno>
#include <utility>

namespace {

void writeWake(int fd) {
    if (fd < 0) 
        return;

    uint64_t one = 1;
    ssize_t n;
    do {
        n = ::write(fd, &one, sizeof(one));
    } while (n < 0 && errno == EINTR);
}

void drainWake(int fd) {
    if (fd < 0) return;
    uint64_t buf = 0;
    for (;;) {
        const ssize_t n = ::read(fd, &buf, sizeof(buf));
        if (n > 0) continue;
        if (n < 0 && errno == EINTR) continue;
        break;
    }
}

} // namespace

AsyncGitInspector::AsyncGitInspector(std::unique_ptr<IGitService> service):service_(std::move(service)) {
    eventFd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    worker_ = std::thread([this] { loop(); });
}

AsyncGitInspector::~AsyncGitInspector() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    if (eventFd_ >= 0) {
        ::close(eventFd_);
        eventFd_ = -1;
    }
}

void AsyncGitInspector::request(int token, std::string path, uint64_t generation) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        pending_[token] = Pending{std::move(path), generation};
    }
    cv_.notify_one();
}

void AsyncGitInspector::forget(std::string path) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        pendingForgets_.push_back(std::move(path));
    }
    cv_.notify_one();
}

std::vector<GitInspectResult> AsyncGitInspector::takeCompleted() {
    drainWake(eventFd_);

    std::vector<GitInspectResult> out;
    {
        std::lock_guard<std::mutex> lock(mu_);
        out.swap(completed_);
    }
    return out;
}

bool AsyncGitInspector::busy() const {
    std::lock_guard<std::mutex> lock(mu_);
    return processing_ || !pending_.empty() || !completed_.empty();
}

bool AsyncGitInspector::hasCompletedResults() const {
    std::lock_guard<std::mutex> lock(mu_);
    return !completed_.empty();
}

void AsyncGitInspector::loop() {
    for (;;) {
        std::unordered_map<int, Pending> batch;
        std::vector<std::string> forgets;
        {
            std::unique_lock<std::mutex> lock(mu_);
            cv_.wait(lock, [this] {
                return stop_ || !pending_.empty() || !pendingForgets_.empty();
            });
            if (stop_) return;
            batch.swap(pending_);
            forgets.swap(pendingForgets_);
            processing_ = true;
        }

        // Los forgets se ejecutan en el worker (dueño de IGitService) antes
        // de inspeccionar el lote siguiente: liberan cache de rutas cerradas.
        for (const auto& path : forgets) 
            service_->forget(path);

        for (auto& entry : batch) {
            GitInspectResult result;
            result.token = entry.first;
            result.path = entry.second.path;
            result.generation = entry.second.generation;
            result.info = service_->inspect(entry.second.path);

            {
                std::lock_guard<std::mutex> lock(mu_);
                completed_.push_back(std::move(result));
            }
            writeWake(eventFd_);
        }

        {
            std::lock_guard<std::mutex> lock(mu_);
            processing_ = false;
        }
    }
}
