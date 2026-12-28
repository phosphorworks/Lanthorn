// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#include "GreeterAppController.h"

#include <LanthornCore/GreetdClient.h>

#include <PhosphorSurface/SurfaceThemeResolve.h>
#include <PhosphorTheme/AppearanceStore.h>
#include <PhosphorTheme/ShellPalette.h>
#include <PhosphorTheme/WallpaperScheme.h>

#include <QDBusConnection>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QLoggingCategory>
#include <QSysInfo>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace LanthornApp {

namespace {

Q_LOGGING_CATEGORY(lcGreeterApp, "lanthorn.app", QtWarningMsg)

constexpr int kHandoffAnimationMs = 500;
constexpr int kWallpaperMeasureMaxEdge = 64;

QColor grayFromLuminance(double luminance)
{
    const double clamped = std::clamp(luminance, 0.0, 1.0);
    const double value = clamped <= 0.0031308 ? 12.92 * clamped : 1.055 * std::pow(clamped, 1.0 / 2.4) - 0.055;
    const double srgb = std::clamp(value, 0.0, 1.0);
    return QColor::fromRgbF(static_cast<float>(srgb), static_cast<float>(srgb), static_cast<float>(srgb), 1.0F);
}

QColor mixColors(const QColor& a, const QColor& b, double part)
{
    const double t = std::clamp(part, 0.0, 1.0);
    const double r = a.redF() + (b.redF() - a.redF()) * t;
    const double g = a.greenF() + (b.greenF() - a.greenF()) * t;
    const double bl = a.blueF() + (b.blueF() - a.blueF()) * t;
    return QColor::fromRgbF(static_cast<float>(std::clamp(r, 0.0, 1.0)), static_cast<float>(std::clamp(g, 0.0, 1.0)),
                            static_cast<float>(std::clamp(bl, 0.0, 1.0)), 1.0F);
}

QVariantList defaultKeyboards()
{
    return QVariantList{
        QVariantMap{
            {QStringLiteral("code"), QStringLiteral("US")},
            {QStringLiteral("name"), QStringLiteral("English (US)")},
        },
    };
}

} // namespace

GreeterAppController::GreeterAppController(QObject* parent)
    : QObject(parent)
    , m_model(this)
    , m_kioskBridge(this)
    , m_clock(this)
    , m_sessionHost(std::make_unique<PhosphorServiceSession::SessionHost>(
          QDBusConnection(QStringLiteral("lanthorn-uninitialized")), QString(), nullptr))
    , m_now(QDateTime::currentDateTime())
    , m_host(QSysInfo::machineHostName())
{
    if (m_host.isEmpty()) {
        m_host = QStringLiteral("localhost");
    }

    m_sessionHost->setInteractive(false);
    m_clock.setPrecision(PhosphorShell::SystemClock::Minutes);
    m_clock.setEnabled(false);

    m_handoffTimer.setSingleShot(true);
    connect(&m_handoffTimer, &QTimer::timeout, this, &GreeterAppController::handoffCompleted);

    connect(&m_clock, &PhosphorShell::SystemClock::timeChanged, this, &GreeterAppController::refreshClock);
    connect(&m_clock, &PhosphorShell::SystemClock::dateChanged, this, &GreeterAppController::refreshClock);

    // Wire LanthornCore::GreeterModel signals to facade signals.
    connect(&m_model, &LanthornCore::GreeterModel::usersChanged, this, [this]() {
        Q_EMIT usersChanged();
        Q_EMIT currentUserChanged();
    });
    connect(&m_model, &LanthornCore::GreeterModel::currentUsernameChanged, this, [this]() {
        Q_EMIT currentUserChanged();
    });
    connect(&m_model, &LanthornCore::GreeterModel::entryModeChanged, this, [this]() {
        Q_EMIT entryModeChanged();
        Q_EMIT currentUserChanged();
    });
    if (auto* client = m_model.greetdClient()) {
        connect(client, &LanthornCore::GreetdClient::disconnected, this, [this]() {
            wipePendingManualResponse();
        });
    }
    connect(&m_model, &LanthornCore::GreeterModel::phaseChanged, this, [this]() {
        if (m_pendingManualResponse.has_value()) {
            if (m_model.phase() == QLatin1String("idle")) {
                if (m_model.greetdClient() && m_model.greetdClient()->isConnected()) {
                    QString response = std::move(*m_pendingManualResponse);
                    m_pendingManualResponse.reset();
                    m_model.submitResponse(std::move(response));
                    LanthornCore::wipeString(response);
                    return;
                }
                wipePendingManualResponse();
            } else if (m_model.phase() == QLatin1String("error") || m_model.phase() == QLatin1String("open")) {
                wipePendingManualResponse();
            }
        }
        Q_EMIT phaseChanged();
    });
    connect(&m_model, &LanthornCore::GreeterModel::promptChanged, this, &GreeterAppController::promptChanged);
    connect(this, &GreeterAppController::promptChanged, this, [this]() {
        // A text that the user typed before the question came stays.
        if (m_draft.isEmpty()) {
            wipeDraft();
        }
    });
    connect(&m_model, &LanthornCore::GreeterModel::completedPromptsChanged, this,
            &GreeterAppController::completedPromptsChanged);
    connect(&m_model, &LanthornCore::GreeterModel::messageChanged, this, &GreeterAppController::messageChanged);
    connect(&m_model, &LanthornCore::GreeterModel::capsLockChanged, this, &GreeterAppController::capsLockChanged);
    connect(&m_model, &LanthornCore::GreeterModel::sessionsChanged, this, [this]() {
        Q_EMIT sessionsChanged();
        Q_EMIT currentSessionChanged();
    });
    connect(&m_model, &LanthornCore::GreeterModel::currentSessionIdChanged, this,
            &GreeterAppController::currentSessionChanged);
    connect(&m_model, &LanthornCore::GreeterModel::keyboardsChanged, this, &GreeterAppController::keyboardsChanged);
    connect(&m_model, &LanthornCore::GreeterModel::currentKeyboardIndexChanged, this,
            &GreeterAppController::currentKeyboardIndexChanged);
    connect(&m_model, &LanthornCore::GreeterModel::accessibilityChanged, this, [this]() {
        forwardReducedMotionIfChanged();
        Q_EMIT accessibilityChanged();
        const bool nowHighContrast = highContrast();
        if (nowHighContrast != m_lastHighContrast) {
            m_lastHighContrast = nowHighContrast;
            Q_EMIT shaderPackChanged();
        }
    });
    connect(&m_model, &LanthornCore::GreeterModel::stageChanged, this, &GreeterAppController::stageChanged);
    connect(&m_model, &LanthornCore::GreeterModel::activeLayoutChanged, this, [this]() {
        Q_EMIT activeLayoutChanged();
        Q_EMIT failedModChanged();
        Q_EMIT shaderPackChanged();
    });
    connect(&m_model, &LanthornCore::GreeterModel::failedModChanged, this, [this]() {
        Q_EMIT failedModChanged();
        Q_EMIT shaderPackChanged();
    });
    connect(&m_model, &LanthornCore::GreeterModel::shaderPackChanged, this, &GreeterAppController::shaderPackChanged);
    connect(&m_model, &LanthornCore::GreeterModel::activeLookPathChanged, this, [this]() {
        if (!m_shotMode) {
            loadLookFromPath(m_model.activeLookPath());
        }
    });
    connect(&m_model, &LanthornCore::GreeterModel::accountLooksChanged, this,
            &GreeterAppController::accountLooksChanged);
    connect(&m_model, &LanthornCore::GreeterModel::refused, this, [this]() {
        wipeDraft();
        wipePendingManualResponse();
        Q_EMIT refused();
    });
    connect(&m_model, &LanthornCore::GreeterModel::handoffReady, this, [this]() {
        closePanel();
        Q_EMIT handoffReady();
        scheduleHandoffCompletion();
    });

    // Wire Phosphor kiosk bridge keyboard updates.
    connect(&m_kioskBridge, &PhosphorKioskBridge::keyboardsChanged, this,
            &GreeterAppController::syncKeyboardsFromBridge);
    connect(&m_kioskBridge, &PhosphorKioskBridge::currentKeyboardIndexChanged, this,
            &GreeterAppController::syncKeyboardsFromBridge);

    m_model.setKeyboards(defaultKeyboards());
}

