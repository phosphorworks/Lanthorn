// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/GreetdClient.h>
#include <LanthornCore/PathSafety.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QPointer>

#include <cstring>

namespace LanthornCore {

namespace {

QByteArray encodeFrame(const QByteArray& jsonPayload)
{
    const auto payloadLen = static_cast<uint32_t>(jsonPayload.size());
    QByteArray frame;
    frame.resize(static_cast<qsizetype>(sizeof(uint32_t)) + jsonPayload.size());
    std::memcpy(frame.data(), &payloadLen, sizeof(uint32_t));
    std::memcpy(frame.data() + sizeof(uint32_t), jsonPayload.constData(), static_cast<size_t>(jsonPayload.size()));
    return frame;
}

void appendJsonEscapedUtf8(QByteArray& out, const QByteArray& utf8)
{
    static constexpr char kHex[] = "0123456789abcdef";
    out.append('"');
    for (const char raw : utf8) {
        const auto ch = static_cast<unsigned char>(raw);
        if (ch == '"') {
            out.append("\\\"");
        } else if (ch == '\\') {
            out.append("\\\\");
        } else if (ch < 0x20u) {
            out.append("\\u00");
            out.append(kHex[(ch >> 4u) & 0x0Fu]);
            out.append(kHex[ch & 0x0Fu]);
        } else {
            out.append(raw);
        }
    }
    out.append('"');
}

std::optional<AuthMessageType> parseAuthMessageType(const QString& value)
{
    if (value == QLatin1String("visible")) {
        return AuthMessageType::Visible;
    }
    if (value == QLatin1String("secret")) {
        return AuthMessageType::Secret;
    }
    if (value == QLatin1String("info")) {
        return AuthMessageType::Info;
    }
    if (value == QLatin1String("error")) {
        return AuthMessageType::Error;
    }
    return std::nullopt;
}

} // namespace

GreetdClient::GreetdClient(QObject* parent)
    : QObject(parent)
    , m_socket(new QLocalSocket(this))
{
    qRegisterMetaType<AuthMessageType>("LanthornCore::AuthMessageType");

    connect(m_socket, &QLocalSocket::connected, this, &GreetdClient::handleConnected);
    connect(m_socket, &QLocalSocket::readyRead, this, &GreetdClient::handleReadyRead);
    connect(m_socket, &QLocalSocket::disconnected, this, &GreetdClient::handleDisconnected);
    connect(m_socket, &QLocalSocket::errorOccurred, this, &GreetdClient::handleSocketError);
}

GreetdClient::~GreetdClient()
{
    m_closing = true;
    clearAndWipeQueue();
    resetReadState();
}

bool GreetdClient::isConnected() const
{
    return m_socket->state() == QLocalSocket::ConnectedState;
}

QString GreetdClient::socketPath() const
{
    return m_socketPath;
}

bool GreetdClient::connectToSocket(const QString& socketPath)
{
    const QString resolvedPath = socketPath.isEmpty() ? qEnvironmentVariable("GREETD_SOCK") : socketPath;
    if (resolvedPath.isEmpty()) {
        Q_EMIT protocolError(QStringLiteral("No greetd socket path configured"));
        return false;
    }

    const QPointer<GreetdClient> guard(this);
    if (m_socket->state() != QLocalSocket::UnconnectedState) {
        disconnectFromSocket();
        if (!guard) {
            return false;
        }
    }

    ++m_connectionGeneration;
    m_closing = false;
    m_wasConnected = false;
    m_pendingRequest = PendingRequest::None;
    clearAndWipeQueue();
    resetReadState();
    m_socketPath = resolvedPath;

    m_socket->connectToServer(resolvedPath);
    return guard && m_socket->state() != QLocalSocket::UnconnectedState;
}

void GreetdClient::disconnectFromSocket()
{
    if (m_closing) {
        return;
    }

    const uint64_t gen = ++m_connectionGeneration;
    const bool hadConnection = m_wasConnected;
    m_wasConnected = false;
    m_pendingRequest = PendingRequest::None;
    clearAndWipeQueue();
    resetReadState();

    m_closing = true;
    if (m_socket->state() != QLocalSocket::UnconnectedState) {
        m_socket->disconnectFromServer();
        if (m_socket->state() != QLocalSocket::UnconnectedState) {
            m_socket->abort();
        }
    }
    m_closing = false;

    if (hadConnection && m_connectionGeneration == gen) {
        Q_EMIT disconnected();
    }
}

void GreetdClient::createSession(const QString& username)
{
    QJsonObject obj;
    obj.insert(QLatin1String("type"), QStringLiteral("create_session"));
    obj.insert(QLatin1String("username"), username);

    enqueueJsonPayload(PendingRequest::CreateSession, QJsonDocument(obj).toJson(QJsonDocument::Compact), false);
}

void GreetdClient::postAuthMessageResponse(std::optional<QString> response)
{
    if (!response.has_value()) {
        QByteArray json("{\"type\":\"post_auth_message_response\",\"response\":null}");
        enqueueJsonPayload(PendingRequest::PostAuthResponse, std::move(json), false);
        return;
    }

    // Serialize secret response directly into a wiped QByteArray so plaintext
    // never enters QJsonObject or QCborContainerPrivate heap storage.
    QByteArray utf8 = response->toUtf8();
    wipeString(*response);

    QByteArray json;
    json.reserve(64 + utf8.size() * 2);
    json.append("{\"type\":\"post_auth_message_response\",\"response\":");
    appendJsonEscapedUtf8(json, utf8);
    json.append('}');
    wipeByteArray(utf8);

    enqueueJsonPayload(PendingRequest::PostAuthResponse, std::move(json), true);
}

void GreetdClient::startSession(const QStringList& cmd, const QStringList& env)
{
    QJsonObject obj;
    obj.insert(QLatin1String("type"), QStringLiteral("start_session"));
    obj.insert(QLatin1String("cmd"), QJsonArray::fromStringList(cmd));
    obj.insert(QLatin1String("env"), QJsonArray::fromStringList(env));

    enqueueJsonPayload(PendingRequest::StartSession, QJsonDocument(obj).toJson(QJsonDocument::Compact), false);
}

void GreetdClient::cancelSession()
{
    QJsonObject obj;
    obj.insert(QLatin1String("type"), QStringLiteral("cancel_session"));

    enqueueJsonPayload(PendingRequest::CancelSession, QJsonDocument(obj).toJson(QJsonDocument::Compact), false);
}

void GreetdClient::enqueueJsonPayload(PendingRequest kind, QByteArray json, bool containsSecret)
{
    if (static_cast<uint64_t>(json.size()) > kMaxFrameSize) {
        if (containsSecret) {
            wipeByteArray(json);
        }
        failProtocolAndDisconnect(QStringLiteral("Outgoing greetd request exceeds maximum frame size"));
        return;
    }

    if (m_socket->state() == QLocalSocket::UnconnectedState) {
        if (containsSecret) {
            wipeByteArray(json);
        }
        Q_EMIT protocolError(QStringLiteral("Cannot send request while disconnected from greetd"));
        return;
    }

    if (m_outgoing.size() >= kMaxQueuedRequests) {
        if (containsSecret) {
            wipeByteArray(json);
        }
        failProtocolAndDisconnect(QStringLiteral("Outgoing greetd request queue is full"));
        return;
    }

    QByteArray frame = encodeFrame(json);
    if (containsSecret) {
        wipeByteArray(json);
    }

    m_outgoing.enqueue(QueuedRequest{kind, std::move(frame), containsSecret});
    pumpQueue();
}

void GreetdClient::pumpQueue()
{
    if (m_closing || m_pendingRequest != PendingRequest::None || m_outgoing.isEmpty()) {
        return;
    }
    if (m_socket->state() != QLocalSocket::ConnectedState) {
        return;
    }

    QueuedRequest req = m_outgoing.dequeue();
    const qint64 written = m_socket->write(req.frame);
    const bool writeOk = (written == req.frame.size());
    if (req.containsSecret) {
        wipeByteArray(req.frame);
    }

    if (!writeOk) {
        failProtocolAndDisconnect(QStringLiteral("Failed to write frame to greetd socket"));
        return;
    }

    m_pendingRequest = req.kind;
    m_socket->flush();
}

void GreetdClient::handleConnected()
{
    const QPointer<GreetdClient> guard(this);
    m_wasConnected = true;
    Q_EMIT connected();
    if (!guard) {
        return;
    }
    pumpQueue();
}

void GreetdClient::handleReadyRead()
{
    const QPointer<GreetdClient> guard(this);
    const uint64_t gen = m_connectionGeneration;
    while (guard && !m_closing && m_connectionGeneration == gen && m_socket->bytesAvailable() > 0) {
        if (!m_hasHeader) {
            const qint64 needed = static_cast<qint64>(sizeof(uint32_t)) - m_headerBuffer.size();
            m_headerBuffer.append(m_socket->read(needed));
            if (m_headerBuffer.size() < static_cast<qsizetype>(sizeof(uint32_t))) {
                return;
            }

            uint32_t frameLen = 0;
            std::memcpy(&frameLen, m_headerBuffer.constData(), sizeof(uint32_t));
            m_headerBuffer.clear();

            if (frameLen == 0 || frameLen > kMaxFrameSize) {
                failProtocolAndDisconnect(QStringLiteral("Invalid greetd frame length: %1 bytes").arg(frameLen));
                return;
            }

            m_expectedPayloadSize = frameLen;
            m_payloadBuffer.clear();
            m_payloadBuffer.reserve(static_cast<qsizetype>(frameLen));
            m_hasHeader = true;
        }

        const qint64 remaining = static_cast<qint64>(m_expectedPayloadSize) - m_payloadBuffer.size();
        if (remaining > 0) {
            m_payloadBuffer.append(m_socket->read(remaining));
        }

        if (m_payloadBuffer.size() < static_cast<qsizetype>(m_expectedPayloadSize)) {
            return;
        }

        QByteArray completePayload = std::move(m_payloadBuffer);
        m_payloadBuffer.clear();
        m_expectedPayloadSize = 0;
        m_hasHeader = false;

        handleFrame(completePayload);
    }
}

void GreetdClient::handleFrame(const QByteArray& payload)
{
    const QPointer<GreetdClient> guard(this);
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        failProtocolAndDisconnect(QStringLiteral("Malformed JSON frame from greetd: %1").arg(parseError.errorString()));
        return;
    }

