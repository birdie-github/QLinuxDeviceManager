#include "ethernetproperties.h"
#include "genericnetlink.h"
#include <QByteArray>
#include <QCoreApplication>
#include <QLocale>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QThread>
#include <QVector>
#include <cerrno>
#include <linux/ethtool.h>
#include <linux/ethtool_netlink.h>
#include <net/if.h>

namespace {
constexpr unsigned int bitLimit = 4096;

Attribute available(const QString &value)
{
    return {ReadState::Available, value, 0};
}

Attribute failure(int error)
{
    ReadState state = ReadState::Error;
    if (error == EACCES || error == EPERM)
        state = ReadState::PermissionDenied;
    else if (error == ENODEV || error == ENXIO)
        state = ReadState::Removed;
    else if (error == EOPNOTSUPP || error == ENOSYS || error == ENOENT || error == EPROTONOSUPPORT ||
             error == EAFNOSUPPORT)
        state = ReadState::Unsupported;
    else if (error == ENODATA)
        state = ReadState::Unavailable;
    return {state, {}, error};
}

using namespace GenericNetlink;

QByteArray deviceHeader(unsigned int index)
{
    QByteArray header;
    appendAttribute(header, ETHTOOL_A_HEADER_DEV_INDEX,
                    QByteArray(reinterpret_cast<const char *>(&index), sizeof(index)));
    return header;
}

QByteArray headerRequest(int headerAttr, unsigned int index)
{
    QByteArray req;
    appendAttribute(req, headerAttr | NLA_F_NESTED, deviceHeader(index));
    return req;
}

bool matchesDevice(const NetlinkAttributes &items, int headerType, unsigned int index)
{
    bool valid = true;
    const QByteArray *header = findUniqueAttribute(items, headerType, valid);
    NetlinkAttributes fields;
    if (!valid || !header || !parseAttributes(*header, fields))
        return false;
    __u32 found = 0;
    const QByteArray *value = findUniqueAttribute(fields, ETHTOOL_A_HEADER_DEV_INDEX, valid);
    return valid && readNumber(value, found) && found == index;
}

Attribute readIntegerAttribute(const NetlinkAttributes &items, int type, bool byte)
{
    bool valid = true;
    const QByteArray *value = findUniqueAttribute(items, type, valid);
    if (!valid)
        return failure(EPROTO);
    if (!value)
        return failure(ENODATA);
    __u8 small = 0;
    __u32 large = 0;
    if (byte ? !readNumber(value, small) : !readNumber(value, large))
        return failure(EPROTO);
    return available(QString::number(byte ? small : large));
}

bool readOptionalU8(const NetlinkAttributes &items, int type, __u8 &out)
{
    bool valid = true;
    const QByteArray *value = findUniqueAttribute(items, type, valid);
    return valid && value && readNumber(value, out);
}

bool readOptionalU32(const NetlinkAttributes &items, int type, __u32 &out)
{
    bool valid = true;
    const QByteArray *value = findUniqueAttribute(items, type, valid);
    return valid && value && readNumber(value, out);
}

struct ParsedBitset {
    bool ok = false;
    QStringList all;    // All bits present in mask (or all bits when NOMASK).
    QStringList active; // Bits with ETHTOOL_A_BITSET_BIT_VALUE set (or all when NOMASK).
};

ParsedBitset parseBitset(const NetlinkAttributes &items, int type)
{
    ParsedBitset out;
    bool valid = true;
    const QByteArray *data = findUniqueAttribute(items, type, valid);
    if (!valid || !data) return out;
    NetlinkAttributes fields;
    if (!parseAttributes(*data, fields)) return out;
    const QByteArray *nomask = findUniqueAttribute(fields, ETHTOOL_A_BITSET_NOMASK, valid);
    const QByteArray *sizeData = findUniqueAttribute(fields, ETHTOOL_A_BITSET_SIZE, valid);
    const QByteArray *bits = findUniqueAttribute(fields, ETHTOOL_A_BITSET_BITS, valid);
    if (!valid || !bits || (nomask && !nomask->isEmpty())) return out;
    __u32 size = bitLimit;
    if (sizeData && !readNumber(sizeData, size)) return out;
    if (size > bitLimit) return out;
    NetlinkAttributes entries;
    if (!parseAttributes(*bits, entries)) return out;
    if (entries.size() > static_cast<qsizetype>(bitLimit)) return out;
    QSet<__u32> seen;
    for (const NetlinkAttribute &entry : entries) {
        if (QThread::currentThread()->isInterruptionRequested()) return {};
        if (entry.type != ETHTOOL_A_BITSET_BITS_BIT) return {};
        NetlinkAttributes bit;
        if (!parseAttributes(entry.data, bit)) return {};
        __u32 index = 0;
        const QByteArray *indexData = findUniqueAttribute(bit, ETHTOOL_A_BITSET_BIT_INDEX, valid);
        const QByteArray *name = findUniqueAttribute(bit, ETHTOOL_A_BITSET_BIT_NAME, valid);
        const QByteArray *set = findUniqueAttribute(bit, ETHTOOL_A_BITSET_BIT_VALUE, valid);
        if (!valid || !readNumber(indexData, index) || index >= size || seen.contains(index) ||
            (set && !set->isEmpty()))
            return {};
        seen.insert(index);
        QString label;
        if (name) {
            if (name->isEmpty() || name->size() > 128 || !name->endsWith('\0') ||
                name->indexOf('\0') != name->size() - 1)
                return {};
            label = QString::fromUtf8(name->constData(), static_cast<int>(name->size()) - 1);
        }
        if (label.isEmpty()) label = QStringLiteral("bit %1").arg(index);
        out.all.append(label);
        if (nomask || set) out.active.append(label);
    }
    out.ok = true;
    return out;
}

Attribute readLinkModes(const NetlinkAttributes &items, int type, bool supported)
{
    bool valid = true;
    const QByteArray *data = findUniqueAttribute(items, type, valid);
    if (!valid)
        return failure(EPROTO);
    if (!data)
        return failure(ENODATA);
    NetlinkAttributes fields;
    if (!parseAttributes(*data, fields))
        return failure(EPROTO);
    const QByteArray *nomask = findUniqueAttribute(fields, ETHTOOL_A_BITSET_NOMASK, valid);
    const QByteArray *sizeData = findUniqueAttribute(fields, ETHTOOL_A_BITSET_SIZE, valid);
    const QByteArray *bits = findUniqueAttribute(fields, ETHTOOL_A_BITSET_BITS, valid);
    if (!valid || !bits || (nomask && !nomask->isEmpty()) || (supported && nomask))
        return failure(EPROTO);
    __u32 size = bitLimit;
    if (sizeData && !readNumber(sizeData, size))
        return failure(EPROTO);
    if (size > bitLimit)
        return failure(EOVERFLOW);
    NetlinkAttributes entries;
    if (!parseAttributes(*bits, entries))
        return failure(EPROTO);
    if (entries.size() > static_cast<qsizetype>(bitLimit))
        return failure(EOVERFLOW);
    QSet<__u32> seen;
    QStringList names;
    for (const NetlinkAttribute &entry : entries) {
        if (QThread::currentThread()->isInterruptionRequested())
            return failure(ECANCELED);
        if (entry.type != ETHTOOL_A_BITSET_BITS_BIT)
            return failure(EPROTO);
        NetlinkAttributes bit;
        if (!parseAttributes(entry.data, bit))
            return failure(EPROTO);
        __u32 index = 0;
        const QByteArray *indexData = findUniqueAttribute(bit, ETHTOOL_A_BITSET_BIT_INDEX, valid);
        const QByteArray *name = findUniqueAttribute(bit, ETHTOOL_A_BITSET_BIT_NAME, valid);
        const QByteArray *set = findUniqueAttribute(bit, ETHTOOL_A_BITSET_BIT_VALUE, valid);
        if (!valid || !readNumber(indexData, index) || index >= size || seen.contains(index) ||
            (set && !set->isEmpty()))
            return failure(EPROTO);
        seen.insert(index);
        QString label;
        if (name) {
            if (name->isEmpty() || name->size() > 128 || !name->endsWith('\0') ||
                name->indexOf('\0') != name->size() - 1)
                return failure(EPROTO);
            label = QString::fromUtf8(name->constData(), static_cast<int>(name->size()) - 1);
        }
        if (label.isEmpty())
            label = QStringLiteral("bit %1").arg(index);
        // OURS mask = supported bits (every listed entry); PEER NOMASK =
        // advertised bits (every entry). In value/mask form only VALUE bits apply.
        if (supported || nomask || set)
            names.append(label);
    }
    return names.isEmpty() ? failure(ENODATA) : available(names.join('\n'));
}

Attribute queryCarrier(Query &query, __u16 id, const QByteArray &stateRequest, unsigned int index)
{
    NetlinkAttributes state;
    if (query.request(id, ETHTOOL_MSG_LINKSTATE_GET, ETHTOOL_MSG_LINKSTATE_GET_REPLY, stateRequest, state)) {
        return matchesDevice(state, ETHTOOL_A_LINKSTATE_HEADER, index)
                   ? readIntegerAttribute(state, ETHTOOL_A_LINKSTATE_LINK, true)
                   : failure(EPROTO);
    } else
        return failure(query.error());
}

void collectLinkSettings(Query &query, __u16 id, const QByteArray &modesRequest, unsigned int index,
                         EthernetProperties &result)
{
    NetlinkAttributes settings;
    if (query.request(id, ETHTOOL_MSG_LINKMODES_GET, ETHTOOL_MSG_LINKMODES_GET_REPLY, modesRequest,
                      settings)) {
        if (!matchesDevice(settings, ETHTOOL_A_LINKMODES_HEADER, index)) {
            result.speed = result.duplex = result.autoneg = result.supportedModes = result.partnerModes =
                failure(EPROTO);
        } else {
            result.speed = readIntegerAttribute(settings, ETHTOOL_A_LINKMODES_SPEED, false);
            result.duplex = readIntegerAttribute(settings, ETHTOOL_A_LINKMODES_DUPLEX, true);
            result.autoneg = readIntegerAttribute(settings, ETHTOOL_A_LINKMODES_AUTONEG, true);
            result.supportedModes = readLinkModes(settings, ETHTOOL_A_LINKMODES_OURS, true);
            result.partnerModes = readLinkModes(settings, ETHTOOL_A_LINKMODES_PEER, false);
        }
    } else
        result.speed = result.duplex = result.autoneg = result.supportedModes = result.partnerModes =
            failure(query.error());
}

void collectHardwareCapabilities(Query &query, __u16 id, unsigned int index, EthernetProperties &result)
{
    // Link info (physical port, transceiver, MDI-X, PHY address).
    {
        NetlinkAttributes reply;
        if (query.request(id, ETHTOOL_MSG_LINKINFO_GET, ETHTOOL_MSG_LINKINFO_GET_REPLY,
                          headerRequest(ETHTOOL_A_LINKINFO_HEADER, index), reply)
            && matchesDevice(reply, ETHTOOL_A_LINKINFO_HEADER, index)) {
            result.port = readIntegerAttribute(reply, ETHTOOL_A_LINKINFO_PORT, true);
            result.transceiver = readIntegerAttribute(reply, ETHTOOL_A_LINKINFO_TRANSCEIVER, true);
            result.mdix = readIntegerAttribute(reply, ETHTOOL_A_LINKINFO_TP_MDIX, true);
            result.phyAddress = readIntegerAttribute(reply, ETHTOOL_A_LINKINFO_PHYADDR, true);
        }
    }

    // Wake-on-LAN modes.
    {
        NetlinkAttributes reply;
        if (query.request(id, ETHTOOL_MSG_WOL_GET, ETHTOOL_MSG_WOL_GET_REPLY,
                          headerRequest(ETHTOOL_A_WOL_HEADER, index), reply)
            && matchesDevice(reply, ETHTOOL_A_WOL_HEADER, index)) {
            const ParsedBitset bits = parseBitset(reply, ETHTOOL_A_WOL_MODES);
            if (bits.ok) {
                result.wolPresent = true;
                result.wolSupported = bits.all;
                result.wolEnabled = bits.active;
            }
        }
    }

    // Energy Efficient Ethernet (802.3az).
    {
        NetlinkAttributes reply;
        if (query.request(id, ETHTOOL_MSG_EEE_GET, ETHTOOL_MSG_EEE_GET_REPLY,
                          headerRequest(ETHTOOL_A_EEE_HEADER, index), reply)
            && matchesDevice(reply, ETHTOOL_A_EEE_HEADER, index)) {
            __u8 enabled = 0, active = 0, txLpi = 0;
            __u32 timer = 0;
            const bool hasEnabled = readOptionalU8(reply, ETHTOOL_A_EEE_ENABLED, enabled);
            const bool hasActive = readOptionalU8(reply, ETHTOOL_A_EEE_ACTIVE, active);
            if (hasEnabled || hasActive) {
                result.eeePresent = true;
                result.eeeEnabled = enabled != 0;
                result.eeeActive = active != 0;
                if (readOptionalU8(reply, ETHTOOL_A_EEE_TX_LPI_ENABLED, txLpi))
                    result.eeeTxLpiEnabled = txLpi != 0;
                if (readOptionalU32(reply, ETHTOOL_A_EEE_TX_LPI_TIMER, timer))
                    result.eeeTxLpiTimerUs = timer;
            }
        }
    }

    // Flow control / Pause frames.
    {
        NetlinkAttributes reply;
        if (query.request(id, ETHTOOL_MSG_PAUSE_GET, ETHTOOL_MSG_PAUSE_GET_REPLY,
                          headerRequest(ETHTOOL_A_PAUSE_HEADER, index), reply)
            && matchesDevice(reply, ETHTOOL_A_PAUSE_HEADER, index)) {
            __u8 autoneg = 0, rx = 0, tx = 0;
            const bool hasRx = readOptionalU8(reply, ETHTOOL_A_PAUSE_RX, rx);
            const bool hasTx = readOptionalU8(reply, ETHTOOL_A_PAUSE_TX, tx);
            if (hasRx || hasTx) {
                result.pausePresent = true;
                result.pauseRx = rx != 0;
                result.pauseTx = tx != 0;
                if (readOptionalU8(reply, ETHTOOL_A_PAUSE_AUTONEG, autoneg))
                    result.pauseAutoneg = autoneg != 0;
            }
        }
    }

    // Hardware channels / queues.
    {
        NetlinkAttributes reply;
        if (query.request(id, ETHTOOL_MSG_CHANNELS_GET, ETHTOOL_MSG_CHANNELS_GET_REPLY,
                          headerRequest(ETHTOOL_A_CHANNELS_HEADER, index), reply)
            && matchesDevice(reply, ETHTOOL_A_CHANNELS_HEADER, index)) {
            __u32 rx = 0, rxMax = 0, tx = 0, txMax = 0, other = 0, otherMax = 0, comb = 0, combMax = 0;
            const bool any = readOptionalU32(reply, ETHTOOL_A_CHANNELS_RX_COUNT, rx)
                | readOptionalU32(reply, ETHTOOL_A_CHANNELS_RX_MAX, rxMax)
                | readOptionalU32(reply, ETHTOOL_A_CHANNELS_TX_COUNT, tx)
                | readOptionalU32(reply, ETHTOOL_A_CHANNELS_TX_MAX, txMax)
                | readOptionalU32(reply, ETHTOOL_A_CHANNELS_OTHER_COUNT, other)
                | readOptionalU32(reply, ETHTOOL_A_CHANNELS_OTHER_MAX, otherMax)
                | readOptionalU32(reply, ETHTOOL_A_CHANNELS_COMBINED_COUNT, comb)
                | readOptionalU32(reply, ETHTOOL_A_CHANNELS_COMBINED_MAX, combMax);
            if (any && (rx || tx || comb || rxMax || txMax || combMax)) {
                result.channelsPresent = true;
                result.channelsRx = rx; result.channelsRxMax = rxMax;
                result.channelsTx = tx; result.channelsTxMax = txMax;
                result.channelsOther = other; result.channelsOtherMax = otherMax;
                result.channelsCombined = comb; result.channelsCombinedMax = combMax;
            }
        }
    }

    // DMA ring buffers.
    {
        NetlinkAttributes reply;
        if (query.request(id, ETHTOOL_MSG_RINGS_GET, ETHTOOL_MSG_RINGS_GET_REPLY,
                          headerRequest(ETHTOOL_A_RINGS_HEADER, index), reply)
            && matchesDevice(reply, ETHTOOL_A_RINGS_HEADER, index)) {
            __u32 rx = 0, rxMax = 0, tx = 0, txMax = 0;
            const bool any = readOptionalU32(reply, ETHTOOL_A_RINGS_RX, rx)
                | readOptionalU32(reply, ETHTOOL_A_RINGS_RX_MAX, rxMax)
                | readOptionalU32(reply, ETHTOOL_A_RINGS_TX, tx)
                | readOptionalU32(reply, ETHTOOL_A_RINGS_TX_MAX, txMax);
            if (any && (rx || tx)) {
                result.ringsPresent = true;
                result.ringsRx = rx; result.ringsRxMax = rxMax;
                result.ringsTx = tx; result.ringsTxMax = txMax;
            }
        }
    }

    // Active hardware offload features.
    {
        NetlinkAttributes reply;
        if (query.request(id, ETHTOOL_MSG_FEATURES_GET, ETHTOOL_MSG_FEATURES_GET_REPLY,
                          headerRequest(ETHTOOL_A_FEATURES_HEADER, index), reply)
            && matchesDevice(reply, ETHTOOL_A_FEATURES_HEADER, index)) {
            const ParsedBitset bits = parseBitset(reply, ETHTOOL_A_FEATURES_ACTIVE);
            if (bits.ok) result.activeFeatures = bits.active;
        }
    }
}

// Carrier and autonegotiation determine which negotiated values are meaningful.
void applyLinkAvailability(EthernetProperties &result)
{
    if (result.carrier.state == ReadState::Available && result.carrier.value == "0") {
        result.speed = result.duplex = result.partnerModes = {ReadState::NotApplicable, {}, 0};
    } else if (result.carrier.state != ReadState::Available) {
        result.speed = result.duplex = result.partnerModes = result.carrier;
    }
    if (result.autoneg.state == ReadState::Available && result.autoneg.value == "0")
        result.partnerModes = {ReadState::NotApplicable, {}, 0};
}
} // namespace

