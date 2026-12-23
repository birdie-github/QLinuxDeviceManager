# Included from the project root so source and install paths stay relative to it.
find_package(Qt6 ${APP_MINIMUM_QT} REQUIRED COMPONENTS Widgets)
# Optional read-only UDisks2 cache access. Native storage viewing still works without it.
option(UDISKS2 "Use optional QtDBus for cached UDisks2 storage metadata" ON)
option(BLUETOOTH "Use optional QtDBus for BlueZ Bluetooth metadata" ON)
option(ENABLE_DONATION_BUTTON "Include the toolbar donation button and its preference" ON)
if(UDISKS2 OR BLUETOOTH)
    find_package(Qt6 ${APP_MINIMUM_QT} QUIET COMPONENTS DBus)
    if(NOT TARGET Qt6::DBus)
        set(dbus_features "")
        if(UDISKS2)
            list(APPEND dbus_features "UDisks2 storage metadata")
        endif()
        if(BLUETOOTH)
            list(APPEND dbus_features "BlueZ Bluetooth metadata")
        endif()
        list(JOIN dbus_features ", " dbus_features)
        list(APPEND QLDM_MISSING_DEPENDENCIES "QtDBus >= ${APP_MINIMUM_QT} (${dbus_features})")
    endif()
endif()
pkg_check_modules(V4L2 REQUIRED IMPORTED_TARGET libv4l2)
option(AUDIO "Use optional libpulse for local audio session information" ON)
if(AUDIO)
    pkg_check_modules(PULSE QUIET IMPORTED_TARGET libpulse>=5.0)
endif()
# Headers only: session libraries are opened on demand with QLibrary (dlopen).
# Do not link PkgConfig targets for these backends into the executable.
pkg_check_modules(DISPLAY_X11 REQUIRED xcb-randr)
pkg_check_modules(DISPLAY_WAYLAND REQUIRED wayland-client>=1.20)
option(DISPLAY_INFO "Use optional libdisplay-info for monitor EDID decoding" ON)
if(DISPLAY_INFO)
    pkg_check_modules(DISPLAY_INFO QUIET IMPORTED_TARGET libdisplay-info>=0.1.1)
endif()
# The dispatch fixture exercises the same collectors and tab builders as the GUI.
set(DEVICE_PROPERTY_SOURCES
    src/reports/devices/propertytext.cpp src/reports/devices/propertytext.h
    src/collectors/devices/deviceproperties.h src/collectors/devices/deviceproperties.cpp
    src/collectors/devices/power/powersupplyproperties.h src/collectors/devices/power/powersupplyproperties.cpp
    src/collectors/devices/pcieproperties.h src/collectors/devices/pcieproperties.cpp
    src/collectors/devices/network/networkproperties.h src/collectors/devices/network/networkproperties.cpp
    ${NETWORK_PROTOCOL_SOURCES}
    src/collectors/devices/display/desktopproperties.h src/collectors/devices/display/desktopproperties.cpp
    src/collectors/devices/display/monitorproperties.h src/collectors/devices/display/monitorproperties.cpp
    src/collectors/devices/cameraproperties.h src/collectors/devices/cameraproperties.cpp
    src/collectors/devices/bluetoothproperties.h src/collectors/devices/bluetoothproperties.cpp
    src/collectors/devices/audioproperties.h src/collectors/devices/audioproperties.cpp
    src/collectors/devices/graphics/drmnode.h
    src/collectors/devices/graphics/accelproperties.h src/collectors/devices/graphics/accelproperties.cpp
    src/collectors/devices/graphics/gpuproperties.h src/collectors/devices/graphics/gpuproperties.cpp
    src/collectors/devices/inputproperties.h src/collectors/devices/inputproperties.cpp
    src/collectors/devices/display/displaybackend.h src/collectors/devices/display/displayx11.cpp src/collectors/devices/display/displaywayland.cpp
    src/collectors/devices/display/displayidentity.h src/collectors/devices/display/displayidentity.cpp
    ${STORAGE_SOURCES}
    src/receivers/search/searchdocument.h
    src/receivers/search/devicesearch.h src/receivers/search/devicesearch.cpp
    src/reports/devices/power.cpp
    src/reports/devices/powerformat.cpp src/reports/devices/powerformat.h
    src/reports/devices/accel.cpp
    src/reports/devices/audio.cpp
    src/reports/devices/bluetooth.cpp
    src/reports/devices/bluetoothformat.cpp src/reports/devices/bluetoothformat.h
    src/reports/devices/builders.cpp
    src/reports/devices/builders.h
    src/reports/devices/camera.cpp
    src/reports/devices/display.cpp
    src/reports/devices/commontabs.cpp
    src/reports/devices/gpu.cpp
    src/reports/devices/input.cpp
    src/reports/devices/network.cpp
    src/reports/devices/storage.cpp
    src/reports/devices/pcie.h src/reports/devices/pcie.cpp
)
pkg_check_modules(EVD QUIET IMPORTED_TARGET libefivardecode)
function(enable_efi_report target)
    if(NOT TARGET PkgConfig::EVD)
        return()
    endif()
    target_sources(${target} PRIVATE src/reports/devices/efidecode.cpp)
    target_compile_definitions(${target} PRIVATE QLDM_HAVE_EFIVARDECODE)
    target_link_libraries(${target} PRIVATE PkgConfig::EVD)
    if("-DEVD_STATIC" IN_LIST EVD_CFLAGS_OTHER)
        target_link_directories(${target} PRIVATE ${EVD_STATIC_LIBRARY_DIRS})
        target_link_libraries(${target} PRIVATE ${EVD_STATIC_LIBRARIES})
        target_link_options(${target} PRIVATE ${EVD_STATIC_LDFLAGS_OTHER})
    endif()
