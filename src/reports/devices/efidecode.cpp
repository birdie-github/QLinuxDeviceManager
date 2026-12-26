#include "builders.h"
#include "reports/valueformat.h"
#include "collectors/devices/deviceproperties.h"
#include "efitext.h"
#include <efivardecode.h>
#include <QCoreApplication>
#include <QStringDecoder>
#include <QStringList>
#include <QtEndian>
#include <memory>

namespace {
struct PropertiesDialogText { Q_DECLARE_TR_FUNCTIONS(PropertiesDialog) };

QString possibleText(const QByteArray &payload)
{
    const bool wide = payload.startsWith(QByteArray::fromHex("fffe"))
        || (payload.size() >= 4 && payload.size() % 2 == 0
            && (payload.at(1) == 0 || payload.endsWith(QByteArray(2, '\0'))));
    QByteArrayView bytes(payload);
    const int terminator = wide ? 2 : 1;
    if (bytes.size() >= terminator && bytes.last(terminator) == QByteArray(terminator, '\0'))
        bytes.chop(terminator);
    QStringDecoder decode(wide ? QStringDecoder::Utf16LE : QStringDecoder::Utf8,
                          QStringConverter::Flag::Stateless);
    const QString text = decode(bytes);
    if (decode.hasError()) return {};
    for (auto cp : text.toUcs4())
        if (!QChar::isPrint(cp) && cp != '\n' && cp != '\r' && cp != '\t') return {};
    return text.trimmed().isEmpty() ? QString() : text;
}

void appendNode(QStringList &lines, const evd_node *node, const QByteArray &payload, int depth)
{
    QString value = QString::fromUtf8(evd_text(node));
    const auto kind = evd_node_kind(node);
    if (kind == EVD_UINT || kind == EVD_REFERENCE) {
        QString number = QString::number(qulonglong(evd_uint(node)));
        if (*evd_unit(node)) number += " " + QString::fromUtf8(evd_unit(node));
        value = value.isEmpty() ? number : value + " (" + number + ")";
    } else if (kind == EVD_BYTES) {
        value = QString::fromLatin1(payload.mid(evd_offset(node), evd_length(node)).toHex(' '));
    }
    QString line(depth * 2, ' ');
    line += QString::fromUtf8(evd_field(node));
    if (!value.isEmpty()) line += ": " + value;
    lines.append(line);
    for (size_t i = 0; i < evd_count(node); ++i)
        appendNode(lines, evd_child(node, i), payload, depth + 1);
}

struct Registry {
    std::unique_ptr<evd_registry, decltype(&evd_registry_free)> handle {
        evd_registry_open(nullptr, nullptr), evd_registry_free};
    QString error = handle ? QString() : QString::fromUtf8(evd_error());
};
}

static QString efiDecodedValue(const DeviceProperties &snapshot)
{
    const auto state = snapshot.values.value("efi/hex");
    if (state.state != ReadState::Available) return propertyReadValue(state);
    const QByteArray &bytes = snapshot.efiBytes;
    if (bytes.size() < 4)
        return PropertiesDialogText::tr("Incomplete efivarfs attribute header.") + "\n" + efiHexDump(bytes);
    const auto payload = bytes.mid(4);
    const auto dump = [&] {
        return payload.isEmpty() ? PropertiesDialogText::tr("Empty payload") : efiHexDump(payload);
    };
    if (snapshot.efiTruncated)
        return PropertiesDialogText::tr("Truncated: only the first %1 payload bytes were read.").arg(payload.size()) + "\n\n" + dump();

    static const Registry registry;
    if (!registry.handle)
        return PropertiesDialogText::tr("Cannot open decoder registry: %1").arg(registry.error) + "\n\n" + dump();
    const auto name = snapshot.device.name.toUtf8();
    const auto guid = snapshot.device.properties.value("EFI_VENDOR_GUID").toUtf8();
    const evd_input input {name.constData(), guid.constData(), qFromLittleEndian<quint32>(bytes.constData()),
                           reinterpret_cast<const uint8_t *>(payload.constData()), size_t(payload.size())};
    std::unique_ptr<evd_result, decltype(&evd_result_free)> result {
        evd_decode(registry.handle.get(), &input, nullptr, nullptr), evd_result_free};
    if (!result) return PropertiesDialogText::tr("Decoder error: %1").arg(QString::fromUtf8(evd_error())) + "\n\n" + dump();
    if (evd_result_status(result.get()) == EVD_MALFORMED)
        return PropertiesDialogText::tr("Malformed value at payload offset %1: %2").arg(evd_error_offset(result.get()))
            .arg(QString::fromUtf8(evd_diagnostic(result.get()))) + "\n\n" + dump();
    if (evd_result_status(result.get()) == EVD_UNKNOWN) {
        const QString preview = possibleText(payload);
        return preview.isEmpty() ? dump() : PropertiesDialogText::tr("Possible text: %1").arg(preview) + "\n\n" + dump();
    }
    QStringList lines;
    appendNode(lines, evd_root(result.get()), payload, 0);
    const QString meaning = QString::fromUtf8(evd_meaning(result.get()));
    if (!meaning.isEmpty()) lines << QString() << meaning;
    return lines.join('\n');
}

DeviceReport::Document DeviceReport::efiReport(const DeviceProperties &snapshot, const QString &unavailable)
{
    Document doc;
    doc.mode = Document::Mode::Values;
    const QString value = snapshot.state == ReadState::Available ? efiDecodedValue(snapshot) : unavailable;
    doc.values.append(Value{{}, {}, value, {}, {}, false, true});
    return doc;
}
