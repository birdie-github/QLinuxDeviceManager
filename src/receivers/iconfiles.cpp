#include "iconfiles.h"
#include "core/fileread.h"
#include <QByteArrayView>
#include <QCoreApplication>
#include <QStandardPaths>
#include <QtEndian>

namespace ReceiverIcons {
namespace {
QStringList themeRoots()
{
    const QDir app(QCoreApplication::applicationDirPath());
    QStringList roots;
#ifdef QLDM_RELATIVE_ICON_THEMES
    roots.append(app.absoluteFilePath(QStringLiteral(QLDM_RELATIVE_ICON_THEMES)));
#endif
    roots.append(app.absoluteFilePath(QStringLiteral("../share/QLinuxDeviceManager/icons")));
    roots.append(app.filePath(QStringLiteral("icons")));
    roots.append(app.absoluteFilePath(QStringLiteral("../resources/external/icon-themes")));
    for (const auto &location : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
        roots.append(QDir(location).filePath(QStringLiteral("QLinuxDeviceManager/icons")));
#ifdef QLDM_INSTALLED_ICON_THEMES
    roots.append(QStringLiteral(QLDM_INSTALLED_ICON_THEMES));
#endif
    for (auto &root : roots) root = QDir::cleanPath(root);
    roots.removeDuplicates();
    return roots;
}
}

QList<QDir> themeDirectories(const QString &name, const QString &explicitRoot)
{
    QList<QDir> result;
    const auto roots = explicitRoot.isEmpty() ? themeRoots() : QStringList{explicitRoot};
    for (const auto &path : roots) {
        const QDir root(path);
        // Only use exact directory entries, never a path from settings or the CLI.
        const auto entries = root.entryList(QDir::Dirs | QDir::Readable | QDir::NoDotAndDotDot, QDir::Name);
        for (const auto &entry : entries) {
            if (!name.isEmpty() && name != entry) continue;
            if (entry.contains('\\') || entry.contains("..")) continue;
            result.append(QDir(root.filePath(entry)));
        }
    }
    return result;
}

QByteArray readThemePng(const QDir &theme, int size, const QString &role)
{
    const auto file = theme.filePath(QStringLiteral("%1x%1/%2.png").arg(size).arg(role));
    QByteArray bytes;
    if (!PropertyRead::readRegistryFile(file, 256 * 1024, bytes)
        || bytes.size() < 33 || !bytes.startsWith(QByteArrayLiteral("\x89PNG\r\n\x1a\n"))
        || qFromBigEndian<quint32>(bytes.constData() + 8) != 13
        || QByteArrayView(bytes).sliced(12, 4) != "IHDR"
        || qFromBigEndian<quint32>(bytes.constData() + 16) != static_cast<quint32>(size)
        || qFromBigEndian<quint32>(bytes.constData() + 20) != static_cast<quint32>(size))
        return {};

    // Check chunk boundaries without decompressing image data in the web server.
    bool hasData = false;
    auto chunks = QByteArrayView(bytes).sliced(33);
    while (chunks.size() >= 12) {
        const auto length = qFromBigEndian<quint32>(chunks.data());
        if (length > static_cast<quint32>(chunks.size() - 12)) return {};
        const auto type = chunks.sliced(4, 4);
        if (type == "IHDR") return {};
        if (type == "IDAT" && length) hasData = true;
        if (type == "IEND")
            return hasData && !length && chunks.size() == 12 ? bytes : QByteArray{};
        chunks = chunks.sliced(12 + length);
    }
    return {};
}
}