GreeterAppController::~GreeterAppController()
{
    m_handoffTimer.stop();
    if (m_displayDevice) {
        disconnect(m_displayDevice, nullptr, this, nullptr);
    }
    wipeDraft();
    wipePendingManualResponse();
}

void GreeterAppController::initialize()
{
    initialize(InitOptions{});
}

void GreeterAppController::initialize(const InitOptions& options)
{
    m_shotMode = false;
    setCaptureMode(false);
    m_loadedLookPath.clear();
    m_hasLoadedLook = false;
    m_kioskBridgeEnabled = options.connectKioskBridge;
    m_lastForwardedReducedMotion.reset();
    m_pathPolicy = options.pathPolicy.value_or(LanthornCore::PathSecurityPolicy{});

    const QString configPath =
        options.configPath.isEmpty() ? LanthornCore::GreeterConfig::defaultConfigPath() : options.configPath;
    auto loadedConfig = LanthornCore::GreeterConfig::load(configPath, m_pathPolicy);
    LanthornCore::GreeterConfig cfg;
    if (loadedConfig) {
        cfg = std::move(*loadedConfig);
        for (const QString& warn : cfg.warnings) {
            qCWarning(lcGreeterApp) << "Greeter config warning:" << warn;
        }
    } else {
        qCWarning(lcGreeterApp) << "Using default greeter config:" << loadedConfig.error();
    }
    if (!options.layoutOverride.isEmpty()) {
        cfg.layout = options.layoutOverride;
    }

    m_model.setPathSecurityPolicy(m_pathPolicy);
    m_model.setConfig(cfg);
    if (!options.socketPath.isEmpty()) {
        m_model.setSocketPath(options.socketPath);
    }
    m_model.initialize();
    m_lastHighContrast = highContrast();
    for (const LanthornCore::PackageLoadError& err : m_model.registry().packageLoadErrors()) {
        qCWarning(lcGreeterApp) << "Package load error:" << err.packageId << err.path << err.reason;
    }
    for (const QString& err : m_model.shaderPackErrors()) {
        qCWarning(lcGreeterApp) << "Shader pack load error:" << err;
    }

    if (options.connectSystemServices) {
        m_sessionHost = std::make_unique<PhosphorServiceSession::SessionHost>(nullptr);
        m_sessionHost->setInteractive(false);
        // The greeter runs before user login (no session to lock); release logind's
        // sleep delay inhibitor immediately so suspend is never stalled.
        connect(m_sessionHost.get(), &PhosphorServiceSession::SessionHost::aboutToSleep, this, [this]() {
            if (m_sessionHost) {
                m_sessionHost->allowSleep();
            }
        });
        Q_EMIT sessionHostChanged();

        m_upowerHost = std::make_unique<PhosphorServiceUPower::UPowerHost>(nullptr);
        connect(m_upowerHost.get(), &PhosphorServiceUPower::UPowerHost::availabilityChanged, this,
                &GreeterAppController::refreshPowerStatus);
        connect(m_upowerHost.get(), &PhosphorServiceUPower::UPowerHost::displayDeviceChanged, this, [this]() {
            bindDisplayDevice();
            refreshPowerStatus();
        });
        connect(m_upowerHost.get(), &PhosphorServiceUPower::UPowerHost::onBatteryChanged, this,
                &GreeterAppController::refreshPowerStatus);
        bindDisplayDevice();
        refreshPowerStatus();

        m_networkHost = std::make_unique<PhosphorServiceNetwork::NetworkHost>(nullptr);
        connect(m_networkHost.get(), &PhosphorServiceNetwork::NetworkHost::availableChanged, this,
                &GreeterAppController::refreshNetworkStatus);
        connect(m_networkHost.get(), &PhosphorServiceNetwork::NetworkHost::networkingEnabledChanged, this,
                &GreeterAppController::refreshNetworkStatus);
        connect(m_networkHost.get(), &PhosphorServiceNetwork::NetworkHost::connectivityChanged, this,
                &GreeterAppController::refreshNetworkStatus);
        connect(m_networkHost.get(), &PhosphorServiceNetwork::NetworkHost::primaryConnectionTypeChanged, this,
                &GreeterAppController::refreshNetworkStatus);
        refreshNetworkStatus();
    }

    if (options.connectKioskBridge) {
        m_kioskBridge.start();
        forwardReducedMotionIfChanged();
    }

    if (options.startClock) {
        m_clock.setEnabled(true);
        refreshClock();
    }

    loadLookFromPath(m_model.activeLookPath());
}

