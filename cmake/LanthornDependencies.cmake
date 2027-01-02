# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: GPL-3.0-or-later
#
# What Lanthorn builds from that is not in this repository, each pinned to one
# archive by version, URL and SHA-256: the phosphor-libs, phosphor-components
# and phosphor-shell-libs commits it builds against, and the suite's branding
# release. This file is the only place these pins live. phosphor-libs pins its
# own third-party sources (Luau, jsoncons) in its cmake/PhosphorDependencies.cmake,
# at the commit pinned here.
#
# How each archive is obtained, in order:
#
#   1. PHOSPHOR_LIBS_INSTALLED=ON links an installed phosphor-libs built from
#      the pinned commit instead of compiling its tree. It unpacks the archive
#      only for the shared CMake modules (PhosphorSuite and test helpers).
#   2. PHOSPHOR_DEPS_ARCHIVES names a directory holding the archives under their
#      FILE names: these and phosphor-libs'. Each is checked against its SHA-256
#      and extracted into the build tree. Nothing is downloaded and CPM is never
#      loaded, so this is the path an offline packaging build takes.
#   3. PHOSPHOR_LIBS_GIT_REF, PHOSPHOR_COMPONENTS_GIT_REF or
#      PHOSPHOR_SHELL_LIBS_GIT_REF names a branch, tag or commit. CPM clones
#      that library at that ref instead of its pinned archive, for building
#      against a library change before it is pinned.
#   4. Otherwise CPM.cmake (pinned by hash) downloads the pinned archive once
#      into CPM_SOURCE_CACHE, .cache/cpm at this repository's root unless the
#      cache variable or the environment variable says otherwise.
#
# CPM's own override applies to 3 and 4: -DCPM_phosphor-libs_SOURCE=<dir>,
# -DCPM_phosphor-components_SOURCE=<dir> and
# -DCPM_phosphor-shell-libs_SOURCE=<dir> build local checkouts, such as the
# sibling repositories, in place of either.
#
# Script mode, for packagers and CI:
#
#   cmake -DPHOSPHOR_DEPS_FETCH=<dir> -P cmake/LanthornDependencies.cmake
#
# downloads every archive the build needs into <dir> under its FILE name and
# checks it: the ones pinned here, then the ones the pinned phosphor-libs tree
# pins, so <dir> can be handed to PHOSPHOR_DEPS_ARCHIVES.
#
# Bumping a pin: change its VERSION, URL, FILE and SHA256 together, with the
# hash taken from a download you checked.

include_guard(GLOBAL)

# The address that serves the phosphor-works repositories. Each pin of one of
# them names its archive under this address. With -DPHOSPHOR_FORGE=<url>, a
# build fetches from another address that serves the same archives, such as
# the organization under a new name. The pin files of the pinned libraries
# read the same variable. workspace/tools/sync writes the default.
if(NOT PHOSPHOR_FORGE)
    set(PHOSPHOR_FORGE "https://github.com/phosphorworks")
endif()

# ─── Pins ────────────────────────────────────────────────────────────────────
set(LANTHORN_DEPS phosphor-libs phosphor-components phosphor-shell-libs branding)

# The phosphor-libs commit (LGPL-2.1-or-later, phosphorworks/phosphor-libs)
# Lanthorn builds against. A commit, not a release, so VERSION is
# the commit hash.
set(LANTHORN_DEP_phosphor-libs_VERSION "85bf7c428dbd424fa32dc7ab6123ae662d93b9ae")
set(LANTHORN_DEP_phosphor-libs_URL "${PHOSPHOR_FORGE}/phosphor-libs/archive/85bf7c428dbd424fa32dc7ab6123ae662d93b9ae.tar.gz")
set(LANTHORN_DEP_phosphor-libs_FILE "phosphor-libs-85bf7c428dbd424fa32dc7ab6123ae662d93b9ae.tar.gz")
set(LANTHORN_DEP_phosphor-libs_SHA256 "7594934f61f3f002ea8ee2f7402eee2cf1ae92fecbc95cc5db189463da43af32")

