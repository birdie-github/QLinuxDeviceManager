#include "exportdialog.h"
#include "receivers/export/reportexport.h"
#include "treeexport.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QTreeView>
#include <QVBoxLayout>
#include <unistd.h>

ExportDialog::ExportDialog(QTreeView *tree, const QString &viewLabel, const QString &searchQuery,
                           bool icons8, QWidget *parent)
    : QDialog(parent), tree_(tree), viewLabel_(viewLabel), searchQuery_(searchQuery), icons8_(icons8)
{
    setWindowTitle(tr("Export Report"));
    setModal(true);
    setMinimumWidth(420);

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
    if (!searchQuery_.isEmpty()) {
        const QString cleanQuery = treeExportLine(searchQuery_);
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
    privacyLayout->addWidget(makeHint(
        tr("Masks hostname, serial numbers, UUIDs, MAC addresses, and private MOK certificates"),
        privacyBox));
    root->addWidget(privacyBox);

    // 3. Format
    auto *formatBox = new QGroupBox(tr("Format"), this);
    auto *formatLayout = new QVBoxLayout(formatBox);
    textRadio_ = new QRadioButton(tr("Plain text (.txt)"), formatBox);
    htmlRadio_ = new QRadioButton(tr("HTML (.html)"), formatBox);
    textRadio_->setChecked(true);
    formatLayout->addWidget(textRadio_);
    formatLayout->addWidget(htmlRadio_);
    root->addWidget(formatBox);

    statusLabel_ = new QLabel(this);
    statusLabel_->hide();
    root->addWidget(statusLabel_);

    auto *buttons = new QDialogButtonBox(this);
    cancelButton_ = buttons->addButton(QDialogButtonBox::Cancel);
    saveButton_ = buttons->addButton(tr("Save As…"), QDialogButtonBox::AcceptRole);
    saveButton_->setDefault(true);
    root->addWidget(buttons);

    connect(systemCheck_, &QCheckBox::toggled, this, &ExportDialog::updateButtons);
    connect(treeCheck_, &QCheckBox::toggled, this, &ExportDialog::updateButtons);
    if (filterCheck_)
        connect(filterCheck_, &QCheckBox::toggled, this, &ExportDialog::updateButtons);
    connect(cancelButton_, &QPushButton::clicked, this, &QDialog::reject);
    connect(saveButton_, &QPushButton::clicked, this, &ExportDialog::startExport);
    connect(&systemWorker_, &QThread::finished, this, &ExportDialog::onSystemCollected, Qt::QueuedConnection);

    updateButtons();
}

ExportDialog::~ExportDialog()
{
    if (systemWorker_.isRunning()) {
        systemWorker_.requestInterruption();
        systemWorker_.wait();
    }
}

void ExportDialog::updateButtons()
{
    const bool anySelected = systemCheck_->isChecked() || treeCheck_->isChecked();
    saveButton_->setEnabled(!collecting_ && anySelected);
    if (filterCheck_)
        filterCheck_->setEnabled(!collecting_ && treeCheck_->isChecked());
    if (treeHintLabel_) {
        const bool filtered = filterCheck_ && filterCheck_->isChecked();
        treeHintLabel_->setText(filtered
                                    ? tr("Current view: %1 · Filtered").arg(viewLabel_)
                                    : tr("Current view: %1").arg(viewLabel_));
    }
}

void ExportDialog::setControlsEnabled(bool enabled)
{
    systemCheck_->setEnabled(enabled);
    treeCheck_->setEnabled(enabled);
    if (filterCheck_)
        filterCheck_->setEnabled(enabled && treeCheck_->isChecked());
    redactCheck_->setEnabled(enabled);
    textRadio_->setEnabled(enabled);
    htmlRadio_->setEnabled(enabled);
    saveButton_->setEnabled(enabled && (systemCheck_->isChecked() || treeCheck_->isChecked()));
}

void ExportDialog::startExport()
{
    if (collecting_) return;
    if (treeCheck_->isChecked() && tree_) {
        const bool hasFilter = !searchQuery_.isEmpty();
        const bool applyFilter = !hasFilter || (filterCheck_ && filterCheck_->isChecked());
        const QString exportQuery = (hasFilter && applyFilter) ? searchQuery_ : QString();
        const bool includeIcons = htmlRadio_->isChecked();
        pendingTree_ = captureTreeExportSnapshot(*tree_, viewLabel_, exportQuery, icons8_, applyFilter, includeIcons);
    } else {
        pendingTree_ = {};
    }

    if (systemCheck_->isChecked() && systemCapturedAt_.isEmpty()) {
        collecting_ = true;
        setControlsEnabled(false);
        statusLabel_->setText(tr("Collecting system information…"));
        statusLabel_->show();
        systemWorker_.start();
        return;
    }
    finishSave();
}

void ExportDialog::onSystemCollected()
{
    systemWorker_.wait();
    collecting_ = false;
    if (!isVisible())
        return;
    systemSnapshot_ = systemWorker_.takeResult();
    systemCapturedAt_ = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    statusLabel_->hide();
    setControlsEnabled(true);
    finishSave();
}

void ExportDialog::finishSave()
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

    QFileDialog dialog(this, tr("Export Report"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setOption(QFileDialog::DontConfirmOverwrite, false);
    dialog.setNameFilter(filter);
    dialog.setDefaultSuffix(ext);
    dialog.selectFile(baseName + QLatin1Char('.') + ext);

    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty())
        return;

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
            return;
    }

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

void runExportDialog(QWidget *parent, QTreeView *tree, const QString &viewLabel,
                     const QString &searchQuery, bool icons8)
{
    ExportDialog dialog(tree, viewLabel, searchQuery, icons8, parent);
    dialog.exec();
}
