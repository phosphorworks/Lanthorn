# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The Lanthorn greeter package: the lanthorn binary, its private libraries,
# desktop entry, AppStream metadata, and brand icons. It links the
# phosphor-libs commit pinned in cmake/LanthornDependencies.cmake, built as
# its own derivation in nix/phosphor-libs.nix (passthru.phosphorLibs).
#
# passthru.dependencies holds every derivation built from pinned sources that
# is not Lanthorn itself (phosphor-libs and the pinned archives). The Nix job
# of the shared CI caches it so changes to Lanthorn alone do not rebuild
# phosphor-libs.
{
  lib,
  stdenv,
  callPackage,
  fetchurl,
  linkFarm,
  cmake,
  ninja,
  pkg-config,
  qt6,
  kdePackages,
  wayland,
  wayland-scanner,
  vulkan-headers,
  dbus,
  makeFontsConf,
  dejavu_fonts,
  src,
  version,
  withTests ? true,
}:

let
  # Archives pinned in cmake/LanthornDependencies.cmake. The Nix sandbox has no
  # network. Each fetchurl derivation supplies one archive to CMake via
  # PHOSPHOR_DEPS_ARCHIVES under its exact FILE name. fetchurl hashes the
  # archive file directly to match the CMake pin.
  phosphorLibsArchive = {
    name = "phosphor-libs-85bf7c428dbd424fa32dc7ab6123ae662d93b9ae.tar.gz";
    path = fetchurl {
      url = "https://github.com/phosphorworks/phosphor-libs/archive/85bf7c428dbd424fa32dc7ab6123ae662d93b9ae.tar.gz";
      # sha256 7594934f61f3f002ea8ee2f7402eee2cf1ae92fecbc95cc5db189463da43af32
      hash = "sha256-dZSTT2Hz8ALqjuL3QC7uLPGukv7LyVzF2xiUY9pDrzI=";
    };
  };
  depsArchives = linkFarm "lanthorn-deps-archives" [
    phosphorLibsArchive
    {
      name = "phosphor-components-58f134730328bf25e4308ace24780850c5114013.tar.gz";
      path = fetchurl {
        url = "https://github.com/phosphorworks/phosphor-components/archive/58f134730328bf25e4308ace24780850c5114013.tar.gz";
        # sha256 8f9187eaa29539601f68429ed2eca44c5d304516af959865cfcad5a50c8beb9b
        hash = "sha256-j5GH6qKVOWAfaEKe0uykTF0wRRavlZhlz8rVpQyL65s=";
      };
    }
    {
      name = "phosphor-shell-libs-f619871297f029a4386614b7555958c2fc418ffd.tar.gz";
      path = fetchurl {
        url = "https://github.com/phosphorworks/phosphor-shell-libs/archive/f619871297f029a4386614b7555958c2fc418ffd.tar.gz";
        # sha256 28fc1470c06cb5f5adef645400938cec1f60167485887954fc6e7449ed94b73f
        hash = "sha256-KPwUcMBstfWt72RUAJOM7B9gFnSFiHlU/G50Se2Utz8=";
      };
    }
    {
      name = "phosphor-branding-0.5.0.tar.gz";
      path = fetchurl {
        url = "https://github.com/phosphorworks/branding/releases/download/v0.5.0/phosphor-branding-0.5.0.tar.gz";
        # sha256 414151761e9d1f4ba3e0a822c4fce51c23686472ac4a7141fde835e1f600edf8
        hash = "sha256-QUFRdh6dH0uj4KgixPzlHCNoZHKsSnFB/eg14fYA7fg=";
      };
    }
  ];

  # Standalone phosphor-libs derivation built from the pinned commit with the
  # Luau and jsoncons archives pinned by that commit.
  phosphorLibs = callPackage ./phosphor-libs.nix {
    src = phosphorLibsArchive.path;
    version = lib.removeSuffix ".tar.gz" (lib.removePrefix "phosphor-libs-" phosphorLibsArchive.name);
    archives = linkFarm "phosphor-libs-deps-archives" [
      {
        name = "luau-0.745.tar.gz";
        path = fetchurl {
          url = "https://github.com/luau-lang/luau/archive/refs/tags/0.745.tar.gz";
          # sha256 53c22773bace6cabbabaead576fbc08d11a0317fce11a3dbf9d027dda6849248
          hash = "sha256-U8Inc7rObKu6uurVdvvAjRGgMX/OEaPb+dAn3aaEkkg=";
        };
      }
      {
        name = "jsoncons-1.10.0.tar.gz";
        path = fetchurl {
          url = "https://github.com/danielaparker/jsoncons/archive/refs/tags/v1.10.0.tar.gz";
          # sha256 c829350a2eece662beb378143e2ab1c1cbb07d703687bf168626665a8a7d8bc1
          hash = "sha256-yCk1Ci7s5mK+s3gUPiqxwcuwfXA2h78WhiZmWop9i8E=";
        };
      }
    ];
  };
