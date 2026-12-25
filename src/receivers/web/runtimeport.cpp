#include "runtimeport.h"
#include "core/fileread.h"
#include <QFile>
#include <QList>
#include <QTemporaryFile>
#include <cstdio>
#include <fcntl.h>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>

namespace WebReport {
bool readPortRecord(const QString &path, pid_t &pidOut, quint16 &portOut)
{
    const auto native = QFile::encodeName(path);
    PropertyRead::Descriptor file(::open(native.constData(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC));
    if (file.fd < 0) return false;
    struct stat st {};
    if (::fstat(file.fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid()
        || (st.st_mode & 0077) || st.st_size <= 0 || st.st_size > 128)
        return false;
    QByteArray record;
    if (PropertyRead::readBounded(file.fd, 128, record)) return false;
    if (record.size() != st.st_size || record.contains('\0')) return false;
    const auto lines = record.trimmed().split('\n');
    if (lines.size() != 2) return false;
    bool pidOk = false, portOk = false;
    const qint64 pid = lines.at(0).toLongLong(&pidOk);
    const uint port = lines.at(1).toUInt(&portOk);
    if (!pidOk || !portOk || pid <= 1 || pid > std::numeric_limits<pid_t>::max()
        || port == 0 || port > 65535U)
        return false;
    pidOut = static_cast<pid_t>(pid);
    portOut = static_cast<quint16>(port);
    return true;
}

bool writeRuntimePortFile(const QString &path, quint16 port)
{
    QTemporaryFile file(path + QStringLiteral(".XXXXXX"));
    if (!file.open()) return false;
    const QByteArray content = QByteArray::number(static_cast<qint64>(getpid())) + '\n'
        + QByteArray::number(port) + '\n';
    if (file.write(content) != content.size() || !file.flush()) return false;
    if (::rename(QFile::encodeName(file.fileName()).constData(), QFile::encodeName(path).constData()) != 0)
        return false;
    file.setAutoRemove(false);
    return true;
}
}
