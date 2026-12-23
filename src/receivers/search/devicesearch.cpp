#include "devicesearch.h"
#include "reports/valueformat.h"
#include "collectors/inventory/devicelabel.h"
#include "reports/devices/propertytext.h"
#include "reports/devices/resourceformat.h"
#include "reports/devices/storageformat.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSet>
#include <QStringList>
#include <utility>

namespace {
QString numbers(quint64 value)
{
    return QStringLiteral("%1 0x%2 %3").arg(value).arg(value, 0, 16).arg(value, 16, 16, QLatin1Char('0'));
}
// Only documented numeric fields are interpreted. Serial numbers/names stay literal.
QString numericAliases(const QString &key, const QString &value, const QString &subsystem)
{
    static const QSet<QString> hexKeys {"idVendor", "idProduct", "bcdDevice", "vendor_id", "subsystem_id", "revision_id",
        "ID_VENDOR_ID", "ID_MODEL_ID", "PCI_CLASS", "flags"};
    static const QSet<QString> pciHex {"vendor", "device", "subsystem_vendor", "subsystem_device", "class", "revision"};
    static const QSet<QString> decimalKeys {"busnum", "devnum", "ifindex", "index", "authorized", "present"};
    int base = hexKeys.contains(key) || (subsystem == "pci" && pciHex.contains(key)) ? 16
        : decimalKeys.contains(key) ? 10 : 0;
    QStringList components;
    if (key == "PCI_ID" || key == "PCI_SUBSYS_ID") { base = 16; components = value.split(':'); }
    else if (key == "PRODUCT") { base = 16; components = value.split('/'); }
    else components.append(value);
    if (!base) return {};
    QStringList result;
    for (const QString &part : components) {
        bool ok = false;
        const quint64 number = part.trimmed().toULongLong(&ok, base);
        if (ok) result.append(numbers(number));
    }
    return result.join(' ');
}

void appendStorageSearch(SearchDocument &doc, const StorageProperties &snapshot)
{
    // Preserve native identities and edge order. No alias merging or health synthesis.
    if (!snapshot.applicable) return;
    const auto addField = [&](const StorageField &field) {
        appendSearchField(doc, QCoreApplication::translate("Storage", field.label),
                          storageFieldValue(field), field.source);
    };
    appendSearchField(doc, QCoreApplication::translate("Storage", "Storage snapshot"),
        QCoreApplication::translate("Storage", "Each entity is a separate storage layer; capacities are not added. Health is cached UDisks2 evidence, separate from operational status. Reload never requests SMART updates or self-tests. Deep search includes native metadata only."));
    for (const auto &note : snapshot.notes) addField(note);
    for (const auto &entity : snapshot.entities) {
        appendSearchField(doc, QCoreApplication::translate("Storage", "Storage entity"), entity.id);
        for (const auto &field : entity.fields) addField(field);
    }
    for (const auto &edge : snapshot.links)
        appendSearchField(doc, QCoreApplication::translate("Storage", edge.label), edge.from + "\n→ " + edge.to, edge.source);
}
}
SearchDocument deviceSearchDocument(const SearchRecord &record, const DeviceProperties &p)
{
    SearchDocument doc;
    const Device &d = record.device;
    const auto attribute = [&](const QString &key, const Attribute &a, const QString &source) {
        appendSearchField(doc, key, a.state == ReadState::Available ? a.value : propertyReadValue(a));
        if (a.error) appendSearchField(doc, key, QString::number(a.error));
        if (a.state == ReadState::Available)
            appendSearchField(doc, key, numericAliases(key.section('/', -1), a.value, d.subsystem));
        appendSearchField(doc, key, source);
    };
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Device name"), record.label);
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Device name"), deviceDisplayName(d));
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Original name"), d.name);
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Name source"), d.nameSource);
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Category"), categoryLabel(d.category));
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Category"), d.category);
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Full kernel path"), d.path);
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Parent device path"), d.parentPath);
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Kernel name"), d.sysname);
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Bus / subsystem"), d.subsystem);
    appendSearchField(doc, "DEVTYPE", d.devtype);
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Bound kernel driver"), d.driver);
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Represented by"), d.representedByPath);
    appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Grouped records"), record.groupedPaths);
    for (auto it = d.properties.cbegin(); it != d.properties.cend(); ++it)
        attribute(it.key(), {ReadState::Available, it.value(), 0}, d.propertySources.value(it.key()));
    for (auto it = d.attributes.cbegin(); it != d.attributes.cend(); ++it) attribute(it.key(), it.value(), {});
    // An invalidated read must not contribute partially collected properties.
    if (p.state != ReadState::Available) {
        appendSearchField(doc, QCoreApplication::translate("PropertiesDialog", "Device status"), propertyReadValue({p.state, {}, p.error}));
        return doc;
    }
    for (auto it = p.values.cbegin(); it != p.values.cend(); ++it) attribute(it.key(), it.value(), p.sources.value(it.key()));
    appendStorageSearch(doc, p.storage);
    for (const auto &entry : propertyEntries(p)) {
        // Keep phrase searches such as "installed module version" contiguous.
        const auto label = entry.qualifiedLabel(QStringLiteral(" "));
        appendSearchField(doc, label, entry.value, entry.source);
        if (!entry.explanation.isEmpty()) appendSearchField(doc, label, entry.explanation);
        // The normal dump already carries printable bytes and the truncation notice.
        if (entry.id == "efi/hex" && entry.state == ReadState::Available)
            appendSearchField(doc, label, QString::fromLatin1(p.efiBytes.toHex()));
    }
    const auto stateLabel = QCoreApplication::translate("PropertiesDialog", "PnP device state");
    appendSearchField(doc, stateLabel, p.resources.pnpState);
    appendSearchField(doc, stateLabel, pnpDisabledNotice(p.resources.pnpState));
    for (const DeviceResource &r : p.resources.items) {
        const FormattedResource formatted = formatDeviceResource(r);
        appendSearchField(doc, formatted.type, r.source);
        appendSearchField(doc, formatted.type, numbers(r.start) + ' ' + numbers(r.end) + ' ' + numbers(r.flags));
        appendSearchField(doc, formatted.type, formatted.setting);
        for (const QString &detail : formatted.details)
            appendSearchField(doc, formatted.type, detail);
        if (!r.mode.isEmpty())
            appendSearchField(doc, formatted.type, r.mode);
    }
    for (const ResourceIssue &issue : p.resources.issues) attribute(QCoreApplication::translate("PropertiesDialog", "Resource metadata"), issue.error, issue.source);
    return doc;
}
QString searchDocumentMatch(const SearchDocument &document, const QString &query)
{
    if (query.isEmpty()) return {};
    for (const SearchField &field : document)
        if (field.value.contains(query, Qt::CaseInsensitive) || field.label.contains(query, Qt::CaseInsensitive)) return field.label;
    return {};
}
void DeepSearchWorker::setRequest(QVector<SearchRecord> records, QString query, quint64 revision, quint64 request)
{
    Q_ASSERT(!isRunning());
    records_ = std::move(records);
    query_ = std::move(query);
    revision_ = revision;
    request_ = request;
}
void DeepSearchWorker::run()
{
    Q_ASSERT(isCurrentThread());
    if (revision_ != cachedRevision_) {
        cache_.clear(); cacheBytes_ = 0; cachedRevision_ = revision_;
    }
    SearchBatch batch;
    batch.request = request_;
    batch.total = static_cast<int>(records_.size());
    QElapsedTimer timer;
    timer.start();
    for (const SearchRecord &record : records_) {
        if (isInterruptionRequested()) return;
        const auto cached = cache_.constFind(record.device.path);
        SearchDocument document;
        bool unavailable = false;
        if (cached != cache_.cend() && cached->generation == record.device.generation) {
            document = cached->document;
            unavailable = cached->unavailable;
        } else {
            const DeviceProperties properties = collectDeviceProperties(record.device, CollectionPurpose::DeepSearch);
            if (isInterruptionRequested()) return;
            unavailable = properties.state != ReadState::Available || !properties.resources.issues.isEmpty();
            for (const Attribute &value : properties.values)
                if (value.state == ReadState::PermissionDenied || value.state == ReadState::Error) unavailable = true;
            document = deviceSearchDocument(record, properties);
            qsizetype bytes = 0;
            for (const SearchField &field : document) bytes += 2 * (field.label.size() + field.value.size()) + sizeof(SearchField);
            // Bound cached payload to 64 MiB. Uncached records still get fully searched.
            if (cacheBytes_ + bytes <= 64 * 1024 * 1024) {
                cache_.insert(record.device.path, {record.device.generation, document, unavailable});
                cacheBytes_ += bytes;
            }
        }
        const QString match = searchDocumentMatch(document, query_);
        if (!match.isEmpty()) batch.matches.append({record.device.path, record.device.generation, match});
        ++batch.done;
        if (unavailable) ++batch.unavailable;
        if (timer.elapsed() >= 100 || batch.matches.size() >= 128) {
            emit batchReady(batch);
            batch.matches.clear(); timer.restart();
        }
    }
    emit batchReady(batch);
}
