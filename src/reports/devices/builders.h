#pragma once
#include "reports/document.h"
#include "collectors/devices/deviceproperties.h"
#include <QCoreApplication>
#include <QLocale>

namespace DeviceReport {
struct CommonReports {
    Document general, driver, details;
};
CommonReports commonReports(const DeviceProperties &snapshot, bool removed);

#ifdef QLDM_HAVE_EFIVARDECODE
Document efiReport(const DeviceProperties &snapshot, const QString &unavailable);
#endif

enum class Placement { Function, Related, Transport, Supplemental, Preferred };
struct Tab {
    QString id;
    QString title;
    Document document;
    Placement placement = Placement::Function;
};

// Stable IDs identify reusable pages. Declaration order breaks ties within each placement.
QVector<Tab> tabs(const DeviceProperties &snapshot, const QString &unavailable);

// General and Driver are fixed. Receivers supply their own PCIe page and
// Details block (including Events in the GUI). Keep ties in builder order.
template<class Tabs, class ShowTab, class ShowPcie, class ShowDetails>
void visitTabsAfterDriver(Tabs &tabs, ShowTab showTab, ShowPcie showPcie, ShowDetails showDetails)
{
    const auto group = [&](Placement placement) {
        for (auto &tab : tabs)
            if (tab.placement == placement) showTab(tab);
    };
    group(Placement::Function);
    group(Placement::Preferred);
    showPcie();
    group(Placement::Transport);
    showDetails();
    group(Placement::Supplemental);
    group(Placement::Related);
}

void appendStorageTabs(QVector<Tab> &result, const DeviceProperties &snapshot);
Tab powerTab(const BatteryProperties &data, const Device &device, const QLocale &locale = QLocale());
Document network(const DeviceProperties &);
Document bluetooth(const DeviceProperties &);
Document audio(const DeviceProperties &);
Document camera(const DeviceProperties &);
Document display(const DeviceProperties &);
Document gpu(const DeviceProperties &);
Document accel(const DeviceProperties &);
Document input(const DeviceProperties &);

struct DeviceText { Q_DECLARE_TR_FUNCTIONS(PropertiesDialog) };
}
