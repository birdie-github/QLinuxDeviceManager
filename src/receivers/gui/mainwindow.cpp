#include "mainwindow.h"
#include "reportwidgets.h"
#include "aboutdialog.h"
#include "exportdialog.h"
#ifdef QLDM_ENABLE_DONATION_BUTTON
#include "donatebutton.h"
#include <QDesktopServices>
#include <QUrl>
#endif
#include "icontheme.h"
#include "receivers/iconroles.h"
#include "devicemodel.h"
#include "devicefilter.h"
#include "propertiesdialog.h"
#include "systemdialog.h"

#include <QAction>
#include <QActionGroup>
#include <functional>
#include <QApplication>
#include <QThread>
#include <QCloseEvent>
#include <QCheckBox>
#include <QHash>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QIcon>
#include <QItemSelectionModel>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QProgressBar>
#include <QSettings>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolBar>
#include <QTreeView>
#include <utility>
#include <unistd.h>

namespace {
QIcon searchIcon()
{
    // Render at a larger size so the fallback stays sharp on HiDPI displays.
    QPixmap fallback(64, 64);
    fallback.fill(Qt::transparent);
    QPainter painter(&fallback);
    QFont font = painter.font();
    font.setPixelSize(48);
    painter.setFont(font);
    painter.drawText(fallback.rect(), Qt::AlignCenter, QStringLiteral("🔍"));
    painter.end();
    return QIcon::fromTheme(QStringLiteral("edit-find"), QIcon(fallback));
}

template<typename Visitor>
void visitTree(const QAbstractItemModel &model, const Visitor &visit, const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        visit(index);
        visitTree(model, visit, index);
    }
}

bool canPrefetchProperties(const Device &device)
{
    // Only speculate on complete, inexpensive snapshots. Other collectors may
    // contact desktop services, open device nodes or run external helpers.
    if (device.subsystem == "efivarfs") return true;
    if (device.category == "network" || device.category == "audio"
        || device.category == "accel") return false;
    return device.subsystem == "acpi" || device.subsystem == "pnp"
        || device.subsystem == "platform" || device.subsystem == "cpu";
}

