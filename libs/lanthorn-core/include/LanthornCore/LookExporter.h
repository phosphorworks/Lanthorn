// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "lanthorncore_export.h"

#include <QString>

#include <expected>

namespace LanthornCore {

/// Limits and options for exporting a Lambent appearance preset into a
/// greeter-readable look directory.
struct LookExportOptions
{
    qint64 maxPresetBytes = 65536; ///< 64 KiB cap matching PhosphorTheme::AppearanceStore.
    qint64 maxWallpaperBytes = 64 * 1024 * 1024; ///< 64 MiB cap on the copied wallpaper file.
};

/// Exports a Lambent `AppearanceStore` JSON preset (`{"version": 1, "settings": {...}}`)
/// at @p presetJsonPath into @p targetDir so the unprivileged greeter user can
/// read it without access to `$HOME`.
///
/// Validates @p presetJsonPath (regular file, <= `maxPresetBytes`, valid v1
/// envelope with object `settings`), creates or opens @p targetDir with mode
/// `0755` via fd-pinned `openat`/`mkdirat`/`fchmod` while rejecting symlinks on
/// target paths, copies any referenced regular local wallpaper file
/// (<= `maxWallpaperBytes`, rejecting symlinks and disallowed suffixes)
/// atomically as `wallpaper.<ext>` (`0644`), rewrites its path inside
/// `settings` while stripping any uncopied `$HOME` wallpaper paths, writes
/// `appearance.json` atomically (`QSaveFile` + `fchmod(0644)`), and removes any
/// stale regular `wallpaper.<otherExt>` files in @p targetDir.
///
/// Returns the canonical path of the written `appearance.json` on success.
[[nodiscard]] LANTHORNCORE_EXPORT std::expected<QString, QString>
exportLookFromPreset(const QString& presetJsonPath, const QString& targetDir, const LookExportOptions& options = {});

} // namespace LanthornCore