QString summarizeEthernetLinkModes(const QString &rawModes)
{
    static const QRegularExpression speedModeRe(QStringLiteral("^([0-9]+)base[^/]*/(Full|Half)$"),
                                                QRegularExpression::CaseInsensitiveOption);
    QMap<qulonglong, QSet<QString>> speeds;
    for (const QString &line : rawModes.split('\n', Qt::SkipEmptyParts)) {
        const auto m = speedModeRe.match(line.trimmed());
        if (!m.hasMatch()) continue;
        bool ok = false;
        const qulonglong mbps = m.captured(1).toULongLong(&ok);
        if (ok && mbps > 0) speeds[mbps].insert(m.captured(2).toLower());
    }
    if (speeds.isEmpty()) return rawModes.split('\n', Qt::SkipEmptyParts).join(QStringLiteral(", "));

    QStringList labels;
    bool anyFull = false, anyHalf = false;
    for (auto it = speeds.cbegin(); it != speeds.cend(); ++it) {
        const qulonglong mbps = it.key();
        if (mbps >= 1000) {
            const double gbps = static_cast<double>(mbps) / 1000.0;
            labels.append(QStringLiteral("%1G").arg(QLocale().toString(gbps, 'g', 4)));
        } else {
            labels.append(QStringLiteral("%1M").arg(mbps));
        }
        if (it.value().contains(QLatin1String("full"))) anyFull = true;
        if (it.value().contains(QLatin1String("half"))) anyHalf = true;
    }
    QString duplex;
    if (anyFull && anyHalf) duplex = QCoreApplication::translate("PropertiesDialog", "Full / Half");
    else if (anyFull) duplex = QCoreApplication::translate("PropertiesDialog", "Full");
    else if (anyHalf) duplex = QCoreApplication::translate("PropertiesDialog", "Half");
    return duplex.isEmpty() ? labels.join(QStringLiteral(", "))
                            : QStringLiteral("%1 (%2)").arg(labels.join(QStringLiteral(", ")), duplex);
}

