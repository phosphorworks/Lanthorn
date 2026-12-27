// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/GreetdClient.h>
#include <LanthornCore/GreeterModel.h>

#include <QVariantMap>

namespace LanthornCore {

namespace {

QVariantMap userToVariantMap(const UserEntry& user)
{
    QVariantMap map;
    map.insert(QStringLiteral("username"), user.username);
    map.insert(QStringLiteral("displayName"), user.displayName);
    map.insert(QStringLiteral("uid"), static_cast<qulonglong>(user.uid));
    map.insert(QStringLiteral("avatarPath"), user.avatarPath);
    map.insert(QStringLiteral("sessionOpen"), user.sessionOpen);
    map.insert(QStringLiteral("lookPath"), user.lookPath);
    return map;
}

QVariantMap sessionToVariantMap(const SessionEntry& session)
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), session.id);
    map.insert(QStringLiteral("name"), session.name);
    map.insert(QStringLiteral("comment"), session.comment);
    map.insert(QStringLiteral("kind"),
               session.kind == SessionKind::Wayland ? QStringLiteral("wayland") : QStringLiteral("x11"));
    map.insert(QStringLiteral("supportsHandoff"), session.supportsHandoff);
    return map;
}

} // namespace

GreeterModel::GreeterModel(QObject* parent)
    : QObject(parent)
    , m_greetd(new GreetdClient(this))
{
    connect(m_greetd, &GreetdClient::sessionCreated, this, &GreeterModel::onSessionCreated);
    connect(m_greetd, &GreetdClient::authMessageReceived, this, &GreeterModel::onAuthMessageReceived);
    connect(m_greetd, &GreetdClient::sessionStarted, this, &GreeterModel::onSessionStarted);
    connect(m_greetd, &GreetdClient::sessionCancelled, this, &GreeterModel::onSessionCancelled);
    connect(m_greetd, &GreetdClient::authError, this, &GreeterModel::onAuthError);
    connect(m_greetd, &GreetdClient::protocolError, this, &GreeterModel::onProtocolError);
    connect(m_greetd, &GreetdClient::disconnected, this, &GreeterModel::onDisconnected);
}

GreeterModel::~GreeterModel()
{
    wipePendingResponse();
}

void GreeterModel::setConfig(GreeterConfig config)
{
    m_config = std::move(config);
}

void GreeterModel::setPathSecurityPolicy(PathSecurityPolicy policy)
{
    m_pathPolicy = policy;
}

void GreeterModel::setSocketPath(QString socketPath)
{
    m_socketPath = std::move(socketPath);
}

void GreeterModel::setOutputSize(QSize outputSize)
{
    m_outputSize = outputSize;
    if (m_initialized && m_failedModName.isEmpty() && m_failedModError.isEmpty()) {
        setActiveLayoutId(m_registry.resolveLayoutForSize(m_config.layout, m_outputSize));
    }
}

void GreeterModel::setKeyboards(QVariantList keyboards)
{
    if (m_keyboards == keyboards) {
        return;
    }
    m_keyboards = std::move(keyboards);
    Q_EMIT keyboardsChanged();
    if (m_currentKeyboardIndex != 0 && m_currentKeyboardIndex >= m_keyboards.size()) {
        m_currentKeyboardIndex = 0;
        Q_EMIT currentKeyboardIndexChanged();
    }
}

void GreeterModel::setCapsLock(bool enabled)
{
    if (m_capsLock == enabled) {
        return;
    }
    m_capsLock = enabled;
    Q_EMIT capsLockChanged();
}

SessionCatalog& GreeterModel::sessionCatalog()
{
    return m_sessionCatalog;
}

UserCatalog& GreeterModel::userCatalog()
{
    return m_userCatalog;
}

GreeterRegistry& GreeterModel::registry()
{
    return m_registry;
}

const GreeterRegistry& GreeterModel::registry() const
{
    return m_registry;
}

