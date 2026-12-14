#pragma once

#include <cstddef>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// ProcessRunner: ejecución de procesos externos sin shell.
//
// Requisitos:
//   - posix_spawn (no fork) porque la app es multihilo.
//   - grupo de procesos propio para matar descendientes en timeout.
//   - stdout/stderr drenados en paralelo con poll (evita deadlock por pipe lleno),
//     lectura no bloqueante y manejo de EINTR.
//   - límite duro de bytes; al superarlo se mata el proceso.
//   - entorno controlado (LC_ALL=C, GIT_OPTIONAL_LOCKS=0, GIT_TERMINAL_PROMPT=0, GIT_PAGER=cat).
//   - nunca usa shell ni concatena argumentos.
// ---------------------------------------------------------------------------

struct ProcessResult {
    bool ok = false;
    bool timedOut = false;
    bool outputTooLarge = false;
    int exitCode = -1;
    std::string stdoutText;
    std::string stderrText;
};

ProcessResult runProcess(const std::vector<std::string>& argv,
                         const std::string& cwd, int timeoutMs, size_t maxOutputBytes);

// Variante con stdin literal. El contenido se prepara en un memfd antes del spawn
// (sin shell ni pipe interactivo), 
// por lo que no puede bloquear al padre ni quedar sujeto a SIGPIPE. 
// Los demás controles son los de runProcess().
ProcessResult runProcessWithInput(const std::vector<std::string>& argv,
                                  const std::string& cwd,
                                  int timeoutMs, size_t maxOutputBytes, const std::string& stdinText);
