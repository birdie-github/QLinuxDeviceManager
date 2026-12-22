#pragma once

#include "propertyreadhelpers.h"
#include "sysfsname.h"
#include <QStringList>

// Graphics and compute nodes expose the same sysfs attributes.
struct DrmNodeInfo {
    QString name;
    QString devNode;
    QString devNumber;
    QString sysPath;

    enum class Kind { Graphics, Compute };

    static bool acceptsName(const QString &name, Kind kind)
    {
        if (kind == Kind::Compute) return isNumberedSysfsName(name, {"accel"});
        return isNumberedSysfsName(name, {"card", "renderD"});
    }

    static bool parseDevNumbers(const QString &raw, unsigned int &majorOut, unsigned int &minorOut)
    {
        const QStringList parts = raw.trimmed().split(QLatin1Char(':'));
        if (parts.size() != 2) return false;
        bool okMajor = false, okMinor = false;
        const unsigned int maj = parts.at(0).toUInt(&okMajor, 10);
        const unsigned int min = parts.at(1).toUInt(&okMinor, 10);
        if (!okMajor || !okMinor) return false;
        majorOut = maj;
        minorOut = min;
        return true;
    }

    static DrmNodeInfo read(int fd, const QString &name, const QString &path, Kind kind)
    {
        DrmNodeInfo node{name, {}, {}, path};
        const Attribute number = PropertyRead::readText(fd, "dev");
        if (number.state == ReadState::Available) node.devNumber = number.value;

        const Attribute event = PropertyRead::readText(fd, "uevent");
        if (event.state == ReadState::Available) {
            const QString prefix = QStringLiteral("DEVNAME=");
            for (const QString &line : event.value.split(QLatin1Char('\n'))) {
                if (!line.startsWith(prefix)) continue;
                const QString value = line.mid(prefix.size()).trimmed();
                if (!value.isEmpty() && !value.contains(QStringLiteral(".."))
                    && !value.startsWith(QLatin1Char('/')))
                    node.devNode = QStringLiteral("/dev/") + value;
                break;
            }
        }
        if (node.devNode.isEmpty()) {
            const auto base = kind == Kind::Graphics ? QStringLiteral("/dev/dri/") : QStringLiteral("/dev/accel/");
            node.devNode = base + name;
        }
        return node;
    }
};