ShaderPackCatalog& GreeterModel::shaderPackCatalog()
{
    return m_shaderPackCatalog;
}

const ShaderPackCatalog& GreeterModel::shaderPackCatalog() const
{
    return m_shaderPackCatalog;
}

GreetdClient* GreeterModel::greetdClient() const
{
    return m_greetd;
}

QVariantList GreeterModel::users() const
{
    return m_users;
}

QString GreeterModel::currentUsername() const
{
    return m_currentUsername;
}

QString GreeterModel::entryMode() const
{
    return m_entryMode;
}

QString GreeterModel::phase() const
{
    return m_phase;
}

QString GreeterModel::promptText() const
{
    return m_promptText;
}

bool GreeterModel::promptSecret() const
{
    return m_promptSecret;
}

QVariantList GreeterModel::completedPrompts() const
{
    return m_completedPrompts;
}

QString GreeterModel::message() const
{
    return m_message;
}

QString GreeterModel::messageKind() const
{
    return m_messageKind;
}

bool GreeterModel::capsLock() const
{
    return m_capsLock;
}

QVariantList GreeterModel::sessions() const
{
    return m_sessions;
}

QString GreeterModel::currentSessionId() const
{
    return m_currentSessionId;
}

QVariantList GreeterModel::keyboards() const
{
    return m_keyboards;
}

int GreeterModel::currentKeyboardIndex() const
{
    return m_currentKeyboardIndex;
}

bool GreeterModel::largeText() const
{
    return m_accessibility.largeText;
}

bool GreeterModel::highContrast() const
{
    return m_accessibility.highContrast;
}

bool GreeterModel::screenReader() const
{
    return m_accessibility.screenReader;
}

bool GreeterModel::screenKeyboard() const
{
    return m_accessibility.screenKeyboard;
}

bool GreeterModel::reducedMotion() const
{
    return m_accessibility.reducedMotion;
}

QString GreeterModel::stage() const
{
    return m_stage;
}

QString GreeterModel::activeLayoutId() const
{
    return m_activeLayoutId;
}

QString GreeterModel::failedModName() const
{
    return m_failedModName;
}

QString GreeterModel::failedModError() const
{
    return m_failedModError;
}

QString GreeterModel::activeLookPath() const
{
    return m_activeLookPath;
}

bool GreeterModel::accountLooks() const
{
    return m_accountLooks;
}

QString GreeterModel::activeShaderPackId() const
{
    return m_activeShaderPackId;
}

QStringList GreeterModel::availableShaderPacks() const
{
    return m_shaderPackCatalog.packIds();
}

QStringList GreeterModel::shaderPackErrors() const
{
    return m_shaderPackErrors;
}