QModelIndex propertyTarget(QModelIndex index)
{
    if (index.data(DeviceModel::ResourceRole).toBool()) index = index.parent();
    return index;
}
}
MainWindow::MainWindow()
{
    setWindowTitle(QApplication::applicationName() + ' ' + QApplication::applicationVersion());
    if (geteuid() == 0) setWindowTitle(windowTitle() + tr(" — Administrative mode"));
    resize(screenScaledSize(this, 0.50, 0.65, {900, 650}, {1200, 860}));
    IconTheme::instance().setTheme(QSettings().value("icons/theme").toString());
    model_ = new DeviceModel(this);
    tree_ = new QTreeView(this);
    filter_ = new DeviceFilter(this);
    filter_->setSourceModel(model_);
    tree_->setModel(filter_);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionMode(QAbstractItemView::SingleSelection);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->setTextElideMode(Qt::ElideMiddle);
    connect(tree_, &QTreeView::collapsed, this, [this](const QModelIndex &index) {
        if (!filter_->active()) return;
        const QString key = index.data(DeviceModel::NodeKeyRole).toString();
        if (!key.isEmpty()) searchCollapsed_.insert(key);
    });
    connect(tree_, &QTreeView::expanded, this, [this](const QModelIndex &index) {
        if (!filter_->active()) return;
        const QString key = index.data(DeviceModel::NodeKeyRole).toString();
        if (!key.isEmpty()) searchCollapsed_.remove(key);
    });
    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    filterBar_ = new QWidget(central);
    auto *filterLayout = new QHBoxLayout(filterBar_);
    filterLayout->setContentsMargins(6, 6, 6, 6);
    auto *filterLabel = new QLabel(tr("&Filter:"), filterBar_);
    filterEdit_ = new QLineEdit(filterBar_);
    filterLabel->setBuddy(filterEdit_);
    filterEdit_->setClearButtonEnabled(true);
    filterEdit_->setPlaceholderText(tr("Device name"));
    deepSearch_ = new QCheckBox(tr("Deep search"), filterBar_);
    deepSearch_->setToolTip(tr("Search device identifiers, generic properties, resources and native storage metadata. "
        "Specialized hardware-tab information is not fully indexed. Refresh updates cached metadata."));
    filterLayout->addWidget(filterLabel);
    filterLayout->addWidget(filterEdit_, 1);
    filterLayout->addWidget(deepSearch_);
    layout->addWidget(filterBar_);
    layout->addWidget(tree_, 1);
    filterBar_->hide();
    setCentralWidget(central);
    for (QObject *target : {static_cast<QObject *>(filterEdit_), static_cast<QObject *>(deepSearch_),
                            static_cast<QObject *>(tree_), static_cast<QObject *>(tree_->viewport())})
        target->installEventFilter(this);
    filterTimer_.setSingleShot(true);
    filterTimer_.setInterval(150);
    connect(&filterTimer_, &QTimer::timeout, this, &MainWindow::applyFilter);
    connect(filterEdit_, &QLineEdit::textChanged, this, [this] {
        cancelSearch();
        filterTimer_.start();
    });
    connect(deepSearch_, &QCheckBox::toggled, this, [this](bool deep) {
        filterEdit_->setPlaceholderText(deep ? tr("All device metadata") : tr("Device name"));
        applyFilter();
    });
    qRegisterMetaType<SearchBatch>();
    connect(&searchWorker_, &DeepSearchWorker::batchReady, this, &MainWindow::acceptSearchBatch, Qt::QueuedConnection);
    connect(&searchWorker_, &QThread::finished, this, &MainWindow::searchFinished, Qt::QueuedConnection);

    auto *file = menuBar()->addMenu(tr("&File"));
    auto *systemInfo = file->addAction(IconTheme::instance().icon("system-information", "dialog-information",
        QStyle::SP_MessageBoxInformation), tr("System Information"));
    systemInfo->setToolTip(tr("Show System Information"));
    systemInfo->setShortcut(QKeySequence(Qt::ALT | Qt::Key_I));
    connect(systemInfo, &QAction::triggered, this, &MainWindow::openSystemInformation);
    auto *exportReport = file->addAction(tr("Export…"));
    connect(exportReport, &QAction::triggered, this, [this] {
        if (filterTimer_.isActive()) applyFilter();
        ExportHost host;
        host.tree = tree_;
        host.viewLabel = DeviceModel::viewLabel(model_->view());
        host.searchQuery = filterEdit_->text().trimmed();
        host.icons8 = ReceiverIcons::isIcons8(IconTheme::instance().theme());
        host.inventoryRevision = [this] { return model_->inventoryRevision(); };
        host.acquirePropertiesWorker = [this](std::function<void()> onReady) {
            if (closing_) return false;
            detailedExportActive_ = true;
            prefetchQueue_.clear();
            if (!propertiesBusy_) {
                onReady();
                return true;
            }
            if (currentReadIsPrefetch_ || !propertiesDialog_)
                propertiesWorker_.requestInterruption();
            onPropertiesIdle_ = std::move(onReady);
            return true;
        };
        host.releasePropertiesWorker = [this] {
            onPropertiesIdle_ = {};
            detailedExportActive_ = false;
            if (closing_ || propertiesBusy_) return;
            if (pendingProperties_ && propertiesDialog_ && !propertiesDialog_->isRemoved()) {
                startPropertiesRead(*pendingProperties_, propertiesRequest_);
                pendingProperties_.reset();
            } else {
                startNextPrefetch();
            }
        };
        host.setInventoryObserver = [this](std::function<void(quint64)> observer) {
            exportInventoryObserver_ = std::move(observer);
        };
        runExportDialog(this, std::move(host));
    });
    file->addSeparator();
    auto *quit = file->addAction(tr("&Quit"));
    quit->setShortcut(QKeySequence::Quit);
    connect(quit, &QAction::triggered, this, &QWidget::close);
    auto *action = menuBar()->addMenu(tr("&Action"));
    refreshAction_ = action->addAction(IconTheme::instance().icon("refresh", "view-refresh",
        QStyle::SP_BrowserReload), tr("&Refresh"));
    refreshAction_->setShortcut(QKeySequence(Qt::Key_F5));
    refreshAction_->setToolTip(tr("Re-enumerate existing kernel devices; does not rescan buses."));
    connect(refreshAction_, &QAction::triggered, this, &MainWindow::refresh);
    propertiesAction_ = action->addAction(IconTheme::instance().icon("properties", "document-properties",
        QStyle::SP_FileDialogInfoView), tr("&Properties"));
    propertiesAction_->setEnabled(false);
    connect(propertiesAction_, &QAction::triggered, this, &MainWindow::openProperties);
    connect(tree_, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
        // QTreeView handles branch expansion/collapse; only leaves open properties.
        if (filter_->hasChildren(index)) return;
        if (index.data(DeviceModel::NodeKeyRole).toString() == "computer"
            || !propertyTarget(index).data(DeviceModel::PathRole).toString().isEmpty()) openProperties();
    });
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QWidget::customContextMenuRequested, this, [this](const QPoint &position) {
        const QModelIndex index = tree_->indexAt(position);
        if (index.data(DeviceModel::NodeKeyRole).toString() != "computer"
            && propertyTarget(index).data(DeviceModel::PathRole).toString().isEmpty()) return;
        tree_->setCurrentIndex(index);
        QMenu menu(this);
        menu.addAction(propertiesAction_);
        menu.exec(tree_->viewport()->mapToGlobal(position));
    });
    auto *view = menuBar()->addMenu(tr("&View"));
    auto *views = new QActionGroup(this);
    for (const auto mode : {DeviceModel::View::Type, DeviceModel::View::Connection,
                           DeviceModel::View::DevicesByDriver, DeviceModel::View::DriversByDevice,
                           DeviceModel::View::DriversByType, DeviceModel::View::ResourcesByType,
                           DeviceModel::View::ResourcesByConnection}) {
        expanded_.insert(DeviceModel::viewId(mode) + ":computer");
        auto *choice = view->addAction(DeviceModel::viewLabel(mode));
        choice->setCheckable(true);
        views->addAction(choice);
        connect(choice, &QAction::triggered, this, [this, mode] {
            rememberTree();
            cancelSearch();
            model_->setView(mode);
            ++searchRevision_;
            applyFilterToSavedTree();
        });
    }
    for (QAction *choice : views->actions())
        choice->setChecked(choice->text() == DeviceModel::viewLabel(model_->view()));
    view->addSeparator();
    filterAction_ = view->addAction(tr("&Filter"));
    filterAction_->setIcon(searchIcon());
    filterAction_->setToolTip(tr("Toggle search bar (Ctrl+F)"));
    filterAction_->setCheckable(true);
    filterAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F));
    connect(filterAction_, &QAction::toggled, this, [this](bool show) {
        filterBar_->setVisible(show);
        if (show) {
            filterEdit_->setFocus();
            filterEdit_->selectAll();
        } else {
            const QSignalBlocker blocker(filterEdit_);
            filterEdit_->clear();
            applyFilter();
            tree_->setFocus();
        }
    });
    internalAction_ = view->addAction(tr("Show &all devices"));
    internalAction_->setCheckable(true);
    internalAction_->setToolTip(tr("Include virtual devices, UEFI variables, partitions, disconnected display outputs, interface endpoints and internal kernel objects."));
    connect(internalAction_, &QAction::toggled, this, [this](bool show) {
        rememberTree();
        cancelSearch();
        model_->setShowInternal(show);
        ++searchRevision_;
        applyFilterToSavedTree();
    });
    view->addSeparator();
    auto *expand = view->addAction(tr("Expand all"));
    auto *collapse = view->addAction(tr("Collapse all"));
    connect(expand, &QAction::triggered, this, [this] {
        searchCollapsed_.clear();
        tree_->expandAll();
    });
    connect(collapse, &QAction::triggered, this, [this] {
        if (filter_->active()) {
            std::function<void(const QModelIndex &)> mark = [&](const QModelIndex &parent) {
                for (int row = 0; row < filter_->rowCount(parent); ++row) {
                    const QModelIndex child = filter_->index(row, 0, parent);
                    if (filter_->hasChildren(child)) {
                        const QString key = child.data(DeviceModel::NodeKeyRole).toString();
                        if (!key.isEmpty()) searchCollapsed_.insert(key);
                        mark(child);
                    }
                }
            };
            mark({});
        }
        tree_->collapseAll();
    });
    auto *options = menuBar()->addMenu(tr("&Options"));
    auto *iconsMenu = options->addMenu(tr("&Icons"));
    auto *iconChoices = new QActionGroup(iconsMenu);
    iconChoices->setExclusive(true);
    const auto updateIcons = [this, systemInfo] {
        auto &theme = IconTheme::instance();
        systemInfo->setIcon(theme.icon("system-information", "dialog-information", QStyle::SP_MessageBoxInformation));
        refreshAction_->setIcon(theme.icon("refresh", "view-refresh", QStyle::SP_BrowserReload));
        propertiesAction_->setIcon(theme.icon("properties", "document-properties", QStyle::SP_FileDialogInfoView));
        model_->refreshIcons();
    };
    // Re-discover on opening, allowing icon directories to be installed while running.
    connect(iconsMenu, &QMenu::aboutToShow, this, [iconsMenu, iconChoices, updateIcons] {
        iconsMenu->clear();
        auto &theme = IconTheme::instance();
        const QStringList names = theme.availableThemes();
        if (!theme.theme().isEmpty() && !names.contains(theme.theme())) {
            theme.setTheme({});
            QSettings().setValue("icons/theme", QString());
            updateIcons();
        }
        const auto addChoice = [iconsMenu, iconChoices, &theme](const QString &name, const QString &label) {
            auto *choice = iconsMenu->addAction(label);
            choice->setCheckable(true);
            choice->setData(name);
            choice->setChecked(theme.theme() == name);
            iconChoices->addAction(choice);
        };
        addChoice({}, tr("Default (System)"));
        for (const QString &name : names) {
            QString label = name;
            label.replace('&', "&&"); // Directory names are literal labels, not mnemonics.
            addChoice(name, label);
        }
    });
    connect(iconChoices, &QActionGroup::triggered, this, [updateIcons](QAction *choice) {
        auto &theme = IconTheme::instance();
        theme.setTheme(choice->data().toString());
        QSettings().setValue("icons/theme", theme.theme());
        updateIcons();
    });
    QAction *donationLink = nullptr;
