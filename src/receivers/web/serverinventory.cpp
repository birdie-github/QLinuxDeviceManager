#include "server.h"
#include "receivers/exportlabels.h"
#include "receivers/reportexport.h"
#include "core/fileread.h"
#include "collectors/inventory/devicelabel.h"
#include "collectors/inventory/typeprojection.h"
#include "receivers/iconroles.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QStandardPaths>
#include <QSysInfo>
#include <algorithm>
#include <utility>

namespace WebReport {

namespace {
struct Text { Q_DECLARE_TR_FUNCTIONS(HardwareBrowser) };

QJsonObject exportDialog()
{
    const ExportLabels labels;
    const ReportExportOptions opts;
    const QJsonObject defaults{
        {"format", opts.html ? QStringLiteral("html") : QStringLiteral("text")},
        {"includeSystem", opts.includeSystem}, {"includeTree", opts.includeTree},
        {"redact", opts.redactPrivate}, {"detailed", opts.detailed},
        {"includeIcons", opts.includeIcons}, {"filtered", opts.filtered}
    };
    return {{"defaults", defaults},
            {"exportBtn", Text::tr("Export…")},
            {"exportTitle", labels.title},
            {"exportFilter", labels.filter},
            {"exportSaved", Text::tr("Downloaded %1. %2")},
            {"exportInclude", labels.includeGroup},
            {"exportSystem", labels.system},
            {"exportSystemHint", labels.systemHint},
            {"exportTree", labels.tree},
            {"exportPrivacy", labels.privacy},
            {"exportRedact", labels.redact},
            {"exportFormat", labels.format},
            {"exportText", labels.text},
            {"exportHtml", labels.html},
            {"exportHtmlHint", labels.htmlHint},
            {"exportDetails", labels.details},
            {"exportDetailsHint", labels.detailsHint},
            {"exportIcons", labels.icons},
            {"exportFiltered", Text::tr("Devices by type · Filtered")},
            {"exportByType", Text::tr("Devices by type")},
            {"exportPassive", Text::tr(" · Includes passive device properties")},
            {"exportDetailedPrivacy", labels.detailedPrivacy},
            {"exportCompactPrivacy", labels.overviewPrivacy},
            {"exportCancelling", labels.cancelling},
            {"exportGenerating", Text::tr("Generating report…")},
            {"exportCancelled", labels.cancelled},
            {"exportFailed", Text::tr("Export failed.")},
            {"download", Text::tr("Download")}};
}

struct WebIconPack {
    QHash<QString, QByteArray> rolePngs;
    bool icons8 = false;
};

QByteArray readValidatedPng(const QString &path)
{
    static constexpr char kPngMagic[8] = {'\x89', 'P', 'N', 'G', '\r', '\n', '\x1a', '\n'};
    QByteArray bytes;
    if (!PropertyRead::readRegistryFile(path, 256 * 1024, bytes)
        || bytes.size() < 8 || bytes.left(8) != QByteArrayView(kPngMagic, 8))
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

    const auto loadFromThemeDir = [&](const QDir &themeDir, const QString &themeName) -> bool {
        QHash<QString, QByteArray> loaded;
        for (const QString &role : ReceiverIcons::treeRoles()) {
            for (const int size : ReceiverIcons::preferredSizes) {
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
        pack.icons8 = ReceiverIcons::isIcons8(themeName);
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
        visuals.rows.append({row.label, row.depth, branch, computer && branch, iconIdx, computer});
    }
    return visuals;
}

} // namespace

bool WebServer::WebSnapshot::exportTree(const QString &query, bool icons, Collection::Selection *selected,
                                        TreeExportSnapshot &out) const
{
    const auto &source = selection;
    const auto &rows = source.rows();
    if (!source.valid() || rows.size() != visuals.rows.size())
        return false;
    if (query.isEmpty()) {
        if (selected)
            *selected = source;
        out = visuals;
        if (!icons && !out.icons.isEmpty()) {
            out.icons.clear();
            out.icons8 = false;
            for (auto &row : out.rows)
                row.icon = -1;
        }
        return true;
    }

    if (selected) {
        selected->view = source.view;
        selected->query = query;
        selected->generation = source.generation;
        selected->filtered = true;
        selected->showAll = source.showAll;
    }
    out.view = visuals.view;
    out.query = query;
    out.capturedAt = visuals.capturedAt;

    // Match disclosed names before applying the download's own privacy policy.
    // Propagate matches down first, then retain ancestors of matching leaves.
    QVector<qsizetype> stack, parent(rows.size());
    QVector<bool> keep(rows.size());
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const auto &row = rows.at(i);
        if (row.depth < 0 || row.depth > stack.size())
            return false;
        stack.resize(row.depth);
        parent[i] = stack.isEmpty() ? -1 : stack.last();
        keep[i] = (parent[i] >= 0 && keep[parent[i]])
            || serializer->inventoryLabel(row).contains(query, Qt::CaseInsensitive);
        stack.append(i);
    }
    for (qsizetype i = rows.size() - 1; i >= 0; --i) {
        if (rows.at(i).kind == Collection::Kind::Computer)
            keep[i] = true;
        if (keep[i] && parent[i] >= 0)
            keep[parent[i]] = true;
    }

    QVector<int> remap(icons ? visuals.icons.size() : 0, -1);
    for (qsizetype i = 0; i < rows.size(); ++i) {
        if (!keep[i])
            continue;
        const auto &row = rows.at(i);
        if (selected && !selected->append(row.kind, row.label, row.depth,
                                           row.device < 0 ? nullptr : &source.devices().at(row.device)))
            return false;
        auto visual = visuals.rows.at(i);
        visual.branch = visual.expanded = false;
        if (!out.rows.isEmpty() && out.rows.last().depth < row.depth)
            out.rows.last().branch = out.rows.last().expanded = true;
        const int icon = visual.icon;
        visual.icon = -1;
        if (icon >= 0 && icon < remap.size()) {
            if (remap[icon] < 0) {
                remap[icon] = static_cast<int>(out.icons.size());
                out.icons.append(visuals.icons.at(icon));
            }
            visual.icon = remap[icon];
        }
        out.rows.append(visual);
    }
    out.icons8 = visuals.icons8 && !out.icons.isEmpty();
    return true;
}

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

