#include "fileread.h"
#include <QFile>
#include <QThread>
#include <cerrno>
#include <limits>

namespace PropertyRead {
int readBounded(int fd, qsizetype limit, QByteArray &bytes, bool *truncated)
{
    if (truncated) *truncated = false;
    if (limit < 0) return EINVAL;
    if (bytes.size() > limit) return EOVERFLOW;
    const auto initial = bytes.size();
    const auto reject = [&](int error) {
        bytes.truncate(initial);
        return error;
    };
    auto *thread = QThread::currentThread();
    char buffer[4096];
    for (;;) {
        if (thread->isInterruptionRequested()) return reject(ECANCELED);
        const auto remaining = limit - bytes.size();
        // Probe for overflow without ever computing limit + 1.
        const auto wanted = remaining >= qsizetype(sizeof(buffer)) ? sizeof(buffer) : size_t(remaining) + 1;
        const ssize_t count = ::read(fd, buffer, wanted);
        if (count < 0) {
            if (errno == EINTR) continue;
            return reject(errno);
        }
        if (thread->isInterruptionRequested()) return reject(ECANCELED);
        if (!count) return 0;
        if (count > remaining) {
            if (!truncated) return reject(EOVERFLOW);
            bytes.append(buffer, remaining);
            *truncated = true;
            return 0;
        }
        bytes.append(buffer, count);
    }
}

int readBoundedAt(int parent, const char *name, qsizetype limit, QByteArray &bytes)
{
    int fd;
    do {
        fd = openat(parent, name, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    } while (fd < 0 && errno == EINTR);
    Descriptor file(fd);
    if (file.fd < 0) return errno;
    struct stat info {};
    if (fstat(file.fd, &info) != 0) return errno;
    if (!S_ISREG(info.st_mode)) return EINVAL;
    return readBounded(file.fd, limit, bytes);
}

int readBoundedFile(const QString &path, qsizetype limit, QByteArray &bytes)
{
    if (path.contains(QChar::Null)) return EINVAL;
    const QByteArray name = QFile::encodeName(path);
    return readBoundedAt(AT_FDCWD, name.constData(), limit, bytes);
}

bool readRegistryFile(const QString &path, qint64 limit, QByteArray &bytes)
{
    if (limit < 0 || limit == std::numeric_limits<qint64>::max()) return false;
    Descriptor input(open(QFile::encodeName(path).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
    if (input.fd < 0) return false;
    struct stat info {};
    if (fstat(input.fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size > limit) return false;
    // Keep static registry initialization independent of worker interruption.
    QFile file;
    if (!file.open(input.fd, QIODevice::ReadOnly, QFileDevice::DontCloseHandle)) return false;
    const auto data = file.read(limit + 1);
    if (file.error() != QFileDevice::NoError || data.size() > limit) return false;
    bytes = data;
    return true;
}
}
