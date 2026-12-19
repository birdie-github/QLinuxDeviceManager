#pragma once

#include "device.h"
#include <QByteArray>
#include <QString>
#include <QVector>

struct SmbiosRecord {
    quint8 type = 0;
    quint16 handle = 0;
    quint8 formattedLength = 0;
    QString typeName;
    QString summary;
    QString details;
};

struct SmbiosTable {
    Attribute status;
    QString version;
    int rawBytes = 0;
    QString source;
    QVector<SmbiosRecord> records;
};

// Pure DMTF SMBIOS (DSP0134) parsers — bounded, no shell or external libraries.
QString parseSmbiosEntryPointVersion(const QByteArray &entryPoint);
QVector<SmbiosRecord> parseSmbiosTable(const QByteArray &dmiBytes);

// Reads /sys/firmware/dmi/tables/DMI (and smbios_entry_point for version).
// Preserves ReadState::PermissionDenied when not run as root.
SmbiosTable collectSmbiosTable();
