// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ShotController.h"

#include "OutputWindowManager.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QImage>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QTime>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <utility>

namespace LanthornApp {

namespace {

ShotState baseShotState()
{
    ShotState state;
    state.now = QDateTime(QDate(2026, 9, 12), QTime(10, 24));
    state.host = QStringLiteral("studio");
    state.users = QVariantList{
        QVariantMap{
            {QStringLiteral("username"), QStringLiteral("maya")},
            {QStringLiteral("displayName"), QStringLiteral("Maya Okafor")},
            {QStringLiteral("uid"), static_cast<qulonglong>(1000)},
            {QStringLiteral("avatarPath"), QString()},
            {QStringLiteral("sessionOpen"), false},
            {QStringLiteral("lookPath"), QString()},
        },
        QVariantMap{
            {QStringLiteral("username"), QStringLiteral("tomas")},
            {QStringLiteral("displayName"), QStringLiteral("Tomas Lind")},
            {QStringLiteral("uid"), static_cast<qulonglong>(1001)},
            {QStringLiteral("avatarPath"), QString()},
            {QStringLiteral("sessionOpen"), true},
            {QStringLiteral("lookPath"), QString()},
        },
        QVariantMap{
            {QStringLiteral("username"), QStringLiteral("ines")},
            {QStringLiteral("displayName"), QStringLiteral("Ines Park")},
            {QStringLiteral("uid"), static_cast<qulonglong>(1002)},
            {QStringLiteral("avatarPath"), QString()},
            {QStringLiteral("sessionOpen"), false},
            {QStringLiteral("lookPath"), QString()},
        },
    };
    state.currentUserIndex = 0;
    state.entryMode = QStringLiteral("list");
    state.phase = QStringLiteral("idle");
    state.promptText = QStringLiteral("Password");
    state.promptSecret = true;
    state.sessions = QVariantList{
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("wayland/phosphor")},
            {QStringLiteral("name"), QStringLiteral("Phosphor")},
            {QStringLiteral("comment"), QStringLiteral("Phosphor Wayland compositor")},
            {QStringLiteral("kind"), QStringLiteral("wayland")},
            {QStringLiteral("supportsHandoff"), true},
        },
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("wayland/plasma")},
            {QStringLiteral("name"), QStringLiteral("Plasma")},
            {QStringLiteral("comment"), QStringLiteral("KDE Plasma")},
            {QStringLiteral("kind"), QStringLiteral("wayland")},
            {QStringLiteral("supportsHandoff"), false},
        },
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("wayland/sway")},
            {QStringLiteral("name"), QStringLiteral("Sway")},
            {QStringLiteral("comment"), QStringLiteral("Sway Wayland")},
            {QStringLiteral("kind"), QStringLiteral("wayland")},
            {QStringLiteral("supportsHandoff"), false},
        },
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("x11/openbox")},
            {QStringLiteral("name"), QStringLiteral("Openbox")},
            {QStringLiteral("comment"), QStringLiteral("Openbox X11")},
            {QStringLiteral("kind"), QStringLiteral("x11")},
            {QStringLiteral("supportsHandoff"), false},
        },
    };
    state.currentSessionIndex = 0;
    state.keyboards = QVariantList{
        QVariantMap{{QStringLiteral("code"), QStringLiteral("US")},
                    {QStringLiteral("name"), QStringLiteral("English (US)")}},
        QVariantMap{{QStringLiteral("code"), QStringLiteral("DE")}, {QStringLiteral("name"), QStringLiteral("German")}},
        QVariantMap{{QStringLiteral("code"), QStringLiteral("FR")}, {QStringLiteral("name"), QStringLiteral("French")}},
    };
    state.currentKeyboardIndex = 0;
    state.hasBattery = true;
    state.batteryPercentage = 82;
    state.batteryCharging = false;
    state.hasNetwork = true;
    state.networkOnline = true;
    state.stage = QStringLiteral("greeter");
    state.layoutId = QStringLiteral("centered");
    state.activeOutputName = QString();
    state.animated = false;
    state.captureMode = true;
    return state;
}