void GreeterAppController::applyShotState(const ShotState& state)
{
    m_clock.setEnabled(false);
    m_kioskBridge.stop();
    m_kioskBridgeEnabled = false;
    m_lastForwardedReducedMotion.reset();
    m_model.registry().registerBuiltins();

    m_shotMode = true;
    m_shotState = state;
    m_now = state.now.isValid() ? state.now : QDateTime(QDate(2026, 9, 12), QTime(10, 24));
    m_host = state.host.isEmpty() ? QStringLiteral("studio") : state.host;
    m_typedName = state.typedName;
    m_page = QStringLiteral("main");
    LanthornCore::wipeString(m_draft);
    m_draft = state.draft.isEmpty() ? QString() : QString(state.draft.constData(), state.draft.size());
    m_attemptsLeft = state.attemptsLeft;
    m_lockedFor = state.lockedFor;
    m_animated = state.animated;
    m_captureMode = state.captureMode;
    m_hasBattery = state.hasBattery;
    m_batteryPercentage = state.batteryPercentage;
    m_batteryCharging = state.batteryCharging;
    m_hasNetwork = state.hasNetwork;
    m_networkOnline = state.networkOnline;
    m_activeOutputName = state.activeOutputName;
    m_openPanel.clear();
    m_activeInputField.clear();
    m_lastHighContrast = state.highContrast;

    m_loadedLookPath.clear();
    m_hasLoadedLook = false;
    m_wallpaperSource = state.wallpaperSource;
    m_paletteRoles = state.paletteRoles;
    m_backdropLuminance = state.backdropLuminance;
    m_backdropLuminanceLow = state.backdropLuminanceLow;
    m_backdropLuminanceHigh = state.backdropLuminanceHigh;

    Q_EMIT nowChanged();
    Q_EMIT hostChanged();
    Q_EMIT usersChanged();
    Q_EMIT currentUserChanged();
    Q_EMIT entryModeChanged();
    Q_EMIT typedNameChanged();
    Q_EMIT pageChanged();
    Q_EMIT phaseChanged();
    Q_EMIT promptChanged();
    Q_EMIT completedPromptsChanged();
    Q_EMIT messageChanged();
    Q_EMIT authExtrasChanged();
    Q_EMIT capsLockChanged();
    Q_EMIT draftChanged();
    Q_EMIT sessionsChanged();
    Q_EMIT currentSessionChanged();
    Q_EMIT keyboardsChanged();
    Q_EMIT currentKeyboardIndexChanged();
    Q_EMIT accessibilityChanged();
    Q_EMIT stageChanged();
    Q_EMIT activeLayoutChanged();
    Q_EMIT failedModChanged();
    Q_EMIT animatedChanged();
    Q_EMIT captureModeChanged();
    Q_EMIT lookChanged();
    Q_EMIT statusChanged();
    Q_EMIT activeOutputNameChanged();
    Q_EMIT openPanelChanged();
    Q_EMIT activeInputFieldChanged();
    Q_EMIT shaderPackChanged();
}

void GreeterAppController::setOutputSize(QSize outputSize)
{
    if (m_shotMode) {
        return;
    }
    m_model.setOutputSize(outputSize);
}

QDateTime GreeterAppController::now() const
{
    return m_now;
}

QString GreeterAppController::host() const
{
    return m_host;
}

QVariantList GreeterAppController::users() const
{
    return m_shotMode ? m_shotState.users : m_model.users();
}

QString GreeterAppController::currentUsername() const
{
    if (m_shotMode) {
        const QVariantMap acc = currentAccount();
        return acc.isEmpty() ? m_typedName : acc.value(QStringLiteral("username")).toString();
    }
    return m_model.currentUsername();
}

int GreeterAppController::currentUserIndex() const
{
    if (m_shotMode) {
        if (m_shotState.entryMode != QLatin1String("list") || m_shotState.currentUserIndex < 0
            || m_shotState.currentUserIndex >= m_shotState.users.size()) {
            return -1;
        }
        return m_shotState.currentUserIndex;
    }
    if (m_model.entryMode() != QLatin1String("list")) {
        return -1;
    }
    const QString target = m_model.currentUsername();
    const QVariantList list = m_model.users();
    for (int i = 0; i < list.size(); ++i) {
        if (list.at(i).toMap().value(QStringLiteral("username")).toString() == target) {
            return i;
        }
    }
    return -1;
}

QVariantMap GreeterAppController::currentAccount() const
{
    const int idx = currentUserIndex();
    const QVariantList list = users();
    if (idx < 0 || idx >= list.size()) {
        return {};
    }
    return list.at(idx).toMap();
}

bool GreeterAppController::hasCurrentAccount() const
{
    return entryMode() == QLatin1String("list") && currentUserIndex() >= 0;
}

QString GreeterAppController::entryMode() const
{
    return m_shotMode ? m_shotState.entryMode : m_model.entryMode();
}

QString GreeterAppController::typedName() const
{
    return m_typedName;
}

QString GreeterAppController::page() const
{
    return m_page;
}

QString GreeterAppController::phase() const
{
    return m_shotMode ? m_shotState.phase : m_model.phase();
}

QString GreeterAppController::promptText() const
{
    return m_shotMode ? m_shotState.promptText : m_model.promptText();
}

bool GreeterAppController::promptSecret() const
{
    return m_shotMode ? m_shotState.promptSecret : m_model.promptSecret();
}

QVariantList GreeterAppController::completedPrompts() const
{
    return m_shotMode ? m_shotState.completedPrompts : m_model.completedPrompts();
}

QString GreeterAppController::message() const
{
    return m_shotMode ? m_shotState.message : m_model.message();
}

QString GreeterAppController::messageKind() const
{
    return m_shotMode ? m_shotState.messageKind : m_model.messageKind();
}

int GreeterAppController::attemptsLeft() const noexcept
{
    return m_attemptsLeft;
}

int GreeterAppController::lockedFor() const noexcept
{
    return m_lockedFor;
}

bool GreeterAppController::capsLock() const
{
    return m_shotMode ? m_shotState.capsLock : m_model.capsLock();
}

QString GreeterAppController::draft() const
{
    return m_draft;
}

QVariantList GreeterAppController::sessions() const
{
    return m_shotMode ? m_shotState.sessions : m_model.sessions();
}

QString GreeterAppController::currentSessionId() const
{
    if (m_shotMode) {
        if (m_shotState.currentSessionIndex >= 0 && m_shotState.currentSessionIndex < m_shotState.sessions.size()) {
            return m_shotState.sessions.at(m_shotState.currentSessionIndex)
                .toMap()
                .value(QStringLiteral("id"))
                .toString();
        }
        return {};
    }
    return m_model.currentSessionId();
}

int GreeterAppController::currentSessionIndex() const
{
    if (m_shotMode) {
        return m_shotState.currentSessionIndex;
    }
    const QString id = m_model.currentSessionId();
    const QVariantList list = m_model.sessions();
    for (int i = 0; i < list.size(); ++i) {
        if (list.at(i).toMap().value(QStringLiteral("id")).toString() == id) {
            return i;
        }
    }
    return 0;
}

QVariantList GreeterAppController::keyboards() const
{
    if (m_shotMode) {
        return m_shotState.keyboards.isEmpty() ? defaultKeyboards() : m_shotState.keyboards;
    }
    const QVariantList list = m_model.keyboards();
    return list.isEmpty() ? defaultKeyboards() : list;
}