# The phosphor-components commit (LGPL-2.1-or-later,
# phosphorworks/phosphor-components): the Phosphor.Design QML module used by
# Lanthorn and phosphor-shell-libs.
set(LANTHORN_DEP_phosphor-components_VERSION "58f134730328bf25e4308ace24780850c5114013")
set(LANTHORN_DEP_phosphor-components_URL "${PHOSPHOR_FORGE}/phosphor-components/archive/58f134730328bf25e4308ace24780850c5114013.tar.gz")
set(LANTHORN_DEP_phosphor-components_FILE "phosphor-components-58f134730328bf25e4308ace24780850c5114013.tar.gz")
set(LANTHORN_DEP_phosphor-components_SHA256 "8f9187eaa29539601f68429ed2eca44c5d304516af959865cfcad5a50c8beb9b")

# The phosphor-shell-libs commit (LGPL-2.1-or-later,
# phosphorworks/phosphor-shell-libs): theme, shell clock, power menu, and
# logind/UPower/NetworkManager services. Lanthorn builds only the sub-libraries
# it links (no PipeWire, MPRIS, SNI, Polkit, Notifications, or Portals).
set(LANTHORN_DEP_phosphor-shell-libs_VERSION "f619871297f029a4386614b7555958c2fc418ffd")
set(LANTHORN_DEP_phosphor-shell-libs_URL "${PHOSPHOR_FORGE}/phosphor-shell-libs/archive/f619871297f029a4386614b7555958c2fc418ffd.tar.gz")
set(LANTHORN_DEP_phosphor-shell-libs_FILE "phosphor-shell-libs-f619871297f029a4386614b7555958c2fc418ffd.tar.gz")
set(LANTHORN_DEP_phosphor-shell-libs_SHA256 "28fc1470c06cb5f5adef645400938cec1f60167485887954fc6e7449ed94b73f")

# The suite's branding release (CC-BY-SA-4.0, phosphorworks/branding):
# Lanthorn's icon, installed from it with its cmake/PhosphorBranding.cmake.
set(LANTHORN_DEP_branding_VERSION "0.5.0")
set(LANTHORN_DEP_branding_URL "${PHOSPHOR_FORGE}/branding/releases/download/v0.5.0/phosphor-branding-0.5.0.tar.gz")
set(LANTHORN_DEP_branding_FILE "phosphor-branding-0.5.0.tar.gz")
set(LANTHORN_DEP_branding_SHA256 "414151761e9d1f4ba3e0a822c4fce51c23686472ac4a7141fde835e1f600edf8")

# CPM.cmake itself, the same release phosphor-libs pins, so that tree uses
# this copy.
set(PHOSPHOR_CPM_VERSION "0.43.2")
set(PHOSPHOR_CPM_SHA256 "49a3bef91ceb65bb66d57255e12d1ffd22abc2f6408fa9fe4534c544a2f232aa")

get_filename_component(_LANTHORN_DEPS_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# _lanthorn_extract(<archive> <dest> <stamp>): <archive> unpacked into
# <dest> with its single top-level directory removed. The stamp is written after
# the extraction finishes, so one cut short is redone next time.
function(_lanthorn_extract archive dest stamp)
    if(EXISTS "${stamp}" AND IS_DIRECTORY "${dest}")
        return()
    endif()
    file(REMOVE_RECURSE "${dest}" "${dest}.tmp")
    file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${dest}.tmp")
    file(GLOB _top LIST_DIRECTORIES true "${dest}.tmp/*")
    list(LENGTH _top _count)
    if(_count EQUAL 1 AND IS_DIRECTORY "${_top}")
        file(RENAME "${_top}" "${dest}")
        file(REMOVE_RECURSE "${dest}.tmp")
    else()
        file(RENAME "${dest}.tmp" "${dest}")
    endif()
    file(TOUCH "${stamp}")
endfunction()

# _lanthorn_download_file(<url> <file> <sha256> <hint> <limit>...): <url> as <file>.
# To a .part file, renamed only once its hash checks, so a broken download
# never sits under the real name. Three tries, because a network fault is often
# short. A wrong hash or an HTTP error such as 404 gets no second one. <hint>
# ends the message of a failed download, and <limit> is the time limit that
# file(DOWNLOAD) gets.
function(_lanthorn_download_file url file sha256 hint)
    foreach(try RANGE 1 3)
        file(DOWNLOAD "${url}" "${file}.part" ${ARGN} STATUS status LOG log)
        list(GET status 0 code)
        if(code EQUAL 0 OR try EQUAL 3
           OR (code EQUAL 22 AND NOT log MATCHES "returned error: (408|429|5[0-9][0-9])"))
            break()
        endif()
        message(STATUS "Could not download ${url} (${status}). Trying again in 5 seconds")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 5)
    endforeach()
    if(NOT code EQUAL 0)
        file(REMOVE "${file}.part")
        list(GET status 1 why)
        message(FATAL_ERROR "Could not download ${url}: ${why}. ${hint}")
    endif()
    file(SHA256 "${file}.part" have)
    if(NOT have STREQUAL sha256)
        file(REMOVE "${file}.part")
        message(FATAL_ERROR "${url} does not match its pin:\n  expected ${sha256}\n  got      ${have}")
    endif()
    file(RENAME "${file}.part" "${file}")
