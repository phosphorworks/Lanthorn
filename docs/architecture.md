<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Lanthorn architecture

This page explains how Lanthorn authenticates users, loads system mods, and coordinates session handoff. Developers and packagers read it to understand the security boundary and backend structure.

## Runtime topology

Lanthorn runs as a Wayland greeter inside a `phosphor --kiosk` compositor session that `greetd` starts. The `greetd` daemon owns PAM authentication, seat setup, and user session startup. Lanthorn never runs with root privileges and never calls PAM directly.

The repository splits into two layers:

| Layer | Location | Responsibility |
| --- | --- | --- |
| `LanthornCore` | `libs/lanthorn-core/` | Pure C++23 and Qt non-UI backend licensed under `LGPL-2.1-or-later`. |
| `lanthorn` | `lanthorn/` | Qt Quick application, QML layouts, built-in widgets, and desktop metadata licensed under `GPL-3.0-or-later`. |

## Backend components

`LanthornCore` isolates each external boundary behind a testable type:

| Component | Role |
| --- | --- |
| `PathSafety.h` (`PathSecurityPolicy`) | Verifies path ownership, permissions, symlink absence, and root containment with `openat` and `O_NOFOLLOW`. Wipes detached secret buffers with `explicit_bzero`. |
| `GreetdClient` | Connects to `GREETD_SOCK` over a Unix domain socket. Speaks `greetd-ipc(7)` with a 4-byte native-endian length prefix and UTF-8 JSON payloads. |
| `SessionCatalog` | Scans Wayland and X11 `.desktop` directories, parses `Exec`, qualifies IDs by kind, and sorts Phosphor Wayland sessions first. `LastSessionStore` saves per-user choices atomically. |
| `UserCatalog` | Queries `org.freedesktop.Accounts` on the system bus with a `/etc/passwd` fallback. Queries `org.freedesktop.login1` for active graphical sessions and resolves vetted per-user looks. |
| `GreeterConfig` | Reads `/etc/lanthorn/config.json` after path vetting, including optional `shaderPack`. `AccessibilityPrefsStore` saves accessibility toggles atomically to `<stateDir>/accessibility.json`. |
| `GreeterRegistry` | Stores layouts and widgets in `PhosphorRegistry::Registry`. Vets system packages with `PathSafety` and `PhosphorPackages` before registration. |
| `ShaderPackCatalog` | Discovers surface shader packs from vetted `shaderPackPaths`, validates all pack files, and composes `PhosphorSurface` stage maps. |
| `LookExporter` | Exports a Lambent `AppearanceStore` JSON preset and local wallpaper atomically into a greeter-readable look directory. |
| `GreeterModel` | Exposes greeter state and shader diagnostics to QML widgets and drives multi-step PAM flows through `GreetdClient`. |

## PAM conversation and secret handling

`GreeterModel` drives arbitrary multi-step PAM flows without assuming a fixed prompt count. When `greetd` sends a `secret` or `visible` `auth_message`, `GreeterModel` exposes `promptText` and `promptSecret` and waits for `submitResponse()`. When `greetd` sends an `info` or `error` `auth_message`, `GreeterModel` displays the text verbatim and sends a null `post_auth_message_response` acknowledgment.

Each answered prompt appends its prompt text to `completedPrompts`. On `auth_error`, `GreeterModel` clears `completedPrompts`, resets the prompt, sets `phase` to `error`, and emits `refused()` so the user can retry immediately.

Secret handling follows two rules:

- Lanthorn never logs passwords, PAM responses, or raw authentication frames at any log level.
- `GreetdClient` serializes secret responses directly into a UTF-8 `QByteArray` without `QJsonObject`. It wipes response strings, JSON bytes, and queued frames with `explicit_bzero` after socket write, cancel, error, or destruction.

## Security model and system-only mods

The greeter runs before user login on a shared machine. It never reads `$HOME` or `$XDG_CONFIG_HOME` for configuration, themes, layouts, widgets, or shader packs.

