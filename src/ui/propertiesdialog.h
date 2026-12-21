#pragma once

#include "deviceproperties.h"
#include "reports/events.h"
#include <QDialog>
#include <QHash>

class DocumentPage;

class PcieController;
class QLabel;
class QPushButton;
class QTabWidget;
class QTimer;

class PropertiesDialog final : public QDialog {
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
    void setBusy(bool busy);
    void markRemoved();
    void updateEvents(const DeviceEventsSnapshot &history, const QString &monitorNote);
signals:
    void reloadRequested();
    void previousRequested();
    void nextRequested();
private:
    void copyInformation(bool all) const;
    void setCopyEnabled(bool enabled);
    void rebuild();
    void selectInitialPage();
    void setPageVisible(QWidget *page, bool visible, const QString &title, int index = -1);
    void rebuildReports();
    QHash<QString, DocumentPage *> reportPages_;
    DocumentPage *primaryReport_ = nullptr;
    DocumentPage *relatedReport_ = nullptr;
    DocumentPage *transportReport_ = nullptr;
    void rebuildPcie();
    DeviceProperties snapshot_;
    DocumentPage *preferredReport_ = nullptr;
    QLabel *banner_ = nullptr;
    QTabWidget *tabs_ = nullptr;
    DocumentPage *supplementalReport_ = nullptr;
    DocumentPage *generalPage_ = nullptr;
    DocumentPage *driverPage_ = nullptr;
    DocumentPage *pciePage_ = nullptr;
    PcieController *pcieController_ = nullptr;
    QPushButton *previous_ = nullptr;
    QPushButton *next_ = nullptr;
    QLabel *wrapNotice_ = nullptr;
    QTimer *wrapTimer_ = nullptr;
    QPushButton *copyTab_ = nullptr;
    QPushButton *copyAll_ = nullptr;
    QPushButton *reload_ = nullptr;
    DeviceReport::EventReport eventReport_;
    DocumentPage *eventsPage_ = nullptr;
    DocumentPage *detailsPage_ = nullptr;
    QWidget *preferredPage_ = nullptr;
    bool removed_ = false;
    bool initialSelectionPending_ = true;
    bool rebuilding_ = false;
};
