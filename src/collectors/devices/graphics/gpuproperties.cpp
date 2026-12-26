#include "core/helperprocess.h"
#include "gpuproperties.h"
#include "collectors/devices/devicematch.h"
#include "core/sysfsname.h"
#include "core/propertyreadhelpers.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

#if __has_include(<vulkan/vulkan.h>)
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan.h>
#define QLDM_HAVE_VULKAN_HEADER 1
#endif


using namespace PropertyRead;

namespace {
constexpr int reportLimit = 512 * 1024;
constexpr int budgetMs = 3000;

struct DlHandle {
    void *handle = nullptr;
    explicit DlHandle(void *h = nullptr) : handle(h) {}
    ~DlHandle() { if (handle) dlclose(handle); }
    DlHandle(const DlHandle &) = delete;
    DlHandle &operator=(const DlHandle &) = delete;
};

template <typename Fn>
Fn loadSymbol(void *handle, const char *name)
{
    void *sym = dlsym(handle, name);
    Fn fn = nullptr;
    if (sym) std::memcpy(&fn, &sym, sizeof(fn));
    return fn;
}

QJsonArray toJsonArray(const QStringList &list)
{
    QJsonArray arr;
    for (const QString &s : list) arr.append(s);
    return arr;
}

// --- Vulkan child-process query (loaded via dlopen, matched by exact PCI BDF) ---
#ifdef QLDM_HAVE_VULKAN_HEADER
QString coopMatrixComponentName(uint32_t componentType)
{
    switch (componentType) {
    case 0: return QStringLiteral("FP16");       // VK_COMPONENT_TYPE_FLOAT16_KHR
    case 1: return QStringLiteral("FP32");       // VK_COMPONENT_TYPE_FLOAT32_KHR
    case 2: return QStringLiteral("FP64");       // VK_COMPONENT_TYPE_FLOAT64_KHR
    case 3: return QStringLiteral("INT8");       // VK_COMPONENT_TYPE_SINT8_KHR
    case 7: return QStringLiteral("UINT8");      // VK_COMPONENT_TYPE_UINT8_KHR
    case 1000141000u: return QStringLiteral("BF16"); // VK_COMPONENT_TYPE_BFLOAT16_KHR
    case 1000491002u:                            // VK_COMPONENT_TYPE_FLOAT8_E4M3_EXT
    case 1000491003u: return QStringLiteral("FP8");  // VK_COMPONENT_TYPE_FLOAT8_E5M2_EXT
    case 1000672002u: return QStringLiteral("FP4");  // VK_COMPONENT_TYPE_FLOAT4_E2M1_EXT
    default: return {};
    }
}

QJsonObject vulkanFailure(const QString &status, VkResult result)
{
    return {{QStringLiteral("status"), status}, {QStringLiteral("result"), static_cast<int>(result)}};
}

QJsonObject queryVulkan(const QString &targetBdf)
{
    QJsonObject out;
    if (targetBdf.isEmpty()) {
        out[QStringLiteral("status")] = QStringLiteral("unavailable");
        return out;
    }
    DlHandle lib(dlopen("libvulkan.so.1", RTLD_LAZY | RTLD_LOCAL));
    if (!lib.handle) lib.handle = dlopen("libvulkan.so", RTLD_LAZY | RTLD_LOCAL);
    if (!lib.handle) {
        out[QStringLiteral("status")] = QStringLiteral("no_library");
        return out;
    }

    auto getInstanceProc = loadSymbol<PFN_vkGetInstanceProcAddr>(lib.handle, "vkGetInstanceProcAddr");
    if (!getInstanceProc) return {{QStringLiteral("status"), QStringLiteral("missing_entry_points")}};

    auto enumerateInstanceVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
        getInstanceProc(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
    uint32_t loaderVersion = VK_API_VERSION_1_0;
    if (enumerateInstanceVersion) {
        const VkResult result = enumerateInstanceVersion(&loaderVersion);
        if (result != VK_SUCCESS) return vulkanFailure(QStringLiteral("version_failed"), result);
    }
    if (loaderVersion < VK_API_VERSION_1_1) {
        out[QStringLiteral("status")] = QStringLiteral("unsupported");
        return out;
    }

    auto createInstance = reinterpret_cast<PFN_vkCreateInstance>(
        getInstanceProc(VK_NULL_HANDLE, "vkCreateInstance"));
    if (!createInstance) return {{QStringLiteral("status"), QStringLiteral("missing_entry_points")}};

    VkApplicationInfo appInfo {};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "QLinuxDeviceManager";
    appInfo.apiVersion = loaderVersion;

    VkInstanceCreateInfo createInfo {};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;

    VkInstance instance = VK_NULL_HANDLE;
    const VkResult created = createInstance(&createInfo, nullptr, &instance);
    if (created != VK_SUCCESS) return vulkanFailure(QStringLiteral("init_failed"), created);
    if (instance == VK_NULL_HANDLE) return {{QStringLiteral("status"), QStringLiteral("init_failed")}};

    auto destroyInstance = reinterpret_cast<PFN_vkDestroyInstance>(getInstanceProc(instance, "vkDestroyInstance"));
    struct InstanceGuard {
        VkInstance inst;
        PFN_vkDestroyInstance fn;
        ~InstanceGuard() { if (inst && fn) fn(inst, nullptr); }
    } guard {instance, destroyInstance};

    auto enumDevices = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(
        getInstanceProc(instance, "vkEnumeratePhysicalDevices"));
    auto enumExts = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
        getInstanceProc(instance, "vkEnumerateDeviceExtensionProperties"));
    auto getProps2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
        getInstanceProc(instance, "vkGetPhysicalDeviceProperties2"));
    auto getFeats2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
        getInstanceProc(instance, "vkGetPhysicalDeviceFeatures2"));
    auto getMemProps = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
        getInstanceProc(instance, "vkGetPhysicalDeviceMemoryProperties"));
    auto getQueueProps = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
        getInstanceProc(instance, "vkGetPhysicalDeviceQueueFamilyProperties"));

    if (!enumDevices || !enumExts || !getProps2 || !getFeats2 || !getMemProps || !getQueueProps)
        return {{QStringLiteral("status"), QStringLiteral("missing_entry_points")}};

    uint32_t devCount = 0;
    VkResult result = enumDevices(instance, &devCount, nullptr);
    if (result != VK_SUCCESS) return vulkanFailure(QStringLiteral("devices_failed"), result);
    if (devCount == 0) return {{QStringLiteral("status"), QStringLiteral("no_devices")}};
    devCount = std::min<uint32_t>(devCount, 64);
    QVector<VkPhysicalDevice> devices(static_cast<int>(devCount));
    result = enumDevices(instance, &devCount, devices.data());
    if (result != VK_SUCCESS) return vulkanFailure(QStringLiteral("devices_failed"), result);
    if (devCount == 0) return {{QStringLiteral("status"), QStringLiteral("no_devices")}};

    VkPhysicalDevice matched = VK_NULL_HANDLE;
    QSet<QString> extNames;
    // A failed probe on one device must not hide a later exact PCI match.
    VkResult extensionError = VK_SUCCESS;
    bool extensionLimit = false;

    for (uint32_t i = 0; i < devCount; ++i) {
        VkPhysicalDevice phys = devices.at(static_cast<int>(i));
        uint32_t extCount = 0;
        result = enumExts(phys, nullptr, &extCount, nullptr);
        if (result != VK_SUCCESS) {
            if (extensionError == VK_SUCCESS) extensionError = result;
            continue;
        }
        if (extCount == 0) continue;
        if (extCount > 2048) {
            extensionLimit = true;
            continue;
        }
        QVector<VkExtensionProperties> exts(static_cast<int>(extCount));
        result = enumExts(phys, nullptr, &extCount, exts.data());
        if (result != VK_SUCCESS) {
            if (extensionError == VK_SUCCESS) extensionError = result;
            continue;
        }

        QSet<QString> currentExts;
        bool hasPciBusInfo = false;
        for (uint32_t e = 0; e < extCount; ++e) {
            const char *raw = exts.at(static_cast<int>(e)).extensionName;
            const QString name = QString::fromLatin1(raw, static_cast<int>(strnlen(raw, VK_MAX_EXTENSION_NAME_SIZE)));
            currentExts.insert(name);
            if (name == QLatin1String("VK_EXT_pci_bus_info")) hasPciBusInfo = true;
        }
        if (!hasPciBusInfo) continue;

        VkPhysicalDevicePCIBusInfoPropertiesEXT pciInfo {};
        pciInfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PCI_BUS_INFO_PROPERTIES_EXT;
        VkPhysicalDeviceProperties2 props2 {};
        props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        props2.pNext = &pciInfo;
        getProps2(phys, &props2);

        if (props2.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) continue;

        const QString bdf = QStringLiteral("%1:%2:%3.%4")
                                .arg(pciInfo.pciDomain, 4, 16, QLatin1Char('0'))
                                .arg(pciInfo.pciBus, 2, 16, QLatin1Char('0'))
                                .arg(pciInfo.pciDevice, 2, 16, QLatin1Char('0'))
                                .arg(pciInfo.pciFunction, 1, 16, QLatin1Char('0'));
        if (bdf.compare(targetBdf, Qt::CaseInsensitive) == 0) {
            matched = phys;
            extNames = std::move(currentExts);
            break;
        }
    }

    if (matched == VK_NULL_HANDLE) {
        if (extensionError != VK_SUCCESS)
            return vulkanFailure(QStringLiteral("extensions_failed"), extensionError);
        if (extensionLimit) return {{QStringLiteral("status"), QStringLiteral("extension_limit")}};
        out[QStringLiteral("status")] = QStringLiteral("no_match");
        return out;
    }

    // Query full properties chain.
    VkPhysicalDeviceProperties2 props2 {};
    props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    void **nextProp = &props2.pNext;
    const auto chainProp = [&](auto &s, VkStructureType type) {
        s.sType = type;
        s.pNext = nullptr;
        *nextProp = &s;
        nextProp = &s.pNext;
    };

    VkPhysicalDeviceSubgroupProperties subgroupProps {};
    chainProp(subgroupProps, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES);

    VkPhysicalDeviceMaintenance3Properties maint3Props {};
    chainProp(maint3Props, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES);

    VkPhysicalDeviceProperties2 probe {};
    probe.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    getProps2(matched, &probe);
    const uint32_t devApi = probe.properties.apiVersion;

