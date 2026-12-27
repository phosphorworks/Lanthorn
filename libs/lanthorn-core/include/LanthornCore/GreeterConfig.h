// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "lanthorncore_export.h"

#include <LanthornCore/PathSafety.h>

#include <QString>
#include <QStringList>

#include <expected>

namespace LanthornCore {

/// System-wide greeter configuration loaded exclusively from vetted system files.
struct LANTHORNCORE_EXPORT GreeterConfig
{
    QString layout = QStringLiteral("centered");
    QString lookPath;
    QString shaderPack;
    bool hideUsers = false;
    bool accountLooks = true;
    QStringList modSearchPaths = defaultModSearchPaths();
    QStringList shaderPackPaths = defaultShaderPackPaths();
    QString looksDir = QStringLiteral("/var/lib/lanthorn/looks");
    QString stateDir = QStringLiteral("/var/lib/lanthorn");
    QStringList warnings;

    [[nodiscard]] static QString defaultConfigPath();
    [[nodiscard]] static QStringList defaultModSearchPaths();
    [[nodiscard]] static QStringList defaultShaderPackPaths();

    /// Loads configuration from @p configPath after vetting with @p policy.
    /// Returns defaults when @p configPath does not exist.
    /// Rejects unvetted files, symlinks, or malformed JSON.
    [[nodiscard]] static std::expected<GreeterConfig, QString> load(const QString& configPath = defaultConfigPath(),
                                                                    const PathSecurityPolicy& policy = {});
};

/// Accessibility toggle state shared between greeter runs.
struct AccessibilityPrefs
{
    bool largeText = false;
    bool highContrast = false;
    bool screenReader = false;
    bool screenKeyboard = false;
    bool reducedMotion = false;

    bool operator==(const AccessibilityPrefs&) const = default;
};

/// Atomically persists AccessibilityPrefs to `<stateDir>/accessibility.json`.
class LANTHORNCORE_EXPORT AccessibilityPrefsStore
{
public:
    explicit AccessibilityPrefsStore(QString stateDir);

    [[nodiscard]] QString filePath() const;
    [[nodiscard]] AccessibilityPrefs load() const;
    [[nodiscard]] std::expected<void, QString> save(const AccessibilityPrefs& prefs) const;

private:
    QString m_stateDir;
};

} // namespace LanthornCore
