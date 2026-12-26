# Included once for the executable providing desktop or web reports.
if(GUI)
    set(report_target qlinuxdevicemanager)
else()
    set(report_target qlinuxdevicemanager-web)
endif()
# Preserve relocated installations even with custom bindir/datadir settings.
file(RELATIVE_PATH QLDM_RELATIVE_ICON_THEMES "${CMAKE_INSTALL_FULL_BINDIR}"
    "${CMAKE_INSTALL_FULL_DATADIR}/${APP_NAME}/icons")
target_sources(${report_target} PRIVATE ${ICON_FILE_SOURCES})
target_compile_definitions(${report_target} PRIVATE
    QLDM_RELATIVE_ICON_THEMES="${QLDM_RELATIVE_ICON_THEMES}"
    QLDM_INSTALLED_BLUETOOTH_SERVICES="${CMAKE_INSTALL_FULL_DATADIR}/${APP_NAME}/bluetooth-services.ids"
    QLDM_INSTALLED_PCIE_TERMS="${CMAKE_INSTALL_FULL_DATADIR}/${APP_NAME}/pcie-terms.tsv"
    QLDM_INSTALLED_ACPI_IDS="${CMAKE_INSTALL_FULL_DATADIR}/${APP_NAME}/acpi-pnp.ids"
    QLDM_INSTALLED_ICON_THEMES="${CMAKE_INSTALL_FULL_DATADIR}/${APP_NAME}/icons")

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
