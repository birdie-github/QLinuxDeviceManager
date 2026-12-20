#include "treeexport.h"
#include "deviceroles.h"
#include <QAbstractItemModel>
#include <QAbstractProxyModel>
#include <QBuffer>
#include <QDateTime>
#include <QHash>
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QTreeView>

namespace {
QString singleLine(QString label)
{
    // A device name must not create extra rows or indentation in the text file.
    for (QChar &character : label)
        if (character.isSpace()) character = QLatin1Char(' ');
    return label;
}
} // namespace

TreeExportSnapshot captureTreeExportSnapshot(const QTreeView &tree, const QString &view,
                                             const QString &query, bool icons8,
                                             bool applyFilter, bool includeIcons)
{
    const auto *viewModel = tree.model();
    const auto *proxy = !applyFilter ? qobject_cast<const QAbstractProxyModel *>(viewModel) : nullptr;
    const bool bypassProxy = proxy && proxy->sourceModel();
    const QAbstractItemModel *model = bypassProxy ? proxy->sourceModel() : viewModel;
    TreeExportSnapshot result {view, applyFilter ? query : QString(),
                               QDateTime::currentDateTimeUtc().toString(Qt::ISODate), {}};
    result.icons8 = includeIcons && icons8;
    if (!model) return result;
    QHash<qint64, int> iconCache;
    QHash<QByteArray, int> images;
    const auto captureIcon = [&](const QModelIndex &index) {
        const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        if (icon.isNull()) return -1;
        const qint64 key = icon.cacheKey();
        const auto cached = iconCache.constFind(key);
        if (cached != iconCache.cend()) return cached.value();
        // Fixed 32px raster displayed at 16px: sharp on high-DPI screens and
        // independent of SVG plugins or theme files on the recipient's system.
        QImage image(32, 32, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        {
            QPainter painter(&image);
            icon.paint(&painter, QRect(0, 0, 32, 32), Qt::AlignCenter, QIcon::Normal, QIcon::Off);
        }
        QByteArray png;
        QBuffer buffer(&png);
        if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
            iconCache.insert(key, -1);
            return -1;
        }
        auto found = images.constFind(png);
        int id;
        if (found != images.cend()) id = found.value();
        else {
            id = static_cast<int>(result.icons.size());
            result.icons.append(png);
            images.insert(png, id);
        }
        iconCache.insert(key, id);
        return id;
    };
    struct Level { QModelIndex parent; int next = 0; };
    const QModelIndex root = bypassProxy ? proxy->mapToSource(tree.rootIndex()) : tree.rootIndex();
    QVector<Level> stack {{root, 0}};
    while (!stack.isEmpty()) {
        auto &level = stack.last();
        if (level.next >= model->rowCount(level.parent)) { stack.removeLast(); continue; }
        const QModelIndex index = model->index(level.next++, 0, level.parent);
        const bool branch = model->rowCount(index) > 0;
        const bool computer = index.data(DeviceRoles::NodeKeyRole).toString() == QLatin1String("computer");
        // An active filter temporarily expands every matching branch in the view; when
        // bypassing the proxy for a full export, keep only the computer root expanded.
        const bool expanded = bypassProxy ? computer : tree.isExpanded(index);
        result.rows.append({singleLine(index.data(Qt::DisplayRole).toString()),
            static_cast<int>(stack.size() - 1), branch, expanded,
            includeIcons ? captureIcon(index) : -1, computer});
        if (branch) stack.append({index, 0});
    }
    return result;
}
