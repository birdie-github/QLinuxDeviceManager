#include "networkproperties.h"
#include "directoryscan.h"
#include "propertyreadhelpers.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <QByteArray>
#include <QStringList>
#include <QThread>
#include <arpa/inet.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ifaddrs.h>
#include <linux/ethtool.h>
#include <linux/sockios.h>
#include <memory>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace {
Attribute failure(int error)
{
    return {error == EACCES || error == EPERM ? ReadState::PermissionDenied
        : error == ENODEV || error == ENXIO ? ReadState::Removed
        : error == EOPNOTSUPP || error == ENODATA ? ReadState::Unavailable : ReadState::Error, {}, error};
}
Attribute ipText(const sockaddr *address)
{
    if (!address) return {};
    const void *bytes = nullptr;
    if (address->sa_family == AF_INET)
        bytes = &reinterpret_cast<const sockaddr_in *>(address)->sin_addr;
    else if (address->sa_family == AF_INET6)
        bytes = &reinterpret_cast<const sockaddr_in6 *>(address)->sin6_addr;
    else return failure(EAFNOSUPPORT);
    char text[INET6_ADDRSTRLEN];
    if (!inet_ntop(address->sa_family, bytes, text, sizeof(text))) return failure(errno);
    return {ReadState::Available, QString::fromLatin1(text), 0};
}
Attribute permanentAddress(const QByteArray &name)
{
    // ETHTOOL_GPERMADDR is a read-only, unprivileged query. Drivers may report
    // all zeroes when no permanent address is known; that is unavailable evidence.
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return failure(errno);
    constexpr unsigned int addressLimit = 32; // Linux MAX_ADDR_LEN.
    std::unique_ptr<ethtool_perm_addr, decltype(&std::free)> query(
        static_cast<ethtool_perm_addr *>(std::calloc(1, sizeof(ethtool_perm_addr) + addressLimit)), &std::free);
    if (!query) { close(fd); return failure(ENOMEM); }
    query->cmd = ETHTOOL_GPERMADDR;
    query->size = addressLimit;
    ifreq request {};
    std::memcpy(request.ifr_name, name.constData(), static_cast<size_t>(name.size()));
    request.ifr_data = reinterpret_cast<char *>(query.get());
    const int status = ioctl(fd, SIOCETHTOOL, &request);
    const int error = errno;
    close(fd);
    if (status < 0) return failure(error);
    // This collector requests MAC addresses only for Ethernet-style interfaces.
    if (query->size != 6) return {};
    bool nonzero = false;
    QStringList bytes;
    for (unsigned int i = 0; i < query->size; ++i) {
        nonzero = nonzero || query->data[i] != 0;
        bytes.append(QStringLiteral("%1").arg(query->data[i], 2, 16, QLatin1Char('0')));
    }
    return nonzero ? Attribute {ReadState::Available, bytes.join(':'), 0} : Attribute {};
}
}