#ifdef QLDM_ENABLE_DONATION_BUTTON
    donationLink = new QAction(this);
    connect(donationLink, &QAction::triggered, this, [this] {
        if (!QDesktopServices::openUrl(QUrl(QStringLiteral("https://ko-fi.com/artemstashkinov"))))
            QMessageBox::warning(this, tr("Open donation page"),
                tr("Could not open the donation page in your web browser."));
    });
#endif
    auto *help = menuBar()->addMenu(tr("&Help"));
    auto *about = help->addAction(tr("&About"));
    connect(about, &QAction::triggered, this, [this, donationLink] {
        showAboutDialog(this, donationLink);
    });
    auto *toolbar = addToolBar(tr("Main toolbar"));
    toolbar->setObjectName("mainToolbar");
    toolbar->setIconSize(QSize(20, 20));
    toolbar->addAction(systemInfo);
    toolbar->addAction(refreshAction_);
    toolbar->addAction(propertiesAction_);
    toolbar->addAction(filterAction_);
    view->addAction(toolbar->toggleViewAction());
#ifdef QLDM_ENABLE_DONATION_BUTTON
    auto *spacer = new QWidget(toolbar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(spacer);
    auto *donate = new DonateButton(toolbar);
    auto *donateAction = toolbar->addWidget(donate);
    auto *thanks = new QLabel(tr("Thank you! ♡"), toolbar);
    thanks->setContentsMargins(6, 0, 6, 0);
    auto *thanksAction = toolbar->addWidget(thanks);
    options->addSeparator();
    auto *hideDonate = options->addAction(tr("Hide the donate button"));
    hideDonate->setCheckable(true);
    const auto updateDonation = [donateAction, thanksAction](bool hidden) {
        donateAction->setVisible(!hidden);
        thanksAction->setVisible(hidden);
    };
    hideDonate->setChecked(QSettings().value("ui/hideDonateButton", false).toBool());
    updateDonation(hideDonate->isChecked());
    connect(hideDonate, &QAction::toggled, this, [updateDonation](bool hidden) {
        updateDonation(hidden);
        QSettings().setValue("ui/hideDonateButton", hidden);
    });
    connect(donate, &QPushButton::clicked, donationLink, &QAction::trigger);
#endif
    initializationProgress_ = new QProgressBar(this);
    initializationProgress_->setRange(0, 0); // The initial scan has no reliable total.
    initializationProgress_->setTextVisible(false);
    initializationProgress_->setMinimumWidth(100);
    initializationProgress_->setMaximumWidth(180);
    initializationProgress_->setAccessibleName(tr("Initializing devices"));
    statusBar()->addPermanentWidget(initializationProgress_);
    statusBar()->showMessage(tr("Initializing…"));

    QSettings settings;
    restoreGeometry(settings.value("window/geometry").toByteArray());
    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex &, const QModelIndex &) { updateStatus(); });
    qRegisterMetaType<Inventory>();
    connect(&worker_, &Enumerator::inventoryReady, this, &MainWindow::acceptInventory, Qt::QueuedConnection);
    connect(&worker_, &QThread::finished, this, [this] { if (closing_) close(); }, Qt::QueuedConnection);
    connect(&propertiesWorker_, &QThread::finished, this, &MainWindow::acceptProperties, Qt::QueuedConnection);
    connect(&systemWorker_, &QThread::finished, this, &MainWindow::acceptSystemInformation, Qt::QueuedConnection);
    QTimer::singleShot(0, this, &MainWindow::refresh);
}
MainWindow::~MainWindow()
{
    worker_.requestInterruption();
    propertiesWorker_.requestInterruption();
    searchWorker_.requestInterruption();
    systemWorker_.requestInterruption();
    systemWorker_.wait();
    searchWorker_.wait();
    worker_.wait(); // Fallback for destruction without a normal window close.
    propertiesWorker_.wait();
}
void MainWindow::refresh()
{
    if (closing_) return;
    busy_ = true;
    requested_ = worker_.requestRefresh();
    updateStatus();
    if (!worker_.isRunning()) worker_.start();
}
void MainWindow::acceptInventory(const Inventory &inventory)
{
    Q_ASSERT(QThread::isMainThread());
    worker_.acknowledge();
    if (closing_) return;
    initializing_ = false;
    initializationProgress_->hide(); // A failed initial scan is a completed attempt too.
    events_ = inventory.events;
    // Update before marking a removed dialog so its final removal observation
    // stays in the read-only snapshot. Future instances cannot enter that tab.
    if (propertiesDialog_) propertiesDialog_->updateEvents(events_, inventory.monitorNote);
    const bool manualRefresh = busy_ && inventory.request >= requested_;
    busy_ = inventory.request < requested_;
    if (!inventory.error.isEmpty()) {
        const bool resetInventory = inventory.identityLost || !inventory.removedPaths.isEmpty();
        if (resetInventory) {
            invalidatePropertiesCache();
            model_->setInventory({}, {}, true);
            if (propertiesDialog_) propertiesDialog_->reconcileInstance(nullptr);
            pendingProperties_.reset();
            ++propertiesRequest_;
            propertiesWorker_.requestInterruption();
        }
        applyFilter();
        statusBar()->showMessage(inventory.error);
        if (resetInventory && exportInventoryObserver_)
            exportInventoryObserver_(model_->inventoryRevision());
        return;
    }
    rememberTree();
    const bool changed = model_->setInventory(inventory.devices, inventory.removedPaths, inventory.identityLost);
    if (changed || manualRefresh) {
        invalidatePropertiesCache();
        cancelSearch();
        ++searchRevision_;
    }
    if (propertiesDialog_) {
        const Device &target = propertiesDialog_->device();
        const auto current = model_->device(target.path, target.generation);
        propertiesDialog_->reconcileInstance(current ? &*current : nullptr);
        if (propertiesDialog_->isRemoved()) {
            pendingProperties_.reset();
            ++propertiesRequest_;
            propertiesWorker_.requestInterruption();
        }
    }
    scanNote_ = inventory.monitorNote;
    if (inventory.skipped) {
        if (!scanNote_.isEmpty()) scanNote_ += QStringLiteral(" — ");
        scanNote_ += tr("%1 records unavailable or removed during enumeration").arg(inventory.skipped);
    }
    if (changed || manualRefresh) {
        applyFilterToSavedTree();
    } else {
        if (searchPending_ && !searchBusy_ && !busy_) startSearch();
        updateStatus();
    }
    // Releasing the export reservation can resume property reads immediately.
    if (changed && exportInventoryObserver_)
        exportInventoryObserver_(model_->inventoryRevision());
}
void MainWindow::rememberTree()
{
    // Search expansion is temporary; selection made in search results is not.
    if (!filter_->active()) {
        const QString prefix = DeviceModel::viewId(model_->view()) + ':';
        visitTree(*model_, [&](const QModelIndex &i) {
            const QString id = prefix + i.data(DeviceModel::NodeKeyRole).toString();
            if (tree_->isExpanded(filter_->mapFromSource(i))) expanded_.insert(id);
            else expanded_.remove(id);
        });
    }
    const QModelIndex current = tree_->currentIndex();
    if (!current.isValid()) return; // Keep the last selection if the query has no current result.
    selectedNodeKey_ = current.data(DeviceModel::NodeKeyRole).toString();
    const QModelIndex target = propertyTarget(current);
    selectedPath_ = target.data(DeviceModel::PathRole).toString();
    selectedGeneration_ = target.data(DeviceModel::GenerationRole).toULongLong();
}
void MainWindow::restoreTree()
{
    const QString prefix = DeviceModel::viewId(model_->view()) + ':';
    visitTree(*model_, [&](const QModelIndex &i) {
        const QString key = i.data(DeviceModel::NodeKeyRole).toString();
        const bool open = filter_->active()
            ? !searchCollapsed_.contains(key)
            : expanded_.contains(prefix + key);
        tree_->setExpanded(filter_->mapFromSource(i), open);
    });
    QModelIndex source = model_->findNode(selectedNodeKey_, selectedPath_, selectedGeneration_);
    if (!source.isValid()) source = model_->findDevice(selectedPath_, selectedGeneration_);
    const QModelIndex selected = filter_->mapFromSource(source);
    if (selected.isValid()) {
        for (QModelIndex parent = selected.parent(); parent.isValid(); parent = parent.parent())
            tree_->setExpanded(parent, true);
        if (tree_->currentIndex() != selected) {
            tree_->setCurrentIndex(selected);
            tree_->scrollTo(selected);
        }
    } else if (!selectedPath_.isEmpty() && !model_->device(selectedPath_, selectedGeneration_)) {
        tree_->setCurrentIndex({}); // Never silently select a replacement or neighbour.
    }
}
void MainWindow::updateStatus()
{
    if (closing_) return;
    propertiesAction_->setEnabled(tree_->currentIndex().data(DeviceModel::NodeKeyRole).toString() == "computer"
        || !propertyTarget(tree_->currentIndex()).data(DeviceModel::PathRole).toString().isEmpty());
    if (initializing_ || busy_) {
        statusBar()->showMessage(initializing_ ? tr("Initializing…") : tr("Refreshing devices…"));
        return;
    }
    const int shown = filter_->active() ? filter_->visibleCount() : model_->visibleCount();
    QString message = tr("%1 shown / %2 discovered").arg(shown).arg(model_->inventoryCount());
    if (filter_->active() && deepSearch_->isChecked()) {
        message += tr(" — Deep search: %1/%2").arg(searchDone_).arg(searchTotal_);
        if (searchUnavailable_) message += tr("; %1 property reads unavailable").arg(searchUnavailable_);
        const QString reason = filter_->matchReason(tree_->currentIndex());
        if (!reason.isEmpty()) message += tr(" — Matched: %1").arg(reason);
    }
    if (!scanNote_.isEmpty()) message += QStringLiteral(" — ") + scanNote_;
    const QString path = tree_->currentIndex().data(DeviceModel::PathRole).toString();
    if (!path.isEmpty()) message += QStringLiteral(" — ") + path;
    statusBar()->showMessage(message);
}
void MainWindow::saveSettings()
{
    QSettings settings;
    settings.setValue("window/geometry", saveGeometry());
}
void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!closing_) saveSettings();
    closing_ = true;
    initializationProgress_->hide();
    pendingProperties_.reset();
    cancelSearch();
    if (worker_.isRunning() || propertiesWorker_.isRunning() || searchWorker_.isRunning() || systemWorker_.isRunning()) {
        worker_.requestInterruption();
        propertiesWorker_.requestInterruption();
        systemWorker_.requestInterruption();
        setEnabled(false);
        statusBar()->showMessage(tr("Waiting for device metadata reads to finish…"));
        event->ignore(); // Keep the event loop alive; finished() closes the window.
    } else event->accept();
}