void GreeterModel::initialize()
{
    m_registry.registerBuiltins();
    const QList<PackageLoadError> pkgErrors = m_registry.loadSystemPackages(m_config.modSearchPaths, m_pathPolicy);

    const QStringList prevShaderPacks = m_shaderPackCatalog.packIds();
    const QList<ShaderPackLoadError> shaderErrors =
        m_shaderPackCatalog.loadSystemPacks(m_config.shaderPackPaths, m_pathPolicy);
    QStringList nextShaderErrors;
    nextShaderErrors.reserve(shaderErrors.size() + 1);
    for (const ShaderPackLoadError& err : shaderErrors) {
        nextShaderErrors.append(QStringLiteral("%1 (%2): %3").arg(err.packId, err.path, err.reason));
    }
    QString nextShaderPackId;
    if (!m_config.shaderPack.isEmpty()) {
        if (m_shaderPackCatalog.hasPack(m_config.shaderPack)) {
            nextShaderPackId = m_config.shaderPack;
        } else {
            nextShaderErrors.append(
                QStringLiteral("Configured shaderPack '%1' was not found in vetted shader pack paths")
                    .arg(m_config.shaderPack));
        }
    }
    const bool shaderStateChanged = (m_activeShaderPackId != nextShaderPackId)
        || (m_shaderPackErrors != nextShaderErrors) || (prevShaderPacks != m_shaderPackCatalog.packIds());
    m_activeShaderPackId = nextShaderPackId;
    m_shaderPackErrors = std::move(nextShaderErrors);
    if (shaderStateChanged) {
        Q_EMIT shaderPackChanged();
    }

    const QString resolvedLayout = m_registry.resolveLayoutForSize(m_config.layout, m_outputSize);
    setActiveLayoutId(resolvedLayout);

    if (resolvedLayout == QLatin1String("fallback") && m_config.layout != QLatin1String("fallback")) {
        QString reason = m_registry.layoutFailureReason(m_config.layout);
        if (reason.isEmpty()) {
            for (const PackageLoadError& err : pkgErrors) {
                if (err.packageId == m_config.layout) {
                    reason = err.reason;
                    break;
                }
            }
        }
        if (reason.isEmpty()) {
            reason = QStringLiteral("Layout '%1' is not registered").arg(m_config.layout);
        }
        setFailedMod(m_config.layout, reason);
    } else {
        setFailedMod(QString(), QString());
    }

    const AccessibilityPrefsStore accessStore(m_config.stateDir);
    const AccessibilityPrefs loadedAccess = accessStore.load();
    if (loadedAccess != m_accessibility) {
        m_accessibility = loadedAccess;
        Q_EMIT accessibilityChanged();
    }

    if (m_accountLooks != m_config.accountLooks) {
        m_accountLooks = m_config.accountLooks;
        Q_EMIT accountLooksChanged();
    }

    m_sessionEntries = m_sessionCatalog.scan();
    QVariantList nextSessions;
    nextSessions.reserve(m_sessionEntries.size());
    for (const SessionEntry& session : m_sessionEntries) {
        nextSessions.append(sessionToVariantMap(session));
    }
    if (m_sessions != nextSessions) {
        m_sessions = std::move(nextSessions);
        Q_EMIT sessionsChanged();
    }

    const QString defaultSessionId = m_sessionEntries.isEmpty() ? QString() : m_sessionEntries.first().id;
    if (m_currentSessionId != defaultSessionId) {
        m_currentSessionId = defaultSessionId;
        Q_EMIT currentSessionIdChanged();
    }

    m_userCatalog.setHideUsers(m_config.hideUsers);
    m_userCatalog.setAccountLooks(m_config.accountLooks);
    m_userCatalog.setLooksDir(m_config.looksDir);
    m_userCatalog.setLookPolicy(m_pathPolicy);

    m_userEntries = m_userCatalog.loadUsers();
    QVariantList nextUsers;
    nextUsers.reserve(m_userEntries.size());
    for (const UserEntry& user : m_userEntries) {
        nextUsers.append(userToVariantMap(user));
    }
    if (m_users != nextUsers) {
        m_users = std::move(nextUsers);
        Q_EMIT usersChanged();
    }

    if (m_config.hideUsers || m_userEntries.isEmpty()) {
        setEntryMode(QStringLiteral("name"));
        setCurrentUsername(QString());
        setActiveLookPath(m_config.lookPath);
    } else {
        setEntryMode(QStringLiteral("list"));
        const QString firstUser = m_userEntries.first().username;
        setCurrentUsername(firstUser);
        restoreLastSessionForUser(firstUser);
        updateLookForCurrentUser();
    }

    setPrompt(QStringLiteral("Password"), true);
    clearCompletedPrompts();
    setMessage(QString(), QStringLiteral("info"));
    setPhase(QStringLiteral("idle"));
    setStage(QStringLiteral("greeter"));

    m_initialized = true;

    const QString sock = m_socketPath.isEmpty() ? qEnvironmentVariable("GREETD_SOCK") : m_socketPath;
    if (!sock.isEmpty()) {
        (void)m_greetd->connectToSocket(sock);
    }
}

