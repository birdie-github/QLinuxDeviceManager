#include "server.h"
#include "collectors/inventory/devicelabel.h"
#include "collectors/inventory/typeprojection.h"
#include "receivers/iconroles.h"
#include "receivers/reportexport.h"
#include "receivers/treesnapshot.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QResource>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <array>
#include <unistd.h>
#include <utility>

static void initServerWebAssetsResource()
{
    Q_INIT_RESOURCE(web_assets);
}

namespace WebReport {
namespace {

constexpr QByteArrayView kSessionCookieName = "qldm_session";

QByteArray randomHex(int numBytes)
{
    QByteArray raw(numBytes, Qt::Uninitialized);
    auto *gen = QRandomGenerator::system();
    int offset = 0;
    while (offset < numBytes) {
        const quint32 word = gen->generate();
        const int take = std::min(4, numBytes - offset);
        for (int i = 0; i < take; ++i)
            raw[offset + i] = static_cast<char>((word >> (i * 8)) & 0xffU);
        offset += take;
    }
    return raw.toHex();
}

QByteArray readWebResource(const QString &path)
{
    initServerWebAssetsResource();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

bool parseDeviceId(const QString &id, int &indexOut)
{
    if (id.size() < 2 || id.at(0) != QLatin1Char('d') || id.size() > 10)
        return false;
    qint64 number = 0;
    for (qsizetype i = 1; i < id.size(); ++i) {
        const QChar c = id.at(i);
        if (c < QLatin1Char('0') || c > QLatin1Char('9'))
            return false;
        number = number * 10 + (c.unicode() - '0');
        if (number > Collection::Selection::maxDevices)
            return false;
    }
    if (number < 1)
        return false;
    indexOut = static_cast<int>(number - 1);
    return true;
}

HttpResponse jsonResponse(int status, const QByteArray &reason, const QByteArray &body)
{
    return {status, reason, QByteArrayLiteral("application/json; charset=utf-8"), body, {}};
}

HttpResponse plainResponse(int status, const QByteArray &reason, const QByteArray &message)
{
    return {status, reason, QByteArrayLiteral("text/plain; charset=utf-8"), message, {}};
}

struct WebIconPack {
    QHash<QString, QByteArray> rolePngs;
    bool icons8 = false;
};

QByteArray readValidatedPng(const QString &path)
{
    static constexpr char kPngMagic[8] = {'\x89', 'P', 'N', 'G', '\r', '\n', '\x1a', '\n'};
    const QFileInfo info(path);
    if (!info.isFile() || info.size() < 8 || info.size() > 256 * 1024)
        return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray bytes = file.read(256 * 1024 + 1);
    if (bytes.size() < 8 || bytes.size() > 256 * 1024
        || bytes.left(8) != QByteArrayView(kPngMagic, 8))
        return {};
    return bytes;
}

WebIconPack loadWebIconPack(const QString &requestedTheme, const QString &explicitDir)
{
    WebIconPack pack;
    if (requestedTheme.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0)
        return pack;
    if (requestedTheme.contains(QLatin1Char('/')) || requestedTheme.contains(QLatin1Char('\\'))
        || requestedTheme.contains(QLatin1String("..")))
        return pack;

    QStringList roots;
    if (!explicitDir.isEmpty()) {
        roots.append(explicitDir);
    } else {
        const QDir appDir(QCoreApplication::applicationDirPath());
        roots.append(appDir.absoluteFilePath(QStringLiteral("../share/QLinuxDeviceManager/icons")));
        roots.append(appDir.filePath(QStringLiteral("icons")));
        roots.append(appDir.absoluteFilePath(QStringLiteral("../resources/external/icon-themes")));
        for (const QString &loc : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
            roots.append(loc + QStringLiteral("/QLinuxDeviceManager/icons"));
#ifdef QLDM_INSTALLED_ICON_THEMES
        roots.append(QStringLiteral(QLDM_INSTALLED_ICON_THEMES));
#endif
        roots.removeDuplicates();
    }

    static constexpr std::array<int, 9> kPreferredSizes = {32, 48, 64, 24, 128, 96, 40, 20, 16};
    static const QStringList kRoles = {
        QStringLiteral("computer"), QStringLiteral("audio"), QStringLiteral("battery"),
        QStringLiteral("bluetooth"), QStringLiteral("camera"), QStringLiteral("disk"),
        QStringLiteral("graphics-card"), QStringLiteral("human-interface"), QStringLiteral("keyboard"),
        QStringLiteral("mouse"), QStringLiteral("monitor"), QStringLiteral("network"),
        QStringLiteral("processor"), QStringLiteral("storage-controller"), QStringLiteral("system-device"),
        QStringLiteral("usb"), QStringLiteral("uefi"), QStringLiteral("other-device"),
        QStringLiteral("ethernet"), QStringLiteral("network-card"),
        QStringLiteral("ssd"), QStringLiteral("usb-memory-stick"), QStringLiteral("nvme")
    };

    const auto loadFromThemeDir = [&](const QDir &themeDir, const QString &themeName) -> bool {
        QHash<QString, QByteArray> loaded;
        for (const QString &role : kRoles) {
            for (const int size : kPreferredSizes) {
                const QString file = themeDir.filePath(QStringLiteral("%1x%1/%2.png").arg(size).arg(role));
                const QByteArray png = readValidatedPng(file);
                if (!png.isEmpty()) {
                    loaded.insert(role, png);
                    break;
                }
            }
        }
        if (loaded.isEmpty())
            return false;
        pack.rolePngs = std::move(loaded);
        pack.icons8 = themeName.startsWith(QLatin1String("Icons8"), Qt::CaseInsensitive);
        return true;
    };

    for (const QString &rootPath : roots) {
        const QDir root(rootPath);
        if (!root.exists())
            continue;
        const QStringList candidates = root.entryList(QDir::Dirs | QDir::Readable | QDir::NoDotAndDotDot, QDir::Name);
        if (!requestedTheme.isEmpty()) {
            if (candidates.contains(requestedTheme)
                && loadFromThemeDir(QDir(root.filePath(requestedTheme)), requestedTheme))
                return pack;
            continue;
        }
        for (const QString &name : candidates) {
            if (loadFromThemeDir(QDir(root.filePath(name)), name))
                return pack;
        }
    }
    return pack;
}

TreeExportSnapshot buildWebVisuals(const Collection::Selection &selection, const WebIconPack &pack,
                                   const QString &capturedAt)
{
    TreeExportSnapshot visuals;
    if (!selection.valid())
        return visuals;
    visuals.view = selection.view;
    visuals.capturedAt = capturedAt;
    visuals.icons8 = pack.icons8 && !pack.rolePngs.isEmpty();

    QHash<QByteArray, int> pngIndices;
    const auto resolveIcon = [&](const QString &primaryRole, const QString &fallbackRole = {}) -> int {
        if (pack.rolePngs.isEmpty())
            return -1;
        QByteArray png = pack.rolePngs.value(primaryRole);
        if (png.isEmpty() && !fallbackRole.isEmpty())
            png = pack.rolePngs.value(fallbackRole);
        if (png.isEmpty())
            return -1;
        const auto existing = pngIndices.constFind(png);
        if (existing != pngIndices.cend())
            return existing.value();
        const int idx = static_cast<int>(visuals.icons.size());
        visuals.icons.append(png);
        pngIndices.insert(png, idx);
        return idx;
    };

    QHash<QString, QString> categoryByLabel;
    for (const Category &cat : categories())
        categoryByLabel.insert(treeExportLine(categoryLabel(cat.id)), QString::fromLatin1(cat.id));

    const auto &rows = selection.rows();
    visuals.rows.reserve(rows.size());
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const auto &row = rows.at(i);
        const bool branch = (i + 1 < rows.size() && rows.at(i + 1).depth > row.depth);
        const bool computer = (row.kind == Collection::Kind::Computer);
        int iconIdx = -1;
        if (!pack.rolePngs.isEmpty()) {
            if (computer) {
                iconIdx = resolveIcon(QStringLiteral("computer"));
            } else if (row.device >= 0 && row.device < selection.devices().size()) {
                const Device &d = selection.devices().at(row.device);
                iconIdx = resolveIcon(ReceiverIcons::deviceRole(d), ReceiverIcons::categoryRole(d.category));
            } else if (row.kind == Collection::Kind::Group) {
                const QString catId = categoryByLabel.value(row.label);
                if (!catId.isEmpty())
                    iconIdx = resolveIcon(ReceiverIcons::categoryRole(catId));
            }
        }
        visuals.rows.append({row.label, row.depth, branch, computer, iconIdx, computer});
    }
    return visuals;
}

bool filterSelectionAndVisuals(const Collection::Selection &srcSel, const TreeExportSnapshot &srcVis,
                               const QString &rawQuery, bool includeIcons,
                               Collection::Selection &outSel, TreeExportSnapshot &outVis)
{
    outSel = {};
    outVis = {};
    if (!srcSel.valid())
        return false;

    const QString query = treeExportLine(rawQuery.trimmed());
    const bool hasVisuals = (srcVis.rows.size() == srcSel.rows().size());

    outSel.view = srcSel.view;
    outSel.query = query;
    outSel.generation = srcSel.generation;
    outSel.filtered = !query.isEmpty();
    outSel.includeSystem = srcSel.includeSystem;
    outSel.showAll = srcSel.showAll;

    outVis.view = srcVis.view.isEmpty() ? srcSel.view : srcVis.view;
    outVis.query = query;
    outVis.capturedAt = srcVis.capturedAt;

    const auto &rows = srcSel.rows();
    const qsizetype n = rows.size();
    QVector<bool> keep(n, true);

    if (!query.isEmpty()) {
        QVector<qsizetype> parent(n, -1);
        QVector<qsizetype> stack;
        QVector<bool> inheritedMatch(n, false);
        keep.fill(false);

        for (qsizetype i = 0; i < n; ++i) {
            const auto &row = rows.at(i);
            if (row.depth < 0 || row.depth > stack.size())
                return false;
            stack.resize(row.depth);
            const qsizetype p = stack.isEmpty() ? -1 : stack.last();
            parent[i] = p;
            const bool direct = row.label.contains(query, Qt::CaseInsensitive);
            inheritedMatch[i] = (p >= 0 && inheritedMatch[p]) || direct;
            if (row.kind == Collection::Kind::Computer || inheritedMatch[i])
                keep[i] = true;
            stack.append(i);
        }
        for (qsizetype i = n - 1; i >= 0; --i) {
            if (keep[i] && parent[i] >= 0)
                keep[parent[i]] = true;
        }
    }

    QVector<qsizetype> keptIndices;
    keptIndices.reserve(n);
    for (qsizetype i = 0; i < n; ++i)
        if (keep[i])
            keptIndices.append(i);

    QHash<int, int> iconRemap;
    const auto remapIcon = [&](int oldIdx) -> int {
        if (!includeIcons || !hasVisuals || oldIdx < 0 || oldIdx >= srcVis.icons.size())
            return -1;
        const auto existing = iconRemap.constFind(oldIdx);
        if (existing != iconRemap.cend())
            return existing.value();
        const int nextIdx = static_cast<int>(outVis.icons.size());
        outVis.icons.append(srcVis.icons.at(oldIdx));
        iconRemap.insert(oldIdx, nextIdx);
        return nextIdx;
    };

    outVis.rows.reserve(keptIndices.size());
    for (qsizetype k = 0; k < keptIndices.size(); ++k) {
        const qsizetype i = keptIndices.at(k);
        const auto &row = rows.at(i);
        const Device *devPtr = (row.device >= 0 && row.device < srcSel.devices().size())
            ? &srcSel.devices().at(row.device) : nullptr;
        if (!outSel.append(row.kind, row.label, row.depth, devPtr))
            return false;
        const bool branch = (k + 1 < keptIndices.size()
                             && rows.at(keptIndices.at(k + 1)).depth > row.depth);
        const bool computer = (row.kind == Collection::Kind::Computer);
        const bool expanded = !query.isEmpty()
            ? branch
            : (hasVisuals ? (srcVis.rows.at(i).expanded && branch) : (computer && branch));
        const int iconIdx = hasVisuals ? remapIcon(srcVis.rows.at(i).icon) : -1;
        outVis.rows.append({row.label, row.depth, branch, expanded, iconIdx, computer});
    }
    outVis.icons8 = includeIcons && srcVis.icons8 && !outVis.icons.isEmpty();
    return outSel.valid();
}

} // namespace

Collection::Selection buildWebSelection(const Inventory &inventory, bool showAll, quint64 revision)
{
    Collection::Selection selection;
    selection.view = QCoreApplication::translate("DeviceModel", "Devices by type");
    selection.includeSystem = true;
    selection.showAll = showAll;
    selection.generation = revision;
    selection.filtered = false;

    const QString hostname = QSysInfo::machineHostName();
    const QString computerLabel = treeExportLine(
        hostname.isEmpty() ? QCoreApplication::translate("ExportDialog", "This computer") : hostname);
    if (!selection.append(Collection::Kind::Computer, computerLabel, 0))
        return selection;

    const auto &devices = inventory.devices;
    if (devices.isEmpty())
        return selection;

    QHash<QString, int> lookup;
    lookup.reserve(devices.size());
    QVector<int> order;
    order.reserve(devices.size());
    for (int i = 0; i < devices.size(); ++i) {
        lookup.insert(devices.at(i).path, i);
        order.append(i);
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        const int cmp = QString::localeAwareCompare(devices.at(a).name, devices.at(b).name);
        return cmp ? cmp < 0 : devices.at(a).path < devices.at(b).path;
    });

