#pragma once

#include <QByteArray>
#include <atomic>
#include <memory>
#include <sys/types.h>

struct HelperReply {
    QByteArray bytes;
    int error = 0;
};

// One process-lifetime slot per family, including any child awaiting reaping.
class HelperProcess {
public:
    HelperProcess() = default;
    HelperProcess(const HelperProcess &) = delete;
    HelperProcess &operator=(const HelperProcess &) = delete;

    // Supplying exitCode accepts any normal exit and returns its status.
    HelperReply run(char *const argv[], int budgetMs, int limit, int inherited = -1,
                    bool silenceErrors = false, int *exitCode = nullptr);

private:
    // The waiter may outlive the owner during process shutdown.
    const std::shared_ptr<std::atomic_bool> busy = std::make_shared<std::atomic_bool>(false);
    pid_t pending = -1;
};
