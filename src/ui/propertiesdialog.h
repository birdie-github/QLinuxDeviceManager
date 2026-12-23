#pragma once

#include "devices/reports/builders.h"
#include "devices/reports/events.h"
#include "reportdialog.h"
#include <QHash>

class DocumentPage;

class PcieController;
class QLabel;
class QPushButton;
class QTimer;

class PropertiesDialog final : public ReportDialog {
    Q_OBJECT
public:
    explicit PropertiesDialog(const Device &device, QWidget *parent = nullptr);
    void setDevice(const Device &device, const DeviceProperties *cached = nullptr);
    void setNavigationEnabled(bool enabled);
    void flashWrapNotice(bool wrappedToStart);
    const Device &device() const { return snapshot_.device; }
    bool isRemoved() const { return removed_; }
    void acceptResult(DeviceProperties result);
    void reconcileInstance(const Device *current); // Borrowed only for this call.
    void setBusy(bool busy) override;
    void markRemoved();
    void updateEvents(const DeviceEventsSnapshot &history, const QString &monitorNote);
signals:
    void previousRequested();
    void nextRequested();
private:
    QString copyHeading() const override;
    void rebuild();
    void selectInitialPage();
    void rebuildReports();
    QHash<QString, DocumentPage *> reportPages_;
    QHash<DeviceReport::Placement, DocumentPage *> firstPage_;
    DeviceProperties snapshot_;
    QLabel *banner_ = nullptr;
    DocumentPage *generalPage_ = nullptr;
    DocumentPage *driverPage_ = nullptr;
    DocumentPage *pciePage_ = nullptr;
    PcieController *pcieController_ = nullptr;
    QPushButton *previous_ = nullptr;
    QPushButton *next_ = nullptr;
    QLabel *wrapNotice_ = nullptr;
    QTimer *wrapTimer_ = nullptr;
    DeviceReport::EventReport eventReport_;
    DocumentPage *eventsPage_ = nullptr;
    DocumentPage *detailsPage_ = nullptr;
    QWidget *preferredPage_ = nullptr;
    bool removed_ = false;
    bool initialSelectionPending_ = true;
    bool rebuilding_ = false;
};
