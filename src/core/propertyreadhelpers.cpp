#include "propertyreadhelpers.h"
#include "measurement.h"
#include <sys/sysmacros.h>
#include <QFileInfo>
#include <QThread>
#include <cerrno>

namespace PropertyRead {
std::optional<dev_t> deviceNumber(const QString &text)
{
    const auto colon = text.indexOf(':');
    if (colon <= 0) return {};
    const auto maj = Measurement::decimalText<uint>(text.left(colon));
    const auto min = Measurement::decimalText<uint>(text.mid(colon + 1));
    if (!maj || !min) return {};
    return makedev(*maj, *min);
}

Attribute failure(int error)
{
    Attribute a;
    a.error = error;
    a.state = error == EACCES || error == EPERM ? ReadState::PermissionDenied
        : error == ENODEV ? ReadState::Removed
        : error == ENOENT || error == ENODATA ? ReadState::Unavailable : ReadState::Error;
    return a;
}
Attribute systemFailure(int error)
{
    return {error == EACCES || error == EPERM ? ReadState::PermissionDenied
        : error == ENOENT ? ReadState::Unavailable : ReadState::Error, {}, error};
}
Attribute readText(int directory, const char *name)
{
    QByteArray bytes;
    const int error = readBoundedAt(directory, name, attributeLimit, bytes);
    if (error) return failure(error);
    return available(QString::fromUtf8(bytes).trimmed());
}
Attribute readTextFile(const QString &path, qsizetype limit)
{
    QByteArray bytes;
    const int error = readBoundedFile(path, limit, bytes);
    return error ? failure(error) : available(QString::fromUtf8(bytes).trimmed());
}
QString readTextValue(int directory, const char *name)
{
    const Attribute attr = readText(directory, name);
    return attr.state == ReadState::Available ? attr.value : QString();
}
void readFields(int directory, std::initializer_list<TextField<QString>> fields)
{
    for (const auto &field : fields)
        field.destination = readTextValue(directory, field.name);
}
void readFields(int directory, std::initializer_list<TextField<Attribute>> fields, int openError)
{
    for (const auto &field : fields)
        field.destination = openError ? failure(openError) : readText(directory, field.name);
}
Attribute linkTarget(int directory, const char *name)
{
    char buffer[attributeLimit + 1];
    const ssize_t size = readlinkat(directory, name, buffer, sizeof(buffer));
    if (size < 0) return failure(errno);
    if (size > attributeLimit) return failure(EOVERFLOW);
    return available(QString::fromUtf8(buffer, static_cast<int>(size)));
}

Attribute linkName(int directory, const char *name)
{
    Attribute target = linkTarget(directory, name);
    if (target.state == ReadState::Available) target.value = QFileInfo(target.value).fileName();
    return target;
}

void OptionalSysfs::read(std::initializer_list<Field> fields, const char *subdir) const
{
    auto *thread = QThread::currentThread();
    if (thread->isInterruptionRequested()) return;
    auto child = subdir ? openDirectoryAt(directory, subdir) : Descriptor(-1);
    const int fd = subdir ? child.fd : directory;
    if (fd < 0) return;
    const QString base = subdir ? path + '/' + QLatin1String(subdir) : path;
    for (const auto &field : fields) {
        if (thread->isInterruptionRequested()) return;
        const bool link = field.kind == Kind::LinkName;
        auto attr = link ? linkName(fd, field.name) : readText(fd, field.name);
        if (attr.state != ReadState::Available) continue;
        if (attr.value.isEmpty()) continue;
        const QString key = prefix + QLatin1String(field.key ? field.key : field.name);
        values.insert(key, attr);
        sources.insert(key, base + '/' + QLatin1String(field.name));
    }
}
}
