#pragma once
#include "systemproperties.h"
#include <QCoreApplication>
#include <QWidget>

class QVBoxLayout;

// Displays the raw SMBIOS / DMI table (/sys/firmware/dmi/tables/DMI) as a
// structured table when running with root access.
class SystemDmiPage final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(SystemDialog)
public:
    explicit SystemDmiPage(QWidget *parent = nullptr);
    void setSnapshot(const SystemProperties &snapshot);
    QString copyText() const;
    int captionWidthHint() const;
    void setCaptionWidth(int width);

private:
    void rebuild();
    QVBoxLayout *contents_ = nullptr;
    int captionWidth_ = 0;
    QString copyText_;
    SystemProperties snapshot_;
};