void GreeterModel::selectUser(const QString& username)
{
    if (m_phase == QLatin1String("checking") || m_phase == QLatin1String("open")) {
        return;
    }

    const auto found = findUserEntry(username);
    if (!found) {
        return;
    }

    if (m_authSessionActive) {
        cancelAuth();
    }

    setEntryMode(QStringLiteral("list"));
    setCurrentUsername(found->username);
    restoreLastSessionForUser(found->username);
    updateLookForCurrentUser();
    setPrompt(QStringLiteral("Password"), true);
    clearCompletedPrompts();
    setMessage(QString(), QStringLiteral("info"));
    setPhase(QStringLiteral("idle"));
}

void GreeterModel::enterManualName()
{
    if (m_phase == QLatin1String("checking") || m_phase == QLatin1String("open")) {
        return;
    }

    if (m_authSessionActive) {
        cancelAuth();
    }

    setEntryMode(QStringLiteral("name"));
    setCurrentUsername(QString());
    setActiveLookPath(m_config.lookPath);
    setPrompt(QStringLiteral("Password"), true);
    clearCompletedPrompts();
    setMessage(QString(), QStringLiteral("info"));
    setPhase(QStringLiteral("idle"));
}

void GreeterModel::submitUsername(const QString& username)
{
    if (m_phase == QLatin1String("checking") || m_phase == QLatin1String("open")) {
        return;
    }

    const QString trimmed = username.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }

    if (m_authSessionActive) {
        wipePendingResponse();
        if (m_greetd->isConnected()) {
            ++m_pendingCancels;
            m_greetd->cancelSession();
        }
        m_authSessionActive = false;
        m_awaitingUserResponse = false;
    }

    setCurrentUsername(trimmed);
    restoreLastSessionForUser(trimmed);
    updateLookForCurrentUser();
    clearCompletedPrompts();
    setMessage(QString(), QStringLiteral("info"));

    if (!ensureConnected()) {
        return;
    }
    m_authSessionActive = true;
    m_awaitingUserResponse = false;
    setPhase(QStringLiteral("checking"));
    m_greetd->createSession(m_currentUsername);
}

void GreeterModel::submitResponse(QString response)
{
    if (m_phase == QLatin1String("checking") || m_phase == QLatin1String("open") || m_phase == QLatin1String("locked")
        || m_currentUsername.isEmpty()) {
        wipeString(response);
        return;
    }

    if (m_awaitingUserResponse) {
        if (!m_greetd->isConnected()) {
            wipeString(response);
            onDisconnected();
            return;
        }
        m_completedPrompts.append(m_promptText);
        Q_EMIT completedPromptsChanged();
        m_awaitingUserResponse = false;
        setPhase(QStringLiteral("checking"));
        m_greetd->postAuthMessageResponse(std::move(response));
        wipeString(response);
        return;
    }

    // Start a fresh PAM conversation and answer the first prompt with response.
    wipePendingResponse();
    if (!ensureConnected()) {
        wipeString(response);
        return;
    }

    m_pendingResponse = std::move(response);
    wipeString(response);

    clearCompletedPrompts();
    setMessage(QString(), QStringLiteral("info"));

    m_authSessionActive = true;
    m_awaitingUserResponse = false;
    setPhase(QStringLiteral("checking"));
    m_greetd->createSession(m_currentUsername);
}

void GreeterModel::cancelAuth()
{
    if (m_phase == QLatin1String("open") || m_stage == QLatin1String("session")) {
        return;
    }

    wipePendingResponse();
    if (m_authSessionActive) {
        m_authSessionActive = false;
        m_awaitingUserResponse = false;
        if (m_greetd->isConnected()) {
            ++m_pendingCancels;
            m_greetd->cancelSession();
        } else {
            m_greetd->disconnectFromSocket();
        }
    } else {
        m_awaitingUserResponse = false;
    }

    clearCompletedPrompts();
    setPrompt(QStringLiteral("Password"), true);
    setMessage(QString(), QStringLiteral("info"));
    setPhase(QStringLiteral("idle"));
}

