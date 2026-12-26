#include "icontheme.h"
#include "collectors/inventory/device.h"
#include "receivers/iconroles.h"
#include "receivers/iconfiles.h"
#include <QApplication>
#include <QCoreApplication>
#include <QImage>
#include <QPixmap>
#include <QPointer>
#include <algorithm>

namespace {
const QStringList &roles()
{
    static const QStringList names = ReceiverIcons::treeRoles()
        + QStringList{"system-information", "refresh", "properties"};
    return names;
}
}

IconTheme &IconTheme::instance()
{
    // Release cached GUI resources with QApplication, including fixture applications.
    static QPointer<IconTheme> instance;
    if (!instance) instance = new IconTheme(QCoreApplication::instance());
    return *instance.data();
}
QStringList IconTheme::availableThemes() const
{
    QStringList names;
    for (const auto &directory : ReceiverIcons::themeDirectories()) {
        const QString name = directory.dirName();
        if (names.contains(name)) continue;
        const auto available = [&](const QString &role) {
            for (int size : ReceiverIcons::preferredSizes)
                if (!ReceiverIcons::readThemePng(directory, size, role).isEmpty()) return true;
            return false;
        };
        if (std::any_of(roles().cbegin(), roles().cend(), available)) names.append(name);
    }
    return names;
}
void IconTheme::setTheme(const QString &name)
{
    icons_.clear();
    theme_.clear();
    if (name.isEmpty()) return;
    for (const auto &directory : ReceiverIcons::themeDirectories(name)) {
        for (const auto &role : roles()) {
            QIcon result;
            for (int size : ReceiverIcons::preferredSizes) {
                const auto png = ReceiverIcons::readThemePng(directory, size, role);
                if (png.isEmpty()) continue;
                const auto image = QImage::fromData(png, "PNG");
                if (!image.isNull()) result.addPixmap(QPixmap::fromImage(image));
            }
            if (!result.isNull()) icons_.insert(role, result);
        }
        if (!icons_.isEmpty()) {
            theme_ = name;
            return;
        }
    }
}
QIcon IconTheme::icon(const QString &role, const QString &systemName,
                      QStyle::StandardPixmap fallback, const QString &category) const
{
    auto found = icons_.constFind(role);
    if (found == icons_.cend() && !category.isEmpty()) found = icons_.constFind(category);
    if (found != icons_.cend()) return found.value();
    return QIcon::fromTheme(systemName, QApplication::style()->standardIcon(fallback));
}
QString IconTheme::categoryRole(const QString &category)
{
    return ReceiverIcons::categoryRole(category);
}
QString IconTheme::deviceRole(const Device &device)
{
    return ReceiverIcons::deviceRole(device);
}
