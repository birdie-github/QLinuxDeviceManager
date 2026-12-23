#pragma once
#include <QStringList>

namespace DeviceReport::System {
enum class SystemPage { OperatingSystem, Motherboard, Processor, PowerAndClocks, Ram, Dmi };
QStringList systemPageTitles();
QString systemInformationTitle();
QString systemCollectingText();
}
