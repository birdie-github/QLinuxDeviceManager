#pragma once
#include "core/attribute.h"
#include <QHash>
#include <QCoreApplication>

QHash<int, QString> parseCpuModels(const QString &cpuinfo);
struct CpuIdentityField {
    const char *key;
    const char *procName;
    const char *caption;
};
inline constexpr CpuIdentityField cpuIdentityFields[] = {
    {"cpu_family", "cpu family", QT_TRANSLATE_NOOP("SystemDialog", "CPU family")},
    {"cpu_model_id", "model", QT_TRANSLATE_NOOP("SystemDialog", "Model ID")},
    {"cpu_stepping", "stepping", QT_TRANSLATE_NOOP("SystemDialog", "Stepping")},
    {"cpu_microcode", "microcode", QT_TRANSLATE_NOOP("SystemDialog", "Loaded microcode revision")}
};
QHash<QString, Attribute> parseCpuIdentity(const QString &cpuinfo);
Attribute readCpuInfo();