int GreeterAppController::currentKeyboardIndex() const
{
    return m_shotMode ? m_shotState.currentKeyboardIndex : m_model.currentKeyboardIndex();
}

bool GreeterAppController::largeText() const
{
    return m_shotMode ? m_shotState.largeText : m_model.largeText();
}

bool GreeterAppController::highContrast() const
{
    return m_shotMode ? m_shotState.highContrast : m_model.highContrast();
}

bool GreeterAppController::screenReader() const
{
    return m_shotMode ? m_shotState.screenReader : m_model.screenReader();
}

bool GreeterAppController::screenKeyboard() const
{
    return m_shotMode ? m_shotState.screenKeyboard : m_model.screenKeyboard();
}

bool GreeterAppController::reducedMotion() const
{
    return m_shotMode ? m_shotState.reducedMotion : m_model.reducedMotion();
}

QString GreeterAppController::stage() const
{
    return m_shotMode ? m_shotState.stage : m_model.stage();
}

QString GreeterAppController::activeLayoutId() const
{
    return m_shotMode ? m_shotState.layoutId : m_model.activeLayoutId();
}

QString GreeterAppController::failedModName() const
{
    return m_shotMode ? m_shotState.failedModName : m_model.failedModName();
}

QString GreeterAppController::failedModError() const
{
    return m_shotMode ? m_shotState.failedModError : m_model.failedModError();
}

bool GreeterAppController::failed() const
{
    return activeLayoutId() == QLatin1String("fallback") || !failedModName().isEmpty();
}

bool GreeterAppController::animated() const noexcept
{
    return m_animated;
}

bool GreeterAppController::captureMode() const noexcept
{
    return m_captureMode;
}

QString GreeterAppController::activeLookPath() const
{
    return m_shotMode ? QString() : m_model.activeLookPath();
}

bool GreeterAppController::accountLooks() const
{
    return m_model.accountLooks();
}

QUrl GreeterAppController::wallpaperSource() const
{
    return m_wallpaperSource;
}

QVariantMap GreeterAppController::paletteRoles() const
{
    return m_paletteRoles;
}

double GreeterAppController::backdropLuminance() const noexcept
{
    return m_backdropLuminance;
}

double GreeterAppController::backdropLuminanceLow() const noexcept
{
    return m_backdropLuminanceLow;
}

double GreeterAppController::backdropLuminanceHigh() const noexcept
{
    return m_backdropLuminanceHigh;
}

PhosphorServiceSession::SessionHost* GreeterAppController::sessionHost() const noexcept
{
    return m_sessionHost.get();
}

bool GreeterAppController::hasBattery() const noexcept
{
    return m_hasBattery;
}

int GreeterAppController::batteryPercentage() const noexcept
{
    return m_batteryPercentage;
}

bool GreeterAppController::batteryCharging() const noexcept
{
    return m_batteryCharging;
}

bool GreeterAppController::hasNetwork() const noexcept
{
    return m_hasNetwork;
}

bool GreeterAppController::networkOnline() const noexcept
{
    return m_networkOnline;
}

QString GreeterAppController::activeOutputName() const
{
    return m_activeOutputName;
}

QString GreeterAppController::openPanel() const
{
    return m_openPanel;
}

QString GreeterAppController::activeInputField() const
{
    return m_activeInputField;
}

QString GreeterAppController::activeShaderPackId() const
{
    return m_shotMode ? QString() : m_model.activeShaderPackId();
}

QStringList GreeterAppController::availableShaderPacks() const
{
    return m_shotMode ? QStringList{} : m_model.availableShaderPacks();
}

QStringList GreeterAppController::shaderPackErrors() const
{
    return m_shotMode ? QStringList{} : m_model.shaderPackErrors();
}

QVariantList GreeterAppController::shaderDecorationChain() const
{
    if (m_shotMode || failed() || highContrast()) {
        return {};
    }
    const QString packId = m_model.activeShaderPackId();
    if (packId.isEmpty()) {
        return {};
    }

    auto roleColor = [this](QLatin1String key, const QColor& fallback) {
        const QColor c(m_paletteRoles.value(key).toString());
        return c.isValid() ? c : fallback;
    };
    const PhosphorSurfaceShaders::SurfaceThemeColors theme{
        roleColor(QLatin1String("primary"), QColor(0x3b, 0x82, 0xf6)),
        roleColor(QLatin1String("outline"), QColor(0x33, 0x41, 0x55)),
        roleColor(QLatin1String("surface"), QColor(0x0b, 0x10, 0x20)),
        roleColor(QLatin1String("on_surface"), QColor(0xe6, 0xed, 0xff)),
    };
    const QVariantMap stageMap = m_model.shaderPackCatalog().composeStageMap(packId, theme);
    if (stageMap.isEmpty()) {
        return {};
    }
    return QVariantList{stageMap};
}

double GreeterAppController::shaderOuterPadding() const
{
    if (m_shotMode || failed() || highContrast()) {
        return 0.0;
    }
    const QString packId = m_model.activeShaderPackId();
    if (packId.isEmpty()) {
        return 0.0;
    }
    return m_model.shaderPackCatalog().outerPadding(packId);
}

void GreeterAppController::setTypedName(const QString& name)
{
    if (m_typedName == name) {
        return;
    }
    m_typedName = name;
    Q_EMIT typedNameChanged();
    if (m_shotMode) {
        Q_EMIT currentUserChanged();
    }
}

void GreeterAppController::setPage(const QString& page)
{
    if (m_page == page) {
        return;
    }
    m_page = page;
    Q_EMIT pageChanged();
}

void GreeterAppController::setCapsLock(bool enabled)
{
    if (m_shotMode) {
        if (m_shotState.capsLock == enabled) {
            return;
        }
        m_shotState.capsLock = enabled;
        Q_EMIT capsLockChanged();
        return;
    }
    m_model.setCapsLock(enabled);
}

void GreeterAppController::setDraft(const QString& draft)
{
    if (m_draft == draft) {
        return;
    }
    LanthornCore::wipeString(m_draft);
    // Deep-copy into a detached buffer so wipeString() zeroes our private copy.
    m_draft = draft.isEmpty() ? QString() : QString(draft.constData(), draft.size());
    Q_EMIT draftChanged();

    if (!m_draft.isEmpty()) {
        if (m_shotMode) {
            if (m_shotState.phase == QLatin1String("error")) {
                m_shotState.phase = QStringLiteral("idle");
                Q_EMIT phaseChanged();
            }
        } else {
            m_model.clearErrorOnEdit();
        }
    }
}

void GreeterAppController::setLargeText(bool enabled)
{
    if (m_shotMode) {
        if (m_shotState.largeText == enabled) {
            return;
        }
        m_shotState.largeText = enabled;
        Q_EMIT accessibilityChanged();
        return;
    }
    m_model.setLargeText(enabled);
}

