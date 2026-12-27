// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "lanthorncore_export.h"

#include <LanthornCore/PathSafety.h>
#include <PhosphorPackages/AppProfile.h>

#include <QList>
#include <QSize>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

namespace LanthornCore {

/// Descriptor for a built-in or system-mod greeter widget.
struct GreeterWidgetEntry
{
    QString id = {};
    QString name = {};
    QStringList places = {};
    bool hasPanel = false;
    QString qmlSource = {};
    bool builtin = false;
    QString packageId = {};
};

/// Descriptor for a built-in or system-mod greeter layout.
struct GreeterLayoutEntry
{
    QString id = {};
    QString name = {};
    QSize minimumSize = {};
    bool bare = false;
    QString qmlSource = {};
    bool builtin = false;
    QString packageId = {};
};

/// Structured diagnostic recorded when a system package or entry is rejected.
struct PackageLoadError
{
    QString packageId = {};
    QString path = {};
    QString reason = {};
};

/// Returns Lanthorn's strict pre-login PhosphorPackages profile.
/// Restricts code extensions to QML, JS, and GLSL shaders and allows only
/// pre-login greeter permissions (`greeter.layout`, `greeter.widget`, `greeter.shader`).
[[nodiscard]] LANTHORNCORE_EXPORT PhosphorPackages::AppProfile lanthornPackageProfile();

/// Registry of greeter layouts and widgets backed by PhosphorRegistry.
class LANTHORNCORE_EXPORT GreeterRegistry
{
public:
    GreeterRegistry();
    ~GreeterRegistry();

    GreeterRegistry(const GreeterRegistry&) = delete;
    GreeterRegistry& operator=(const GreeterRegistry&) = delete;
    GreeterRegistry(GreeterRegistry&&) noexcept;
    GreeterRegistry& operator=(GreeterRegistry&&) noexcept;

    /// Registers the 4 built-in layouts and 8 built-in widgets.
    void registerBuiltins();

    bool registerWidget(const GreeterWidgetEntry& entry, bool replace = true);
    bool registerLayout(const GreeterLayoutEntry& entry, bool replace = true);

    [[nodiscard]] std::optional<GreeterWidgetEntry> widget(const QString& id) const;
    [[nodiscard]] std::optional<GreeterLayoutEntry> layout(const QString& id) const;

    [[nodiscard]] QList<GreeterWidgetEntry> widgets() const;
    [[nodiscard]] QList<GreeterLayoutEntry> layouts() const;
    [[nodiscard]] QStringList widgetIds() const;
    [[nodiscard]] QStringList layoutIds() const;

    void markLayoutFailed(const QString& id, const QString& reason);
    [[nodiscard]] bool isLayoutFailed(const QString& id) const;
    [[nodiscard]] QString layoutFailureReason(const QString& id) const;

    /// Selects the active layout for @p outputSize:
    /// - unknown or failed @p requestedId -> "fallback"
    /// - @p outputSize smaller than layout minimumSize -> "centered"
    /// - otherwise @p requestedId
    [[nodiscard]] QString resolveLayoutForSize(const QString& requestedId, const QSize& outputSize) const;

    /// Scans vetted system package directories for `package.json` manifests.
    /// Rejects unvetted directories, symlinks, writable paths, and path escapes.
    QList<PackageLoadError> loadSystemPackages(const QStringList& searchPaths, const PathSecurityPolicy& policy = {});

    [[nodiscard]] const QList<PackageLoadError>& packageLoadErrors() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace LanthornCore
