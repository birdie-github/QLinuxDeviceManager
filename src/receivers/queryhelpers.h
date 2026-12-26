#pragma once

#include "collectors/devices/cameraproperties.h"
#include "collectors/devices/graphics/gpuproperties.h"
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <optional>

// Run before application construction, settings, or desktop and web startup.
// An engaged result is the child's exit status, including zero.
inline std::optional<int> dispatchHardwareQuery(int argc, char **argv)
{
    if (argc < 2) return std::nullopt;
    const bool gpu = std::strcmp(argv[1], "--gpu-query") == 0;
    if (!gpu && std::strcmp(argv[1], "--camera-query") != 0) return std::nullopt;
    if (argc != 6) return 1;

    char *end = nullptr;
    errno = 0;
    const long parentPid = std::strtol(argv[5], &end, 10);
    if (errno || end == argv[5] || *end || parentPid <= 0 || parentPid > INT_MAX) return 1;
    if (gpu) {
        return runGpuQueryHelper(QString::fromLatin1(argv[2]), QString::fromLocal8Bit(argv[3]),
                                 QString::fromLatin1(argv[4]), parentPid);
    }

    errno = 0;
    const long directory = std::strtol(argv[4], &end, 10);
    if (errno || end == argv[4] || *end || directory < 0 || directory > INT_MAX) return 1;
    return runCameraQueryHelper(static_cast<int>(directory), QString::fromLocal8Bit(argv[2]),
                                QString::fromLocal8Bit(argv[3]), parentPid);
}