void GreeterAppController::setHighContrast(bool enabled)
{
    if (m_shotMode) {
        if (m_shotState.highContrast == enabled) {
            return;
        }
        m_shotState.highContrast = enabled;
        m_lastHighContrast = enabled;
        Q_EMIT accessibilityChanged();
        Q_EMIT shaderPackChanged();
        return;
    }
    m_model.setHighContrast(enabled);
}

void GreeterAppController::setScreenReader(bool enabled)
{
    if (m_shotMode) {
        if (m_shotState.screenReader == enabled) {
            return;
        }
        m_shotState.screenReader = enabled;
        Q_EMIT accessibilityChanged();
        return;
    }
    m_model.setScreenReader(enabled);
}

void GreeterAppController::setScreenKeyboard(bool enabled)
{
    if (m_shotMode) {
        if (m_shotState.screenKeyboard == enabled) {
            return;
        }
        m_shotState.screenKeyboard = enabled;
        Q_EMIT accessibilityChanged();
        return;
    }
    m_model.setScreenKeyboard(enabled);
}

void GreeterAppController::setReducedMotion(bool enabled)
{
    if (m_shotMode) {
        if (m_shotState.reducedMotion == enabled) {
            return;
        }
        m_shotState.reducedMotion = enabled;
        Q_EMIT accessibilityChanged();
        return;
    }
    m_model.setReducedMotion(enabled);
}

void GreeterAppController::setStage(const QString& stage)
{
    if (m_shotMode) {
        if (m_shotState.stage == stage) {
            return;
        }
        m_shotState.stage = stage;
        Q_EMIT stageChanged();
    }
}

void GreeterAppController::setAnimated(bool animated)
{
    if (m_animated == animated) {
        return;
    }
    m_animated = animated;
    Q_EMIT animatedChanged();
}

void GreeterAppController::setCaptureMode(bool captureMode)
{
    if (m_captureMode == captureMode) {
        return;
    }
    m_captureMode = captureMode;
    Q_EMIT captureModeChanged();
}

void GreeterAppController::setActiveOutputName(const QString& outputName)
{
    if (m_activeOutputName == outputName) {
        return;
    }
    closePanel();
    m_activeOutputName = outputName;
    Q_EMIT activeOutputNameChanged();
}

void GreeterAppController::setOpenPanel(const QString& panelId)
{
    if (m_openPanel == panelId) {
        return;
    }
    m_openPanel = panelId;
    Q_EMIT openPanelChanged();
}

void GreeterAppController::setActiveInputField(const QString& fieldName)
{
    const QString normalized =
        (fieldName == QLatin1String("username") || fieldName == QLatin1String("draft")) ? fieldName : QString();
    if (m_activeInputField == normalized) {
        return;
    }
    m_activeInputField = normalized;
    Q_EMIT activeInputFieldChanged();
}

void GreeterAppController::selectUserByIndex(int index)
{
    if (phase() == QLatin1String("checking") || phase() == QLatin1String("open")) {
        return;
    }
    const QVariantList list = users();
    if (index < 0 || index >= list.size()) {
        return;
    }
    if (m_shotMode) {
        const bool entryChanged = (m_shotState.entryMode != QLatin1String("list"));
        const bool userChanged = (m_shotState.currentUserIndex != index);
        m_shotState.entryMode = QStringLiteral("list");
        m_shotState.currentUserIndex = index;
        setPage(QStringLiteral("main"));
        setActiveInputField(QStringLiteral("draft"));
        wipeDraft();
        if (entryChanged) {
            Q_EMIT entryModeChanged();
        }
        if (entryChanged || userChanged) {
            Q_EMIT currentUserChanged();
        }
        return;
    }
    const QString username = list.at(index).toMap().value(QStringLiteral("username")).toString();
    selectUser(username);
}

void GreeterAppController::selectUser(const QString& username)
{
    if (phase() == QLatin1String("checking") || phase() == QLatin1String("open")) {
        return;
    }
    setPage(QStringLiteral("main"));
    setActiveInputField(QStringLiteral("draft"));
    wipeDraft();
    wipePendingManualResponse();
    if (m_shotMode) {
        const QVariantList list = m_shotState.users;
        for (int i = 0; i < list.size(); ++i) {
            if (list.at(i).toMap().value(QStringLiteral("username")).toString() == username) {
                const bool entryChanged = (m_shotState.entryMode != QLatin1String("list"));
                const bool userChanged = (m_shotState.currentUserIndex != i);
                m_shotState.entryMode = QStringLiteral("list");
                m_shotState.currentUserIndex = i;
                if (entryChanged) {
                    Q_EMIT entryModeChanged();
                }
                if (entryChanged || userChanged) {
                    Q_EMIT currentUserChanged();
                }
                return;
            }
        }
        return;
    }
    m_model.selectUser(username);
}

void GreeterAppController::askManualName()
{
    if (phase() == QLatin1String("checking") || phase() == QLatin1String("open")) {
        return;
    }
    setPage(QStringLiteral("main"));
    setActiveInputField(QStringLiteral("username"));
    setTypedName(QString());
    wipeDraft();
    wipePendingManualResponse();
    if (m_shotMode) {
        if (m_shotState.entryMode != QLatin1String("name")) {
            m_shotState.entryMode = QStringLiteral("name");
            Q_EMIT entryModeChanged();
            Q_EMIT currentUserChanged();
        }
        return;
    }
    m_model.enterManualName();
}

void GreeterAppController::submitUsername(const QString& username)
{
    const QString trimmed = username.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }
    setTypedName(trimmed);
    setActiveInputField(QStringLiteral("draft"));
    wipePendingManualResponse();
    if (m_shotMode) {
        return;
    }
    m_model.submitUsername(trimmed);
}

bool GreeterAppController::shouldEditUsername() const
{
    if (entryMode() != QLatin1String("name")) {
        return false;
    }
    if (m_activeInputField == QLatin1String("draft")) {
        return false;
    }
    if (m_activeInputField == QLatin1String("username")) {
        return true;
    }
    if (m_shotMode) {
        return true;
    }
    return m_model.currentUsername().isEmpty() || m_model.currentUsername() != m_typedName.trimmed();
}

void GreeterAppController::appendKeyText(const QString& text)
{
    if (text.isEmpty() || m_page == QLatin1String("all")) {
        return;
    }
    const QString currentPhase = phase();
    if (currentPhase == QLatin1String("checking") || currentPhase == QLatin1String("open")
        || currentPhase == QLatin1String("locked")) {
        return;
    }
    if (m_activeInputField == QLatin1String("username") && entryMode() != QLatin1String("name")) {
        const QString initialName = currentUsername();
        askManualName();
        setTypedName(initialName + text);
        return;
    }
    if (shouldEditUsername()) {
        setTypedName(m_typedName + text);
        return;
    }
    QString next;
    next.reserve(m_draft.size() + text.size());
    next.append(m_draft);
    next.append(text);
    setDraft(next);
    LanthornCore::wipeString(next);
}