void MainWindow::openProperties()
{
    if (closing_) return;
    const QModelIndex index = propertyTarget(tree_->currentIndex());
    if (index.data(DeviceModel::NodeKeyRole).toString() == "computer") {
        openSystemInformation();
        return;
    }
    const auto record = model_->device(index.data(DeviceModel::PathRole).toString(),
                                      index.data(DeviceModel::GenerationRole).toULongLong());
    if (!record) return;
    if (propertiesDialog_ && propertiesDialog_->device().path == record->path
        && propertiesDialog_->device().generation == record->generation) {
        propertiesDialog_->show();
        propertiesDialog_->raise();
        propertiesDialog_->activateWindow();
        return;
    }
    if (propertiesDialog_) propertiesDialog_->close();
    auto *dialog = new PropertiesDialog(*record, this);
    propertiesDialog_ = dialog;
    dialog->updateEvents(events_, scanNote_);
    connect(dialog, &ReportDialog::refreshRequested, this, [this] {
        if (propertiesDialog_) propertiesCache_.remove(propertiesDialog_->device().path);
        requestProperties();
    });
    connect(dialog, &PropertiesDialog::previousRequested, this, [this] { navigateProperties(-1); });
    connect(dialog, &PropertiesDialog::nextRequested, this, [this] { navigateProperties(1); });
    rebuildPropertiesNavigation();
    connect(dialog, &QDialog::finished, this, [this, dialog] {
        if (propertiesDialog_ != dialog) return;
        propertiesDialog_.clear();
        navigation_.clear();
        navigationPositions_.clear();
        pendingProperties_.reset();
        invalidatePropertiesCache();
        ++propertiesRequest_;
        propertiesWorker_.requestInterruption();
    });
    dialog->show(); // Modeless: tree Refresh stays available while properties are open.
    requestProperties();
}