#ifdef VK_VERSION_1_2
    VkPhysicalDeviceDriverProperties driverProps {};
    const bool queryDriver = devApi >= VK_API_VERSION_1_2
        || extNames.contains(QStringLiteral("VK_KHR_driver_properties"));
    if (queryDriver) chainProp(driverProps, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES);
#endif

#ifdef VK_VERSION_1_3
    VkPhysicalDeviceSubgroupSizeControlProperties subgroupCtrlProps {};
    const bool querySubgroupCtrl = devApi >= VK_API_VERSION_1_3
        || extNames.contains(QStringLiteral("VK_EXT_subgroup_size_control"));
    if (querySubgroupCtrl)
        chainProp(subgroupCtrlProps, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES);
#endif

    getProps2(matched, &props2);

    out[QStringLiteral("status")] = QStringLiteral("ok");
    const VkPhysicalDeviceProperties &p = props2.properties;
    out[QStringLiteral("device_name")] = QString::fromUtf8(
        p.deviceName, static_cast<int>(strnlen(p.deviceName, VK_MAX_PHYSICAL_DEVICE_NAME_SIZE))).trimmed();
    out[QStringLiteral("device_type")] = static_cast<int>(p.deviceType);
    out[QStringLiteral("api_version")] = static_cast<qint64>(p.apiVersion);
    out[QStringLiteral("driver_version")] = static_cast<qint64>(p.driverVersion);

