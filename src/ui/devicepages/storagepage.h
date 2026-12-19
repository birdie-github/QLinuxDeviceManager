#pragma once

#include "storagepresentation.h"
#include <QCoreApplication>
#include <QWidget>

class QLabel;
class QVBoxLayout;

// Owns rendered grouped overview fields and copy text; no borrowed snapshot state.
class StoragePage final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(PropertiesDialog)
public:
    explicit StoragePage(QWidget *parent = nullptr);
    void setSnapshot(const QVector<StorageDisplayGroup> &groups,
                     const QString &scope, const QString &notes);

private:
    QVBoxLayout *groups_ = nullptr;
    QLabel *storageNotice_ = nullptr;
    QString copyText_;
};
