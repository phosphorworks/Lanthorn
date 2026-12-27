<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# lanthorn-core

`lanthorn-core` is the non-UI backend library for Lanthorn. It provides greetd IPC, PAM session orchestration, account and desktop-session discovery, vetted system configuration, and the layout and widget registry.

## Responsibility

`lanthorn-core` owns all non-UI greeter logic and security checks. It leaves the Qt Quick UI, compositor integration, and desktop packaging to `lanthorn/`.

## Key types

| Type | What it does |
| --- | --- |
| `LanthornCore::PathSecurityPolicy` (`PathSafety.h`) | Vets root-owned, non-symlink, non-writable system paths and wipes secret buffers. |
| `LanthornCore::GreetdClient` | Speaks the `greetd-ipc(7)` length-prefixed JSON protocol over a Unix domain socket. |
| `LanthornCore::SessionCatalog` | Discovers Wayland and X11 `.desktop` sessions and stores per-user last selections. |
| `LanthornCore::UserCatalog` | Lists loginable accounts, active `logind` sessions, and vetted per-user looks. |
| `LanthornCore::GreeterConfig` | Reads vetted system configuration and persists accessibility toggles atomically. |
| `LanthornCore::GreeterRegistry` | Registers built-in and system-mod layouts and widgets with `PhosphorPackages` vetting and fallback. |
| `LanthornCore::ShaderPackCatalog` | Discovers vetted system surface shader packs and composes `PhosphorSurface` stage maps. |
| `LanthornCore::LookExporter` (`exportLookFromPreset`) | Exports a Lambent appearance preset and local wallpaper atomically into a greeter-readable look directory. |
| `LanthornCore::GreeterModel` | Exposes greeter state, PAM prompts, and actions to QML layouts and widgets. |
| `LanthornCore::version()` | Returns the version of the library. |

## Use

```cmake
find_package(LanthornCore REQUIRED)
target_link_libraries(myapp PRIVATE LanthornCore::LanthornCore)
```

```cpp
#include <LanthornCore/GreeterModel.h>

LanthornCore::GreeterModel model;
model.initialize();
```

## Dependencies

- Qt 6 Core
- Qt 6 Gui
- Qt 6 Network
- Qt 6 DBus
- `PhosphorPackages` from `phosphor-libs`
- `PhosphorRegistry` from `phosphor-libs`
- `PhosphorSurface` from `phosphor-libs`