endfunction()

set(DEVICE_MODEL_SOURCES
    src/receivers/gui/devicefilter.h src/receivers/gui/devicefilter.cpp
    src/receivers/gui/devicemodel.h src/receivers/gui/devicemodel.cpp
    src/receivers/gui/icontheme.h src/receivers/gui/icontheme.cpp)

add_executable(qlinuxdevicemanager
    ${DEVICE_PROPERTY_SOURCES}
    src/main.cpp
    src/receivers/gui/reporttable.h src/receivers/gui/reporttable.cpp
    src/collectors/inventory/enumerator.h src/collectors/inventory/enumerator.cpp
    src/collectors/inventory/hotplugstate.h src/collectors/inventory/hotplugstate.cpp
    src/receivers/gui/deviceroles.h
    ${DEVICE_MODEL_SOURCES}
    src/receivers/gui/mainwindow.h src/receivers/gui/mainwindow.cpp
    src/receivers/gui/aboutdialog.h src/receivers/gui/aboutdialog.cpp
    ${REPORT_EXPORT_SOURCES}
    src/receivers/gui/exportdialog.h src/receivers/gui/exportdialog.cpp
    src/receivers/gui/treeexport.h src/receivers/gui/treeexport.cpp
    src/reports/devices/pcielinktext.h
    src/receivers/gui/gpulinktest.h src/receivers/gui/gpulinktest.cpp
    src/receivers/gui/propertiesdialog.h src/receivers/gui/propertiesdialog.cpp
    src/receivers/gui/documentpage.h src/receivers/gui/documentpage.cpp
    src/receivers/gui/reportdialog.h src/receivers/gui/reportdialog.cpp
    src/reports/devices/events.h src/reports/devices/events.cpp
    src/receivers/gui/reportwidgets.h src/receivers/gui/reportwidgets.cpp
    src/receivers/gui/pciecontroller.h src/receivers/gui/pciecontroller.cpp
    src/receivers/gui/systemdialog.h src/receivers/gui/systemdialog.cpp)
enable_efi_report(qlinuxdevicemanager)
if(ENABLE_DONATION_BUTTON)
    target_sources(qlinuxdevicemanager PRIVATE src/receivers/gui/donatebutton.h src/receivers/gui/donatebutton.cpp)
    set_source_files_properties(resources/embedded/icons/kofi_logo.svg
        PROPERTIES QT_RESOURCE_ALIAS "kofi")
    qt_add_resources(qlinuxdevicemanager donate_icons
        PREFIX "/icons"
        FILES resources/embedded/icons/kofi_logo.svg)
    target_compile_definitions(qlinuxdevicemanager PRIVATE QLDM_ENABLE_DONATION_BUTTON)
