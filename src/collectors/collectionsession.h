#pragma once

#include "devices/deviceproperties.h"
#include "system/systemproperties.h"
#include <QDateTime>
#include <functional>
#include <optional>

namespace Collection {
enum class Kind { Computer, Group, Device, Resource };
struct Row {
    Kind kind;
    QString label;
    int depth;
    int device = -1; // Index of the owned device or resource owner, never a model index.
};

class Selection {
public:
    static constexpr int maxRows = 65536;
    static constexpr int maxDevices = 8192;
    QString view, query;
    quint64 generation = 0;
    bool filtered = false;
    bool includeSystem = false;
    bool showAll = false;

    // Duplicate projections reference the first observation in preorder.
    bool append(Kind kind, const QString &label, int depth, const Device *device = nullptr);
    const QVector<Row> &rows() const { return rows_; }
    const QVector<Device> &devices() const { return devices_; }
    bool valid() const { return valid_; }
    void invalidate() { valid_ = false; }
private:
    QVector<Row> rows_;
    QVector<Device> devices_;
    QHash<QString, int> indices_;
    bool valid_ = true;
};

enum class Status { Complete, Cancelled, InvalidSelection, LimitExceeded, CredentialsChanged, OutputFailed };
struct Result {
    Status status = Status::Complete;
    QDateTime started, finished;
    int completed = 0, failed = 0, total = 0;
};
struct Request {
    Selection selection;
    std::optional<int> single; // Device index. Suppresses system and sibling reads.
    int maxDevices = Selection::maxDevices;
    int timeoutMs = 300000;
};
struct Callbacks {
    // Synchronous worker calls. Stage output until the final Result is Complete.
    std::function<bool(const SystemProperties &)> system;
    std::function<bool(int, const DeviceProperties &)> device;
    // Called before each read. Null device denotes system information.
    std::function<bool(int, int, const Device *)> progress;
    std::function<bool()> cancelled;
};

using Reader = std::function<DeviceProperties(const Device &, CollectionPurpose, StorageObservations *)>;
Result run(Request request, const Callbacks &callbacks, const Reader &read = collectDeviceProperties);
} // namespace Collection