    const TypeProjection projection = typeProjection(devices, showAll);
    QSet<QString> knownCategories;
    for (const Category &cat : categories())
        knownCategories.insert(QString::fromLatin1(cat.id));
    QHash<QString, QVector<int>> childrenByParent;
    QHash<QString, QVector<int>> rootsByCategory;

    for (const int idx : order) {
        const Device &d = devices.at(idx);
        if (!projection.included.contains(d.path))
            continue;
        const QString ancestor = projection.parents.value(d.path);
        if (!ancestor.isEmpty() && projection.included.contains(ancestor)) {
            childrenByParent[ancestor].append(idx);
        } else {
            const QString catId = knownCategories.contains(d.category) ? d.category : QStringLiteral("other");
            rootsByCategory[catId].append(idx);
        }
    }

    QSet<QString> emitted;
    std::function<bool(int, int)> emitDevice = [&](int idx, int depth) -> bool {
        const Device &d = devices.at(idx);
        if (emitted.contains(d.path))
            return true;
        emitted.insert(d.path);
        const bool nested = projection.parents.contains(d.path);
        const QString label = treeExportLine(typeDeviceLabel(d, nested, true));
        if (!selection.append(Collection::Kind::Device, label, depth, &d))
            return false;
        const auto kids = childrenByParent.value(d.path);
        for (const int childIdx : kids)
            if (!emitDevice(childIdx, depth + 1))
                return false;
        return true;
    };

    for (const Category &cat : categories()) {
        const auto roots = rootsByCategory.value(cat.id);
        if (roots.isEmpty())
            continue;
        if (!selection.append(Collection::Kind::Group, treeExportLine(categoryLabel(cat.id)), 1))
            return selection;
        for (const int rootIdx : roots)
            if (!emitDevice(rootIdx, 2))
                return selection;
    }

