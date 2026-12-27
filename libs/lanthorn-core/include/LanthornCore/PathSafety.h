// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "lanthorncore_export.h"

#include <QByteArray>
#include <QString>

#include <expected>
#include <optional>
#include <sys/types.h>

namespace LanthornCore {

/// Security rules for vetting system directories, files, and package paths.
struct PathSecurityPolicy
{
    bool requireOwner = true;
    uid_t expectedOwnerUid = 0;
    bool rejectGroupOrWorldWritable = true;
    bool rejectSymlinks = true;
};

/// Verifies that @p path is an absolute directory that satisfies @p policy.
/// Returns the canonical path on success, or a human-readable rejection reason.
[[nodiscard]] LANTHORNCORE_EXPORT std::expected<QString, QString>
vetSystemDirectory(const QString& path, const PathSecurityPolicy& policy = {});

/// Verifies that @p path is an absolute regular file that satisfies @p policy.
/// Returns the canonical path on success, or a human-readable rejection reason.
[[nodiscard]] LANTHORNCORE_EXPORT std::expected<QString, QString> vetSystemFile(const QString& path,
                                                                                const PathSecurityPolicy& policy = {});

/// Like vetSystemDirectory(), but returns std::nullopt when @p path has valid syntax,
/// every existing ancestor satisfies @p policy, and the missing component does not exist
/// (and is not a symlink).
[[nodiscard]] LANTHORNCORE_EXPORT std::expected<std::optional<QString>, QString>
vetOptionalSystemDirectory(const QString& path, const PathSecurityPolicy& policy = {});

/// Like vetSystemFile(), but returns std::nullopt when @p path has valid syntax,
/// every existing ancestor satisfies @p policy, and the missing component does not exist
/// (and is not a symlink).
[[nodiscard]] LANTHORNCORE_EXPORT std::expected<std::optional<QString>, QString>
vetOptionalSystemFile(const QString& path, const PathSecurityPolicy& policy = {});

/// Resolves @p relativePath strictly inside vetted @p rootDir under @p policy.
/// Rejects path traversal, absolute relative paths, and symlink escapes.
[[nodiscard]] LANTHORNCORE_EXPORT std::expected<QString, QString>
resolveContainmentPath(const QString& rootDir, const QString& relativePath, const PathSecurityPolicy& policy = {});

/// Overwrites @p buffer bytes in memory using explicit_bzero and clears it.
/// Callers must hold the sole reference (buffer.isDetached() == true) for in-place
/// wiping; shared buffers are cleared without allocating a detached copy.
LANTHORNCORE_EXPORT void wipeByteArray(QByteArray& buffer);

/// Overwrites @p text characters in memory using explicit_bzero and clears it.
/// Callers must hold the sole reference (text.isDetached() == true) for in-place
/// wiping; shared strings are cleared without allocating a detached copy.
LANTHORNCORE_EXPORT void wipeString(QString& text);

} // namespace LanthornCore
