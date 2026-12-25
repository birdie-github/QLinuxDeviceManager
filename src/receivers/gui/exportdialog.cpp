#include "exportdialog.h"
#include "deviceroles.h"
#include "receivers/reportexport.h"
#include "treeexport.h"

#include <QAbstractItemModel>
#include <QAbstractProxyModel>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QTreeView>
#include <QVBoxLayout>
#include <QVector>
#include <unistd.h>
#include <utility>

namespace {
bool treeContainsDevice(const QTreeView &tree, bool applyFilter)
{
    const auto *viewModel = tree.model();
    const auto *proxy = !applyFilter ? qobject_cast<const QAbstractProxyModel *>(viewModel) : nullptr;
    const bool bypassProxy = proxy && proxy->sourceModel();
    const QAbstractItemModel *model = bypassProxy ? proxy->sourceModel() : viewModel;
    if (!model)
        return false;

    struct Level { QModelIndex parent; int next = 0; };
    const QModelIndex root = bypassProxy ? proxy->mapToSource(tree.rootIndex()) : tree.rootIndex();
    QVector<Level> stack{{root, 0}};
    while (!stack.isEmpty()) {
        auto &level = stack.last();
        if (level.next >= model->rowCount(level.parent)) {
            stack.removeLast();
            continue;
        }
        const QModelIndex index = model->index(level.next++, 0, level.parent);
        const bool resource = index.data(DeviceRoles::ResourceRole).toBool();
        if (index.data(resource ? DeviceRoles::OwnerPathRole : DeviceRoles::PathRole).isValid())
            return true;
        if (model->rowCount(index) > 0)
            stack.append({index, 0});
    }
    return false;
}
} // namespace

void DetailedExportWorker::setRequest(quint64 requestId, Collection::Request request,
                                      TreeExportSnapshot visuals, bool redact,
                                      std::atomic<bool> *cancelFlag)
{
    requestId_ = requestId;
    request_ = std::move(request);
    visuals_ = std::move(visuals);
    redact_ = redact;
    cancelFlag_ = cancelFlag;
    result_ = {};
}

WebReport::StandaloneExportResult DetailedExportWorker::takeResult()
{
    return std::exchange(result_, {});
}

void DetailedExportWorker::run()
{
    const auto onProgress = [this](int completed, int total, const Device *device) {
        if (isInterruptionRequested() || (cancelFlag_ && cancelFlag_->load(std::memory_order_relaxed)))
            return false;
        QString label;
        if (device)
            label = treeExportLine(device->name.isEmpty() ? device->path : device->name);
        emit progressChanged(requestId_, completed, total, label);
        return true;
    };
    const auto isCancelled = [this] {
        return isInterruptionRequested()
            || (cancelFlag_ && cancelFlag_->load(std::memory_order_relaxed));
    };
    result_ = WebReport::collectStandaloneHtml(request_, visuals_, redact_, onProgress, isCancelled);
}

