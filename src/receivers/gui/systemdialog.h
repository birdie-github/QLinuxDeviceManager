#pragma once
#include "collectors/system/systemproperties.h"
#include "reportdialog.h"
#include <QVector>
class DocumentPage;

class SystemDialog final : public ReportDialog {
    Q_OBJECT
public:
    explicit SystemDialog(QWidget *parent = nullptr);
    void acceptResult(SystemProperties result);
private:
    void displayReports(const SystemProperties &snapshot);
    QVector<DocumentPage *> pages_;
};