#ifdef VK_VERSION_1_2
    if (queryDriver) {
        const QString dName = QString::fromUtf8(
            driverProps.driverName, static_cast<int>(strnlen(driverProps.driverName, VK_MAX_DRIVER_NAME_SIZE))).trimmed();
        const QString dInfo = QString::fromUtf8(
            driverProps.driverInfo, static_cast<int>(strnlen(driverProps.driverInfo, VK_MAX_DRIVER_INFO_SIZE))).trimmed();
        if (!dName.isEmpty()) out[QStringLiteral("driver_name")] = dName;
        if (!dInfo.isEmpty()) out[QStringLiteral("driver_info")] = dInfo;
        const auto &cv = driverProps.conformanceVersion;
        if (cv.major || cv.minor || cv.subminor || cv.patch) {
            out[QStringLiteral("conformance")] = QStringLiteral("%1.%2.%3.%4")
                                                     .arg(cv.major).arg(cv.minor).arg(cv.subminor).arg(cv.patch);
        }
    }
#endif

    // Features chain (core + FP16/INT8).
    VkPhysicalDeviceFeatures2 feats2 {};
    feats2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
#ifdef VK_VERSION_1_2
    VkPhysicalDeviceShaderFloat16Int8Features f16i8 {};
    const bool queryF16I8 = devApi >= VK_API_VERSION_1_2
        || extNames.contains(QStringLiteral("VK_KHR_shader_float16_int8"));
    if (queryF16I8) {
        f16i8.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES;
        feats2.pNext = &f16i8;
    }
#endif

    getFeats2(matched, &feats2);
    const VkPhysicalDeviceFeatures &f = feats2.features;

    // Rendering capabilities (clean feature names, never raw extension names).
    QStringList renderCaps;
    const bool rtPipe = extNames.contains(QStringLiteral("VK_KHR_ray_tracing_pipeline"));
    const bool rtQuery = extNames.contains(QStringLiteral("VK_KHR_ray_query"));
    if (rtPipe && rtQuery) renderCaps.append(QStringLiteral("Ray Tracing (Pipeline, Ray Query)"));
    else if (rtPipe) renderCaps.append(QStringLiteral("Ray Tracing (Pipeline)"));
    else if (rtQuery) renderCaps.append(QStringLiteral("Ray Tracing (Ray Query)"));
    if (extNames.contains(QStringLiteral("VK_EXT_mesh_shader")))
        renderCaps.append(QStringLiteral("Mesh Shaders"));
    if (extNames.contains(QStringLiteral("VK_KHR_fragment_shading_rate")))
        renderCaps.append(QStringLiteral("Variable Rate Shading"));
    if (f.tessellationShader && f.geometryShader)
        renderCaps.append(QStringLiteral("Tessellation & Geometry"));
    else if (f.tessellationShader)
        renderCaps.append(QStringLiteral("Tessellation"));
    else if (f.geometryShader)
        renderCaps.append(QStringLiteral("Geometry Shaders"));
    if (f.samplerAnisotropy && p.limits.maxSamplerAnisotropy >= 2.0f)
        renderCaps.append(QStringLiteral("%1× Anisotropy").arg(std::llround(p.limits.maxSamplerAnisotropy)));
    out[QStringLiteral("rendering")] = toJsonArray(renderCaps);

    QStringList compression;
    if (f.textureCompressionBC) compression.append(QStringLiteral("BC (DXT)"));
    if (f.textureCompressionETC2) compression.append(QStringLiteral("ETC2"));
    if (f.textureCompressionASTC_LDR) compression.append(QStringLiteral("ASTC"));
    out[QStringLiteral("compression")] = toJsonArray(compression);

    // Compute & AI precisions + subgroup + cooperative matrix.
    QStringList precisions;
    if (f.shaderFloat64) precisions.append(QStringLiteral("FP64"));
    precisions.append(QStringLiteral("FP32"));
