#pragma once
#include "collectors/collectionsession.h"
#include "receivers/treesnapshot.h"
#include "reports/disclosure.h"
#include <QJsonObject>

namespace WebReport {
// One instance per captured scope. Responses share a document-local revision.
class Serializer {
public:
    explicit Serializer(Collection::Selection selection, const SystemProperties &system,
                        bool redact = true);
    QJsonObject inventory(const TreeExportSnapshot &visuals = {}) const;
    QJsonObject system(const SystemProperties &snapshot) const;
    QJsonObject device(int index, const DeviceProperties &snapshot) const;
    QJsonObject page(const QString &title, const DeviceReport::Document &document) const;
    static QByteArray encode(const QJsonObject &response);
private:
    QJsonObject envelope(const QString &id) const;
    Collection::Selection selection_;
    bool redact_;
    ReportInternal::ReportRedactor redactor_;
    QString revision_;
};
} // namespace WebReport
