#include "usbpage.h"
#include "terminaltext.h"

PropertyPage usbPropertyPage(const UsbProperties &snapshot, const QString &path, std::size_t columns)
{
    PropertyPage result;
    const auto append = [&](const PropertyPage &page) {
        const int offset = result.text.count('\n');
        result.text += page.text;
        for (int line : page.shadedLines) result.shadedLines.append(offset + line);
    };
    for (const auto &section : usbPropertySections(snapshot, snapshot.values.value("version"),
                                                 snapshot.values.value("speed"), path)) {
        if (!result.text.isEmpty()) result.text += '\n';
        result.text += section.title + '\n';
        append(propertyFieldsPage(section.fields, columns));
    }
    QString note;
    switch (snapshot.kind) {
    case UsbPropertyKind::TypeCPort:
        note = QStringLiteral("Port roles, USB PD capabilities, alternate modes, and cable metadata from the Linux Type-C subsystem.");
        break;
    case UsbPropertyKind::Thunderbolt:
        note = QStringLiteral("Router, link speed, security level, and DMA protection metadata from the Linux Thunderbolt/USB4 subsystem.");
        break;
    case UsbPropertyKind::UsbDevice:
    case UsbPropertyKind::None:
        note = QStringLiteral("Power declarations are not measured consumption. Speed is the kernel-reported link rate.");
        break;
    }
    result.text += '\n';
    for (const auto &line : columns ? wrapTerminalLine(note, columns) : QStringList{note})
        result.text += line + '\n';
    return result;
}
