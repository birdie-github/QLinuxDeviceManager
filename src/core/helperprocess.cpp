#include "helperprocess.h"
#include "fileread.h"

#include <QElapsedTimer>
#include <QThread>
#include <cerrno>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <system_error>
#include <thread>

namespace {
int spawnGroup(pid_t *child, char *const argv[], const posix_spawn_file_actions_t *actions)
{
    posix_spawnattr_t attributes;
    int error = posix_spawnattr_init(&attributes);
    if (error) return error;
    error = posix_spawnattr_setpgroup(&attributes, 0);
    if (!error) error = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    if (!error) error = posix_spawn(child, argv[0], actions, &attributes, argv, environ);
    posix_spawnattr_destroy(&attributes);
    return error;
}

pid_t reap(pid_t child, int *status, int flags)
{
    pid_t result;
    do {
        result = waitpid(child, status, flags);
    } while (result < 0 && errno == EINTR);
    return result;
}

// Observe exit without releasing the PID. It also names the process group
// until we have finished with any descendants that inherited stdout.
int observeExit(pid_t child, bool &exited)
{
    siginfo_t info{};
    while (waitid(P_PID, child, &info, WEXITED | WNOHANG | WNOWAIT) < 0) {
        if (errno != EINTR) return errno;
    }
    exited = info.si_pid == child;
    return 0;
}

bool reapAfterKill(pid_t child)
{
    QElapsedTimer grace;
    grace.start();
    while (reap(child, nullptr, WNOHANG) == 0) {
        if (grace.elapsed() >= 30) return false;
        poll(nullptr, 0, 1);
    }
    return true;
}

struct Release {
    std::atomic_bool &busy;
    bool transferred = false;
    ~Release() { if (!transferred) busy.store(false); }
};
}

HelperReply HelperProcess::run(char *const argv[], int budgetMs, int limit, int inherited,
                               bool silenceErrors, int *exitCode)
{
    if (budgetMs <= 0) return {{}, ETIMEDOUT};
    if (busy->exchange(true)) return {{}, EAGAIN};
    Release release{*busy};
    if (pending > 0) {
        const pid_t result = reap(pending, nullptr, WNOHANG);
        if (!result) return {{}, EAGAIN};
        if (result < 0 && errno != ECHILD) return {{}, errno};
        pending = -1;
    }
    auto *thread = QThread::currentThread();
    if (thread->isInterruptionRequested()) return {{}, ECANCELED};
    int pipes[2];
    if (pipe2(pipes, O_CLOEXEC | O_NONBLOCK) != 0) return {{}, errno};
    PropertyRead::Descriptor input(pipes[0]), output(pipes[1]);
    if (fcntl(output.fd, F_SETFL, 0) < 0) return {{}, errno};

    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (error) return {{}, error};
    if (inherited >= 0)
        error = posix_spawn_file_actions_adddup2(&actions, inherited, inherited);
    if (!error) error = posix_spawn_file_actions_adddup2(&actions, output.fd, STDOUT_FILENO);
    if (!error) error = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    // Both original pipe ends have CLOEXEC. Install stderr last in case it was closed.
    if (!error && silenceErrors)
        error = posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    QElapsedTimer timer;
    timer.start();
    pid_t child = -1;
    if (!error) error = spawnGroup(&child, argv, &actions);
    posix_spawn_file_actions_destroy(&actions);
    if (error) return {{}, error};
    output.reset();

    QByteArray bytes;
    int status = 0;
    bool exited = false;
    for (;;) {
        if (thread->isInterruptionRequested()) { error = ECANCELED; break; }
        if (timer.elapsed() >= budgetMs) { error = ETIMEDOUT; break; }
        char buffer[4096];
        const ssize_t count = read(input.fd, buffer, sizeof(buffer));
        if (count > 0) {
            if (count > limit - bytes.size()) { error = EOVERFLOW; break; }
            bytes.append(buffer, count);
            continue;
        }
        if (count < 0) {
            if (errno == EINTR) continue;
            if (errno != EAGAIN) { error = errno; break; }
        }
        if (!count) {
            const pid_t result = reap(child, &status, WNOHANG);
            if (result < 0) return {{}, errno};
            if (result == child) break;
            poll(nullptr, 0, 10);
            continue;
        }
        if (!exited) {
            if (const int err = observeExit(child, exited)) return {{}, err};
            // A descendant may keep the pipe open after the helper exits.
            // Stop it, then drain any final bytes written before exit.
            if (exited) kill(-child, SIGKILL);
        }
        pollfd ready{input.fd, POLLIN, 0};
        poll(&ready, 1, 25);
    }
    if (error) {
        // Never signal a group after losing ownership of its leader.
        if (observeExit(child, exited) == 0) {
            kill(-child, SIGKILL);
            if (!reapAfterKill(child)) {
                // A driver may remain in uninterruptible sleep. Keep the slot
                // reserved without blocking the worker indefinitely.
                try {
                    std::thread([slot = busy, child] {
                        reap(child, nullptr, 0);
                        slot->store(false);
                    }).detach();
                    release.transferred = true;
                } catch (const std::system_error &) {
                    pending = child; // Retry on the next request if threads are exhausted.
                }
            }
        }
        return {{}, error};
    }
    if (!WIFEXITED(status)) return {{}, EPROTO};
    if (exitCode) *exitCode = WEXITSTATUS(status);
    else if (WEXITSTATUS(status) != 0) return {{}, EPROTO};
    return {bytes, 0};
}
