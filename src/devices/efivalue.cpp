#include "efivalue.h"
#include "devicematch.h"
#include "core/fileread.h"
#include <QThread>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

EfiSnapshot readEfiSnapshot(const Device &device)
{
    const auto failure = [](int code) -> EfiSnapshot {
        const auto state = code == EACCES || code == EPERM ? ReadState::PermissionDenied
            : code == ENOENT || code == ENODEV ? ReadState::Removed : ReadState::Error;
        return {{state, {}, code}, {}, false, false};
    };
    using PropertyRead::inodeIdentity;
    if (!DeviceMatch::efi(device)) return {{ReadState::NotApplicable, {}, 0}, {}, false, false};
    const auto path = device.path.toUtf8();
    struct stat before {};
    if (lstat(path.constData(), &before) != 0) return failure(errno);
    if (inodeIdentity(before) != device.incarnation) return failure(ENODEV);
    if (!S_ISREG(before.st_mode) || !(before.st_mode & S_IROTH)) return failure(EACCES);
    const int fd = open(path.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return failure(errno);
    PropertyRead::Descriptor closeFile(fd);
    struct stat opened {};
    if (fstat(fd, &opened) != 0) return failure(errno);
    if (inodeIdentity(opened) != device.incarnation) return failure(ENODEV);
    if (!S_ISREG(opened.st_mode) || !(opened.st_mode & S_IROTH)) return failure(EACCES);

    EfiSnapshot result;
    constexpr int limit = 65536;
    const int error = PropertyRead::readBounded(fd, limit, result.bytes, &result.truncated);
    if (error == ECANCELED) return failure(error);
    if (error) result = failure(error);

    struct stat after {};
    if (lstat(path.constData(), &after) != 0) return failure(errno);
    if (inodeIdentity(after) != device.incarnation) return failure(ENODEV);
    if (!S_ISREG(after.st_mode) || !(after.st_mode & S_IROTH)) return failure(EACCES);
    if (QThread::currentThread()->isInterruptionRequested()) return failure(ECANCELED);
    result.instanceValidated = true;
    if (result.status.error) return result;
    result.status = {ReadState::Available, {}, 0};
    return result;
}