static NetworkProperties interfaceAddresses(const QString &name, unsigned int index, bool ethernet)
{
    NetworkProperties result;
    const QByteArray encoded = name.toUtf8();
    if (encoded.isEmpty() || encoded.size() >= IFNAMSIZ || encoded.contains('\0') || !index) {
        result.addressState = result.permanentAddress = failure(EINVAL);
        return result;
    }
    if (if_nametoindex(encoded.constData()) != index) {
        result.addressState = result.permanentAddress = failure(ENODEV);
        return result;
    }
    ifaddrs *raw = nullptr;
    if (getifaddrs(&raw) != 0) result.addressState = failure(errno);
    else {
        std::unique_ptr<ifaddrs, decltype(&freeifaddrs)> addresses(raw, &freeifaddrs);
        result.addressState = {ReadState::Available, {}, 0};
        for (const ifaddrs *entry = addresses.get(); entry; entry = entry->ifa_next) {
            if (QThread::currentThread()->isInterruptionRequested()) {
                result.addresses.clear();
                result.addressState = failure(ECANCELED);
                break;
            }
            if (!entry->ifa_name || !entry->ifa_addr) continue;
            // getifaddrs may use the IPv4 address label (e.g. eth0:1) instead
            // of the base interface name. Include these secondary addresses.
            const size_t length = static_cast<size_t>(encoded.size());
            if (std::strcmp(entry->ifa_name, encoded.constData()) != 0
                && !(std::strncmp(entry->ifa_name, encoded.constData(), length) == 0
                     && entry->ifa_name[length] == ':')) continue;
            const int family = entry->ifa_addr->sa_family;
            if (family != AF_INET && family != AF_INET6) continue;
            const Attribute address = ipText(entry->ifa_addr);
            if (address.state != ReadState::Available) {
                result.addresses.clear();
                result.addressState = address;
                break;
            }
            QString text = address.value;
            if (family == AF_INET6) {
                const unsigned int scope = reinterpret_cast<const sockaddr_in6 *>(entry->ifa_addr)->sin6_scope_id;
                if (scope) text += '%' + QString::number(scope);
            }
            const Attribute mask = entry->ifa_netmask && entry->ifa_netmask->sa_family == family
                ? ipText(entry->ifa_netmask) : Attribute {};
            result.addresses.append({family == AF_INET ? QStringLiteral("IPv4") : QStringLiteral("IPv6"), text, mask});
        }
    }
    if (!QThread::currentThread()->isInterruptionRequested())
        result.permanentAddress = ethernet ? permanentAddress(encoded)
            : Attribute {ReadState::NotApplicable, {}, 0};
    if (if_nametoindex(encoded.constData()) != index) {
        result.addresses.clear();
        result.addressState = result.permanentAddress = failure(ENODEV);
    }
    return result;
}

QString formatNetworkAddressWithPrefix(const NetworkAddress &address)
{
    if (address.netmask.state != ReadState::Available || address.netmask.value.isEmpty())
        return address.address;
    const int af = address.family == QLatin1String("IPv4") ? AF_INET
        : address.family == QLatin1String("IPv6") ? AF_INET6 : 0;
    if (!af) return address.address + '/' + address.netmask.value;
    unsigned char bytes[16] {};
    const int byteCount = af == AF_INET ? 4 : 16;
    if (inet_pton(af, address.netmask.value.toLatin1().constData(), bytes) != 1)
        return address.address + '/' + address.netmask.value;
    int prefix = 0;
    bool seenZero = false;
    for (int i = 0; i < byteCount; ++i) {
        for (int bit = 7; bit >= 0; --bit) {
            const bool one = (bytes[i] & (1u << bit)) != 0;
            if (one) {
                if (seenZero) return address.address + '/' + address.netmask.value; // Non-contiguous mask.
                ++prefix;
            } else {
                seenZero = true;
            }
        }
    }
    return address.address + '/' + QString::number(prefix);
}