ExportDialog::ExportDialog(ExportHost host, QWidget *parent)
    : QDialog(parent), host_(std::move(host))
{
    setWindowTitle(tr("Export Report"));
    setModal(true);
    setMinimumWidth(460);

    auto *root = new QVBoxLayout(this);

    const auto makeHint = [&](const QString &text, QWidget *owner) {
        auto *lbl = new QLabel(text, owner);
        lbl->setWordWrap(true);
        QPalette pal = lbl->palette();
        pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
        lbl->setPalette(pal);
        lbl->setContentsMargins(22, 0, 0, 4);
        return lbl;
    };

    // 1. Include
    auto *includeBox = new QGroupBox(tr("Include"), this);
    auto *includeLayout = new QVBoxLayout(includeBox);
    systemCheck_ = new QCheckBox(tr("System Information"), includeBox);
    systemCheck_->setChecked(true);
    includeLayout->addWidget(systemCheck_);
    const QString sysHint = geteuid() == 0
        ? tr("OS, motherboard, processor, power & clocks, RAM, and DMI")
        : tr("OS, motherboard, processor, power & clocks, and RAM");
    includeLayout->addWidget(makeHint(sysHint, includeBox));

    treeCheck_ = new QCheckBox(tr("Device Tree"), includeBox);
    treeCheck_->setChecked(true);
    includeLayout->addWidget(treeCheck_);
    treeHintLabel_ = makeHint({}, includeBox);
    includeLayout->addWidget(treeHintLabel_);
    if (!host_.searchQuery.isEmpty()) {
        const QString cleanQuery = treeExportLine(host_.searchQuery);
        QString displayQuery = cleanQuery;
        if (displayQuery.size() > 48)
            displayQuery = displayQuery.left(47) + QStringLiteral("…");
        displayQuery.replace(QLatin1Char('&'), QLatin1String("&&"));
        filterCheck_ = new QCheckBox(
            tr("Export filtered device tree (\"%1\")").arg(displayQuery), includeBox);
        filterCheck_->setChecked(false);
        if (cleanQuery.size() > 48)
            filterCheck_->setToolTip(cleanQuery);
        auto *filterRow = new QHBoxLayout;
        filterRow->setContentsMargins(22, 0, 0, 4);
        filterRow->addWidget(filterCheck_);
        includeLayout->addLayout(filterRow);
    }
    root->addWidget(includeBox);

    // 2. Privacy
    auto *privacyBox = new QGroupBox(tr("Privacy"), this);
    auto *privacyLayout = new QVBoxLayout(privacyBox);
    redactCheck_ = new QCheckBox(tr("Redact private information"), privacyBox);
    redactCheck_->setChecked(true);
    privacyLayout->addWidget(redactCheck_);
    privacyHintLabel_ = makeHint({}, privacyBox);
    privacyLayout->addWidget(privacyHintLabel_);
    root->addWidget(privacyBox);

    // 3. Format
    auto *formatBox = new QGroupBox(tr("Format"), this);
    auto *formatLayout = new QVBoxLayout(formatBox);
    textRadio_ = new QRadioButton(tr("Plain text (.txt)"), formatBox);
    htmlRadio_ = new QRadioButton(tr("Compact HTML (.html)"), formatBox);
    detailedHtmlRadio_ = new QRadioButton(tr("Detailed HTML (.html)"), formatBox);
    textRadio_->setChecked(true);
    formatLayout->addWidget(textRadio_);
    formatLayout->addWidget(htmlRadio_);
    formatLayout->addWidget(makeHint(
        tr("Self-contained overview with collapsible tree; readable without JavaScript and does not query device properties"),
        formatBox));
    formatLayout->addWidget(detailedHtmlRadio_);
    formatLayout->addWidget(makeHint(
        tr("Interactive offline hardware browser with full device tabs and printable view. Queries passive properties for each included device (may take longer and produce a larger file). Requires JavaScript; excludes Events, raw UEFI values, and active tests."),
        formatBox));

    iconsCheck_ = new QCheckBox(tr("Embed device tree icons"), formatBox);
    iconsCheck_->setChecked(true);
    auto *iconsRow = new QHBoxLayout;
    iconsRow->setContentsMargins(22, 4, 0, 0);
    iconsRow->addWidget(iconsCheck_);
    formatLayout->addLayout(iconsRow);
    root->addWidget(formatBox);

    statusLabel_ = new QLabel(this);
    statusLabel_->setWordWrap(true);
    statusLabel_->hide();
    root->addWidget(statusLabel_);

    progressBar_ = new QProgressBar(this);
    progressBar_->setTextVisible(false);
    progressBar_->hide();
    root->addWidget(progressBar_);

    auto *buttons = new QDialogButtonBox(this);
    cancelButton_ = buttons->addButton(QDialogButtonBox::Cancel);
    saveButton_ = buttons->addButton(tr("Save As…"), QDialogButtonBox::AcceptRole);
    saveButton_->setDefault(true);
    root->addWidget(buttons);

    connect(systemCheck_, &QCheckBox::toggled, this, &ExportDialog::updateButtons);
    connect(treeCheck_, &QCheckBox::toggled, this, &ExportDialog::updateButtons);
    if (filterCheck_)
        connect(filterCheck_, &QCheckBox::toggled, this, &ExportDialog::updateButtons);
    connect(textRadio_, &QRadioButton::toggled, this, &ExportDialog::updateButtons);
    connect(htmlRadio_, &QRadioButton::toggled, this, &ExportDialog::updateButtons);
    connect(detailedHtmlRadio_, &QRadioButton::toggled, this, &ExportDialog::updateButtons);
    connect(cancelButton_, &QPushButton::clicked, this, &ExportDialog::reject);
    connect(saveButton_, &QPushButton::clicked, this, &ExportDialog::startExport);
    connect(&systemWorker_, &QThread::finished, this, &ExportDialog::onSystemCollected, Qt::QueuedConnection);
    connect(&detailedWorker_, &DetailedExportWorker::progressChanged, this,
            &ExportDialog::onDetailedProgress, Qt::QueuedConnection);
    connect(&detailedWorker_, &QThread::finished, this, &ExportDialog::onDetailedFinished, Qt::QueuedConnection);

    if (host_.setInventoryObserver) {
        host_.setInventoryObserver([this](quint64 revision) { onInventoryChanged(revision); });
    }

    updateButtons();
}