void GreeterModel::selectSession(const QString& sessionId)
{
    if (m_currentSessionId == sessionId) {
        return;
    }
    for (const SessionEntry& entry : m_sessionEntries) {
        if (entry.id == sessionId) {
            m_currentSessionId = sessionId;
            Q_EMIT currentSessionIdChanged();
            return;
        }
    }
}

void GreeterModel::selectKeyboard(int index)
{
    if (index < 0 || index >= m_keyboards.size() || index == m_currentKeyboardIndex) {
        return;
    }
    m_currentKeyboardIndex = index;
    Q_EMIT currentKeyboardIndexChanged();
}

void GreeterModel::setLargeText(bool enabled)
{
    if (m_accessibility.largeText == enabled) {
        return;
    }
    m_accessibility.largeText = enabled;
    Q_EMIT accessibilityChanged();
    persistAccessibility();
}

void GreeterModel::setHighContrast(bool enabled)
{
    if (m_accessibility.highContrast == enabled) {
        return;
    }
    m_accessibility.highContrast = enabled;
    Q_EMIT accessibilityChanged();
    persistAccessibility();
}

void GreeterModel::setScreenReader(bool enabled)
{
    if (m_accessibility.screenReader == enabled) {
        return;
    }
    m_accessibility.screenReader = enabled;
    Q_EMIT accessibilityChanged();
    persistAccessibility();
}

void GreeterModel::setScreenKeyboard(bool enabled)
{
    if (m_accessibility.screenKeyboard == enabled) {
        return;
    }
    m_accessibility.screenKeyboard = enabled;
    Q_EMIT accessibilityChanged();
    persistAccessibility();
}

void GreeterModel::setReducedMotion(bool enabled)
{
    if (m_accessibility.reducedMotion == enabled) {
        return;
    }
    m_accessibility.reducedMotion = enabled;
    Q_EMIT accessibilityChanged();
    persistAccessibility();
}

void GreeterModel::clearErrorOnEdit()
{
    if (m_phase == QLatin1String("error")) {
        setPhase(QStringLiteral("idle"));
    }
}

void GreeterModel::reportModLoadFailure(const QString& modName, const QString& reason)
{
    const QString effectiveName = modName.isEmpty() ? m_activeLayoutId : modName;
    if (const auto active = m_registry.layout(m_activeLayoutId); active && !active->builtin) {
        m_registry.markLayoutFailed(m_activeLayoutId, reason);
    }

    setFailedMod(effectiveName, reason);
    setActiveLayoutId(QStringLiteral("fallback"));
}

void GreeterModel::recordShaderPackError(const QString& reason)
{
    if (reason.isEmpty() || m_shaderPackErrors.contains(reason)) {
        return;
    }
    m_shaderPackErrors.append(reason);
    Q_EMIT shaderPackChanged();
}

void GreeterModel::onSessionCreated()
{
    if (m_pendingCancels > 0) {
        return;
    }
    if (!m_authSessionActive) {
        if (m_greetd->isConnected()) {
            ++m_pendingCancels;
            m_greetd->cancelSession();
        }
        return;
    }

    wipePendingResponse();
    m_awaitingUserResponse = false;

    const auto session = activeSessionEntry();
    if (!session || session->execArgs.isEmpty()) {
        if (m_greetd->isConnected()) {
            ++m_pendingCancels;
            m_greetd->cancelSession();
        }
        m_authSessionActive = false;
        setMessage(QStringLiteral("No session available to start"), QStringLiteral("error"));
        setPhase(QStringLiteral("error"));
        return;
    }

    if (!m_currentUsername.isEmpty() && !m_config.stateDir.isEmpty()) {
        LastSessionStore store(m_config.stateDir);
        (void)store.setLastSessionForUser(m_currentUsername, session->id);
    }

    QStringList env;
    env.append(session->kind == SessionKind::Wayland ? QStringLiteral("XDG_SESSION_TYPE=wayland")
                                                     : QStringLiteral("XDG_SESSION_TYPE=x11"));
    if (!session->desktopNames.isEmpty()) {
        env.append(QStringLiteral("XDG_CURRENT_DESKTOP=%1").arg(session->desktopNames.join(QLatin1Char(':'))));
    }

    setPhase(QStringLiteral("open"));
    m_greetd->startSession(session->execArgs, env);
}