namespace {
NetworkProperties networkInterface(int fd, const QString &path, const QString &name, CollectionPurpose purpose)
{
    const Attribute index = PropertyRead::readText(fd, "ifindex");
    const Attribute type = PropertyRead::readText(fd, "type");
    bool valid = false;
    const unsigned int number = index.value.toUInt(&valid);
    NetworkProperties result;
    if (index.state == ReadState::Available && valid && number)
        result = interfaceAddresses(name, number, type.state == ReadState::Available && type.value == "1");
    else result.addressState = result.permanentAddress = index.state == ReadState::Available ? PropertyRead::failure(EINVAL) : index;
    result.name = name;
    result.path = path;
    result.linkType = type;
    if (type.state != ReadState::Available) result.permanentAddress = type;
    PropertyRead::readFields(fd, {{"address", result.currentAddress}, {"addr_assign_type", result.assignmentType},
                    {"mtu", result.mtu}});
    if (purpose == CollectionPurpose::Properties && type.state == ReadState::Available && type.value == "1") {
        // ARPHRD_ETHER describes MAC framing and includes Wi-Fi. Check both
        // kernel wireless markers before issuing Ethernet-only ethtool queries.
        bool wireless = false;
        int scopeError = 0;
        for (const char *marker : {"phy80211", "wireless"}) {
            struct stat entry {};
            if (fstatat(fd, marker, &entry, AT_SYMLINK_NOFOLLOW) == 0) wireless = true;
            else if (errno != ENOENT) scopeError = errno;
        }
        if (wireless && index.state == ReadState::Available && valid && number
            && !QThread::currentThread()->isInterruptionRequested()) {
            result.wireless = collectWirelessProperties(name, number, path);
        } else if (!wireless && scopeError) {
            result.ethernet.scope = PropertyRead::failure(scopeError);
            result.ethernet.source = path + "/phy80211; " + path + "/wireless";
        } else if (!wireless && index.state == ReadState::Available && valid && number
            && !QThread::currentThread()->isInterruptionRequested()) {
            result.ethernet = collectEthernetProperties(name, number, path);
        }
    }
    const Attribute afterIndex = PropertyRead::readText(fd, "ifindex");
    const bool indexChanged = index.state == ReadState::Available
        && (afterIndex.state != ReadState::Available || afterIndex.value != index.value);
    if (indexChanged || result.addressState.state == ReadState::Removed || result.permanentAddress.state == ReadState::Removed
        || result.ethernet.scope.state == ReadState::Removed) {
        result.addresses.clear();
        const Attribute error = indexChanged
            ? (afterIndex.state != ReadState::Available ? afterIndex : PropertyRead::failure(EAGAIN)) : PropertyRead::failure(ENODEV);
        result.addressState = result.permanentAddress = result.currentAddress
            = result.assignmentType = result.mtu = error;
        if (result.ethernet.applicable || result.ethernet.scope.state != ReadState::NotApplicable)
            result.ethernet.invalidate(error);
        if (result.wireless.applicable) result.wireless.invalidate(error);
    }
    return result;
}
} // namespace

Attribute collectNetworkInterfaces(int fd, const Device &device, CollectionPurpose purpose,
                                   QVector<NetworkProperties> &interfaces)
{
    auto *thread = QThread::currentThread();
    if (thread->isInterruptionRequested()) return PropertyRead::failure(ECANCELED);
    if (device.subsystem == "net") {
        auto result = networkInterface(fd, device.path, device.sysname, purpose);
        if (thread->isInterruptionRequested()) return PropertyRead::failure(ECANCELED);
        interfaces.append(std::move(result));
        return PropertyRead::available(QString());
    }
    if (device.category != "network") return {};
    // A single net interface is represented by its PCI function in the device
    // tree. Read only that function's direct net directory, never ancestor ports.
    PropertyRead::Descriptor directory(openat(fd, "net", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.fd < 0) return PropertyRead::failure(errno);
    const QString path = device.path + "/net";
    const DirectoryNames entries = boundedDirectoryNames(path, 256);
    if (entries.error) return PropertyRead::failure(entries.error);
    QVector<NetworkProperties> discovered;
    discovered.reserve(entries.names.size());
    for (const QString &name : entries.names) {
        if (thread->isInterruptionRequested()) return PropertyRead::failure(ECANCELED);
        const QByteArray encoded = name.toUtf8();
        PropertyRead::Descriptor interface(openat(directory.fd, encoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (interface.fd < 0) {
            const Attribute error = PropertyRead::failure(errno);
            NetworkProperties unavailable;
            unavailable.name = name;
            unavailable.path = path + '/' + name;
            unavailable.addressState = unavailable.permanentAddress = unavailable.currentAddress
                = unavailable.assignmentType = unavailable.linkType = unavailable.mtu = error;
            discovered.append(std::move(unavailable));
        } else discovered.append(networkInterface(interface.fd, path + '/' + name, name, purpose));
    }
    if (thread->isInterruptionRequested()) return PropertyRead::failure(ECANCELED);
    interfaces = std::move(discovered);
    return PropertyRead::available(QString());
}
