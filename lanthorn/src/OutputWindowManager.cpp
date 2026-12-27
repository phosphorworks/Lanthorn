// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#include "OutputWindowManager.h"

#include "GreeterAppController.h"

#include <PhosphorLayer/Role.h>
#include <PhosphorLayer/Surface.h>
#include <PhosphorLayer/SurfaceConfig.h>

#include <QEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLoggingCategory>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QUrl>

#include <algorithm>
#include <memory>
#include <utility>

namespace LanthornApp {

namespace {

Q_LOGGING_CATEGORY(lcOutputManager, "lanthorn.outputs", QtWarningMsg)

constexpr auto kGreeterScreenUrl = "qrc:/qt/qml/org/phosphor_works/lanthorn/GreeterScreen.qml";
constexpr auto kMainWindowUrl = "qrc:/qt/qml/org/phosphor_works/lanthorn/Main.qml";

} // namespace

OutputWindowManager::OutputWindowManager(QQmlEngine* engine, GreeterAppController* controller, QObject* parent)
    : QObject(parent)
    , m_engine(engine)
    , m_controller(controller)
{
}

OutputWindowManager::~OutputWindowManager()
{
    stop();
}

bool OutputWindowManager::start()
{
    return start(Options{});
}

bool OutputWindowManager::start(const Options& options)
{
    if (m_started || !m_engine || !m_controller) {
        return false;
    }
    m_options = options;
    m_started = true;

    m_screenProvider = std::make_unique<PhosphorLayer::DefaultScreenProvider>(nullptr);
    m_transport = std::make_unique<PhosphorLayer::PhosphorWaylandTransport>();
    m_usingLayerShell = !m_options.forceWindowed && m_transport->isSupported();

    if (m_usingLayerShell) {
        PhosphorLayer::SurfaceFactory::Deps deps{
            .transport = m_transport.get(),
            .screens = m_screenProvider.get(),
            .engineProvider = nullptr,
            .animator = nullptr,
        };
        m_surfaceFactory = std::make_unique<PhosphorLayer::SurfaceFactory>(deps, nullptr);
    }

    connect(m_controller, &GreeterAppController::activeOutputNameChanged, this,
            &OutputWindowManager::updateActiveOutputInteractivity);

    const QList<QScreen*> screens = QGuiApplication::screens();
    QScreen* primary = QGuiApplication::primaryScreen();
    if (!primary && !screens.isEmpty()) {
        primary = screens.first();
    }
    if (m_controller->activeOutputName().isEmpty() && primary) {
        m_controller->setActiveOutputName(screenNameFor(primary));
        m_controller->setOutputSize(primary->size());
    }

    if (screens.isEmpty()) {
        // Headless environment with zero screens: create one fallback window.
        attachScreen(nullptr);
    } else {
        for (QScreen* screen : screens) {
            attachScreen(screen);
        }
    }

    if (auto* app = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        connect(app, &QGuiApplication::screenAdded, this, &OutputWindowManager::attachScreen);
        connect(app, &QGuiApplication::screenRemoved, this, &OutputWindowManager::detachScreen);
    }

    return !m_outputs.empty();
}

void OutputWindowManager::stop()
{
    if (!m_started) {
        return;
    }
    m_started = false;

    if (auto* app = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        disconnect(app, &QGuiApplication::screenAdded, this, &OutputWindowManager::attachScreen);
        disconnect(app, &QGuiApplication::screenRemoved, this, &OutputWindowManager::detachScreen);
    }
    if (m_controller) {
        disconnect(m_controller, &GreeterAppController::activeOutputNameChanged, this,
                   &OutputWindowManager::updateActiveOutputInteractivity);
    }

    for (OutputEntry& entry : m_outputs) {
        if (entry.window) {
            entry.window->removeEventFilter(this);
        }
        if (entry.layerSurface) {
            entry.layerSurface->hide();
            entry.layerSurface->deleteLater();
        }
        if (entry.ownedWindow) {
            entry.ownedWindow->close();
            entry.ownedWindow.reset();
        }
    }
    m_outputs.clear();
    m_windowToOutput.clear();
    m_unnamedScreenNames.clear();
    m_surfaceFactory.reset();
    m_transport.reset();
    m_screenProvider.reset();
    m_usingLayerShell = false;
}

QList<QQuickWindow*> OutputWindowManager::windows() const
{
    QList<QQuickWindow*> out;
    out.reserve(static_cast<qsizetype>(m_outputs.size()));
    for (const OutputEntry& entry : m_outputs) {
        if (entry.window) {
            out.append(entry.window);
        } else if (entry.layerSurface && entry.layerSurface->window()) {
            out.append(entry.layerSurface->window());
        }
    }
    return out;
}

QQuickWindow* OutputWindowManager::activeWindow() const
{
    const QString activeName = m_controller ? m_controller->activeOutputName() : QString();
    for (const OutputEntry& entry : m_outputs) {
        if (entry.outputName == activeName) {
            if (entry.window) {
                return entry.window;
            }
            if (entry.layerSurface) {
                return entry.layerSurface->window();
            }
        }
    }
    const QList<QQuickWindow*> all = windows();
    return all.isEmpty() ? nullptr : all.first();
}

bool OutputWindowManager::eventFilter(QObject* watched, QEvent* event)
{
    if (!m_started || !m_controller || !event) {
        return QObject::eventFilter(watched, event);
    }
    auto* win = qobject_cast<QQuickWindow*>(watched);
    if (!win) {
        return QObject::eventFilter(watched, event);
    }

    const QEvent::Type type = event->type();
    if (m_options.followInputActivation
        && (type == QEvent::Enter || type == QEvent::MouseButtonPress || type == QEvent::FocusIn)) {
        const auto it = m_windowToOutput.constFind(win);
        if (it != m_windowToOutput.cend() && !it.value().isEmpty() && it.value() != m_controller->activeOutputName()) {
            activateOutput(it.value());
        }
    } else if (type == QEvent::KeyPress || type == QEvent::KeyRelease) {
        // Qt Wayland does not expose hardware LED lock state before the first key event;
        // track Caps Lock toggles from incoming key presses as a best-effort indicator.
        const auto* keyEvent = static_cast<const QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_CapsLock && type == QEvent::KeyPress && !keyEvent->isAutoRepeat()) {
            m_controller->setCapsLock(!m_controller->capsLock());
        }
    }

