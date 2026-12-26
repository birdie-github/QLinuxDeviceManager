#pragma once
#include <QStringList>

// Trusted relative asset names only. Returns candidates in lookup order, without
// probing them. The caller decides whether to continue after a malformed file.
QStringList appDataPaths(const QString &name, const QStringList &systemSubdirs = {},
                         const QString &buildTreePath = {});
