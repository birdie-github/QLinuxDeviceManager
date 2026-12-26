#include "core/propertyreadhelpers.h"
#include "collectors/devices/commonproperties.h"
#include "reports/valueformat.h"
#include "core/naturalsort.h"
#include "core/sysfsselection.h"
#include "collectors/system/systemproperties.h"
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <cerrno>
#include <sys/sysmacros.h>
#include <cstdio>

using namespace PropertyRead;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) { std::fprintf(stderr, "%s\n", message); ++failures; }
    };
    check(deviceNumber("261:0") == makedev(261, 0) && deviceNumber("0:0") == makedev(0, 0),
          "Device numbers retain zero components");
    for (const char *bad : {"261", "abc:0", "1:2:3", "+1:2", "1: 2", ":0", "0:", "0:4294967296"})
        check(!deviceNumber(bad), "Invalid device identity");
    QTemporaryDir root;
    if (!root.isValid()) return 1;
    auto directory = openDirectoryAt(AT_FDCWD, QFile::encodeName(root.path()).constData());
    const int fd = directory.fd;
    if (fd < 0) return 1;
    QByteArray preserved("prefix");
    check(mkfifoat(fd, "fifo", 0600) == 0 && readBoundedAt(fd, "fifo", 64, preserved) == EINVAL
          && preserved == "prefix", "Reject non-regular attributes without waiting for a writer");
    const auto writeFile = [&](const QString &name, const QByteArray &data) {
        QFile file(root.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.flush();
    };
    if (!writeFile("empty", {}) || !writeFile("type", "  USB\n")
        || !writeFile("exact", QByteArray(4096, 'a')) || !writeFile("large", QByteArray(4097, 'b'))
        || !writeFile("binary", QByteArray("a\0b", 3)) || mkdirat(fd, "power", 0700)
        || !writeFile("power/control", "auto") || symlinkat("power/control", fd, "alias")
        || symlinkat("power", fd, "linked")) return 1;

    check(readBoundedFile(root.filePath("fifo"), 64, preserved) == EINVAL
          && readBoundedFile(root.filePath("alias"), 64, preserved) == ELOOP
          && readBoundedFile(root.filePath("missing"), 64, preserved) == ENOENT
          && readBoundedFile(root.filePath("type") + QChar(QChar::Null) + QStringLiteral("suffix"), 64, preserved) == EINVAL
          && readBoundedFile(root.filePath("large"), 4096, preserved) == EOVERFLOW
          && preserved == "prefix", "Path reads reject unsafe or oversized inputs without partial data");
    check(readTextFile(root.filePath("linked/control"), 4).value == "auto"
          && readTextFile(root.filePath("type"), 6).value == "USB",
          "Allow intermediate sysfs links and trim bounded text");

    const auto empty = readText(fd, "empty");
    check(empty.state == ReadState::Available && empty.value.isEmpty(), "empty success");
    const auto missing = readText(fd, "missing");
    check(missing.state == ReadState::Unavailable && missing.error == ENOENT, "missing attribute");
    check(readText(fd, "exact").value.size() == 4096, "exact text limit");
    const auto large = readText(fd, "large");
    check(large.state == ReadState::Error && large.error == EOVERFLOW && large.value.isEmpty(), "text overflow");
    check(readText(fd, "alias").error == ELOOP && openDirectoryAt(fd, "linked").fd < 0, "refuse final symlinks");
    check(linkTarget(fd, "alias").value == "power/control" && linkName(fd, "alias").value == "control",
          "link path and basename");
    check(linkName(fd, "type").error == EINVAL, "non-link failure survives basename extraction");
    Attribute denied;
    readFields(fd, {{"type", denied}}, EACCES);
    check(denied.state == ReadState::PermissionDenied && denied.error == EACCES, "parent open failure");
    check(failure(ENODEV).state == ReadState::Removed && systemFailure(ENODEV).state == ReadState::Error,
          "only device errors imply removal");
    check(failure(ENODATA).state == ReadState::Unavailable && systemFailure(ENODATA).error == ENODATA
          && systemFailure(ENODATA).state == ReadState::Error, "distinct no-data policies");
    check(failure(EIO).state == ReadState::Error && administrativeReadHint(failure(EIO)).isEmpty()
          && !administrativeReadHint(denied).isEmpty(), "only permission failures warrant access hints");

    QByteArray bytes("x");
    check(readBoundedAt(fd, "large", 4097, bytes) == EOVERFLOW && bytes == "x", "rollback after full chunk");
    check(readBoundedAt(fd, "binary", 4, bytes) == 0 && bytes == QByteArray("xa\0b", 4), "binary append");
    bytes.clear();
    check(readBoundedAt(fd, "empty", 0, bytes) == 0 && readBoundedAt(fd, "type", 0, bytes) == EOVERFLOW,
          "zero limit probes EOF");
    check(readBounded(-1, 1, bytes) == EBADF && readBounded(fd, -1, bytes) == EINVAL, "raw read errors");
    Descriptor input(openat(fd, "large", O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    bool truncated = false;
    check(readBounded(input.fd, 4096, bytes, &truncated) == 0 && truncated && bytes == QByteArray(4096, 'b'),
          "explicit prefix mode");
    input.reset();
    check(input.fd == -1, "early descriptor release");
    check(!readRegistryFile(root.path(), 64, bytes) && !readRegistryFile(root.filePath("type"), 5, bytes)
          && readRegistryFile(root.filePath("type"), 6, bytes) && bytes == "  USB\n", "regular file bounds");

    CommonProperties snapshot;
    OptionalSysfs optional{fd, root.path(), snapshot.values, snapshot.sources};
    optional.read({{"empty"}, {"missing"}, {"alias", "name", OptionalSysfs::Kind::LinkName}, {"type"}});
    optional.read({{"control"}}, "power");
    optional.read({{"control", "unsafe"}}, "linked");
    check(snapshot.values.size() == 3 && snapshot.values.value("name").value == "control"
          && snapshot.values.value("type").value == "USB" && snapshot.sources.size() == 3
          && snapshot.sources.value("control") == root.filePath("power/control"), "optional fields and provenance");
    put(snapshot, "type", denied, "replacement");
    check(snapshot.values.value("type").error == EACCES && snapshot.sources.value("type") == "replacement",
          "replace both source and value");
    check(combineSources({"one", " ", "two", "one"}) == "one\ntwo", "source order and deduplication");
    QStringList names {"card10", "card2"};
    naturalSort(names);
    check(names.first() == "card2", "numeric name ordering");
    const QString raw = "a [b]\t[c] a";
    const auto selection = SysfsSelection::parse(raw);
    QStringList tokens;
    check(selection.active == "c" && selection.supported.size() == 4 && parseBracketedToken(raw, &tokens) == "b"
          && tokens == QStringList({"a", "b", "c"}), "selection marker and duplicate policies");

    class CancelledRead final : public QThread {
    public:
        int parent = -1;
        Attribute result;
        void run() override
        {
            requestInterruption();
            result = readText(parent, "type");
        }
    } worker;
    worker.parent = fd;
    worker.start();
    worker.wait();
    check(worker.result.error == ECANCELED && worker.result.state == ReadState::Error, "cancelled read");
    return failures ? 1 : 0;
}
