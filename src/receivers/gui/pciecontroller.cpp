#include "pciecontroller.h"
#include "documentpage.h"
#include "gpulinktest.h"
#include "reports/devices/pcielinktext.h"
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QTimer>
#include <cmath>
#include <memory>
#include <unistd.h>

PcieController::PcieController(DocumentPage *page) : QObject(page), page_(page)
{
    connect(page, &DocumentPage::actionRequested, this, [this](DeviceReport::ActionId action) {
        if (action == DeviceReport::ActionId::TestGpuLink) testGpuLink();
    });
}

void PcieController::setSnapshot(const Device &device, const PcieProperties &pcie)
{
    device_ = device;
    pcie_ = pcie;
    rebuild();
}

void PcieController::markRemoved()
{
    test_.removed = true;
    if (gpuTest_) gpuTest_->kill();
}

void PcieController::resetForDevice()
{
    if (gpuTest_) {
        // The process owns its cleanup. Only detach callbacks targeting this controller.
        disconnect(gpuTest_.data(), nullptr, this, nullptr);
        gpuTest_->kill();
        gpuTest_.clear();
    }
    test_ = {};
    pcie_ = {};
    device_ = {};
    page_->clear();
}

void PcieController::rebuild()
{
    if (device_.subsystem != "pci" || (!pcie_.applicable && !DeviceReport::hasGpuTest(device_))) {
        page_->clear();
        return;
    }
    // Keep the running mode stable across reloads. Never label FPS as a link speed.
    const bool shaderOnly = !DeviceReport::canSampleLink(device_, pcie_);
    if (!gpuTest_ && shaderOnly != test_.shaderOnly) {
        const bool removed = test_.removed;
        test_ = {};
        test_.removed = removed;
        test_.shaderOnly = shaderOnly;
    }
    test_.built = gpuLinkTestBuilt();
    test_.privileged = geteuid() == 0;
    test_.busy = !gpuTest_.isNull();
    page_->display(DeviceReport::pcieReport(device_, pcie_, test_));
}

void PcieController::testGpuLink()
{
    if (test_.removed || gpuTest_ || !gpuLinkTestBuilt() || geteuid() == 0
        || !DeviceReport::hasGpuTest(device_)) return;
    test_.time.clear();
    test_.rate.clear();
    test_.fps.clear();
    auto *process = prepareGpuLinkTest(device_, this, test_.shaderOnly);
    if (!process) {
        test_.text = tr("Another GPU test is already running.");
        rebuild();
        return;
    }
    gpuTest_ = process;
    test_.text = tr("Testing…");
    auto output = std::make_shared<QByteArray>();
    auto failed = std::make_shared<bool>(false);
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, output, failed] {
        output->append(process->readAllStandardOutput());
        if (output->size() > 8192) {
            *failed = true;
            output->clear();
            test_.text = tr("The GPU test returned an invalid report.");
            process->kill();
        }
    });
    connect(process, &QProcess::readyReadStandardError, this, [process] {
        process->readAllStandardError(); // Do not accumulate unbounded driver diagnostics.
    });
    connect(process, &QProcess::errorOccurred, this, [this, failed](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        *failed = true;
        test_.text = tr("Could not start the GPU test.");
        gpuTest_.clear();
        rebuild();
    });
    connect(process, &QProcess::finished, this, [this, process, output, failed](int exitCode, QProcess::ExitStatus status) {
        output->append(process->readAllStandardOutput());
        if (test_.removed) {
            test_.text = tr("GPU test cancelled: device removed or replaced.");
        } else if (!*failed) {
            const auto report = QJsonDocument::fromJson(*output).object();
            const QString summary = report.value("summary").toString();
            const bool valid = output->size() <= 8192 && status == QProcess::NormalExit
                && (exitCode == 0 || exitCode == 1) && !summary.isEmpty() && summary.size() <= 2048
                && report.value("ok").isBool() && report.value("ok").toBool() == (exitCode == 0);
            if (valid && exitCode == 0) {
                const double speed = report.value("speed_gt_s").toDouble(-1);
                const double width = report.value("width").toDouble(-1);
                const QString stamp = report.value("observed_at").toString();
                const double fps = report.value("average_fps").toDouble(-1);
                const bool validTime = stamp.size() <= 64 && QDateTime::fromString(stamp, Qt::ISODate).isValid();
                if (std::isfinite(fps) && fps > 0 && fps < 1.0e9 && validTime)
                    test_.fps = tr("%1 frames/s average").arg(QLocale().toString(fps, 'f', 1));
                if (test_.shaderOnly) {
                    if (test_.fps.isEmpty()) test_.text = tr("The GPU test returned an invalid rendering rate.");
                    else {
                        test_.text = test_.fps;
                        test_.time = stamp;
                    }
                } else if (std::isfinite(speed) && speed > 0 && speed <= 1024
                    && std::isfinite(width) && width >= 1 && width <= 64 && std::floor(width) == width
                    && validTime) {
                    test_.text = pcieLinkText(speed, static_cast<int>(width));
                    test_.rate = tr("Signalling rate: %1 GT/s per lane").arg(QLocale().toString(speed, 'g', 5));
                    test_.time = stamp;
                } else test_.text = tr("The GPU test returned an invalid observation.");
            } else test_.text = valid ? summary : tr("GPU test failed or did not return a valid observation.");
        }
        gpuTest_.clear();
        rebuild();
    });
    // Includes startup and teardown. SIGKILL ends the child without waiting on
    // Vulkan cleanup; no rendering-library call is made in this process.
    QTimer::singleShot(25000, this, [this, process = QPointer<QProcess>(process), failed] {
        if (!process || process != gpuTest_ || process->state() == QProcess::NotRunning) return;
        *failed = true;
        test_.text = tr("GPU test timed out; no result was retained.");
        rebuild();
        process->kill();
    });

    // FailedToStart can be delivered before start() returns.
    process->start();
    if (gpuTest_ == process) rebuild();
}