ExportDialog::~ExportDialog()
{
    if (host_.setInventoryObserver)
        host_.setInventoryObserver({});
    detailedCancelFlag_.store(true, std::memory_order_relaxed);
    const bool needRelease = detailedWaiting_ || detailedCollecting_ || detailedWorker_.isRunning();
    detailedWaiting_ = false;
    detailedCollecting_ = false;
    ++detailedRequestId_;
    if (detailedWorker_.isRunning()) {
        detailedWorker_.requestInterruption();
        detailedWorker_.wait();
    }
    if (needRelease && host_.releasePropertiesWorker)
        host_.releasePropertiesWorker();
    if (systemWorker_.isRunning()) {
        systemWorker_.requestInterruption();
        systemWorker_.wait();
    }
}

bool ExportDialog::isBusy() const
{
    return systemCollecting_ || detailedWaiting_ || detailedCollecting_;
}

bool ExportDialog::selectedTreeHasDevices() const
{
    if (!host_.tree)
        return false;
    const bool hasFilter = !host_.searchQuery.isEmpty();
    const bool applyFilter = !hasFilter || (filterCheck_ && filterCheck_->isChecked());
    return treeContainsDevice(*host_.tree, applyFilter);
}

void ExportDialog::reject()
{
    if (isBusy()) {
        cancelActiveExport(false);
        return;
    }
    QDialog::reject();
}

