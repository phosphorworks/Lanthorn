# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# LanthornCore: the first library of Lanthorn. It configures alone from this
# directory too, with its own project().

cmake_minimum_required(VERSION 3.20)

set(LANTHORNCORE_VERSION "0.1.0")

# The Qt floor this library requires and advertises in its Config file: the
# tree's QT_MIN_VERSION in-tree, its own value standalone.
if(DEFINED QT_MIN_VERSION)
    set(LANTHORNCORE_QT_MIN ${QT_MIN_VERSION})
else()
    set(LANTHORNCORE_QT_MIN "6.11.0")
endif()

if(NOT PROJECT_VERSION)
    project(LanthornCore VERSION ${LANTHORNCORE_VERSION} LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_AUTOMOC ON)
endif()

include(GenerateExportHeader)

find_package(Qt6 ${LANTHORNCORE_QT_MIN} REQUIRED COMPONENTS Core Gui Network DBus)
if(NOT TARGET PhosphorPackages::PhosphorPackages)
    find_package(PhosphorPackages CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorRegistry::PhosphorRegistry)
    find_package(PhosphorRegistry CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorSurface::PhosphorSurface)
    find_package(PhosphorSurface CONFIG REQUIRED)
endif()

add_library(LanthornCore SHARED
    include/LanthornCore/GreetdClient.h
    include/LanthornCore/GreeterConfig.h
    include/LanthornCore/GreeterModel.h
    include/LanthornCore/GreeterRegistry.h
    include/LanthornCore/LookExporter.h
    include/LanthornCore/PathSafety.h
    include/LanthornCore/SessionCatalog.h
    include/LanthornCore/ShaderPackCatalog.h
    include/LanthornCore/UserCatalog.h
    include/LanthornCore/Version.h
    src/GreetdClient.cpp
    src/GreeterConfig.cpp
    src/GreeterModel.cpp
    src/GreeterRegistry.cpp
    src/LookExporter.cpp
    src/PathSafety.cpp
    src/SessionCatalog.cpp
    src/ShaderPackCatalog.cpp
    src/UserCatalog.cpp
    src/Version.cpp
)
add_library(LanthornCore::LanthornCore ALIAS LanthornCore)

generate_export_header(LanthornCore
    EXPORT_FILE_NAME lanthorncore_export.h
    EXPORT_MACRO_NAME LANTHORNCORE_EXPORT
)

if(NOT DEFINED KDE_INSTALL_INCLUDEDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_INCLUDEDIR ${CMAKE_INSTALL_INCLUDEDIR})
endif()

target_include_directories(LanthornCore
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>
        $<INSTALL_INTERFACE:${KDE_INSTALL_INCLUDEDIR}>
)

target_compile_features(LanthornCore PUBLIC cxx_std_23)
target_compile_definitions(LanthornCore PRIVATE LANTHORNCORE_VERSION_STRING="${LANTHORNCORE_VERSION}")

target_link_libraries(LanthornCore
    PUBLIC
        Qt6::Core
        Qt6::Gui
        PhosphorPackages::PhosphorPackages
        PhosphorSurface::PhosphorSurface
    PRIVATE
        Qt6::Network
        Qt6::DBus
        PhosphorRegistry::PhosphorRegistry
)

# Install

if(NOT DEFINED KDE_INSTALL_LIBDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_LIBDIR ${CMAKE_INSTALL_LIBDIR})
endif()
if(NOT DEFINED KDE_INSTALL_BINDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_BINDIR ${CMAKE_INSTALL_BINDIR})
endif()

set_target_properties(LanthornCore PROPERTIES
    VERSION ${LANTHORNCORE_VERSION}
    SOVERSION 0
    AUTOMOC ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

include(CMakePackageConfigHelpers)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/LanthornCoreConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/LanthornCoreConfig.cmake"
    INSTALL_DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/LanthornCore
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/LanthornCoreConfigVersion.cmake"
    VERSION ${LANTHORNCORE_VERSION}
    COMPATIBILITY SameMajorVersion
)

if(COMMAND phosphor_install_targets)
    phosphor_install_targets(TARGETS LanthornCore EXPORT LanthornCoreTargets)
    phosphor_install_devel(DIRECTORY include/LanthornCore
        DESTINATION ${KDE_INSTALL_INCLUDEDIR}
    )
    phosphor_install_devel(FILES "${CMAKE_CURRENT_BINARY_DIR}/lanthorncore_export.h"
        DESTINATION ${KDE_INSTALL_INCLUDEDIR}/LanthornCore
    )
    phosphor_install_devel(EXPORT LanthornCoreTargets
        FILE LanthornCoreTargets.cmake
        NAMESPACE LanthornCore::
        DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/LanthornCore
    )
    phosphor_install_devel(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/LanthornCoreConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/LanthornCoreConfigVersion.cmake"
        DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/LanthornCore
    )
else()
    install(TARGETS LanthornCore
        EXPORT LanthornCoreTargets
        LIBRARY DESTINATION ${KDE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${KDE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${KDE_INSTALL_BINDIR}
    )
    install(DIRECTORY include/LanthornCore
        DESTINATION ${KDE_INSTALL_INCLUDEDIR}
    )
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/lanthorncore_export.h"
        DESTINATION ${KDE_INSTALL_INCLUDEDIR}/LanthornCore
    )
    install(EXPORT LanthornCoreTargets
        FILE LanthornCoreTargets.cmake
        NAMESPACE LanthornCore::
        DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/LanthornCore
    )
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/LanthornCoreConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/LanthornCoreConfigVersion.cmake"
        DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/LanthornCore
    )
endif()

# Tests

if(CMAKE_PROJECT_NAME STREQUAL "LanthornCore" OR BUILD_TESTING)
    enable_testing()
    add_subdirectory(tests)
endif()