endif()
# Embed existing PNG assets so a build-tree executable has its own icon without
# an installed icon theme or Qt SVG image plugin. Keep every supplied raster size.
set(APP_ICON_SIZES 16 32 48 64 128 256 512)
set(APP_ICON_FILES)
foreach(icon_size IN LISTS APP_ICON_SIZES)
    list(APPEND APP_ICON_FILES
        resources/external/icons/${icon_size}x${icon_size}/QLinuxDeviceManager.png)
endforeach()
qt_add_resources(qlinuxdevicemanager app_icons
    PREFIX "/icons"
    BASE "resources/external/icons"
    FILES ${APP_ICON_FILES})

target_include_directories(qlinuxdevicemanager PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    ${DISPLAY_X11_INCLUDE_DIRS} ${DISPLAY_WAYLAND_INCLUDE_DIRS})
target_link_libraries(qlinuxdevicemanager PRIVATE Qt6::Widgets Qt6::Network PkgConfig::UDEV PkgConfig::V4L2 ${CMAKE_DL_LIBS})
if(TARGET PkgConfig::EVD)
    message(STATUS "UEFI variable decoding: enabled")
else()
    list(APPEND QLDM_MISSING_DEPENDENCIES "libefivardecode (UEFI variable decoding)")
endif()
if(AUDIO AND TARGET PkgConfig::PULSE)
    target_link_libraries(qlinuxdevicemanager PRIVATE PkgConfig::PULSE)
    target_compile_definitions(qlinuxdevicemanager PRIVATE QLDM_HAVE_PULSE)
    message(STATUS "Audio session information: enabled (libpulse)")
elseif(AUDIO)
    list(APPEND QLDM_MISSING_DEPENDENCIES "libpulse >= 5.0 (audio session information)")
else()
    message(STATUS "Audio session information: disabled")
endif()
enable_monitor_decoder(qlinuxdevicemanager)
if(DISPLAY_INFO AND TARGET PkgConfig::DISPLAY_INFO)
    message(STATUS "Monitor EDID decoding: enabled (libdisplay-info ${DISPLAY_INFO_VERSION})")
elseif(DISPLAY_INFO)
    list(APPEND QLDM_MISSING_DEPENDENCIES "libdisplay-info >= 0.1.1 (monitor EDID decoding)")
else()
    message(STATUS "Monitor EDID decoding: disabled; kernel mode names remain available")
endif()
if(KMOD AND TARGET PkgConfig::KMOD)
    target_link_libraries(qlinuxdevicemanager PRIVATE PkgConfig::KMOD)
    target_compile_definitions(qlinuxdevicemanager PRIVATE QLDM_HAVE_KMOD)
    message(STATUS "Module description naming: enabled (libkmod)")
elseif(NOT KMOD)
    message(STATUS "Module description naming: disabled")
endif()
if(BLUETOOTH AND TARGET Qt6::DBus)
    target_link_libraries(qlinuxdevicemanager PRIVATE Qt6::DBus)
    target_compile_definitions(qlinuxdevicemanager PRIVATE QLDM_HAVE_BLUEZ)
endif()
if(UDISKS2 AND TARGET Qt6::DBus)
    target_link_libraries(qlinuxdevicemanager PRIVATE Qt6::DBus)
    target_compile_definitions(qlinuxdevicemanager PRIVATE QLDM_HAVE_DBUS)
    message(STATUS "Cached UDisks2 storage metadata: enabled (QtDBus)")
else()
    message(STATUS "Cached UDisks2 storage metadata: disabled; native fallback available")
