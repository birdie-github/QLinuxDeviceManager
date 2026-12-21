#pragma once
#include "systemproperties.h"
#include <QDialog>
#include <QVector>
class DocumentPage;
class QTabWidget;
class QPushButton;

class SystemDialog final : public QDialog {
    Q_OBJECT
public:
    explicit SystemDialog(QWidget *parent = nullptr);
    void setBusy(bool busy);
    void acceptResult(SystemProperties result);
signals:
    void refreshRequested();
private:
    void copyAll();
    void copyInformation(int tab);
    void displayReports(const SystemProperties &snapshot);
    QVector<DocumentPage *> pages_;
    QTabWidget *tabs_ = nullptr;
    QPushButton *refresh_ = nullptr;
    QPushButton *copy_ = nullptr;
    QPushButton *copyTab_ = nullptr;
};
