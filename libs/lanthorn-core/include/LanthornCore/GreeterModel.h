// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "lanthorncore_export.h"

#include <LanthornCore/GreeterConfig.h>
#include <LanthornCore/GreeterRegistry.h>
#include <LanthornCore/PathSafety.h>
#include <LanthornCore/SessionCatalog.h>
#include <LanthornCore/ShaderPackCatalog.h>
#include <LanthornCore/UserCatalog.h>

#include <QObject>
#include <QSize>
#include <QString>
#include <QVariantList>

#include <optional>

namespace LanthornCore {

class GreetdClient;
enum class AuthMessageType;

/// Core QObject facade exposing greeter state and actions to QML layouts and widgets.
class LANTHORNCORE_EXPORT GreeterModel : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QVariantList users READ users NOTIFY usersChanged)
    Q_PROPERTY(QString currentUsername READ currentUsername NOTIFY currentUsernameChanged)
    Q_PROPERTY(QString entryMode READ entryMode NOTIFY entryModeChanged)
    Q_PROPERTY(QString phase READ phase NOTIFY phaseChanged)
    Q_PROPERTY(QString promptText READ promptText NOTIFY promptChanged)
    Q_PROPERTY(bool promptSecret READ promptSecret NOTIFY promptChanged)
    Q_PROPERTY(QVariantList completedPrompts READ completedPrompts NOTIFY completedPromptsChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(QString messageKind READ messageKind NOTIFY messageChanged)
    Q_PROPERTY(bool capsLock READ capsLock WRITE setCapsLock NOTIFY capsLockChanged)
    Q_PROPERTY(QVariantList sessions READ sessions NOTIFY sessionsChanged)
    Q_PROPERTY(QString currentSessionId READ currentSessionId NOTIFY currentSessionIdChanged)
    Q_PROPERTY(QVariantList keyboards READ keyboards NOTIFY keyboardsChanged)
    Q_PROPERTY(int currentKeyboardIndex READ currentKeyboardIndex NOTIFY currentKeyboardIndexChanged)
    Q_PROPERTY(bool largeText READ largeText WRITE setLargeText NOTIFY accessibilityChanged)
    Q_PROPERTY(bool highContrast READ highContrast WRITE setHighContrast NOTIFY accessibilityChanged)
    Q_PROPERTY(bool screenReader READ screenReader WRITE setScreenReader NOTIFY accessibilityChanged)
    Q_PROPERTY(bool screenKeyboard READ screenKeyboard WRITE setScreenKeyboard NOTIFY accessibilityChanged)
    Q_PROPERTY(bool reducedMotion READ reducedMotion WRITE setReducedMotion NOTIFY accessibilityChanged)
    Q_PROPERTY(QString stage READ stage NOTIFY stageChanged)
    Q_PROPERTY(QString activeLayoutId READ activeLayoutId NOTIFY activeLayoutChanged)
    Q_PROPERTY(QString failedModName READ failedModName NOTIFY failedModChanged)
    Q_PROPERTY(QString failedModError READ failedModError NOTIFY failedModChanged)
    Q_PROPERTY(QString activeLookPath READ activeLookPath NOTIFY activeLookPathChanged)
    Q_PROPERTY(bool accountLooks READ accountLooks NOTIFY accountLooksChanged)
    Q_PROPERTY(QString activeShaderPackId READ activeShaderPackId NOTIFY shaderPackChanged)
    Q_PROPERTY(QStringList availableShaderPacks READ availableShaderPacks NOTIFY shaderPackChanged)
    Q_PROPERTY(QStringList shaderPackErrors READ shaderPackErrors NOTIFY shaderPackChanged)

public:
    explicit GreeterModel(QObject* parent = nullptr);
    ~GreeterModel() override;

    // Configuration and dependency injection before initialize().
    void setConfig(GreeterConfig config);
    void setPathSecurityPolicy(PathSecurityPolicy policy);
    void setSocketPath(QString socketPath);
    void setOutputSize(QSize outputSize);
    void setKeyboards(QVariantList keyboards);
    void setCapsLock(bool enabled);

    [[nodiscard]] SessionCatalog& sessionCatalog();
    [[nodiscard]] UserCatalog& userCatalog();
    [[nodiscard]] GreeterRegistry& registry();
    [[nodiscard]] const GreeterRegistry& registry() const;
    [[nodiscard]] ShaderPackCatalog& shaderPackCatalog();
    [[nodiscard]] const ShaderPackCatalog& shaderPackCatalog() const;
    [[nodiscard]] GreetdClient* greetdClient() const;

    // Property getters.
    [[nodiscard]] QVariantList users() const;
    [[nodiscard]] QString currentUsername() const;
    [[nodiscard]] QString entryMode() const;
    [[nodiscard]] QString phase() const;
    [[nodiscard]] QString promptText() const;
    [[nodiscard]] bool promptSecret() const;
    [[nodiscard]] QVariantList completedPrompts() const;
    [[nodiscard]] QString message() const;
    [[nodiscard]] QString messageKind() const;
    [[nodiscard]] bool capsLock() const;
    [[nodiscard]] QVariantList sessions() const;
    [[nodiscard]] QString currentSessionId() const;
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
    [[nodiscard]] QString activeLookPath() const;
    [[nodiscard]] bool accountLooks() const;
    [[nodiscard]] QString activeShaderPackId() const;
    [[nodiscard]] QStringList availableShaderPacks() const;
    [[nodiscard]] QStringList shaderPackErrors() const;

    // QML-invokable actions.
    Q_INVOKABLE void initialize();
    Q_INVOKABLE void selectUser(const QString& username);
    Q_INVOKABLE void enterManualName();
    Q_INVOKABLE void submitUsername(const QString& username);
    Q_INVOKABLE void submitResponse(QString response);
    Q_INVOKABLE void cancelAuth();
    Q_INVOKABLE void selectSession(const QString& sessionId);
    Q_INVOKABLE void selectKeyboard(int index);
    Q_INVOKABLE void setLargeText(bool enabled);
    Q_INVOKABLE void setHighContrast(bool enabled);
    Q_INVOKABLE void setScreenReader(bool enabled);
    Q_INVOKABLE void setScreenKeyboard(bool enabled);
    Q_INVOKABLE void setReducedMotion(bool enabled);
    Q_INVOKABLE void clearErrorOnEdit();
    Q_INVOKABLE void reportModLoadFailure(const QString& modName, const QString& reason);
    Q_INVOKABLE void recordShaderPackError(const QString& reason);

Q_SIGNALS:
    void usersChanged();
    void currentUsernameChanged();
    void entryModeChanged();
    void phaseChanged();
    void promptChanged();
    void completedPromptsChanged();
    void messageChanged();
    void capsLockChanged();
    void sessionsChanged();
    void currentSessionIdChanged();
    void keyboardsChanged();
    void currentKeyboardIndexChanged();
    void accessibilityChanged();
    void stageChanged();
    void activeLayoutChanged();
    void failedModChanged();
    void activeLookPathChanged();
    void accountLooksChanged();
    void shaderPackChanged();
    void refused();
    void handoffReady();

private Q_SLOTS:
    void onSessionCreated();
    void onAuthMessageReceived(LanthornCore::AuthMessageType type, const QString& text);
    void onSessionStarted();
    void onSessionCancelled();
    void onAuthError(const QString& description);
    void onProtocolError(const QString& description);
    void onDisconnected();

private:
    void setPhase(const QString& phase);
    void setStage(const QString& stage);
    void setEntryMode(const QString& mode);
    void setCurrentUsername(const QString& username);
    void setPrompt(const QString& text, bool secret);
    void setMessage(const QString& text, const QString& kind);
    void clearCompletedPrompts();
    void setActiveLookPath(const QString& path);
    void setActiveLayoutId(const QString& layoutId);
    void setFailedMod(const QString& name, const QString& error);
    void restoreLastSessionForUser(const QString& username);
    void updateLookForCurrentUser();
    [[nodiscard]] bool ensureConnected();
    void wipePendingResponse();
    void persistAccessibility();
    [[nodiscard]] std::optional<SessionEntry> activeSessionEntry() const;
    [[nodiscard]] std::optional<UserEntry> findUserEntry(const QString& username) const;

    GreeterConfig m_config;
    PathSecurityPolicy m_pathPolicy;
    QString m_socketPath;
    QSize m_outputSize;

    SessionCatalog m_sessionCatalog;
    UserCatalog m_userCatalog;
    GreeterRegistry m_registry;
    ShaderPackCatalog m_shaderPackCatalog;
    GreetdClient* m_greetd = nullptr;

    QList<UserEntry> m_userEntries;
    QList<SessionEntry> m_sessionEntries;
    QVariantList m_users;
    QVariantList m_sessions;
    QVariantList m_keyboards;
    int m_currentKeyboardIndex = 0;

    QString m_currentUsername;
    QString m_entryMode = QStringLiteral("list");
    QString m_phase = QStringLiteral("idle");
    QString m_promptText = QStringLiteral("Password");
    bool m_promptSecret = true;
    QVariantList m_completedPrompts;
    QString m_message;
    QString m_messageKind = QStringLiteral("info");
    bool m_capsLock = false;
    QString m_currentSessionId;

    AccessibilityPrefs m_accessibility;
    QString m_stage = QStringLiteral("boot");
    QString m_activeLayoutId = QStringLiteral("centered");
    QString m_failedModName;
    QString m_failedModError;
    QString m_activeLookPath;
    bool m_accountLooks = true;
    QString m_activeShaderPackId;
    QStringList m_shaderPackErrors;

    bool m_initialized = false;
    bool m_authSessionActive = false;
    bool m_awaitingUserResponse = false;
    int m_pendingCancels = 0;
    std::optional<QString> m_pendingResponse;
};

} // namespace LanthornCore
