#include "datapaths.h"
#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

QStringList appDataPaths(const QString &name, const QStringList &systemSubdirs,
                         const QString &buildTreePath)
{
    const QDir app(QCoreApplication::applicationDirPath());
    const auto locations = QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);
    const QString asset = QStringLiteral(QLDM_DATA_NAME "/") + name;
    QStringList paths{app.filePath(name)};
    if (!buildTreePath.isEmpty()) paths.append(app.filePath(buildTreePath));
    for (const auto &location : locations)
        for (const auto &subdir : systemSubdirs)
            paths.append(QDir(location).filePath(subdir + '/' + name));

    // Preserve custom bindir/datadir layouts when an installation is relocated.
    paths.append(QDir(app.filePath(QStringLiteral(QLDM_RELATIVE_DATA_DIR))).filePath(name));
    paths.append(app.filePath(QStringLiteral("../share/") + asset));
    for (const auto &location : locations)
        paths.append(QDir(location).filePath(asset));
    paths.append(QDir(QStringLiteral(QLDM_INSTALLED_DATA_DIR)).filePath(name));
    for (auto &path : paths) path = QDir::cleanPath(path);
    paths.removeDuplicates();
    return paths;
}
