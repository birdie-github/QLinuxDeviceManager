#pragma once
#include "collectors/devices/deviceresources.h"
#include <QStringList>

struct FormattedResource {
    QString type;
    QString setting;
    QStringList details;
    QString group; // Untranslated resource type ID.
};

struct ResourceRow {
    QString key;
    QString type;
    QString setting;
    QString details;
    QString source;
    QString group; // Untranslated resource type ID, or "issues".
};
// Shared Qt Core-only presentation for the Resources tab, deep search, and tree projections.
QString pnpDisabledNotice(const QString &state);
FormattedResource formatDeviceResource(const DeviceResource &resource, const QString &pnpState = {});
QVector<ResourceRow> resourceRows(const DeviceResources &resources);
bool sameDeviceResources(const std::shared_ptr<const DeviceResources> &a,
                         const std::shared_ptr<const DeviceResources> &b);
