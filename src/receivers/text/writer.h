#pragma once

#include "receivers/reportexport.h"
#include <QHash>
#include <QJsonObject>

namespace ReportInternal {

// One writer per export. Only disclosed v1 pages reach the detailed renderer.
class TextWriter {
public:
    explicit TextWriter(ReportFormat format) : format_(format) {}
    bool section(int level, QString title, QString body);
    bool appendTreeLine(QString &tree, int depth, const QString &label) const;
    bool begin(const QJsonObject &inventory, const QJsonObject &system);
    bool device(const QJsonObject &response);
    QByteArray finish(int failed = 0, int total = 0);

private:
    bool pages(const QJsonObject &response);
    ReportFormat format_;
    QByteArray output_;
    QHash<QString, QString> names_;
    QJsonObject labels_;
};

} // namespace ReportInternal
