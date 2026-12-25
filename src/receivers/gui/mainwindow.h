#pragma once
#include "collectors/inventory/enumerator.h"
#include "collectors/devices/deviceproperties.h"
#include "collectors/system/systemproperties.h"
#include <QPointer>
#include <functional>
#include <optional>
#include <QCache>
#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QModelIndex>
#include <QSet>
#include <QTimer>
#include "receivers/search/devicesearch.h"

class QAction;
class QLineEdit;
class QProgressBar;
class QCheckBox;
class DeviceFilter;
class DeviceModel;
class QTreeView;
class QCloseEvent;
class PropertiesDialog;
class SystemDialog;

class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;
protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
private:
    void refresh();
    void applyFilter();
    void applyFilterToSavedTree();
    void cancelSearch();
    void startSearch();
    void acceptSearchBatch(const SearchBatch &batch);
    void searchFinished();
    void openProperties();
    int propertiesPosition() const;
    void navigateProperties(int delta);
    void rebuildPropertiesNavigation();
    void openSystemInformation();
    void requestSystemInformation();
    void acceptSystemInformation();
    void requestProperties();
    void acceptProperties();
    void startPropertiesRead(const Device &device, quint64 request);
    void invalidatePropertiesCache();
    void prefetchAdjacentProperties();
    void startNextPrefetch();
    const DeviceProperties *cachedProperties(const Device &device) const;
    void acceptInventory(const Inventory &inventory);
    void rememberTree();
    void restoreTree();
    void updateStatus();
    void saveSettings();
    DeviceModel *model_ = nullptr;
    QTreeView *tree_ = nullptr;
    DeviceFilter *filter_ = nullptr;
    QWidget *filterBar_ = nullptr;
    QLineEdit *filterEdit_ = nullptr;
    QCheckBox *deepSearch_ = nullptr;
    QAction *filterAction_ = nullptr;
    QTimer filterTimer_;
    DeepSearchWorker searchWorker_;
    quint64 searchRequest_ = 0;
    quint64 searchRevision_ = 1;
    bool searchBusy_ = false;
    bool searchPending_ = false;
    int searchDone_ = 0;
    int searchTotal_ = 0;
    int searchUnavailable_ = 0;
    QAction *refreshAction_ = nullptr;
    QAction *internalAction_ = nullptr;
    QAction *propertiesAction_ = nullptr;
    QPointer<PropertiesDialog> propertiesDialog_;
    // Rebuilt after each view/filter change, including incremental search results.
    QList<QPersistentModelIndex> navigation_;
    QHash<QString, int> navigationPositions_;
    PropertiesReader propertiesWorker_;
    std::optional<Device> pendingProperties_;
    QList<Device> prefetchQueue_;
    QCache<QString, DeviceProperties> propertiesCache_{8};
    quint64 propertiesRequest_ = 0;
    bool propertiesBusy_ = false;
    bool currentReadIsPrefetch_ = false;
    bool cacheCurrentRead_ = false;
    bool detailedExportActive_ = false;
    std::function<void()> onPropertiesIdle_;
    std::function<void(quint64)> exportInventoryObserver_;
    SystemDialog *systemDialog_ = nullptr;
    SystemPropertiesReader systemWorker_;
    bool systemBusy_ = false;
    Enumerator worker_;
    quint64 requested_ = 0;
    bool busy_ = false;
    bool initializing_ = true;
    QProgressBar *initializationProgress_ = nullptr;
    bool closing_ = false;
    QSet<QString> expanded_;
    QSet<QString> searchCollapsed_;
    QString selectedPath_;
    QString selectedNodeKey_;
    quint64 selectedGeneration_ = 0;
    QString scanNote_;
    DeviceEventsSnapshot events_;
};
