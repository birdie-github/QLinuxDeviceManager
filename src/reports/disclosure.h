#pragma once
#include "document.h"
#include "collectors/system/systemproperties.h"
#include <QRegularExpression>
#include <QStringView>

QString redactPrivateText(const QString &text, const QStringList &extraSecrets = {});

namespace ReportInternal {
class ReportRedactor {
public:
    ReportRedactor() = default;
    explicit ReportRedactor(const QStringList &secrets);
    ReportRedactor(const SystemProperties &sys, const QStringList &hosts);

    QString redact(const QString &text, QStringView versionToken = {}) const;

private:
    QVector<QRegularExpression> secretPatterns_;
};

// All tree views publish scrubbed labels and substitute the computer name.
QString disclosedLabel(const QString &label, bool computer, bool redact, const ReportRedactor &redactor);

// Rebuild from approved display data. Never mutate a local dialog document.
DeviceReport::Document disclosed(const DeviceReport::Document &source,
                                 bool redact = true, const ReportRedactor &redactor = {});
QString disclosedText(const QString &text, DeviceReport::Disclosure policy,
                      bool redact, const ReportRedactor &redactor, QStringView versionToken = {});
} // namespace ReportInternal
