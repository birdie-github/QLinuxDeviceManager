#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QLocale>
#include <QStandardPaths>
#include <QTranslator>

inline void installReportTranslations(QCoreApplication &app, QTranslator &translator)
{
    QStringList locations = QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);
    locations.prepend(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../share"));
    for (const auto &location : locations) {
        if (translator.load(QLocale(), "qlinuxdevicemanager", "_",
                            location + "/QLinuxDeviceManager/translations")) {
            app.installTranslator(&translator);
            break;
        }
    }
}