void GreeterModel::onAuthMessageReceived(AuthMessageType type, const QString& text)
{
    if (m_pendingCancels > 0 || !m_authSessionActive) {
        // Ignore stale PAM prompt that raced with cancelAuth().
        return;
    }

    if (type == AuthMessageType::Info || type == AuthMessageType::Error) {
        setMessage(text, type == AuthMessageType::Error ? QStringLiteral("error") : QStringLiteral("info"));
        m_greetd->postAuthMessageResponse(std::nullopt);
        return;
    }

    const bool secret = (type == AuthMessageType::Secret);
    setPrompt(text, secret);

    if (m_pendingResponse.has_value()) {
        m_completedPrompts.append(text);
        Q_EMIT completedPromptsChanged();

        QString resp = std::move(*m_pendingResponse);
        m_pendingResponse.reset();
        m_awaitingUserResponse = false;
        setPhase(QStringLiteral("checking"));
        m_greetd->postAuthMessageResponse(std::move(resp));
        wipeString(resp);
        return;
    }

    m_awaitingUserResponse = true;
    setPhase(QStringLiteral("idle"));
}

void GreeterModel::onSessionStarted()
{
    m_authSessionActive = false;
    m_awaitingUserResponse = false;
    m_pendingCancels = 0;
    setStage(QStringLiteral("session"));
    Q_EMIT handoffReady();
}

void GreeterModel::onSessionCancelled()
{
    if (m_pendingCancels > 0) {
        --m_pendingCancels;
    }
}

void GreeterModel::onAuthError(const QString& description)
{
    if (m_pendingCancels > 0 || !m_authSessionActive) {
        return;
    }
    wipePendingResponse();
    m_authSessionActive = false;
    m_awaitingUserResponse = false;
    clearCompletedPrompts();
    setPrompt(QStringLiteral("Password"), true);
    setMessage(description.isEmpty() ? QStringLiteral("Authentication failed") : description, QStringLiteral("error"));
    setPhase(QStringLiteral("error"));
    Q_EMIT refused();
}

void GreeterModel::onProtocolError(const QString& description)
{
    if (m_pendingCancels > 0 && m_greetd->isConnected()) {
        --m_pendingCancels;
        return;
    }
    wipePendingResponse();
    m_authSessionActive = false;
    m_awaitingUserResponse = false;
    m_pendingCancels = 0;
    clearCompletedPrompts();
    setPrompt(QStringLiteral("Password"), true);
    setMessage(description, QStringLiteral("error"));
    setPhase(QStringLiteral("error"));
}

void GreeterModel::onDisconnected()
{
    wipePendingResponse();
    m_authSessionActive = false;
    m_awaitingUserResponse = false;
    m_pendingCancels = 0;

    if (m_stage != QLatin1String("session")) {
        clearCompletedPrompts();
        setPrompt(QStringLiteral("Password"), true);
        if (m_phase == QLatin1String("checking") || m_phase == QLatin1String("open")) {
            setPhase(QStringLiteral("idle"));
        }
    }
}

void GreeterModel::setPhase(const QString& phase)
{
    if (m_phase == phase) {
        return;
    }
    m_phase = phase;
    Q_EMIT phaseChanged();
}

void GreeterModel::setStage(const QString& stage)
{
    if (m_stage == stage) {
        return;
    }
    m_stage = stage;
    Q_EMIT stageChanged();
}

void GreeterModel::setEntryMode(const QString& mode)
{
    if (m_entryMode == mode) {
        return;
    }
    m_entryMode = mode;
    Q_EMIT entryModeChanged();
}

