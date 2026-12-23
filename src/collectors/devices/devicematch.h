#pragma once

#include "collectors/inventory/device.h"

// Pure identity checks. A matching device may still have no readable data.
// Several matches can hold at once (for example a USB network adapter).
namespace DeviceMatch {
inline bool efi(const Device &d) { return d.subsystem == "efivarfs"; }
inline bool power(const Device &d) { return d.subsystem == "power_supply"; }
inline bool network(const Device &d) { return d.subsystem == "net" || d.category == "network"; }
inline bool gpu(const Device &d) { return d.category == "display" && d.subsystem == "pci"; }
inline bool accelerator(const Device &d) { return d.category == "accel" || d.subsystem == "accel"; }
inline bool connector(const Device &d) { return d.subsystem == "drm" && d.sysname.contains('-'); }
inline bool input(const Device &d) { return d.subsystem == "input" && d.sysname.startsWith("input"); }
inline bool videoNode(const Device &d) { return d.subsystem == "video4linux" && d.sysname.startsWith("video"); }
inline bool audio(const Device &d)
{
    return d.category == "audio" || d.subsystem == "sound" || d.subsystem == "hdaudio";
}

// The controller name parser lives with Bluetooth acquisition.
bool bluetooth(const Device &device);
}
