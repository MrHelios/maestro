#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>

#include "filesystem/ProcessRunner.h"

extern char** environ;

namespace {

using Clock = std::chrono::steady_clock;

int remainingMs(Clock::time_point now, Clock::time_point deadline) {
    if (now >= deadline) return 0;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    return static_cast<int>(std::min<long long>(ms, 60000));
}

void closeFd(int& fd) {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

// Construye el entorno controlado a partir de `environ`, sobrescribiendo las variables indicadas. 
// No usa shell.
std::vector<std::string> controlledEnv() {
    std::vector<std::string> out;
    for (char** e = environ; e && *e; ++e) 
        out.emplace_back(*e);

    const std::pair<const char*, const char*> overrides[] = {
        {"LC_ALL", "C"},
        {"GIT_OPTIONAL_LOCKS", "0"},
        {"GIT_TERMINAL_PROMPT", "0"},
        {"GIT_PAGER", "cat"},
    };

    for (const auto& ov : overrides) {
        const std::string key = std::string(ov.first) + "=";
        bool replaced = false;
        for (auto& s : out) {
            if (s.rfind(key, 0) == 0) {
                s = key + ov.second;
                replaced = true;
                break;
            }
        }
        if (!replaced) 
            out.push_back(key + ov.second);
    }
    return out;
}

bool readInto(int& fd, std::string& dst, size_t maxBytes, bool& tooLarge) {
    if (fd < 0) 
        return false;

    char buf[8192];
    bool activity = false;
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n > 0) {
            activity = true;
            if (dst.size() + static_cast<size_t>(n) > maxBytes) {
                const size_t room =
                    maxBytes > dst.size() ? maxBytes - dst.size() : 0;
                dst.append(buf, room);
                tooLarge = true;
                closeFd(fd);
                return true;
            }
            dst.append(buf, static_cast<size_t>(n));
            continue;
        }
        if (n == 0) {
            closeFd(fd);
            return true;
        }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return activity;
        closeFd(fd);
        return activity;
    }
}

} // namespace