void GreeterModel::setCurrentUsername(const QString& username)
{
    if (m_currentUsername == username) {
        return;
    }
    m_currentUsername = username;
    Q_EMIT currentUsernameChanged();
}

void GreeterModel::setPrompt(const QString& text, bool secret)
{
    if (m_promptText == text && m_promptSecret == secret) {
        return;
    }
    m_promptText = text;
    m_promptSecret = secret;
    Q_EMIT promptChanged();
}

void GreeterModel::setMessage(const QString& text, const QString& kind)
{
    if (m_message == text && m_messageKind == kind) {
        return;
    }
    m_message = text;
    m_messageKind = kind;
    Q_EMIT messageChanged();
}

void GreeterModel::clearCompletedPrompts()
{
    if (m_completedPrompts.isEmpty()) {
        return;
    }
    m_completedPrompts.clear();
    Q_EMIT completedPromptsChanged();
}

void GreeterModel::setActiveLookPath(const QString& path)
{
    if (m_activeLookPath == path) {
        return;
    }
    m_activeLookPath = path;
    Q_EMIT activeLookPathChanged();
}

void GreeterModel::setActiveLayoutId(const QString& layoutId)
{
    if (m_activeLayoutId == layoutId) {
        return;
    }
    m_activeLayoutId = layoutId;
    Q_EMIT activeLayoutChanged();
}

void GreeterModel::setFailedMod(const QString& name, const QString& error)
{
    if (m_failedModName == name && m_failedModError == error) {
        return;
    }
    m_failedModName = name;
    m_failedModError = error;
    Q_EMIT failedModChanged();
}

void GreeterModel::restoreLastSessionForUser(const QString& username)
{
    if (username.isEmpty() || m_sessionEntries.isEmpty()) {
        return;
    }
    const LastSessionStore store(m_config.stateDir);
    const auto lastId = store.lastSessionForUser(username);
    if (lastId) {
        for (const SessionEntry& entry : m_sessionEntries) {
            if (entry.id == *lastId) {
                selectSession(*lastId);
                return;
            }
        }
    }
    selectSession(m_sessionEntries.first().id);
}

void GreeterModel::updateLookForCurrentUser()
{
    if (m_accountLooks && !m_currentUsername.isEmpty()) {
        if (const auto user = findUserEntry(m_currentUsername); user && !user->lookPath.isEmpty()) {
            setActiveLookPath(user->lookPath);
            return;
        }
    }
    setActiveLookPath(m_config.lookPath);
}

bool GreeterModel::ensureConnected()
{
    if (m_greetd->isConnected()) {
        return true;
    }
    const QString sock = m_socketPath.isEmpty() ? qEnvironmentVariable("GREETD_SOCK") : m_socketPath;
    if (sock.isEmpty()) {
        onProtocolError(QStringLiteral("No greetd socket path configured"));
        return false;
    }
    return m_greetd->connectToSocket(sock);
}

void GreeterModel::wipePendingResponse()
{
    if (m_pendingResponse.has_value()) {
        wipeString(*m_pendingResponse);
        m_pendingResponse.reset();
    }
}

void GreeterModel::persistAccessibility()
{
    if (m_config.stateDir.isEmpty()) {
        return;
    }
    const AccessibilityPrefsStore store(m_config.stateDir);
    (void)store.save(m_accessibility);
}

std::optional<SessionEntry> GreeterModel::activeSessionEntry() const
{
    if (m_sessionEntries.isEmpty()) {
        return std::nullopt;
    }
    for (const SessionEntry& entry : m_sessionEntries) {
        if (entry.id == m_currentSessionId) {
            return entry;
        }
    }
    return m_sessionEntries.first();
}

std::optional<UserEntry> GreeterModel::findUserEntry(const QString& username) const
{
    for (const UserEntry& entry : m_userEntries) {
        if (entry.username == username) {
            return entry;
        }
    }
    return std::nullopt;
}

} // namespace LanthornCore
