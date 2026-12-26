#include "exportdialog.h"
#include "deviceroles.h"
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
#include <utility>

namespace {
void setOptionHelp(QWidget *widget, const QString &text)
{
    widget->setToolTip(QStringLiteral("<p>%1</p>").arg(text.toHtmlEscaped()));
    widget->setAccessibleDescription(text);
}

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
                                      std::atomic<bool> *cancelFlag, const SystemProperties &redactionContext)
{
    requestId_ = requestId;
    request_ = std::move(request);
    visuals_ = std::move(visuals);
    redact_ = redact;
    redactionContext_ = redactionContext;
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
    result_ = WebReport::collectStandaloneHtml(request_, visuals_, redact_, onProgress, isCancelled,
                                                collectDeviceProperties, redactionContext_);
}

ExportDialog::ExportDialog(ExportHost host, QWidget *parent)
    : QDialog(parent), host_(std::move(host))
{
    const ReportExportOptions defaults;
    setWindowTitle(labels_.title);
    setModal(true);
    setMinimumWidth(460);

    auto *root = new QVBoxLayout(this);

    // 1. Include
    auto *includeBox = new QGroupBox(labels_.includeGroup, this);
    auto *includeLayout = new QVBoxLayout(includeBox);
    systemCheck_ = new QCheckBox(labels_.system, includeBox);
    systemCheck_->setChecked(defaults.includeSystem);
    includeLayout->addWidget(systemCheck_);
    setOptionHelp(systemCheck_, labels_.systemHint);

    QString view = host_.viewLabel;
    view.replace(QLatin1Char('&'), QLatin1String("&&"));
    treeCheck_ = new QCheckBox(view.isEmpty() ? labels_.tree : tr("%1 (%2)").arg(labels_.tree, view), includeBox);
    treeCheck_->setChecked(defaults.includeTree);
    includeLayout->addWidget(treeCheck_);
    if (!host_.searchQuery.isEmpty()) {
        const QString cleanQuery = treeExportLine(host_.searchQuery);
        QString displayQuery = cleanQuery;
        if (displayQuery.size() > 48)
            displayQuery = displayQuery.left(47) + QStringLiteral("…");
        displayQuery.replace(QLatin1Char('&'), QLatin1String("&&"));
        filterCheck_ = new QCheckBox(labels_.filter.arg(displayQuery), includeBox);
        filterCheck_->setChecked(defaults.filtered);
        if (cleanQuery.size() > 48)
            setOptionHelp(filterCheck_, cleanQuery);
        auto *filterRow = new QHBoxLayout;
        filterRow->setContentsMargins(22, 0, 0, 4);
        filterRow->addWidget(filterCheck_);
        includeLayout->addLayout(filterRow);
    }
    root->addWidget(includeBox);

    // 2. Privacy
    auto *privacyBox = new QGroupBox(labels_.privacy, this);
    auto *privacyLayout = new QVBoxLayout(privacyBox);
    redactCheck_ = new QCheckBox(labels_.redact, privacyBox);
    redactCheck_->setChecked(defaults.redactPrivate);
    privacyLayout->addWidget(redactCheck_);
    root->addWidget(privacyBox);

    // 3. Format
    auto *formatBox = new QGroupBox(labels_.format, this);
    auto *formatLayout = new QVBoxLayout(formatBox);
    textRadio_ = new QRadioButton(labels_.text, formatBox);
    htmlRadio_ = new QRadioButton(labels_.html, formatBox);
    (defaults.html ? htmlRadio_ : textRadio_)->setChecked(true);
    formatLayout->addWidget(textRadio_);
    formatLayout->addWidget(htmlRadio_);
    setOptionHelp(htmlRadio_, labels_.htmlHint);

    auto *htmlOptions = new QVBoxLayout;
    htmlOptions->setContentsMargins(22, 0, 0, 0);
    detailsCheck_ = new QCheckBox(labels_.details, formatBox);
    detailsCheck_->setChecked(defaults.detailed);
    setOptionHelp(detailsCheck_, labels_.detailsHint);
    htmlOptions->addWidget(detailsCheck_);
    iconsCheck_ = new QCheckBox(labels_.icons, formatBox);
    iconsCheck_->setChecked(defaults.includeIcons);
    htmlOptions->addWidget(iconsCheck_);
    formatLayout->addLayout(htmlOptions);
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
    connect(htmlRadio_, &QRadioButton::toggled, this, &ExportDialog::updateButtons);
    connect(detailsCheck_, &QCheckBox::toggled, this, &ExportDialog::updateButtons);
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

ReportExportOptions ExportDialog::options() const
{
    ReportExportOptions opts;
    opts.includeSystem = systemCheck_->isChecked();
    opts.includeTree = treeCheck_->isChecked();
    opts.redactPrivate = redactCheck_->isChecked();
    opts.html = htmlRadio_->isChecked();
    opts.detailed = detailsCheck_->isChecked();
    opts.includeIcons = iconsCheck_->isChecked();
    opts.filtered = filterCheck_ && filterCheck_->isChecked();
    opts.normalize();
    return opts;
}

TreeExportSnapshot ExportDialog::captureTree(Collection::Selection *selection) const
{
    if (!pendingOptions_.includeTree || !host_.tree)
        return {};
    const bool filtered = pendingOptions_.filtered;
    return captureTreeExportSnapshot(*host_.tree, host_.viewLabel, filtered ? host_.searchQuery : QString(),
                                     host_.icons8, host_.searchQuery.isEmpty() || filtered,
                                     pendingOptions_.includeIcons, selection);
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
        statusLabel_->setText(labels_.cancelled);
        statusLabel_->show();
        setControlsEnabled(true);
        cancelButton_->setEnabled(true);
        return;
    }

    cancelButton_->setEnabled(false);
    statusLabel_->setText(labels_.cancelling);
    statusLabel_->show();
    if (detailedCollecting_)
        detailedWorker_.requestInterruption();
    if (systemCollecting_)
        systemWorker_.requestInterruption();
}