    return QObject::eventFilter(watched, event);
}

void OutputWindowManager::removePlaceholderOutputs()
{
    for (auto it = m_outputs.begin(); it != m_outputs.end();) {
        if (it->screen.isNull()) {
            if (it->window) {
                it->window->removeEventFilter(this);
                m_windowToOutput.remove(it->window);
            }
            if (it->layerSurface) {
                it->layerSurface->hide();
                it->layerSurface->deleteLater();
            }
            if (it->ownedWindow) {
                it->ownedWindow->close();
                it->ownedWindow.reset();
            }
            it = m_outputs.erase(it);
        } else {
            ++it;
        }
    }
}

void OutputWindowManager::attachScreen(QScreen* screen)
{
    if (!m_started) {
        return;
    }
    if (screen) {
        removePlaceholderOutputs();
    }
    for (const OutputEntry& existing : m_outputs) {
        if (existing.screen == screen) {
            return;
        }
    }

    const QString outputName = screenNameFor(screen);

    // Ensure a newly plugged screen becomes active when no active output currently exists.
    if (m_controller->activeOutputName().isEmpty()) {
        m_controller->setActiveOutputName(outputName);
        if (screen) {
            m_controller->setOutputSize(screen->size());
        }
    }

    const bool isActive = (outputName == m_controller->activeOutputName());

    if (m_usingLayerShell && m_surfaceFactory && screen) {
        QQmlComponent component(m_engine, QUrl(QString::fromLatin1(kGreeterScreenUrl)),
                                QQmlComponent::PreferSynchronous);
        std::unique_ptr<QQuickItem> contentItem;
        if (component.isError()) {
            qCWarning(lcOutputManager) << "Failed to load GreeterScreen.qml:" << component.errorString();
        } else {
            const QVariantMap initialProps{
                {QStringLiteral("greeter"), QVariant::fromValue(m_controller)},
                {QStringLiteral("outputName"), outputName},
                {QStringLiteral("colorScheme"), m_options.colorScheme},
            };
            std::unique_ptr<QObject> created(
                component.createWithInitialProperties(initialProps, m_engine->rootContext()));
            if (auto* item = qobject_cast<QQuickItem*>(created.get())) {
                QQmlEngine::setObjectOwnership(item, QQmlEngine::CppOwnership);
                created.release();
                contentItem.reset(item);
            } else {
                qCWarning(lcOutputManager) << "GreeterScreen.qml root is not a QQuickItem";
            }
        }

        if (contentItem) {
            PhosphorLayer::Role role;
            role.layer = PhosphorLayer::Layer::Overlay;
            role.anchors = PhosphorLayer::AnchorAll;
            role.exclusiveZone = -1;
            role.keyboard =
                isActive ? PhosphorLayer::KeyboardInteractivity::Exclusive : PhosphorLayer::KeyboardInteractivity::None;
            role.scopePrefix = QStringLiteral("lanthorn-greeter");

            PhosphorLayer::SurfaceConfig cfg;
            cfg.role = role;
            cfg.contentItem = std::move(contentItem);
            cfg.screen = screen;
            cfg.animateRoot = false;
            cfg.debugName = QStringLiteral("lanthorn-%1").arg(outputName);

            auto* surface = m_surfaceFactory->create(std::move(cfg), nullptr);
            if (surface) {
                OutputEntry entry;
                entry.screen = screen;
                entry.outputName = outputName;
                entry.layerSurface = surface;
                m_outputs.push_back(std::move(entry));

                connect(surface, &PhosphorLayer::Surface::stateChanged, this,
                        [this, surface, outputName](PhosphorLayer::Surface::State state) {
                            if (state == PhosphorLayer::Surface::State::Shown
                                || state == PhosphorLayer::Surface::State::Hidden) {
                                if (QQuickWindow* win = surface->window()) {
                                    installWindowFilter(win, outputName);
                                }
                            }
                        });
                connect(surface, &PhosphorLayer::Surface::failed, this, [outputName](const QString& reason) {
                    qCWarning(lcOutputManager) << "Layer surface failed on" << outputName << ":" << reason;
                });

                if (m_options.showWindows) {
                    surface->show();
                } else {
                    surface->warmUp();
                }
                if (QQuickWindow* win = surface->window()) {
                    installWindowFilter(win, outputName);
                }
                return;
            }
        }
        qCWarning(lcOutputManager) << "Falling back to QQuickWindow for screen" << outputName;
    }

    // Fallback: instantiate Main.qml (QQuickWindow wrapping GreeterScreen).
    QQmlComponent component(m_engine, QUrl(QString::fromLatin1(kMainWindowUrl)), QQmlComponent::PreferSynchronous);
    if (component.isError()) {
        qCWarning(lcOutputManager) << "Failed to load Main.qml:" << component.errorString();
        return;
    }

    const QSize targetSize =
        (m_options.forceWindowed || !screen) ? m_options.fallbackWindowSize : screen->geometry().size();
    QVariantMap initialProps{
        {QStringLiteral("greeter"), QVariant::fromValue(m_controller)},
        {QStringLiteral("outputName"), outputName},
        {QStringLiteral("colorScheme"), m_options.colorScheme},
        {QStringLiteral("width"), targetSize.width() > 0 ? targetSize.width() : m_options.fallbackWindowSize.width()},
        {QStringLiteral("height"),
         targetSize.height() > 0 ? targetSize.height() : m_options.fallbackWindowSize.height()},
        {QStringLiteral("visible"), m_options.showWindows},
    };

    std::unique_ptr<QObject> created(component.createWithInitialProperties(initialProps, m_engine->rootContext()));
    auto* win = qobject_cast<QQuickWindow*>(created.get());
    if (!win) {
        qCWarning(lcOutputManager) << "Main.qml root is not a QQuickWindow";
        return;
    }
    created.release();
    std::unique_ptr<QQuickWindow> ownedWin(win);
    if (screen) {
        ownedWin->setScreen(screen);
    }

    OutputEntry entry;
    entry.screen = screen;
    entry.outputName = outputName;
    entry.window = ownedWin.get();
    entry.ownedWindow = std::move(ownedWin);
    m_outputs.push_back(std::move(entry));
    installWindowFilter(win, outputName);
}

