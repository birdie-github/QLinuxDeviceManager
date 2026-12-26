#pragma once
#include "attribute.h"
#include "fileread.h"
#include <QHash>
#include <initializer_list>
#include <optional>
#include <sys/types.h>

namespace PropertyRead {
inline constexpr int attributeLimit = 4096;
std::optional<dev_t> deviceNumber(const QString &text);
Attribute failure(int error);
Attribute systemFailure(int error);
inline Attribute available(const QString &value) { return {ReadState::Available, value, 0}; }
Attribute readText(int directory, const char *name);
Attribute readTextFile(const QString &path, qsizetype limit);
Attribute linkName(int directory, const char *name);
Attribute linkTarget(int directory, const char *name);

// Attribute destinations keep read states. QString destinations collapse missing values to empty text.
template<typename T>
struct TextField {
    const char *name;
    T &destination;
};
QString readTextValue(int directory, const char *name);
void readFields(int directory, std::initializer_list<TextField<QString>> fields);
void readFields(int directory, std::initializer_list<TextField<Attribute>> fields, int openError = 0);

// Optional metadata only. Required fields must preserve their read states.
struct OptionalSysfs {
    enum class Kind { Text, LinkName };
    struct Field {
        const char *name;
        const char *key = nullptr;
        Kind kind = Kind::Text;
    };

    int directory;
    QString path;
    QHash<QString, Attribute> &values;
    QHash<QString, QString> &sources;
    QString prefix = {};

    void read(std::initializer_list<Field> fields, const char *subdir = nullptr) const;
};

template<typename Snapshot>
void put(Snapshot &result, const QString &id, const Attribute &value, const QString &source)
{
    result.values.insert(id, value);
    result.sources.insert(id, source);
}
}
