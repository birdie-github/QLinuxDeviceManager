# Each service has an independent native fallback. Share only the Qt dependency.
option(UDISKS2 "Use optional QtDBus for cached UDisks2 storage metadata" ON)
option(BLUETOOTH "Use optional QtDBus for BlueZ Bluetooth metadata" ON)
option(WIRELESS_DBUS "Use optional QtDBus for NetworkManager and wpa_supplicant metadata" ON)

set(QLDM_DBUS_DEFINITIONS "")
set(dbus_features "")
if(UDISKS2)
    list(APPEND QLDM_DBUS_DEFINITIONS QLDM_HAVE_UDISKS2)
    list(APPEND dbus_features "UDisks2 storage metadata")
endif()
if(BLUETOOTH)
    list(APPEND QLDM_DBUS_DEFINITIONS QLDM_HAVE_BLUEZ)
    list(APPEND dbus_features "BlueZ Bluetooth metadata")
endif()
if(WIRELESS_DBUS)
    list(APPEND QLDM_DBUS_DEFINITIONS QLDM_HAVE_WIRELESS_DBUS)
    list(APPEND dbus_features "NetworkManager and wpa_supplicant wireless metadata")
endif()
if(QLDM_DBUS_DEFINITIONS)
    find_package(Qt6 ${APP_MINIMUM_QT} QUIET COMPONENTS DBus)
    list(JOIN dbus_features ", " dbus_features)
    if(TARGET Qt6::DBus)
        message(STATUS "QtDBus enabled for: ${dbus_features}")
    else()
        list(APPEND QLDM_MISSING_DEPENDENCIES "QtDBus >= ${APP_MINIMUM_QT} (${dbus_features})")
    endif()
else()
    message(STATUS "QtDBus metadata: disabled")
endif()
pkg_check_modules(V4L2 REQUIRED IMPORTED_TARGET libv4l2)

if(GUI OR WEB)
    option(AUDIO "Use optional libpulse for local audio session information" ON)
    if(AUDIO)
        pkg_check_modules(PULSE QUIET IMPORTED_TARGET libpulse>=5.0)
        if(TARGET PkgConfig::PULSE)
            message(STATUS "Audio session information: enabled (libpulse)")
        else()
            list(APPEND QLDM_MISSING_DEPENDENCIES "libpulse >= 5.0 (audio session information)")
        endif()
    else()
        message(STATUS "Audio session information: disabled")
    endif()
endif()
option(DISPLAY_INFO "Use optional libdisplay-info for monitor EDID decoding" ON)
if(DISPLAY_INFO)
    pkg_check_modules(DISPLAY_INFO QUIET IMPORTED_TARGET libdisplay-info>=0.1.1)
endif()
# Full snapshots and documents. Keep receiver sources and desktop services out.
set(DEVICE_PROPERTY_SOURCES
    src/collectors/collectionsession.h src/collectors/collectionsession.cpp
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
    src/collectors/devices/display/displaybackend.h
    src/collectors/devices/display/displayidentity.h src/collectors/devices/display/displayidentity.cpp
    ${STORAGE_SOURCES}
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
function(enable_efi_report target scope)
    if(NOT TARGET PkgConfig::EVD)
        return()
    endif()
    target_sources(${target} PRIVATE src/reports/devices/efidecode.cpp)
    target_compile_definitions(${target} ${scope} QLDM_HAVE_EFIVARDECODE)
    target_link_libraries(${target} ${scope} PkgConfig::EVD)
    if("-DEVD_STATIC" IN_LIST EVD_CFLAGS_OTHER)
        target_link_directories(${target} ${scope} ${EVD_STATIC_LIBRARY_DIRS})
        target_link_libraries(${target} ${scope} ${EVD_STATIC_LIBRARIES})
        target_link_options(${target} ${scope} ${EVD_STATIC_LDFLAGS_OTHER})
    endif()
endfunction()

if(TARGET PkgConfig::EVD)
    message(STATUS "UEFI variable decoding: enabled")
else()
    list(APPEND QLDM_MISSING_DEPENDENCIES "libefivardecode (UEFI variable decoding)")
endif()
if(DISPLAY_INFO AND TARGET PkgConfig::DISPLAY_INFO)
    message(STATUS "Monitor EDID decoding: enabled (libdisplay-info ${DISPLAY_INFO_VERSION})")
elseif(DISPLAY_INFO)
    list(APPEND QLDM_MISSING_DEPENDENCIES "libdisplay-info >= 0.1.1 (monitor EDID decoding)")
else()
    message(STATUS "Monitor EDID decoding: disabled; kernel mode names remain available")
endif()

# Keep sources private. Propagate dependency flags and link options from fixture objects.
function(target_device_properties target scope)
    target_sources(${target} PRIVATE ${DEVICE_PROPERTY_SOURCES})
    target_link_libraries(${target} ${scope} qldm-core PkgConfig::UDEV PkgConfig::V4L2 ${CMAKE_DL_LIBS})
    enable_efi_report(${target} ${scope})
    enable_monitor_decoder(${target} ${scope})
    if(QLDM_DBUS_DEFINITIONS AND TARGET Qt6::DBus)
        target_link_libraries(${target} ${scope} Qt6::DBus)
        target_compile_definitions(${target} ${scope} ${QLDM_DBUS_DEFINITIONS})
    endif()
endfunction()

# Only executables that dispatch the private child commands may self-spawn.
# Fixture objects use target_device_properties without live session access.
function(target_device_host target)
    target_device_properties(${target} PRIVATE)
    target_sources(${target} PRIVATE src/receivers/queryhelpers.h)
    target_compile_definitions(${target} PRIVATE QLDM_QUERY_HELPERS)
    if(AUDIO AND TARGET PkgConfig::PULSE)
        target_link_libraries(${target} PRIVATE PkgConfig::PULSE)
        target_compile_definitions(${target} PRIVATE QLDM_HAVE_PULSE)
    endif()
endfunction()