void OutputWindowManager::detachScreen(QScreen* screen)
{
    if (!screen) {
        return;
    }
    m_unnamedScreenNames.remove(screen);

    bool removedActive = false;
    for (auto it = m_outputs.begin(); it != m_outputs.end();) {
        if (it->screen == screen) {
            if (it->outputName == m_controller->activeOutputName()) {
                removedActive = true;
            }
            if (it->window) {
                it->window->removeEventFilter(this);
                m_windowToOutput.remove(it->window);
            }
            if (it->layerSurface) {
                if (QQuickWindow* lw = it->layerSurface->window()) {
                    lw->removeEventFilter(this);
                    m_windowToOutput.remove(lw);
                }
                it->layerSurface->hide();
                it->layerSurface->deleteLater();
            }
            if (it->ownedWindow) {
                it->ownedWindow->close();
                it->ownedWindow.reset();
            }
            it = m_outputs.erase(it);
        } else {
            ++it;
        }
    }

    if (removedActive) {
        if (!m_outputs.empty()) {
            activateOutput(m_outputs.front().outputName);
        } else {
            m_controller->setActiveOutputName(QString());
        }
    }
}

void OutputWindowManager::updateActiveOutputInteractivity()
{
    const QString activeName = m_controller->activeOutputName();
    for (const OutputEntry& entry : m_outputs) {
        const bool isActive = (entry.outputName == activeName);
        if (entry.layerSurface) {
            entry.layerSurface->setKeyboardInteractivity(isActive ? PhosphorLayer::KeyboardInteractivity::Exclusive
                                                                  : PhosphorLayer::KeyboardInteractivity::None);
        }
        if (isActive && entry.screen) {
            m_controller->setOutputSize(entry.screen->size());
        }
    }
}