static ProcessResult runProcessInternal(const std::vector<std::string>& argv,
                                 const std::string& cwd, int timeoutMs,
                                 size_t maxOutputBytes, const std::string* stdinText) {
    ProcessResult result;
    if (argv.empty()) 
        return result;

    // Entrada literal sin pipe interactivo: se escribe por completo antes de crear el hijo.
    // MFD_CLOEXEC evita heredar el descriptor original;
    // el dup2 de las file actions deja una copia como stdin del proceso.
    int inputFd = -1;
    if (stdinText) {
        inputFd = ::memfd_create("maestro-stdin", MFD_CLOEXEC);
        if (inputFd < 0) return result;
        size_t offset = 0;
        while (offset < stdinText->size()) {
            const ssize_t n = ::write(inputFd, stdinText->data() + offset, stdinText->size() - offset);
            if (n > 0) {
                offset += static_cast<size_t>(n);
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else {
                closeFd(inputFd);
                return result;
            }
        }
        if (::lseek(inputFd, 0, SEEK_SET) < 0) {
            closeFd(inputFd);
            return result;
        }
    }

    int outPipe[2] = {-1, -1};
    int errPipe[2] = {-1, -1};
    if (::pipe2(outPipe, O_CLOEXEC) != 0) {
        closeFd(inputFd);
        return result;
    }
    if (::pipe2(errPipe, O_CLOEXEC) != 0) {
        closeFd(outPipe[0]);
        closeFd(outPipe[1]);
        closeFd(inputFd);
        return result;
    }
    // Solo los extremos de lectura (del padre) se ponen no bloqueantes para
    // poder drenar con poll sin bloquear el loop.
    // Los extremos de escritura se heredan como stdout/stderr del proceso hijo y deben permanecer bloqueantes
    // si el pipe se llena, el hijo debe bloquearse en lugar de recibir EAGAIN y escribir datos incompletos 
    // (crítico para blobs grandes de git cat-file).
    for (int i = 0; i < 2; ++i) {
        if (i != 0) continue;  // solo lectura (pipe[0]): escritura queda bloqueante

        int flags = ::fcntl(outPipe[i], F_GETFL, 0);
        if (flags >= 0) ::fcntl(outPipe[i], F_SETFL, flags | O_NONBLOCK);
        flags = ::fcntl(errPipe[i], F_GETFL, 0);
        if (flags >= 0) ::fcntl(errPipe[i], F_SETFL, flags | O_NONBLOCK);
    }

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, outPipe[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, errPipe[1], STDERR_FILENO);
    if (inputFd >= 0) {
        posix_spawn_file_actions_adddup2(&actions, inputFd, STDIN_FILENO);
        posix_spawn_file_actions_addclose(&actions, inputFd);
    } else {
        posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null",
                                         O_RDONLY, 0);
    }
    posix_spawn_file_actions_addclose(&actions, outPipe[0]);
    posix_spawn_file_actions_addclose(&actions, outPipe[1]);
    posix_spawn_file_actions_addclose(&actions, errPipe[0]);
    posix_spawn_file_actions_addclose(&actions, errPipe[1]);
    if (!cwd.empty()) {
        posix_spawn_file_actions_addchdir_np(&actions, cwd.c_str());
    }

    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    sigset_t empty;
    sigemptyset(&empty);
    posix_spawnattr_setsigmask(&attr, &empty);
    sigset_t defaults;
    sigemptyset(&defaults);
    sigaddset(&defaults, SIGPIPE);
    posix_spawnattr_setsigdefault(&attr, &defaults);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    posix_spawnattr_setpgroup(&attr, 0);

    std::vector<std::string> envStrings = controlledEnv();
    std::vector<char*> envp;
    envp.reserve(envStrings.size() + 1);
    for (auto& s : envStrings) 
        envp.push_back(s.data());
    envp.push_back(nullptr);

    std::vector<char*> args;
    args.reserve(argv.size() + 1);
    for (const auto& a : argv) 
        args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);

    pid_t pid = -1;
    const int spawnRc = ::posix_spawnp(&pid, argv.front().c_str(), &actions, &attr, args.data(), envp.data());
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    closeFd(inputFd);
    closeFd(outPipe[1]);
    closeFd(errPipe[1]);
    if (spawnRc != 0) {
        closeFd(outPipe[0]);
        closeFd(errPipe[0]);
        return result;
    }

    const auto start = Clock::now();
    const auto deadline = start + std::chrono::milliseconds(std::max(1, timeoutMs));
    bool killed = false;
    bool exited = false;
    int status = 0;

    auto killGroup = [&]() {
        if (killed || pid <= 0) 
            return;
        ::kill(-pid, SIGKILL);
        ::kill(pid, SIGKILL);
        killed = true;
    };

    int outFd = outPipe[0];
    int errFd = errPipe[0];

    while (true) {
        if (outFd >= 0 || errFd >= 0) {
            struct pollfd pfds[2];
            int n = 0;
            int outIdx = -1, errIdx = -1;
            if (outFd >= 0) {
                pfds[n].fd = outFd;
                pfds[n].events = POLLIN | POLLHUP;
                pfds[n].revents = 0;
                outIdx = n++;
            }
            if (errFd >= 0) {
                pfds[n].fd = errFd;
                pfds[n].events = POLLIN | POLLHUP;
                pfds[n].revents = 0;
                errIdx = n++;
            }
            int wait = remainingMs(Clock::now(), deadline);
            if (wait <= 0) wait = killed ? 20 : 0;
            const int pr = ::poll(pfds, static_cast<nfds_t>(n), wait);
            if (pr < 0 && errno != EINTR) {
                killGroup();
            }
            if (pr > 0) {
                bool tooLarge = false;
                if (outIdx >= 0 && pfds[outIdx].revents) {
                    readInto(outFd, result.stdoutText, maxOutputBytes, tooLarge);
                    if (tooLarge) {
                        result.outputTooLarge = true;
                        killGroup();
                    }
                }
                if (errIdx >= 0 && pfds[errIdx].revents) {
                    readInto(errFd, result.stderrText, maxOutputBytes, tooLarge);
                    if (tooLarge) {
                        result.outputTooLarge = true;
                        killGroup();
                    }
                }
            }
        } else {
            // Sin pipes: esperar a que el hijo termine con pausas cortas.
            ::usleep(1000);
        }

        const auto now = Clock::now();
        if (!killed && now >= deadline) {
            result.timedOut = true;
            killGroup();
        }

        pid_t w = ::waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            exited = true;
            break;
        }
        if (w < 0 && errno == ECHILD) {
            exited = true;
            break;
        }
        if (killed && now > deadline + std::chrono::milliseconds(500)) break;
    }

    closeFd(outFd);
    closeFd(errFd);

    if (!exited) {
        int wstatus = 0;
        while (::waitpid(pid, &wstatus, 0) < 0 && errno == EINTR) {}
        status = wstatus;
    }

    result.ok = !result.timedOut && !result.outputTooLarge && !killed &&
                WIFEXITED(status) && WEXITSTATUS(status) == 0;
    result.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return result;
}

ProcessResult runProcess(const std::vector<std::string>& argv,
                         const std::string& cwd, int timeoutMs,
                         size_t maxOutputBytes) {
    return runProcessInternal(argv, cwd, timeoutMs, maxOutputBytes, nullptr);
}

ProcessResult runProcessWithInput(const std::vector<std::string>& argv,
                                  const std::string& cwd, int timeoutMs,
                                  size_t maxOutputBytes, const std::string& stdinText) {
    return runProcessInternal(argv, cwd, timeoutMs, maxOutputBytes, &stdinText);
}