    return selection;
}

void WebServer::Worker::run()
{
    const auto isCancelled = [this] {
        return isInterruptionRequested() || cancelFlag.load(std::memory_order_relaxed);
    };

    if (kind == WorkerKind::Refresh) {
        refreshedInventory = owner_->config_.inventoryLoader
            ? owner_->config_.inventoryLoader(isCancelled)
            : collectInventory(isCancelled);
        if (isCancelled()) {
            refreshError = QStringLiteral("Cancelled");
            return;
        }
        if (!refreshedInventory.error.isEmpty()) {
            refreshError = refreshedInventory.error;
            return;
        }
        nextGenerationCounter = generationCounter;
        reconcile(refreshedInventory.devices, previousDevices, nextGenerationCounter);
        refreshedSystem = owner_->config_.systemLoader
            ? owner_->config_.systemLoader()
            : collectSystemProperties();
        if (isCancelled()) {
            refreshError = QStringLiteral("Cancelled");
            return;
        }
        refreshedSelection = buildWebSelection(refreshedInventory, showAll, nextGenerationCounter + 1);
        if (!refreshedSelection.valid()) {
            refreshError = QStringLiteral("Failed to build hardware selection");
            return;
        }
        refreshedSerializer = std::make_unique<Serializer>(refreshedSelection, refreshedSystem, redact, !redact);
        refreshedCapturedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        const WebIconPack iconPack = loadWebIconPack(iconTheme, iconThemeDir);
        refreshedVisuals = buildWebVisuals(refreshedSelection, iconPack, refreshedCapturedAt);
        const QJsonObject invObj = refreshedSerializer->inventory(refreshedVisuals);
        const QJsonObject sysObj = refreshedSerializer->system(refreshedSystem);
        if (invObj.isEmpty() || sysObj.isEmpty()) {
            refreshError = QStringLiteral("Failed to serialize hardware inventory");
            return;
        }
        refreshedRevision = invObj.value(QStringLiteral("revision")).toString();
        refreshedInventoryJson = Serializer::encode(invObj);
        refreshedSystemJson = Serializer::encode(sysObj);
        return;
    }

    const Collection::Reader reader = owner_->config_.deviceReader
        ? owner_->config_.deviceReader
        : Collection::Reader(collectDeviceProperties);

    if (kind == WorkerKind::SingleDevice) {
        deviceJson.clear();
        deviceAvailable = false;
        if (!serializer || deviceIndex < 0 || deviceIndex >= selection.devices().size())
            return;
        Collection::Request req;
        req.selection = selection;
        req.single = deviceIndex;
        req.timeoutMs = std::min(scopeTimeoutMs, 60000);
        Collection::Callbacks cb;
        cb.cancelled = isCancelled;
        cb.device = [&](int idx, const DeviceProperties &snapshot) {
            const QJsonObject obj = serializer->device(idx, snapshot);
            if (obj.isEmpty())
                return false;
            deviceJson = Serializer::encode(obj);
            deviceAvailable = (snapshot.state == ReadState::Available);
            return true;
        };
        const auto res = Collection::run(req, cb, reader);
        if (res.status != Collection::Status::Complete) {
            deviceJson.clear();
            deviceAvailable = false;
        }
        return;
    }

    if (kind == WorkerKind::FullScope) {
        scopeCompleteJson.clear();
        scopeDeviceCache.clear();
        scopeResult = {};
        if (!serializer)
            return;
        Collection::Request req;
        req.selection = selection;
        req.selection.includeSystem = false; // System JSON already collected for this revision.
        req.timeoutMs = scopeTimeoutMs;

        QByteArray devicesJson;
        devicesJson.append('{');
        bool firstDevice = true;
        int doneCount = 0;
        int failedCount = 0;

        Collection::Callbacks cb;
        cb.cancelled = isCancelled;
        cb.progress = [&](int step, int total, const Device *dev) {
            if (isCancelled())
                return false;
            const QString label = dev ? treeExportLine(dev->name.isEmpty() ? dev->path : dev->name) : QString();
            QMutexLocker lock(&owner_->scopeMutex_);
            if (owner_->scopeJob_ && owner_->scopeJob_->jobId == jobId) {
                owner_->scopeJob_->completed = step;
                owner_->scopeJob_->total = total;
                owner_->scopeJob_->current = label;
            }
            return true;
        };
        cb.device = [&](int idx, const DeviceProperties &snapshot) {
            if (isCancelled())
                return false;
            const QJsonObject obj = serializer->device(idx, snapshot);
            if (obj.isEmpty())
                return false;
            const QString id = obj.value(QStringLiteral("id")).toString();
            const QByteArray encoded = Serializer::encode(obj);
            if (encoded.size() + 32 > maxPayloadBytes - devicesJson.size())
                return false;
            if (!firstDevice)
                devicesJson.append(',');
            devicesJson.append('"');
            devicesJson.append(id.toLatin1());
            devicesJson.append("\":");
            devicesJson.append(encoded);
            firstDevice = false;
            ++doneCount;
            if (snapshot.state == ReadState::Available)
                scopeDeviceCache.insert(idx, encoded);
            else
                ++failedCount;
            QMutexLocker lock(&owner_->scopeMutex_);
            if (owner_->scopeJob_ && owner_->scopeJob_->jobId == jobId) {
                owner_->scopeJob_->completed = doneCount;
                owner_->scopeJob_->failed = failedCount;
            }
            return true;
        };

        scopeResult = Collection::run(req, cb, reader);
        if (scopeResult.status != Collection::Status::Complete) {
            devicesJson.clear();
            scopeDeviceCache.clear();
            return;
        }
        devicesJson.append('}');

        QJsonObject header{
            {"job", jobId},
            {"revision", revision},
            {"status", QStringLiteral("complete")},
            {"completed", scopeResult.completed},
            {"failed", scopeResult.failed},
            {"total", scopeResult.total},
            {"deviceTotal", static_cast<int>(selection.devices().size())},
        };
        QByteArray prefix = Serializer::encode(header);
        if (prefix.isEmpty() || !prefix.endsWith('}')) {
            scopeResult.status = Collection::Status::OutputFailed;
            return;
        }
        prefix.chop(1);
        scopeCompleteJson.reserve(prefix.size() + systemJson.size() + devicesJson.size() + 32);
        scopeCompleteJson.append(prefix);
        if (!systemJson.isEmpty()) {
            scopeCompleteJson.append(",\"system\":");
            scopeCompleteJson.append(systemJson);
        }
        scopeCompleteJson.append(",\"devices\":");
        scopeCompleteJson.append(devicesJson);
        scopeCompleteJson.append('}');
        return;
    }

    if (kind == WorkerKind::ExportDetailed) {
        exportResult = {};
        Collection::Request req;
        req.selection = selection;
        req.timeoutMs = scopeTimeoutMs;
        const auto onProgress = [&](int step, int total, const Device *dev) {
            if (isCancelled())
                return false;
            const QString label = dev ? treeExportLine(dev->name.isEmpty() ? dev->path : dev->name) : QString();
            QMutexLocker lock(&owner_->scopeMutex_);
            if (owner_->exportJob_ && owner_->exportJob_->jobId == jobId) {
                owner_->exportJob_->completed = step;
                owner_->exportJob_->total = total;
                owner_->exportJob_->current = label;
            }
            return true;
        };
        // Offline standalone HTML exports always use default includeLocalEfi = false
        // so raw UEFI variable values and Events are never written to exported files.
        exportResult = collectStandaloneHtml(req, visuals, redact, onProgress, isCancelled, reader);
    }
}

WebServer::WebServer(WebServerConfig config, QObject *parent)
    : QObject(parent), config_(std::move(config)), server_(this), worker_(this)
{
    clock_.start();
    // Authentication is mandatory under root and cannot be disabled.
    requireAuth_ = config_.requireAuth || (geteuid() == 0);
    if (requireAuth_)
        accessCode_ = config_.accessCode.isEmpty() ? randomHex(16) : config_.accessCode;
    connect(&server_, &QTcpServer::newConnection, this, &WebServer::onNewConnection);
    connect(&worker_, &QThread::finished, this, &WebServer::onWorkerFinished, Qt::QueuedConnection);
}

WebServer::~WebServer()
{
    shutdown();
}

bool WebServer::start(QString *errorOut)
{
    if (server_.isListening())
        return true;
    shutdownRequested_ = false;
    // Bind strictly to loopback (127.0.0.1). Remote binding is never supported.
    if (!server_.listen(QHostAddress::LocalHost, config_.port)) {
        if (errorOut)
            *errorOut = server_.errorString();
        return false;
    }
    return true;
}

void WebServer::shutdown()
{
    shutdownRequested_ = true;
    if (server_.isListening())
        server_.close();

    worker_.cancelFlag.store(true, std::memory_order_relaxed);
    if (worker_.isRunning())
        worker_.requestInterruption();

    {
        QMutexLocker lock(&scopeMutex_);
        if (scopeJob_ && scopeJob_->status == QLatin1String("running"))
            scopeJob_->status = QStringLiteral("cancelled");
        if (exportJob_) {
            if (exportJob_->status == QLatin1String("running"))
                exportJob_->status = QStringLiteral("cancelled");
            exportJob_->payload.clear();
        }
    }

    refreshWaiters_.clear();
    deviceQueue_.clear();
    activeDeviceReply_ = {};
    scopePending_ = false;
    exportPending_ = false;
    pendingExportSelection_ = {};
    pendingExportVisuals_ = {};
    refreshPending_ = false;

    const auto sockets = activeSockets_.values();
    activeSockets_.clear();
    for (QTcpSocket *socket : sockets) {
        if (socket) {
            socket->disconnect(this);
            socket->abort();
            socket->deleteLater();
        }
    }

    if (worker_.isRunning())
        worker_.wait();
}

quint16 WebServer::port() const
{
    return server_.isListening() ? server_.serverPort() : 0;
}

QString WebServer::url() const
{
    return server_.isListening()
        ? QStringLiteral("http://127.0.0.1:%1/").arg(server_.serverPort())
        : QString();
}

void WebServer::onNewConnection()
{
    while (QTcpSocket *socket = server_.nextPendingConnection()) {
        if (shutdownRequested_ || activeSockets_.size() >= config_.maxConnections) {
            socket->write(formatHttpResponse(plainResponse(503, "Service Unavailable", "Too many connections\n")));
            socket->disconnectFromHost();
            socket->deleteLater();
            continue;
        }
        activeSockets_.insert(socket);

        auto buffer = std::make_shared<QByteArray>();
        auto handled = std::make_shared<bool>(false);
        auto *timer = new QTimer(socket);
        timer->setSingleShot(true);
        timer->setInterval(config_.requestTimeoutMs);
        connect(timer, &QTimer::timeout, socket, [this, socket, handled] {
            if (*handled)
                return;
            *handled = true;
            sendResponse(socket, plainResponse(408, "Request Timeout", "Request timed out\n"));
        });
        timer->start();

        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            activeSockets_.remove(socket);
            socket->deleteLater();
        });
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer, handled, timer] {
            if (*handled)
                return;
            const qsizetype limit = maxHttpHeaderSectionBytes + maxHttpBodyBytes + 64;
            const QByteArray chunk = socket->read(limit - buffer->size() + 1);
            buffer->append(chunk);
            if (buffer->size() > limit) {
                *handled = true;
                timer->stop();
                sendResponse(socket, plainResponse(413, "Payload Too Large", "Request exceeds size limits\n"));
                return;
            }
            const HttpParseResult parsed = parseHttpRequest(*buffer);
            if (parsed.status == HttpParseStatus::Incomplete)
                return;
            *handled = true;
            timer->stop();
            switch (parsed.status) {
            case HttpParseStatus::Complete:
                handleRequest(socket, parsed.request);
                return;
            case HttpParseStatus::TooLarge:
                sendResponse(socket, plainResponse(413, "Payload Too Large", "Request exceeds size limits\n"));
                return;
            case HttpParseStatus::MethodNotAllowed: {
                HttpResponse resp = plainResponse(405, "Method Not Allowed", "Only GET, HEAD and POST are supported\n");
                resp.extraHeaders.append({QByteArrayLiteral("Allow"), QByteArrayLiteral("GET, HEAD, POST")});
                sendResponse(socket, resp);
                return;
            }
            case HttpParseStatus::UnsupportedTransferEncoding:
                sendResponse(socket, plainResponse(501, "Not Implemented", "Transfer-Encoding is not supported\n"));
                return;
            case HttpParseStatus::BadRequest:
            case HttpParseStatus::Incomplete:
                sendResponse(socket, plainResponse(400, "Bad Request", "Malformed HTTP request\n"));
                return;
            }
        });
    }
}

