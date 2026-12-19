#pragma once
#include "systemproperties.h"
#include <QCoreApplication>
#include <QWidget>

class QVBoxLayout;

// Owns CPU frequency scaling (P-states), ACPI CPPC, and idle states (C-states).
class SystemPowerClocksPage final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(SystemDialog)
public:
    explicit SystemPowerClocksPage(QWidget *parent = nullptr);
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