void MainWindow::rebuildPropertiesNavigation()
{
    if (!propertiesDialog_) return;
    navigation_.clear();
    navigationPositions_.clear();
    prefetchQueue_.clear();
    // Resource views may show a device in several groups. Keep its first row.
    visitTree(*filter_, [this](const QModelIndex &index) {
        if (index.data(DeviceModel::ResourceRole).toBool()) return;
        const QString path = index.data(DeviceModel::PathRole).toString();
        if (path.isEmpty() || navigationPositions_.contains(path)) return;
        navigationPositions_.insert(path, static_cast<int>(navigation_.size()));
        navigation_.append(index);
    });
    propertiesDialog_->setNavigationEnabled(navigation_.size() > 1
        || (navigation_.size() == 1 && propertiesPosition() < 0));
}

int MainWindow::propertiesPosition() const
{
    // The modeless dialog can show a different device from the tree selection.
    const Device &device = propertiesDialog_->device();
    const int pos = navigationPositions_.value(device.path, -1);
    if (pos < 0 || navigation_.at(pos).data(DeviceModel::GenerationRole).toULongLong() != device.generation)
        return -1;
    return pos;
}

void MainWindow::navigateProperties(int delta)
{
    if (closing_ || !propertiesDialog_) return;
    const int count = static_cast<int>(navigation_.size());
    const int pos = propertiesPosition();
    if (!count || (count == 1 && pos >= 0)) return;

    int nextPos = 0;
    bool wrapped = false;
    if (pos < 0) {
        nextPos = delta > 0 ? 0 : count - 1;
    } else {
        nextPos = (pos + delta + count) % count;
        wrapped = (delta > 0 && nextPos <= pos) || (delta < 0 && nextPos >= pos);
    }

    const QModelIndex target = navigation_[nextPos];
    const auto record = model_->device(target.data(DeviceModel::PathRole).toString(),
                                      target.data(DeviceModel::GenerationRole).toULongLong());
    if (!record) return;

    for (QModelIndex ancestor = target.parent(); ancestor.isValid(); ancestor = ancestor.parent())
        tree_->expand(ancestor);
    tree_->setCurrentIndex(target);
    tree_->scrollTo(target);

    const DeviceProperties *cached = cachedProperties(*record);
    propertiesDialog_->setDevice(*record, cached);
    propertiesDialog_->setNavigationEnabled(count > 1);
    propertiesDialog_->updateEvents(events_, scanNote_);
    if (wrapped) propertiesDialog_->flashWrapNotice(delta > 0);
    if (cached) {
        // A cache hit supersedes any queued foreground navigation, too.
        ++propertiesRequest_;
        pendingProperties_.reset();
        if (propertiesBusy_) propertiesWorker_.requestInterruption();
        prefetchAdjacentProperties();
    } else {
        requestProperties();
    }
}

