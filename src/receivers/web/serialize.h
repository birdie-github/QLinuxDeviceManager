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
                        bool redact = true, bool includeLocalEfi = false);
    QString inventoryLabel(const Collection::Row &row) const;
    QJsonObject inventory(const TreeExportSnapshot &visuals = {}) const;
    QJsonObject system(const SystemProperties &snapshot) const;
    QJsonObject device(int index, const DeviceProperties &snapshot) const;
    QJsonObject page(const QString &title, const DeviceReport::Document &document) const;
    static QByteArray encode(const QJsonObject &response);
private:
    static QString deviceId(int index) { return QStringLiteral("d%1").arg(index + 1); }
    QJsonObject envelope(const QString &id) const;
    Collection::Selection selection_;
    bool redact_;
    bool includeLocalEfi_ = false;
    ReportInternal::ReportRedactor redactor_;
    QString revision_;
};
} // namespace WebReport