endfunction()

# ─── Script mode: download every archive ─────────────────────────────────────
if(CMAKE_SCRIPT_MODE_FILE)
    if(NOT PHOSPHOR_DEPS_FETCH)
        message(FATAL_ERROR "usage: cmake -DPHOSPHOR_DEPS_FETCH=<dir> -P ${CMAKE_CURRENT_LIST_FILE}")
    endif()
    get_filename_component(_dir "${PHOSPHOR_DEPS_FETCH}" ABSOLUTE)
    file(MAKE_DIRECTORY "${_dir}")
    foreach(_name IN LISTS LANTHORN_DEPS)
        set(_file "${_dir}/${LANTHORN_DEP_${_name}_FILE}")
        set(_have "")
        if(EXISTS "${_file}")
            file(SHA256 "${_file}" _have)
        endif()
        if(NOT _have STREQUAL LANTHORN_DEP_${_name}_SHA256)
            message(STATUS "Downloading ${LANTHORN_DEP_${_name}_URL}")
            _lanthorn_download_file("${LANTHORN_DEP_${_name}_URL}" "${_file}"
                "${LANTHORN_DEP_${_name}_SHA256}"
                "Run the script again: it keeps the archives that it has." INACTIVITY_TIMEOUT 60)
        endif()
        message(STATUS "${LANTHORN_DEP_${_name}_FILE}: ok")
    endforeach()
    # The library tree's own pins, read from the pinned tree itself.
    set(_libs_tmp "${_dir}/.phosphor-libs-${LANTHORN_DEP_phosphor-libs_VERSION}")
    _lanthorn_extract("${_dir}/${LANTHORN_DEP_phosphor-libs_FILE}" "${_libs_tmp}" "${_libs_tmp}.stamp")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DPHOSPHOR_DEPS_FETCH=${_dir}"
                "-DPHOSPHOR_FORGE=${PHOSPHOR_FORGE}"
                "-DPHOSPHOR_DEPS_FETCH_TESTS=${PHOSPHOR_DEPS_FETCH_TESTS}"
                -P "${_libs_tmp}/cmake/PhosphorDependencies.cmake"
        RESULT_VARIABLE _rc)
    file(REMOVE_RECURSE "${_libs_tmp}" "${_libs_tmp}.stamp")
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "Fetching the archives phosphor-libs ${LANTHORN_DEP_phosphor-libs_VERSION} pins failed")
    endif()
    return()
endif()

# ─── Configure mode ──────────────────────────────────────────────────────────
set(PHOSPHOR_DEPS_ARCHIVES "" CACHE PATH
    "Directory holding the pinned dependency archives (cmake/LanthornDependencies.cmake), for an offline build. Empty: download them with CPM")
set(PHOSPHOR_LIBS_GIT_REF "" CACHE STRING
    "Build phosphor-libs from this git branch, tag or commit instead of the pinned archive. Empty: the pin")
set(PHOSPHOR_COMPONENTS_GIT_REF "" CACHE STRING
    "Build phosphor-components from this git branch, tag or commit instead of the pinned archive. Empty: the pin")
set(PHOSPHOR_SHELL_LIBS_GIT_REF "" CACHE STRING
    "Build phosphor-shell-libs from this git branch, tag or commit instead of the pinned archive. Empty: the pin")

