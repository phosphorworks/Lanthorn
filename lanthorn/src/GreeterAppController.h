// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "PhosphorKioskBridge.h"

#include <LanthornCore/GreeterConfig.h>
#include <LanthornCore/GreeterModel.h>
#include <LanthornCore/PathSafety.h>

#include <PhosphorServiceNetwork/NetworkHost.h>
#include <PhosphorServiceSession/SessionHost.h>
#include <PhosphorServiceUPower/UPowerDevice.h>
#include <PhosphorServiceUPower/UPowerHost.h>
#include <PhosphorShell/SystemClock.h>

#include <QColor>
#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

#include <memory>
#include <optional>

namespace LanthornApp {

/// Deterministic visual state override used by `ShotController` and UI tests.
struct ShotState
{
    QDateTime now;
    QString host;
    QVariantList users;
    int currentUserIndex = 0;
    QString entryMode = QStringLiteral("list");
    QString typedName;
    QString phase = QStringLiteral("idle");
    QString promptText = QStringLiteral("Password");
    bool promptSecret = true;
    QVariantList completedPrompts;
    QString message;
    QString messageKind = QStringLiteral("info");
    int attemptsLeft = -1;
    int lockedFor = 0;
    bool capsLock = false;
    QString draft;
    QVariantList sessions;
    int currentSessionIndex = 0;
    QVariantList keyboards;
    int currentKeyboardIndex = 0;
    bool largeText = false;
    bool highContrast = false;
    bool screenReader = false;
    bool screenKeyboard = false;
    bool reducedMotion = false;
    bool hasBattery = true;
    int batteryPercentage = 82;
    bool batteryCharging = false;
    bool hasNetwork = true;
    bool networkOnline = true;
    QString stage = QStringLiteral("greeter");
    QString layoutId = QStringLiteral("centered");
    QString failedModName;
    QString failedModError;
    QString activeOutputName;
    QUrl wallpaperSource;
    QVariantMap paletteRoles;
    double backdropLuminance = -1.0;
    double backdropLuminanceLow = -1.0;
    double backdropLuminanceHigh = -1.0;
    bool animated = false;
    bool captureMode = true;
};

/// Application-layer QML facade composing `LanthornCore::GreeterModel` with
/// Phosphor kiosk IPC, logind session power controls, UPower battery readout,
/// NetworkManager status, wall clock, look/palette loading, and wash math.
class GreeterAppController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("GreeterAppController is provided by the Lanthorn host")

    // System / wall clock
    Q_PROPERTY(QDateTime now READ now NOTIFY nowChanged)
    Q_PROPERTY(QString host READ host NOTIFY hostChanged)

    // Accounts
    Q_PROPERTY(QVariantList users READ users NOTIFY usersChanged)
    Q_PROPERTY(QString currentUsername READ currentUsername NOTIFY currentUserChanged)
    Q_PROPERTY(int currentUserIndex READ currentUserIndex NOTIFY currentUserChanged)
    Q_PROPERTY(QVariantMap currentAccount READ currentAccount NOTIFY currentUserChanged)
    Q_PROPERTY(bool hasCurrentAccount READ hasCurrentAccount NOTIFY currentUserChanged)
    Q_PROPERTY(QString entryMode READ entryMode NOTIFY entryModeChanged)
    Q_PROPERTY(QString typedName READ typedName WRITE setTypedName NOTIFY typedNameChanged)
    Q_PROPERTY(QString page READ page WRITE setPage NOTIFY pageChanged)