void OutputWindowManager::activateOutput(const QString& outputName)
{
    m_controller->setActiveOutputName(outputName);
}

QString OutputWindowManager::screenNameFor(QScreen* screen)
{
    if (!screen) {
        return QStringLiteral("output-placeholder");
    }
    const QString name = screen->name().trimmed();
    if (!name.isEmpty()) {
        return name;
    }
    const auto it = m_unnamedScreenNames.constFind(screen);
    if (it != m_unnamedScreenNames.cend()) {
        return it.value();
    }
    const QString assigned = QStringLiteral("output-%1").arg(m_nextUnnamedScreenId++);
    m_unnamedScreenNames.insert(screen, assigned);
    connect(screen, &QObject::destroyed, this, [this, screen]() {
        m_unnamedScreenNames.remove(screen);
    });
    return assigned;
}

void OutputWindowManager::installWindowFilter(QQuickWindow* window, const QString& outputName)
{
    if (!window) {
        return;
    }
    if (!m_windowToOutput.contains(window)) {
        window->installEventFilter(this);
        connect(window, &QObject::destroyed, this, [this, window]() {
            m_windowToOutput.remove(window);
        });
    }
    m_windowToOutput.insert(window, outputName);
    for (OutputEntry& entry : m_outputs) {
        if (entry.outputName == outputName && !entry.window) {
            entry.window = window;
        }
    }
}

} // namespace LanthornApp