All system configuration, mod packages, and exported user looks pass through `PathSafety.h` using `PathSecurityPolicy`:

- Root (`uid == 0`) owns each directory and file.
- No path component is a symlink.
- No directory or file is group-writable or world-writable.
- Every package manifest (`package.json`) and QML entrypoint stays strictly inside its vetted package root directory.

`GreeterRegistry::loadSystemPackages()` validates every vetted system package directory through `PhosphorPackages::Manifest::parse()` and `lanthornPackageProfile()`:

- Allowed permissions are `greeter.layout`, `greeter.widget`, and `greeter.shader`.
- Allowed code suffixes are `.qml`, `.js`, `.glsl`, `.frag`, and `.vert`.
- Packages that declare layouts must declare `greeter.layout`. Packages that declare widgets must declare `greeter.widget`.
- Any disallowed permission, library package, executable file, native or WASM binary, `#!` script, symlink, or special file fails package loading and records a `PackageLoadError`.

## System shader packs

`ShaderPackCatalog` discovers surface shader packs only from vetted `shaderPackPaths` (`/usr/share/lanthorn/shaders` and `/usr/local/share/lanthorn/shaders`). It never reads `$HOME` or `$XDG_CONFIG_HOME`.

For each pack, `ShaderPackCatalog` vets `metadata.json` and every referenced shader, buffer pass, preview, and texture with `LanthornCore::resolveContainmentPath()`, `vetSystemFile()`, and `lanthornPackageProfile().checkFile()`. Built-in buffer tokens resolve only inside `<searchPath>/shared/`. `GreeterConfig::shaderPack` selects an active pack by ID.

Surface shaders stay disabled in `Fallback.qml`, whenever `failed` is true, and whenever `highContrast` is true. Shader load or compile errors record diagnostics without blocking login.

## Exporting a Lambent look

Users export a Lambent appearance preset for the greeter with `lanthorn --export-look <preset.json> --target <dir>`. `LanthornCore::exportLookFromPreset()` runs headless with no window:

1. Validate a regular JSON object preset up to `64 KiB` with `version` `1` and an object `settings`.
2. Create or open the target directory with mode `0755` via fd-pinned `openat`, `mkdirat`, and `fchmod`, rejecting any symlink component.
3. If `settings` names a local regular wallpaper between `1` byte and `64 MiB`, copy it atomically as `wallpaper.<ext>` with `fchmod(0644)`.
4. Rewrite matching wallpaper paths inside `settings` to the exported file and strip uncopied `$HOME` wallpaper paths.
5. Commit the updated `appearance.json` atomically with `fchmod(0644)` and remove stale `wallpaper.<ext>` files from the target directory.

## On-screen keyboard

`ScreenKeyboard.qml` renders an accessible on-screen keyboard at the bottom of the active output whenever `screenKeyboard` is true. Secondary outputs never show the keyboard.

The keyboard works in regular layouts and in `Fallback.qml`. Keys provide letter, shift, and number or symbol layers, plus Backspace, Clear, Space, Hide, and Submit. Keys never steal keyboard focus from the active input field. They call `GreeterAppController::appendKeyText()`, `backspaceInput()`, `clearInput()`, and `submit()` without logging typed characters. Every key exposes `Accessible.Button` and an accessible name, and respects `reducedMotion`.

## Fallback layout and screen sizing

`GreeterRegistry` registers four built-in layouts (`centered`, `side`, `minimal`, `fallback`) and eight built-in widgets (`clock`, `user`, `session`, `power`, `keyboard`, `access`, `host`, `status`). System packages may add new layouts or replace built-in widgets, but no package can override `fallback`.

`GreeterRegistry::resolveLayoutForSize()` selects the active layout by two rules:

1. If the requested layout is missing, unvetted, or marked failed, Lanthorn selects `fallback`.
2. If the output size is non-empty and smaller than the layout `minimumSize`, Lanthorn selects `centered`.

