#pragma once
#include "systemproperties.h"
#include <QCoreApplication>
#include <QStringList>
#include <QWidget>

class QVBoxLayout;

// Owns operating-system, kernel/boot, and GPU ReBAR presentation from supplied snapshots.
class SystemOperatingSystemPage final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(SystemDialog)
public:
    explicit SystemOperatingSystemPage(QWidget *parent = nullptr);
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
