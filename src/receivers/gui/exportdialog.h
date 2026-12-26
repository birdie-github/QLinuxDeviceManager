#pragma once

#include "collectors/collectionsession.h"
#include "collectors/system/systemproperties.h"
#include "receivers/exportlabels.h"
#include "receivers/reportexport.h"
#include "receivers/web/package.h"
#include <QDialog>
#include <QString>
#include <QThread>
#include <atomic>
#include <functional>

class QCheckBox;
class QCloseEvent;
class QLabel;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QTreeView;

struct ExportHost {
    QTreeView *tree = nullptr;
    QString viewLabel;
    QString searchQuery;
    bool icons8 = false;
    std::function<quint64()> inventoryRevision;
    // Serializes full device property collection with MainWindow's PropertiesReader.
    // Invokes onReady immediately if idle, or once the active read finishes.
    std::function<bool(std::function<void()> onReady)> acquirePropertiesWorker;
    std::function<void()> releasePropertiesWorker;
    // Registers a callback invoked on the GUI thread when the live inventory changes.
    std::function<void(std::function<void(quint64 revision)>)> setInventoryObserver;
};

class DetailedExportWorker final : public QThread {
    Q_OBJECT
public:
    explicit DetailedExportWorker(QObject *parent = nullptr) : QThread(parent) {}
    void setRequest(quint64 requestId, Collection::Request request, TreeExportSnapshot visuals,
                    bool redact, std::atomic<bool> *cancelFlag, const SystemProperties &redactionContext);
    quint64 requestId() const { return requestId_; }
    WebReport::StandaloneExportResult takeResult();
signals:
    void progressChanged(quint64 requestId, int completed, int total, const QString &itemLabel);
protected:
    void run() override;
private:
    quint64 requestId_ = 0;
    Collection::Request request_;
    TreeExportSnapshot visuals_;
    SystemProperties redactionContext_;
    bool redact_ = true;
    std::atomic<bool> *cancelFlag_ = nullptr;
    WebReport::StandaloneExportResult result_;
};

class ExportDialog final : public QDialog {
    Q_OBJECT
public:
    explicit ExportDialog(ExportHost host, QWidget *parent = nullptr);
    ~ExportDialog() override;

    void reject() override;

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    bool isBusy() const;
    ReportExportOptions options() const;
    TreeExportSnapshot captureTree(Collection::Selection *selection = nullptr) const;
    QString chooseSavePath(const QString &baseName, const QString &ext, const QString &filter);
    void updateButtons();
    void setControlsEnabled(bool enabled);
    void startExport();
    void startOverviewExport();
    void startDetailedExport();
    void launchDetailedWorker(quint64 requestId);
    void cancelActiveExport(bool closeOnFinish);
    void onInventoryChanged(quint64 revision);
    void onSystemCollected();
    void onDetailedProgress(quint64 requestId, int completed, int total, const QString &itemLabel);
    void onDetailedFinished();
    void finishOverviewSave();

    ExportHost host_;
    const ExportLabels labels_{};

    QCheckBox *systemCheck_ = nullptr;
    QCheckBox *treeCheck_ = nullptr;
    QCheckBox *filterCheck_ = nullptr;
    QCheckBox *redactCheck_ = nullptr;
    QRadioButton *textRadio_ = nullptr;
    QRadioButton *htmlRadio_ = nullptr;
    QCheckBox *detailsCheck_ = nullptr;
    QCheckBox *iconsCheck_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QProgressBar *progressBar_ = nullptr;
    QPushButton *saveButton_ = nullptr;
    QPushButton *cancelButton_ = nullptr;

    SystemPropertiesReader systemWorker_;
    SystemProperties systemSnapshot_;
    QString systemCapturedAt_;
    bool systemCollecting_ = false;
    TreeExportSnapshot pendingTree_;

    DetailedExportWorker detailedWorker_;
    std::atomic<bool> detailedCancelFlag_{false};
    Collection::Selection pendingSelection_;
    QString pendingPath_;
    quint64 detailedRequestId_ = 0;
    quint64 capturedRevision_ = 0;
    ReportExportOptions pendingOptions_;
    bool detailedWaiting_ = false;
    bool detailedCollecting_ = false;
    bool cancelRequested_ = false;
    bool inventoryChanged_ = false;
    bool closeOnFinish_ = false;
};

void runExportDialog(QWidget *parent, ExportHost host);