// Gives the picture of the window after its fades and springs end: two pictures with a pause between them are equal.
// A picture that always changes, such as one with a Spinner, is taken at the limit.
QImage grabSettledWindow(QQuickWindow* window)
{
    constexpr std::chrono::milliseconds pause{50};
    constexpr std::chrono::milliseconds limit{3000};

    QElapsedTimer elapsed;
    elapsed.start();
    QImage image = window->grabWindow();
    while (!image.isNull() && elapsed.durationElapsed() < limit) {
        QEventLoop loop;
        QTimer::singleShot(pause, &loop, &QEventLoop::quit);
        loop.exec();
        QImage next = window->grabWindow();
        if (next == image) {
            break;
        }
        image = std::move(next);
    }
    return image;
}

} // namespace

QStringList ShotController::supportedPresets()
{
    return {
        QStringLiteral("centered"),        QStringLiteral("side"),
        QStringLiteral("minimal"),         QStringLiteral("fallback"),
        QStringLiteral("auth-error"),      QStringLiteral("multi-step"),
        QStringLiteral("reduced-motion"),  QStringLiteral("secondary-output"),
        QStringLiteral("screen-keyboard"), QStringLiteral("handoff"),
    };
}

std::expected<QSize, QString> ShotController::parseSize(const QString& text)
{
    const QString trimmed = text.trimmed().toLower();
    const QStringList parts = trimmed.split(QLatin1Char('x'));
    if (parts.size() != 2) {
        return std::unexpected(QStringLiteral("Size must use WxH format (for example 1280x800)"));
    }
    bool wOk = false;
    bool hOk = false;
    const int w = parts.at(0).toInt(&wOk);
    const int h = parts.at(1).toInt(&hOk);
    if (!wOk || !hOk || w < 320 || h < 240 || w > 7680 || h > 4320) {
        return std::unexpected(QStringLiteral("Size dimensions must be between 320x240 and 7680x4320"));
    }
    return QSize(w, h);
}

std::expected<ShotState, QString> ShotController::buildPresetState(const QString& preset, const QString& layoutOverride)
{
    const QString name = preset.trimmed().toLower();
    if (!supportedPresets().contains(name)) {
        return std::unexpected(QStringLiteral("Unknown shot preset '%1'. Supported: %2")
                                   .arg(preset, supportedPresets().join(QStringLiteral(", "))));
    }

    ShotState state = baseShotState();
    if (name == QLatin1String("centered")) {
        state.layoutId = QStringLiteral("centered");
    } else if (name == QLatin1String("side")) {
        state.layoutId = QStringLiteral("side");
    } else if (name == QLatin1String("minimal")) {
        state.layoutId = QStringLiteral("minimal");
    } else if (name == QLatin1String("fallback")) {
        state.layoutId = QStringLiteral("fallback");
        state.failedModName = QStringLiteral("Tide");
        state.failedModError = QStringLiteral("Layout failed to load");
    } else if (name == QLatin1String("auth-error")) {
        state.phase = QStringLiteral("error");
        state.attemptsLeft = 2;
        state.message = QStringLiteral("Authentication failed");
        state.messageKind = QStringLiteral("error");
    } else if (name == QLatin1String("multi-step")) {
        state.currentUserIndex = 1;
        state.completedPrompts = QVariantList{QStringLiteral("Password")};
        state.promptText = QStringLiteral("Verification code");
        state.promptSecret = false;
        state.message = QStringLiteral("Enter the code from the authenticator app.");
        state.messageKind = QStringLiteral("info");
    } else if (name == QLatin1String("reduced-motion")) {
        state.reducedMotion = true;
        state.phase = QStringLiteral("error");
        state.attemptsLeft = 2;
        state.message = QStringLiteral("Authentication failed");
        state.messageKind = QStringLiteral("error");
    } else if (name == QLatin1String("secondary-output")) {
        state.activeOutputName = QStringLiteral("__other_output__");
    } else if (name == QLatin1String("screen-keyboard")) {
        state.screenKeyboard = true;
    } else if (name == QLatin1String("handoff")) {
        state.stage = QStringLiteral("session");
        state.phase = QStringLiteral("open");
    }

    if (!layoutOverride.isEmpty()) {
        const QString normalized = layoutOverride.trimmed().toLower();
        static const QStringList kValidLayouts{
            QStringLiteral("centered"),
            QStringLiteral("side"),
            QStringLiteral("minimal"),
            QStringLiteral("fallback"),
        };
        if (!kValidLayouts.contains(normalized)) {
            return std::unexpected(QStringLiteral("Unknown layout '%1'. Supported: centered, side, minimal, fallback")
                                       .arg(layoutOverride));
        }
        state.layoutId = normalized;
        if (normalized == QLatin1String("fallback") && state.failedModName.isEmpty()) {
            state.failedModName = QStringLiteral("Tide");
            state.failedModError = QStringLiteral("Layout failed to load");
        }
    }

    return state;
}