#ifdef VK_VERSION_1_2
    if (queryF16I8 && f16i8.shaderFloat16) precisions.append(QStringLiteral("FP16"));
#endif
    if (extNames.contains(QStringLiteral("VK_KHR_shader_bfloat16")))
        precisions.append(QStringLiteral("BF16"));
    if (f.shaderInt64) precisions.append(QStringLiteral("INT64"));
    if (f.shaderInt16) precisions.append(QStringLiteral("INT16"));
#ifdef VK_VERSION_1_2
    if (queryF16I8 && f16i8.shaderInt8) precisions.append(QStringLiteral("INT8"));
#endif
    out[QStringLiteral("precisions")] = toJsonArray(precisions);

    out[QStringLiteral("subgroup_size")] = static_cast<qint64>(subgroupProps.subgroupSize);
#ifdef VK_VERSION_1_3
    if (querySubgroupCtrl && subgroupCtrlProps.minSubgroupSize > 0
        && subgroupCtrlProps.maxSubgroupSize >= subgroupCtrlProps.minSubgroupSize) {
        out[QStringLiteral("subgroup_min")] = static_cast<qint64>(subgroupCtrlProps.minSubgroupSize);
        out[QStringLiteral("subgroup_max")] = static_cast<qint64>(subgroupCtrlProps.maxSubgroupSize);
    }
#endif

#ifdef VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME
    if (extNames.contains(QStringLiteral("VK_KHR_cooperative_matrix"))) {
        out[QStringLiteral("coop_matrix")] = true;
        auto getCoopProps = reinterpret_cast<PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR>(
            getInstanceProc(instance, "vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR"));
        if (getCoopProps) {
            uint32_t cmCount = 0;
            if (getCoopProps(matched, &cmCount, nullptr) == VK_SUCCESS && cmCount > 0) {
                cmCount = std::min<uint32_t>(cmCount, 256);
                QVector<VkCooperativeMatrixPropertiesKHR> cmProps(static_cast<int>(cmCount));
                for (auto &entry : cmProps) {
                    entry = {};
                    entry.sType = VK_STRUCTURE_TYPE_COOPERATIVE_MATRIX_PROPERTIES_KHR;
                }
                if (getCoopProps(matched, &cmCount, cmProps.data()) == VK_SUCCESS) {
                    QStringList cmTypes;
                    for (uint32_t c = 0; c < cmCount; ++c) {
                        const QString t = coopMatrixComponentName(static_cast<uint32_t>(cmProps.at(static_cast<int>(c)).AType));
                        if (!t.isEmpty() && !cmTypes.contains(t)) cmTypes.append(t);
                    }
                    out[QStringLiteral("coop_matrix_types")] = toJsonArray(cmTypes);
                }
            }
        }
    }
