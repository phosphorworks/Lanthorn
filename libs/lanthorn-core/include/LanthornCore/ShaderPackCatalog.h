// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "lanthorncore_export.h"

#include <LanthornCore/PathSafety.h>

#include <PhosphorSurface/SurfaceShaderEffect.h>
#include <PhosphorSurface/SurfaceThemeResolve.h>

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <memory>
#include <optional>

namespace LanthornCore {

/// Structured diagnostic recorded when a system shader pack is rejected.
struct ShaderPackLoadError
{
    QString packId = {};
    QString path = {};
    QString reason = {};
};

/// Catalog of PathSafety-vetted system surface shader packs.
/// Discovers packs only from vetted root-owned system directories and never
/// reads `$HOME` or `$XDG_CONFIG_HOME`.
class LANTHORNCORE_EXPORT ShaderPackCatalog
{
public:
    ShaderPackCatalog();
    ~ShaderPackCatalog();

    ShaderPackCatalog(const ShaderPackCatalog&) = delete;
    ShaderPackCatalog& operator=(const ShaderPackCatalog&) = delete;
    ShaderPackCatalog(ShaderPackCatalog&&) noexcept;
    ShaderPackCatalog& operator=(ShaderPackCatalog&&) noexcept;

    /// Scans vetted system shader pack directories for `metadata.json` packs.
    /// Rejects unvetted directories, symlinks, writable paths, path escapes,
    /// and disallowed executable or binary files.
    QList<ShaderPackLoadError> loadSystemPacks(const QStringList& searchPaths, const PathSecurityPolicy& policy = {});

    [[nodiscard]] bool hasPack(const QString& id) const;
    [[nodiscard]] std::optional<PhosphorSurfaceShaders::SurfaceShaderEffect> pack(const QString& id) const;
    [[nodiscard]] QList<PhosphorSurfaceShaders::SurfaceShaderEffect> packs() const;
    [[nodiscard]] QStringList packIds() const;
    [[nodiscard]] const QList<ShaderPackLoadError>& loadErrors() const;

    /// Composes a `SurfaceDecoration.qml` stage map for @p id using @p themeColors.
    /// Returns an empty map when @p id is not registered or invalid.
    [[nodiscard]] QVariantMap composeStageMap(const QString& id,
                                              const PhosphorSurfaceShaders::SurfaceThemeColors& themeColors) const;

    /// Returns the clamped outer padding in logical pixels requested by @p id.
    [[nodiscard]] double outerPadding(const QString& id) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace LanthornCore
