#pragma once

#include <QCoreApplication>
#include <QWidget>

class QVBoxLayout;
struct InputProperties;

// Renders supplied Linux input sysfs snapshots only. Owns its widgets and copy
// text; does not retain references to the caller's data or open event nodes.
class InputPage final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(PropertiesDialog)
public:
    explicit InputPage(QWidget *parent = nullptr);
    void setSnapshot(const InputProperties &snapshot, const QString &devicePath);
    void clear();

private:
    QVBoxLayout *groups_ = nullptr;
    QString copyText_;
};