const DeviceProperties *MainWindow::cachedProperties(const Device &device) const
{
    const auto *snapshot = propertiesCache_.object(device.path);
    if (!snapshot || snapshot->device.generation != device.generation
        || snapshot->device.incarnation != device.incarnation) return nullptr;
    return snapshot;
}

void MainWindow::invalidatePropertiesCache()
{
    propertiesCache_.clear();
    prefetchQueue_.clear();
    // A finished signal may already be queued. Only the next read can refill the cache.
    cacheCurrentRead_ = false;
}

void MainWindow::startPropertiesRead(const Device &device, quint64 request)
{
    propertiesWorker_.setRequest(device, request);
    propertiesBusy_ = true;
    currentReadIsPrefetch_ = (request == 0);
    cacheCurrentRead_ = true;
    propertiesWorker_.start();
}

void MainWindow::prefetchAdjacentProperties()
{
    prefetchQueue_.clear();
    if (closing_ || !propertiesDialog_ || propertiesDialog_->isRemoved()) return;
    const int count = static_cast<int>(navigation_.size());
    const int pos = propertiesPosition();
    if (count <= 1 || pos < 0) return;

    for (const int delta : {1, -1}) {
        const QModelIndex target = navigation_[(pos + delta + count) % count];
        const auto record = model_->device(target.data(DeviceModel::PathRole).toString(),
                                          target.data(DeviceModel::GenerationRole).toULongLong());
        if (record && canPrefetchProperties(*record) && !cachedProperties(*record))
            prefetchQueue_.append(*record);
        if (count == 2) break; // Previous and Next are the same device.
    }
    if (!propertiesBusy_ && !pendingProperties_) startNextPrefetch();
}

