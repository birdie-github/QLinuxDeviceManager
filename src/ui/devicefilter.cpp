#include "devicefilter.h"
#include "devicemodel.h"
#include <functional>

DeviceFilter::DeviceFilter(QObject *parent) : QSortFilterProxyModel(parent)
{
    setRecursiveFilteringEnabled(true);
    const auto invalidate = [this] { cachedVisibleCount_ = -1; };
    connect(this, &QAbstractItemModel::rowsInserted, this, invalidate);
    connect(this, &QAbstractItemModel::rowsRemoved, this, invalidate);
    connect(this, &QAbstractItemModel::modelReset, this, invalidate);
    connect(this, &QAbstractItemModel::layoutChanged, this, invalidate);
    connect(this, &QAbstractProxyModel::sourceModelChanged, this, invalidate);
}
template<typename Update>
void DeviceFilter::updateRows(Update update)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
#endif
    update();
    cachedVisibleCount_ = -1;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    endFilterChange(Direction::Rows);
#else
    invalidateFilter();
#endif
    // Model signals may have populated the cache during the change.
    cachedVisibleCount_ = -1;
}
void DeviceFilter::setQuery(const QString &query, bool deep)
{
    updateRows([&] {
        query_ = query;
        deep_ = deep;
        matches_.clear();
    });
}
void DeviceFilter::addMatches(const QVector<SearchMatch> &matches)
{
    if (matches.isEmpty()) return;
    updateRows([&] {
        for (const SearchMatch &match : matches) matches_.insert(match.path, match);
    });
}
bool DeviceFilter::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    if (!active()) return true;
    const QModelIndex index = sourceModel()->index(row, 0, parent);
    if (index.data(DeviceModel::NodeKeyRole).toString() == "computer") return true;
    if (index.data(DeviceModel::ResourceRole).toBool()
        && index.data(Qt::DisplayRole).toString().contains(query_, Qt::CaseInsensitive)) return true;
    // Driver/module/resource children inherit the nearest device's match.
    for (QModelIndex owner = index; owner.isValid(); owner = owner.parent()) {
        const QString path = owner.data(DeviceModel::PathRole).toString();
        if (path.isEmpty()) continue;
        return owner.data(Qt::DisplayRole).toString().contains(query_, Qt::CaseInsensitive)
            || deepMatch(owner, path);
    }
    return false; // Recursive filtering retains matching ancestor groups.
}
const SearchMatch *DeviceFilter::deepMatch(const QModelIndex &index, const QString &path) const
{
    if (!deep_) return nullptr;
    const auto match = matches_.constFind(path);
    if (match == matches_.cend()
        || match->generation != index.data(DeviceModel::GenerationRole).toULongLong())
        return nullptr;
    return &match.value();
}
int DeviceFilter::visibleCount() const
{
    if (!active()) {
        if (const auto *devices = qobject_cast<const DeviceModel *>(sourceModel()))
            return devices->visibleCount();
    }
    if (cachedVisibleCount_ >= 0)
        return cachedVisibleCount_;
    QSet<QString> paths;
    std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
        for (int row = 0; row < rowCount(parent); ++row) {
            const QModelIndex child = index(row, 0, parent);
            const QString path = child.data(DeviceModel::PathRole).toString();
            if (!path.isEmpty()) paths.insert(path);
            visit(child);
        }
    };
    visit({});
    cachedVisibleCount_ = static_cast<int>(paths.size());
    return cachedVisibleCount_;
}
QString DeviceFilter::matchReason(const QModelIndex &index) const
{
    if (!active() || !deep_ || index.data(Qt::DisplayRole).toString().contains(query_, Qt::CaseInsensitive)) return {};
    const auto *match = deepMatch(index, index.data(DeviceModel::PathRole).toString());
    return match ? match->field : QString();
}
