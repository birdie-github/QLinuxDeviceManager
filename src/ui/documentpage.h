#pragma once
#include "propertypage.h"
#include "reports/document.h"
#include <QWidget>

class ReportTable;
class QPlainTextEdit;

class DocumentPage final : public QWidget {
    Q_OBJECT
public:
    explicit DocumentPage(QWidget *parent);
    void display(DeviceReport::Document document);
    void clear();

signals:
    void actionRequested(DeviceReport::ActionId id);

private:
    void displayRows(DeviceReport::Document document);
    void updateDetails();
    void select(int index);
    ReportTable *rows_ = nullptr;
    QPlainTextEdit *inlineDetails_ = nullptr;
    void showDetails();
    int selected_ = -1;
    QWidget *selector_ = nullptr;
    QPushButton *copySelected_ = nullptr;
    QPushButton *details_ = nullptr;
    PropertyPageWidgets widgets_;
    DeviceReport::Document document_;
};