If a mod fails to load in QML at runtime, `GreeterModel::reportModLoadFailure()` switches `activeLayoutId` to `fallback` and populates `failedModName` and `failedModError`. The fallback layout uses built-in controls only so a broken mod never locks a user out.

## Session stage and handoff contract

`GreeterModel` exposes the greeter lifecycle in `stage` and marks Phosphor Wayland sessions with `supportsHandoff = true`:

- `boot`: Initial startup before configuration, sessions, and users load.
- `greeter`: Active login state after `GreeterModel::initialize()` completes.
- `session`: `start_session` succeeds and `GreeterModel` emits `handoffReady()`.

When `GreeterModel` starts a session, it sets `XDG_SESSION_TYPE` and `XDG_CURRENT_DESKTOP` from the selected `SessionEntry`. When the chosen session has `supportsHandoff = true`, the UI layer uses `stage` and `handoffReady()` to hand off cleanly to the Phosphor user session.

## SDDM evaluation

The team evaluates SDDM as a second greeter target and declines it. SDDM's theme API cannot support Lanthorn's core requirements:

| Requirement | greetd + Phosphor | SDDM theme API |
| --- | --- | --- |
| Multi-step PAM conversations | Supports arbitrary `auth_message` loops over `greetd-ipc(7)`. | Supports one username and password call only. |
| Extension registry and vetting | Uses `PhosphorRegistry` and Lanthorn's root-vetted C++ backend. | Restricts themes to SDDM's fixed `sddm-greeter` QML host. |
| Compositor blur and handoff | Runs on `phosphor --kiosk` with native blur and session handoff. | Provides no access to Phosphor compositor blur or session handoff. |

Because SDDM cannot provide multi-step PAM, a vetted C++ extension registry, or Phosphor handoff, Lanthorn targets `greetd` exclusively.

## Limits

| Item | Limit | Behavior at limit |
| --- | --- | --- |
| Incoming `greetd` frame | `1` byte to `1048576` bytes (`1 MiB`) | `GreetdClient` emits `protocolError()` and disconnects. |
| Outgoing `greetd` frame | `1048576` bytes (`1 MiB`) | `GreetdClient` wipes secret bytes, emits `protocolError()`, and disconnects. |
| Outgoing `greetd` queue | `32` pending requests | `GreetdClient` wipes secret bytes, emits `protocolError()`, and disconnects. |
| System `config.json` | `1048576` bytes (`1 MiB`) | `GreeterConfig` rejects the file with an error. |
| System `package.json` | `65536` bytes (`64 KiB`) | `GreeterRegistry` rejects the manifest via `PhosphorPackages::Manifest` and records a `PackageLoadError`. |
| System package contents | `8192` entries, `1024` files, `4 MiB` per file, `32 MiB` total, depth `16` | `GreeterRegistry` rejects the package and records a `PackageLoadError`. |
| Shader pack `metadata.json` | `1048576` bytes (`1 MiB`) | `ShaderPackCatalog` rejects the pack and records a `ShaderPackLoadError`. |
| Shader pack referenced file | `4194304` bytes (`4 MiB`) | `ShaderPackCatalog` rejects the pack and records a `ShaderPackLoadError`. |
| `--export-look` preset JSON | At most `65536` bytes (`64 KiB`) | `LookExporter` falls back to compact JSON or rejects the preset with status `1`. |
| `--export-look` wallpaper file | `1` byte to `67108864` bytes (`64 MiB`) | `LookExporter` rejects the wallpaper without writing target files. |
| `LastSessionStore` and `AccessibilityPrefsStore` reads | `1048576` bytes (`1 MiB`) | Stores ignore oversized files and return defaults or empty state. |
| `/etc/passwd` fallback UID range | `1000` through `65533` | `UserCatalog` skips accounts outside this range, empty usernames, and `nologin`, `false`, `sync`, `halt`, `shutdown`, or empty shells. |