in
stdenv.mkDerivation {
  pname = "lanthorn";
  inherit version src;

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
    kdePackages.extra-cmake-modules
    # phosphor-shell generates ext-workspace-v1 client bindings with it.
    wayland-scanner
    qt6.wrapQtAppsHook
  ];

  buildInputs = [
    phosphorLibs
    qt6.qtbase
    qt6.qtdeclarative
    qt6.qtshadertools
    qt6.qtsvg
    qt6.qtwayland
    wayland
    vulkan-headers
  ];

  # dbus-run-session gives each test a private session bus
  # (cmake/PhosphorTestIsolation.cmake).
  nativeCheckInputs = [ dbus ];

  cmakeFlags = [
    "-DCMAKE_BUILD_TYPE=Release"
    "-DBUILD_TESTING=${if withTests then "ON" else "OFF"}"
    "-DPHOSPHOR_DEPS_ARCHIVES=${depsArchives}"
    "-DPHOSPHOR_LIBS_INSTALLED=ON"
    "-DKDE_INSTALL_QTPLUGINDIR=${placeholder "out"}/${qt6.qtbase.qtPluginPrefix}"
    "-DKDE_INSTALL_QMLDIR=${placeholder "out"}/${qt6.qtbase.qtQmlPrefix}"
  ];

  doCheck = withTests;

  preCheck = ''
    for ((i = 0; i + 3 < ''${#qtWrapperArgs[@]}; i++)); do
      if [[ "''${qtWrapperArgs[i]}" == --prefix ]]; then
        case "''${qtWrapperArgs[i + 1]}" in
          NIXPKGS_QT6_QML_IMPORT_PATH | QT_PLUGIN_PATH)
            addToSearchPath "''${qtWrapperArgs[i + 1]}" "''${qtWrapperArgs[i + 3]}"
            ;;
        esac
      fi
    done
    export NIXPKGS_QT6_QML_IMPORT_PATH QT_PLUGIN_PATH
    export FONTCONFIG_FILE=${makeFontsConf { fontDirectories = [ dejavu_fonts ]; }}
    export QT_QPA_PLATFORM=offscreen
    export HOME="$(mktemp -d)"
    export XDG_RUNTIME_DIR="$(mktemp -d)"
    chmod 0700 "$XDG_RUNTIME_DIR"
    export CTEST_OUTPUT_ON_FAILURE=1
  '';

  checkPhase = ''
    runHook preCheck
    ctest --output-on-failure --no-tests=error -j 3
    runHook postCheck
  '';

  passthru = {
    inherit phosphorLibs;
    dependencies = linkFarm "lanthorn-dependencies" [
      {
        name = "phosphor-libs";
        path = phosphorLibs;
      }
      {
        name = "archives";
        path = depsArchives;
      }
    ];
  };

  meta = {
    description = "Moddable Wayland greeter for greetd and Phosphor";
    homepage = "https://github.com/phosphorworks/Lanthorn";
    mainProgram = "lanthorn";
    license = with lib.licenses; [
      gpl3Plus
      lgpl21Plus
      mit
      boost
      hpndSellVariant
      cc-by-sa-40
      cc0
      # The fonts in the resources of Phosphor.Design.
      ofl
    ];
    platforms = [
      "x86_64-linux"
      "aarch64-linux"
    ];
  };
}