void ExportDialog::updateButtons()
{
    const bool busy = isBusy();
    const auto opts = options();
    detailsCheck_->setEnabled(!busy && opts.htmlTree());
    iconsCheck_->setEnabled(!busy && opts.htmlTree());
    saveButton_->setEnabled(!busy && opts.valid());
    if (filterCheck_)
        filterCheck_->setEnabled(!busy && opts.includeTree);

    setOptionHelp(redactCheck_, opts.detailed ? labels_.detailedPrivacy : labels_.overviewPrivacy);
}

void ExportDialog::setControlsEnabled(bool enabled)
{
    systemCheck_->setEnabled(enabled);
    treeCheck_->setEnabled(enabled);
    redactCheck_->setEnabled(enabled);
    textRadio_->setEnabled(enabled);
    htmlRadio_->setEnabled(enabled);
    if (enabled) {
        updateButtons();
    } else {
        if (filterCheck_)
            filterCheck_->setEnabled(false);
        detailsCheck_->setEnabled(false);
        iconsCheck_->setEnabled(false);
        saveButton_->setEnabled(false);
    }
}

QString ExportDialog::chooseSavePath(const QString &baseName, const QString &ext,
                                     const QString &filter)
{
    QFileDialog dialog(this, windowTitle());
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
    pendingOptions_ = options();
    if (!pendingOptions_.valid())
        return;
    if (pendingOptions_.detailed)
        startDetailedExport();
    else
        startOverviewExport();
}

