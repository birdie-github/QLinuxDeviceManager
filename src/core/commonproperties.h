#pragma once
#include "devices/device.h"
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

// Only common captured fields: independent of hardware-specific collectors.
struct CommonProperties {
    Device device;
    QHash<QString, Attribute> values;
    QHash<QString, QString> sources;
    ReadState state = ReadState::Unavailable;
    int error = 0;
};
QString formatMemorySize(quint64 bytes);
QString combineSources(const QStringList &sources);
QString propertyReadValue(const Attribute &attribute);
// Only for sources known to use administrative access.
QString administrativeReadValue(const Attribute &attribute);
QString administrativeReadHint(const Attribute &attribute);
void appendIdentity(QVector<PropertyEntry> &entries, const Device &device);
void appendInventory(QVector<PropertyEntry> &entries, const Device &device,
                     const CommonProperties *current = nullptr);
QVector<PropertyEntry> commonPropertyEntries(const CommonProperties &snapshot, bool removed = false);
QString propertyGroupTitle(PropertyGroup group);