void GreeterAppController::backspaceInput()
{
    if (m_page == QLatin1String("all")) {
        return;
    }
    const QString currentPhase = phase();
    if (currentPhase == QLatin1String("checking") || currentPhase == QLatin1String("open")
        || currentPhase == QLatin1String("locked")) {
        return;
    }
    auto chopLastChar = [](const QString& value) -> QString {
        if (value.isEmpty()) {
            return {};
        }
        qsizetype removeCount = 1;
        if (value.size() >= 2 && value.at(value.size() - 1).isLowSurrogate()
            && value.at(value.size() - 2).isHighSurrogate()) {
            removeCount = 2;
        }
        const qsizetype keep = value.size() - removeCount;
        return keep > 0 ? QString(value.constData(), keep) : QString();
    };
    if (m_activeInputField == QLatin1String("username") && entryMode() != QLatin1String("name")) {
        const QString initialName = currentUsername();
        askManualName();
        if (!initialName.isEmpty()) {
            setTypedName(chopLastChar(initialName));
        }
        return;
    }
    if (shouldEditUsername()) {
        if (!m_typedName.isEmpty()) {
            setTypedName(chopLastChar(m_typedName));
        }
        return;
    }
    if (!m_draft.isEmpty()) {
        QString shortened = chopLastChar(m_draft);
        setDraft(shortened);
        LanthornCore::wipeString(shortened);
    }
}

void GreeterAppController::clearInput()
{
    if (m_page == QLatin1String("all")) {
        return;
    }
    const QString currentPhase = phase();
    if (currentPhase == QLatin1String("checking") || currentPhase == QLatin1String("open")
        || currentPhase == QLatin1String("locked")) {
        return;
    }
    if (m_activeInputField == QLatin1String("username") && entryMode() != QLatin1String("name")) {
        askManualName();
        return;
    }
    if (shouldEditUsername()) {
        setTypedName(QString());
        return;
    }
    wipeDraft();
}

void GreeterAppController::submit()
{
    if (m_page == QLatin1String("all")) {
        return;
    }
    const QString currentPhase = phase();
    if (currentPhase == QLatin1String("checking") || currentPhase == QLatin1String("open")
        || currentPhase == QLatin1String("locked")) {
        return;
    }
    if (m_shotMode) {
        return;
    }

    if (entryMode() == QLatin1String("name")) {
        const QString name = m_typedName.trimmed();
        if (name.isEmpty()) {
            return;
        }
        if (m_model.currentUsername() != name) {
            if (!m_draft.isEmpty()) {
                m_pendingManualResponse = QString(m_draft.constData(), m_draft.size());
                wipeDraft();
            }
            setActiveInputField(QStringLiteral("draft"));
            m_model.submitUsername(name);
            if (m_model.phase() != QLatin1String("checking")) {
                wipePendingManualResponse();
            }
            return;
        }
    }

    QString response = m_draft.isEmpty() ? QString() : QString(m_draft.constData(), m_draft.size());
    wipeDraft();
    m_model.submitResponse(std::move(response));
    LanthornCore::wipeString(response);
}

void GreeterAppController::cancelAuth()
{
    wipeDraft();
    wipePendingManualResponse();
    if (m_shotMode) {
        return;
    }
    m_model.cancelAuth();
}

void GreeterAppController::selectSessionByIndex(int index)
{
    const QVariantList list = sessions();
    if (index < 0 || index >= list.size()) {
        return;
    }
    if (m_shotMode) {
        if (m_shotState.currentSessionIndex == index) {
            return;
        }
        m_shotState.currentSessionIndex = index;
        Q_EMIT currentSessionChanged();
        return;
    }
    const QString id = list.at(index).toMap().value(QStringLiteral("id")).toString();
    m_model.selectSession(id);
}

void GreeterAppController::selectSession(const QString& sessionId)
{
    if (m_shotMode) {
        const QVariantList list = m_shotState.sessions;
        for (int i = 0; i < list.size(); ++i) {
            if (list.at(i).toMap().value(QStringLiteral("id")).toString() == sessionId) {
                selectSessionByIndex(i);
                return;
            }
        }
        return;
    }
    m_model.selectSession(sessionId);
}

void GreeterAppController::selectKeyboard(int index)
{
    const QVariantList list = keyboards();
    if (index < 0 || index >= list.size()) {
        return;
    }
    if (m_shotMode) {
        if (m_shotState.currentKeyboardIndex == index) {
            return;
        }
        m_shotState.currentKeyboardIndex = index;
        Q_EMIT currentKeyboardIndexChanged();
        return;
    }
    if (m_kioskBridge.connected()) {
        // Wait for Phosphor IPC reply/event to update m_model via syncKeyboardsFromBridge().
        m_kioskBridge.setLayoutGroup(index);
        return;
    }
    m_model.selectKeyboard(index);
}

void GreeterAppController::togglePanel(const QString& id)
{
    setOpenPanel(m_openPanel == id ? QString() : id);
}

void GreeterAppController::closePanel()
{
    setOpenPanel(QString());
}

void GreeterAppController::requestPowerAction(const QString& actionId)
{
    closePanel();
    if (!m_sessionHost || m_shotMode) {
        return;
    }
    if (actionId == QLatin1String("suspend")) {
        m_sessionHost->suspend();
    } else if (actionId == QLatin1String("hibernate")) {
        m_sessionHost->hibernate();
    } else if (actionId == QLatin1String("reboot")) {
        m_sessionHost->reboot();
    } else if (actionId == QLatin1String("poweroff")) {
        m_sessionHost->powerOff();
    }
}

void GreeterAppController::reportModLoadFailure(const QString& modName, const QString& reason)
{
    closePanel();
    if (m_shotMode) {
        m_shotState.failedModName = modName.isEmpty() ? m_shotState.layoutId : modName;
        m_shotState.failedModError = reason;
        m_shotState.layoutId = QStringLiteral("fallback");
        Q_EMIT activeLayoutChanged();
        Q_EMIT failedModChanged();
        Q_EMIT shaderPackChanged();
        return;
    }
    m_model.reportModLoadFailure(modName, reason);
}

void GreeterAppController::recordShaderPackError(const QString& reason)
{
    if (m_shotMode || reason.isEmpty()) {
        return;
    }
    qCWarning(lcGreeterApp) << "Shader pack diagnostic:" << reason;
    m_model.recordShaderPackError(reason);
}

