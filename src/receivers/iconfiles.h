#pragma once
#include <QByteArray>
#include <QDir>
#include <QList>

namespace ReceiverIcons {
// An empty name enumerates candidates. Keep duplicate names in root order so
// an unusable theme does not mask a working copy in a later directory.
QList<QDir> themeDirectories(const QString &name = {}, const QString &explicitRoot = {});

// Shared file and PNG structure checks. The GUI additionally decodes the bytes.
QByteArray readThemePng(const QDir &theme, int size, const QString &role);
}