if(NOT PHOSPHOR_DEPS_ARCHIVES AND NOT COMMAND CPMAddPackage)
    if(NOT DEFINED CPM_SOURCE_CACHE AND NOT DEFINED ENV{CPM_SOURCE_CACHE})
        set(CPM_SOURCE_CACHE "${_LANTHORN_DEPS_ROOT}/.cache/cpm" CACHE PATH
            "Where CPM.cmake keeps downloaded packages, shared by every build directory")
    endif()
    if(DEFINED CPM_SOURCE_CACHE)
        set(_l_cpm "${CPM_SOURCE_CACHE}/cpm/CPM_${PHOSPHOR_CPM_VERSION}.cmake")
    else()
        set(_l_cpm "$ENV{CPM_SOURCE_CACHE}/cpm/CPM_${PHOSPHOR_CPM_VERSION}.cmake")
    endif()
    set(_l_cpm_have "")
    if(EXISTS "${_l_cpm}")
        file(SHA256 "${_l_cpm}" _l_cpm_have)
    endif()
    if(NOT _l_cpm_have STREQUAL PHOSPHOR_CPM_SHA256)
        _lanthorn_download_file(
            "https://github.com/cpm-cmake/CPM.cmake/releases/download/v${PHOSPHOR_CPM_VERSION}/CPM.cmake"
            "${_l_cpm}" "${PHOSPHOR_CPM_SHA256}"
            "Configure with network access once, or pass -DPHOSPHOR_DEPS_ARCHIVES=<dir>."
            TIMEOUT 60)
    endif()
    include("${_l_cpm}")
endif()

