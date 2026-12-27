// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <PhosphorLayer/SurfaceFactory.h>
#include <PhosphorLayer/defaults/DefaultScreenProvider.h>
#include <PhosphorLayer/defaults/PhosphorWaylandTransport.h>

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQuickWindow>
#include <QSize>
#include <QString>

#include <memory>
#include <vector>

class QEvent;
class QQmlEngine;
class QScreen;

namespace PhosphorLayer {
class Surface;
} // namespace PhosphorLayer

namespace LanthornApp {

class GreeterAppController;

/// Manages one greeter surface per connected screen.
///
/// Uses `wlr-layer-shell` via `PhosphorLayer` (`Layer::Overlay`, all four edges
/// anchored, `exclusiveZone = -1`) when supported, setting
/// `KeyboardInteractivity::Exclusive` on the active output and `None` on
/// secondary outputs. Falls back cleanly to standard `QQuickWindow` instances
/// on offscreen, non-layer-shell, or `--shot` runs.
class OutputWindowManager final : public QObject
{
    Q_OBJECT

public:
    struct Options
    {
        QString colorScheme = QStringLiteral("dark");
        bool forceWindowed = false;
        QSize fallbackWindowSize = QSize(1280, 800);
        bool showWindows = true;
        bool followInputActivation = true;
    };

    OutputWindowManager(QQmlEngine* engine, GreeterAppController* controller, QObject* parent = nullptr);
    ~OutputWindowManager() override;

    [[nodiscard]] bool usingLayerShell() const noexcept
    {
        return m_usingLayerShell;
    }

    /// Creates surfaces/windows for all current screens and subscribes to hot-plug.
    [[nodiscard]] bool start();
    [[nodiscard]] bool start(const Options& options);

    /// Destroys all managed surfaces and windows cleanly.
    void stop();

    /// Returns all currently managed `QQuickWindow` pointers.
    [[nodiscard]] QList<QQuickWindow*> windows() const;

    /// Returns the window for the active output, or the first window if none matches.
    [[nodiscard]] QQuickWindow* activeWindow() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct OutputEntry
    {
        QPointer<QScreen> screen;
        QString outputName;
        QPointer<PhosphorLayer::Surface> layerSurface;
        std::unique_ptr<QQuickWindow> ownedWindow;
        QPointer<QQuickWindow> window;
    };

    void attachScreen(QScreen* screen);
    void detachScreen(QScreen* screen);
    void removePlaceholderOutputs();
    void updateActiveOutputInteractivity();
    void activateOutput(const QString& outputName);
    [[nodiscard]] QString screenNameFor(QScreen* screen);
    void installWindowFilter(QQuickWindow* window, const QString& outputName);

    QQmlEngine* m_engine = nullptr;
    GreeterAppController* m_controller = nullptr;
    Options m_options;
    bool m_started = false;
    bool m_usingLayerShell = false;

    std::unique_ptr<PhosphorLayer::DefaultScreenProvider> m_screenProvider;
    std::unique_ptr<PhosphorLayer::PhosphorWaylandTransport> m_transport;
    std::unique_ptr<PhosphorLayer::SurfaceFactory> m_surfaceFactory;

    std::vector<OutputEntry> m_outputs;
    QHash<QQuickWindow*, QString> m_windowToOutput;
    QHash<QScreen*, QString> m_unnamedScreenNames;
    int m_nextUnnamedScreenId = 0;
};

} // namespace LanthornApp
