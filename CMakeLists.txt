cmake_minimum_required(VERSION 3.19)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/project.json" PROJECT_METADATA)
string(JSON APP_NAME GET "${PROJECT_METADATA}" identity name)
string(JSON APP_BUNDLE_NAMESPACE GET "${PROJECT_METADATA}" identity bundle_namespace)
set(APP_DESKTOP_ID "${APP_BUNDLE_NAMESPACE}.${APP_NAME}")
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
# Keep the full release label for the application. CMake requires a numeric VERSION.
if(NOT APP_VERSION MATCHES "^([0-9]+[.][0-9]+[.][0-9]+)(-[A-Za-z0-9]+([.-][A-Za-z0-9]+)*)?$")
    message(FATAL_ERROR "Invalid release.version in project.json (expected 3.0.0 or 3.0.0-rc0)")
endif()
set(APP_NUMERIC_VERSION "${CMAKE_MATCH_1}")
project(${APP_NAME} VERSION ${APP_NUMERIC_VERSION} LANGUAGES CXX)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS project.json)
configure_file(resources/embedded/projectmetadata.h.in generated/projectmetadata.h @ONLY)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "${APP_NAME} supports Linux only")
endif()
set(CMAKE_CXX_STANDARD ${APP_CXX_STANDARD})
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
# Cover all frontends and independent fixtures, including targets added later.
add_compile_definitions(QT_ENABLE_STRICT_MODE_UP_TO=${APP_QT_STRICT_VERSION})
option(GUI "Build the Qt Widgets desktop frontend" ON)
option(TUI "Build the optional FINAL CUT terminal frontend" OFF)
option(WEB "Build the read-only local HTTP hardware browser" ${GUI})
include(CTest)
if(NOT GUI AND NOT TUI AND NOT WEB AND NOT BUILD_TESTING)
    message(FATAL_ERROR "Enable GUI, TUI, WEB or BUILD_TESTING")
endif()

find_package(Qt6 ${APP_MINIMUM_QT} REQUIRED COMPONENTS Core Network)
include(GNUInstallDirs)
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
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
    src/collectors/inventory/inventory.h src/collectors/inventory/inventory.cpp src/collectors/inventory/connectionparents.cpp
    src/collectors/inventory/typeprojection.h src/collectors/inventory/typeprojection.cpp
    src/collectors/inventory/inventorytree.h src/collectors/inventory/inventorytree.cpp
    src/core/attribute.h
    src/core/datapaths.h src/core/datapaths.cpp
    src/collectors/devices/commonproperties.h
    src/reports/devices/propertyentries.h src/reports/devices/propertyentries.cpp
    src/reports/valueformat.h src/reports/valueformat.cpp
    src/collectors/devices/commonpropertyreader.h src/collectors/devices/commonpropertyreader.cpp
    src/core/fileread.h src/core/fileread.cpp
    src/core/helperprocess.h src/core/helperprocess.cpp
    src/core/propertyreadhelpers.h src/core/propertyreadhelpers.cpp
    src/core/measurement.h src/core/measurement.cpp
    src/collectors/devices/power/powerfields.h
    src/reports/measurementfield.h src/reports/measurementfield.cpp
    src/core/directoryscan.h src/core/naturalsort.h
    src/core/sysfsname.h src/core/sysfsselection.h
    src/reports/system/pagetitles.h src/reports/system/tableresult.h
    src/reports/system/platformformat.h src/reports/system/platformformat.cpp
    src/reports/system/processorformat.h src/reports/system/memoryformat.h
    src/reports/system/processorformat.cpp src/reports/system/memoryformat.cpp
    src/collectors/system/secureboot.h src/collectors/system/secureboot.cpp
    src/collectors/system/smbios.h src/collectors/system/smbios.cpp
    src/collectors/system/systemproperties.h src/collectors/system/cputopology.h
    src/collectors/system/internal.h
    src/collectors/system/properties.cpp
    src/collectors/system/cpu.cpp
    src/collectors/system/memory.cpp
    src/collectors/system/platform.cpp
    src/collectors/inventory/device.h src/collectors/inventory/device.cpp src/collectors/devices/devicematch.h
    src/collectors/inventory/deviceevents.h src/collectors/inventory/deviceevents.cpp
    src/collectors/system/cpumetadata.h src/collectors/system/cpumetadata.cpp
    src/collectors/inventory/functionnames.h src/collectors/inventory/functionnames.cpp
    src/collectors/inventory/acpivendors.h src/collectors/inventory/acpivendors.cpp
    src/collectors/inventory/devicelabel.h src/collectors/inventory/devicelabel.cpp
    src/collectors/inventory/efivariables.h src/collectors/inventory/efivariables.cpp
    src/collectors/inventory/modulenames.h src/collectors/inventory/modulenames.cpp
    src/collectors/inventory/devicepresentation.h src/collectors/inventory/devicepresentation.cpp
    src/collectors/devices/deviceresources.h src/collectors/devices/deviceresources.cpp
    src/collectors/devices/usbproperties.h src/collectors/devices/usbproperties.cpp
    src/reports/devices/usb.cpp src/reports/devices/usb.h
    src/collectors/devices/efivalue.h src/collectors/devices/efivalue.cpp
    src/reports/devices/efitext.cpp src/reports/devices/efitext.h
    src/reports/disclosure.h src/reports/disclosure.cpp src/reports/redaction.cpp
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
set(QLDM_DATA_DIR "${CMAKE_INSTALL_FULL_DATADIR}/${APP_NAME}")
file(RELATIVE_PATH QLDM_RELATIVE_DATA_DIR "${CMAKE_INSTALL_FULL_BINDIR}" "${QLDM_DATA_DIR}")
target_compile_definitions(qldm-core PRIVATE
    QLDM_DATA_NAME="${APP_NAME}"
    QLDM_RELATIVE_DATA_DIR="${QLDM_RELATIVE_DATA_DIR}"
    QLDM_INSTALLED_DATA_DIR="${QLDM_DATA_DIR}")