QString GreeterAppController::resolvedLayoutId(int width, int height) const
{
    if (failed()) {
        return QStringLiteral("fallback");
    }
    const QSize size = (width > 0 && height > 0) ? QSize(width, height) : QSize{};
    return m_model.registry().resolveLayoutForSize(activeLayoutId(), size);
}

QUrl GreeterAppController::resolveLayoutSource(const QString& layoutId, int width, int height) const
{
    const QSize size = (width > 0 && height > 0) ? QSize(width, height) : QSize{};
    const QString resolvedId =
        failed() ? QStringLiteral("fallback") : m_model.registry().resolveLayoutForSize(layoutId, size);
    const auto entry = m_model.registry().layout(resolvedId);
    if (!entry) {
        return QUrl(QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/layouts/Fallback.qml"));
    }
    return QUrl(entry->qmlSource);
}

QString GreeterAppController::layoutName(const QString& layoutId) const
{
    if (const auto entry = m_model.registry().layout(layoutId); entry && !entry->name.isEmpty()) {
        return entry->name;
    }
    return layoutId;
}

bool GreeterAppController::layoutIsBare(const QString& layoutId) const
{
    if (const auto entry = m_model.registry().layout(layoutId)) {
        return entry->bare;
    }
    return false;
}

QUrl GreeterAppController::widgetSource(const QString& widgetId) const
{
    if (widgetId.isEmpty()) {
        return {};
    }
    const auto entry = m_model.registry().widget(widgetId);
    if (!entry) {
        return {};
    }
    return QUrl(entry->qmlSource);
}

double GreeterAppController::computeWash(const QColor& ground, const QColor& ink, const QColor& accent, bool plates,
                                         double lumLow, double lumHigh) const
{
    constexpr double kLeast = 0.5;
    if (!std::isfinite(lumLow) || !std::isfinite(lumHigh) || lumLow < 0.0 || lumHigh < 0.0) {
        return kLeast;
    }
    const std::array<QColor, 2> extremes{
        grayFromLuminance(lumLow),
        grayFromLuminance(lumHigh),
    };
    for (int step = 0; step < 9; ++step) {
        const double part = kLeast + 0.05 * static_cast<double>(step);
        bool allPass = true;
        for (const QColor& sample : extremes) {
            const QColor under = mixColors(sample, ground, part);
            if (PhosphorTheme::ShellPalette::contrast(ink, under) < 4.5
                || PhosphorTheme::ShellPalette::contrast(accent, under) < 3.0) {
                allPass = false;
                break;
            }
            if (plates) {
                const QColor inkPlate = mixColors(under, ink, 0.16);
                const QColor accentPlate = mixColors(under, accent, 0.16);
                if (PhosphorTheme::ShellPalette::contrast(ink, inkPlate) < 4.5
                    || PhosphorTheme::ShellPalette::contrast(accent, accentPlate) < 3.0) {
                    allPass = false;
                    break;
                }
            }
        }
        if (allPass) {
            return part;
        }
    }
    return 0.95;
}

double GreeterAppController::washedLuminance(double luminance, const QColor& ground, double part) const
{
    if (!std::isfinite(luminance) || !std::isfinite(part) || luminance < 0.0) {
        return -1.0;
    }
    const QColor under = mixColors(grayFromLuminance(luminance), ground, part);
    return PhosphorTheme::ShellPalette::contrast(under, QColor(0, 0, 0)) * 0.05 - 0.05;
}

void GreeterAppController::refreshClock()
{
    if (m_shotMode) {
        return;
    }
    const QDateTime next = QDateTime::currentDateTime();
    if (m_now == next) {
        return;
    }
    m_now = next;
    Q_EMIT nowChanged();
}

void GreeterAppController::bindDisplayDevice()
{
    PhosphorServiceUPower::UPowerDevice* next = m_upowerHost ? m_upowerHost->displayDevice() : nullptr;
    if (m_displayDevice == next) {
        return;
    }
    if (m_displayDevice) {
        disconnect(m_displayDevice, nullptr, this, nullptr);
    }
    m_displayDevice = next;
    if (m_displayDevice) {
        connect(m_displayDevice, &PhosphorServiceUPower::UPowerDevice::percentageChanged, this,
                &GreeterAppController::refreshPowerStatus);
        connect(m_displayDevice, &PhosphorServiceUPower::UPowerDevice::stateChanged, this,
                &GreeterAppController::refreshPowerStatus);
        connect(m_displayDevice, &PhosphorServiceUPower::UPowerDevice::typeChanged, this,
                &GreeterAppController::refreshPowerStatus);
        connect(m_displayDevice, &PhosphorServiceUPower::UPowerDevice::isPresentChanged, this,
                &GreeterAppController::refreshPowerStatus);
        connect(m_displayDevice, &PhosphorServiceUPower::UPowerDevice::isLaptopBatteryChanged, this,
                &GreeterAppController::refreshPowerStatus);
    }
}

void GreeterAppController::refreshPowerStatus()
{
    if (m_shotMode || !m_upowerHost) {
        return;
    }
    bool hasBat = false;
    int pct = 0;
    bool charging = false;
    if (auto* dev = m_upowerHost->displayDevice(); dev && dev->isPresent()) {
        if (dev->type() == PhosphorServiceUPower::UPowerDevice::Battery || dev->isLaptopBattery()) {
            hasBat = true;
            pct = static_cast<int>(std::lround(std::clamp(dev->percentage(), 0.0, 100.0)));
            charging = (dev->state() == PhosphorServiceUPower::UPowerDevice::Charging
                        || dev->state() == PhosphorServiceUPower::UPowerDevice::FullyCharged);
        }
    }
    if (hasBat != m_hasBattery || pct != m_batteryPercentage || charging != m_batteryCharging) {
        m_hasBattery = hasBat;
        m_batteryPercentage = pct;
        m_batteryCharging = charging;
        Q_EMIT statusChanged();
    }
}

void GreeterAppController::refreshNetworkStatus()
{
    if (m_shotMode || !m_networkHost) {
        return;
    }
    const bool avail = m_networkHost->available();
    const auto conn = m_networkHost->connectivity();
    const bool online = avail && m_networkHost->networkingEnabled()
        && (conn == PhosphorServiceNetwork::NetworkHost::Full || conn == PhosphorServiceNetwork::NetworkHost::Limited
            || conn == PhosphorServiceNetwork::NetworkHost::Portal
            || (conn == PhosphorServiceNetwork::NetworkHost::UnknownConnectivity
                && !m_networkHost->primaryConnectionType().isEmpty()));
    if (avail != m_hasNetwork || online != m_networkOnline) {
        m_hasNetwork = avail;
        m_networkOnline = online;
        Q_EMIT statusChanged();
    }
}

void GreeterAppController::loadLookFromPath(const QString& lookPath)
{
    if (m_hasLoadedLook && m_loadedLookPath == lookPath) {
        return;
    }
    m_loadedLookPath = lookPath;
    m_hasLoadedLook = true;

    if (lookPath.isEmpty()) {
        clearLook();
        return;
    }

    QUrl nextWallpaper;
    QVariantMap nextRoles;
    double nextLum = -1.0;
    double nextLumLow = -1.0;
    double nextLumHigh = -1.0;

    QString wallpaperFile;

    // Vet directly via PathSafety without pre-checking with QFileInfo::isDir()/isFile().
    if (const auto vettedDir = LanthornCore::vetSystemDirectory(lookPath, m_pathPolicy); vettedDir) {
        // Check optional appearance.json inside the vetted look directory.
        if (const auto appearancePath =
                LanthornCore::resolveContainmentPath(*vettedDir, QStringLiteral("appearance.json"), m_pathPolicy);
            appearancePath) {
            if (const auto vettedAppearance = LanthornCore::vetSystemFile(*appearancePath, m_pathPolicy);
                vettedAppearance) {
                PhosphorTheme::AppearanceStore store(*vettedAppearance);
                if (!store.neverRead() && !store.unreadable()) {
                    nextRoles = store.roles();
                    const QString primaryWp = store.primaryWallpaper();
                    if (!primaryWp.isEmpty()) {
                        const QFileInfo wpInfo(primaryWp);
                        if (wpInfo.isRelative()) {
                            if (const auto relWp =
                                    LanthornCore::resolveContainmentPath(*vettedDir, primaryWp, m_pathPolicy);
                                relWp) {
                                if (const auto vettedWp = LanthornCore::vetSystemFile(*relWp, m_pathPolicy)) {
                                    wallpaperFile = *vettedWp;
                                }
                            }
                        } else if (const auto vettedWp = LanthornCore::vetSystemFile(primaryWp, m_pathPolicy)) {
                            wallpaperFile = *vettedWp;
                        }
                    }
                }
            }
        }
        // Fallback: probe standard wallpaper filenames directly inside the look directory.
        if (wallpaperFile.isEmpty()) {
            static constexpr std::array<QLatin1String, 4> kNames{
                QLatin1String("wallpaper.png"),
                QLatin1String("wallpaper.jpg"),
                QLatin1String("wallpaper.jpeg"),
                QLatin1String("wallpaper.webp"),
            };
            for (const QLatin1String name : kNames) {
                if (const auto candidate = LanthornCore::resolveContainmentPath(*vettedDir, name, m_pathPolicy);
                    candidate) {
                    if (const auto vettedWp = LanthornCore::vetSystemFile(*candidate, m_pathPolicy)) {
                        wallpaperFile = *vettedWp;
                        break;
                    }
                }
            }
        }
    } else if (const auto vettedFile = LanthornCore::vetSystemFile(lookPath, m_pathPolicy); vettedFile) {
        wallpaperFile = *vettedFile;
    }

    if (!wallpaperFile.isEmpty()) {
        QImageReader reader(wallpaperFile);
        reader.setAutoTransform(true);
        const QSize imgSize = reader.size();
        if (imgSize.isValid()
            && (imgSize.width() > kWallpaperMeasureMaxEdge || imgSize.height() > kWallpaperMeasureMaxEdge)) {
            reader.setScaledSize(imgSize.scaled(kWallpaperMeasureMaxEdge, kWallpaperMeasureMaxEdge, Qt::KeepAspectRatio)
                                     .expandedTo(QSize(1, 1)));
        }
        const QImage img = reader.read();
        if (!img.isNull()) {
            const PhosphorTheme::WallpaperScheme::Traits traits = PhosphorTheme::WallpaperScheme::measure(img);
            nextWallpaper = QUrl::fromLocalFile(wallpaperFile);
            nextLum = traits.luminance;
            nextLumLow = traits.luminanceLow;
            nextLumHigh = traits.luminanceHigh;
        }
    }

    if (m_wallpaperSource != nextWallpaper || m_paletteRoles != nextRoles || m_backdropLuminance != nextLum
        || m_backdropLuminanceLow != nextLumLow || m_backdropLuminanceHigh != nextLumHigh) {
        m_wallpaperSource = nextWallpaper;
        m_paletteRoles = std::move(nextRoles);
        m_backdropLuminance = nextLum;
        m_backdropLuminanceLow = nextLumLow;
        m_backdropLuminanceHigh = nextLumHigh;
        Q_EMIT lookChanged();
        Q_EMIT shaderPackChanged();
    }
}

void GreeterAppController::clearLook()
{
    m_loadedLookPath.clear();
    m_hasLoadedLook = true;
    if (m_wallpaperSource.isEmpty() && m_paletteRoles.isEmpty() && m_backdropLuminance < 0.0
        && m_backdropLuminanceLow < 0.0 && m_backdropLuminanceHigh < 0.0) {
        return;
    }
    m_wallpaperSource.clear();
    m_paletteRoles.clear();
    m_backdropLuminance = -1.0;
    m_backdropLuminanceLow = -1.0;
    m_backdropLuminanceHigh = -1.0;
    Q_EMIT lookChanged();
    Q_EMIT shaderPackChanged();
}

void GreeterAppController::wipeDraft()
{
    if (!m_draft.isEmpty()) {
        LanthornCore::wipeString(m_draft);
        Q_EMIT draftChanged();
    }
    // A field with no text can still have the old one in its Undo history or in the composition of an input method.
    Q_EMIT draftWiped();
}

void GreeterAppController::wipePendingManualResponse()
{
    if (m_pendingManualResponse.has_value()) {
        LanthornCore::wipeString(*m_pendingManualResponse);
        m_pendingManualResponse.reset();
    }
}

void GreeterAppController::syncKeyboardsFromBridge()
{
    if (m_shotMode) {
        return;
    }
    const QVariantList bridgeKeyboards = m_kioskBridge.keyboards();
    if (!bridgeKeyboards.isEmpty()) {
        m_model.setKeyboards(bridgeKeyboards);
        m_model.selectKeyboard(m_kioskBridge.currentKeyboardIndex());
    }
}

void GreeterAppController::forwardReducedMotionIfChanged()
{
    if (!m_kioskBridgeEnabled || m_shotMode) {
        return;
    }
    const bool reduced = m_model.reducedMotion();
    if (m_lastForwardedReducedMotion.has_value() && *m_lastForwardedReducedMotion == reduced) {
        return;
    }
    m_lastForwardedReducedMotion = reduced;
    m_kioskBridge.setReducedMotion(reduced);
}

void GreeterAppController::scheduleHandoffCompletion()
{
    if (m_shotMode) {
        return;
    }
    const int delayMs = (!m_animated || reducedMotion()) ? 0 : kHandoffAnimationMs;
    m_handoffTimer.start(delayMs);
}

} // namespace LanthornApp
