#pragma once

#include "core/datapaths.h"
#include <QCoreApplication>
#include <QLocale>
#include <QTranslator>

inline void installReportTranslations(QCoreApplication &app, QTranslator &translator)
{
    // qt_add_translation writes build-tree catalogs beside the executable.
    for (const auto &location : appDataPaths(QStringLiteral("translations"), {}, QStringLiteral("."))) {
        if (translator.load(QLocale(), "qlinuxdevicemanager", "_", location)) {
            app.installTranslator(&translator);
            break;
        }
    }
}