QString summarizeEthernetOffloads(const QStringList &activeFeatures)
{
    if (activeFeatures.isEmpty()) return {};
    const auto has = [&](const char *name) {
        return activeFeatures.contains(QLatin1String(name));
    };
    const auto hasPrefix = [&](const char *prefix) {
        const QLatin1String p(prefix);
        for (const QString &f : activeFeatures)
            if (f.startsWith(p)) return true;
        return false;
    };
    QStringList summary;
    if (has("rx-checksum") || hasPrefix("tx-checksum-"))
        summary.append(QCoreApplication::translate("PropertiesDialog", "Checksum"));
    if (has("tx-tcp-segmentation") || has("tx-tcp6-segmentation"))
        summary.append(QStringLiteral("TSO"));
    if (has("tx-generic-segmentation"))
        summary.append(QStringLiteral("GSO"));
    if (has("rx-gro"))
        summary.append(QStringLiteral("GRO"));
    if (has("rx-lro"))
        summary.append(QStringLiteral("LRO"));
    if (has("rx-hashing"))
        summary.append(QStringLiteral("RSS"));
    if (has("rx-vlan-hw-parse") || has("tx-vlan-hw-insert") || has("rx-vlan-stag-hw-parse"))
        summary.append(QStringLiteral("VLAN"));
    return summary.join(QStringLiteral(", "));
}

