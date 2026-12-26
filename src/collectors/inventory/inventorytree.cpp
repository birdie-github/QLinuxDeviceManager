#include "inventorytree.h"
#include "devicelabel.h"
#include "typeprojection.h"
#include "core/naturalsort.h"
#include <QCoreApplication>
#include <algorithm>

namespace InventoryTree {
namespace {
QHash<QString, QString> labelsFor(const QVector<Device> &devices, bool showAll,
                                  const QHash<QString, QString> &typeParents)
{
    const auto labelFor = [&](const Device &d, bool identifiers) {
        return typeParents.contains(d.path) ? typeDeviceLabel(d, true, identifiers)
                                            : deviceDisplayName(d, identifiers);
    };
    QHash<QString, QString> labels;
    QHash<QString, int> counts;
    QVector<const Device *> efiDuplicates;
    for (const Device &d : devices) {
        const QString label = labelFor(d, showAll);
        labels.insert(d.path, label);
        if (!showAll && !d.hidden) ++counts[d.category + ':' + label];
    }
    if (showAll) return labels;
    for (const Device &d : devices) {
        if (d.hidden || counts.value(d.category + ':' + labels.value(d.path)) <= 1) continue;
        if (d.subsystem == "efivarfs") efiDuplicates.append(&d);
        else labels[d.path] = labelFor(d, true);
    }
    // Namespace numbers must survive changes in enumeration order.
    std::sort(efiDuplicates.begin(), efiDuplicates.end(), [](const Device *a, const Device *b) {
        return a->path < b->path;
    });
    QHash<QString, int> numbers;
    for (const Device *d : efiDuplicates) {
        const auto label = labels.value(d->path);
        labels[d->path] = QCoreApplication::translate("DeviceModel", "%1 (namespace %2)")
                              .arg(label).arg(++numbers[label]);
    }
    return labels;
}
}

QHash<QString, QString> deviceLabels(const QVector<Device> &devices, bool showAll)
{
    return labelsFor(devices, showAll, {});
}

QVector<Row> build(const QVector<Device> &devices, View view, bool showAll)
{
    const bool type = view == View::Type;
    const auto hierarchy = type ? typeProjection(devices, showAll) : connectionProjection(devices, showAll);
    const auto labels = type ? labelsFor(devices, showAll, hierarchy.parents) : deviceLabels(devices, showAll);
    QHash<QString, QString> categoriesById;
    for (const auto &category : categories()) {
        const auto id = QString::fromLatin1(category.id);
        categoriesById.insert(id, categoryLabel(id));
    }

    // Collect siblings first so encountering a child before its parent cannot
    // change the parent's position. No device snapshots are copied.
    QHash<QString, QVector<Row>> children;
    QHash<QString, QVector<Row>> grouped;
    QVector<Row> roots;
    for (int i = 0; i < devices.size(); ++i) {
        const Device &d = devices.at(i);
        if (!hierarchy.included.contains(d.path)) continue;
        const Row row{labels.value(d.path), d.category, i};
        const QString parent = hierarchy.parents.value(d.path);
        if (!parent.isEmpty()) {
            children[parent].append(row);
        } else if (type) {
            const auto id = categoriesById.contains(d.category) ? d.category : QStringLiteral("other");
            grouped[id].append(row);
        } else if (d.subsystem == "efivarfs") {
            grouped[QStringLiteral("efi")].append(row);
        } else {
            roots.append(row);
        }
    }
    for (auto it = grouped.cbegin(); it != grouped.cend(); ++it)
        roots.append(Row{categoriesById.value(it.key()), it.key()});

    QVector<Row> rows, pending;
    rows.reserve(hierarchy.included.size() + grouped.size());
    const auto push = [&](QVector<Row> &siblings, int parent) {
        std::sort(siblings.begin(), siblings.end(), [&](const Row &a, const Row &b) {
            const int cmp = naturalCompare(a.label, b.label);
            if (cmp) return cmp > 0; // Popped in reverse order.
            if (a.device < 0 || b.device < 0) {
                if (a.device != b.device) return a.device >= 0;
                return a.category > b.category;
            }
            return devices.at(a.device).path > devices.at(b.device).path;
        });
        for (auto &row : siblings) {
            row.parent = parent;
            row.depth = parent < 0 ? 1 : rows.at(parent).depth + 1;
            pending.append(row);
        }
    };
    push(roots, -1);
    while (!pending.isEmpty()) {
        const Row row = pending.takeLast();
        const int parent = static_cast<int>(rows.size());
        rows.append(row);
        auto branch = row.device < 0 ? grouped.take(row.category)
                                     : children.take(devices.at(row.device).path);
        if (!branch.isEmpty()) push(branch, parent);
    }
    return rows;
}
}