#endif

    // Vulkan Video codecs (mapped cleanly to codec names, never raw extension names).
    QStringList vkDecode, vkEncode;
    if (extNames.contains(QStringLiteral("VK_KHR_video_decode_av1"))) vkDecode.append(QStringLiteral("AV1"));
    if (extNames.contains(QStringLiteral("VK_KHR_video_decode_h265"))) vkDecode.append(QStringLiteral("H.265 (HEVC)"));
    if (extNames.contains(QStringLiteral("VK_KHR_video_decode_h264"))) vkDecode.append(QStringLiteral("H.264"));
    if (extNames.contains(QStringLiteral("VK_KHR_video_decode_vp9"))) vkDecode.append(QStringLiteral("VP9"));
    if (extNames.contains(QStringLiteral("VK_KHR_video_encode_av1"))) vkEncode.append(QStringLiteral("AV1"));
    if (extNames.contains(QStringLiteral("VK_KHR_video_encode_h265"))) vkEncode.append(QStringLiteral("H.265 (HEVC)"));
    if (extNames.contains(QStringLiteral("VK_KHR_video_encode_h264"))) vkEncode.append(QStringLiteral("H.264"));
    if (!vkDecode.isEmpty()) out[QStringLiteral("vk_video_decode")] = toJsonArray(vkDecode);
    if (!vkEncode.isEmpty()) out[QStringLiteral("vk_video_encode")] = toJsonArray(vkEncode);

    // Memory heaps & Resizable BAR / unified detection.
    VkPhysicalDeviceMemoryProperties mem {};
    getMemProps(matched, &mem);
    quint64 deviceLocalTotal = 0;
    quint64 deviceLocalHostVisible = 0;
    quint64 hostOnlyTotal = 0;
    for (uint32_t h = 0; h < mem.memoryHeapCount; ++h) {
        const VkMemoryHeap &heap = mem.memoryHeaps[h];
        const bool isDeviceLocal = (heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
        bool hasHostVisible = false;
        for (uint32_t t = 0; t < mem.memoryTypeCount; ++t) {
            if (mem.memoryTypes[t].heapIndex == h
                && (mem.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) {
                hasHostVisible = true;
                break;
            }
        }
        if (isDeviceLocal) {
            deviceLocalTotal += heap.size;
            if (hasHostVisible) deviceLocalHostVisible += heap.size;
        } else {
            hostOnlyTotal += heap.size;
        }
    }
    out[QStringLiteral("mem_device_local")] = static_cast<qint64>(deviceLocalTotal);
    out[QStringLiteral("mem_device_host_visible")] = static_cast<qint64>(deviceLocalHostVisible);
    out[QStringLiteral("mem_host_only")] = static_cast<qint64>(hostOnlyTotal);

    // Hardware queue summary.
    uint32_t qCount = 0;
    getQueueProps(matched, &qCount, nullptr);
    qCount = std::min<uint32_t>(qCount, 64);
    QVector<VkQueueFamilyProperties> queues(static_cast<int>(qCount));
    if (qCount > 0) getQueueProps(matched, &qCount, queues.data());
    uint32_t gfxComputeQueues = 0, gfxOnlyQueues = 0, asyncComputeQueues = 0;
    uint32_t transferQueues = 0, videoDecodeQueues = 0, videoEncodeQueues = 0;
    for (uint32_t q = 0; q < qCount; ++q) {
        const VkQueueFlags flags = queues.at(static_cast<int>(q)).queueFlags;
        const uint32_t cnt = queues.at(static_cast<int>(q)).queueCount;
        const bool hasGfx = (flags & VK_QUEUE_GRAPHICS_BIT) != 0;
        const bool hasComp = (flags & VK_QUEUE_COMPUTE_BIT) != 0;
        const bool hasXfer = (flags & VK_QUEUE_TRANSFER_BIT) != 0;
        const bool hasVidDec = (flags & 0x00000020u) != 0; // VK_QUEUE_VIDEO_DECODE_BIT_KHR
        const bool hasVidEnc = (flags & 0x00000040u) != 0; // VK_QUEUE_VIDEO_ENCODE_BIT_KHR
        if (hasGfx && hasComp) gfxComputeQueues += cnt;
        else if (hasGfx) gfxOnlyQueues += cnt;
        else if (hasComp) asyncComputeQueues += cnt;
        else if (hasXfer && !hasVidDec && !hasVidEnc) transferQueues += cnt;
        if (hasVidDec) videoDecodeQueues += cnt;
        if (hasVidEnc) videoEncodeQueues += cnt;
    }
    QStringList queueSummary;
    if (gfxComputeQueues) queueSummary.append(QStringLiteral("Graphics & Compute (%1)").arg(gfxComputeQueues));
    if (gfxOnlyQueues) queueSummary.append(QStringLiteral("Graphics (%1)").arg(gfxOnlyQueues));
    if (asyncComputeQueues) queueSummary.append(QStringLiteral("Async Compute (%1)").arg(asyncComputeQueues));
    if (transferQueues) queueSummary.append(QStringLiteral("Transfer (%1)").arg(transferQueues));
    if (videoDecodeQueues) queueSummary.append(QStringLiteral("Video Decode (%1)").arg(videoDecodeQueues));
    if (videoEncodeQueues) queueSummary.append(QStringLiteral("Video Encode (%1)").arg(videoEncodeQueues));
    out[QStringLiteral("queues")] = toJsonArray(queueSummary);

    // Core limits.
    const VkPhysicalDeviceLimits &lim = p.limits;
    out[QStringLiteral("max_image_2d")] = static_cast<qint64>(lim.maxImageDimension2D);
    out[QStringLiteral("max_image_3d")] = static_cast<qint64>(lim.maxImageDimension3D);
    out[QStringLiteral("max_fb_width")] = static_cast<qint64>(lim.maxFramebufferWidth);
    out[QStringLiteral("max_fb_height")] = static_cast<qint64>(lim.maxFramebufferHeight);
    out[QStringLiteral("msaa_mask")] = static_cast<qint64>(lim.framebufferColorSampleCounts);
    out[QStringLiteral("max_wg_invocations")] = static_cast<qint64>(lim.maxComputeWorkGroupInvocations);
    out[QStringLiteral("max_wg_x")] = static_cast<qint64>(lim.maxComputeWorkGroupSize[0]);
    out[QStringLiteral("max_wg_y")] = static_cast<qint64>(lim.maxComputeWorkGroupSize[1]);
    out[QStringLiteral("max_wg_z")] = static_cast<qint64>(lim.maxComputeWorkGroupSize[2]);
    out[QStringLiteral("max_shared_mem")] = static_cast<qint64>(lim.maxComputeSharedMemorySize);
    out[QStringLiteral("max_storage_buf")] = static_cast<qint64>(lim.maxStorageBufferRange);
    if (maint3Props.maxMemoryAllocationSize > 0)
        out[QStringLiteral("max_mem_alloc")] = static_cast<qint64>(maint3Props.maxMemoryAllocationSize);

    return out;
}
#else
QJsonObject queryVulkan(const QString &)
{
    return {{QStringLiteral("status"), QStringLiteral("not_built")}};
}
#endif

// --- VA-API child-process query (loaded via dlopen, stable C ABI — no libva-devel needed) ---
void silentVaCallback(void *, const char *) {}

QJsonObject queryVaapi(const QString &renderNode, const QString &renderDevNum)
{
    QJsonObject out;
    if (renderNode.isEmpty()) {
        out[QStringLiteral("status")] = QStringLiteral("unavailable");
        return out;
    }

    DlHandle libva(dlopen("libva.so.2", RTLD_LAZY | RTLD_LOCAL));
    DlHandle libvaDrm(dlopen("libva-drm.so.2", RTLD_LAZY | RTLD_LOCAL));
    if (!libva.handle || !libvaDrm.handle) {
        out[QStringLiteral("status")] = QStringLiteral("no_library");
        return out;
    }

    using VaMsgCb = void (*)(void *, const char *);
    using FnGetDisplayDRM = void *(*)(int);
    using FnSetCallback = VaMsgCb (*)(void *, VaMsgCb, void *);
    using FnInitialize = int (*)(void *, int *, int *);
    using FnTerminate = int (*)(void *);
    using FnQueryVendor = const char *(*)(void *);
    using FnMaxNum = int (*)(void *);
    using FnQueryProfiles = int (*)(void *, int *, int *);
    using FnQueryEntrypoints = int (*)(void *, int, int *, int *);

    auto vaGetDisplayDRM = loadSymbol<FnGetDisplayDRM>(libvaDrm.handle, "vaGetDisplayDRM");
    auto vaSetErrorCallback = loadSymbol<FnSetCallback>(libva.handle, "vaSetErrorCallback");
    auto vaSetInfoCallback = loadSymbol<FnSetCallback>(libva.handle, "vaSetInfoCallback");
    auto vaInitialize = loadSymbol<FnInitialize>(libva.handle, "vaInitialize");
    auto vaTerminate = loadSymbol<FnTerminate>(libva.handle, "vaTerminate");
    auto vaQueryVendorString = loadSymbol<FnQueryVendor>(libva.handle, "vaQueryVendorString");
    auto vaMaxNumProfiles = loadSymbol<FnMaxNum>(libva.handle, "vaMaxNumProfiles");
    auto vaMaxNumEntrypoints = loadSymbol<FnMaxNum>(libva.handle, "vaMaxNumEntrypoints");
    auto vaQueryConfigProfiles = loadSymbol<FnQueryProfiles>(libva.handle, "vaQueryConfigProfiles");
    auto vaQueryConfigEntrypoints = loadSymbol<FnQueryEntrypoints>(libva.handle, "vaQueryConfigEntrypoints");

    if (!vaGetDisplayDRM || !vaInitialize || !vaTerminate || !vaMaxNumProfiles
        || !vaMaxNumEntrypoints || !vaQueryConfigProfiles || !vaQueryConfigEntrypoints) {
        out[QStringLiteral("status")] = QStringLiteral("no_library");
        return out;
    }

    const auto expected = deviceNumber(renderDevNum);
    if (!expected) {
        out[QStringLiteral("status")] = QStringLiteral("unavailable");
        return out;
    }
    const QByteArray encoded = QFile::encodeName(renderNode);
    constexpr int flags = O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW;
    Descriptor drmFd(open(encoded.constData(), O_RDWR | flags));
    if (drmFd.fd < 0) drmFd.fd = open(encoded.constData(), O_RDONLY | flags);
    if (drmFd.fd < 0) {
        const int error = errno;
        out[QStringLiteral("status")] = (error == EACCES || error == EPERM)
            ? QStringLiteral("permission_denied") : QStringLiteral("open_failed");
        return out;
    }
    struct stat st {};
    if (fstat(drmFd.fd, &st) != 0 || !S_ISCHR(st.st_mode) || st.st_rdev != *expected) {
        out[QStringLiteral("status")] = QStringLiteral("device_mismatch");
        return out;
    }

    void *dpy = vaGetDisplayDRM(drmFd.fd);
    if (!dpy) {
        out[QStringLiteral("status")] = QStringLiteral("init_failed");
        return out;
    }
    if (vaSetErrorCallback) vaSetErrorCallback(dpy, silentVaCallback, nullptr);
    if (vaSetInfoCallback) vaSetInfoCallback(dpy, silentVaCallback, nullptr);

    int majorVer = 0, minorVer = 0;
    if (vaInitialize(dpy, &majorVer, &minorVer) != 0) {
        out[QStringLiteral("status")] = QStringLiteral("init_failed");
        return out;
    }

    struct VaGuard {
        void *dpy;
        FnTerminate fn;
        ~VaGuard() { if (dpy && fn) fn(dpy); }
    } vaGuard {dpy, vaTerminate};

    out[QStringLiteral("status")] = QStringLiteral("ok");
    out[QStringLiteral("version")] = QStringLiteral("%1.%2").arg(majorVer).arg(minorVer);
    if (vaQueryVendorString) {
        if (const char *vendor = vaQueryVendorString(dpy))
            out[QStringLiteral("vendor")] = QString::fromUtf8(vendor, static_cast<int>(strnlen(vendor, 512))).trimmed();
    }

    const int maxProf = std::clamp(vaMaxNumProfiles(dpy), 0, 256);
    const int maxEp = std::clamp(vaMaxNumEntrypoints(dpy), 0, 64);
    QVector<QPair<int, QVector<int>>> pairs;
    if (maxProf > 0 && maxEp > 0) {
        QVector<int> profiles(maxProf);
        int numProfiles = 0;
        if (vaQueryConfigProfiles(dpy, profiles.data(), &numProfiles) == 0 && numProfiles > 0) {
            numProfiles = std::min(numProfiles, maxProf);
            QVector<int> entrypoints(maxEp);
            for (int i = 0; i < numProfiles; ++i) {
                int numEp = 0;
                if (vaQueryConfigEntrypoints(dpy, profiles.at(i), entrypoints.data(), &numEp) == 0 && numEp > 0) {
                    numEp = std::min(numEp, maxEp);
                    QVector<int> eps;
                    eps.reserve(numEp);
                    for (int j = 0; j < numEp; ++j) eps.append(entrypoints.at(j));
                    pairs.append({profiles.at(i), std::move(eps)});
                }
            }
        }
    }

    const GpuVaapiSummary summary = summarizeVaapiProfiles(pairs);
    out[QStringLiteral("decode")] = toJsonArray(summary.decodeCodecs);
    out[QStringLiteral("encode")] = toJsonArray(summary.encodeCodecs);
    out[QStringLiteral("vpp")] = summary.videoProcessing;
    out[QStringLiteral("protected")] = summary.protectedContent;
    return out;
}

HelperReply runGpuHelper(const QString &pciBdf, const QString &renderNode, const QString &renderDevNum)
{
    static HelperProcess helper;
    const QByteArray executable = QFile::encodeName(QCoreApplication::applicationFilePath());
    const QByteArray bdfArg = pciBdf.toLatin1();
    const QByteArray nodeArg = QFile::encodeName(renderNode);
    const QByteArray devArg = renderDevNum.toLatin1();
    const QByteArray parent = QByteArray::number(getpid());
    char *arguments[] = {
        const_cast<char *>(executable.constData()),
        const_cast<char *>("--gpu-query"),
        const_cast<char *>(bdfArg.constData()),
        const_cast<char *>(nodeArg.constData()),
        const_cast<char *>(devArg.constData()),
        const_cast<char *>(parent.constData()),
        nullptr
    };

    return helper.run(arguments, budgetMs, reportLimit, -1, true);
}
} // namespace

