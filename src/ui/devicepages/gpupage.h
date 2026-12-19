#pragma once

#include <QCoreApplication>
#include <QWidget>

class QVBoxLayout;
struct GpuProperties;

// Renders supplied GPU Vulkan + VA-API snapshots only. Owns its widgets and
// copy text; does not retain references to the caller's data or load GPU drivers.
class GpuPage final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(PropertiesDialog)
public:
    explicit GpuPage(QWidget *parent = nullptr);
    void setSnapshot(const GpuProperties &snapshot, const QString &devicePath);
    void clear();

private:
    QVBoxLayout *groups_ = nullptr;
    QString copyText_;
};
