cmake_minimum_required(VERSION 3.19)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/project.json" PROJECT_METADATA)
string(JSON APP_NAME GET "${PROJECT_METADATA}" identity name)
string(JSON APP_VERSION GET "${PROJECT_METADATA}" release version)
string(JSON APP_REPOSITORY GET "${PROJECT_METADATA}" project repository)
string(JSON APP_MINIMUM_QT GET "${PROJECT_METADATA}" platform minimum_qt)
string(JSON APP_CXX_STANDARD GET "${PROJECT_METADATA}" platform cpp_standard)
# Qt encodes API versions as 0xMMmmpp. A major.minor minimum implies patch zero.
string(REPLACE "." ";" APP_QT_VERSION_PARTS "${APP_MINIMUM_QT}")
list(APPEND APP_QT_VERSION_PARTS 0)
list(GET APP_QT_VERSION_PARTS 0 APP_QT_MAJOR)
list(GET APP_QT_VERSION_PARTS 1 APP_QT_MINOR)
list(GET APP_QT_VERSION_PARTS 2 APP_QT_PATCH)
math(EXPR APP_QT_STRICT_VERSION
    "(${APP_QT_MAJOR} << 16) | (${APP_QT_MINOR} << 8) | ${APP_QT_PATCH}"
    OUTPUT_FORMAT HEXADECIMAL)
project(${APP_NAME} VERSION ${APP_VERSION} LANGUAGES CXX)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS project.json)
configure_file(resources/embedded/projectmetadata.h.in generated/projectmetadata.h @ONLY)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "QLinuxDeviceManager supports Linux only")
endif()
set(CMAKE_CXX_STANDARD ${APP_CXX_STANDARD})
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
option(GUI "Build the Qt Widgets desktop frontend" ON)
option(TUI "Build the optional FINAL CUT terminal frontend" OFF)
if(NOT GUI AND NOT TUI)
    message(FATAL_ERROR "Enable at least one frontend with -DGUI=ON or -DTUI=ON")
endif()

find_package(Qt6 ${APP_MINIMUM_QT} REQUIRED COMPONENTS Core Network)
include(GNUInstallDirs)
find_package(PkgConfig REQUIRED)
pkg_check_modules(UDEV REQUIRED IMPORTED_TARGET libudev)
set(QLDM_MISSING_DEPENDENCIES "")
option(KMOD "Use optional libkmod for function descriptions and installed module properties" ON)
if(KMOD)
    pkg_check_modules(KMOD QUIET IMPORTED_TARGET libkmod>=30)
    if(NOT TARGET PkgConfig::KMOD)
        list(APPEND QLDM_MISSING_DEPENDENCIES "libkmod >= 30 (module descriptions and properties)")
    endif()
endif()
# Shared synchronous discovery and naming; neither frontend toolkit belongs here.
set(ACPI_NAME_FILE "${CMAKE_CURRENT_SOURCE_DIR}/resources/external/device-names/acpi-pnp.ids")
qt_add_resources(UEFI_SPELLING_RESOURCES resources/embedded/uefi_spellings.qrc)

