#pragma once

namespace WebReport {
// Shared CLI entry point for both the standalone headless qlinuxdevicemanager-web
// executable (GUI=OFF, WEB=ON) and qlinuxdevicemanager --web / symlinked
// qlinuxdevicemanager-web (GUI=ON, WEB=ON). Uses QCoreApplication only.
int runWebCli(int argc, char **argv);
} // namespace WebReport
