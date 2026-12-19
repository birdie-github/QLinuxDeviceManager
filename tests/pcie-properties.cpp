#include "pcieproperties.h"
#include <QByteArray>
#include <QCoreApplication>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <linux/pci_regs.h>

namespace {
void writeLe(QByteArray &buf, int offset, int size, quint32 value)
{
    for (int i = 0; i < size; ++i)
        buf[offset + i] = static_cast<char>((value >> (8 * i)) & 0xffu);
}

PcieConfigReader memoryReader(const QByteArray &buf)
{
    return [&buf](int offset, int size, quint32 &value) -> Attribute {
        if (offset < 0 || size <= 0 || offset + size > buf.size())
            return {ReadState::Error, {}, EMSGSIZE};
        value = 0;
        for (int i = 0; i < size; ++i)
            value |= static_cast<quint32>(static_cast<unsigned char>(buf.at(offset + i))) << (8 * i);
        return {ReadState::Available, {}, 0};
    };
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

    // Synthetic PCIe Root Port (Cap v2) with Slot, ASPM, MPS/MRRS, LTR, and Extended Capabilities.
    QByteArray config(4096, '\0');
    writeLe(config, PCI_COMMAND, 2, PCI_COMMAND_MASTER | PCI_COMMAND_INTX_DISABLE);
    writeLe(config, PCI_STATUS, 2, PCI_STATUS_CAP_LIST);
    writeLe(config, PCI_HEADER_TYPE, 1, PCI_HEADER_TYPE_BRIDGE);
    writeLe(config, PCI_CAPABILITY_LIST, 1, 0x80);

    // PCIe capability at 0x80: v2, Root Port (type 4), Slot Implemented.
    writeLe(config, 0x80, 1, PCI_CAP_ID_EXP);
    writeLe(config, 0x81, 1, 0x00);
    writeLe(config, 0x80 + PCI_EXP_FLAGS, 2, 2u | (4u << 4) | PCI_EXP_FLAGS_SLOT);
    // DEVCAP: MPS 512B (code 2), Ext Tag supported.
    writeLe(config, 0x80 + PCI_EXP_DEVCAP, 4, 2u | PCI_EXP_DEVCAP_EXT_TAG);
    // DEVCTL: MPS 256B (code 1), MRRS 512B (code 2), Ext Tag + Relaxed Ordering + No Snoop enabled.
    writeLe(config, 0x80 + PCI_EXP_DEVCTL, 2,
            PCI_EXP_DEVCTL_PAYLOAD_256B | PCI_EXP_DEVCTL_READRQ_512B
            | PCI_EXP_DEVCTL_EXT_TAG | PCI_EXP_DEVCTL_RELAX_EN | PCI_EXP_DEVCTL_NOSNOOP_EN);
    // LNKCAP: ASPM L0s+L1 (3), L0s exit 4 (512ns-1us), L1 exit 4 (8-16us), Clock PM, Port #3.
    writeLe(config, 0x80 + PCI_EXP_LNKCAP, 4,
            (3u << 10) | (4u << 12) | (4u << 15) | PCI_EXP_LNKCAP_CLKPM | (3u << 24));
    // LNKCTL: ASPM L1 (2), Clock PM enabled.
    writeLe(config, 0x80 + PCI_EXP_LNKCTL, 2, PCI_EXP_LNKCTL_ASPM_L1 | PCI_EXP_LNKCTL_CLKREQ_EN);
    // SLTCAP: Hot-Plug + Surprise, 75 W (75 * 1.0), Physical Slot #5.
    writeLe(config, 0x80 + PCI_EXP_SLTCAP, 4,
            PCI_EXP_SLTCAP_HPC | PCI_EXP_SLTCAP_HPS | (75u << 7) | (5u << 19));
    // DEVCAP2: LTR supported.
    writeLe(config, 0x80 + PCI_EXP_DEVCAP2, 4, PCI_EXP_DEVCAP2_LTR);

    // Extended capability chain: AER (0x100) -> L1 PM Substates (0x148) -> Resizable BAR (0x200).
    writeLe(config, 0x100, 4, PCI_EXT_CAP_ID_ERR | (1u << 16) | (0x148u << 20));
    writeLe(config, 0x148, 4, PCI_EXT_CAP_ID_L1SS | (1u << 16) | (0x200u << 20));
    writeLe(config, 0x200, 4, PCI_EXT_CAP_ID_REBAR | (1u << 16));

    const PcieConfigInfo info = parsePcieConfig(memoryReader(config), QStringLiteral("/sys/test/config"));
    check(info.status.state == ReadState::Available, "Valid PCIe config decodes cleanly");
    check(info.deviceType == 4 && info.capVersion == 2, "Root port and capability v2 decoded");
    check(info.busMaster && info.intxDisabled, "PCI command bits decoded");
    check(info.hasDevCap && info.maxPayloadSupported == 512 && info.maxPayloadConfigured == 256
          && info.maxReadRequest == 512, "MPS and MRRS decoded accurately");
    check(info.extTagSupported && info.extTagEnabled && info.relaxedOrdering && info.noSnoop && info.ltrSupported,
          "Device control/capability flags decoded");
    check(info.hasLinkCap && info.aspmSupport == 3 && info.aspmActive == 2
          && info.l0sExitLatency == 4 && info.l1ExitLatency == 4
          && info.clockPmSupported && info.clockPmEnabled && info.portNumber == 3,
          "Link capabilities, ASPM, latencies, Clock PM and port decoded");
    check(info.slotImplemented && info.hotPlugCapable && info.hotPlugSurprise
          && info.physicalSlotNumber == 5 && std::abs(info.slotPowerLimitWatts - 75.0) < 0.001,
          "Slot capabilities and power limit decoded");
    check(info.extCapabilities == QStringList({QStringLiteral("AER"), QStringLiteral("L1 PM Substates"),
                                               QStringLiteral("Resizable BAR")}),
          "Standard PCIe extended capability headers decoded in order");

    // Loop in standard capability list must be rejected with EPROTO.
    QByteArray loopConfig(256, '\0');
    writeLe(loopConfig, PCI_STATUS, 2, PCI_STATUS_CAP_LIST);
    writeLe(loopConfig, PCI_CAPABILITY_LIST, 1, 0x40);
    writeLe(loopConfig, 0x40, 2, 0x01u | (0x40u << 8));
    const PcieConfigInfo loopInfo = parsePcieConfig(memoryReader(loopConfig), QStringLiteral("/sys/test/config"));
    check(loopInfo.status.state == ReadState::Error && loopInfo.status.error == EPROTO,
          "Cyclic PCI capability list rejected");

    // AER counter parsing.
    PcieAerBucket bucket;
    const QString aerText = QStringLiteral("RxErr 0\nBadTLP 3\nBadDLLP 0\nTimeout 1\nTOTAL_ERR_COR 4\n");
    check(parsePcieAerFile(aerText, QStringLiteral("TOTAL_ERR_COR"), bucket), "Valid AER file parsed");
    check(bucket.present && bucket.total == 4 && bucket.nonZero.size() == 2
          && bucket.nonZero[0].first == QStringLiteral("BadTLP") && bucket.nonZero[0].second == 3
          && bucket.nonZero[1].first == QStringLiteral("Timeout") && bucket.nonZero[1].second == 1,
          "AER total and non-zero breakdown captured");

    PcieAerBucket missing;
    check(!parsePcieAerFile(QStringLiteral("RxErr 0\n"), QStringLiteral("TOTAL_ERR_COR"), missing),
          "AER file without total line is rejected");

    return failures ? 1 : 0;
}