EthernetProperties collectEthernetProperties(const QString &name, unsigned int index)
{
    EthernetProperties result;
    result.applicable = true;
    result.scope = available(QString());
    result.source = QStringLiteral("ethtool generic netlink: ifindex %1 (%2)").arg(index).arg(name);
    const QByteArray encoded = name.toUtf8();
    if (encoded.isEmpty() || encoded.size() >= IFNAMSIZ || encoded.contains('\0') || !index) {
        result.invalidate(failure(EINVAL));
        return result;
    }
    if (if_nametoindex(encoded.constData()) != index) {
        result.invalidate(failure(ENODEV));
        return result;
    }
    Query query;
    QByteArray lookup;
    appendAttribute(lookup, CTRL_ATTR_FAMILY_NAME, QByteArray(ETHTOOL_GENL_NAME, sizeof(ETHTOOL_GENL_NAME)));
    NetlinkAttributes family;
    if (!query.request(GENL_ID_CTRL, CTRL_CMD_GETFAMILY, CTRL_CMD_NEWFAMILY, lookup, family)) {
        result.invalidate(failure(query.error()));
        return result;
    }
    bool valid = true;
    __u16 id = 0;
    const QByteArray *idData = findUniqueAttribute(family, CTRL_ATTR_FAMILY_ID, valid);
    if (!valid || !readNumber(idData, id) || id < GENL_MIN_ID) {
        result.invalidate(failure(EPROTO));
        return result;
    }
    const QByteArray stateRequest = headerRequest(ETHTOOL_A_LINKSTATE_HEADER, index);
    const QByteArray modesRequest = headerRequest(ETHTOOL_A_LINKMODES_HEADER, index);
    result.carrier = queryCarrier(query, id, stateRequest, index);
    // Settings and carrier support are independent; a failed carrier query
    // must not hide available capabilities or autonegotiation configuration.
    collectLinkSettings(query, id, modesRequest, index, result);
    collectHardwareCapabilities(query, id, index, result);
    if (result.carrier.state == ReadState::Available) {
        const Attribute afterCarrier = queryCarrier(query, id, stateRequest, index);
        if (afterCarrier.state != ReadState::Available)
            result.invalidate(afterCarrier);
        else if (afterCarrier.value != result.carrier.value)
            result.invalidate(failure(EAGAIN));
    }
    applyLinkAvailability(result);
    if (if_nametoindex(encoded.constData()) != index)
        result.invalidate(failure(ENODEV));
    return result;
}