if(GUI OR TUI OR WEB)
    configure_file("${ACPI_NAME_FILE}" "${CMAKE_CURRENT_BINARY_DIR}/acpi-pnp.ids" COPYONLY)
    install(FILES project.json "${ACPI_NAME_FILE}" DESTINATION ${CMAKE_INSTALL_DATADIR}/${APP_NAME})
endif()
target_link_libraries(qldm-core PUBLIC Qt6::Core PRIVATE Qt6::Network PkgConfig::UDEV Threads::Threads)
if(KMOD AND TARGET PkgConfig::KMOD)
    target_link_libraries(qldm-core PRIVATE PkgConfig::KMOD)
    target_compile_definitions(qldm-core PRIVATE QLDM_HAVE_KMOD)
    message(STATUS "Module description naming: enabled (libkmod)")
elseif(NOT KMOD)
    message(STATUS "Module description naming: disabled")
endif()

# Shared with standalone fixtures even when the GUI is disabled.
set(STORAGE_SOURCES
    src/collectors/devices/collectionpurpose.h
    src/collectors/devices/storage/storageproperties.h
    src/collectors/devices/storage/internal.h
    src/collectors/devices/storage/storageproperties.cpp
    src/collectors/devices/storage/topology.cpp
    src/collectors/devices/storage/media.cpp
    src/collectors/devices/storage/udisks.cpp
    src/collectors/devices/storage/health.cpp
    src/reports/devices/storagepresentation.cpp src/reports/devices/storagepresentation.h
    src/reports/devices/storageformat.cpp src/reports/devices/storageformat.h)
set(NETWORK_PROTOCOL_SOURCES
    src/collectors/devices/network/ethernetproperties.cpp src/collectors/devices/network/ethernetproperties.h
    src/collectors/devices/network/wirelessproperties.cpp src/collectors/devices/network/wirelessproperties.h
    src/reports/devices/wirelessformat.cpp src/reports/devices/wirelessformat.h
    src/collectors/devices/network/genericnetlink.h)

# The independent monitor fixture also builds without the full device stack.
if(GUI OR WEB OR BUILD_TESTING)
    option(DISPLAY_INFO "Use optional libdisplay-info for monitor EDID decoding" ON)
    if(DISPLAY_INFO)
        pkg_check_modules(DISPLAY_INFO QUIET IMPORTED_TARGET libdisplay-info>=0.1.1)
        if(TARGET PkgConfig::DISPLAY_INFO)
            message(STATUS "Monitor EDID decoding: enabled (libdisplay-info ${DISPLAY_INFO_VERSION})")
        else()
            list(APPEND QLDM_MISSING_DEPENDENCIES "libdisplay-info >= 0.1.1 (monitor EDID decoding)")
        endif()
    else()
        message(STATUS "Monitor EDID decoding: disabled; kernel mode names remain available")
    endif()