    const QJsonObject obj = doc.object();
    const QString type = obj.value(QLatin1String("type")).toString();
    const PendingRequest completed = m_pendingRequest;
    m_pendingRequest = PendingRequest::None;

    if (type == QLatin1String("success")) {
        switch (completed) {
        case PendingRequest::CreateSession:
        case PendingRequest::PostAuthResponse:
            Q_EMIT sessionCreated();
            break;
        case PendingRequest::StartSession:
            Q_EMIT sessionStarted();
            break;
        case PendingRequest::CancelSession:
            Q_EMIT sessionCancelled();
            break;
        case PendingRequest::None:
            failProtocolAndDisconnect(QStringLiteral("Unexpected success response from greetd"));
            return;
        }
        if (guard) {
            pumpQueue();
        }
        return;
    }

    if (type == QLatin1String("auth_message")) {
        if (completed != PendingRequest::CreateSession && completed != PendingRequest::PostAuthResponse) {
            failProtocolAndDisconnect(QStringLiteral("Unexpected auth_message response from greetd"));
            return;
        }
        const auto msgType = parseAuthMessageType(obj.value(QLatin1String("auth_message_type")).toString());
        if (!msgType) {
            failProtocolAndDisconnect(QStringLiteral("Unknown auth_message_type from greetd"));
            return;
        }
        const QString msgText = obj.value(QLatin1String("auth_message")).toString();
        Q_EMIT authMessageReceived(*msgType, msgText);
        if (guard) {
            pumpQueue();
        }
        return;
    }

