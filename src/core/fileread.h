#pragma once
#include <QByteArray>
#include <QString>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace PropertyRead {
struct Descriptor {
    int fd;
    explicit Descriptor(int value) : fd(value) {}
    ~Descriptor() { reset(); }
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;

    void reset()
    {
        if (fd >= 0) ::close(fd);
        fd = -1;
    }
};

// Return an owner even on failure. Capture errno before doing other work.
inline Descriptor openDirectoryAt(int parent, const char *name)
{
    return Descriptor(openat(parent, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
}

inline QString inodeIdentity(const struct stat &info)
{
    return QStringLiteral("%1:%2").arg(static_cast<qulonglong>(info.st_dev))
        .arg(static_cast<qulonglong>(info.st_ino));
}

// Append to bytes, counting existing bytes against limit. Return errno or zero.
// A supplied truncation flag opts into retaining a prefix on overflow.
[[nodiscard]] int readBounded(int fd, qsizetype limit, QByteArray &bytes, bool *truncated = nullptr);
[[nodiscard]] int readBoundedAt(int parent, const char *name, qsizetype limit, QByteArray &bytes);
[[nodiscard]] int readBoundedFile(const QString &path, qsizetype limit, QByteArray &bytes);

// Optional local lookup tables. Reject non-regular files and oversized data.
bool readRegistryFile(const QString &path, qint64 limit, QByteArray &bytes);
}