int runGpuQueryHelper(const QString &pciBdf, const QString &renderNode, const QString &renderDevNum, qint64 parentPid)
{
    // A subreaper may already have adopted us before the death signal was armed.
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parentPid) return 1;
    if (!renderNode.isEmpty() && !isNumberedSysfsName(renderNode, {"/dev/dri/renderD"})) return 1;

    QJsonObject root;
    root[QStringLiteral("vulkan")] = queryVulkan(pciBdf);
    root[QStringLiteral("vaapi")] = queryVaapi(renderNode, renderDevNum);

    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (bytes.size() > reportLimit) return 1;
    qsizetype offset = 0;
    while (offset < bytes.size()) {
        const ssize_t count = write(STDOUT_FILENO, bytes.constData() + offset,
                                    static_cast<size_t>(bytes.size() - offset));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return 1;
        offset += count;
    }
    return 0;
}

GpuProperties collectGpuProperties(int fd, const Device &device)
{
    GpuProperties result;
    if (!DeviceMatch::gpu(device))
        return result;
    result.applicable = true;

    result.drmNodes = DrmNodeInfo::collectChildren(fd, device.path, DrmNodeInfo::Kind::Graphics);
    if (!result.drmNodes.isEmpty())
        result.sources.insert(QStringLiteral("drm"), device.path + QStringLiteral("/drm"));

#ifndef QLDM_QUERY_HELPERS
    // The embedding executable may have no private command dispatcher.
    result.helperState.state = ReadState::Unsupported;
    return result;
#endif
    QString renderNode;
    QString renderDevNum;
    for (const auto &node : result.drmNodes) {
        if (!node.name.startsWith(QLatin1String("renderD"))) continue;
        renderNode = node.devNode;
        renderDevNum = node.devNumber;
        break;
    }
    const HelperReply reply = runGpuHelper(device.sysname, renderNode, renderDevNum);
    if (reply.error) {
        result.helperState = failure(reply.error);
        return result;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(reply.bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        result.helperState = failure(EPROTO);
        return result;
    }
    result.helperState = available(QString());
    result.report = doc.object();
    result.sources.insert(QStringLiteral("vulkan"),
                          QStringLiteral("Vulkan 1.1+ physical device query matched by PCI BDF %1").arg(device.sysname));
    if (!renderNode.isEmpty()) {
        result.sources.insert(QStringLiteral("vaapi"),
                              QStringLiteral("VA-API query on %1").arg(renderNode));
    }
    return result;
}

QString formatVulkanApiVersion(quint32 raw)
{
    const quint32 major = (raw >> 22) & 0x7fu;
    const quint32 minor = (raw >> 12) & 0x3ffu;
    const quint32 patch = raw & 0xfffu;
    return QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(patch);
}

QString formatVulkanDeviceType(int deviceType)
{
    switch (deviceType) {
    case 1: return QStringLiteral("Integrated GPU");
    case 2: return QStringLiteral("Discrete GPU");
    case 3: return QStringLiteral("Virtual GPU");
    case 4: return QStringLiteral("CPU");
    default: return QStringLiteral("Other GPU");
    }
}

QString formatVulkanMsaa(quint32 sampleCountsMask)
{
    for (const quint32 count : {64u, 32u, 16u, 8u, 4u, 2u}) {
        if (sampleCountsMask & count) return QStringLiteral("%1× MSAA").arg(count);
    }
    return {};
}

GpuVaapiSummary summarizeVaapiProfiles(const QVector<QPair<int, QVector<int>>> &profileEntrypoints)
{
    // Stable VA-API enum constants from <va/va.h>.
    constexpr int kEpVld = 1;
    constexpr int kEpEncSlice = 6;
    constexpr int kEpEncPicture = 7;
    constexpr int kEpEncSliceLp = 8;
    constexpr int kEpVideoProc = 10;
    constexpr int kEpProtected = 14;

    struct CodecState {
        bool present = false;
        int maxBitDepth = 0; // 0 = unspecified, 8/10/12
        bool has444 = false;
        bool has422 = false;
    };

    enum CodecId {
        Av1, Vvc, Hevc, H264, Vp9, Vp8, Jpeg, Mpeg2, Mpeg4, Vc1, CodecCount
    };

    CodecState dec[CodecCount] {};
    CodecState enc[CodecCount] {};
    GpuVaapiSummary result;

    const auto applyProfile = [](CodecState (&arr)[CodecCount], int profile) {
        const auto mark = [&](CodecId id, int bits = 0, bool is444 = false, bool is422 = false) {
            arr[id].present = true;
            if (bits > arr[id].maxBitDepth) arr[id].maxBitDepth = bits;
            arr[id].has444 = arr[id].has444 || is444;
            arr[id].has422 = arr[id].has422 || is422;
        };
        switch (profile) {
        case 0: case 1: mark(Mpeg2); break;                                  // MPEG2 Simple/Main
        case 2: case 3: case 4: mark(Mpeg4); break;                          // MPEG4
        case 5: case 6: case 7: case 13: case 15: case 16: mark(H264, 8); break; // H264
        case 36: mark(H264, 10); break;                                      // H264 High10
        case 40: mark(H264, 8, false, true); break;                          // H264 High422
        case 8: case 9: case 10: mark(Vc1); break;                           // VC1
        case 12: mark(Jpeg); break;                                          // JPEG Baseline
        case 14: mark(Vp8); break;                                           // VP8
        case 17: case 29: mark(Hevc, 8); break;                              // HEVC Main / SccMain
        case 18: case 30: mark(Hevc, 10); break;                             // HEVC Main10 / SccMain10
        case 23: mark(Hevc, 12); break;                                      // HEVC Main12
        case 24: mark(Hevc, 10, false, true); break;                         // HEVC Main422_10
        case 25: mark(Hevc, 12, false, true); break;                         // HEVC Main422_12
        case 26: case 31: mark(Hevc, 8, true); break;                        // HEVC Main444
        case 27: case 34: mark(Hevc, 10, true); break;                       // HEVC Main444_10
        case 28: mark(Hevc, 12, true); break;                                // HEVC Main444_12
        case 19: mark(Vp9, 8); break;                                        // VP9 Profile0
        case 20: mark(Vp9, 8, true); break;                                  // VP9 Profile1 (4:2:2/4:4:4)
        case 21: mark(Vp9, 10); break;                                       // VP9 Profile2 (10-bit)
        case 22: mark(Vp9, 10, true); break;                                 // VP9 Profile3 (10-bit 4:4:4)
        case 32: mark(Av1, 10); break;                                       // AV1 Profile0 (8/10-bit 4:2:0)
        case 33: mark(Av1, 10, true); break;                                 // AV1 Profile1 (8/10-bit 4:4:4)
        case 39: mark(Av1, 12, true); break;                                 // AV1 Profile2 (12-bit)
        case 37: case 38: mark(Vvc, 10); break;                              // VVC Main10
        default: break;
        }
    };

    for (const auto &pair : profileEntrypoints) {
        const int profile = pair.first;
        bool isDecode = false;
        bool isEncode = false;
        for (const int ep : pair.second) {
            if (ep == kEpVld) isDecode = true;
            else if (ep == kEpEncSlice || ep == kEpEncPicture || ep == kEpEncSliceLp) isEncode = true;
            else if (ep == kEpVideoProc) result.videoProcessing = true;
            else if (ep == kEpProtected) result.protectedContent = true;
        }
        if (isDecode) applyProfile(dec, profile);
        if (isEncode) applyProfile(enc, profile);
    }

    static constexpr const char *kNames[CodecCount] = {
        "AV1", "VVC", "H.265 (HEVC)", "H.264", "VP9", "VP8", "JPEG", "MPEG-2", "MPEG-4", "VC-1"
    };
    const auto formatList = [&](const CodecState (&arr)[CodecCount]) -> QStringList {
        QStringList out;
        for (int i = 0; i < CodecCount; ++i) {
            if (!arr[i].present) continue;
            QString label = QString::fromLatin1(kNames[i]);
            QStringList quals;
            if (arr[i].maxBitDepth >= 10) quals.append(QStringLiteral("%1-bit").arg(arr[i].maxBitDepth));
            if (arr[i].has444) quals.append(QStringLiteral("4:4:4"));
            else if (arr[i].has422) quals.append(QStringLiteral("4:2:2"));
            if (!quals.isEmpty()) label += QStringLiteral(" (%1)").arg(quals.join(QStringLiteral(", ")));
            out.append(label);
        }
        return out;
    };

    result.decodeCodecs = formatList(dec);
    result.encodeCodecs = formatList(enc);
    return result;
}