add_library(qldm-core STATIC
    ${UEFI_SPELLING_RESOURCES}
    src/inventory/inventory.h src/inventory/inventory.cpp src/inventory/connectionparents.cpp
    src/inventory/typeprojection.h src/inventory/typeprojection.cpp
    src/core/attribute.h
    src/devices/commonproperties.h
    src/reports/devices/propertyentries.h src/reports/devices/propertyentries.cpp
    src/reports/valueformat.h src/reports/valueformat.cpp
    src/devices/commonpropertyreader.h src/devices/commonpropertyreader.cpp
    src/core/fileread.h src/core/fileread.cpp
    src/core/propertyreadhelpers.h src/core/propertyreadhelpers.cpp
    src/core/measurement.h src/core/measurement.cpp
    src/devices/power/powerfields.h
    src/reports/measurementfield.h src/reports/measurementfield.cpp
    src/core/directoryscan.h src/core/naturalsort.h
    src/core/sysfsname.h src/core/sysfsselection.h
    src/reports/system/pagetitles.h src/reports/system/tableresult.h
    src/reports/system/platformformat.h src/reports/system/platformformat.cpp
    src/reports/system/processorformat.h src/reports/system/memoryformat.h
    src/reports/system/processorformat.cpp src/reports/system/memoryformat.cpp
    src/system/secureboot.h src/system/secureboot.cpp
    src/system/smbios.h src/system/smbios.cpp
    src/system/systemproperties.h src/system/cputopology.h
    src/system/internal.h
    src/system/properties.cpp
    src/system/cpu.cpp
    src/system/memory.cpp
    src/system/platform.cpp
    src/inventory/device.h src/inventory/device.cpp src/devices/devicematch.h
    src/inventory/deviceevents.h src/inventory/deviceevents.cpp
    src/system/cpumetadata.h src/system/cpumetadata.cpp
    src/inventory/functionnames.h src/inventory/functionnames.cpp
    src/inventory/acpivendors.h src/inventory/acpivendors.cpp
    src/inventory/devicelabel.h src/inventory/devicelabel.cpp
    src/inventory/efivariables.h src/inventory/efivariables.cpp
    src/inventory/modulenames.h src/inventory/modulenames.cpp
    src/inventory/devicepresentation.h src/inventory/devicepresentation.cpp
    src/devices/deviceresources.h src/devices/deviceresources.cpp
    src/devices/usbproperties.h src/devices/usbproperties.cpp
    src/reports/devices/usb.cpp src/reports/devices/usb.h
    src/devices/efivalue.h src/devices/efivalue.cpp
    src/reports/devices/efitext.cpp src/reports/devices/efitext.h
    src/reports/document.cpp
    src/reports/document.h
    src/reports/tokenlabels.h
    src/reports/system/dmi.cpp
    src/reports/system/motherboard.cpp
    src/reports/system/operatingsystem.cpp
    src/reports/system/pages.h
    src/reports/system/standalone.h
    src/reports/system/powerclocks.cpp
    src/reports/system/processor.cpp
    src/reports/system/ram.cpp
    src/reports/devices/commonpages.h src/reports/devices/commonpages.cpp
    src/reports/devices/resourceformat.h src/reports/devices/resourceformat.cpp
)
target_include_directories(qldm-core PUBLIC src)
target_link_libraries(qldm-core PUBLIC Qt6::Core PRIVATE Qt6::Network PkgConfig::UDEV)
target_compile_definitions(qldm-core PRIVATE
    QT_ENABLE_STRICT_MODE_UP_TO=${APP_QT_STRICT_VERSION})
if(KMOD AND TARGET PkgConfig::KMOD)
    target_link_libraries(qldm-core PRIVATE PkgConfig::KMOD)
    target_compile_definitions(qldm-core PRIVATE QLDM_HAVE_KMOD)
endif()

# Shared with standalone fixtures even when the GUI is disabled.
set(STORAGE_SOURCES
    src/devices/collectionpurpose.h
    src/devices/storage/storageproperties.h
    src/devices/storage/internal.h
    src/devices/storage/storageproperties.cpp
    src/devices/storage/topology.cpp
    src/devices/storage/media.cpp
    src/devices/storage/udisks.cpp
    src/devices/storage/health.cpp
    src/reports/devices/storagepresentation.cpp src/reports/devices/storagepresentation.h
    src/reports/devices/storageformat.cpp src/reports/devices/storageformat.h)
set(NETWORK_PROTOCOL_SOURCES
    src/devices/network/ethernetproperties.cpp src/devices/network/ethernetproperties.h
    src/devices/network/wirelessproperties.cpp src/devices/network/wirelessproperties.h
    src/reports/devices/wirelessformat.cpp src/reports/devices/wirelessformat.h
    src/devices/network/genericnetlink.h)

include(CTest)
if(GUI OR BUILD_TESTING)
    qt_add_resources(REPORT_EXPORT_RESOURCES resources/embedded/report_assets.qrc)
    set(REPORT_EXPORT_SOURCES
        ${REPORT_EXPORT_RESOURCES}
        src/reports/iconcredits.h
        src/export/treesnapshot.h src/export/reportexport.h
        src/export/internal.h
        src/export/redaction.cpp
        src/export/sections.cpp
        src/export/text.cpp
        src/export/html.cpp)
endif()

if(GUI)
    include(cmake/GuiFrontend.cmake)
endif()
install(FILES project.json DESTINATION ${CMAKE_INSTALL_DATADIR}/QLinuxDeviceManager)