# lanthorn_fetch_dependency(<name>)
#
# Makes the pinned archive <name> (one of LANTHORN_DEPS) available and sets
# <name>_SOURCE_DIR in the caller's scope to its unpacked tree.
function(lanthorn_fetch_dependency name)
    if(NOT name IN_LIST LANTHORN_DEPS)
        message(FATAL_ERROR "lanthorn_fetch_dependency: '${name}' is not pinned in ${CMAKE_CURRENT_FUNCTION_LIST_FILE}")
    endif()
    set(_version "${LANTHORN_DEP_${name}_VERSION}")
    set(_sha "${LANTHORN_DEP_${name}_SHA256}")
    if(PHOSPHOR_DEPS_ARCHIVES)
        set(_archive "${PHOSPHOR_DEPS_ARCHIVES}/${LANTHORN_DEP_${name}_FILE}")
        if(NOT EXISTS "${_archive}")
            message(FATAL_ERROR
                "PHOSPHOR_DEPS_ARCHIVES is ${PHOSPHOR_DEPS_ARCHIVES}, which has no ${LANTHORN_DEP_${name}_FILE}. "
                "Fill it with cmake -DPHOSPHOR_DEPS_FETCH=<dir> -P cmake/LanthornDependencies.cmake")
        endif()
        file(SHA256 "${_archive}" _have)
        if(NOT _have STREQUAL _sha)
            message(FATAL_ERROR "${_archive} does not match its pin:\n  expected ${_sha}\n  got      ${_have}")
        endif()
        set(_root "${CMAKE_BINARY_DIR}/_phosphor_deps")
        set(_dest "${_root}/${name}-${_version}")
        _lanthorn_extract("${_archive}" "${_dest}" "${_root}/.${name}-${_version}-${_sha}")
        set(${name}_SOURCE_DIR "${_dest}" PARENT_SCOPE)
        return()
    endif()
    CPMAddPackage(NAME ${name}
                  URL "${LANTHORN_DEP_${name}_URL}"
                  URL_HASH SHA256=${_sha}
                  DOWNLOAD_ONLY YES)
    set(${name}_SOURCE_DIR "${${name}_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

option(PHOSPHOR_LIBS_INSTALLED
    "Link an installed phosphor-libs, built from the pinned commit, instead of building the pinned tree" OFF)

# The CMake packages of the installed phosphor-libs that Lanthorn,
# LanthornCore, phosphor-design, and the selected phosphor-shell-libs
# sub-libraries link.
set(LANTHORN_PHOSPHOR_PACKAGES
    PhosphorDBus
    PhosphorFsLoader
    PhosphorIpc
    PhosphorLayer
    PhosphorLayoutApi
    PhosphorPackages
    PhosphorPaths
    PhosphorProtocol
    PhosphorRegistry
    PhosphorRendering
    PhosphorShaders
    PhosphorSurface
    PhosphorSurfaceQuick
    PhosphorWayland
)

# lanthorn_add_phosphor_libraries()
#
# Adds phosphor-libs, phosphor-components (libs/phosphor-design), and only the
# phosphor-shell-libs sub-libraries Lanthorn links. Leaves
# PHOSPHOR_LIBS_SOURCE_DIR and PHOSPHOR_LIBS_CMAKE_DIR set in the caller's
# scope, and adds PHOSPHOR_LIBS_CMAKE_DIR to CMAKE_MODULE_PATH.
#
# With PHOSPHOR_LIBS_INSTALLED, it finds the installed packages of
# phosphor-libs (LANTHORN_PHOSPHOR_PACKAGES) instead of building the tree. It
# unpacks the pinned archive only for its CMake modules (install and test
# helpers).
macro(lanthorn_add_phosphor_libraries)
    # phosphor-packages is built only when an app opts in before adding phosphor-libs.
    set(PHOSPHOR_LIBS_PACKAGES ON)
    if(TARGET PhosphorIpc::PhosphorIpc AND TARGET PhosphorPackages::PhosphorPackages)
        # A superbuild added phosphor-libs already.
    elseif(TARGET PhosphorIpc)
        message(FATAL_ERROR "phosphor-libs is in this build without phosphor-packages. Set "
                            "PHOSPHOR_LIBS_PACKAGES to ON before the first app adds the tree.")
    elseif(PHOSPHOR_LIBS_INSTALLED)
        foreach(_l_package IN LISTS LANTHORN_PHOSPHOR_PACKAGES)
            find_package(${_l_package} CONFIG REQUIRED)
        endforeach()
        message(STATUS "Lanthorn: links installed phosphor-libs in ${PhosphorPaths_DIR}")
        lanthorn_fetch_dependency(phosphor-libs)
        set(PHOSPHOR_LIBS_CMAKE_DIR "${phosphor-libs_SOURCE_DIR}/cmake")
    elseif(PHOSPHOR_DEPS_ARCHIVES)
        lanthorn_fetch_dependency(phosphor-libs)
        add_subdirectory("${phosphor-libs_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/_deps/phosphor-libs-build")
    elseif(PHOSPHOR_LIBS_GIT_REF)
        CPMAddPackage(NAME phosphor-libs
                      GIT_REPOSITORY "${PHOSPHOR_FORGE}/phosphor-libs.git"
                      GIT_TAG "${PHOSPHOR_LIBS_GIT_REF}"
                      GIT_SHALLOW NO)
    else()
        CPMAddPackage(NAME phosphor-libs
                      URL "${LANTHORN_DEP_phosphor-libs_URL}"
                      URL_HASH SHA256=${LANTHORN_DEP_phosphor-libs_SHA256})
    endif()
    if(NOT PHOSPHOR_LIBS_CMAKE_DIR)
        message(FATAL_ERROR "The phosphor-libs tree did not set PHOSPHOR_LIBS_CMAKE_DIR. It is older than the "
                            "commit cmake/LanthornDependencies.cmake pins.")
    endif()
    get_filename_component(PHOSPHOR_LIBS_SOURCE_DIR "${PHOSPHOR_LIBS_CMAKE_DIR}/.." ABSOLUTE)
    list(APPEND CMAKE_MODULE_PATH "${PHOSPHOR_LIBS_CMAKE_DIR}")

    if(NOT TARGET PhosphorDesign::PhosphorDesignQml)
        if(PHOSPHOR_DEPS_ARCHIVES)
            lanthorn_fetch_dependency(phosphor-components)
        elseif(PHOSPHOR_COMPONENTS_GIT_REF)
            CPMAddPackage(NAME phosphor-components
                          GIT_REPOSITORY "${PHOSPHOR_FORGE}/phosphor-components.git"
                          GIT_TAG "${PHOSPHOR_COMPONENTS_GIT_REF}"
                          GIT_SHALLOW NO
                          DOWNLOAD_ONLY YES)
        else()
            CPMAddPackage(NAME phosphor-components
                          URL "${LANTHORN_DEP_phosphor-components_URL}"
                          URL_HASH SHA256=${LANTHORN_DEP_phosphor-components_SHA256}
                          DOWNLOAD_ONLY YES)
        endif()
        set(PHOSPHOR_COMPONENTS_QML_INSTALL OFF)
        add_subdirectory("${phosphor-components_SOURCE_DIR}/libs/phosphor-design"
                         "${CMAKE_BINARY_DIR}/_deps/phosphor-design-build")
        if(NOT TARGET PhosphorDesign::PhosphorDesignQml)
            message(FATAL_ERROR
                "phosphor-components at ${phosphor-components_SOURCE_DIR} declared no PhosphorDesign::PhosphorDesignQml target")
        endif()
    endif()

    if(NOT TARGET PhosphorTheme::PhosphorTheme
       OR NOT TARGET PhosphorShell::PhosphorShell
       OR NOT TARGET PhosphorShellPower::PhosphorShellPowerQml
       OR NOT TARGET PhosphorServiceSession::PhosphorServiceSession
       OR NOT TARGET PhosphorServiceUPower::PhosphorServiceUPower
       OR NOT TARGET PhosphorServiceNetwork::PhosphorServiceNetwork)
        if(PHOSPHOR_DEPS_ARCHIVES)
            lanthorn_fetch_dependency(phosphor-shell-libs)
        elseif(PHOSPHOR_SHELL_LIBS_GIT_REF)
            CPMAddPackage(NAME phosphor-shell-libs
                          GIT_REPOSITORY "${PHOSPHOR_FORGE}/phosphor-shell-libs.git"
                          GIT_TAG "${PHOSPHOR_SHELL_LIBS_GIT_REF}"
                          GIT_SHALLOW NO
                          DOWNLOAD_ONLY YES)
        else()
            CPMAddPackage(NAME phosphor-shell-libs
                          URL "${LANTHORN_DEP_phosphor-shell-libs_URL}"
                          URL_HASH SHA256=${LANTHORN_DEP_phosphor-shell-libs_SHA256}
                          DOWNLOAD_ONLY YES)
        endif()
        set(PHOSPHOR_SHELL_LIBS_TESTS OFF)
        set(PHOSPHOR_THEME_QML_INSTALL OFF)
        include("${phosphor-shell-libs_SOURCE_DIR}/cmake/PhosphorShellLibsQml.cmake")
        if(NOT TARGET PhosphorTheme::PhosphorTheme)
            add_subdirectory("${phosphor-shell-libs_SOURCE_DIR}/libs/phosphor-theme"
                             "${CMAKE_BINARY_DIR}/_deps/phosphor-theme-build")
        endif()
        if(NOT TARGET PhosphorShell::PhosphorShell)
            add_subdirectory("${phosphor-shell-libs_SOURCE_DIR}/libs/phosphor-shell"
                             "${CMAKE_BINARY_DIR}/_deps/phosphor-shell-build")
        endif()
        if(NOT TARGET PhosphorShellPower::PhosphorShellPowerQml)
            add_subdirectory("${phosphor-shell-libs_SOURCE_DIR}/libs/phosphor-shell-power"
                             "${CMAKE_BINARY_DIR}/_deps/phosphor-shell-power-build")
        endif()
        if(NOT TARGET PhosphorServiceSession::PhosphorServiceSession)
            add_subdirectory("${phosphor-shell-libs_SOURCE_DIR}/libs/phosphor-service-session"
                             "${CMAKE_BINARY_DIR}/_deps/phosphor-service-session-build")
        endif()
        if(NOT TARGET PhosphorServiceUPower::PhosphorServiceUPower)
            add_subdirectory("${phosphor-shell-libs_SOURCE_DIR}/libs/phosphor-service-upower"
                             "${CMAKE_BINARY_DIR}/_deps/phosphor-service-upower-build")
        endif()
        if(NOT TARGET PhosphorServiceNetwork::PhosphorServiceNetwork)
            add_subdirectory("${phosphor-shell-libs_SOURCE_DIR}/libs/phosphor-service-network"
                             "${CMAKE_BINARY_DIR}/_deps/phosphor-service-network-build")
        endif()
    endif()
endmacro()