void MainWindow::startNextPrefetch()
{
    if (closing_ || detailedExportActive_ || !propertiesDialog_ || propertiesDialog_->isRemoved()
        || propertiesBusy_ || pendingProperties_) return;
    while (!prefetchQueue_.isEmpty()) {
        const Device next = prefetchQueue_.takeFirst();
        if (cachedProperties(next)) continue;
        startPropertiesRead(next, 0); // Request zero is reserved for prefetch.
        return;
    }
}

void MainWindow::requestProperties()
{
    if (closing_ || !propertiesDialog_ || propertiesDialog_->isRemoved()) return;
    prefetchQueue_.clear();
    pendingProperties_ = propertiesDialog_->device();
    ++propertiesRequest_;
    propertiesDialog_->setBusy(true);
    if (propertiesBusy_ || detailedExportActive_) {
        if (propertiesBusy_) propertiesWorker_.requestInterruption();
        return; // Only the latest pending request survives.
    }
    startPropertiesRead(*pendingProperties_, propertiesRequest_);
    pendingProperties_.reset();
}
void MainWindow::acceptProperties()
{
    Q_ASSERT(QThread::isMainThread());
    propertiesWorker_.wait(); // Join final thread-local cleanup before reusing it.
    DeviceProperties result = propertiesWorker_.takeResult();
    const bool wasPrefetch = result.request == 0;
    propertiesBusy_ = false;
    currentReadIsPrefetch_ = false;
    if (closing_) { close(); return; }
    if (detailedExportActive_) {
        if (propertiesDialog_ && !propertiesDialog_->isRemoved()) {
            const bool current = result.request == propertiesRequest_;
            if (cacheCurrentRead_ && (wasPrefetch || current) && result.state == ReadState::Available)
                propertiesCache_.insert(result.device.path, new DeviceProperties(result));
            if (!wasPrefetch && current)
                propertiesDialog_->acceptResult(std::move(result));
        }
        if (auto ready = std::exchange(onPropertiesIdle_, {}))
            ready();
        return;
    }
    if (!propertiesDialog_ || propertiesDialog_->isRemoved()) {
        pendingProperties_.reset();
        return;
    }
    if (pendingProperties_) {
        startPropertiesRead(*pendingProperties_, propertiesRequest_);
        pendingProperties_.reset();
        return;
    }
    const bool current = result.request == propertiesRequest_;
    if (cacheCurrentRead_ && (wasPrefetch || current) && result.state == ReadState::Available)
        propertiesCache_.insert(result.device.path, new DeviceProperties(result));
    if (!wasPrefetch && current) {
        propertiesDialog_->acceptResult(std::move(result));
        prefetchAdjacentProperties();
        return;
    }
    startNextPrefetch();
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if ((watched == tree_ || watched == tree_->viewport()) && event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        // Keypad Enter may carry KeypadModifier; other modifiers are not activation.
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
            && (key->modifiers() == Qt::NoModifier || key->modifiers() == Qt::KeypadModifier)) {
            if (!key->isAutoRepeat() && propertiesAction_->isEnabled()) propertiesAction_->trigger();
            return true;
        }
    }
    if (event->type() == QEvent::KeyPress && filterAction_->isChecked()
        && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
        filterAction_->setChecked(false);
        return true;
    }
    return QMainWindow::eventFilter(watched, event);
}
void MainWindow::cancelSearch()
{
    ++searchRequest_; // Reject queued batches from every obsolete request.
    searchPending_ = false;
    searchWorker_.requestInterruption();
}
void MainWindow::applyFilter()
{
    if (closing_) return;
    rememberTree();
    applyFilterToSavedTree();
}

