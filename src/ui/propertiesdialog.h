#pragma once

#include "deviceproperties.h"
#include <QDialog>
#include <QHash>

class DocumentPage;

class DetailsPage;
class ResourcesPage;
class EventsPage;
class StoragePage;
class VolumesPage;
class HealthPage;
class PciePage;
class PropertyFieldsPage;
class QPlainTextEdit;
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
    void rebuild();
    void selectInitialPage();
    void setPageVisible(QWidget *page, bool visible, const QString &title, int index = -1);
    void rebuildReports();
    QHash<QString, DocumentPage *> reportPages_;
    DocumentPage *primaryReport_ = nullptr;
    DocumentPage *transportReport_ = nullptr;
    void rebuildResources();
    void rebuildStorage();
    void rebuildPcie();
    DeviceProperties snapshot_;
#ifdef QLDM_HAVE_EFIVARDECODE
    QPlainTextEdit *efiPage_ = nullptr;
#endif
    QLabel *banner_ = nullptr;
    QTabWidget *tabs_ = nullptr;
    ResourcesPage *resourcesPage_ = nullptr;
    PropertyFieldsPage *generalPage_ = nullptr;
    PropertyFieldsPage *driverPage_ = nullptr;
    StoragePage *storagePage_ = nullptr;
    VolumesPage *volumesPage_ = nullptr;
    HealthPage *healthPage_ = nullptr;
    PciePage *pciePage_ = nullptr;
    QPushButton *previous_ = nullptr;
    QPushButton *next_ = nullptr;
    QLabel *wrapNotice_ = nullptr;
    QTimer *wrapTimer_ = nullptr;
    QPushButton *reload_ = nullptr;
    EventsPage *eventsPage_ = nullptr;
    DetailsPage *detailsPage_ = nullptr;
    QWidget *preferredPage_ = nullptr;
    bool removed_ = false;
    bool initialSelectionPending_ = true;
    bool rebuilding_ = false;
};
