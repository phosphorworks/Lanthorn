# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Lanthorn: Moddable Wayland greeter for greetd and Phosphor. It builds on
# phosphor-libs, phosphor-components and selected phosphor-shell-libs targets
# pinned in cmake/LanthornDependencies.cmake.
#
# Standalone (`cmake --workflow --preset dev`) this tree adds those libraries
# and then its own code. An app or the workspace superbuild that adds it as a
# subproject has added the libraries already, and its pin is the one in use.

# 3.24: phosphor-components and phosphor-shell-libs ask for find_package(... GLOBAL).
# The presets (CMakePresets.json) need 3.25.
cmake_minimum_required(VERSION 3.24)

project(Lanthorn VERSION 0.1.0 LANGUAGES C CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(LANTHORN_TOP_LEVEL ON)
else()
    set(LANTHORN_TOP_LEVEL OFF)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOMOC_PARALLEL_ENABLED ON)

if(LANTHORN_TOP_LEVEL)
    option(CMAKE_UNITY_BUILD "Enable unity builds for faster compilation" ON)
    set(CMAKE_UNITY_BUILD_BATCH_SIZE 16 CACHE STRING "Number of sources per unity batch")
else()
    option(LANTHORN_UNITY_BUILD "Build Lanthorn and the libraries it adds as unity builds" ON)
    set(CMAKE_UNITY_BUILD ${LANTHORN_UNITY_BUILD})
    set(CMAKE_UNITY_BUILD_BATCH_SIZE 16)
endif()
option(ENABLE_PCH "Share one precompiled header across the test targets" ON)

if(LANTHORN_TOP_LEVEL)
    find_program(CCACHE_PROGRAM ccache)
    if(CCACHE_PROGRAM)
        set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
        set(CMAKE_C_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
    endif()
endif()

if(NOT DEFINED QT_MIN_VERSION)
    set(QT_MIN_VERSION "6.11.0")
endif()
if(NOT DEFINED KF_MIN_VERSION)
    set(KF_MIN_VERSION "6.26.0")
endif()

find_package(ECM ${KF_MIN_VERSION} REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

# Before KDECMakeSettings, which includes CTest and locks BUILD_TESTING
# into the cache as ON.
option(BUILD_TESTING "Build the test suite" OFF)

include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(FeatureSummary)

# The Qt6 string-literal rule as a compile error: no implicit const char*
# to QString.
add_compile_definitions(QT_NO_CAST_FROM_ASCII)

if(LANTHORN_TOP_LEVEL)
    include(KDEClangFormat)
    file(GLOB_RECURSE LANTHORN_CLANG_FORMAT_FILES
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/*.h
        ${CMAKE_CURRENT_SOURCE_DIR}/lanthorn/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/lanthorn/*.h
    )
    kde_clang_format(${LANTHORN_CLANG_FORMAT_FILES})
endif()

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS
    Concurrent
    Core
    DBus
    Gui
    Network
    Qml
    Quick
    QuickControls2
    ShaderTools
    Svg
    WaylandClient
    Widgets
)

if(QT_KNOWN_POLICY_QTP0001)
    qt_policy(SET QTP0001 NEW)
endif()
if(QT_KNOWN_POLICY_QTP0004)
    qt_policy(SET QTP0004 NEW)
endif()

foreach(_lanthorn_private GuiPrivate ShaderToolsPrivate WaylandClientPrivate)
    if(NOT TARGET Qt6::${_lanthorn_private})
        find_package(Qt6${_lanthorn_private} CONFIG REQUIRED)
    endif()
endforeach()
find_package(Wayland REQUIRED COMPONENTS Client)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/LanthornDependencies.cmake")
if(LANTHORN_TOP_LEVEL)
    set(PHOSPHOR_EMBED_APP "lanthorn")
endif()
lanthorn_add_phosphor_libraries()
# The suite folder's name (PHOSPHOR_SUITE_DIRECTORY_NAME) and the shared test
# helpers (PhosphorTestIsolation, PhosphorTestPch) come from phosphor-libs.
include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorSuite.cmake")
if(LANTHORN_TOP_LEVEL)
    phosphor_embedded_dirs(LIBDIR LANTHORN_PRIVATE_LIBDIR)
    if(IS_ABSOLUTE "${LANTHORN_PRIVATE_LIBDIR}")
        set(_lanthorn_private_libdir_full "${LANTHORN_PRIVATE_LIBDIR}")
    else()
        set(_lanthorn_private_libdir_full "${CMAKE_INSTALL_PREFIX}/${LANTHORN_PRIVATE_LIBDIR}")
    endif()
    file(RELATIVE_PATH _lanthorn_rpath "${KDE_INSTALL_FULL_BINDIR}" "${_lanthorn_private_libdir_full}")
    set(CMAKE_INSTALL_RPATH "$ORIGIN/${_lanthorn_rpath}")
endif()

# The application's own libraries, then the application.
add_subdirectory(libs/lanthorn-core)
add_subdirectory(lanthorn)

if(LANTHORN_TOP_LEVEL)
    if(BUILD_TESTING AND ENABLE_PCH)
        include(PhosphorTestPch)
        phosphor_share_test_pch()
    endif()
    if(BUILD_TESTING)
        include(PhosphorTestIsolation)
        phosphor_check_test_isolation()
        include(PhosphorTestQmlRuntime)
        phosphor_apply_test_qml_runtime_fixes()
    endif()
    feature_summary(WHAT REQUIRED_PACKAGES_FOUND REQUIRED_PACKAGES_NOT_FOUND
                         OPTIONAL_PACKAGES_FOUND OPTIONAL_PACKAGES_NOT_FOUND
                    FATAL_ON_MISSING_REQUIRED_PACKAGES)
endif()