// Model changes already saved the selection and expansion before resetting the tree.
void MainWindow::applyFilterToSavedTree()
{
    filterTimer_.stop();
    cancelSearch();
    if (closing_) return;
    const QString query = filterEdit_->text().trimmed();
    const bool leavingSearch = filter_->active() && query.isEmpty();
    filter_->setQuery(query, deepSearch_->isChecked());
    rebuildPropertiesNavigation();
    searchCollapsed_.clear();
    searchDone_ = searchTotal_ = searchUnavailable_ = 0;
    restoreTree();
    if (leavingSearch && tree_->currentIndex().isValid()) tree_->scrollTo(tree_->currentIndex());
    if (!query.isEmpty() && deepSearch_->isChecked()) {
        searchTotal_ = model_->visibleCount();
        searchPending_ = true;
        if (!searchBusy_ && !busy_) startSearch();
    }
    updateStatus();
}
void MainWindow::startSearch()
{
    if (closing_ || busy_ || !searchPending_ || filterTimer_.isActive()) return;
    searchPending_ = false;
    searchWorker_.setRequest(model_->searchRecords(), filterEdit_->text().trimmed(), searchRevision_, searchRequest_);
    searchBusy_ = true;
    searchWorker_.start();
}
void MainWindow::acceptSearchBatch(const SearchBatch &batch)
{
    Q_ASSERT(QThread::isMainThread());
    if (closing_ || batch.request != searchRequest_ || !filter_->active() || !deepSearch_->isChecked()) return;
    searchDone_ = batch.done;
    searchTotal_ = batch.total;
    searchUnavailable_ = batch.unavailable;
    if (!batch.matches.isEmpty()) {
        QHash<QString, quint64> batchTargets;
        batchTargets.reserve(batch.matches.size());
        for (const SearchMatch &match : batch.matches)
            batchTargets.insert(match.path, match.generation);

        QVector<QModelIndex> newlyMatched;
        std::function<void(const QModelIndex &)> collect = [&](const QModelIndex &parent) {
            for (int row = 0; row < model_->rowCount(parent); ++row) {
                const QModelIndex src = model_->index(row, 0, parent);
                const QString path = src.data(DeviceModel::PathRole).toString();
                if (!path.isEmpty()) {
                    const auto it = batchTargets.constFind(path);
                    if (it != batchTargets.cend()
                        && it.value() == src.data(DeviceModel::GenerationRole).toULongLong()
                        && !filter_->mapFromSource(src).isValid()) {
                        newlyMatched.append(src);
                    }
                }
                collect(src);
            }
        };
        collect({});

        filter_->addMatches(batch.matches);
        rebuildPropertiesNavigation();

        for (const QModelIndex &src : newlyMatched) {
            const QModelIndex proxy = filter_->mapFromSource(src);
            if (!proxy.isValid()) continue;
            QVector<QModelIndex> ancestors;
            for (QModelIndex p = proxy.parent(); p.isValid(); p = p.parent())
                ancestors.append(p);
            bool blockedByCollapsed = false;
            for (qsizetype i = ancestors.size() - 1; i >= 0; --i) {
                const QString key = ancestors.at(i).data(DeviceModel::NodeKeyRole).toString();
                if (searchCollapsed_.contains(key)) {
                    blockedByCollapsed = true;
                    break;
                }
                tree_->setExpanded(ancestors.at(i), true);
            }
            if (!blockedByCollapsed && filter_->hasChildren(proxy)) {
                const QString key = proxy.data(DeviceModel::NodeKeyRole).toString();
                if (!searchCollapsed_.contains(key))
                    tree_->setExpanded(proxy, true);
            }
        }
    }
    updateStatus();
}
void MainWindow::searchFinished()
{
    searchWorker_.wait();
    searchBusy_ = false;
    if (closing_) { close(); return; }
    if (searchPending_) startSearch();
}

void MainWindow::openSystemInformation()
{
    if (closing_) return;
    if (!systemDialog_) {
        // Retain one window-owned dialog, including while hidden, so worker results
        // cannot target a deleted dialog. Opening it again reuses that same snapshot.
        systemDialog_ = new SystemDialog(this);
        connect(systemDialog_, &ReportDialog::refreshRequested, this, &MainWindow::requestSystemInformation);
        requestSystemInformation();
    }
    systemDialog_->show();
    systemDialog_->raise();
    systemDialog_->activateWindow();
}
void MainWindow::requestSystemInformation()
{
    if (closing_ || systemBusy_ || !systemDialog_) return;
    systemBusy_ = true; // Includes queued finished delivery; only one request runs.
    systemDialog_->setBusy(true);
    systemWorker_.start();
}
void MainWindow::acceptSystemInformation()
{
    Q_ASSERT(QThread::isMainThread());
    systemWorker_.wait();
    systemBusy_ = false;
    if (closing_) { close(); return; }
    if (systemDialog_) systemDialog_->acceptResult(systemWorker_.takeResult());
}
