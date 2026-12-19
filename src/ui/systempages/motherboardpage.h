#pragma once
#include "systemproperties.h"
#include <QCoreApplication>
#include <QStringList>
#include <QWidget>

class QVBoxLayout;

// Owns motherboard, firmware, platform capability, security, and expansion-slot sections.
class SystemMotherboardPage final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(SystemDialog)
public:
    explicit SystemMotherboardPage(QWidget *parent = nullptr);
    void setSnapshot(const SystemProperties &snapshot);
    QString copyText() const;
    int captionWidthHint() const;
    void setCaptionWidth(int width);

private:
    void rebuild();
    QString mokText() const;
    QStringList expansionSlotHeaders() const;
    QStringList expansionSlotCells(const ExpansionSlot &slot) const;
    QString expansionSlotStatus() const;

    QVBoxLayout *contents_ = nullptr;
    int captionWidth_ = 0;
    QString copyText_;
    SystemProperties snapshot_;
};
