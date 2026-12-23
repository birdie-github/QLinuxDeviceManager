#pragma once

#include "collectors/system/systemproperties.h"
#include "receivers/export/treesnapshot.h"
#include <QDialog>
#include <QString>

class QCheckBox;
class QLabel;
class QPushButton;
class QRadioButton;
class QTreeView;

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
