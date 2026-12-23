#pragma once

#include "devices/systemproperties.h"
#include "treeexport.h"
#include <QByteArray>
#include <QDialog>
#include <QString>
#include <QStringList>

class QCheckBox;
class QLabel;
class QPushButton;
class QRadioButton;
class QTreeView;

struct ReportExportOptions {
    bool includeSystem = true;
    bool includeTree = true;
    bool redactPrivate = true;
    bool html = false;
};

struct ReportExportData {
    QString capturedAt;
    QString appVersion;
    SystemProperties system;
    TreeExportSnapshot tree;
};

// Pure helpers shared by ExportDialog and unit tests.
bool isPublicMokCertificate(const MokCertificate &cert);
QString redactPrivateText(const QString &text, const QStringList &extraSecrets = {});
QByteArray buildReportText(const ReportExportData &data, const ReportExportOptions &options);
QByteArray buildReportHtml(const ReportExportData &data, const ReportExportOptions &options);

class ExportDialog final : public QDialog {
    Q_OBJECT
public:
    ExportDialog(QTreeView *tree, const QString &viewLabel, const QString &searchQuery,
                 bool icons8, QWidget *parent = nullptr);
    ~ExportDialog() override;

private:
    void updateButtons();
    void startExport();
    void onSystemCollected();
    void finishSave();
    void setControlsEnabled(bool enabled);

    QTreeView *tree_ = nullptr;
    QString viewLabel_;
    QString searchQuery_;
    bool icons8_ = false;

    QCheckBox *systemCheck_ = nullptr;
    QCheckBox *treeCheck_ = nullptr;
    QLabel *treeHintLabel_ = nullptr;
    QCheckBox *filterCheck_ = nullptr;
    QCheckBox *redactCheck_ = nullptr;
    QRadioButton *textRadio_ = nullptr;
    QRadioButton *htmlRadio_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QPushButton *saveButton_ = nullptr;
    QPushButton *cancelButton_ = nullptr;

    SystemPropertiesReader systemWorker_;
    SystemProperties systemSnapshot_;
    QString systemCapturedAt_;
    bool collecting_ = false;
    TreeExportSnapshot pendingTree_;
};

void runExportDialog(QWidget *parent, QTreeView *tree, const QString &viewLabel,
                     const QString &searchQuery, bool icons8);