endif()

# Keep the monitor decoder version gates identical across consumers.
function(enable_monitor_decoder target scope)
    if(DISPLAY_INFO AND TARGET PkgConfig::DISPLAY_INFO)
        target_link_libraries(${target} ${scope} PkgConfig::DISPLAY_INFO)
        target_compile_definitions(${target} ${scope} QLDM_HAVE_DISPLAY_INFO)
        if(DISPLAY_INFO_VERSION VERSION_GREATER_EQUAL "0.2.0")
            target_compile_definitions(${target} ${scope} QLDM_DISPLAY_INFO_0_2)
        endif()
        if(DISPLAY_INFO_VERSION VERSION_GREATER_EQUAL "0.3.0")
            target_compile_definitions(${target} ${scope} QLDM_DISPLAY_INFO_0_3)
        endif()
    endif()
endfunction()

if(GUI OR WEB OR BUILD_TESTING)
    qt_add_resources(WEB_REPORT_RESOURCES resources/embedded/web_assets.qrc)
    set(WEB_PACKAGE_SOURCES
        ${WEB_REPORT_RESOURCES}
        src/receivers/web/serialize.h src/receivers/web/serialize.cpp
        src/receivers/web/package.h src/receivers/web/package.cpp)
    set(REPORT_EXPORT_SOURCES
        src/reports/iconcredits.h
        src/receivers/treesnapshot.h src/receivers/reportexport.h src/receivers/exportlabels.h
        src/receivers/compact.h
        src/receivers/compact.cpp
        src/receivers/text/standalone.cpp
        src/receivers/text/writer.h src/receivers/text/writer.cpp)
endif()

# A test-only or web-only configuration exercises the full stack without GUI/TUI toolkits.
# TUI-only builds retain the lightweight family fixtures and dependencies.
if(GUI OR WEB OR (BUILD_TESTING AND NOT TUI))
    set(DEVICE_SEARCH_SOURCES
        src/receivers/search/searchdocument.h
        src/receivers/search/devicesearch.h src/receivers/search/devicesearch.cpp)

    include(cmake/DeviceProperties.cmake)
    set(WEB_REPORT_SOURCES
        ${WEB_PACKAGE_SOURCES}
        src/receivers/web/device.cpp src/receivers/web/collect.cpp)
    set(ICON_FILE_SOURCES src/receivers/iconroles.h
        src/receivers/iconfiles.h src/receivers/iconfiles.cpp)
    set(WEB_SERVER_SOURCES
        src/receivers/web/runtimeport.h src/receivers/web/runtimeport.cpp
        src/receivers/web/http.h src/receivers/web/http.cpp
        src/receivers/web/server.h src/receivers/web/server.cpp
        src/receivers/web/serverinventory.cpp
        src/receivers/web/serverworker.cpp
        src/receivers/web/serverjobs.cpp)
endif()
set(APP_ICON_SIZES 16 32 48 64 128 256 512)
if(GUI)
    include(cmake/GuiFrontend.cmake)