# Some static FINAL CUT installations omit transitive dependencies from finalcut.pc.
# Keep these configurable: GPM and the terminal-capability provider vary by build.
set(TUI_FINALCUT_EXTRA_LIBRARIES "" CACHE STRING
    "Additional FINAL CUT link dependencies (semicolon-separated, e.g. gpm;tinfo)")
if(TUI)
    pkg_check_modules(FINALCUT QUIET IMPORTED_TARGET finalcut>=0.9.0)
    if(TARGET PkgConfig::FINALCUT)
        add_executable(qlinuxdevicemanager-tui src/tui/main.cpp
            src/tui/browser.h src/tui/browser.cpp
            src/tui/browsermenu.h src/tui/browsermenu.cpp
            src/tui/modalcombobox.h src/tui/modalcombobox.cpp
            src/tui/systemdialog.h src/tui/systemdialog.cpp
            src/tui/systemsnapshot.h src/tui/systemsnapshot.cpp
            src/tui/report.h src/tui/report.cpp
            src/tui/treeprojection.h src/tui/treeprojection.cpp
            src/tui/inventoryfilter.h src/tui/inventoryfilter.cpp
            src/tui/terminaltext.h src/tui/terminaltext.cpp
            src/tui/propertiesdialog.h src/tui/propertiesdialog.cpp
            src/tui/propertypagecontrol.h
            src/tui/propertiesstatus.h src/tui/propertiesstatus.cpp
            src/reports/devices/inventorydetails.h src/reports/devices/inventorydetails.cpp
            src/tui/devicetree.h src/tui/devicetree.cpp)
        target_link_libraries(qlinuxdevicemanager-tui PRIVATE
            qldm-core PkgConfig::FINALCUT ${TUI_FINALCUT_EXTRA_LIBRARIES})
        target_compile_options(qlinuxdevicemanager-tui PRIVATE -Wall -Wextra -Wpedantic)
        install(TARGETS qlinuxdevicemanager-tui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    elseif(GUI)
        list(APPEND QLDM_MISSING_DEPENDENCIES "FINAL CUT >= 0.9.0 (terminal frontend)")
    else()
        message(FATAL_ERROR "FINAL CUT >= 0.9.0 is required for a TUI-only build")
    endif()
endif()

if(BUILD_TESTING)
    add_executable(report-export-test tests/report-export.cpp ${REPORT_EXPORT_SOURCES})
    target_link_libraries(report-export-test PRIVATE qldm-core)
    add_test(NAME report-export COMMAND report-export-test)
    if(GUI)
        add_executable(camera-properties-test tests/camera-properties.cpp
            src/devices/cameraproperties.cpp src/devices/cameraproperties.h)
        target_link_libraries(camera-properties-test PRIVATE qldm-core PkgConfig::V4L2)
        add_test(NAME camera-properties COMMAND camera-properties-test)
    endif()
    add_executable(pcie-link-text-test tests/pcie-link-text.cpp src/reports/devices/pcielinktext.h)
    target_include_directories(pcie-link-text-test PRIVATE src)
    target_link_libraries(pcie-link-text-test PRIVATE Qt6::Core)
    add_test(NAME pcie-link-text COMMAND pcie-link-text-test)
    add_executable(pcie-properties-test tests/pcie-properties.cpp
        src/devices/pcieproperties.cpp src/devices/pcieproperties.h)
    target_link_libraries(pcie-properties-test PRIVATE qldm-core)
    add_test(NAME pcie-properties COMMAND pcie-properties-test)
    add_executable(input-properties-test tests/input-properties.cpp
        src/devices/inputproperties.cpp src/devices/inputproperties.h)
    target_link_libraries(input-properties-test PRIVATE qldm-core)
    add_test(NAME input-properties COMMAND input-properties-test)
    add_executable(accel-properties-test tests/accel-properties.cpp
        src/devices/graphics/accelproperties.cpp src/devices/graphics/accelproperties.h)
    target_link_libraries(accel-properties-test PRIVATE qldm-core)
    add_test(NAME accel-properties COMMAND accel-properties-test)
    add_executable(gpu-properties-test tests/gpu-properties.cpp
        src/devices/graphics/gpuproperties.cpp src/devices/graphics/gpuproperties.h)
    target_link_libraries(gpu-properties-test PRIVATE qldm-core ${CMAKE_DL_LIBS})
    add_test(NAME gpu-properties COMMAND gpu-properties-test)
    add_executable(audio-properties-test tests/audio-properties.cpp
        src/devices/audioproperties.cpp src/devices/audioproperties.h)
    target_link_libraries(audio-properties-test PRIVATE qldm-core)
    add_test(NAME audio-properties COMMAND audio-properties-test)
    add_executable(power-supply-properties-test tests/power-supply-properties.cpp
        src/devices/power/powersupplyproperties.cpp src/devices/power/powersupplyproperties.h
        src/reports/devices/powerformat.cpp src/reports/devices/powerformat.h
        src/reports/devices/power.cpp)
    target_link_libraries(power-supply-properties-test PRIVATE qldm-core)
    add_test(NAME power-supply-properties COMMAND power-supply-properties-test)
    add_executable(storage-media-test tests/storage-media.cpp
        ${STORAGE_SOURCES})
    target_link_libraries(storage-media-test PRIVATE qldm-core PkgConfig::UDEV)
    add_test(NAME storage-media COMMAND storage-media-test)
    add_executable(network-properties-test tests/network-properties.cpp
        ${NETWORK_PROTOCOL_SOURCES})
    target_link_libraries(network-properties-test PRIVATE qldm-core)
    add_test(NAME network-properties COMMAND network-properties-test)
    add_executable(gpu-link-sample-test tests/gpu-link-sample.cpp src/devices/graphics/gpulinksample.h)
    target_include_directories(gpu-link-sample-test PRIVATE src)
    target_link_libraries(gpu-link-sample-test PRIVATE Qt6::Core)
    add_test(NAME gpu-link-sample COMMAND gpu-link-sample-test)
    add_executable(display-identity-test tests/display-identity.cpp
        src/devices/display/displayidentity.cpp src/devices/display/displayidentity.h)
    target_include_directories(display-identity-test PRIVATE src)
    target_link_libraries(display-identity-test PRIVATE Qt6::Core)
    add_test(NAME display-identity COMMAND display-identity-test)
    add_executable(monitor-properties-test tests/monitor-properties.cpp
        src/devices/display/monitorproperties.cpp src/devices/display/monitorproperties.h
        src/devices/display/displayidentity.cpp src/devices/display/displayidentity.h)
    target_link_libraries(monitor-properties-test PRIVATE qldm-core)
    if(DISPLAY_INFO AND TARGET PkgConfig::DISPLAY_INFO)
        target_link_libraries(monitor-properties-test PRIVATE PkgConfig::DISPLAY_INFO)
        target_compile_definitions(monitor-properties-test PRIVATE QLDM_HAVE_DISPLAY_INFO)
        if(DISPLAY_INFO_VERSION VERSION_GREATER_EQUAL "0.2.0")
            target_compile_definitions(monitor-properties-test PRIVATE QLDM_DISPLAY_INFO_0_2)
        endif()
        if(DISPLAY_INFO_VERSION VERSION_GREATER_EQUAL "0.3.0")
            target_compile_definitions(monitor-properties-test PRIVATE QLDM_DISPLAY_INFO_0_3)
        endif()
    endif()
    add_test(NAME monitor-properties COMMAND monitor-properties-test)
    add_executable(property-read-test tests/property-read.cpp)
    target_link_libraries(property-read-test PRIVATE qldm-core)
    add_test(NAME property-read COMMAND property-read-test)
    add_executable(directory-scan-test tests/directory-scan.cpp src/core/directoryscan.h)
    target_include_directories(directory-scan-test PRIVATE src)
    target_link_libraries(directory-scan-test PRIVATE Qt6::Core)
    add_test(NAME directory-scan COMMAND directory-scan-test)
    add_executable(monitor-state-test tests/monitor-state.cpp
        src/inventory/hotplugstate.cpp src/inventory/hotplugstate.h)
    target_include_directories(monitor-state-test PRIVATE src)
    target_link_libraries(monitor-state-test PRIVATE Qt6::Core)
    add_test(NAME monitor-state COMMAND monitor-state-test)
    add_executable(device-events-test tests/device-events.cpp)
    target_link_libraries(device-events-test PRIVATE qldm-core)
    add_test(NAME device-events COMMAND device-events-test)
    add_executable(device-rules-test tests/device-rules.cpp)
    target_compile_definitions(device-rules-test PRIVATE QLDM_TEST_ACPI_IDS="${ACPI_NAME_FILE}")
    target_link_libraries(device-rules-test PRIVATE qldm-core)
    add_test(NAME device-rules COMMAND device-rules-test)
    add_executable(device-resources-test tests/device-resources.cpp)
    target_link_libraries(device-resources-test PRIVATE qldm-core)
    add_test(NAME device-resources COMMAND device-resources-test)
    if(GUI)
        add_executable(device-search-test tests/device-search.cpp
            ${DEVICE_PROPERTY_SOURCES}
            ${DEVICE_MODEL_SOURCES})
        enable_efi_report(device-search-test)
        if(DISPLAY_X11_INCLUDE_DIRS OR DISPLAY_WAYLAND_INCLUDE_DIRS)
            target_include_directories(device-search-test PRIVATE
                ${DISPLAY_X11_INCLUDE_DIRS} ${DISPLAY_WAYLAND_INCLUDE_DIRS})
        endif()
        target_link_libraries(device-search-test PRIVATE qldm-core Qt6::Widgets PkgConfig::UDEV PkgConfig::V4L2 ${CMAKE_DL_LIBS})
        if(DISPLAY_INFO AND TARGET PkgConfig::DISPLAY_INFO)
            target_link_libraries(device-search-test PRIVATE PkgConfig::DISPLAY_INFO)
            target_compile_definitions(device-search-test PRIVATE QLDM_HAVE_DISPLAY_INFO)
            if(DISPLAY_INFO_VERSION VERSION_GREATER_EQUAL "0.2.0")
                target_compile_definitions(device-search-test PRIVATE QLDM_DISPLAY_INFO_0_2)
            endif()
            if(DISPLAY_INFO_VERSION VERSION_GREATER_EQUAL "0.3.0")
                target_compile_definitions(device-search-test PRIVATE QLDM_DISPLAY_INFO_0_3)
            endif()
        endif()
        if(BLUETOOTH AND TARGET Qt6::DBus)
            target_link_libraries(device-search-test PRIVATE Qt6::DBus)
            target_compile_definitions(device-search-test PRIVATE QLDM_HAVE_BLUEZ)
        endif()
        if(UDISKS2 AND TARGET Qt6::DBus)
            target_link_libraries(device-search-test PRIVATE Qt6::DBus)
            target_compile_definitions(device-search-test PRIVATE QLDM_HAVE_DBUS)
        endif()
        add_test(NAME device-search COMMAND device-search-test)
    endif()
    add_executable(system-properties-test tests/system-properties.cpp)
    target_link_libraries(system-properties-test PRIVATE qldm-core)
    add_test(NAME system-properties COMMAND system-properties-test)
    add_executable(type-projection-test tests/type-projection.cpp)
    target_link_libraries(type-projection-test PRIVATE qldm-core)
    add_test(NAME type-projection COMMAND type-projection-test)
    add_executable(system-report-test tests/system-report.cpp)
    target_link_libraries(system-report-test PRIVATE qldm-core)
    add_test(NAME system-report COMMAND system-report-test)
    add_executable(smbios-test tests/smbios.cpp)
    target_link_libraries(smbios-test PRIVATE qldm-core)
    add_test(NAME smbios COMMAND smbios-test)
endif()

# Apply the declared Qt baseline's API checks to project executables and fixture targets.
foreach(qldm_target IN ITEMS qlinuxdevicemanager monitor-state-test device-events-test
        device-rules-test device-resources-test device-search-test system-properties-test system-report-test
        property-read-test directory-scan-test display-identity-test monitor-properties-test gpu-link-sample-test pcie-link-text-test pcie-properties-test input-properties-test accel-properties-test gpu-properties-test audio-properties-test power-supply-properties-test storage-media-test network-properties-test camera-properties-test smbios-test report-export-test)
    if(TARGET ${qldm_target})
        target_compile_definitions(${qldm_target} PRIVATE QT_ENABLE_STRICT_MODE_UP_TO=${APP_QT_STRICT_VERSION})
    endif()
endforeach()

if(QLDM_MISSING_DEPENDENCIES)
    list(JOIN QLDM_MISSING_DEPENDENCIES "\n  - " missing_dependencies)
    message(WARNING "Missing optional dependencies and affected features:\n  - ${missing_dependencies}")
endif()
