# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The Lanthorn application: the org.phosphor_works.lanthorn QML module and
# host controllers (lanthorn_ui, shared by the binary and the tests), the
# lanthorn binary, branding icons, desktop metadata, and tests.

# Suppress -Wmissing-include-dirs for Qt-generated QML module resource sub-targets.
set_property(DIRECTORY APPEND PROPERTY COMPILE_OPTIONS "-Wno-missing-include-dirs")

set(_lanthorn_qml_files
    qml/Main.qml
    qml/GreeterScreen.qml
    qml/GreeterSlot.qml
    qml/GreeterWallpaper.qml
    qml/layouts/Centered.qml
    qml/layouts/Side.qml
    qml/layouts/Minimal.qml
    qml/layouts/Fallback.qml
    qml/widgets/ClockWidget.qml
    qml/widgets/UserWidget.qml
    qml/widgets/SessionWidget.qml
    qml/widgets/PowerWidget.qml
    qml/widgets/KeyboardWidget.qml
    qml/widgets/AccessWidget.qml
    qml/widgets/HostWidget.qml
    qml/widgets/StatusWidget.qml
    qml/widgets/ScreenKeyboard.qml
)

# Strip leading "qml/" so resource URLs match GreeterRegistry's canonical paths:
# qrc:/qt/qml/org/phosphor_works/lanthorn/{Main,GreeterScreen,layouts/*,widgets/*}.qml
foreach(_qml_file IN LISTS _lanthorn_qml_files)
    string(REGEX REPLACE "^qml/" "" _qml_alias "${_qml_file}")
    set_source_files_properties(${_qml_file}
        PROPERTIES
            QT_RESOURCE_ALIAS "${_qml_alias}"
    )
endforeach()

set(_lanthorn_qml_import_paths "${CMAKE_BINARY_DIR}/qml")
foreach(_import_path IN ITEMS
    "${PhosphorDesign_STATIC_QML_IMPORT_PATH}"
    "${PhosphorShellPower_STATIC_QML_IMPORT_PATH}"
    "${PhosphorSurfaceQuick_STATIC_QML_IMPORT_PATH}")
    if(_import_path AND NOT _import_path IN_LIST _lanthorn_qml_import_paths)
        list(APPEND _lanthorn_qml_import_paths "${_import_path}")
    endif()
endforeach()

qt_add_library(lanthorn_ui STATIC)
qt_add_qml_module(lanthorn_ui
    URI org.phosphor_works.lanthorn
    VERSION 1.0
    IMPORT_PATH ${_lanthorn_qml_import_paths}
    DEPENDENCIES
        Phosphor.Design
        Phosphor.Power
        org.phosphor.surface
    SOURCES
        src/PhosphorKioskBridge.h
        src/PhosphorKioskBridge.cpp
        src/GreeterAppController.h
        src/GreeterAppController.cpp
        src/OutputWindowManager.h
        src/OutputWindowManager.cpp
        src/ShotController.h
        src/ShotController.cpp
    QML_FILES ${_lanthorn_qml_files}
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/org/phosphor_works/lanthorn
)
target_include_directories(lanthorn_ui
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(lanthorn_ui
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        Qt6::QuickControls2
        Qt6::DBus
        LanthornCore::LanthornCore
        PhosphorDesign::PhosphorDesignQml
        PhosphorDesignQmlplugin
        PhosphorTheme::PhosphorTheme
        PhosphorShell::PhosphorShell
        PhosphorShellPower::PhosphorShellPowerQml
        PhosphorShellPowerQmlplugin
        PhosphorServiceSession::PhosphorServiceSession
        PhosphorServiceUPower::PhosphorServiceUPower
        PhosphorServiceNetwork::PhosphorServiceNetwork
        PhosphorLayer::PhosphorLayer
        PhosphorLayer::Wayland
        PhosphorIpc::PhosphorIpc
        PhosphorPaths::PhosphorPaths
        PhosphorSurface::PhosphorSurface
        PhosphorSurfaceQuick::PhosphorSurfaceQuick
        PhosphorSurfaceQuick::PhosphorSurfaceQuickQml
        PhosphorSurfaceQuickQmlplugin
        PhosphorWayland::PhosphorWayland
)

qt_add_executable(lanthorn src/main.cpp)
target_link_libraries(lanthorn
    PRIVATE
        lanthorn_ui
        lanthorn_uiplugin
)
install(TARGETS lanthorn RUNTIME DESTINATION ${KDE_INSTALL_BINDIR})
if(LANTHORN_TOP_LEVEL)
    phosphor_install_embedded(FOR lanthorn)
endif()

install(FILES data/org.phosphor_works.Lanthorn.desktop DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES data/org.phosphor_works.Lanthorn.metainfo.xml DESTINATION ${KDE_INSTALL_METAINFODIR})

if(LANTHORN_TOP_LEVEL)
    lanthorn_fetch_dependency(branding)
    if(IS_DIRECTORY "${branding_SOURCE_DIR}/hicolor" OR NOT CPM_branding_SOURCE)
        include(${branding_SOURCE_DIR}/cmake/PhosphorBranding.cmake)
        phosphor_install_brand_icons(org.phosphor_works.Lanthorn lanthorn)
    else()
        message(STATUS "Lanthorn: skipping brand icon install (no hicolor/ in ${branding_SOURCE_DIR})")
    endif()
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
