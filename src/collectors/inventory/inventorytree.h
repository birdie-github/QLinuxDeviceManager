#pragma once
#include "device.h"

namespace InventoryTree {
enum class View { Type, Connection };

// Preorder below the receiver's computer root. A negative device denotes a group.
// Device indices refer to the original snapshot. Parent indices refer to earlier rows.
struct Row {
    QString label;
    QString category;
    int device = -1;
    int parent = -1;
    int depth = 1;
};

QVector<Row> build(const QVector<Device> &devices, View view, bool showAll);
QHash<QString, QString> deviceLabels(const QVector<Device> &devices, bool showAll);

template<class Match>
QVector<bool> matchingRows(const QVector<Row> &rows, Match matches)
{
    QVector<bool> keep(rows.size(), false);
    for (qsizetype i = rows.size(); i-- > 0;) {
        const auto &row = rows.at(i);
        if (row.device >= 0 && matches(row)) keep[i] = true;
        if (keep.at(i) && row.parent >= 0) keep[row.parent] = true;
    }
    return keep;
}
}
