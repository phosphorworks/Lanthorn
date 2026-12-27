// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "lanthorncore_export.h"

#include <QByteArray>
#include <QObject>
#include <QQueue>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>

class QLocalSocket;

namespace LanthornCore {

/// PAM authentication message types defined by greetd-ipc(7).
enum class AuthMessageType {
    Visible,
    Secret,
    Info,
    Error,
};

/// Async Unix domain socket client for the greetd-ipc(7) protocol.
class LANTHORNCORE_EXPORT GreetdClient : public QObject
{
    Q_OBJECT

public:
    static constexpr uint32_t kMaxFrameSize = 1024u * 1024u;
    static constexpr qsizetype kMaxQueuedRequests = 32;

    explicit GreetdClient(QObject* parent = nullptr);
    ~GreetdClient() override;

    [[nodiscard]] bool isConnected() const;
    [[nodiscard]] QString socketPath() const;

    /// Connects to @p socketPath, or GREETD_SOCK when @p socketPath is empty.
    bool connectToSocket(const QString& socketPath = {});
    void disconnectFromSocket();

    /// Starts a PAM authentication session for @p username.
    void createSession(const QString& username);

    /// Sends a response to the active PAM prompt, or acknowledges info/error messages.
    /// Serializes secret responses directly to UTF-8 JSON bytes and wipes all temporary
    /// copies of @p response immediately after serialization.
    void postAuthMessageResponse(std::optional<QString> response);

    /// Launches the authenticated user session with @p cmd and @p env.
    void startSession(const QStringList& cmd, const QStringList& env);

    /// Cancels the current PAM authentication session.
    void cancelSession();

Q_SIGNALS:
    void connected();
    void sessionCreated();
    void authMessageReceived(LanthornCore::AuthMessageType type, const QString& message);
    void sessionStarted();
    void sessionCancelled();
    void authError(const QString& description);
    void protocolError(const QString& description);
    void disconnected();

private Q_SLOTS:
    void handleConnected();
    void handleReadyRead();
    void handleDisconnected();
    void handleSocketError();

private:
    enum class PendingRequest {
        None,
        CreateSession,
        PostAuthResponse,
        StartSession,
        CancelSession,
    };

    struct QueuedRequest
    {
        PendingRequest kind = PendingRequest::None;
        QByteArray frame;
        bool containsSecret = false;
    };

    void enqueueJsonPayload(PendingRequest kind, QByteArray json, bool containsSecret);
    void pumpQueue();
    void handleFrame(const QByteArray& payload);
    void failProtocolAndDisconnect(const QString& reason);
    void clearAndWipeQueue();
    void resetReadState();

    QLocalSocket* m_socket = nullptr;
    QString m_socketPath;
    PendingRequest m_pendingRequest = PendingRequest::None;
    QQueue<QueuedRequest> m_outgoing;

    QByteArray m_headerBuffer;
    QByteArray m_payloadBuffer;
    uint32_t m_expectedPayloadSize = 0;
    uint64_t m_connectionGeneration = 0;
    bool m_hasHeader = false;
    bool m_wasConnected = false;
    bool m_closing = false;
};

} // namespace LanthornCore

Q_DECLARE_METATYPE(LanthornCore::AuthMessageType)