void WebServer::sendResponse(QTcpSocket *socket, const HttpResponse &response, bool headOnly)
{
    if (!socket || socket->state() != QAbstractSocket::ConnectedState)
        return;
    socket->write(formatHttpResponse(response, headOnly));
    socket->disconnectFromHost();
}

bool WebServer::isAuthenticated(const HttpRequest &req) const
{
    if (sessionCookie_.isEmpty())
        return false;
    const QByteArray provided = extractCookie(req.headers.value("cookie"), kSessionCookieName);
    return constantTimeEqual(provided, sessionCookie_);
}

bool WebServer::hasValidCsrf(const HttpRequest &req) const
{
    if (csrfToken_.isEmpty())
        return false;
    if (req.headers.value("x-qldm-request") != "1")
        return false;
    return constantTimeEqual(req.headers.value("x-qldm-csrf"), csrfToken_);
}

QByteArray WebServer::renderUnlockHtml(bool failed, bool rateLimited) const
{
    QByteArray notice;
    if (rateLimited)
        notice = QByteArrayLiteral("<p class=\"notice\">Too many failed attempts. Wait a few seconds and try again.</p>");
    else if (failed)
        notice = QByteArrayLiteral("<p class=\"notice\">Invalid access code. Check the terminal where the server was launched.</p>");
    return QByteArrayLiteral(
        "<!doctype html>\n"
        "<html lang=\"en\">\n"
        "<meta charset=\"utf-8\">\n"
        "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
        "<meta name=\"color-scheme\" content=\"light dark\">\n"
        "<meta name=\"referrer\" content=\"no-referrer\">\n"
        "<title>Unlock · QLinuxDeviceManager</title>\n"
        "<link rel=\"stylesheet\" href=\"/assets/style.css\">\n"
        "<header><strong>QLinuxDeviceManager</strong></header>\n"
        "<main><section class=\"auth-card\">"
        "<h1>Local Hardware Browser</h1>"
        "<p>Enter the per-launch access code printed in the terminal. Credentials stay out of URLs and logs.</p>")
        + notice
        + QByteArrayLiteral(
        "<form method=\"post\" action=\"/api/auth\">"
        "<label for=\"code\">Access code</label>"
        "<input id=\"code\" name=\"code\" type=\"password\" autocomplete=\"off\" required autofocus>"
        "<button type=\"submit\">Unlock</button>"
        "</form></section></main>\n</html>\n");
}

QByteArray WebServer::renderLiveIndexHtml() const
{
    QByteArray html = readWebResource(QStringLiteral(":/web/index.html"));
    if (html.isEmpty())
        return {};
    const QByteArray styleTag = QByteArrayLiteral("<style>/* STYLE */</style>");
    const qsizetype stylePos = html.indexOf(styleTag);
    const QByteArray snapTag = QByteArrayLiteral("<script id=\"snapshot\" type=\"application/json\">DATA</script>");
    const qsizetype snapPos = stylePos >= 0 ? html.indexOf(snapTag, stylePos + styleTag.size()) : -1;
    const QByteArray endHtml = QByteArrayLiteral("</html>");
    const qsizetype endPos = snapPos >= 0 ? html.indexOf(endHtml, snapPos + snapTag.size()) : -1;
    if (stylePos < 0 || snapPos < 0 || endPos < 0)
        return {};

    QByteArray out;
    out.reserve(html.size() + 256);
    out.append(html.constData(), stylePos);
    out.append("<meta name=\"referrer\" content=\"no-referrer\">\n");
    out.append("<meta name=\"qldm-csrf\" content=\"");
    out.append(csrfToken_);
    out.append("\">\n<link rel=\"stylesheet\" href=\"/assets/style.css\">");
    const qsizetype afterStyle = stylePos + styleTag.size();
    out.append(html.constData() + afterStyle, snapPos - afterStyle);
    out.append("<script src=\"/assets/provider.js\" defer></script>\n"
               "<script src=\"/assets/browser.js\" defer></script>\n"
               "<script src=\"/assets/live.js\" defer></script>\n");
    out.append(html.constData() + endPos, html.size() - endPos);
    return out;
}

