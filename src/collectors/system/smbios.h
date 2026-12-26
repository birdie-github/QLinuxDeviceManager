#pragma once

#include "core/attribute.h"
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

struct SmbiosSummarySegment {
    QString text; // Plain segment text, or translated format string containing "%1" when sensitive.
    QString value; // Raw sensitive value when sensitive is true.
    bool sensitive = false;
};

struct SmbiosRecord {
    quint8 type = 0;
    quint16 handle = 0;
    quint8 formattedLength = 0;
    QString typeName;
    QString summary;
    QString details;
    QVector<SmbiosSummarySegment> summarySegments;
    QStringList sensitiveValues;
    bool multilineSummary = false;
};

struct SmbiosTable {
    Attribute status;
    QString version;
    int rawBytes = 0;
    QString source;
    QVector<SmbiosRecord> records;
};

// Pure DMTF SMBIOS (DSP0134) parsers — bounded, no shell or external libraries.
bool isDmiPlaceholder(const QString &text);
QString decodeChassisType(int code);
bool parseBiosSmbiosRomBytes(const QByteArray &raw, qulonglong &romBytes);
QString parseSmbiosEntryPointVersion(const QByteArray &entryPoint);
QVector<SmbiosRecord> parseSmbiosTable(const QByteArray &dmiBytes);
QString formatSmbiosSummary(const SmbiosRecord &record, bool redact = false);

// Reads /sys/firmware/dmi/tables/DMI (and smbios_entry_point for version).
// Preserves ReadState::PermissionDenied when not run as root.
SmbiosTable collectSmbiosTable();
