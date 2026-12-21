#pragma once
#include "propertypage.h"
#include "reports/document.h"
#include <QWidget>

class QCheckBox;
class QComboBox;
class QGridLayout;
class ReportTable;
class QPlainTextEdit;

class DocumentPage final : public QWidget {
    Q_OBJECT
public:
    explicit DocumentPage(QWidget *parent);
    void display(DeviceReport::Document document);
    void clear();
    QString copyText() const { return document_.text(); }
    static void alignCaptions(const QVector<DocumentPage *> &pages);
    bool hasPreferredValue() const { return !document_.preferredId.isEmpty(); }
    void selectPreferredValue();

signals:
    void actionRequested(DeviceReport::ActionId id);

private:
    void displayForm();
    void displayValues(DeviceReport::Document document);
    void refreshPicker();
    void showValue();
    QComboBox *picker_ = nullptr;
    QCheckBox *advanced_ = nullptr;
    QPlainTextEdit *editor_ = nullptr;
    QLabel *source_ = nullptr;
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
    QVector<QGridLayout *> forms_;
    PropertyPageWidgets widgets_;
    DeviceReport::Document document_;
};
