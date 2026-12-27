<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Lanthorn

Moddable Wayland greeter for greetd and Phosphor.

## Features

- Authenticate users through greetd and launch Wayland or X11 sessions on Phosphor.
- Customize the login screen with system-installed widgets, themes, layouts, and shader packs.
- Fall back to a built-in login layout if a mod fails to load.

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

This command configures into `build/`, builds and runs the tests. It needs CMake 3.25, Ninja, Qt 6.11 and the KDE
Extra CMake Modules. The first configure downloads the pinned phosphor-libs.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) tells how to propose a change, which licenses apply, and how to sign off your
commits.

## License

GPL-3.0-or-later. The license texts are in `LICENSES/`.
