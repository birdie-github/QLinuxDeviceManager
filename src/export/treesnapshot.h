#pragma once
#include <QByteArray>
#include <QString>
#include <QVector>

struct TreeExportRow {
    QString label;
    int depth = 0;
    bool branch = false, expanded = false;
    int icon = -1; // Index into the snapshot's deduplicated PNG images.
    bool computer = false;
};
struct TreeExportSnapshot {
    QString view, query, capturedAt;
    // Preorder with nonnegative depths, starting at zero, increasing by at most
    // one after a branch. Includes descendants of collapsed branches.
    QVector<TreeExportRow> rows;
    QVector<QByteArray> icons {}; // Owned PNG bytes; no theme paths or external URLs.
    bool icons8 = false; // Capture selected-theme attribution before the file dialog.
};

// Keep labels and queries on one line in previews and exported trees.
inline QString treeExportLine(QString value)
{
    for (QChar &c : value)
        if (c.isSpace()) c = QLatin1Char(' ');
    return value;
}