    if (type == QLatin1String("error")) {
        if (completed == PendingRequest::None) {
            failProtocolAndDisconnect(QStringLiteral("Unexpected error response from greetd"));
            return;
        }
        const QString errorType = obj.value(QLatin1String("error_type")).toString();
        const QString description = obj.value(QLatin1String("description")).toString();
        if (errorType == QLatin1String("auth_error")) {
            Q_EMIT authError(description);
        } else if (errorType == QLatin1String("error")) {
            Q_EMIT protocolError(description);
        } else {
            failProtocolAndDisconnect(QStringLiteral("Unknown error_type from greetd"));
            return;
        }
        if (guard) {
            pumpQueue();
        }
        return;
    }

    failProtocolAndDisconnect(QStringLiteral("Unknown response type from greetd"));
}

void GreetdClient::handleDisconnected()
{
    if (m_closing) {
        return;
    }

    const QPointer<GreetdClient> guard(this);
    const uint64_t gen = ++m_connectionGeneration;
    const bool hadInFlightOrPartial =
        (m_pendingRequest != PendingRequest::None) || !m_headerBuffer.isEmpty() || m_hasHeader;
    const bool hadConnection = m_wasConnected;

    m_wasConnected = false;
    m_pendingRequest = PendingRequest::None;
    clearAndWipeQueue();
    resetReadState();

    if (hadInFlightOrPartial) {
        Q_EMIT protocolError(QStringLiteral("greetd closed the socket unexpectedly"));
        if (!guard || m_connectionGeneration != gen) {
            return;
        }
    }
    if (hadConnection && m_connectionGeneration == gen) {
        Q_EMIT disconnected();
    }
}

void GreetdClient::handleSocketError()
{
    if (m_closing) {
        return;
    }
    if (m_socket->error() == QLocalSocket::PeerClosedError) {
        // PeerClosedError is followed by QLocalSocket::disconnected().
        return;
    }
    failProtocolAndDisconnect(m_socket->errorString());
}

void GreetdClient::failProtocolAndDisconnect(const QString& reason)
{
    if (m_closing) {
        return;
    }

    const QPointer<GreetdClient> guard(this);
    const uint64_t gen = ++m_connectionGeneration;
    const bool hadConnection = m_wasConnected;
    m_wasConnected = false;
    m_pendingRequest = PendingRequest::None;
    clearAndWipeQueue();
    resetReadState();

    m_closing = true;
    if (m_socket->state() != QLocalSocket::UnconnectedState) {
        m_socket->abort();
    }
    m_closing = false;

    Q_EMIT protocolError(reason);
    if (!guard || m_connectionGeneration != gen) {
        return;
    }
    if (hadConnection) {
        Q_EMIT disconnected();
    }
}

void GreetdClient::clearAndWipeQueue()
{
    while (!m_outgoing.isEmpty()) {
        QueuedRequest req = m_outgoing.dequeue();
        if (req.containsSecret) {
            wipeByteArray(req.frame);
        }
    }
}

void GreetdClient::resetReadState()
{
    m_headerBuffer.clear();
    m_payloadBuffer.clear();
    m_expectedPayloadSize = 0;
    m_hasHeader = false;
}

} // namespace LanthornCore
