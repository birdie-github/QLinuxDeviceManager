# Included from the project root so source and install paths stay relative to it.
find_package(Qt6 ${APP_MINIMUM_QT} REQUIRED COMPONENTS Widgets)
option(ENABLE_DONATION_BUTTON "Include the toolbar donation button and its preference" ON)
option(AUDIO "Use optional libpulse for local audio session information" ON)
if(AUDIO)
    pkg_check_modules(PULSE QUIET IMPORTED_TARGET libpulse>=5.0)
endif()
# Headers only: session libraries are opened on demand with QLibrary (dlopen).
# Do not link PkgConfig targets for these backends into the executable.
pkg_check_modules(DISPLAY_X11 REQUIRED xcb-randr)
pkg_check_modules(DISPLAY_WAYLAND REQUIRED wayland-client>=1.20)

set(DEVICE_SEARCH_SOURCES
    src/receivers/search/searchdocument.h
    src/receivers/search/devicesearch.h src/receivers/search/devicesearch.cpp)

set(DEVICE_MODEL_SOURCES
    src/receivers/gui/devicefilter.h src/receivers/gui/devicefilter.cpp
    src/receivers/gui/devicemodel.h src/receivers/gui/devicemodel.cpp
    src/receivers/gui/icontheme.h src/receivers/gui/icontheme.cpp)

add_executable(qlinuxdevicemanager
    ${DEVICE_SEARCH_SOURCES}
    src/collectors/devices/display/displayx11.cpp src/collectors/devices/display/displaywayland.cpp
    src/main.cpp
    src/receivers/gui/reporttable.h src/receivers/gui/reporttable.cpp
    src/collectors/inventory/enumerator.h src/collectors/inventory/enumerator.cpp
    src/collectors/inventory/hotplugstate.h src/collectors/inventory/hotplugstate.cpp
    src/receivers/gui/deviceroles.h
    ${DEVICE_MODEL_SOURCES}
    src/receivers/gui/mainwindow.h src/receivers/gui/mainwindow.cpp
    src/receivers/gui/aboutdialog.h src/receivers/gui/aboutdialog.cpp
    ${REPORT_EXPORT_SOURCES}
    ${WEB_REPORT_SOURCES}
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
target_device_properties(qlinuxdevicemanager PRIVATE)
target_compile_definitions(qlinuxdevicemanager PRIVATE QLDM_QUERY_HELPERS QLDM_DESKTOP_SESSION)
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
target_link_libraries(qlinuxdevicemanager PRIVATE Qt6::Widgets Qt6::Network)
if(AUDIO AND TARGET PkgConfig::PULSE)
    target_link_libraries(qlinuxdevicemanager PRIVATE PkgConfig::PULSE)
    target_compile_definitions(qlinuxdevicemanager PRIVATE QLDM_HAVE_PULSE)
    message(STATUS "Audio session information: enabled (libpulse)")
elseif(AUDIO)
    list(APPEND QLDM_MISSING_DEPENDENCIES "libpulse >= 5.0 (audio session information)")
else()
    message(STATUS "Audio session information: disabled")
endif()
if(KMOD AND TARGET PkgConfig::KMOD)
    target_link_libraries(qlinuxdevicemanager PRIVATE PkgConfig::KMOD)
    target_compile_definitions(qlinuxdevicemanager PRIVATE QLDM_HAVE_KMOD)
    message(STATUS "Module description naming: enabled (libkmod)")
elseif(NOT KMOD)
    message(STATUS "Module description naming: disabled")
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