    QVector<int> order;
    order.reserve(devices.size());
    for (int i = 0; i < devices.size(); ++i)
        order.append(i);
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

WebServer::RefreshResult WebServer::Worker::execute(const RefreshRequest &work)
{
    const auto cancelled = [this] { return isInterruptionRequested(); };
    auto inventory = config_.inventoryLoader ? config_.inventoryLoader(cancelled) : collectInventory(cancelled);
    if (cancelled())
        return {{}, QStringLiteral("Cancelled")};
    if (!inventory.error.isEmpty())
        return {{}, inventory.error};

    auto next = std::make_shared<WebSnapshot>();
    next->generation = work.generation;
    reconcile(inventory.devices, work.previous, next->generation);
    next->system = config_.systemLoader ? config_.systemLoader() : collectSystemProperties();
    if (cancelled())
        return {{}, QStringLiteral("Cancelled")};
    next->selection = buildWebSelection(inventory, work.showAll, next->generation + 1);
    if (!next->selection.valid())
        return {{}, QStringLiteral("Failed to build hardware selection")};
    next->devices = std::move(inventory.devices);
    next->serializer = std::make_unique<Serializer>(next->selection, next->system, work.redact, !work.redact);
    next->visuals = buildWebVisuals(next->selection, loadWebIconPack(config_.iconTheme, config_.iconThemeDir),
                                    QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    auto tree = next->serializer->inventory(next->visuals);
    const auto system = next->serializer->system(next->system);
    if (tree.isEmpty() || system.isEmpty())
        return {{}, QStringLiteral("Failed to serialize hardware inventory")};
    next->revision = tree.value(QStringLiteral("revision")).toString();
    tree.insert("exportDialog", exportDialog());
    next->inventoryJson = Serializer::encode(tree);
    next->systemJson = Serializer::encode(system);
    return {std::move(next), {}};
}

} // namespace WebReport
