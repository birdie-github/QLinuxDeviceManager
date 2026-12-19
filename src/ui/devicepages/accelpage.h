#pragma once

#include <QCoreApplication>
#include <QWidget>

class QVBoxLayout;
struct AccelProperties;
struct Device;

// Renders supplied NPU / compute accelerator snapshots only. Owns its widgets
// and copy text; does not retain references to the caller's data or issue ioctls.
class AccelPage final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(PropertiesDialog)
public:
    explicit AccelPage(QWidget *parent = nullptr);
    void setSnapshot(const AccelProperties &snapshot, const Device &device);
    void clear();

private:
    QVBoxLayout *groups_ = nullptr;
    QString copyText_;
};
