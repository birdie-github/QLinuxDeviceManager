#pragma once

#include "core/directoryscan.h"
#include "core/naturalsort.h"
#include "core/propertyreadhelpers.h"
#include "core/sysfsname.h"
#include <QFile>
#include <QStringList>
#include <QVector>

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

    static QVector<DrmNodeInfo> collectChildren(int parentFd, const QString &parentPath, Kind kind)
    {
        const bool graphics = kind == Kind::Graphics;
        const char *subdir = graphics ? "drm" : "accel";
        auto directory = PropertyRead::openDirectoryAt(parentFd, subdir);
        if (directory.fd < 0) return {};

        const QString path = parentPath + QLatin1Char('/') + QLatin1String(subdir);
        auto entries = boundedDirectoryNames(path, graphics ? 32 : 16);
        if (entries.error) return {};
        entries.names.removeIf([kind](const QString &name) { return !acceptsName(name, kind); });
        naturalSort(entries.names);

        QVector<DrmNodeInfo> nodes;
        for (const QString &name : entries.names) {
            auto child = PropertyRead::openDirectoryAt(directory.fd, QFile::encodeName(name).constData());
            if (child.fd >= 0)
                nodes.append(read(child.fd, name, path + QLatin1Char('/') + name, kind));
        }
        return nodes;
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
