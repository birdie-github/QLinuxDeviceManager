#pragma once
#include "propertypage.h"
#include "reports/document.h"
#include <QWidget>

class DocumentPage final : public QWidget {
public:
    explicit DocumentPage(QWidget *parent);
    void display(DeviceReport::Document document);
    void clear();

private:
    PropertyPageWidgets widgets_;
    DeviceReport::Document document_;
};
