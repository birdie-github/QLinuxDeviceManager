#include "reports/devices/efitext.h"
#include "reports/devices/usb.h"
#include "propertiesdialog.h"
#include "collectors/devices/commonproperties.h"
#include "reports/devices/propertyentries.h"
#include "reports/valueformat.h"
#include "reports/devices/commonpages.h"
#include "reports/devices/inventorydetails.h"
#include "report.h"
#include "collectors/devices/deviceresources.h"
#include "collectors/devices/usbproperties.h"
#include "collectors/devices/commonpropertyreader.h"
#include "collectors/devices/efivalue.h"
#include <QThread>
#include "propertypagecontrol.h"
#include "propertiesstatus.h"
#include "terminaltext.h"
#include "collectors/inventory/devicelabel.h"
#include <algorithm>
#include <array>

namespace {
using namespace finalcut;
class PropertyTextView : public FTextView {
public:
    using FTextView::FTextView;
private:
    void drawBorder() override {}
};
class PropertyReader final : public QThread {
public:
    explicit PropertyReader(const Device &device) { common.device = device; }
    ~PropertyReader() override { requestInterruption(); wait(); }

    // Read by the dialog only after the worker has finished.
    CommonProperties common;
    QString efiText;
protected:
    void run() override
    {
        if (common.device.subsystem == "efivarfs") {
            const auto efi = readEfiSnapshot(common.device);
            efiText = efiSnapshotText(efi.status, efi.bytes, efi.truncated);
        } else {
            collectCommonDeviceProperties(common);
        }
    }
};

class Properties final : public FDialog {
public:
    Properties(const Device &device, FWidget *parent)
        : FDialog(parent), device_(device), reader_(device)
    {
        setModal();
        updateForms(DeviceReport::inventoryCommonProperties(device));
        documents_[2] = DeviceReport::inventoryDetails(device);
        const bool hasResources = device_.resources && device_.resources->hasInformation();
        const UsbPropertyKind usbKind = usbPropertyKindFor(device_);
        const bool hasUsb = usbKind != UsbPropertyKind::None && device_.usb;
        if (hasResources) {
            documents_[3] = DeviceReport::resources(*device_.resources);
            pages_.append(3);
        }
        if (hasUsb) {
            const auto &usb = *device_.usb;
            documents_[4] = DeviceReport::usbReport(usb, usbKind, usb.values.value("version"),
                                                    usb.values.value("speed"), device_.path);
            pages_.append(4);
        }
        usbKind_ = usbKind;
        if (usbKind == UsbPropertyKind::TypeCPort) usb_.setText("&USB Type-C");
        else if (usbKind == UsbPropertyKind::Thunderbolt) usb_.setText("&USB4 / Thunderbolt");
        usb_.setVisible(hasUsb);
        usb_.setEnable(hasUsb);
        usb_.setFocusable(hasUsb);
        usb_.addCallback("clicked", [this] { setPage(pages_.indexOf(4)); });
        resources_.setVisible(hasResources);
        resources_.setEnable(hasResources);
        resources_.setFocusable(hasResources);
        resources_.addCallback("clicked", [this] { setPage(pages_.indexOf(3)); });
        general_.addCallback("clicked", [this] { setPage(0); });
        driver_.addCallback("clicked", [this] { setPage(1); });
        details_.addCallback("clicked", [this] { setPage(2); });
        close_.addCallback("clicked", [this] { close(); });
        const std::array<FWidget*, 7> controls {&text_, &general_, &driver_, &details_, &resources_, &usb_, &close_};
        for (auto *control : controls) {
            control->addCallback("next-page", [this] { setPage((page_ + 1) % pageCount()); });
            control->addCallback("previous-page", [this] { setPage((page_ + pageCount() - 1) % pageCount()); });
        }
        reader_.start();
        readerTimer_ = addTimer(100);
        setPage(device_.subsystem == "efivarfs" ? 2 : pageCount() > 3 ? 3 : 0);
    }
    ~Properties() override { if (readerTimer_) delTimer(readerTimer_); }
private:
    void onTimer(FTimerEvent *event) override
    {
        if (readerTimer_ && reader_.isFinished()) {
            reader_.wait();
            delTimer(readerTimer_);
            readerTimer_ = 0;
            if (device_.subsystem == "efivarfs") {
                efiText_ = reader_.efiText;
            } else if (reader_.common.state == ReadState::Available) {
                updateForms(reader_.common);
            } else {
                commonReadError_ = propertyReadValue({reader_.common.state, {}, reader_.common.error});
            }
            if (pages_.at(page_) <= 2) { adjustSize(); redraw(); }
        }
        FDialog::onTimer(event);
    }
    int pageCount() const
    {
        return static_cast<int>(pages_.size());
    }
    void setPage(int page)
    {
        page_ = page;
        const int kind = pages_.at(page);
        const QString title = kind == 4 ? usbTabTitle(usbKind_)
            : QString::fromLatin1(std::array<const char*, 4>{"General", "Driver", "Details", "Resources"}.at(static_cast<std::size_t>(kind)));
        setText(display(deviceDisplayName(device_) + " - " + title));
        general_.setEnable(page != 0);
        driver_.setEnable(page != 1);
        details_.setEnable(page != 2);
        resources_.setEnable(pages_.contains(3) && pages_.at(page) != 3);
        usb_.setEnable(pages_.contains(4) && pages_.at(page) != 4);
        adjustSize();
        text_.scrollToBegin();
        if (isShown()) text_.setFocus();
        redraw();
    }
    void updateForms(const CommonProperties &snapshot)
    {
        const auto entries = commonPropertyEntries(snapshot);
        documents_[0] = DeviceReport::general(entries);
        documents_[1] = DeviceReport::driver(entries);
    }
    PropertyPage pageContent(std::size_t columns = 0) const
    {
        const int kind = pages_.at(page_);
        auto page = renderReport(documents_.at(kind), kind == 2 ? 0 : columns);
        QString prefix;
        if (kind == 2 && device_.subsystem == "efivarfs") {
            prefix = readerTimer_ ? QStringLiteral("Loading UEFI variable hex dump…\n\n")
                                  : QStringLiteral("UEFI variable — hex dump\n") + efiText_ + "\n\n";
        } else if (kind < 2 && device_.subsystem != "efivarfs" && (readerTimer_ || !commonReadError_.isEmpty())) {
            prefix = readerTimer_ ? QStringLiteral("Loading properties…\n\n")
                : QStringLiteral("Current properties unavailable (%1). Showing inventory.\n\n").arg(commonReadError_);
        }
        if (!prefix.isEmpty()) {
            page.text.prepend(prefix);
            const int offset = prefix.count('\n');
            for (int &line : page.shadedLines) line += offset;
        }
        return page;
    }
    void adjustSize() override
    {
        const auto desktopWidth = getDesktopWidth();
        const auto desktopHeight = getDesktopHeight();
        const auto availableWidth = desktopWidth > 80 ? desktopWidth - 4 : desktopWidth;
        const auto availableHeight = desktopHeight > 25 ? desktopHeight - 4 : desktopHeight;
        std::size_t naturalWidth = 0;
        for (const QString &line : pageContent().text.split('\n'))
            naturalWidth = std::max(naturalWidth, getColumnWidth(display(line)));
        const auto w = std::min(availableWidth, std::clamp<std::size_t>(naturalWidth + 8, 80, 120));
        // FTextView reserves its own border/scrollbar columns even with a blank border.
        const auto scroll = text_.getScrollPos();
        text_.setGeometry(FPoint{2, 2}, FSize{w > 4 ? w - 4 : 1, 6});
        const auto content = pageContent(text_.getTextVisibleSize().getWidth());
        const auto preferredHeight = std::clamp<std::size_t>(content.text.count('\n') + 8, 12, 50);
        const auto h = std::min(preferredHeight, availableHeight);
        setContent(text_, content, false);
        const int x = desktopWidth > w ? int((desktopWidth - w) / 2) + 1 : 1;
        const int y = desktopHeight > h ? int((desktopHeight - h) / 2) + 1 : 1;
        if (isShown()) {
            // FDialog restores uncovered terminal cells when resized or moved.
            // Inherited setGeometry bypasses that restoration in FINAL CUT 0.9.1.
            // Suppress recursive adjustSize(): children are laid out below.
            FDialog::setSize(FSize{w, h}, false);
            FDialog::setPos(FPoint{x, y}, false);
        } else {
            setGeometry(FPoint{x, y}, FSize{w, h}, false);
        }
        text_.setGeometry(FPoint{2, 2}, FSize{w - 4, h - 6});
        general_.setGeometry(FPoint{2, int(h) - 3}, FSize{11, 1});
        driver_.setGeometry(FPoint{15, int(h) - 3}, FSize{10, 1});
        details_.setGeometry(FPoint{27, int(h) - 3}, FSize{11, 1});
        resources_.setGeometry(FPoint{40, int(h) - 3}, FSize{13, 1});
        const int usbX = pages_.contains(3) ? 55 : 40;
        const std::size_t usbWidth = usbKind_ == UsbPropertyKind::Thunderbolt ? 23
            : usbKind_ == UsbPropertyKind::TypeCPort ? 15 : 8;
        usb_.setGeometry(FPoint{usbX, int(h) - 3}, FSize{usbWidth, 1});
        close_.setGeometry(FPoint{int(w) - 12, int(h) - 3}, FSize{10, 1});
        text_.scrollTo(scroll);
        FDialog::adjustSize();
    }
    void initLayout() override
    {
        adjustSize();
        FDialog::initLayout();
        text_.setFocus();
    }
    const Device device_;
    std::array<DeviceReport::Document, 5> documents_;
    PropertyReader reader_;
    QString efiText_;
    QString commonReadError_;
    int readerTimer_ = 0;
    int page_ = 0;
    UsbPropertyKind usbKind_ = UsbPropertyKind::None;
    QVector<int> pages_ {0, 1, 2};
    PropertyPageControl<PropertyTextView> text_{this};
    PropertyPageControl<FButton> general_{"&General", this};
    PropertyPageControl<FButton> driver_{"&Driver", this};
    PropertyPageControl<FButton> details_{"De&tails", this};
    PropertyPageControl<FButton> resources_{"&Resources", this};
    PropertyPageControl<FButton> usb_{"&USB", this};
    PropertyPageControl<FButton> close_{"&Close", this};
    PropertiesStatus status_{FWidget::getStatusBar(), [this](int step) {
        setPage((page_ + step + pageCount()) % pageCount());
    }};
};
}

void showProperties(const Device &device, finalcut::FWidget *parent)
{
    Properties dialog(device, parent);
    dialog.exec();
}
