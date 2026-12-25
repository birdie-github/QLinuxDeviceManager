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
pid_t reap(pid_t child, int *status, int flags)
{
    pid_t result;
    do {
        result = waitpid(child, status, flags);
    } while (result < 0 && errno == EINTR);
    return result;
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
    if (!error) error = posix_spawn(&child, argv[0], &actions, nullptr, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    if (error) return {{}, error};
    output.reset();

    QByteArray bytes;
    int status = 0;
    bool eof = false, exited = false;
    while (!eof || !exited) {
        if (thread->isInterruptionRequested()) { error = ECANCELED; break; }
        if (timer.elapsed() >= budgetMs) { error = ETIMEDOUT; break; }
        char buffer[4096];
        const ssize_t count = read(input.fd, buffer, sizeof(buffer));
        if (count > 0) {
            if (count > limit - bytes.size()) { error = EOVERFLOW; break; }
            bytes.append(buffer, count);
        } else if (!count) {
            eof = true;
        } else if (errno != EAGAIN && errno != EINTR) {
            error = errno;
            break;
        }
        if (!exited) {
            const pid_t result = reap(child, &status, WNOHANG);
            if (result < 0) return {{}, errno}; // Never signal an unowned PID.
            exited = result == child;
        }
        if (!eof && count <= 0) {
            pollfd ready{input.fd, POLLIN, 0};
            poll(&ready, 1, 25);
        } else if (eof && !exited) {
            poll(nullptr, 0, 10);
        }
    }
    if (error) {
        if (!exited && reap(child, nullptr, WNOHANG) == 0) {
            kill(child, SIGKILL);
            if (reap(child, nullptr, WNOHANG) == 0) {
                // A driver can remain in uninterruptible sleep. Never block the
                // worker or require another query to reap a normally killed child.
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
