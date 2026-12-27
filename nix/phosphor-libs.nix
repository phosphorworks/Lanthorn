# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Build the Phosphor libraries that Lanthorn links from the phosphor-libs
# commit pinned in cmake/LanthornDependencies.cmake. This derivation installs
# the libraries, headers, CMake packages, Qt plugins, and QML modules into Qt's
# directories. package.nix passes the commit archive as src and its pinned
# archives (Luau, jsoncons) as archives.
#
# Built as a separate derivation so changes to Lanthorn do not rebuild
# phosphor-libs, and the Nix job of the shared CI caches it via
# passthru.dependencies. Lanthorn links it with -DPHOSPHOR_LIBS_INSTALLED=ON.
{
  stdenv,
  cmake,
  ninja,
  pkg-config,
  kdePackages,
  wayland-scanner,
  qt6,
  wayland,
  vulkan-headers,
  libarchive,
  pipewire,
  src,
  version,
  archives,
}:

stdenv.mkDerivation {
  pname = "phosphor-libs";
  inherit src version;

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
    kdePackages.extra-cmake-modules
    wayland-scanner
  ];

  buildInputs = [
    qt6.qtbase
    qt6.qtdeclarative
    qt6.qtshadertools
    qt6.qtsvg
    qt6.qtwayland
    wayland
    vulkan-headers
    # phosphor-packages unpacks package archives with libarchive.
    libarchive
    # phosphor-audio captures desktop audio through PipeWire.
    pipewire
  ];

  dontWrapQtApps = true;

  cmakeFlags = [
    "-DCMAKE_BUILD_TYPE=Release"
    "-DBUILD_TESTING=OFF"
    "-DPHOSPHOR_LIBS_PACKAGES=ON"
    "-DPHOSPHORSHORTCUTS_USE_KGLOBALACCEL=OFF"
    "-DPHOSPHOR_DEPS_ARCHIVES=${archives}"
    "-DKDE_INSTALL_QTPLUGINDIR=${placeholder "out"}/${qt6.qtbase.qtPluginPrefix}"
    "-DKDE_INSTALL_QMLDIR=${placeholder "out"}/${qt6.qtbase.qtQmlPrefix}"
  ];
}
