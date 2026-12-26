#include "device-fixtures.h"
#include "receivers/gui/devicefilter.h"
#include "receivers/gui/devicemodel.h"
#include <QCoreApplication>
#include <QObject>
#include <QPersistentModelIndex>
#include <cstdio>
#include <memory>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) { std::fprintf(stderr, "%s\n", message); ++failures; }
    };
    {
        Device controller;
        controller.path = "/sys/devices/pci-fixture/0000:05:00.0";
        controller.incarnation = "controller";
        controller.sysname = "0000:05:00.0";
        controller.name = "Fixture Ethernet controller";
        controller.subsystem = "pci";
        controller.category = "network";
        Device endpoint = controller;
        endpoint.path += "/net/enp5s0";
        endpoint.incarnation = "interface";
        endpoint.parentPath = controller.path;
        endpoint.subsystem = "net";
        endpoint.sysname = "enp5s0";
        endpoint.hidden = true;
        endpoint.representedByPath = controller.path;
        DeviceModel hierarchy;
        hierarchy.setInventory({endpoint, controller});
        const auto find = [&](const QString &path) {
            for (const auto &record : hierarchy.searchRecords())
                if (record.device.path == path)
                    return hierarchy.findDevice(path, record.device.generation);
            return QModelIndex();
        };
        check(hierarchy.visibleCount() == 1 && !find(endpoint.path).isValid(),
              "Default type view keeps grouped network endpoints hidden");
        hierarchy.setShowInternal(true);
        const auto child = find(endpoint.path);
        check(hierarchy.visibleCount() == 2 && child.isValid()
              && child.parent() == find(controller.path)
              && child.data().toString() == "Network interface [enp5s0]",
              "All Devices nests the interface once under its actual controller with a role label");
        hierarchy.setView(DeviceModel::View::Connection);
        check(find(endpoint.path).parent() == find(controller.path),
              "Connection projection retains actual network ancestry");
        Device acpi;
        acpi.path = "/sys/devices/LNXSYSTM:00";
        acpi.incarnation = "acpi-root";
        acpi.sysname = "LNXSYSTM:00";
        acpi.name = acpi.sysname;
        acpi.subsystem = "acpi";
        acpi.category = "system";
        acpi.hidden = true;
        Device resource = acpi;
        resource.path += "/PNP0C02:0d";
        resource.parentPath = acpi.path;
        resource.incarnation = "acpi-resource";
        resource.sysname = "PNP0C02:0d";
        resource.name = "Motherboard resources";
        resource.hidden = false;
        hierarchy.setView(DeviceModel::View::Type);
        hierarchy.setShowInternal(false);
        hierarchy.setInventory({resource, acpi});
        check(hierarchy.visibleCount() == 2 && find(resource.path).parent() == find(acpi.path),
              "Type view retains hidden ACPI ancestors as context without losing visible descendants");
    }
    Device device = DeviceFixtures::device();
    Device efi = device;
    efi.subsystem = "efivarfs";
    {
        Device first = efi;
        first.path = "/sys/firmware/efi/efivars/BootOrder-00000000-0000-0000-0000-000000000001";
        first.parentPath = "/sys/firmware/efi/efivars";
        first.sysname = "BootOrder-00000000-0000-0000-0000-000000000001";
        first.name = "BootOrder";
        first.category = "efi";
        first.hidden = true;
        Device second = first;
        second.path = "/sys/firmware/efi/efivars/SecureBoot-00000000-0000-0000-0000-000000000001";
        second.sysname = "SecureBoot-00000000-0000-0000-0000-000000000001";
        second.name = "SecureBoot";
        DeviceModel firmware;
        firmware.setView(DeviceModel::View::Connection);
        firmware.setShowInternal(true);
        firmware.setInventory({first, second});
        const auto find = [&](const QString &path) {
            for (const auto &record : firmware.searchRecords())
                if (record.device.path == path) return firmware.findDevice(path, record.device.generation);
            return QModelIndex();
        };
        const auto firstIndex = find(first.path);
        const auto branch = firstIndex.parent();
        check(firstIndex.isValid() && branch == find(second.path).parent()
              && branch.data(DeviceModel::NodeKeyRole).toString() == "firmware:efivars"
              && branch.parent().data(DeviceModel::NodeKeyRole).toString() == "computer",
              "UEFI records share one firmware group beneath the computer");
        check(branch.data(DeviceModel::PathRole).toString().isEmpty()
              && firmware.visibleCount() == 2 && firmware.searchRecords().size() == 2,
              "Firmware grouping creates no device record and preserves variable counts");
        DeviceFilter firmwareFilter;
        firmwareFilter.setSourceModel(&firmware);
        firmwareFilter.setQuery(firstIndex.data().toString(), false);
        check(firmwareFilter.mapFromSource(firstIndex).isValid()
              && firmwareFilter.mapFromSource(branch).isValid(),
              "Searching a UEFI variable retains its firmware group");
        firmware.setShowInternal(false);
        check(firmware.rowCount(firmware.index(0, 0)) == 0,
              "Hiding internal devices removes UEFI variables and their empty group");
        firmware.setShowInternal(true);
        firmware.setInventory({});
        check(firmware.rowCount(firmware.index(0, 0)) == 0,
              "Removing all variables leaves no empty firmware group");
    }
    Device hidden = device;
    hidden.path += "/hidden";
    hidden.hidden = true;
    {
        DeviceModel sorted;
        const QStringList expected {"cpu0", "cpu01", "cpu1", "cpu2", "cpu10",
            "cpu999999999999999999999999", "cpu1000000000000000000000000",
            "nvme0n1p2", "nvme0n1p10", "nvme0n2p1", "nvme0n10p1"};
        QVector<Device> numbered;
        for (auto it = expected.crbegin(); it != expected.crend(); ++it) {
            Device item;
            item.path = "/sys/devices/sort-fixture/" + *it;
            item.incarnation = item.path;
            item.name = item.sysname = *it;
            item.subsystem = "fixture";
            item.category = "other";
            numbered.append(item);
        }
        sorted.setInventory(numbered);
        for (const auto view : {DeviceModel::View::Type, DeviceModel::View::Connection}) {
            sorted.setView(view);
            QStringList actual;
            for (const SearchRecord &record : sorted.searchRecords()) actual.append(record.device.sysname);
            check(actual == expected,
                  "Tree order handles numeric runs, leading-zero ties and numbers beyond integer range");
        }
    }
    DeviceModel model;
    model.setInventory({device, hidden});
    const auto records = model.searchRecords();
    check(records.size() == 1, "Hidden devices are excluded from search inputs");
    if (records.isEmpty()) return 1;
    const auto &record = records.front();
    DeviceFilter filter;
    filter.setSourceModel(&model);
    filter.setQuery("casesensitiveserial", false);
    check(filter.visibleCount() == 0 && filter.rowCount() == 1
          && filter.rowCount(filter.index(0, 0)) == 0, "Name search ignores metadata and empty categories but retains computer root");
    filter.setQuery("casesensitiveserial", true);
    filter.addMatches({{record.device.path, record.device.generation + 1, "ID_SERIAL"}});
    check(filter.visibleCount() == 0, "A stale generation cannot match a reused path");
    filter.addMatches({{record.device.path, record.device.generation, "ID_SERIAL"}});
    check(filter.visibleCount() == 1 && filter.rowCount() == 1, "Deep match retains its category");
    filter.setQuery(record.label.toUpper(), false);
    check(filter.visibleCount() == 1, "Name search uses the exact displayed label, case insensitively");
    filter.setQuery({}, false);
    check(filter.visibleCount() == 1, "Clearing query restores eligible devices");
    model.setShowInternal(true);
    check(model.searchRecords().size() == 2 && filter.visibleCount() == 2, "Internal visibility applies to both modes");
    // Phase 3 projections: bus-qualified identity, real ancestry and synthetic rows.
    Device pci = device;
    pci.driver = "shared";
    pci.driverModule = "owner";
    Device usb = device;
    usb.path = "/sys/devices/usb-fixture";
    usb.name = "USB fixture";
    usb.subsystem = "usb";
    usb.driver = "shared";
    usb.driverModule = "owner";
    Device child = device;
    child.path = pci.path + "/child";
    child.parentPath = pci.path;
    child.name = "Child fixture";
    Device context = pci;
    context.hidden = true;
    model.setShowInternal(false);
    model.setInventory({context, child, usb});
    model.setView(DeviceModel::View::Connection);
    check(model.visibleCount() == 3, "Connection retains hidden ancestor context");
    // Find generations by record identity; presentation ordering is not ownership.
    quint64 childGeneration = 0;
    for (const auto &entry : model.searchRecords())
        if (entry.device.path == child.path) childGeneration = entry.device.generation;
    auto childIndex = model.findDevice(child.path, childGeneration);
    check(childIndex.parent().data(DeviceModel::PathRole).toString() == pci.path,
          "Connection uses actual parent record");
    filter.setQuery("Child fixture", false);
    check(filter.visibleCount() == 2, "Connection filter retains matching device ancestry");
    filter.setQuery({}, false);
    model.setInventory({pci, child, usb});
    for (const auto &entry : model.searchRecords())
        if (entry.device.path == child.path) childGeneration = entry.device.generation;
    model.setView(DeviceModel::View::DevicesByDriver);
    check(model.rowCount(model.index(0, 0)) == 3, "Same driver name on two buses stays distinct from unbound group");
    check(model.visibleCount() == 3 && filter.visibleCount() == 3,
          "Driver groups never inflate device count");
    model.setView(DeviceModel::View::DriversByDevice);
    childIndex = model.findDevice(child.path, childGeneration);
    check(model.rowCount(childIndex) == 2, "Unbound child has separate parent-driver relationship");
    for (int row = 0; row < model.rowCount(childIndex); ++row)
        check(!model.index(row, 0, childIndex).data(DeviceModel::PathRole).isValid(),
              "Synthetic driver rows cannot retarget device Properties");
    check(model.searchRecords().size() == 3 && filter.visibleCount() == 3,
          "Device-centric search/count ignores module rows");
    model.setView(DeviceModel::View::DriversByType);
    check(model.rowCount(model.index(0, 0)) == 1
          && model.rowCount(model.index(0, 0, model.index(0, 0))) == 3,
          "Drivers by type nests bus-qualified groups within category");
    check(model.findDevice(child.path, childGeneration).isValid(), "Instance selection survives view changes");
    Device unknown = pci;
    unknown.driver = "A&B <test>";
    unknown.driverModule.clear();
    model.setInventory({unknown, child, usb});
    model.setView(DeviceModel::View::DriversByDevice);
    quint64 pciGeneration = 0;
    for (const auto &entry : model.searchRecords())
        if (entry.device.path == pci.path) pciGeneration = entry.device.generation;
    const QModelIndex pciIndex = model.findDevice(pci.path, pciGeneration);
    const QModelIndex driverIndex = model.index(0, 0, pciIndex);
    check(driverIndex.data().toString().contains("A&B <test>")
          && driverIndex.data(Qt::ToolTipRole).toString()
              == QStringLiteral("<qt>%1</qt>").arg(driverIndex.data().toString().toHtmlEscaped()),
          "Driver tooltips display literal ampersands and angle brackets");
    check(model.index(0, 0, driverIndex).data().toString().contains("undetermined"),
          "Missing module link does not establish built-in or modular status");
    filter.setQuery("Visible device", false);
    const QModelIndex filteredPci = filter.mapFromSource(pciIndex);
    check(filter.rowCount(filteredPci) == 1 && filter.rowCount(filter.index(0, 0, filteredPci)) == 1,
          "Filtering a device retains its driver and module-status rows");
    filter.setQuery({}, false);
    for (const auto mode : {DeviceModel::View::Type, DeviceModel::View::Connection,
                           DeviceModel::View::DevicesByDriver, DeviceModel::View::DriversByDevice,
                           DeviceModel::View::DriversByType}) {
        model.setView(mode);
        const QModelIndex computer = model.index(0, 0);
        check(model.rowCount() == 1 && computer.data(DeviceModel::NodeKeyRole).toString() == "computer",
              "Every projection has one computer root");
        check(!computer.data(DeviceModel::PathRole).isValid() && !computer.data().toString().isEmpty(),
              "Computer root has a caption and is not a device Properties target");
        check(model.visibleCount() == 3 && model.searchRecords().size() == 3,
              "Computer root is excluded from device counts and search records");
    }
    model.setView(DeviceModel::View::Type);
    check(model.visibleCount() == 3, "Returning to type projection retains same inventory");
    // Live updates keep persistent indexes and replace observed instances.
    int resets = 0;
    int changes = 0;
    QObject observationContext; // Disconnect before the captured counters leave scope.
    QObject::connect(&model, &QAbstractItemModel::modelReset, &observationContext, [&] { ++resets; });
    QObject::connect(&model, &QAbstractItemModel::dataChanged, &observationContext, [&] { ++changes; });
    model.setInventory({pci, child, usb});
    auto currentGeneration = [&](const QString &path) {
        for (const auto &entry : model.searchRecords())
            if (entry.device.path == path) return entry.device.generation;
        return quint64(0);
    };
    pciGeneration = currentGeneration(pci.path);
    QPersistentModelIndex retained(model.findDevice(pci.path, pciGeneration));
    changes = 0;
    model.setInventory({pci, child, usb});
    check(retained.isValid() && changes == 0 && resets == 0,
          "Unchanged live snapshots emit no row data changes or model resets");
    Device renamed = pci;
    renamed.name = "ZZ renamed fixture";
    model.setInventory({renamed, child, usb});
    check(retained.isValid() && retained.data().toString().contains("ZZ renamed"),
          "Rename/reorder preserves persistent instance index");
    QPersistentModelIndex oldChild(model.findDevice(child.path, currentGeneration(child.path)));
    model.setInventory({renamed, child, usb}, {pci.path});
    check(!retained.isValid() && !oldChild.isValid() && !model.device(pci.path, pciGeneration),
          "Remove/add replaces parent and descendant identities even with unchanged inode hints");
    QPersistentModelIndex lost(model.findDevice(usb.path, currentGeneration(usb.path)));
    model.setInventory({renamed, child, usb}, {}, true);
    check(!lost.isValid() && resets == 0, "Event loss invalidates identities through row replacement");
    for (const auto mode : {DeviceModel::View::Type, DeviceModel::View::Connection,
                           DeviceModel::View::DevicesByDriver, DeviceModel::View::DriversByDevice,
                           DeviceModel::View::DriversByType}) {
        model.setView(mode);
        QPersistentModelIndex stable(model.findDevice(usb.path, currentGeneration(usb.path)));
        model.setInventory({renamed, usb});
        check(stable.isValid() && model.visibleCount() == 2, "Removal retains unrelated rows in every projection");
        model.setInventory({renamed, child, usb});
        check(stable.isValid() && model.visibleCount() == 3, "Addition retains unrelated rows in every projection");
    }
    // Resource projections share formatting, retain real ancestry and count
    // unique devices rather than vectors, ranges or repeated type memberships.
    auto resources = DeviceFixtures::resources(pci);
    {
        // Real SATA shape with non-enumerated ata and block directories.
        Device controller = pci;
        controller.path = "/sys/devices/pci0000:00/0000:08:00.0";
        controller.parentPath.clear();
        controller.hidden = true;
        controller.resources.reset();
        Device host = controller;
        host.path = controller.path + "/ata5/host4";
        host.parentPath = controller.path + "/ata5";
        Device disk = child;
        disk.path = host.path + "/target4:0:0/4:0:0:0/block/sda";
        disk.parentPath = host.path + "/target4:0:0/4:0:0:0";
        disk.hidden = false;
        disk.resources = resources;
        DeviceModel topology;
        const auto findDisk = [&] {
            for (const auto &record : topology.searchRecords())
                if (record.device.path == disk.path)
                    return topology.findDevice(disk.path, record.device.generation);
            return QModelIndex();
        };
        for (auto mode : {DeviceModel::View::Connection, DeviceModel::View::ResourcesByConnection}) {
            topology.setView(mode);
            topology.setInventory({controller, host, disk});
            auto index = findDisk();
            check(index.isValid() && topology.visibleCount() == 3
                  && index.parent().data(DeviceModel::PathRole).toString() == host.path
                  && index.parent().parent().data(DeviceModel::PathRole).toString() == controller.path,
                  "Connection views bridge missing directories and retain hidden controller context");
            topology.setShowInternal(true);
            bool originalParent = false;
            for (const auto &record : topology.searchRecords())
                if (record.device.path == host.path) originalParent = record.device.parentPath == host.parentPath;
            check(originalParent, "Connection projection preserves recorded parent metadata");
            topology.setShowInternal(false);
            topology.setInventory({host, disk});
            check(findDisk().parent().parent().data(DeviceModel::NodeKeyRole).toString() == "computer",
                  "Missing controllers fall back to the computer without creating devices");
        }
    }
    Device bus = pci;
    bus.path = "/sys/devices/pci-root";
    bus.name = "Real parent context";
    bus.hidden = true;
    bus.resources.reset();
    pci.resources = resources;
    pci.parentPath = bus.path;
    auto childResources = std::make_shared<DeviceResources>(*resources);
    for (auto &entry : childResources->items)
        entry.source.replace(pci.path, child.path);
    child.resources = childResources;
    // Shared IRQ/range evidence stays on both devices, without conflict inference.
    model.setInventory({bus, pci, child, usb});
    model.setView(DeviceModel::View::ResourcesByType);
    check(model.rowCount(model.index(0, 0)) == 2 && model.visibleCount() == 2
          && model.searchRecords().size() == 2 && filter.visibleCount() == 2,
          "Type view groups memory/IRQ while deduplicating device counts and search inputs");
    pciGeneration = currentGeneration(pci.path);
    auto resourceOwner = model.findDevice(pci.path, pciGeneration);
    auto resourceIndex = model.index(0, 0, resourceOwner);
    check(resourceIndex.data(DeviceModel::ResourceRole).toBool()
          && !resourceIndex.data(DeviceModel::PathRole).isValid()
          && resourceIndex.data(DeviceModel::OwnerPathRole).toString() == pci.path
          && resourceIndex.data(DeviceModel::OwnerGenerationRole).toULongLong() == pciGeneration,
          "Resource rows carry an instance-scoped owner without becoming device records");
    const QString resourceKey = resourceIndex.data(DeviceModel::NodeKeyRole).toString();
    QPersistentModelIndex stableResource(resourceIndex);
    Device cloned = pci;
    cloned.resources = std::make_shared<const DeviceResources>(*resources);
    check(!model.setInventory({bus, cloned, child, usb}) && stableResource.isValid(),
          "Equivalent owned resource snapshots do not rebuild the model");
    check(model.findNode(resourceKey, pci.path, pciGeneration).isValid(),
          "Resource selection restores its exact node by device generation");
    auto changedResources = std::make_shared<DeviceResources>(*resources);
    changedResources->items[0].start = changedResources->items[0].end = 122;
    changedResources->items[0].source = pci.path + "/msi_irqs/122";
    Device reassigned = pci;
    reassigned.resources = changedResources;
    QPersistentModelIndex sameOwner(resourceOwner);
    check(model.setInventory({bus, reassigned, child, usb}) && sameOwner.isValid()
          && !stableResource.isValid() && currentGeneration(pci.path) == pciGeneration,
          "Resource-only changes update assignment rows without replacing the reporting device");
    model.setInventory({bus, pci, child, usb});
    filter.setQuery("121", false);
    check(filter.visibleCount() == 2, "Name filtering finds resource settings and retains both shared owners");
    filter.setQuery({}, false);
    model.setView(DeviceModel::View::ResourcesByConnection);
    resourceOwner = model.findDevice(pci.path, pciGeneration);
    check(resourceOwner.parent().data(DeviceModel::PathRole).toString() == bus.path
          && model.visibleCount() == 3 && model.searchRecords().size() == 3,
          "Connection view retains real hidden ancestry and excludes unrelated no-resource devices");
    childIndex = model.findDevice(child.path, currentGeneration(child.path));
    check(childIndex.parent() == resourceOwner && model.rowCount(childIndex) == 2,
          "Connection view follows recorded parents and adds direct resource children");
    filter.setQuery("121", false);
    check(filter.visibleCount() == 3 && filter.visibleCount() == 3,
          "Resource filtering retains connection-context ancestors and caches count");
    childGeneration = currentGeneration(child.path);
    model.setInventory({bus, pci, usb});
    check(filter.visibleCount() == 2,
          "Filtered visibleCount cache invalidates when source inventory changes");
    filter.setQuery({}, false);
    check(model.visibleCount() == 2 && filter.visibleCount() == 2
          && !model.findDevice(child.path, childGeneration).isValid(),
          "Resource connection updates remove vanished records");
    model.setView(DeviceModel::View::ResourcesByType);
    resourceOwner = model.findDevice(pci.path, pciGeneration);
    QPersistentModelIndex replacedResource(model.index(0, 0, resourceOwner));
    model.setInventory({bus, pci, usb}, {pci.path});
    check(!replacedResource.isValid() && !model.findNode(resourceKey, pci.path, pciGeneration).isValid(),
          "A replaced device cannot inherit resource selection or an old owner generation");
    return failures ? 1 : 0;
}
