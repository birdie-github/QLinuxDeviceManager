#pragma once
#include "receivers/export/treesnapshot.h"

class QTreeView;
namespace Collection { class Selection; }

// Captures current model labels and resolved icons synchronously, before opening the save dialog.
// No device-property queries, model changes or expansion changes are performed.
TreeExportSnapshot captureTreeExportSnapshot(const QTreeView &tree, const QString &view,
                                             const QString &query, bool icons8,
                                             bool applyFilter = true, bool includeIcons = true,
                                             Collection::Selection *selection = nullptr);
