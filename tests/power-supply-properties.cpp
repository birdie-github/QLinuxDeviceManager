#include "reports/disclosure.h"
#include "reports/devices/powerformat.h"
#include "reports/devices/builders.h"
#include "reports/valueformat.h"
#include "collectors/devices/power/powersupplyproperties.h"
#include "collectors/devices/power/powerfields.h"
#include "core/propertyreadhelpers.h"
#include "reports/measurementfield.h"

#include <QCoreApplication>
#include <QFile>
#include <QLocale>
#include <QTemporaryDir>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

namespace {
const DeviceReport::Field *lookupField(const DeviceReport::Document &doc, const QString &title, const QString &caption)
{
    for (const auto &section : doc.sections) {
        if (section.title != title) continue;
        for (const auto &item : section.items) {
            const auto *field = std::get_if<DeviceReport::Field>(&item);
            if (field && field->caption == caption) return field;
        }
    }
    return nullptr;
}

QString findField(const DeviceReport::Document &doc, const QString &title, const QString &caption)
{
    const auto *field = lookupField(doc, title, caption);
    return field ? field->value : QString();
}

bool writeTextFile(const QString &path, const char *content)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    return file.write(content) >= 0;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", message);
            ++failures;
        }
    };

    {
        using namespace Measurement;
        using PropertyRead::available;
        using PropertyRead::failure;
        const auto c = QLocale::c();
        const QLocale german(QLocale::German, QLocale::Germany);
        check(decimal(available("-9223372036854775808")) == std::numeric_limits<qint64>::min()
                  && decimal(available("+9223372036854775807")) == std::numeric_limits<qint64>::max()
                  && !decimal(available("-9223372036854775809"))
                  && !decimal(available("9223372036854775808")), "Signed decimal boundaries");
        check(decimal<quint64>(available("18446744073709551615")) == std::numeric_limits<quint64>::max()
                  && !decimal<quint64>(available("18446744073709551616"))
                  && !decimal<quint64>(available("-0")) && !decimal<quint64>(available("+1")),
              "Unsigned conversion checks sign and overflow");
        for (const auto *bad : {"", "-", "+", "1.0", " 1", "1 ", "0x10", "1,000", "1e3", "３"})
            check(!decimal(available(QString::fromUtf8(bad))), "Strict ASCII integer syntax");
        check(!decimal(available(QString::fromLatin1("1\0x", 3)))
                  && !decimal<qint64>(available("6"), -5, 5), "Embedded NUL and explicit range");

        auto percent = PowerFields::capacity;
        const auto charge = [&](const char *value) {
            return Reading{percent, available(value), "/test/capacity"};
        };
        check(charge("100").value() == 100 && DeviceReport::measurementText(charge("100"), c) == "100%",
              "Upper percentage limit");
        check(!charge("101").value() && DeviceReport::measurementText(charge("101"), c).contains("101"),
              "Out-of-range raw value");
        check(!charge("-1").value(), "Negative percentage");
        const auto zero = charge("0");
        percent.zero = Zero::Unavailable;
        check(zero.value() == 0 && DeviceReport::measurementText(zero, c) == "0%", "Real zero");
        check(!charge("0").value() && DeviceReport::measurementText(charge("0"), c) == "Unavailable (reported value: 0)",
              "Sentinel zero cannot enter calculations");
        check(!charge("").value() && DeviceReport::measurementText(charge(""), c).contains("(empty)"), "Empty success");
        const auto missing = lookup(percent, {}, "/test");
        check(!missing.visible() && !missing.value() && missing.source.isEmpty() && missing.raw.error == ENOENT,
              "Missing optional attribute retains errno without constructing a path");
        percent.presence = Presence::Required;
        const auto required = lookup(percent, {}, "/test");
        check(required.visible() && DeviceReport::measurementText(required, c) == "Unavailable"
                  && required.source == "/test/capacity", "Required missing field");
        percent.presence = Presence::Optional;
        for (int error : {EACCES, ENODEV, EIO, ENODATA, EOVERFLOW}) {
            const auto r = lookup(percent, {{"capacity", failure(error)}}, "/test");
            check(r.visible() && !r.value() && r.raw.error == error && r.source == "/test/capacity"
                      && DeviceReport::measurementText(r, c) == propertyReadValue(r.raw),
                  "Optional read failures preserve state and errno");
        }

        const auto temp = lookup(PowerFields::temperature, {{"temp", available("-125")}}, "/test");
        DeviceReport::Section section;
        DeviceReport::addMeasurement(section, temp, german);
        const auto &field = std::get<DeviceReport::Field>(section.items.at(0));
        check(temp.value() == -125 && temp.raw.value == "-125" && field.caption == "Temperature"
                  && field.value == "-12,5 °C" && field.source == "/test/temp"
                  && field.disclosure == DeviceReport::Disclosure::Local, "Localized signed field and source");
        const Reading volts{{"voltage_now", "Voltage", Unit::Microvolts}, available("16372000"), {}};
        check(DeviceReport::measurementText(volts, german) == "16,372 V", "Localized voltage precision");
    }

    // 1. Bracketed sysfs selection parser (usb_type & charge_behaviour).
    {
        const auto pd = parsePowerSupplySelection(QStringLiteral("C [PD] PD_PPS\n"));
        check(pd.active == QStringLiteral("PD")
                  && pd.supported == QStringList({QStringLiteral("C"), QStringLiteral("PD"), QStringLiteral("PD_PPS")}),
              "Bracketed active usb_type token parsed");

        const auto mixed = SysfsSelection::parse(QStringLiteral("  none\t[mq-deadline]\nkyber  "));
        check(mixed.active == "mq-deadline" && mixed.supported == QStringList({"none", "mq-deadline", "kyber"}),
              "Mixed whitespace preserves option order and bracketed selection");
        check(SysfsSelection::parse("none").active.isEmpty(),
              "A plain scheduler name has no explicit active marker");
        check(SysfsSelection::parse("[a] [b]", SysfsSelection::Marker::First).active == "a"
                  && SysfsSelection::parse("[a] [b]").active == "b",
              "Multiple active markers follow the consumer's selection rule");

        const auto single = parsePowerSupplySelection(QStringLiteral("DCP"));
        check(single.active == QStringLiteral("DCP") && single.supported == QStringList({QStringLiteral("DCP")}),
              "Single unbracketed token becomes active");

        const auto empty = parsePowerSupplySelection(QStringLiteral("   "));
        check(empty.active.isEmpty() && empty.supported.isEmpty(), "Whitespace-only selection yields empty");
    }

    // 2. Formatting helpers (supply type, usb_type, charge_behaviour, decimal trimming).
    {
        check(formatPowerSupplyType(QStringLiteral("Mains")) == QStringLiteral("AC Mains"),
              "Mains formatted as AC Mains");
        check(formatPowerSupplyType(QStringLiteral("USB_PD_DRP")) == QStringLiteral("USB PD Dual-Role Power (DRP)"),
              "USB_PD_DRP formatted clearly");
        check(formatPowerSupplyType(QStringLiteral("CustomSupply")) == QStringLiteral("CustomSupply"),
              "Unknown supply type passes through");

        check(formatUsbPowerType("C PD_DRP PD_PPS VendorMode") == "Type-C, PD DRP, PD PPS, VendorMode",
              "USB list without an active mode preserves abbreviations and unknown tokens");
        check(formatUsbPowerType("PD [VendorMode]") == "VendorMode (supported: PD, VendorMode)",
              "Unknown active USB mode keeps its kernel spelling");
        check(formatChargeBehaviour("auto inhibit-charge-awake custom") == "Auto, Inhibit charge (while awake), custom",
              "Unselected charge behaviours preserve unknown values and kernel order");
        check(formatChargeBehaviour("  ").isEmpty() && formatUsbPowerType("").isEmpty(),
              "Empty selections have no label");
        check(formatUsbPowerType(QStringLiteral("C [PD] PD_PPS"))
                  == QStringLiteral("USB Power Delivery (PD) (supported: Type-C, PD, PD PPS)"),
              "Active USB PD with supported list formatted cleanly");
        check(formatUsbPowerType(QStringLiteral("[C] PD PD_PPS"))
                  == QStringLiteral("USB Type-C (supported: Type-C, PD, PD PPS)"),
              "Active USB Type-C with supported list formatted cleanly");
        check(formatUsbPowerType(QStringLiteral("DCP"))
                  == QStringLiteral("USB DCP (Dedicated Charging Port)"),
              "Single USB DCP formatted without redundant supported list");

        check(formatChargeBehaviour(QStringLiteral("[auto] inhibit-charge force-discharge"))
                  == QStringLiteral("Auto (supported: Auto, Inhibit charge, Force discharge)"),
              "Charge behaviour formatted cleanly");
        check(formatChargeBehaviour(QStringLiteral("auto [inhibit-charge]"))
                  == QStringLiteral("Inhibit charge (supported: Auto, Inhibit charge)"),
              "Non-default active charge behaviour formatted cleanly");

        const auto display = [](Measurement::Definition def, const char *raw) {
            return DeviceReport::measurementText({def, PropertyRead::available(raw), {}}, QLocale::c());
        };
        using namespace PowerFields;
        check(display(voltage, "20000000") == "20 V", "Exact integer voltage");
        check(display(voltage, "15400000") == "15.4 V", "Trim fractional zeros");
        check(display(voltage, "16372000") == "16.372 V", "Preserve millivolts");
        check(display(power, "0") == "0 W", "Zero watts");
        check(display(current, "-1") == "0 A", "Avoid negative zero");
        check(display(current, "-1250000") == "-1.25 A", "Signed current");
        check(display(maxCurrent, "-1250000") == "Malformed reported value: -1250000",
              "Current limits do not inherit signed live readings");
        check(display(capacity, "80") == "80%", "Percentage spacing");
    }

    // 3. Synthetic sysfs collection: AC Mains adapter.
    {
        QTemporaryDir dir;
        check(dir.isValid(), "Created temporary dir for Mains test");
        const QString root = dir.path();
        writeTextFile(root + QStringLiteral("/type"), "Mains\n");
        writeTextFile(root + QStringLiteral("/online"), "1\n");

        Device d;
        d.path = root;
        d.subsystem = QStringLiteral("power_supply");
        d.sysname = QStringLiteral("ADP1");

        const int fd = open(QFile::encodeName(root).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        check(fd >= 0, "Opened synthetic power directory");
        if (fd >= 0) {
            const BatteryProperties props = collectPowerSupplyProperties(fd, d);
            check(findField(DeviceReport::powerTab(props, d).document, "Electrical ratings", "Temperature").isEmpty(),
                  "Missing adapter temperature omitted");
            writeTextFile(root + "/temp", "235\n");
            writeTextFile(root + QStringLiteral("/online"), "0\n");
            writeTextFile(root + QStringLiteral("/current_max"), "3000000\n");
            const auto offline = collectPowerSupplyProperties(fd, d);
            close(fd);
            check(findField(DeviceReport::powerTab(offline, d, QLocale::c()).document,
                            "Electrical ratings", "Temperature") == "23.5 °C", "Offline adapter temperature");
            check(DeviceReport::powerTab(offline, d, QLocale::c()).document.text(false)
                      == "Power supply\nStatus: Offline\nSupply type: AC Mains\n\nElectrical ratings\nCurrent: Max 3 A\nTemperature: 23.5 °C",
                  "Offline adapter copy retains group order and omits missing fields");
            check(offline.state.state == ReadState::Available
                      && offline.values.value("online").value == "0"
                      && offline.values.value("current_max").value == "3000000"
                      && !offline.values.contains("capacity"),
                  "Offline supplies retain reported limits and omit battery fields");
            check(props.applicable, "Mains supply is applicable");
            check(props.state.state == ReadState::Available, "Mains supply collection succeeded");
            check(!isPowerSupplyBattery(props, d), "Mains supply is not classified as a battery");
            check(props.values.value(QStringLiteral("online")).value == QStringLiteral("1"),
                  "Mains online state collected");
        }
    }

    // 4. Synthetic sysfs collection: USB-C PD power supply.
    {
        QTemporaryDir dir;
        check(dir.isValid(), "Created temporary dir for USB-C PD test");
        const QString root = dir.path();
        writeTextFile(root + QStringLiteral("/type"), "USB\n");
        writeTextFile(root + QStringLiteral("/online"), "1\n");
        writeTextFile(root + QStringLiteral("/usb_type"), "C [PD] PD_PPS\n");
        writeTextFile(root + QStringLiteral("/scope"), "System\n");
        writeTextFile(root + QStringLiteral("/status"), "Charging\n");
        writeTextFile(root + QStringLiteral("/charge_type"), "Standard\n");
        writeTextFile(root + QStringLiteral("/voltage_min"), "5000000\n");
        writeTextFile(root + QStringLiteral("/voltage_max"), "20000000\n");
        writeTextFile(root + QStringLiteral("/voltage_now"), "20000000\n");
        writeTextFile(root + QStringLiteral("/current_max"), "5000000\n");
        writeTextFile(root + QStringLiteral("/current_now"), "5000000\n");

        Device d;
        d.path = root;
        d.subsystem = QStringLiteral("power_supply");
        d.sysname = QStringLiteral("ucsi-source-psy-USBC000:001");

        const int fd = open(QFile::encodeName(root).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        check(fd >= 0, "Opened synthetic power directory");
        if (fd >= 0) {
            const BatteryProperties props = collectPowerSupplyProperties(fd, d);
            close(fd);
            check(props.applicable && props.state.state == ReadState::Available,
                  "USB-C PD supply collected cleanly");
            check(!isPowerSupplyBattery(props, d), "USB-C PD supply is not classified as a battery");
            check(props.values.value(QStringLiteral("usb_type")).value == QStringLiteral("C [PD] PD_PPS"),
                  "USB-C PD usb_type collected");
            check(props.values.value(QStringLiteral("scope")).value == QStringLiteral("System"),
                  "USB-C PD scope collected");
            check(props.values.value(QStringLiteral("voltage_min")).value == QStringLiteral("5000000")
                      && props.values.value(QStringLiteral("voltage_max")).value == QStringLiteral("20000000")
                      && props.values.value(QStringLiteral("current_max")).value == QStringLiteral("5000000"),
                  "USB-C PD negotiated voltage/current limits collected");

            const auto tab = DeviceReport::powerTab(props, d, QLocale::c());
            const auto supply = ReportInternal::disclosed(tab.document);
            check(findField(supply, "Power supply", "USB type") == formatUsbPowerType("C [PD] PD_PPS")
                      && findField(supply, "Electrical ratings", "Current") == "5 A (max 5 A)",
                  "Published adapter reports retain negotiated protocol and ratings");
            auto limited = props;
            limited.values.remove("voltage_now");
            limited.values["input_current_limit"] = PropertyRead::available("2500000");
            limited.values["input_power_limit"] = PropertyRead::available("45000000");
            limited.values["online"] = PropertyRead::available("2");
            const auto ratings = DeviceReport::powerTab(limited, d, QLocale::c()).document;
            check(findField(ratings, "Electrical ratings", "Voltage") == "5–20 V"
                      && findField(ratings, "Electrical ratings", "Current") == "5 A (max 5 A, input limit 2.5 A)"
                      && findField(ratings, "Electrical ratings", "Power") == "Input limit 45 W"
                      && findField(ratings, "Power supply", "Status").startsWith("Malformed reported value: 2"),
                  "Missing live voltage, negotiated limits and malformed online state");
            check(tab.title == "Power"
                      && findField(tab.document, QStringLiteral("Power supply"), QStringLiteral("Status"))
                          == QStringLiteral("Online · Charging (Standard)")
                      && findField(tab.document, QStringLiteral("Power supply"), QStringLiteral("Supply type"))
                          == QStringLiteral("USB · System")
                      && findField(tab.document, QStringLiteral("Electrical ratings"), QStringLiteral("Voltage"))
                          == QStringLiteral("20 V (range 5–20 V)")
                      && findField(tab.document, QStringLiteral("Electrical ratings"), QStringLiteral("Current"))
                          == QStringLiteral("5 A (max 5 A)"),
                  "Widget-free USB-C PD presentation formats status, supply type, and electrical ratings");
        }
    }

    // 5. Synthetic sysfs collection: Battery with design voltage, capacity level, thresholds & behaviour.
    {
        QTemporaryDir dir;
        check(dir.isValid(), "Created temporary dir for Battery test");
        const QString root = dir.path();
        writeTextFile(root + QStringLiteral("/type"), "Battery\n");
        writeTextFile(root + QStringLiteral("/present"), "1\n");
        writeTextFile(root + QStringLiteral("/status"), "Not charging\n");
        writeTextFile(root + QStringLiteral("/capacity"), "80\n");
        writeTextFile(root + QStringLiteral("/capacity_level"), "Normal\n");
        writeTextFile(root + QStringLiteral("/voltage_now"), "16372000\n");
        writeTextFile(root + QStringLiteral("/voltage_min_design"), "15400000\n");
        writeTextFile(root + QStringLiteral("/charge_control_start_threshold"), "75\n");
        writeTextFile(root + QStringLiteral("/charge_control_end_threshold"), "80\n");
        writeTextFile(root + QStringLiteral("/charge_behaviour"), "[auto] inhibit-charge force-discharge\n");
        writeTextFile(root + QStringLiteral("/energy_full_design"), "70070000\n");
        writeTextFile(root + QStringLiteral("/energy_full"), "69854000\n");
        writeTextFile(root + QStringLiteral("/energy_now"), "55563000\n");
        writeTextFile(root + "/temp", "-25\n");
        writeTextFile(root + QStringLiteral("/cycle_count"), "9\n");

        Device d;
        d.path = root;
        d.subsystem = QStringLiteral("power_supply");
        d.sysname = QStringLiteral("BAT0");

        const int fd = open(QFile::encodeName(root).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        check(fd >= 0, "Opened synthetic power directory");
        if (fd >= 0) {
            const BatteryProperties props = collectPowerSupplyProperties(fd, d);
            close(fd);
            check(props.applicable && props.state.state == ReadState::Available,
                  "Battery collected cleanly");
            check(isPowerSupplyBattery(props, d), "Battery classified as battery");
            check(props.values.value(QStringLiteral("voltage_min_design")).value == QStringLiteral("15400000"),
                  "Battery design voltage collected");
            check(props.values.value(QStringLiteral("capacity_level")).value == QStringLiteral("Normal"),
                  "Battery capacity_level collected");
            check(props.values.value(QStringLiteral("charge_control_start_threshold")).value == QStringLiteral("75")
                      && props.values.value(QStringLiteral("charge_control_end_threshold")).value == QStringLiteral("80")
                      && props.values.value(QStringLiteral("charge_behaviour")).value
                          == QStringLiteral("[auto] inhibit-charge force-discharge"),
                  "Battery charge thresholds and charge behaviour collected");

            const auto tab = DeviceReport::powerTab(props, d, QLocale::c());
            const auto battery = ReportInternal::disclosed(tab.document);
            check(findField(battery, "Current state", "Temperature") == "-2.5 °C"
                      && findField(battery, "Capacity", "Full / Design").contains("99.7% retention")
                      && findField(battery, "Charging control", "Charge behaviour")
                          == formatChargeBehaviour("[auto] inhibit-charge force-discharge"),
                  "Published battery reports retain temperature, retention and charge behaviour");
            check(findField(tab.document, "Current state", "Temperature") == "-2.5 °C",
                  "Battery temperature preserves sign");
            check(tab.title == "Battery"
                      && findField(tab.document, QStringLiteral("Current state"), QStringLiteral("Status"))
                          == QStringLiteral("Present · Not charging")
                      && findField(tab.document, QStringLiteral("Current state"), QStringLiteral("Charge"))
                          == QStringLiteral("80% · Normal")
                      && findField(tab.document, QStringLiteral("Current state"), QStringLiteral("Voltage"))
                          == QStringLiteral("16.372 V (design 15.4 V)")
                      && findField(tab.document, QStringLiteral("Capacity"), QStringLiteral("Full / Design"))
                          == QStringLiteral("69.854 Wh / 70.07 Wh · 99.7% retention (estimate)")
                      && findField(tab.document, QStringLiteral("Capacity"), QStringLiteral("Cycle count"))
                          == QStringLiteral("9")
                      && findField(tab.document, QStringLiteral("Charging control"), QStringLiteral("Charge thresholds"))
                          == QStringLiteral("Start at 75% · Stop at 80%"),
                  "Widget-free battery presentation computes retention, voltage, and charging controls");

            auto unusual = props;
            using PropertyRead::available;
            unusual.values["charge_now"] = available("0");
            unusual.values["charge_full"] = available("5100000");
            unusual.values["charge_full_design"] = available("5000000");
            unusual.values["energy_full_design"] = available("0");
            unusual.values["cycle_count"] = available("0");
            unusual.values["power_now"] = available("-12500000");
            unusual.values["current_now"] = available("-1000000");
            unusual.values["capacity"] = available("101");
            unusual.values["charge_control_end_threshold"] = PropertyRead::failure(EACCES);
            const auto mixed = DeviceReport::powerTab(unusual, d, QLocale::c()).document;
            check(findField(mixed, "Capacity", "Charge remaining") == "0 mAh"
                      && findField(mixed, "Capacity", "Charge full / design") == "5100 mAh / 5000 mAh · 102.0% retention (estimate)"
                      && findField(mixed, "Capacity", "Energy full / design") == "Full: 69.854 Wh · Design: Unavailable (reported value: 0)"
                      && findField(mixed, "Capacity", "Cycle count") == "Unavailable (reported value: 0)",
                  "Separate energy and charge, preserve real zero and exclude sentinel zeros");
            check(findField(mixed, "Current state", "Power / Current") == "-12.5 W · -1 A"
                      && findField(mixed, "Current state", "Charge") == "Malformed reported value: 101 · Normal"
                      && findField(mixed, "Charging control", "Charge thresholds") == "Start at 75% · Stop: Permission denied",
                  "Keep signed readings, malformed percentages and denied thresholds visible");
            for (const auto *key : {"energy_now", "energy_full", "energy_full_design"}) unusual.values.remove(key);
            unusual.values["charge_full"] = PropertyRead::failure(EACCES);
            const auto fallback = DeviceReport::powerTab(unusual, d, QLocale::c()).document;
            check(findField(fallback, "Capacity", "Full / Design") == "Full: Permission denied · Design: 5000 mAh"
                      && !fallback.text(false).contains("retention") && !fallback.text(false).contains(root),
                  "Charge-only fallback never estimates retention from failed reads or copies paths");
            const auto *pair = lookupField(fallback, "Capacity", "Full / Design");
            check(pair && pair->source.startsWith(root + "/charge_full\n" + root + "/charge_full_design\n"),
                  "Charge-only source order and explanatory hint");

            unusual.values.remove("charge_full_design");
            unusual.values["manufacturer"] = PropertyRead::failure(EACCES);
            unusual.values["model_name"] = available("Model X");
            unusual.values["serial_number"] = available("battery-secret");
            const auto partial = DeviceReport::powerTab(unusual, d, QLocale::c()).document;
            const auto safeBattery = ReportInternal::disclosed(partial);
            check(findField(safeBattery, "Battery information", "Model") == "Model X"
                      && findField(safeBattery, "Battery information", "Serial number") == "[redacted]",
                  "Battery model remains available without exposing the serial");
            const auto *single = lookupField(partial, "Capacity", "Full / Design");
            check(single && single->value == "Full: Permission denied"
                      && single->source.startsWith(root + "/charge_full\n")
                      && !single->source.contains("charge_full_design"),
                  "A missing counterpart contributes no tooltip path");
            check(findField(partial, "Battery information", "Manufacturer") == "Permission denied"
                      && findField(partial, "Battery information", "Model") == "Model X",
                  "A valid model does not hide a manufacturer read failure");

            auto custom = props;
            custom.values.insert("charge_type", {ReadState::Available, "Unknown", 0});
            custom.values.insert("health", {ReadState::Available, "Vendor-Health", 0});
            const auto customTab = DeviceReport::powerTab(custom, d, QLocale::c());
            check(findField(customTab.document, "Current state", "Status")
                      == "Present · Not charging · Health: Vendor-Health",
                  "Omit unknown charge types while preserving vendor health strings");
        }
    }

    // 6. Absent removable battery marks dynamic attributes NotApplicable.
    {
        QTemporaryDir dir;
        check(dir.isValid(), "Created temporary dir for absent battery test");
        const QString root = dir.path();
        writeTextFile(root + QStringLiteral("/type"), "Battery\n");
        writeTextFile(root + QStringLiteral("/present"), "0\n");

        Device d;
        d.path = root;
        d.subsystem = QStringLiteral("power_supply");
        d.sysname = QStringLiteral("BAT1");

        const int fd = open(QFile::encodeName(root).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        check(fd >= 0, "Opened synthetic power directory");
        if (fd >= 0) {
            const BatteryProperties props = collectPowerSupplyProperties(fd, d);
            const QHash<QString, Attribute> stale = {
                {QStringLiteral("sysfs/present"), {ReadState::Available, QStringLiteral("1"), 0}}
            };
            const auto changed = collectPowerSupplyProperties(fd, d, stale);
            writeTextFile(root + "/present", "invalid\n");
            const auto bad = collectPowerSupplyProperties(fd, d);
            d.attributes["type"] = PropertyRead::available("Battery");
            const auto denied = collectPowerSupplyProperties(fd, d, {{"sysfs/type", PropertyRead::failure(EACCES)}});
            close(fd);
            check(bad.state.error == EINVAL && !bad.values.contains("capacity")
                      && findField(DeviceReport::powerTab(bad, d).document, "Current state", "Collection status")
                          == "Malformed battery presence value: invalid", "Reject malformed presence before dynamic reads");
            check(denied.state.error == EACCES && isPowerSupplyBattery(denied, d)
                      && findField(DeviceReport::powerTab(denied, d).document, "Current state", "Collection status")
                          == "Permission denied", "Inventory fallback selects the tab without hiding a denied live type");
            check(changed.state.error == EAGAIN && changed.values.isEmpty(),
                  "A cached presence mismatch discards the entire battery snapshot");
            check(props.applicable && props.state.state == ReadState::Available,
                  "Absent battery still succeeds");
            check(props.values.value(QStringLiteral("capacity_level")).state == ReadState::NotApplicable
                      && props.values.value(QStringLiteral("voltage_min_design")).state == ReadState::NotApplicable,
                  "Absent battery dynamic attributes marked NotApplicable");

            const auto tab = DeviceReport::powerTab(props, d, QLocale::c());
            check(tab.document.sections.size() == 1
                      && tab.document.sections.front().title == QStringLiteral("Current state")
                      && tab.document.sections.front().items.size() == 1
                      && findField(tab.document, "Current state", "Status") == QStringLiteral("Absent"),
                  "Widget-free absent battery presentation omits capacity and charging control sections");
        }
    }

    return failures ? 1 : 0;
}