void ExportDialog::closeEvent(QCloseEvent *event)
{
    if (isBusy()) {
        cancelActiveExport(true);
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

void ExportDialog::cancelActiveExport(bool closeOnFinish)
{
    if (closeOnFinish)
        closeOnFinish_ = true;
    cancelRequested_ = true;
    detailedCancelFlag_.store(true, std::memory_order_relaxed);

    if (detailedWaiting_) {
        detailedWaiting_ = false;
        ++detailedRequestId_;
        if (host_.releasePropertiesWorker)
            host_.releasePropertiesWorker();
        pendingSelection_ = {};
        pendingTree_ = {};
        pendingPath_.clear();
        progressBar_->hide();
        cancelRequested_ = false;
        if (closeOnFinish_) {
            QDialog::reject();
            return;
        }
        statusLabel_->setText(tr("Export cancelled."));
        statusLabel_->show();
        setControlsEnabled(true);
        cancelButton_->setEnabled(true);
        return;
    }

    cancelButton_->setEnabled(false);
    statusLabel_->setText(tr("Cancelling…"));
    statusLabel_->show();
    if (detailedCollecting_)
        detailedWorker_.requestInterruption();
    if (systemCollecting_)
        systemWorker_.requestInterruption();
}

void ExportDialog::updateButtons()
{
    const bool busy = isBusy();
    const bool anySelected = systemCheck_->isChecked() || treeCheck_->isChecked();
    const bool detailed = detailedHtmlRadio_->isChecked();
    const bool htmlFormat = htmlRadio_->isChecked() || detailed;
    saveButton_->setEnabled(!busy && anySelected);
    if (filterCheck_)
        filterCheck_->setEnabled(!busy && treeCheck_->isChecked());
    if (iconsCheck_)
        iconsCheck_->setEnabled(!busy && htmlFormat && treeCheck_->isChecked());
    if (treeHintLabel_) {
        const bool filtered = filterCheck_ && filterCheck_->isChecked();
        QString hint = filtered
            ? tr("Current view: %1 · Filtered").arg(host_.viewLabel)
            : tr("Current view: %1").arg(host_.viewLabel);
        if (detailed && treeCheck_->isChecked())
            hint += tr(" · Includes passive device properties");
        treeHintLabel_->setText(hint);
    }
    if (privacyHintLabel_) {
        privacyHintLabel_->setText(detailed
            ? tr("Masks computer and device names, serials, UUIDs, network/Bluetooth identities, mounts, paths, and private MOK certificates. Raw UEFI values, Events, and active tests are never exported.")
            : tr("Masks hostname, serial numbers, UUIDs, MAC addresses, and private MOK certificates"));
    }
}

void ExportDialog::setControlsEnabled(bool enabled)
{
    systemCheck_->setEnabled(enabled);
    treeCheck_->setEnabled(enabled);
    redactCheck_->setEnabled(enabled);
    textRadio_->setEnabled(enabled);
    htmlRadio_->setEnabled(enabled);
    detailedHtmlRadio_->setEnabled(enabled);
    if (enabled) {
        updateButtons();
    } else {
        if (filterCheck_)
            filterCheck_->setEnabled(false);
        if (iconsCheck_)
            iconsCheck_->setEnabled(false);
        saveButton_->setEnabled(false);
    }
}

QString ExportDialog::chooseSavePath(const QString &baseName, const QString &ext,
                                     const QString &filter)
{
    QFileDialog dialog(this, tr("Export Report"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setOption(QFileDialog::DontConfirmOverwrite, false);
    dialog.setNameFilter(filter);
    dialog.setDefaultSuffix(ext);
    dialog.selectFile(baseName + QLatin1Char('.') + ext);

    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty())
        return {};

    QString path = dialog.selectedFiles().first();
    const bool addedSuffix = QFileInfo(path).suffix().isEmpty();
    if (addedSuffix)
        path += QLatin1Char('.') + ext;

    // If the native dialog did not include the appended suffix when checking for
    // an existing file, confirm overwrite explicitly before replacing it.
    if (addedSuffix && QFileInfo::exists(path)) {
        const auto reply = QMessageBox::question(
            this, tr("Overwrite File"),
            tr("%1 already exists.\nDo you want to replace it?").arg(QFileInfo(path).fileName()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (reply != QMessageBox::Yes)
            return {};
    }
    return path;
}

void ExportDialog::startExport()
{
    if (isBusy())
        return;
    if (!systemCheck_->isChecked() && !treeCheck_->isChecked())
        return;
    if (detailedHtmlRadio_->isChecked())
        startDetailedExport();
    else
        startCompactExport();
}

void ExportDialog::startCompactExport()
{
    if (treeCheck_->isChecked() && host_.tree) {
        const bool hasFilter = !host_.searchQuery.isEmpty();
        const bool applyFilter = !hasFilter || (filterCheck_ && filterCheck_->isChecked());
        const QString exportQuery = (hasFilter && applyFilter) ? host_.searchQuery : QString();
        const bool includeIcons = htmlRadio_->isChecked() && iconsCheck_->isChecked();
        pendingTree_ = captureTreeExportSnapshot(*host_.tree, host_.viewLabel, exportQuery,
                                                 host_.icons8, applyFilter, includeIcons);
    } else {
        pendingTree_ = {};
    }

    if (systemCheck_->isChecked() && systemCapturedAt_.isEmpty()) {
        systemCollecting_ = true;
        cancelRequested_ = false;
        closeOnFinish_ = false;
        setControlsEnabled(false);
        statusLabel_->setText(tr("Collecting system information…"));
        statusLabel_->show();
        progressBar_->setRange(0, 0);
        progressBar_->show();
        systemWorker_.start();
        return;
    }
    finishCompactSave();
}

void ExportDialog::startDetailedExport()
{
    const bool includeSystem = systemCheck_->isChecked();
    const bool includeTree = treeCheck_->isChecked();
    if (includeTree && !includeSystem && !selectedTreeHasDevices()) {
        QMessageBox::information(
            this, tr("Export Report"),
            tr("The selected device tree contains no devices to export.\n"
               "Include System Information or adjust the device filter to create a detailed HTML report."));
        return;
    }

    const QString baseName = (includeSystem && includeTree)
        ? QStringLiteral("hardware-report")
        : includeSystem
            ? QStringLiteral("system-information-detailed")
            : QStringLiteral("device-report");
    const QString path = chooseSavePath(baseName, QStringLiteral("html"), tr("HTML (*.html)"));
    if (path.isEmpty())
        return;

    // Capture live tree visuals and owned device identities on the GUI thread
    // right after the save destination is chosen.
    Collection::Selection selection;
    TreeExportSnapshot visuals;
    if (includeTree) {
        if (!host_.tree) {
            QMessageBox::warning(this, tr("Export Report"),
                                 tr("Could not capture the current device tree."));
            return;
        }
        const bool hasFilter = !host_.searchQuery.isEmpty();
        const bool applyFilter = !hasFilter || (filterCheck_ && filterCheck_->isChecked());
        const QString exportQuery = (hasFilter && applyFilter) ? host_.searchQuery : QString();
        const bool includeIcons = iconsCheck_->isChecked();
        visuals = captureTreeExportSnapshot(*host_.tree, host_.viewLabel, exportQuery,
                                            host_.icons8, applyFilter, includeIcons, &selection);
        if (!selection.valid()) {
            QMessageBox::warning(
                this, tr("Export Report"),
                tr("Could not capture a consistent device selection (the inventory may have changed or exceeded export limits).\n"
                   "Try exporting again."));
            return;
        }
        if (!includeSystem && selection.devices().isEmpty()) {
            QMessageBox::information(
                this, tr("Export Report"),
                tr("The selected device tree contains no devices to export."));
            return;
        }
    }
    selection.includeSystem = includeSystem;

    pendingSelection_ = std::move(selection);
    pendingTree_ = std::move(visuals);
    pendingPath_ = path;
    pendingHasTree_ = includeTree;
    pendingRedact_ = redactCheck_->isChecked();
    capturedRevision_ = includeTree ? pendingSelection_.generation
                                    : (host_.inventoryRevision ? host_.inventoryRevision() : 0);
    cancelRequested_ = false;
    inventoryChanged_ = false;
    closeOnFinish_ = false;
    detailedCancelFlag_.store(false, std::memory_order_relaxed);
    const quint64 requestId = ++detailedRequestId_;

    setControlsEnabled(false);
    cancelButton_->setEnabled(true);
    progressBar_->setRange(0, 0);
    progressBar_->show();

    if (host_.acquirePropertiesWorker) {
        detailedWaiting_ = true;
        statusLabel_->setText(tr("Waiting for active property read…"));
        statusLabel_->show();
        const bool acquired = host_.acquirePropertiesWorker([this, requestId] {
            if (!detailedWaiting_ || requestId != detailedRequestId_)
                return;
            detailedWaiting_ = false;
            launchDetailedWorker(requestId);
        });
        if (!acquired) {
            detailedWaiting_ = false;
            progressBar_->hide();
            statusLabel_->hide();
            setControlsEnabled(true);
            return;
        }
        return;
    }

    launchDetailedWorker(requestId);
}

void ExportDialog::launchDetailedWorker(quint64 requestId)
{
    if (requestId != detailedRequestId_ || cancelRequested_)
        return;
    if (pendingHasTree_ && host_.inventoryRevision && host_.inventoryRevision() != capturedRevision_) {
        if (host_.releasePropertiesWorker)
            host_.releasePropertiesWorker();
        progressBar_->hide();
        statusLabel_->hide();
        setControlsEnabled(true);
        QMessageBox::information(
            this, tr("Export Report"),
            tr("The device inventory changed before collection started.\nTry exporting again."));
        return;
    }

    Collection::Request request;
    request.selection = pendingSelection_;
    const int total = static_cast<int>(request.selection.devices().size())
                    + int(request.selection.includeSystem);
    detailedCollecting_ = true;
    statusLabel_->setText(request.selection.includeSystem
                              ? tr("Collecting system information…")
                              : tr("Collecting device properties…"));
    statusLabel_->show();
    if (total > 0) {
        progressBar_->setRange(0, total);
        progressBar_->setValue(0);
    } else {
        progressBar_->setRange(0, 0);
    }
    detailedWorker_.setRequest(requestId, std::move(request), pendingTree_,
                               pendingRedact_, &detailedCancelFlag_);
    detailedWorker_.start();
}

void ExportDialog::onInventoryChanged(quint64 revision)
{
    if (!pendingHasTree_ || revision == capturedRevision_)
        return;
    if (detailedWaiting_) {
        detailedWaiting_ = false;
        ++detailedRequestId_;
        if (host_.releasePropertiesWorker)
            host_.releasePropertiesWorker();
        pendingSelection_ = {};
        pendingTree_ = {};
        pendingPath_.clear();
        progressBar_->hide();
        statusLabel_->hide();
        setControlsEnabled(true);
        QMessageBox::information(
            this, tr("Export Report"),
            tr("The device inventory changed before collection started.\nTry exporting again."));
        return;
    }
    if (detailedCollecting_ && !inventoryChanged_) {
        inventoryChanged_ = true;
        detailedCancelFlag_.store(true, std::memory_order_relaxed);
        detailedWorker_.requestInterruption();
        statusLabel_->setText(tr("Inventory changed — stopping export…"));
        statusLabel_->show();
    }
}

void ExportDialog::onDetailedProgress(quint64 requestId, int completed, int total,
                                      const QString &itemLabel)
{
    if (!detailedCollecting_ || requestId != detailedRequestId_
        || cancelRequested_ || inventoryChanged_)
        return;
    if (total > 0) {
        progressBar_->setRange(0, total);
        progressBar_->setValue(completed);
    }
    if (itemLabel.isEmpty()) {
        statusLabel_->setText(tr("Collecting system information…"));
    } else {
        QString shown = itemLabel;
        if (shown.size() > 64)
            shown = shown.left(63) + QStringLiteral("…");
        statusLabel_->setText(tr("Collecting %1 of %2: %3")
                                  .arg(completed + 1).arg(total).arg(shown));
    }
}

void ExportDialog::onDetailedFinished()
{
    detailedWorker_.wait();
    detailedCollecting_ = false;
    const quint64 finishedRequest = detailedWorker_.requestId();
    auto result = detailedWorker_.takeResult();
    if (host_.releasePropertiesWorker)
        host_.releasePropertiesWorker();

    progressBar_->hide();
    cancelButton_->setEnabled(true);

    if (closeOnFinish_) {
        QDialog::reject();
        return;
    }
    if (finishedRequest != detailedRequestId_) {
        setControlsEnabled(true);
        return;
    }
    if (inventoryChanged_
        || (pendingHasTree_ && host_.inventoryRevision
            && host_.inventoryRevision() != capturedRevision_)) {
        inventoryChanged_ = false;
        cancelRequested_ = false;
        statusLabel_->hide();
        setControlsEnabled(true);
        QMessageBox::information(
            this, tr("Export Report"),
            tr("The device inventory changed during export, so the report was not saved.\n"
               "Try exporting again."));
        return;
    }
    if (cancelRequested_ || result.collection.status == Collection::Status::Cancelled) {
        cancelRequested_ = false;
        statusLabel_->setText(tr("Export cancelled."));
        statusLabel_->show();
        setControlsEnabled(true);
        return;
    }
    if (result.collection.status != Collection::Status::Complete || result.html.isEmpty()) {
        statusLabel_->hide();
        setControlsEnabled(true);
        QString reason;
        switch (result.collection.status) {
        case Collection::Status::LimitExceeded:
            reason = tr("The export exceeded the device count or time limit.");
            break;
        case Collection::Status::CredentialsChanged:
            reason = tr("Effective user credentials changed during collection.");
            break;
        case Collection::Status::InvalidSelection:
            reason = tr("The captured device selection is no longer valid.");
            break;
        case Collection::Status::OutputFailed:
        case Collection::Status::Complete:
        case Collection::Status::Cancelled:
            reason = tr("Could not package the detailed HTML report.");
            break;
        }
        QMessageBox::warning(this, tr("Export Report"), reason);
        return;
    }

    QSaveFile file(pendingPath_);
    if (!file.open(QIODevice::WriteOnly) || file.write(result.html) != result.html.size() || !file.commit()) {
        statusLabel_->hide();
        setControlsEnabled(true);
        QMessageBox::warning(this, tr("Export Report"),
                             tr("Could not save %1:\n%2").arg(pendingPath_, file.errorString()));
        return;
    }

    if (result.collection.failed > 0) {
        const int deviceTotal = static_cast<int>(pendingSelection_.devices().size());
        QMessageBox::information(
            this, tr("Export Report"),
            tr("Saved detailed HTML report to %1.\n\n"
               "%2 of %3 devices could not be read (removed, replaced, or inaccessible) "
               "and are marked unavailable in the report.")
                .arg(QFileInfo(pendingPath_).fileName())
                .arg(result.collection.failed)
                .arg(deviceTotal));
    }
    accept();
}

void ExportDialog::onSystemCollected()
{
    systemWorker_.wait();
    systemCollecting_ = false;
    progressBar_->hide();
    cancelButton_->setEnabled(true);
    if (closeOnFinish_) {
        QDialog::reject();
        return;
    }
    if (cancelRequested_) {
        cancelRequested_ = false;
        statusLabel_->setText(tr("Export cancelled."));
        statusLabel_->show();
        setControlsEnabled(true);
        return;
    }
    if (!isVisible())
        return;
    systemSnapshot_ = systemWorker_.takeResult();
    systemCapturedAt_ = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    statusLabel_->hide();
    setControlsEnabled(true);
    finishCompactSave();
}

void ExportDialog::finishCompactSave()
{
    ReportExportOptions opts;
    opts.includeSystem = systemCheck_->isChecked();
    opts.includeTree = treeCheck_->isChecked();
    opts.redactPrivate = redactCheck_->isChecked();
    opts.html = htmlRadio_->isChecked();

    const QString ext = opts.html ? QStringLiteral("html") : QStringLiteral("txt");
    const QString filter = opts.html ? tr("HTML (*.html)") : tr("Plain text (*.txt)");
    const QString baseName = (opts.includeSystem && opts.includeTree)
        ? QStringLiteral("system-report")
        : opts.includeSystem
            ? QStringLiteral("system-information")
            : QStringLiteral("device-tree");

    const QString path = chooseSavePath(baseName, ext, filter);
    if (path.isEmpty())
        return;

    ReportExportData data;
    data.capturedAt = opts.includeTree ? pendingTree_.capturedAt : systemCapturedAt_;
    data.appVersion = QCoreApplication::applicationVersion();
    if (opts.includeSystem) data.system = systemSnapshot_;
    if (opts.includeTree) data.tree = pendingTree_;

    const QByteArray output = opts.html ? buildReportHtml(data, opts) : buildReportText(data, opts);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(output) != output.size() || !file.commit()) {
        QMessageBox::warning(this, tr("Export Report"),
                             tr("Could not save %1:\n%2").arg(path, file.errorString()));
        return;
    }
    accept();
}

void runExportDialog(QWidget *parent, ExportHost host)
{
    ExportDialog dialog(std::move(host), parent);
    dialog.exec();
}
