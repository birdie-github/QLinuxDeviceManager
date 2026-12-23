#pragma once
#include "collectors/devices/commonproperties.h"
#include <QVector>

enum class PropertyGroup { General, Binding, KernelDriver, InstalledModule, Firmware, Detail, Inventory };

// Pure text presentation shared by Properties and deep search; no widgets.
struct PropertyEntry {
    QString id;
    QString label;
    QString value;
    QString source;
    bool advanced = false;
    PropertyGroup group = PropertyGroup::Detail;
    ReadState state = ReadState::Available;
    int error = 0;
    QString explanation = {};

    bool belongsTo(PropertyGroup section) const
    {
        if (group == PropertyGroup::Binding)
            return section == PropertyGroup::General || section == PropertyGroup::KernelDriver;
        return group == section;
    }
    QString qualifiedLabel(const QString &separator = QStringLiteral(" / ")) const;
};

void appendIdentity(QVector<PropertyEntry> &entries, const Device &device);
void appendInventory(QVector<PropertyEntry> &entries, const Device &device,
                     const CommonProperties *current = nullptr);
QVector<PropertyEntry> commonPropertyEntries(const CommonProperties &snapshot, bool removed = false);
QString propertyGroupTitle(PropertyGroup group);