    // PAM authentication conversation
    Q_PROPERTY(QString phase READ phase NOTIFY phaseChanged)
    Q_PROPERTY(QString promptText READ promptText NOTIFY promptChanged)
    Q_PROPERTY(bool promptSecret READ promptSecret NOTIFY promptChanged)
    Q_PROPERTY(QVariantList completedPrompts READ completedPrompts NOTIFY completedPromptsChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(QString messageKind READ messageKind NOTIFY messageChanged)
    Q_PROPERTY(int attemptsLeft READ attemptsLeft NOTIFY authExtrasChanged)
    Q_PROPERTY(int lockedFor READ lockedFor NOTIFY authExtrasChanged)
    Q_PROPERTY(bool capsLock READ capsLock WRITE setCapsLock NOTIFY capsLockChanged)
    Q_PROPERTY(QString draft READ draft WRITE setDraft NOTIFY draftChanged)

    // Sessions & keyboards
    Q_PROPERTY(QVariantList sessions READ sessions NOTIFY sessionsChanged)
    Q_PROPERTY(QString currentSessionId READ currentSessionId NOTIFY currentSessionChanged)
    Q_PROPERTY(int currentSessionIndex READ currentSessionIndex NOTIFY currentSessionChanged)
    Q_PROPERTY(QVariantList keyboards READ keyboards NOTIFY keyboardsChanged)
    Q_PROPERTY(int currentKeyboardIndex READ currentKeyboardIndex NOTIFY currentKeyboardIndexChanged)

    // Accessibility
    Q_PROPERTY(bool largeText READ largeText WRITE setLargeText NOTIFY accessibilityChanged)
    Q_PROPERTY(bool highContrast READ highContrast WRITE setHighContrast NOTIFY accessibilityChanged)
    Q_PROPERTY(bool screenReader READ screenReader WRITE setScreenReader NOTIFY accessibilityChanged)
    Q_PROPERTY(bool screenKeyboard READ screenKeyboard WRITE setScreenKeyboard NOTIFY accessibilityChanged)
    Q_PROPERTY(bool reducedMotion READ reducedMotion WRITE setReducedMotion NOTIFY accessibilityChanged)

    // Layout, lifecycle & failure state
    Q_PROPERTY(QString stage READ stage WRITE setStage NOTIFY stageChanged)
    Q_PROPERTY(QString activeLayoutId READ activeLayoutId NOTIFY activeLayoutChanged)
    Q_PROPERTY(QString failedModName READ failedModName NOTIFY failedModChanged)
    Q_PROPERTY(QString failedModError READ failedModError NOTIFY failedModChanged)
    Q_PROPERTY(bool failed READ failed NOTIFY failedModChanged)
    Q_PROPERTY(bool animated READ animated WRITE setAnimated NOTIFY animatedChanged)
    Q_PROPERTY(bool captureMode READ captureMode WRITE setCaptureMode NOTIFY captureModeChanged)

    // Look, wallpaper & palette
    Q_PROPERTY(QString activeLookPath READ activeLookPath NOTIFY lookChanged)
    Q_PROPERTY(bool accountLooks READ accountLooks NOTIFY accountLooksChanged)
    Q_PROPERTY(QUrl wallpaperSource READ wallpaperSource NOTIFY lookChanged)
    Q_PROPERTY(QVariantMap paletteRoles READ paletteRoles NOTIFY lookChanged)
    Q_PROPERTY(double backdropLuminance READ backdropLuminance NOTIFY lookChanged)
    Q_PROPERTY(double backdropLuminanceLow READ backdropLuminanceLow NOTIFY lookChanged)
    Q_PROPERTY(double backdropLuminanceHigh READ backdropLuminanceHigh NOTIFY lookChanged)

    // Host services
    Q_PROPERTY(PhosphorServiceSession::SessionHost* sessionHost READ sessionHost NOTIFY sessionHostChanged)
    Q_PROPERTY(bool hasBattery READ hasBattery NOTIFY statusChanged)
    Q_PROPERTY(int batteryPercentage READ batteryPercentage NOTIFY statusChanged)
    Q_PROPERTY(bool batteryCharging READ batteryCharging NOTIFY statusChanged)
    Q_PROPERTY(bool hasNetwork READ hasNetwork NOTIFY statusChanged)
    Q_PROPERTY(bool networkOnline READ networkOnline NOTIFY statusChanged)

    // Multi-output & bar panel coordination
    Q_PROPERTY(QString activeOutputName READ activeOutputName WRITE setActiveOutputName NOTIFY activeOutputNameChanged)
    Q_PROPERTY(QString openPanel READ openPanel WRITE setOpenPanel NOTIFY openPanelChanged)
    Q_PROPERTY(QString activeInputField READ activeInputField WRITE setActiveInputField NOTIFY activeInputFieldChanged)

    // System surface shader packs
    Q_PROPERTY(QString activeShaderPackId READ activeShaderPackId NOTIFY shaderPackChanged)
    Q_PROPERTY(QStringList availableShaderPacks READ availableShaderPacks NOTIFY shaderPackChanged)
    Q_PROPERTY(QStringList shaderPackErrors READ shaderPackErrors NOTIFY shaderPackChanged)
    Q_PROPERTY(QVariantList shaderDecorationChain READ shaderDecorationChain NOTIFY shaderPackChanged)
    Q_PROPERTY(double shaderOuterPadding READ shaderOuterPadding NOTIFY shaderPackChanged)

public:
    struct InitOptions
    {
        QString configPath;
        QString socketPath;
        QString layoutOverride;
        bool connectSystemServices = true;
        bool connectKioskBridge = true;
        bool startClock = true;
        std::optional<LanthornCore::PathSecurityPolicy> pathPolicy;
    };

    explicit GreeterAppController(QObject* parent = nullptr);
    ~GreeterAppController() override;

    void initialize();
    void initialize(const InitOptions& options);

    /// Applies deterministic sample state for `--shot` captures or UI tests.
    void applyShotState(const ShotState& state);

    /// Updates the active output's logical size so `GreeterRegistry` can apply
    /// minimum-size layout fallbacks.
    void setOutputSize(QSize outputSize);

    [[nodiscard]] LanthornCore::GreeterModel& model() noexcept
    {
        return m_model;
    }
    [[nodiscard]] const LanthornCore::GreeterModel& model() const noexcept
    {
        return m_model;
    }
    [[nodiscard]] PhosphorKioskBridge& kioskBridge() noexcept
    {
        return m_kioskBridge;
    }

    // Property getters.
    [[nodiscard]] QDateTime now() const;
    [[nodiscard]] QString host() const;
    [[nodiscard]] QVariantList users() const;
    [[nodiscard]] QString currentUsername() const;
    [[nodiscard]] int currentUserIndex() const;
    [[nodiscard]] QVariantMap currentAccount() const;
    [[nodiscard]] bool hasCurrentAccount() const;
    [[nodiscard]] QString entryMode() const;
    [[nodiscard]] QString typedName() const;
    [[nodiscard]] QString page() const;

    [[nodiscard]] QString phase() const;
    [[nodiscard]] QString promptText() const;
    [[nodiscard]] bool promptSecret() const;
    [[nodiscard]] QVariantList completedPrompts() const;
    [[nodiscard]] QString message() const;
    [[nodiscard]] QString messageKind() const;
    [[nodiscard]] int attemptsLeft() const noexcept;
    [[nodiscard]] int lockedFor() const noexcept;
    [[nodiscard]] bool capsLock() const;
    [[nodiscard]] QString draft() const;

    [[nodiscard]] QVariantList sessions() const;
    [[nodiscard]] QString currentSessionId() const;
    [[nodiscard]] int currentSessionIndex() const;
    [[nodiscard]] QVariantList keyboards() const;
    [[nodiscard]] int currentKeyboardIndex() const;

    [[nodiscard]] bool largeText() const;
    [[nodiscard]] bool highContrast() const;
    [[nodiscard]] bool screenReader() const;
    [[nodiscard]] bool screenKeyboard() const;
    [[nodiscard]] bool reducedMotion() const;

    [[nodiscard]] QString stage() const;
    [[nodiscard]] QString activeLayoutId() const;
    [[nodiscard]] QString failedModName() const;
    [[nodiscard]] QString failedModError() const;
    [[nodiscard]] bool failed() const;
    [[nodiscard]] bool animated() const noexcept;
    [[nodiscard]] bool captureMode() const noexcept;

    [[nodiscard]] QString activeLookPath() const;
    [[nodiscard]] bool accountLooks() const;
    [[nodiscard]] QUrl wallpaperSource() const;
    [[nodiscard]] QVariantMap paletteRoles() const;
    [[nodiscard]] double backdropLuminance() const noexcept;
    [[nodiscard]] double backdropLuminanceLow() const noexcept;
    [[nodiscard]] double backdropLuminanceHigh() const noexcept;

    [[nodiscard]] PhosphorServiceSession::SessionHost* sessionHost() const noexcept;
    [[nodiscard]] bool hasBattery() const noexcept;
    [[nodiscard]] int batteryPercentage() const noexcept;
    [[nodiscard]] bool batteryCharging() const noexcept;
    [[nodiscard]] bool hasNetwork() const noexcept;
    [[nodiscard]] bool networkOnline() const noexcept;

    [[nodiscard]] QString activeOutputName() const;
    [[nodiscard]] QString openPanel() const;
    [[nodiscard]] QString activeInputField() const;

    [[nodiscard]] QString activeShaderPackId() const;
    [[nodiscard]] QStringList availableShaderPacks() const;
    [[nodiscard]] QStringList shaderPackErrors() const;
    [[nodiscard]] QVariantList shaderDecorationChain() const;
    [[nodiscard]] double shaderOuterPadding() const;

    // Property setters.
    void setTypedName(const QString& name);
    void setPage(const QString& page);
    void setCapsLock(bool enabled);
    void setDraft(const QString& draft);
    void setLargeText(bool enabled);
    void setHighContrast(bool enabled);
    void setScreenReader(bool enabled);
    void setScreenKeyboard(bool enabled);
    void setReducedMotion(bool enabled);
    void setStage(const QString& stage);
    void setAnimated(bool animated);
    void setCaptureMode(bool captureMode);
    void setActiveOutputName(const QString& outputName);
    void setOpenPanel(const QString& panelId);
    void setActiveInputField(const QString& fieldName);

    // QML-invokable actions.
    Q_INVOKABLE void selectUserByIndex(int index);
    Q_INVOKABLE void selectUser(const QString& username);
    Q_INVOKABLE void askManualName();
    Q_INVOKABLE void submitUsername(const QString& username);
    Q_INVOKABLE void appendKeyText(const QString& text);
    Q_INVOKABLE void backspaceInput();
    Q_INVOKABLE void clearInput();
    Q_INVOKABLE void submit();
    Q_INVOKABLE void cancelAuth();
    Q_INVOKABLE void selectSessionByIndex(int index);
    Q_INVOKABLE void selectSession(const QString& sessionId);
    Q_INVOKABLE void selectKeyboard(int index);
    Q_INVOKABLE void togglePanel(const QString& id);
    Q_INVOKABLE void closePanel();
    Q_INVOKABLE void requestPowerAction(const QString& actionId);
    Q_INVOKABLE void reportModLoadFailure(const QString& modName, const QString& reason);
    Q_INVOKABLE void recordShaderPackError(const QString& reason);

    // Registry & wash helpers for QML.
    [[nodiscard]] Q_INVOKABLE QString resolvedLayoutId(int width, int height) const;
    [[nodiscard]] Q_INVOKABLE QUrl resolveLayoutSource(const QString& layoutId, int width, int height) const;
    [[nodiscard]] Q_INVOKABLE QString layoutName(const QString& layoutId) const;
    [[nodiscard]] Q_INVOKABLE bool layoutIsBare(const QString& layoutId) const;
    [[nodiscard]] Q_INVOKABLE QUrl widgetSource(const QString& widgetId) const;

    /// Computes the contrast-preserving wash opacity (0.50..0.95) over the active
    /// wallpaper's 1st/99th percentile luminance range.
    [[nodiscard]] Q_INVOKABLE double computeWash(const QColor& ground, const QColor& ink, const QColor& accent,
                                                 bool plates, double lumLow, double lumHigh) const;
    /// Computes the effective luminance of a backdrop pixel luminance under a
    /// wash of @p ground at opacity @p part.
    [[nodiscard]] Q_INVOKABLE double washedLuminance(double luminance, const QColor& ground, double part) const;

Q_SIGNALS:
    void nowChanged();
    void hostChanged();
    void usersChanged();
    void currentUserChanged();
    void entryModeChanged();
    void typedNameChanged();
    void pageChanged();
    void phaseChanged();
    void promptChanged();
    void completedPromptsChanged();
    void messageChanged();
    void authExtrasChanged();
    void capsLockChanged();
    void draftChanged();
    /// The text of the prompt belongs to a past account or question, also when the draft was empty already.
    void draftWiped();
    void sessionsChanged();
    void currentSessionChanged();
    void keyboardsChanged();
    void currentKeyboardIndexChanged();
    void accessibilityChanged();
    void stageChanged();
    void activeLayoutChanged();
    void failedModChanged();
    void animatedChanged();
    void captureModeChanged();
    void lookChanged();
    void accountLooksChanged();
    void sessionHostChanged();
    void statusChanged();
    void activeOutputNameChanged();
    void openPanelChanged();
    void activeInputFieldChanged();
    void shaderPackChanged();
    void refused();
    void handoffReady();
    void handoffCompleted();

private:
    void refreshClock();
    void bindDisplayDevice();
    void refreshPowerStatus();
    void refreshNetworkStatus();
    void loadLookFromPath(const QString& lookPath);
    void clearLook();
    void wipeDraft();
    void wipePendingManualResponse();
    void syncKeyboardsFromBridge();
    void forwardReducedMotionIfChanged();
    void scheduleHandoffCompletion();
    [[nodiscard]] bool shouldEditUsername() const;

    LanthornCore::GreeterModel m_model;
    LanthornCore::PathSecurityPolicy m_pathPolicy;
    PhosphorKioskBridge m_kioskBridge;
    PhosphorShell::SystemClock m_clock;
    std::unique_ptr<PhosphorServiceSession::SessionHost> m_sessionHost;
    std::unique_ptr<PhosphorServiceUPower::UPowerHost> m_upowerHost;
    QPointer<PhosphorServiceUPower::UPowerDevice> m_displayDevice;
    std::unique_ptr<PhosphorServiceNetwork::NetworkHost> m_networkHost;
    QTimer m_handoffTimer;

    QDateTime m_now;
    QString m_host;
    QString m_typedName;
    QString m_page = QStringLiteral("main");
    QString m_draft;
    std::optional<QString> m_pendingManualResponse;

    int m_attemptsLeft = -1;
    int m_lockedFor = 0;
    bool m_animated = true;
    bool m_captureMode = false;
    bool m_shotMode = false;
    bool m_kioskBridgeEnabled = false;
    std::optional<bool> m_lastForwardedReducedMotion;
    ShotState m_shotState;

    QString m_loadedLookPath;
    bool m_hasLoadedLook = false;
    QUrl m_wallpaperSource;
    QVariantMap m_paletteRoles;
    double m_backdropLuminance = -1.0;
    double m_backdropLuminanceLow = -1.0;
    double m_backdropLuminanceHigh = -1.0;

    bool m_hasBattery = false;
    int m_batteryPercentage = 0;
    bool m_batteryCharging = false;
    bool m_hasNetwork = false;
    bool m_networkOnline = false;

    QString m_activeOutputName;
    QString m_openPanel;
    QString m_activeInputField;
    bool m_lastHighContrast = false;
};

} // namespace LanthornApp