void WebServer::handleRequest(QTcpSocket *socket, const HttpRequest &req)
{
    const bool headOnly = (req.method == "HEAD");
    const QByteArray host = req.headers.value("host");
    if (!validateLoopbackHost(host, port())) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid Host header\n"), headOnly);
        return;
    }

    const bool isPost = (req.method == "POST");
    const bool isRootNav = !isPost && req.path == QLatin1String("/");
    const QByteArray fetchSite = req.headers.value("sec-fetch-site");
    if (!validateFetchSite(fetchSite, isRootNav)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Cross-site request rejected\n"), headOnly);
        return;
    }
    if (!validateOrigin(req.headers.value("origin"), host, isPost, fetchSite, isRootNav)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Cross-origin request rejected\n"), headOnly);
        return;
    }

    if (req.path == QLatin1String("/")) {
        if (isPost) {
            sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
            return;
        }
        if (requireAuth_ && !isAuthenticated(req)) {
            const bool failed = req.query.value(QStringLiteral("auth")) == QLatin1String("failed");
            const bool limited = req.query.value(QStringLiteral("auth")) == QLatin1String("limited");
            sendResponse(socket, {200, "OK", "text/html; charset=utf-8", renderUnlockHtml(failed, limited), {}}, headOnly);
            return;
        }
        HttpResponse resp{200, "OK", "text/html; charset=utf-8", {}, {}};
        if (!requireAuth_ && !isAuthenticated(req)) {
            if (sessionCookie_.isEmpty()) {
                sessionCookie_ = randomHex(32);
                csrfToken_ = randomHex(32);
            }
            resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"),
                kSessionCookieName.toByteArray() + "=" + sessionCookie_
                + "; HttpOnly; SameSite=Strict; Path=/"});
        }
        resp.body = renderLiveIndexHtml();
        if (resp.body.isEmpty()) {
            sendResponse(socket, plainResponse(500, "Internal Server Error", "Embedded browser assets unavailable\n"), headOnly);
            return;
        }
        sendResponse(socket, resp, headOnly);
        return;
    }

    if (!isPost && req.path == QLatin1String("/assets/style.css")) {
        sendResponse(socket, {200, "OK", "text/css; charset=utf-8", readWebResource(QStringLiteral(":/web/style.css")), {}}, headOnly);
        return;
    }
    if (!isPost && (req.path == QLatin1String("/assets/provider.js")
                    || req.path == QLatin1String("/assets/browser.js")
                    || req.path == QLatin1String("/assets/live.js"))) {
        if (!isAuthenticated(req)) {
            sendResponse(socket, plainResponse(401, "Unauthorized", "Authentication required\n"), headOnly);
            return;
        }
        const QString name = req.path.mid(8); // after "/assets/"
        sendResponse(socket, {200, "OK", "application/javascript; charset=utf-8",
                              readWebResource(QStringLiteral(":/web/") + name), {}}, headOnly);
        return;
    }

    if (req.path == QLatin1String("/api/auth")) {
        if (!requireAuth_) {
            sendResponse(socket, plainResponse(404, "Not Found", "Not found\n"), headOnly);
            return;
        }
        handleAuth(socket, req);
        return;
    }

    if (!isAuthenticated(req)) {
        sendResponse(socket, jsonResponse(401, "Unauthorized", QByteArrayLiteral("{\"error\":\"unauthorized\"}")), headOnly);
        return;
    }

    if (req.path == QLatin1String("/api/logout")) {
        handleLogout(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/inventory")) {
        handleInventory(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/system")) {
        handleSystem(socket, req);
        return;
    }
    if (req.path.startsWith(QLatin1String("/api/device/"))) {
        handleDevice(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/refresh")) {
        handleRefresh(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/options")) {
        handleOptions(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/scope")) {
        handleScopeStart(socket, req);
        return;
    }
    if (req.path.startsWith(QLatin1String("/api/scope/"))) {
        if (req.path.endsWith(QLatin1String("/cancel")))
            handleScopeCancel(socket, req);
        else
            handleScopePoll(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/export")) {
        handleExportStart(socket, req);
        return;
    }
    if (req.path.startsWith(QLatin1String("/api/export/"))) {
        if (req.path.endsWith(QLatin1String("/cancel")))
            handleExportCancel(socket, req);
        else if (req.path.endsWith(QLatin1String("/file")))
            handleExportFile(socket, req);
        else
            handleExportPoll(socket, req);
        return;
    }

    sendResponse(socket, plainResponse(404, "Not Found", "Not found\n"), headOnly);
}

void WebServer::handleAuth(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    const bool wantsJson = req.headers.value("content-type").toLower().startsWith("application/json");
    const qint64 now = clock_.elapsed();
    if (now < authBlockedUntilMs_) {
        if (wantsJson) {
            HttpResponse resp = jsonResponse(429, "Too Many Requests", QByteArrayLiteral("{\"error\":\"rate_limited\"}"));
            resp.extraHeaders.append({QByteArrayLiteral("Retry-After"), QByteArrayLiteral("5")});
            sendResponse(socket, resp);
        } else {
            HttpResponse resp = plainResponse(303, "See Other", {});
            resp.extraHeaders.append({QByteArrayLiteral("Location"), QByteArrayLiteral("/?auth=limited")});
            sendResponse(socket, resp);
        }
        return;
    }

    QByteArray providedCode;
    if (wantsJson) {
        const QJsonObject obj = QJsonDocument::fromJson(req.body).object();
        providedCode = obj.value(QStringLiteral("code")).toString().trimmed().toUtf8();
    } else {
        const QUrlQuery form(QString::fromUtf8(req.body));
        providedCode = form.queryItemValue(QStringLiteral("code"), QUrl::FullyDecoded).trimmed().toUtf8();
    }

    if (!constantTimeEqual(providedCode, accessCode_)) {
        ++authFailures_;
        if (authFailures_ >= config_.authFailureLimit) {
            authBlockedUntilMs_ = now + config_.authCooldownMs;
            authFailures_ = 0;
        }
        if (wantsJson) {
            sendResponse(socket, jsonResponse(401, "Unauthorized", QByteArrayLiteral("{\"error\":\"invalid_code\"}")));
        } else {
            HttpResponse resp = plainResponse(303, "See Other", {});
            resp.extraHeaders.append({QByteArrayLiteral("Location"), QByteArrayLiteral("/?auth=failed")});
            sendResponse(socket, resp);
        }
        return;
    }

    authFailures_ = 0;
    authBlockedUntilMs_ = 0;
    sessionCookie_ = randomHex(32);
    csrfToken_ = randomHex(32);
    const QByteArray cookie = kSessionCookieName.toByteArray() + "=" + sessionCookie_
        + "; HttpOnly; SameSite=Strict; Path=/";
    if (wantsJson) {
        HttpResponse resp = jsonResponse(200, "OK",
            Serializer::encode(QJsonObject{{"authenticated", true}, {"csrf", QString::fromLatin1(csrfToken_)}}));
        resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"), cookie});
        sendResponse(socket, resp);
    } else {
        HttpResponse resp = plainResponse(303, "See Other", {});
        resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"), cookie});
        resp.extraHeaders.append({QByteArrayLiteral("Location"), QByteArrayLiteral("/")});
        sendResponse(socket, resp);
    }
}

void WebServer::handleLogout(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    sessionCookie_.clear();
    csrfToken_.clear();
    HttpResponse resp = jsonResponse(200, "OK", QByteArrayLiteral("{\"authenticated\":false}"));
    resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"),
                              kSessionCookieName.toByteArray() + "=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0"});
    sendResponse(socket, resp);
}

void WebServer::handleInventory(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    if (hasSnapshot_ && !refreshPending_ && worker_.kind != WorkerKind::Refresh) {
        sendResponse(socket, jsonResponse(200, "OK", inventoryJson_), headOnly);
        return;
    }
    if (refreshWaiters_.size() >= config_.maxConnections) {
        sendResponse(socket, plainResponse(503, "Service Unavailable", "Server busy\n"), headOnly);
        return;
    }
    refreshWaiters_.append({socket, headOnly, {}, -1});
    if (worker_.kind != WorkerKind::Refresh) {
        refreshPending_ = true;
        pumpWorker();
    }
}

void WebServer::handleSystem(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    const QString rev = req.query.value(QStringLiteral("revision"));
    if (!hasSnapshot_ || rev != currentRevision_) {
        sendResponse(socket, jsonResponse(200, "OK", staleJson(QStringLiteral("pc"))), headOnly);
        return;
    }
    sendResponse(socket, jsonResponse(200, "OK", systemJson_), headOnly);
}

void WebServer::handleDevice(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    const QString id = req.path.mid(12); // after "/api/device/"
    int index = -1;
    if (!parseDeviceId(id, index)) {
        sendResponse(socket, plainResponse(400, "Bad Request", "Invalid device identifier\n"), headOnly);
        return;
    }
    const QString rev = req.query.value(QStringLiteral("revision"));
    if (!hasSnapshot_ || rev != currentRevision_) {
        sendResponse(socket, jsonResponse(200, "OK", staleJson(id)), headOnly);
        return;
    }
    if (index < 0 || index >= currentSelection_.devices().size()) {
        sendResponse(socket, jsonResponse(200, "OK", errorJson(id, QStringLiteral("Unknown device identifier"))), headOnly);
        return;
    }

    evictExpiredCache();
    const auto cached = deviceCache_.constFind(index);
    if (cached != deviceCache_.cend()) {
        sendResponse(socket, jsonResponse(200, "OK", cached->json), headOnly);
        return;
    }

    {
        QMutexLocker lock(&scopeMutex_);
        if (scopePending_ || (scopeJob_ && scopeJob_->status == QLatin1String("running"))
            || exportPending_ || (exportJob_ && exportJob_->status == QLatin1String("running"))) {
            sendResponse(socket, jsonResponse(503, "Service Unavailable",
                errorJson(id, QStringLiteral("Bulk collection or export is in progress"))), headOnly);
            return;
        }
    }
    if (deviceQueue_.size() >= config_.maxPendingDeviceRequests) {
        sendResponse(socket, jsonResponse(503, "Service Unavailable",
            errorJson(id, QStringLiteral("Too many pending device requests"))), headOnly);
        return;
    }

    deviceQueue_.enqueue({socket, headOnly, rev, index});
    pumpWorker();
}

void WebServer::handleRefresh(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    if (refreshWaiters_.size() >= config_.maxConnections) {
        sendResponse(socket, plainResponse(503, "Service Unavailable", "Server busy\n"));
        return;
    }

    // Cancel any active scope/export job or queued device reads for the superseded revision.
    scopePending_ = false;
    exportPending_ = false;
    pendingExportSelection_ = {};
    pendingExportVisuals_ = {};
    {
        QMutexLocker lock(&scopeMutex_);
        if (scopeJob_ && scopeJob_->status == QLatin1String("running"))
            scopeJob_->status = QStringLiteral("stale");
        if (exportJob_) {
            if (exportJob_->status == QLatin1String("running"))
                exportJob_->status = QStringLiteral("stale");
            exportJob_->payload.clear();
        }
    }
    while (!deviceQueue_.isEmpty()) {
        const auto queued = deviceQueue_.dequeue();
        if (queued.socket)
            sendResponse(queued.socket, jsonResponse(200, "OK", staleJson(QStringLiteral("d%1").arg(queued.deviceIndex + 1))), queued.headOnly);
    }

    refreshWaiters_.append({socket, false, {}, -1});
    if (worker_.isRunning() && worker_.kind != WorkerKind::Refresh) {
        worker_.cancelFlag.store(true, std::memory_order_relaxed);
        worker_.requestInterruption();
    }
    refreshPending_ = true;
    pumpWorker();
}

void WebServer::handleOptions(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    const QJsonObject body = QJsonDocument::fromJson(req.body).object();
    if (body.contains(QStringLiteral("redact")) && body.value(QStringLiteral("redact")).isBool())
        config_.redact = body.value(QStringLiteral("redact")).toBool();
    if (body.contains(QStringLiteral("showAll")) && body.value(QStringLiteral("showAll")).isBool())
        config_.showAll = body.value(QStringLiteral("showAll")).toBool();

    // Reuse handleRefresh's invalidation & re-collection flow so cache,
    // revision, and active jobs are updated consistently.
    if (refreshWaiters_.size() >= config_.maxConnections) {
        sendResponse(socket, plainResponse(503, "Service Unavailable", "Server busy\n"));
        return;
    }
    scopePending_ = false;
    exportPending_ = false;
    pendingExportSelection_ = {};
    pendingExportVisuals_ = {};
    {
        QMutexLocker lock(&scopeMutex_);
        if (scopeJob_ && scopeJob_->status == QLatin1String("running"))
            scopeJob_->status = QStringLiteral("stale");
        if (exportJob_) {
            if (exportJob_->status == QLatin1String("running"))
                exportJob_->status = QStringLiteral("stale");
            exportJob_->payload.clear();
        }
    }
    while (!deviceQueue_.isEmpty()) {
        const auto queued = deviceQueue_.dequeue();
        if (queued.socket)
            sendResponse(queued.socket, jsonResponse(200, "OK",
                staleJson(QStringLiteral("d%1").arg(queued.deviceIndex + 1))), queued.headOnly);
    }
    refreshWaiters_.append({socket, false, {}, -1});
    if (worker_.isRunning() && worker_.kind != WorkerKind::Refresh) {
        worker_.cancelFlag.store(true, std::memory_order_relaxed);
        worker_.requestInterruption();
    }
    refreshPending_ = true;
    pumpWorker();
}

void WebServer::handleScopeStart(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    const QJsonObject body = QJsonDocument::fromJson(req.body).object();
    const QString rev = body.value(QStringLiteral("revision")).toString();
    if (!hasSnapshot_ || rev != currentRevision_) {
        sendResponse(socket, jsonResponse(200, "OK",
            Serializer::encode(QJsonObject{{"status", QStringLiteral("stale")},
                                           {"error", QStringLiteral("stale")},
                                           {"revision", currentRevision_}})));
        return;
    }

    {
        QMutexLocker lock(&scopeMutex_);
        if (exportPending_ || (exportJob_ && exportJob_->status == QLatin1String("running"))) {
            sendResponse(socket, jsonResponse(409, "Conflict",
                Serializer::encode(QJsonObject{{"status", QStringLiteral("failed")},
                                               {"error", QStringLiteral("busy")},
                                               {"message", QStringLiteral("An export is already in progress.")}})));
            return;
        }
        if (scopeJob_ && scopeJob_->revision == currentRevision_
            && (scopeJob_->status == QLatin1String("running") || scopeJob_->status == QLatin1String("complete"))) {
            const QJsonObject reply{
                {"job", scopeJob_->jobId},
                {"revision", scopeJob_->revision},
                {"status", scopeJob_->status},
                {"completed", scopeJob_->completed},
                {"failed", scopeJob_->failed},
                {"total", scopeJob_->total},
                {"deviceTotal", scopeJob_->deviceTotal},
                {"current", scopeJob_->current},
            };
            sendResponse(socket, jsonResponse(202, "Accepted", Serializer::encode(reply)));
            return;
        }

        ScopeJobState job;
        job.jobId = QString::fromLatin1(randomHex(12));
        job.revision = currentRevision_;
        job.status = QStringLiteral("running");
        job.total = static_cast<int>(currentSelection_.devices().size());
        job.deviceTotal = job.total;
        scopeJob_ = std::move(job);
    }

    scopePending_ = true;
    pumpWorker();

    QJsonObject reply;
    {
        QMutexLocker lock(&scopeMutex_);
        reply = {
            {"job", scopeJob_->jobId},
            {"revision", scopeJob_->revision},
            {"status", scopeJob_->status},
            {"completed", scopeJob_->completed},
            {"failed", scopeJob_->failed},
            {"total", scopeJob_->total},
            {"deviceTotal", scopeJob_->deviceTotal},
        };
    }
    sendResponse(socket, jsonResponse(202, "Accepted", Serializer::encode(reply)));
}

void WebServer::handleScopePoll(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    const QString jobId = req.path.mid(11); // after "/api/scope/"
    QMutexLocker lock(&scopeMutex_);
    if (!scopeJob_ || scopeJob_->jobId != jobId) {
        sendResponse(socket, plainResponse(404, "Not Found", "Unknown scope job\n"), headOnly);
        return;
    }
    if (scopeJob_->status == QLatin1String("complete") && !scopeJob_->completedPayload.isEmpty()) {
        const QByteArray payload = scopeJob_->completedPayload;
        lock.unlock();
        sendResponse(socket, jsonResponse(200, "OK", payload), headOnly);
        return;
    }
    const QJsonObject reply{
        {"job", scopeJob_->jobId},
        {"revision", scopeJob_->revision},
        {"status", scopeJob_->status},
        {"completed", scopeJob_->completed},
        {"failed", scopeJob_->failed},
        {"total", scopeJob_->total},
        {"deviceTotal", scopeJob_->deviceTotal},
        {"current", scopeJob_->current},
        {"message", scopeJob_->message},
    };
    lock.unlock();
    sendResponse(socket, jsonResponse(200, "OK", Serializer::encode(reply)), headOnly);
}

void WebServer::handleScopeCancel(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    // Path: "/api/scope/<jobId>/cancel"
    const QString jobId = req.path.mid(11, req.path.size() - 11 - 7);
    bool matched = false;
    {
        QMutexLocker lock(&scopeMutex_);
        if (scopeJob_ && scopeJob_->jobId == jobId) {
            matched = true;
            if (scopeJob_->status == QLatin1String("running"))
                scopeJob_->status = QStringLiteral("cancelled");
        }
    }
    if (!matched) {
        sendResponse(socket, plainResponse(404, "Not Found", "Unknown scope job\n"));
        return;
    }
    scopePending_ = false;
    if (worker_.isRunning() && worker_.kind == WorkerKind::FullScope && worker_.jobId == jobId) {
        worker_.cancelFlag.store(true, std::memory_order_relaxed);
        worker_.requestInterruption();
    }
    sendResponse(socket, jsonResponse(200, "OK",
        Serializer::encode(QJsonObject{{"job", jobId}, {"status", QStringLiteral("cancelled")}})));
}

void WebServer::handleExportStart(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    const QJsonObject body = QJsonDocument::fromJson(req.body).object();
    const QString rev = body.value(QStringLiteral("revision")).toString();
    if (!hasSnapshot_ || rev != currentRevision_) {
        sendResponse(socket, jsonResponse(200, "OK",
            Serializer::encode(QJsonObject{{"status", QStringLiteral("stale")},
                                           {"error", QStringLiteral("stale")},
                                           {"revision", currentRevision_}})));
        return;
    }

    const QString format = body.value(QStringLiteral("format")).toString(QStringLiteral("text"));
    const bool isText = (format == QLatin1String("text"));
    const bool isCompactHtml = (format == QLatin1String("compact-html"));
    const bool isDetailedHtml = (format == QLatin1String("detailed-html"));
    if (!isText && !isCompactHtml && !isDetailedHtml) {
        sendResponse(socket, plainResponse(400, "Bad Request", "Invalid export format\n"));
        return;
    }

    const bool includeSystem = body.value(QStringLiteral("includeSystem")).toBool(true);
    const bool includeTree = body.value(QStringLiteral("includeTree")).toBool(true);
    const bool redact = body.value(QStringLiteral("redact")).toBool(true);
    const bool includeIcons = body.value(QStringLiteral("includeIcons")).toBool(true);
    const QString query = treeExportLine(body.value(QStringLiteral("query")).toString().trimmed()).left(256);

    if (!includeSystem && !includeTree) {
        sendResponse(socket, plainResponse(400, "Bad Request", "Select at least System Information or Device Tree\n"));
        return;
    }

    Collection::Selection exportSel;
    TreeExportSnapshot exportVis;
    if (includeTree) {
        const bool wantIcons = !isText && includeIcons;
        if (!filterSelectionAndVisuals(currentSelection_, currentVisuals_, query, wantIcons, exportSel, exportVis)) {
            sendResponse(socket, jsonResponse(500, "Internal Server Error",
                Serializer::encode(QJsonObject{{"status", QStringLiteral("failed")},
                                               {"message", QStringLiteral("Could not build export tree selection.")}})));
            return;
        }
        if (isDetailedHtml && !includeSystem && exportSel.devices().isEmpty()) {
            sendResponse(socket, jsonResponse(200, "OK",
                Serializer::encode(QJsonObject{
                    {"status", QStringLiteral("failed")},
                    {"error", QStringLiteral("empty")},
                    {"message", QStringLiteral("The selected device tree contains no devices to export.")}})));
            return;
        }
    }
    exportSel.includeSystem = includeSystem;

    QString filename;
    QByteArray contentType;
    if (isDetailedHtml) {
        filename = (includeSystem && includeTree)
            ? QStringLiteral("hardware-report.html")
            : includeSystem
                ? QStringLiteral("system-information-detailed.html")
                : QStringLiteral("device-report.html");
        contentType = QByteArrayLiteral("text/html; charset=utf-8");
    } else {
        const QString baseName = (includeSystem && includeTree)
            ? QStringLiteral("system-report")
            : includeSystem
                ? QStringLiteral("system-information")
                : QStringLiteral("device-tree");
        filename = baseName + (isCompactHtml ? QStringLiteral(".html") : QStringLiteral(".txt"));
        contentType = isCompactHtml
            ? QByteArrayLiteral("text/html; charset=utf-8")
            : QByteArrayLiteral("text/plain; charset=utf-8");
    }

    if (!isDetailedHtml) {
        ReportExportData data;
        data.capturedAt = (includeTree && !exportVis.capturedAt.isEmpty())
            ? exportVis.capturedAt : currentCapturedAt_;
        data.appVersion = QCoreApplication::applicationVersion();
        if (includeSystem) data.system = currentSystem_;
        if (includeTree) data.tree = exportVis;

        ReportExportOptions opts;
        opts.includeSystem = includeSystem;
        opts.includeTree = includeTree;
        opts.redactPrivate = redact;
        opts.html = isCompactHtml;

        QByteArray payload = opts.html ? buildReportHtml(data, opts) : buildReportText(data, opts);
        if (payload.isEmpty()) {
            sendResponse(socket, jsonResponse(500, "Internal Server Error",
                Serializer::encode(QJsonObject{{"status", QStringLiteral("failed")},
                                               {"message", QStringLiteral("Could not generate export report.")}})));
            return;
        }

        QString jobId;
        {
            QMutexLocker lock(&scopeMutex_);
            if (exportPending_ || (exportJob_ && exportJob_->status == QLatin1String("running"))) {
                sendResponse(socket, jsonResponse(409, "Conflict",
                    Serializer::encode(QJsonObject{{"status", QStringLiteral("failed")},
                                                   {"error", QStringLiteral("busy")},
                                                   {"message", QStringLiteral("Another export is already in progress.")}})));
                return;
            }
            ExportJobState job;
            job.jobId = QString::fromLatin1(randomHex(12));
            job.revision = currentRevision_;
            job.status = QStringLiteral("complete");
            job.filename = filename;
            job.contentType = contentType;
            job.payload = std::move(payload);
            jobId = job.jobId;
            exportJob_ = std::move(job);
        }

        const QJsonObject reply{
            {"job", jobId},
            {"revision", currentRevision_},
            {"status", QStringLiteral("complete")},
            {"filename", filename},
            {"completed", 0},
            {"failed", 0},
            {"total", 0},
            {"deviceTotal", 0},
        };
        sendResponse(socket, jsonResponse(200, "OK", Serializer::encode(reply)));
        return;
    }

    const int deviceTotal = static_cast<int>(exportSel.devices().size());
    const int totalSteps = deviceTotal + int(includeSystem);
    QString jobId;
    {
        QMutexLocker lock(&scopeMutex_);
        if (scopePending_ || (scopeJob_ && scopeJob_->status == QLatin1String("running"))
            || exportPending_ || (exportJob_ && exportJob_->status == QLatin1String("running"))) {
            sendResponse(socket, jsonResponse(409, "Conflict",
                Serializer::encode(QJsonObject{{"status", QStringLiteral("failed")},
                                               {"error", QStringLiteral("busy")},
                                               {"message", QStringLiteral("Another bulk collection or export is already in progress.")}})));
            return;
        }
        ExportJobState job;
        job.jobId = QString::fromLatin1(randomHex(12));
        job.revision = currentRevision_;
        job.status = QStringLiteral("running");
        job.filename = filename;
        job.contentType = contentType;
        job.total = totalSteps;
        job.deviceTotal = deviceTotal;
        jobId = job.jobId;
        exportJob_ = std::move(job);
    }

    pendingExportSelection_ = std::move(exportSel);
    pendingExportVisuals_ = std::move(exportVis);
    pendingExportRedact_ = redact;
    exportPending_ = true;
    pumpWorker();

    const QJsonObject reply{
        {"job", jobId},
        {"revision", currentRevision_},
        {"status", QStringLiteral("running")},
        {"filename", filename},
        {"completed", 0},
        {"failed", 0},
        {"total", totalSteps},
        {"deviceTotal", deviceTotal},
    };
    sendResponse(socket, jsonResponse(202, "Accepted", Serializer::encode(reply)));
}

void WebServer::handleExportPoll(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    const QString jobId = req.path.mid(12); // after "/api/export/"
    QMutexLocker lock(&scopeMutex_);
    if (!exportJob_ || exportJob_->jobId != jobId) {
        sendResponse(socket, plainResponse(404, "Not Found", "Unknown export job\n"), headOnly);
        return;
    }
    const QJsonObject reply{
        {"job", exportJob_->jobId},
        {"revision", exportJob_->revision},
        {"status", exportJob_->status},
        {"filename", exportJob_->filename},
        {"completed", exportJob_->completed},
        {"failed", exportJob_->failed},
        {"total", exportJob_->total},
        {"deviceTotal", exportJob_->deviceTotal},
        {"current", exportJob_->current},
        {"message", exportJob_->message},
    };
    lock.unlock();
    sendResponse(socket, jsonResponse(200, "OK", Serializer::encode(reply)), headOnly);
}

void WebServer::handleExportFile(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    // Path: "/api/export/<jobId>/file"
    if (req.path.size() <= 17) {
        sendResponse(socket, plainResponse(404, "Not Found", "Export file unavailable\n"), headOnly);
        return;
    }
    const QString jobId = req.path.mid(12, req.path.size() - 12 - 5);
    QByteArray payload;
    QByteArray contentType;
    QString filename;
    {
        QMutexLocker lock(&scopeMutex_);
        if (!exportJob_ || exportJob_->jobId != jobId
            || exportJob_->status != QLatin1String("complete")
            || exportJob_->payload.isEmpty()) {
            sendResponse(socket, plainResponse(404, "Not Found", "Export file unavailable\n"), headOnly);
            return;
        }
        contentType = exportJob_->contentType;
        filename = exportJob_->filename;
        if (headOnly) {
            payload = exportJob_->payload;
        } else {
            payload = std::exchange(exportJob_->payload, {});
            exportJob_.reset();
        }
    }
    HttpResponse resp{200, "OK", contentType, std::move(payload), {}};
    resp.extraHeaders.append({QByteArrayLiteral("Content-Disposition"),
                              QByteArrayLiteral("attachment; filename=\"") + filename.toLatin1() + "\""});
    sendResponse(socket, resp, headOnly);
}

void WebServer::handleExportCancel(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    // Path: "/api/export/<jobId>/cancel"
    if (req.path.size() <= 19) {
        sendResponse(socket, plainResponse(404, "Not Found", "Unknown export job\n"));
        return;
    }
    const QString jobId = req.path.mid(12, req.path.size() - 12 - 7);
    bool matched = false;
    {
        QMutexLocker lock(&scopeMutex_);
        if (exportJob_ && exportJob_->jobId == jobId) {
            matched = true;
            if (exportJob_->status == QLatin1String("running"))
                exportJob_->status = QStringLiteral("cancelled");
            exportJob_->payload.clear();
        }
    }
    if (!matched) {
        sendResponse(socket, plainResponse(404, "Not Found", "Unknown export job\n"));
        return;
    }
    exportPending_ = false;
    pendingExportSelection_ = {};
    pendingExportVisuals_ = {};
    if (worker_.isRunning() && worker_.kind == WorkerKind::ExportDetailed && worker_.jobId == jobId) {
        worker_.cancelFlag.store(true, std::memory_order_relaxed);
        worker_.requestInterruption();
    }
    sendResponse(socket, jsonResponse(200, "OK",
        Serializer::encode(QJsonObject{{"job", jobId}, {"status", QStringLiteral("cancelled")}})));
}

void WebServer::pumpWorker()
{
    if (shutdownRequested_ || worker_.isRunning())
        return;
    if (refreshPending_) {
        startRefreshJob();
        return;
    }
    if (scopePending_) {
        startScopeJob();
        return;
    }
    if (exportPending_) {
        startExportJob();
        return;
    }
    if (!deviceQueue_.isEmpty()) {
        startNextDeviceJob();
    }
}

void WebServer::startRefreshJob()
{
    refreshPending_ = false;
    worker_.kind = WorkerKind::Refresh;
    worker_.runId = ++nextRunId_;
    worker_.redact = config_.redact;
    worker_.showAll = config_.showAll;
    worker_.iconTheme = config_.iconTheme;
    worker_.iconThemeDir = config_.iconThemeDir;
    worker_.previousDevices = currentDevices_;
    worker_.generationCounter = generationCounter_;
    worker_.refreshError.clear();
    worker_.cancelFlag.store(false, std::memory_order_relaxed);
    worker_.start();
}

void WebServer::startNextDeviceJob()
{
    while (!deviceQueue_.isEmpty()) {
        PendingSocketReply next = deviceQueue_.dequeue();
        if (!next.socket)
            continue;
        const QString id = QStringLiteral("d%1").arg(next.deviceIndex + 1);
        if (!hasSnapshot_ || next.revision != currentRevision_) {
            sendResponse(next.socket, jsonResponse(200, "OK", staleJson(id)), next.headOnly);
            continue;
        }
        evictExpiredCache();
        const auto cached = deviceCache_.constFind(next.deviceIndex);
        if (cached != deviceCache_.cend()) {
            sendResponse(next.socket, jsonResponse(200, "OK", cached->json), next.headOnly);
            continue;
        }
        activeDeviceReply_ = next;
        worker_.kind = WorkerKind::SingleDevice;
        worker_.runId = ++nextRunId_;
        worker_.selection = currentSelection_;
        worker_.serializer.emplace(*currentSerializer_);
        worker_.revision = currentRevision_;
        worker_.deviceIndex = next.deviceIndex;
        worker_.scopeTimeoutMs = config_.scopeTimeoutMs;
        worker_.cancelFlag.store(false, std::memory_order_relaxed);
        worker_.start();
        return;
    }
}

void WebServer::startScopeJob()
{
    scopePending_ = false;
    QString jobId;
    {
        QMutexLocker lock(&scopeMutex_);
        if (!scopeJob_ || scopeJob_->status != QLatin1String("running")
            || scopeJob_->revision != currentRevision_)
            return;
        jobId = scopeJob_->jobId;
    }
    if (!hasSnapshot_ || !currentSerializer_)
        return;

    worker_.kind = WorkerKind::FullScope;
    worker_.runId = ++nextRunId_;
    worker_.selection = currentSelection_;
    worker_.serializer.emplace(*currentSerializer_);
    worker_.systemJson = systemJson_;
    worker_.revision = currentRevision_;
    worker_.scopeTimeoutMs = config_.scopeTimeoutMs;
    worker_.maxPayloadBytes = config_.maxCacheBytes;
    worker_.jobId = jobId;
    worker_.cancelFlag.store(false, std::memory_order_relaxed);
    worker_.start();
}

void WebServer::startExportJob()
{
    exportPending_ = false;
    QString jobId;
    {
        QMutexLocker lock(&scopeMutex_);
        if (!exportJob_ || exportJob_->status != QLatin1String("running")
            || exportJob_->revision != currentRevision_) {
            pendingExportSelection_ = {};
            pendingExportVisuals_ = {};
            return;
        }
        jobId = exportJob_->jobId;
    }
    if (!hasSnapshot_) {
        pendingExportSelection_ = {};
        pendingExportVisuals_ = {};
        return;
    }

    worker_.kind = WorkerKind::ExportDetailed;
    worker_.runId = ++nextRunId_;
    worker_.selection = std::move(pendingExportSelection_);
    worker_.visuals = std::move(pendingExportVisuals_);
    worker_.redact = pendingExportRedact_;
    worker_.revision = currentRevision_;
    worker_.scopeTimeoutMs = config_.scopeTimeoutMs;
    worker_.jobId = jobId;
    worker_.cancelFlag.store(false, std::memory_order_relaxed);
    worker_.start();
}

void WebServer::onWorkerFinished()
{
    worker_.wait();
    const WorkerKind finishedKind = worker_.kind;
    worker_.kind = WorkerKind::None;
    worker_.serializer.reset();

    if (shutdownRequested_)
        return;

    if (finishedKind == WorkerKind::Refresh) {
        auto waiters = std::exchange(refreshWaiters_, {});
        if (worker_.refreshError.isEmpty() && worker_.refreshedSerializer) {
            hasSnapshot_ = true;
            currentDevices_ = std::move(worker_.refreshedInventory.devices);
            currentSystem_ = std::move(worker_.refreshedSystem);
            generationCounter_ = worker_.nextGenerationCounter;
            currentSelection_ = std::move(worker_.refreshedSelection);
            currentVisuals_ = std::move(worker_.refreshedVisuals);
            currentCapturedAt_ = std::move(worker_.refreshedCapturedAt);
            currentSerializer_ = std::move(worker_.refreshedSerializer);
            currentRevision_ = std::move(worker_.refreshedRevision);
            inventoryJson_ = std::move(worker_.refreshedInventoryJson);
            systemJson_ = std::move(worker_.refreshedSystemJson);
            deviceCache_.clear();
            cacheBytes_ = 0;
            {
                QMutexLocker lock(&scopeMutex_);
                if (scopeJob_ && scopeJob_->revision != currentRevision_)
                    scopeJob_->status = QStringLiteral("stale");
                if (exportJob_ && exportJob_->revision != currentRevision_) {
                    exportJob_->status = QStringLiteral("stale");
                    exportJob_->payload.clear();
                }
            }
            for (const auto &waiter : waiters)
                if (waiter.socket)
                    sendResponse(waiter.socket, jsonResponse(200, "OK", inventoryJson_), waiter.headOnly);
        } else {
            const QByteArray err = Serializer::encode(QJsonObject{
                {"error", QStringLiteral("missing")},
                {"message", worker_.refreshError.isEmpty() ? QStringLiteral("Refresh failed") : worker_.refreshError}
            });
            for (const auto &waiter : waiters)
                if (waiter.socket)
                    sendResponse(waiter.socket, jsonResponse(500, "Internal Server Error", err), waiter.headOnly);
        }
    } else if (finishedKind == WorkerKind::SingleDevice) {
        const auto reply = std::exchange(activeDeviceReply_, {});
        const QString id = QStringLiteral("d%1").arg(reply.deviceIndex + 1);
        if (reply.socket) {
            if (!hasSnapshot_ || reply.revision != currentRevision_) {
                sendResponse(reply.socket, jsonResponse(200, "OK", staleJson(id)), reply.headOnly);
            } else if (!worker_.deviceJson.isEmpty()) {
                if (worker_.deviceAvailable)
                    storeCachedDevice(reply.deviceIndex, worker_.deviceJson);
                sendResponse(reply.socket, jsonResponse(200, "OK", worker_.deviceJson), reply.headOnly);
            } else {
                sendResponse(reply.socket, jsonResponse(503, "Service Unavailable",
                    errorJson(id, QStringLiteral("Device query cancelled or failed"))), reply.headOnly);
            }
        }
        worker_.deviceJson.clear();
    } else if (finishedKind == WorkerKind::FullScope) {
        QMutexLocker lock(&scopeMutex_);
        if (scopeJob_ && scopeJob_->jobId == worker_.jobId) {
            if (scopeJob_->status == QLatin1String("stale") || worker_.revision != currentRevision_) {
                scopeJob_->status = QStringLiteral("stale");
            } else if (scopeJob_->status == QLatin1String("cancelled")
                       || worker_.scopeResult.status == Collection::Status::Cancelled) {
                scopeJob_->status = QStringLiteral("cancelled");
            } else if (worker_.scopeResult.status == Collection::Status::Complete
                       && !worker_.scopeCompleteJson.isEmpty()) {
                scopeJob_->status = QStringLiteral("complete");
                scopeJob_->completed = worker_.scopeResult.completed;
                scopeJob_->failed = worker_.scopeResult.failed;
                scopeJob_->total = worker_.scopeResult.total;
                scopeJob_->completedPayload = std::move(worker_.scopeCompleteJson);
                const auto cacheCopy = std::move(worker_.scopeDeviceCache);
                lock.unlock();
                for (auto it = cacheCopy.cbegin(); it != cacheCopy.cend(); ++it)
                    storeCachedDevice(it.key(), it.value());
            } else {
                scopeJob_->status = QStringLiteral("failed");
                scopeJob_->message = (worker_.scopeResult.status == Collection::Status::LimitExceeded)
                    ? QStringLiteral("Scope collection exceeded device count or time limit")
                    : QStringLiteral("Scope collection failed or exceeded response memory limit");
            }
        }
        worker_.scopeCompleteJson.clear();
        worker_.scopeDeviceCache.clear();
    } else if (finishedKind == WorkerKind::ExportDetailed) {
        QMutexLocker lock(&scopeMutex_);
        if (exportJob_ && exportJob_->jobId == worker_.jobId) {
            if (exportJob_->status == QLatin1String("stale") || worker_.revision != currentRevision_) {
                exportJob_->status = QStringLiteral("stale");
                exportJob_->payload.clear();
            } else if (exportJob_->status == QLatin1String("cancelled")
                       || worker_.exportResult.collection.status == Collection::Status::Cancelled) {
                exportJob_->status = QStringLiteral("cancelled");
                exportJob_->payload.clear();
            } else if (worker_.exportResult.collection.status == Collection::Status::Complete
                       && !worker_.exportResult.html.isEmpty()) {
                exportJob_->status = QStringLiteral("complete");
                exportJob_->completed = worker_.exportResult.collection.completed;
                exportJob_->failed = worker_.exportResult.collection.failed;
                exportJob_->total = worker_.exportResult.collection.total;
                exportJob_->payload = std::move(worker_.exportResult.html);
            } else {
                exportJob_->status = QStringLiteral("failed");
                exportJob_->payload.clear();
                switch (worker_.exportResult.collection.status) {
                case Collection::Status::LimitExceeded:
                    exportJob_->message = QStringLiteral("The export exceeded the device count or time limit.");
                    break;
                case Collection::Status::CredentialsChanged:
                    exportJob_->message = QStringLiteral("Effective user credentials changed during collection.");
                    break;
                case Collection::Status::InvalidSelection:
                    exportJob_->message = QStringLiteral("The captured device selection is no longer valid.");
                    break;
                case Collection::Status::OutputFailed:
                case Collection::Status::Complete:
                case Collection::Status::Cancelled:
                    exportJob_->message = QStringLiteral("Could not package the detailed HTML report.");
                    break;
                }
            }
        }
        worker_.exportResult = {};
        worker_.visuals = {};
    }

    pumpWorker();
}

void WebServer::evictExpiredCache()
{
    const qint64 now = clock_.elapsed();
    for (auto it = deviceCache_.begin(); it != deviceCache_.end();) {
        if (now - it->storedAtMs >= config_.cacheTtlMs) {
            cacheBytes_ -= it->json.size();
            it = deviceCache_.erase(it);
        } else {
            ++it;
        }
    }
}

void WebServer::storeCachedDevice(int index, const QByteArray &json)
{
    if (json.isEmpty() || json.size() > config_.maxCacheBytes)
        return;
    evictExpiredCache();
    if (const auto existing = deviceCache_.find(index); existing != deviceCache_.end()) {
        cacheBytes_ -= existing->json.size();
        deviceCache_.erase(existing);
    }
    while (deviceCache_.size() >= config_.maxCachedDevices
           || cacheBytes_ + json.size() > config_.maxCacheBytes) {
        auto oldest = deviceCache_.end();
        for (auto it = deviceCache_.begin(); it != deviceCache_.end(); ++it)
            if (oldest == deviceCache_.end() || it->storedAtMs < oldest->storedAtMs)
                oldest = it;
        if (oldest == deviceCache_.end())
            break;
        cacheBytes_ -= oldest->json.size();
        deviceCache_.erase(oldest);
    }
    deviceCache_.insert(index, {json, clock_.elapsed()});
    cacheBytes_ += json.size();
}

QByteArray WebServer::staleJson(const QString &id) const
{
    return Serializer::encode(QJsonObject{
        {"version", 1},
        {"revision", currentRevision_},
        {"id", id},
        {"error", QStringLiteral("stale")},
    });
}

QByteArray WebServer::errorJson(const QString &id, const QString &message) const
{
    return Serializer::encode(QJsonObject{
        {"version", 1},
        {"revision", currentRevision_},
        {"id", id},
        {"error", QStringLiteral("missing")},
        {"message", message},
    });
}

} // namespace WebReport
