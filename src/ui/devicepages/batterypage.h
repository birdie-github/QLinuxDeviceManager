#pragma once

#include <QCoreApplication>
#include <QWidget>

class QLabel;
class QPushButton;
class QVBoxLayout;
struct BatteryProperties;

// Displays supplied power_supply snapshots (batteries, AC adapters, USB-C PD,
// etc.) without collecting readings or retaining references to the caller's
// data. Owns its widgets and clipboard text.
class BatteryPage final : public QWidget {
    // Preserve the existing translation context after extracting rendering.
    Q_DECLARE_TR_FUNCTIONS(PropertiesDialog)
public:
    explicit BatteryPage(QWidget *parent = nullptr);
    void setSnapshot(const BatteryProperties &snapshot, const QString &devicePath,
                     bool batteryKind = true);
    void clear();

private:
    QLabel *notice_ = nullptr;
    QPushButton *copyButton_ = nullptr;
    QVBoxLayout *groups_ = nullptr;
    QString copyText_;
};