void ExportDialog::startOverviewExport()
{
    pendingTree_ = captureTree();
    if (pendingOptions_.includeSystem && systemCapturedAt_.isEmpty()) {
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
    finishOverviewSave();
}

void ExportDialog::startDetailedExport()
{
    const bool includeSystem = pendingOptions_.includeSystem;
    if (!host_.tree) {
        QMessageBox::warning(this, windowTitle(), tr("Could not capture the current device tree."));
        return;
    }
    if (!includeSystem && !treeContainsDevice(*host_.tree, host_.searchQuery.isEmpty() || pendingOptions_.filtered)) {
        QMessageBox::information(
            this, windowTitle(),
            tr("The selected device tree contains no devices to export.\n"
               "Include System Information or adjust the device filter to create a detailed HTML report."));
        return;
    }

    const QString baseName = pendingOptions_.baseName();
    const QString path = chooseSavePath(baseName, QStringLiteral("html"), tr("HTML (*.html)"));
    if (path.isEmpty())
        return;

    // Capture live tree visuals and owned device identities on the GUI thread
    // right after the save destination is chosen.
    Collection::Selection selection;
    auto visuals = captureTree(&selection);
    if (!selection.valid()) {
        QMessageBox::warning(
            this, windowTitle(),
            tr("Could not capture a consistent device selection (the inventory may have changed or exceeded export limits).\n"
               "Try exporting again."));
        return;
    }
    if (!includeSystem && selection.devices().isEmpty()) {
        QMessageBox::information(
            this, windowTitle(),
            tr("The selected device tree contains no devices to export."));
        return;
    }
    selection.includeSystem = includeSystem;

    pendingSelection_ = std::move(selection);
    pendingTree_ = std::move(visuals);
    pendingPath_ = path;
    capturedRevision_ = pendingSelection_.generation;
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
    if (host_.inventoryRevision && host_.inventoryRevision() != capturedRevision_) {
        if (host_.releasePropertiesWorker)
            host_.releasePropertiesWorker();
        progressBar_->hide();
        statusLabel_->hide();
        setControlsEnabled(true);
        QMessageBox::information(
            this, windowTitle(),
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
                               pendingOptions_.redactPrivate, &detailedCancelFlag_, systemSnapshot_);
    detailedWorker_.start();
}

void ExportDialog::onInventoryChanged(quint64 revision)
{
    if (revision == capturedRevision_)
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
        // The inventory observer runs synchronously inside MainWindow::acceptInventory().
        auto *notice = new QMessageBox(QMessageBox::Information, windowTitle(),
            tr("The device inventory changed before collection started.\nTry exporting again."),
            QMessageBox::Ok, this);
        notice->setAttribute(Qt::WA_DeleteOnClose);
        notice->open();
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
        || (host_.inventoryRevision
            && host_.inventoryRevision() != capturedRevision_)) {
        inventoryChanged_ = false;
        cancelRequested_ = false;
        statusLabel_->hide();
        setControlsEnabled(true);
        QMessageBox::information(
            this, windowTitle(),
            tr("The device inventory changed during export, so the report was not saved.\n"
               "Try exporting again."));
        return;
    }
    if (cancelRequested_ || result.collection.status == Collection::Status::Cancelled) {
        cancelRequested_ = false;
        statusLabel_->setText(labels_.cancelled);
        statusLabel_->show();
        setControlsEnabled(true);
        return;
    }
    if (result.collection.status != Collection::Status::Complete || result.html.isEmpty()) {
        statusLabel_->hide();
        setControlsEnabled(true);
        const QString reason = WebReport::collectionFailureMessage(
            result.collection.status, WebReport::CollectionPurpose::Export);
        QMessageBox::warning(this, windowTitle(), reason);
        return;
    }

    QSaveFile file(pendingPath_);
    if (!file.open(QIODevice::WriteOnly) || file.write(result.html) != result.html.size() || !file.commit()) {
        statusLabel_->hide();
        setControlsEnabled(true);
        QMessageBox::warning(this, windowTitle(),
                             tr("Could not save %1:\n%2").arg(pendingPath_, file.errorString()));
        return;
    }

    if (result.collection.failed > 0) {
        const int deviceTotal = static_cast<int>(pendingSelection_.devices().size());
        QMessageBox::information(
            this, windowTitle(),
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
        statusLabel_->setText(labels_.cancelled);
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
    finishOverviewSave();
}

void ExportDialog::finishOverviewSave()
{
    const auto &opts = pendingOptions_;
    const QString ext = opts.html ? QStringLiteral("html") : QStringLiteral("txt");
    const QString filter = opts.html ? tr("HTML (*.html)") : tr("Plain text (*.txt)");
    const QString baseName = opts.baseName();

    const QString path = chooseSavePath(baseName, ext, filter);
    if (path.isEmpty())
        return;

    ReportExportData data;
    data.capturedAt = opts.includeTree ? pendingTree_.capturedAt : systemCapturedAt_;
    data.appVersion = QCoreApplication::applicationVersion();
    if (opts.includeSystem || opts.redactPrivate) data.system = systemSnapshot_;
    if (opts.includeTree) data.tree = pendingTree_;

    const QByteArray output = opts.html ? buildReportHtml(data, opts) : buildReportText(data, opts);
    if (output.isEmpty()) {
        QMessageBox::warning(this, windowTitle(), tr("Could not generate export report."));
        return;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(output) != output.size() || !file.commit()) {
        QMessageBox::warning(this, windowTitle(),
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
