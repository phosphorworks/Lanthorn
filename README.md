<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Lanthorn

Moddable Wayland greeter for greetd and Phosphor.

## Features

- Authenticate users through greetd and launch Wayland or X11 sessions on Phosphor.
- Customize the login screen with system-installed widgets, themes, layouts, and vetted shader packs.
- Export Lambent appearance presets into greeter-readable look directories with `lanthorn --export-look`.
- Type credentials with an accessible on-screen keyboard and fall back to a built-in layout if a mod fails.

## Install

Build and install Lanthorn from source:

```sh
cmake --workflow --preset release
cmake --install build-release
```

## Build

```sh
cmake --workflow --preset dev
```

This command configures into `build/`, builds, and runs the tests. It needs CMake 3.25, Ninja, Qt 6.11 with private headers, and the KDE Extra CMake Modules. It also needs Wayland client libraries, `wayland-scanner`, Vulkan headers, `libarchive` 3.6 or newer, and `libpipewire` 1.0 or newer. The first configure downloads the pinned `phosphor-libs`, `phosphor-components`, `phosphor-shell-libs`, and `branding` archives.

## Documentation

- [Architecture](docs/architecture.md) covers runtime topology, package vetting, shader packs, look export, and limits.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) tells how to propose a change, which licenses apply, and how to sign off your
commits.

## License

GPL-3.0-or-later. The license texts are in `LICENSES/`.