endif()
if(WEB)
    if(GUI)
        # Single binary when GUI and WEB are both enabled: qlinuxdevicemanager
        # handles --web and argv[0] == qlinuxdevicemanager-web before QApplication.
        target_sources(qlinuxdevicemanager PRIVATE
            ${WEB_SERVER_SOURCES}
            src/receivers/web/cli.h src/receivers/web/cli.cpp)
        target_compile_definitions(qlinuxdevicemanager PRIVATE QLDM_HAVE_WEB)
        target_link_libraries(qlinuxdevicemanager PRIVATE Qt6::Network)
        add_custom_command(TARGET qlinuxdevicemanager POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -f
                "$<TARGET_FILE_DIR:qlinuxdevicemanager>/qlinuxdevicemanager-web"
            COMMAND ${CMAKE_COMMAND} -E create_symlink
                $<TARGET_FILE_NAME:qlinuxdevicemanager>
                "$<TARGET_FILE_DIR:qlinuxdevicemanager>/qlinuxdevicemanager-web"
            COMMENT "Creating qlinuxdevicemanager-web symlink")
        install(FILES "$<TARGET_FILE_DIR:qlinuxdevicemanager>/qlinuxdevicemanager-web"
            DESTINATION ${CMAKE_INSTALL_BINDIR})
    else()
        # Pure headless executable when GUI=OFF and WEB=ON (no Widgets/X11/Wayland).
        add_executable(qlinuxdevicemanager-web
            src/receivers/web/main.cpp
            src/receivers/web/cli.h src/receivers/web/cli.cpp
            ${REPORT_EXPORT_SOURCES}
            ${WEB_REPORT_SOURCES}
            ${WEB_SERVER_SOURCES})
        target_device_host(qlinuxdevicemanager-web)
        target_include_directories(qlinuxdevicemanager-web PRIVATE
            "${CMAKE_CURRENT_BINARY_DIR}/generated")
        target_link_libraries(qlinuxdevicemanager-web PRIVATE Qt6::Network)
        target_compile_options(qlinuxdevicemanager-web PRIVATE -Wall -Wextra -Wpedantic)
        install(TARGETS qlinuxdevicemanager-web RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
    install(FILES packaging/${APP_DESKTOP_ID}.Web.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
endif()
if(GUI OR WEB)
    include(cmake/ReportAssets.cmake)
endif()

# Some static FINAL CUT installations omit transitive dependencies from finalcut.pc.
# Keep these configurable: GPM and the terminal-capability provider vary by build.
set(TUI_FINALCUT_EXTRA_LIBRARIES "" CACHE STRING
    "Additional FINAL CUT link dependencies (semicolon-separated, e.g. gpm;tinfo)")
if(TUI)
    pkg_check_modules(FINALCUT QUIET IMPORTED_TARGET finalcut>=0.9.0)
    if(TARGET PkgConfig::FINALCUT)
        add_executable(qlinuxdevicemanager-tui src/receivers/tui/main.cpp
            src/receivers/tui/buttonlayout.h
            src/receivers/tui/browser.h src/receivers/tui/browser.cpp
            src/receivers/tui/browsermenu.h src/receivers/tui/browsermenu.cpp
            src/receivers/tui/modalcombobox.h src/receivers/tui/modalcombobox.cpp
            src/receivers/tui/systemdialog.h src/receivers/tui/systemdialog.cpp
            src/receivers/tui/systemsnapshot.h src/receivers/tui/systemsnapshot.cpp
            src/receivers/tui/report.h src/receivers/tui/report.cpp
            src/receivers/tui/treeprojection.h src/receivers/tui/treeprojection.cpp
            src/receivers/tui/inventoryfilter.h src/receivers/tui/inventoryfilter.cpp
            src/receivers/tui/terminaltext.h src/receivers/tui/terminaltext.cpp
            src/receivers/tui/propertiesdialog.h src/receivers/tui/propertiesdialog.cpp
            src/receivers/tui/propertypagecontrol.h
            src/receivers/tui/propertiesstatus.h src/receivers/tui/propertiesstatus.cpp
            src/reports/devices/inventorydetails.h src/reports/devices/inventorydetails.cpp
            src/receivers/tui/devicetree.h src/receivers/tui/devicetree.cpp)
        target_link_libraries(qlinuxdevicemanager-tui PRIVATE
            qldm-core PkgConfig::FINALCUT ${TUI_FINALCUT_EXTRA_LIBRARIES})
        target_compile_options(qlinuxdevicemanager-tui PRIVATE -Wall -Wextra -Wpedantic)
        install(TARGETS qlinuxdevicemanager-tui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    elseif(GUI OR WEB)
        list(APPEND QLDM_MISSING_DEPENDENCIES "FINAL CUT >= 0.9.0 (terminal frontend)")
    else()
        message(FATAL_ERROR "FINAL CUT >= 0.9.0 is required for a TUI-only build")
    endif()
endif()

if(BUILD_TESTING)
    add_executable(report-export-test tests/report-export.cpp ${REPORT_EXPORT_SOURCES} ${WEB_PACKAGE_SOURCES})
    target_link_libraries(report-export-test PRIVATE qldm-core)
    add_test(NAME report-export COMMAND report-export-test)
    if(COMMAND target_device_properties)
        # Compile once for the headless fixtures, always without hardware child dispatch or PulseAudio.
        add_library(qldm-fixture-properties OBJECT)
        target_device_properties(qldm-fixture-properties PUBLIC)
        add_executable(web-report-test tests/web/serialize.cpp ${REPORT_EXPORT_SOURCES} ${WEB_REPORT_SOURCES})
        target_link_libraries(web-report-test PRIVATE qldm-fixture-properties)
        add_test(NAME web-report COMMAND web-report-test)
        add_executable(web-server-test tests/web/server.cpp ${ICON_FILE_SOURCES}
            ${REPORT_EXPORT_SOURCES} ${WEB_REPORT_SOURCES} ${WEB_SERVER_SOURCES})
        target_link_libraries(web-server-test PRIVATE qldm-fixture-properties Qt6::Network)
        add_test(NAME web-server COMMAND web-server-test)
        add_executable(collection-session-test tests/collection-session.cpp)
        target_link_libraries(collection-session-test PRIVATE qldm-fixture-properties)
        add_test(NAME collection-session COMMAND collection-session-test)
        add_executable(headless-properties-test tests/headless-properties.cpp)
        target_link_libraries(headless-properties-test PRIVATE qldm-fixture-properties)
        add_test(NAME headless-properties COMMAND headless-properties-test)

        add_executable(device-reports-test tests/device-reports.cpp ${DEVICE_SEARCH_SOURCES})
        target_link_libraries(device-reports-test PRIVATE qldm-fixture-properties)
        add_test(NAME device-reports COMMAND device-reports-test)

        add_executable(camera-properties-test tests/camera-properties.cpp
            src/collectors/devices/cameraproperties.cpp src/collectors/devices/cameraproperties.h)
        target_link_libraries(camera-properties-test PRIVATE qldm-core PkgConfig::V4L2)
        add_test(NAME camera-properties COMMAND camera-properties-test)
    endif()
    add_executable(pcie-link-text-test tests/pcie-link-text.cpp src/reports/devices/pcielinktext.h)
    target_include_directories(pcie-link-text-test PRIVATE src)
    target_link_libraries(pcie-link-text-test PRIVATE Qt6::Core)
    add_test(NAME pcie-link-text COMMAND pcie-link-text-test)
    add_executable(pcie-properties-test tests/pcie-properties.cpp
        src/collectors/devices/pcieproperties.cpp src/collectors/devices/pcieproperties.h)
    target_link_libraries(pcie-properties-test PRIVATE qldm-core)
    add_test(NAME pcie-properties COMMAND pcie-properties-test)
    add_executable(input-properties-test tests/input-properties.cpp
        src/collectors/devices/inputproperties.cpp src/collectors/devices/inputproperties.h)
    target_link_libraries(input-properties-test PRIVATE qldm-core)
    add_test(NAME input-properties COMMAND input-properties-test)
    add_executable(accel-properties-test tests/accel-properties.cpp
        src/collectors/devices/graphics/drmnode.h
        src/collectors/devices/graphics/accelproperties.cpp src/collectors/devices/graphics/accelproperties.h)
    target_link_libraries(accel-properties-test PRIVATE qldm-core)
    add_test(NAME accel-properties COMMAND accel-properties-test)
    add_executable(gpu-properties-test tests/gpu-properties.cpp
        src/collectors/devices/graphics/drmnode.h
        src/collectors/devices/graphics/gpuproperties.cpp src/collectors/devices/graphics/gpuproperties.h)
    target_link_libraries(gpu-properties-test PRIVATE qldm-core ${CMAKE_DL_LIBS})
    add_test(NAME gpu-properties COMMAND gpu-properties-test)
    add_executable(audio-properties-test tests/audio-properties.cpp
        src/collectors/devices/audioproperties.cpp src/collectors/devices/audioproperties.h)
    target_link_libraries(audio-properties-test PRIVATE qldm-core)
    add_test(NAME audio-properties COMMAND audio-properties-test)
    add_executable(power-supply-properties-test tests/power-supply-properties.cpp
        src/collectors/devices/power/powersupplyproperties.cpp src/collectors/devices/power/powersupplyproperties.h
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
    add_executable(gpu-link-sample-test tests/gpu-link-sample.cpp src/collectors/devices/graphics/gpulinksample.h)
    target_include_directories(gpu-link-sample-test PRIVATE src)
    target_link_libraries(gpu-link-sample-test PRIVATE Qt6::Core)
    add_test(NAME gpu-link-sample COMMAND gpu-link-sample-test)
    add_executable(display-identity-test tests/display-identity.cpp
        src/collectors/devices/display/displayidentity.cpp src/collectors/devices/display/displayidentity.h)
    target_include_directories(display-identity-test PRIVATE src)
    target_link_libraries(display-identity-test PRIVATE Qt6::Core)
    add_test(NAME display-identity COMMAND display-identity-test)
    add_executable(monitor-properties-test tests/monitor-properties.cpp
        src/collectors/devices/display/monitorproperties.cpp src/collectors/devices/display/monitorproperties.h
        src/collectors/devices/display/displayidentity.cpp src/collectors/devices/display/displayidentity.h)
    target_link_libraries(monitor-properties-test PRIVATE qldm-core)
    enable_monitor_decoder(monitor-properties-test PRIVATE)
    add_test(NAME monitor-properties COMMAND monitor-properties-test)
    add_executable(helper-process-test tests/helper-process.cpp)
    target_link_libraries(helper-process-test PRIVATE qldm-core)
    add_test(NAME helper-process COMMAND helper-process-test)
    set_tests_properties(helper-process PROPERTIES TIMEOUT 10)

    add_executable(property-read-test tests/property-read.cpp)
    target_link_libraries(property-read-test PRIVATE qldm-core)
    add_test(NAME property-read COMMAND property-read-test)
    add_executable(directory-scan-test tests/directory-scan.cpp src/core/directoryscan.h)
    target_include_directories(directory-scan-test PRIVATE src)
    target_link_libraries(directory-scan-test PRIVATE Qt6::Core)
    add_test(NAME directory-scan COMMAND directory-scan-test)
    add_executable(monitor-state-test tests/monitor-state.cpp
        src/collectors/inventory/hotplugstate.cpp src/collectors/inventory/hotplugstate.h)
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
        # Web dispatch must never initialize a GUI platform, even when WEB is disabled.
        add_test(NAME web-dispatch COMMAND qlinuxdevicemanager --web --help)
        set_tests_properties(web-dispatch PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=qldm_invalid" TIMEOUT 10)
        if(WEB)
            set_tests_properties(web-dispatch PROPERTIES PASS_REGULAR_EXPRESSION "--port")
        else()
            set_tests_properties(web-dispatch PROPERTIES PASS_REGULAR_EXPRESSION "-DWEB=ON")
        endif()

        add_executable(report-widgets-test tests/report-widgets.cpp ${REPORT_WIDGET_SOURCES})
        target_link_libraries(report-widgets-test PRIVATE qldm-core Qt6::Widgets)
        add_test(NAME report-widgets COMMAND report-widgets-test -platform offscreen)

        add_executable(device-model-test tests/device-model.cpp ${ICON_FILE_SOURCES}
            ${DEVICE_MODEL_SOURCES})
        target_link_libraries(device-model-test PRIVATE qldm-core Qt6::Widgets)
        add_test(NAME device-model COMMAND device-model-test)
    endif()
    add_executable(system-properties-test tests/system-properties.cpp)
    target_link_libraries(system-properties-test PRIVATE qldm-core)
    add_test(NAME system-properties COMMAND system-properties-test)
    add_executable(tui-button-layout-test tests/tui-button-layout.cpp)
    target_include_directories(tui-button-layout-test PRIVATE src)
    set_target_properties(tui-button-layout-test PROPERTIES AUTOMOC OFF)
    add_test(NAME tui-button-layout COMMAND tui-button-layout-test)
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

if(QLDM_MISSING_DEPENDENCIES)
    list(JOIN QLDM_MISSING_DEPENDENCIES "\n  - " missing_dependencies)
    message(WARNING "Missing optional dependencies and affected features:\n  - ${missing_dependencies}")
endif()
