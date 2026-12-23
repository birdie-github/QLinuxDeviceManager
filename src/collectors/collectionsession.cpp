#include "collectionsession.h"
#include "devices/commonpropertyreader.h"
#include "devices/storage/internal.h"
#include <QElapsedTimer>
#include <QThread>
#include <algorithm>
#include <cerrno>
#include <unistd.h>
#include <utility>

namespace Collection {
bool Selection::append(Kind kind, const QString &label, int depth, const Device *device)
{
    if (!valid_ || rows_.size() >= maxRows || label.size() > 4096 || depth < 0
        || depth > (rows_.isEmpty() ? 0 : rows_.last().depth + 1)
        || (kind == Kind::Device || kind == Kind::Resource) != bool(device)) {
        invalidate();
        return false;
    }
    int index = -1;
    if (device) {
        index = indices_.value(device->path, -1);
        if (device->path.isEmpty() || device->incarnation.isEmpty()
            || (index < 0 && devices_.size() >= maxDevices)
            || (index >= 0 && (devices_[index].generation != device->generation
                               || devices_[index].incarnation != device->incarnation))) {
            invalidate();
            return false;
        }
        if (index < 0) {
            index = static_cast<int>(devices_.size());
            indices_.insert(device->path, index);
            devices_.append(*device);
        }
    }
    rows_.append({kind, label, depth, index});
    return true;
}

Result run(Request request, const Callbacks &callbacks, const Reader &read)
{
    Result result;
    result.started = QDateTime::currentDateTimeUtc();
    QElapsedTimer elapsed;
    elapsed.start();
    const auto finish = [&](Status status) {
        result.status = status;
        result.finished = QDateTime::currentDateTimeUtc();
        return result;
    };
    const auto &devices = request.selection.devices();
    const bool system = !request.single && request.selection.includeSystem;
    const int count = request.single ? 1 : static_cast<int>(devices.size());
    result.total = count + int(system);
    if (!request.selection.valid() || (system && !callbacks.system)
        || (count && (!callbacks.device || !read))
        || (request.single && (*request.single < 0 || *request.single >= devices.size())))
        return finish(Status::InvalidSelection);
    if (count > request.maxDevices) return finish(Status::LimitExceeded);

    const auto uid = geteuid();
    const auto gid = getegid();
    const auto stop = [&] {
        if (geteuid() != uid || getegid() != gid) return Status::CredentialsChanged;
        if (QThread::currentThread()->isInterruptionRequested() || (callbacks.cancelled && callbacks.cancelled()))
            return Status::Cancelled;
        if (elapsed.elapsed() >= std::min(request.timeoutMs, 300000)) return Status::LimitExceeded;
        return Status::Complete;
    };
    StorageObservations observations;
    for (int step = 0; step < result.total; ++step) {
        if (auto status = stop(); status != Status::Complete) return finish(status);
        const int index = request.single.value_or(step - int(system));
        const Device *device = index < 0 ? nullptr : &devices.at(index);
        if (callbacks.progress && !callbacks.progress(step, result.total, device))
            return finish(Status::Cancelled);
        if (auto status = stop(); status != Status::Complete) return finish(status);
        if (!device) {
            const auto snapshot = collectSystemProperties();
            if (auto status = stop(); status != Status::Complete) return finish(status);
            if (!callbacks.system(snapshot)) return finish(Status::OutputFailed);
        } else {
            auto snapshot = read(*device, CollectionPurpose::DetailedExport, &observations);
            if (auto status = stop(); status != Status::Complete) return finish(status);
            if (snapshot.error == ECANCELED) return finish(Status::Cancelled);
            if (snapshot.device.path != device->path || snapshot.device.incarnation != device->incarnation
                || snapshot.device.generation != device->generation) {
                snapshot.state = ReadState::Removed;
                snapshot.error = ENODEV;
            } else if (snapshot.state == ReadState::Available) {
                const auto identity = checkDeviceIdentity(*device);
                snapshot.state = identity.state;
                snapshot.error = identity.error;
            }
            if (snapshot.state != ReadState::Available) {
                // Never expose family payloads after a failed binding or identity check.
                DeviceProperties failure;
                failure.device = *device;
                failure.state = snapshot.state;
                failure.error = snapshot.error;
                snapshot = std::move(failure);
                ++result.failed;
            }
            if (auto status = stop(); status != Status::Complete) return finish(status);
            if (!callbacks.device(index, snapshot)) return finish(Status::OutputFailed);
        }
        ++result.completed;
    }
    return finish(stop());
}
} // namespace Collection
