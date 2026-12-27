// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "GreeterAppController.h"

#include <QSize>
#include <QString>
#include <QStringList>

#include <expected>

namespace LanthornApp {

/// Parameters for a deterministic `--shot` visual verification render.
struct ShotOptions
{
    QString preset;
    QString outputPath;
    QSize size = QSize(1280, 800);
    QString scheme = QStringLiteral("dark");
    QString layoutOverride;
};

/// Deterministic offscreen PNG capture controller for visual verification
/// against `design-language`'s `13-Lanthorn` storybook.
class ShotController final
{
public:
    /// Returns the list of supported `--shot` preset names.
    [[nodiscard]] static QStringList supportedPresets();

    /// Parses a `WxH` size specification such as `"1280x800"`.
    [[nodiscard]] static std::expected<QSize, QString> parseSize(const QString& text);

    /// Builds the deterministic `ShotState` for @p preset (with optional layout override).
    [[nodiscard]] static std::expected<ShotState, QString> buildPresetState(const QString& preset,
                                                                            const QString& layoutOverride = {});

    /// Renders @p options to a PNG file at `options.outputPath`.
    [[nodiscard]] static std::expected<void, QString> renderShot(const ShotOptions& options);
};

} // namespace LanthornApp