std::expected<void, QString> ShotController::renderShot(const ShotOptions& options)
{
    if (options.outputPath.isEmpty()) {
        return std::unexpected(QStringLiteral("--output <png> is required when using --shot"));
    }

    const QString scheme = options.scheme.trimmed().toLower();
    if (scheme != QLatin1String("dark") && scheme != QLatin1String("light")) {
        return std::unexpected(QStringLiteral("--scheme must be 'dark' or 'light'"));
    }

    auto stateResult = buildPresetState(options.preset, options.layoutOverride);
    if (!stateResult) {
        return std::unexpected(stateResult.error());
    }

    if (auto* app = QCoreApplication::instance()) {
        app->setProperty("phosphorFollowDesktop", false);
    }

    // Declaration order guarantees the engine and windows tear down before the controller.
    GreeterAppController controller;
    controller.applyShotState(*stateResult);

    QQmlEngine engine;
    OutputWindowManager manager(&engine, &controller);
    OutputWindowManager::Options winOpts;
    winOpts.colorScheme = scheme;
    winOpts.forceWindowed = true;
    winOpts.fallbackWindowSize = options.size;
    winOpts.showWindows = true;
    winOpts.followInputActivation = false;

    if (!manager.start(winOpts)) {
        return std::unexpected(QStringLiteral("Failed to create greeter window for shot capture"));
    }

    QQuickWindow* window = manager.activeWindow();
    if (!window) {
        return std::unexpected(QStringLiteral("No active greeter window available for shot capture"));
    }

    // For secondary-output shots, make sure the activeOutputName stays distinct from this window's output.
    if (options.preset.trimmed().toLower() != QLatin1String("secondary-output")) {
        const QString winOut = window->property("outputName").toString();
        if (!winOut.isEmpty()) {
            controller.setActiveOutputName(winOut);
        }
    }

    window->resize(options.size);
    window->show();

    // Flush queued Qt.callLater bindings and layout passes before grabbing the frame.
    for (int i = 0; i < 6; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }

    const QImage image = grabSettledWindow(window);
    if (image.isNull()) {
        return std::unexpected(QStringLiteral("grabWindow() returned a null image"));
    }

    const QFileInfo outInfo(options.outputPath);
    if (!outInfo.dir().exists() && !QDir().mkpath(outInfo.dir().absolutePath())) {
        return std::unexpected(QStringLiteral("Cannot create output directory: %1").arg(outInfo.dir().absolutePath()));
    }
    if (!image.save(options.outputPath, "PNG")) {
        return std::unexpected(QStringLiteral("Failed to write PNG output to %1").arg(options.outputPath));
    }

    manager.stop();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return {};
}

} // namespace LanthornApp
