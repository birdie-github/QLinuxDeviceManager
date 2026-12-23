#include "collectors/collectionsession.h"
#include "core/fileread.h"
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char **argv)
{
    using namespace Collection;
    QCoreApplication app(argc, argv);
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) {
            std::fprintf(stderr, "%s\n", message);
            ++failures;
        }
    };
    Request request;
    const auto empty = run(request, {});
    check(empty.status == Status::Complete && !empty.total && empty.started.isValid()
              && empty.finished.isValid(), "Empty request");

    // Use the real file-backed reader without accessing efivarfs or udev.
    QTemporaryDir dir;
    if (!dir.isValid()) return 1;
    QFile file(dir.filePath("entry"));
    if (!file.open(QIODevice::WriteOnly) || file.write("sample") != 6 || !file.flush()
        || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadOther)) return 1;
    struct stat info {};
    if (fstat(file.handle(), &info)) return 1;
    Device first;
    first.path = file.fileName();
    first.subsystem = QStringLiteral("efivarfs");
    first.incarnation = PropertyRead::inodeIdentity(info);
    first.generation = 17;
    Device missing = first;
    missing.path = dir.filePath("absent");
    missing.generation = 18;
    auto &selection = request.selection;
    selection.filtered = true;
    selection.generation = 42;
    selection.query = QStringLiteral("same");
    check(selection.append(Kind::Group, QStringLiteral("group"), 0)
              && selection.append(Kind::Device, selection.query, 1, &first)
              && selection.append(Kind::Resource, QStringLiteral("resource"), 2, &first)
              && selection.append(Kind::Device, selection.query, 1, &missing)
              && selection.append(Kind::Device, selection.query, 1, &first), "Append selection");
    check(selection.rows().size() == 5 && selection.rows().first().device == -1
              && selection.rows().last().device == 0 && selection.rows().at(2).device == 0
              && selection.devices().size() == 2, "Alias and group identity");

    int reads = 0, outputs = 0;
    const Reader read = [&](const Device &d, CollectionPurpose purpose, StorageObservations *cache) {
        ++reads;
        check(purpose == CollectionPurpose::DetailedExport && cache, "Export policy");
        return collectDeviceProperties(d, purpose, cache);
    };
    Callbacks callbacks;
    callbacks.progress = [&](int step, int total, const Device *d) {
        check(total == 2 && step == outputs && d && d->generation == selection.devices().at(step).generation,
              "Progress order");
        return true;
    };
    callbacks.device = [&](int index, const DeviceProperties &data) {
        ++outputs;
        check(index == 0 ? data.state == ReadState::Available && data.efiBytes == "sample"
                         : data.state == ReadState::Removed && data.efiBytes.isEmpty(), "Device outcome");
        return true;
    };
    auto result = run(request, callbacks, read);
    check(result.status == Status::Complete && result.completed == 2 && result.failed == 1
              && reads == 2 && outputs == 2, "Failed device or repeated alias");
    callbacks.progress = {};
    request.single = 0;
    selection.includeSystem = true;
    result = run(request, callbacks, read);
    check(result.status == Status::Complete && reads == 3 && result.total == 1, "Single fresh observation");
    request.single = 2;
    check(run(request, callbacks, read).status == Status::InvalidSelection, "Invalid device index");
    request.single.reset();
    selection.includeSystem = false;
    request.maxDevices = 1;
    check(run(request, callbacks, read).status == Status::LimitExceeded && reads == 3, "Preflight budget");
    request.maxDevices = 2;
    request.timeoutMs = 0;
    check(run(request, callbacks, read).status == Status::LimitExceeded && reads == 3, "Deadline");
    request.timeoutMs = 300000;
    callbacks.cancelled = [&] { return reads > 3; };
    check(run(request, callbacks, read).status == Status::Cancelled && outputs == 3, "Cancel before output");
    callbacks.cancelled = {};
    callbacks.device = [](int, const DeviceProperties &) { return false; };
    check(run(request, callbacks, read).status == Status::OutputFailed, "Sink failure");

    request.single = 0;
    callbacks.device = [&](int, const DeviceProperties &data) {
        check(data.state == ReadState::Removed && data.efiBytes.isEmpty(), "Stale data escaped revalidation");
        return true;
    };
    result = run(request, callbacks, [&](const Device &d, CollectionPurpose purpose, StorageObservations *cache) {
        auto data = read(d, purpose, cache);
        check(data.state == ReadState::Available, "Replacement setup");
        // Keep the original inode open so it cannot be recycled.
        QFile replacement(d.path);
        check(QFile::remove(d.path) && replacement.open(QIODevice::WriteOnly), "Replace file");
        return data;
    });
    check(result.status == Status::Complete && result.failed == 1, "Replacement not detected");
    ++first.generation;
    check(!selection.append(Kind::Device, selection.query, 1, &first)
              && run(request, callbacks, read).status == Status::InvalidSelection, "Mixed generations");
    return failures ? 1 : 0;
}
