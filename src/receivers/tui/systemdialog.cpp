#include "systemdialog.h"
#include "systemsnapshot.h"
#include "modalcombobox.h"
#include "report.h"
#include "reports/system/pages.h"
#include "reports/system/pagetitles.h"
#include "propertypagecontrol.h"
#include "propertiesstatus.h"
#include "terminaltext.h"
#include <algorithm>
#include <array>

namespace SystemReport = DeviceReport::System;

namespace {
using namespace finalcut;
class SystemTextView : public FTextView {
public:
    using FTextView::FTextView;
private:
    void drawBorder() override {} // Native content/scrollbars, no nested box.
};
class SystemInformation final : public FDialog {
public:
    SystemInformation(SystemSnapshot &snapshot, FWidget *parent) : FDialog(parent), snapshot_(snapshot)
    {
        setModal();
        text_.ignorePadding();
        summary_.ignorePadding();
        selector_.ignorePadding();
        selector_.unsetEditable();
        selector_.addCallback("row-changed", [this] {
            if (updatingSelector_ || selector_.getCount() == 0) return;
            selected_ = selector_.getItemData<int>();
            // Keep the popup geometry and focus stable while navigating.
            if (selected_ >= 0 && selected_ < records_.size()) {
                setContent(text_, renderRecord(records_.at(selected_)));
                text_.redraw();
            }
        });
        selector_.addCallback("clicked", [this] {
            if (selected_ < 0 || selected_ >= records_.size()) return;
            const auto content = renderRecord(records_.at(selected_));
            setContent(text_, content);
            fitContent(content);
        });
        const auto titles = SystemReport::systemPageTitles();
        for (int i = 0; i < 6; ++i) {
            tabs_[i].setText(display(titles.at(i)));
            tabs_[i].addCallback("clicked", [this, i] { setPage(i); });
        }
        close_.addCallback("clicked", [this] { close(); });
        const std::array<FWidget*, 10> controls {&text_, &summary_, &tabs_[0], &tabs_[1], &tabs_[2], &tabs_[3], &tabs_[4], &tabs_[5], &selector_, &close_};
        for (auto *control : controls) {
            control->addCallback("next-page", [this] { setPage((page_ + 1) % 6); });
            control->addCallback("previous-page", [this] { setPage((page_ + 5) % 6); });
        }
        snapshot_.ensure();
        render();
        if (snapshot_.collecting()) timer_ = addTimer(100);
    }
    ~SystemInformation() override { delTimer(timer_); }
private:
    void onTimer(FTimerEvent *event) override
    {
        if (snapshot_.poll()) {
            render();
            delTimer(timer_);
            timer_ = 0;
        }
        FDialog::onTimer(event);
    }
    void updateSelector(const QVector<DeviceReport::Record> &records)
    {
        updatingSelector_ = true;
        records_ = records;
        selector_.clear();
        if (selected_ < 0 || selected_ >= records_.size()) selected_ = 0;
        for (int i = 0; i < records_.size(); ++i)
            selector_.insert(display(records_.at(i).title), int(i));
        selector_.setMaxVisibleItems(8);
        if (!records_.isEmpty()) selector_.setCurrentItem(static_cast<std::size_t>(selected_ + 1));
        updatingSelector_ = false;
    }
    void setPage(int page)
    {
        selector_.hideDropDown();
        page_ = page;
        render();
        if (isShown()) text_.setFocus();
    }
    void render()
    {
        setText(display(SystemReport::systemInformationTitle() + " - " + SystemReport::systemPageTitles().at(page_)));
        PropertyPage content, summary;
        hasSelector_ = false;
        if (const auto *snapshot = snapshot_.get()) {
            const auto doc = SystemReport::build(static_cast<SystemReport::SystemPage>(page_), *snapshot,
                                                 SystemReport::MemoryLayout::Records);
            content = renderReport(doc);
            for (const auto &section : doc.sections) {
                if (section.records.isEmpty()) continue;
                updateSelector(section.records);
                summary = std::move(content);
                content = renderRecord(records_.at(selected_));
                hasSelector_ = true;
                break;
            }
        } else content.text = SystemReport::systemCollectingText();
        setContent(text_, content);
        summaryHeight_ = 0;
        if (hasSelector_) {
            setContent(summary_, summary);
            summaryHeight_ = static_cast<std::size_t>(summary.text.count('\n')) + 2;
            summary_.setVisible();
            summary_.setFocusable(true);
            if (isShown() && !summary_.isShown()) summary_.show();
        } else {
            if (summary_.hasFocus()) text_.setFocus();
            summary_.hide();
            summary_.setVisible(false);
            summary_.setFocusable(false);
        }
        for (int i = 0; i < 6; ++i) tabs_[i].setEnable(i != page_);
        selector_.setEnable(hasSelector_);
        selector_.setFocusable(hasSelector_);
        if (!hasSelector_ && selector_.hasFocus()) text_.setFocus();
        if (hasSelector_) { selector_.setVisible(); if (isShown() && !selector_.isShown()) selector_.show(); }
        else { selector_.hide(); selector_.setVisible(false); }
        fitContent(content);
    }
    void fitContent(const PropertyPage &content)
    {
        preferredHeight_ = std::clamp<std::size_t>(static_cast<std::size_t>(content.text.count('\n'))
            + 7 + summaryHeight_ + (hasSelector_ ? 1 : 0), 14, 32);
        if (isShown()) adjustSize();
        redraw();
    }
    void adjustSize() override
    {
        const auto dw = getDesktopWidth(), dh = getDesktopHeight();
        const auto w = std::min<std::size_t>(110, dw > 84 ? dw - 4 : dw);
        const auto h = std::min(preferredHeight_, dh > 16 ? dh - 4 : dh);
        const FSize size{w, h};
        const FPoint pos{dw > w ? int((dw - w) / 2) + 1 : 1, dh > h ? int((dh - h) / 2) + 1 : 1};
        if (isShown()) { FDialog::setSize(size, false); FDialog::setPos(pos, false); }
        else setGeometry(pos, size, false);
        const auto extra = placeButtons(w, 1, {&tabs_[0], &tabs_[1], &tabs_[2], &tabs_[3], &tabs_[4], &tabs_[5]});
        const auto bodyWidth = w > 2 ? w - 2 : 1;
        std::size_t bodyTop = 4 + extra;
        if (hasSelector_) {
            // Keep room for the selector, a scrollable record and Close.
            const auto rows = std::min(summaryHeight_, h > bodyTop + 6 ? h - bodyTop - 6 : 1);
            summary_.setGeometry(FPoint{2, int(bodyTop)}, FSize{bodyWidth, rows});
            bodyTop += rows;
            selector_.setGeometry(FPoint{3, int(bodyTop)}, FSize{std::min<std::size_t>(26, w > 5 ? w - 5 : 1), 1});
            ++bodyTop;
        }
        text_.setGeometry(FPoint{2, int(bodyTop)}, FSize{bodyWidth, h > bodyTop + 2 ? h - bodyTop - 2 : 1});
        placeButtons(w, int(h) - 3, {}, &close_);
        FDialog::adjustSize();
    }
    void initLayout() override { adjustSize(); FDialog::initLayout(); text_.setFocus(); }
    SystemSnapshot &snapshot_;
    int page_ = 0;
    QVector<DeviceReport::Record> records_;
    int selected_ = 0;
    int timer_ = 0;
    bool updatingSelector_ = false;
    bool hasSelector_ = false;
    std::size_t summaryHeight_ = 0;
    std::size_t preferredHeight_ = 14;
    PropertyPageControl<SystemTextView> text_{this};
    PropertyPageControl<SystemTextView> summary_{this};
    std::array<PropertyPageControl<FButton>, 6> tabs_ {
        PropertyPageControl<FButton>{this}, PropertyPageControl<FButton>{this},
        PropertyPageControl<FButton>{this}, PropertyPageControl<FButton>{this},
        PropertyPageControl<FButton>{this}, PropertyPageControl<FButton>{this}};
    PropertyPageControl<ModalComboBox> selector_{this};
    PropertyPageControl<FButton> close_{"&Close", this};
    PropertiesStatus status_{FWidget::getStatusBar(), [this](int step) { setPage((page_ + step + 6) % 6); }};
};
}
void showSystemInformation(SystemSnapshot &snapshot, finalcut::FWidget *parent)
{
    SystemInformation dialog(snapshot, parent);
    dialog.exec();
}