endif()
include(cmake/GpuLinkTest.cmake)
target_compile_options(qlinuxdevicemanager PRIVATE -Wall -Wextra -Wpedantic)
install(TARGETS qlinuxdevicemanager RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/io.github.birdie-github.QLinuxDeviceManager.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
# Match the desktop entry's Icon key and Qt desktop file identity.
set(APP_DESKTOP_ID io.github.birdie-github.QLinuxDeviceManager)
foreach(icon_size IN LISTS APP_ICON_SIZES)
    install(FILES resources/external/icons/${icon_size}x${icon_size}/QLinuxDeviceManager.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${icon_size}x${icon_size}/apps
        RENAME ${APP_DESKTOP_ID}.png)
endforeach()
install(FILES resources/external/icons/QLinuxDeviceManager.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
    RENAME ${APP_DESKTOP_ID}.svg)
# External application icon sets; no assets are embedded into the GPL executable.
target_compile_definitions(qlinuxdevicemanager PRIVATE QLDM_HAVE_ICON_PATHS)
set(QLDM_ICON_THEME_DIR "${CMAKE_INSTALL_FULL_DATADIR}/${APP_NAME}/icons")
file(RELATIVE_PATH QLDM_RELATIVE_ICON_THEME_DIR "${CMAKE_INSTALL_FULL_BINDIR}" "${QLDM_ICON_THEME_DIR}")
configure_file(resources/embedded/iconpaths.h.in generated/iconpaths.h @ONLY)
option(ICONS8_ICONS "Install the separately licensed Icons8 icon set" ON)
install(DIRECTORY resources/external/icon-themes/
    DESTINATION ${CMAKE_INSTALL_DATADIR}/${APP_NAME}/icons
    PATTERN "Icons8 Windows 11 Color" EXCLUDE
    PATTERN "README.md" EXCLUDE)
if(ICONS8_ICONS)
    install(DIRECTORY "resources/external/icon-themes/Icons8 Windows 11 Color"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/${APP_NAME}/icons)
endif()
# Keep local builds usable without installation; the data stays outside the binary.
configure_file("${ACPI_NAME_FILE}" "${CMAKE_CURRENT_BINARY_DIR}/acpi-pnp.ids" COPYONLY)
install(FILES "${ACPI_NAME_FILE}" DESTINATION ${CMAKE_INSTALL_DATADIR}/${APP_NAME})
set(BLUETOOTH_SERVICE_FILE "${CMAKE_CURRENT_SOURCE_DIR}/resources/external/device-names/bluetooth-services.ids")
configure_file("${BLUETOOTH_SERVICE_FILE}" "${CMAKE_CURRENT_BINARY_DIR}/bluetooth-services.ids" COPYONLY)
install(FILES "${BLUETOOTH_SERVICE_FILE}" DESTINATION ${CMAKE_INSTALL_DATADIR}/${APP_NAME})
set(PCIE_TERMS_FILE "${CMAKE_CURRENT_SOURCE_DIR}/resources/external/device-names/pcie-terms.tsv")
configure_file("${PCIE_TERMS_FILE}" "${CMAKE_CURRENT_BINARY_DIR}/pcie-terms.tsv" COPYONLY)
install(FILES "${PCIE_TERMS_FILE}" DESTINATION ${CMAKE_INSTALL_DATADIR}/${APP_NAME})
target_compile_definitions(qlinuxdevicemanager PRIVATE
    QLDM_INSTALLED_BLUETOOTH_SERVICES="${CMAKE_INSTALL_FULL_DATADIR}/${APP_NAME}/bluetooth-services.ids")
target_compile_definitions(qlinuxdevicemanager PRIVATE
    QLDM_INSTALLED_PCIE_TERMS="${CMAKE_INSTALL_FULL_DATADIR}/${APP_NAME}/pcie-terms.tsv")
target_compile_definitions(qlinuxdevicemanager PRIVATE
    QLDM_INSTALLED_ACPI_IDS="${CMAKE_INSTALL_FULL_DATADIR}/${APP_NAME}/acpi-pnp.ids")
target_link_libraries(qlinuxdevicemanager PRIVATE qldm-core)

# Optional tools: basic viewing never requires Linguist.
find_package(Qt6 ${APP_MINIMUM_QT} QUIET COMPONENTS LinguistTools)
if(TARGET Qt6::lupdate)
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_custom_target(update-translations
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/device-name-data.py"
                translations --lupdate $<TARGET_FILE:Qt6::lupdate>)
    else()
        message(STATUS "Python3 is needed only for the update-translations maintenance target")
    endif()
endif()
if(TARGET Qt6::lrelease)
    qt_add_translation(QM_FILES resources/external/translations/qlinuxdevicemanager_en.ts)
    add_custom_target(translations ALL DEPENDS ${QM_FILES})
    install(FILES ${QM_FILES} DESTINATION ${CMAKE_INSTALL_DATADIR}/QLinuxDeviceManager/translations)
else()
    list(APPEND QLDM_MISSING_DEPENDENCIES "Qt Linguist lrelease (translation catalogs)")
endif()
