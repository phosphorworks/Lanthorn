// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/GreetdClient.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <cstdint>
#include <cstring>
#include <functional>

using namespace LanthornCore;

namespace {

QByteArray makeFrame(const QJsonObject& obj)
{
    const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    const auto len = static_cast<uint32_t>(payload.size());
    QByteArray frame(static_cast<qsizetype>(sizeof(uint32_t)) + payload.size(), '\0');
    std::memcpy(frame.data(), &len, sizeof(uint32_t));
    std::memcpy(frame.data() + sizeof(uint32_t), payload.constData(), static_cast<size_t>(payload.size()));
    return frame;
}

class FakeGreetdServer : public QObject
{
    Q_OBJECT

public:
    using Handler = std::function<void(QLocalSocket*, const QJsonObject&)>;

    explicit FakeGreetdServer(const QString& socketPath, Handler handler, QObject* parent = nullptr)
        : QObject(parent)
        , m_handler(std::move(handler))
    {
        QLocalServer::removeServer(socketPath);
        m_listening = m_server.listen(socketPath);
        connect(&m_server, &QLocalServer::newConnection, this, &FakeGreetdServer::onNewConnection);
    }

    [[nodiscard]] bool isListening() const
    {
        return m_listening;
    }

    [[nodiscard]] QList<QJsonObject> receivedRequests() const
    {
        return m_requests;
    }

    [[nodiscard]] QLocalSocket* clientSocket() const
    {
        return m_client;
    }

private Q_SLOTS:
    void onNewConnection()
    {
        m_client = m_server.nextPendingConnection();
        m_buf.clear();
        connect(m_client, &QLocalSocket::readyRead, this, [this]() {
            if (!m_client) {
                return;
            }
            m_buf.append(m_client->readAll());
            while (m_buf.size() >= static_cast<qsizetype>(sizeof(uint32_t))) {
                uint32_t len = 0;
                std::memcpy(&len, m_buf.constData(), sizeof(uint32_t));
                if (m_buf.size() < static_cast<qsizetype>(sizeof(uint32_t)) + static_cast<qsizetype>(len)) {
                    return;
                }
                const QByteArray payload =
                    m_buf.mid(static_cast<qsizetype>(sizeof(uint32_t)), static_cast<qsizetype>(len));
                m_buf.remove(0, static_cast<qsizetype>(sizeof(uint32_t)) + static_cast<qsizetype>(len));
                const QJsonObject obj = QJsonDocument::fromJson(payload).object();
                m_requests.append(obj);
                if (m_handler) {
                    m_handler(m_client, obj);
                }
            }
        });
    }

private:
    QLocalServer m_server;
    Handler m_handler;
    bool m_listening = false;
    QLocalSocket* m_client = nullptr;
    QByteArray m_buf;
    QList<QJsonObject> m_requests;
};

} // namespace

class TestGreetdClient : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void singleStepLoginAndStartSession()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sock = dir.filePath(QStringLiteral("greetd.sock"));

        FakeGreetdServer server(sock, [](QLocalSocket* s, const QJsonObject& req) {
            const QString type = req.value(QLatin1String("type")).toString();
            if (type == QLatin1String("create_session")) {
                QJsonObject resp;
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("secret"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("Password:"));
                s->write(makeFrame(resp));
            } else if (type == QLatin1String("post_auth_message_response")) {
                QJsonObject resp;
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
                s->write(makeFrame(resp));
            } else if (type == QLatin1String("start_session")) {
                QJsonObject resp;
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
                s->write(makeFrame(resp));
            }
            s->flush();
        });
        QVERIFY(server.isListening());

        GreetdClient client;
        QSignalSpy connectedSpy(&client, &GreetdClient::connected);
        QSignalSpy authMsgSpy(&client, &GreetdClient::authMessageReceived);
        QSignalSpy createdSpy(&client, &GreetdClient::sessionCreated);
        QSignalSpy startedSpy(&client, &GreetdClient::sessionStarted);

        QVERIFY(client.connectToSocket(sock));
        QTRY_COMPARE(connectedSpy.count(), 1);

        client.createSession(QStringLiteral("maya"));
        QTRY_COMPARE(authMsgSpy.count(), 1);
        QCOMPARE(authMsgSpy.at(0).at(0).value<AuthMessageType>(), AuthMessageType::Secret);
        QCOMPARE(authMsgSpy.at(0).at(1).toString(), QStringLiteral("Password:"));

        client.postAuthMessageResponse(QStringLiteral("correct-horse"));
        QTRY_COMPARE(createdSpy.count(), 1);

        client.startSession({QStringLiteral("phosphor-session")}, {QStringLiteral("XDG_SESSION_TYPE=wayland")});
        QTRY_COMPARE(startedSpy.count(), 1);

        QCOMPARE(server.receivedRequests().size(), 3);
        QCOMPARE(server.receivedRequests().at(0).value(QLatin1String("username")).toString(), QStringLiteral("maya"));
        QCOMPARE(server.receivedRequests().at(1).value(QLatin1String("response")).toString(),
                 QStringLiteral("correct-horse"));
        QCOMPARE(server.receivedRequests().at(2).value(QLatin1String("cmd")).toArray().at(0).toString(),
                 QStringLiteral("phosphor-session"));
    }

    void escapesSecretJsonSpecialCharacters()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sock = dir.filePath(QStringLiteral("greetd.sock"));

        FakeGreetdServer server(sock, [](QLocalSocket* s, const QJsonObject& req) {
            QJsonObject resp;
            if (req.value(QLatin1String("type")).toString() == QLatin1String("create_session")) {
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("secret"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("Password:"));
            } else {
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
            }
            s->write(makeFrame(resp));
            s->flush();
        });
        QVERIFY(server.isListening());

        GreetdClient client;
        QSignalSpy authMsgSpy(&client, &GreetdClient::authMessageReceived);
        QSignalSpy createdSpy(&client, &GreetdClient::sessionCreated);

        QVERIFY(client.connectToSocket(sock));
        client.createSession(QStringLiteral("maya"));
        QTRY_COMPARE(authMsgSpy.count(), 1);

        const QString trickySecret = QStringLiteral("p\"a\\s\ns\t") + QChar(0x01) + QStringLiteral("é");
        client.postAuthMessageResponse(trickySecret);
        QTRY_COMPARE(createdSpy.count(), 1);

        QCOMPARE(server.receivedRequests().size(), 2);
        QCOMPARE(server.receivedRequests().at(1).value(QLatin1String("response")).toString(), trickySecret);
    }

    void wrongPasswordAuthErrorAndCancelSession()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sock = dir.filePath(QStringLiteral("greetd.sock"));

        FakeGreetdServer server(sock, [](QLocalSocket* s, const QJsonObject& req) {
            const QString type = req.value(QLatin1String("type")).toString();
            if (type == QLatin1String("create_session")) {
                QJsonObject resp;
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("secret"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("Password:"));
                s->write(makeFrame(resp));
            } else if (type == QLatin1String("post_auth_message_response")) {
                QJsonObject resp;
                resp.insert(QLatin1String("type"), QStringLiteral("error"));
                resp.insert(QLatin1String("error_type"), QStringLiteral("auth_error"));
                resp.insert(QLatin1String("description"), QStringLiteral("Authentication failed"));
                s->write(makeFrame(resp));
            } else if (type == QLatin1String("cancel_session")) {
                QJsonObject resp;
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
                s->write(makeFrame(resp));
            }
            s->flush();
        });
        QVERIFY(server.isListening());

        GreetdClient client;
        QSignalSpy authErrSpy(&client, &GreetdClient::authError);
        QSignalSpy cancelledSpy(&client, &GreetdClient::sessionCancelled);
        QSignalSpy authMsgSpy(&client, &GreetdClient::authMessageReceived);

        QVERIFY(client.connectToSocket(sock));
        client.createSession(QStringLiteral("maya"));
        QTRY_COMPARE(authMsgSpy.count(), 1);

        client.postAuthMessageResponse(QStringLiteral("wrong"));
        QTRY_COMPARE(authErrSpy.count(), 1);
        QCOMPARE(authErrSpy.at(0).at(0).toString(), QStringLiteral("Authentication failed"));
        QVERIFY(client.isConnected());

        client.cancelSession();
        QTRY_COMPARE(cancelledSpy.count(), 1);
    }

    void multiStepPamAllMessageTypes()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sock = dir.filePath(QStringLiteral("greetd.sock"));

        int step = 0;
        FakeGreetdServer server(sock, [&step](QLocalSocket* s, const QJsonObject&) {
            QJsonObject resp;
            switch (step++) {
            case 0:
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("secret"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("Password:"));
                break;
            case 1:
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("visible"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("Verification code:"));
                break;
            case 2:
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("info"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("Token accepted"));
                break;
            case 3:
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("error"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("Password expires soon"));
                break;
            default:
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
                break;
            }
            s->write(makeFrame(resp));
            s->flush();
        });
        QVERIFY(server.isListening());

        GreetdClient client;
        QSignalSpy authMsgSpy(&client, &GreetdClient::authMessageReceived);
        QSignalSpy createdSpy(&client, &GreetdClient::sessionCreated);

        QVERIFY(client.connectToSocket(sock));
        client.createSession(QStringLiteral("tomas"));
        QTRY_COMPARE(authMsgSpy.count(), 1);
        QCOMPARE(authMsgSpy.at(0).at(0).value<AuthMessageType>(), AuthMessageType::Secret);

        client.postAuthMessageResponse(QStringLiteral("pw"));
        QTRY_COMPARE(authMsgSpy.count(), 2);
        QCOMPARE(authMsgSpy.at(1).at(0).value<AuthMessageType>(), AuthMessageType::Visible);

        client.postAuthMessageResponse(QStringLiteral("123456"));
        QTRY_COMPARE(authMsgSpy.count(), 3);
        QCOMPARE(authMsgSpy.at(2).at(0).value<AuthMessageType>(), AuthMessageType::Info);

        client.postAuthMessageResponse(std::nullopt);
        QTRY_COMPARE(authMsgSpy.count(), 4);
        QCOMPARE(authMsgSpy.at(3).at(0).value<AuthMessageType>(), AuthMessageType::Error);

        client.postAuthMessageResponse(std::nullopt);
        QTRY_COMPARE(createdSpy.count(), 1);

        QCOMPARE(server.receivedRequests().size(), 5);
        QVERIFY(server.receivedRequests().at(3).value(QLatin1String("response")).isNull());
        QVERIFY(server.receivedRequests().at(4).value(QLatin1String("response")).isNull());
    }

    void handlesFragmentedReads()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sock = dir.filePath(QStringLiteral("greetd.sock"));

        FakeGreetdServer server(sock, [](QLocalSocket* s, const QJsonObject&) {
            QJsonObject resp;
            resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
            resp.insert(QLatin1String("auth_message_type"), QStringLiteral("visible"));
            resp.insert(QLatin1String("auth_message"), QStringLiteral("Fragmented prompt"));
            const QByteArray full = makeFrame(resp);

            // Drip the frame in tiny chunks over separate event loop turns.
            for (qsizetype offset = 0; offset < full.size(); offset += 3) {
                const QByteArray chunk = full.mid(offset, 3);
                QTimer::singleShot(static_cast<int>(offset), s, [s, chunk]() {
                    s->write(chunk);
                    s->flush();
                });
            }
        });
        QVERIFY(server.isListening());

        GreetdClient client;
        QSignalSpy authMsgSpy(&client, &GreetdClient::authMessageReceived);
        QVERIFY(client.connectToSocket(sock));
        client.createSession(QStringLiteral("maya"));

        QTRY_COMPARE(authMsgSpy.count(), 1);
        QCOMPARE(authMsgSpy.at(0).at(1).toString(), QStringLiteral("Fragmented prompt"));
    }

    void rejectsOversizedIncomingAndOutgoingFrames()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sock = dir.filePath(QStringLiteral("greetd.sock"));

        FakeGreetdServer server(sock, [](QLocalSocket* s, const QJsonObject&) {
            const uint32_t huge = GreetdClient::kMaxFrameSize + 1u;
            QByteArray header(static_cast<qsizetype>(sizeof(uint32_t)), '\0');
            std::memcpy(header.data(), &huge, sizeof(uint32_t));
            s->write(header);
            s->flush();
        });
        QVERIFY(server.isListening());

        // 1. Oversized incoming frame.
        {
            GreetdClient client;
            QSignalSpy protoErrSpy(&client, &GreetdClient::protocolError);
            QSignalSpy disconnectedSpy(&client, &GreetdClient::disconnected);

            QVERIFY(client.connectToSocket(sock));
            client.createSession(QStringLiteral("maya"));

            QTRY_COMPARE(protoErrSpy.count(), 1);
            QTRY_COMPARE(disconnectedSpy.count(), 1);
            QTest::qWait(50);
            QCOMPARE(protoErrSpy.count(), 1);
            QCOMPARE(disconnectedSpy.count(), 1);
            QVERIFY(!client.isConnected());
        }

        // 2. Oversized outgoing createSession and startSession frames.
        const QString hugeText(static_cast<qsizetype>(GreetdClient::kMaxFrameSize) + 16, QLatin1Char('a'));
        {
            GreetdClient client;
            QSignalSpy connectedSpy(&client, &GreetdClient::connected);
            QSignalSpy protoErrSpy(&client, &GreetdClient::protocolError);
            QSignalSpy disconnectedSpy(&client, &GreetdClient::disconnected);

            QVERIFY(client.connectToSocket(sock));
            QTRY_COMPARE(connectedSpy.count(), 1);

            client.createSession(hugeText);
            QCOMPARE(protoErrSpy.count(), 1);
            QCOMPARE(disconnectedSpy.count(), 1);
            QVERIFY(!client.isConnected());
        }
        {
            GreetdClient client;
            QSignalSpy connectedSpy(&client, &GreetdClient::connected);
            QSignalSpy protoErrSpy(&client, &GreetdClient::protocolError);
            QSignalSpy disconnectedSpy(&client, &GreetdClient::disconnected);

            QVERIFY(client.connectToSocket(sock));
            QTRY_COMPARE(connectedSpy.count(), 1);

            client.startSession({hugeText}, {});
            QCOMPARE(protoErrSpy.count(), 1);
            QCOMPARE(disconnectedSpy.count(), 1);
            QVERIFY(!client.isConnected());
        }
    }

    void rejectsUnsolicitedErrorFrame()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sock = dir.filePath(QStringLiteral("greetd.sock"));

        FakeGreetdServer server(sock, [](QLocalSocket*, const QJsonObject&) { });
        QVERIFY(server.isListening());

        GreetdClient client;
        QSignalSpy connectedSpy(&client, &GreetdClient::connected);
        QSignalSpy protoErrSpy(&client, &GreetdClient::protocolError);
        QSignalSpy disconnectedSpy(&client, &GreetdClient::disconnected);

        QVERIFY(client.connectToSocket(sock));
        QTRY_COMPARE(connectedSpy.count(), 1);
        QTRY_VERIFY(server.clientSocket() != nullptr);

        QJsonObject unsolicited;
        unsolicited.insert(QLatin1String("type"), QStringLiteral("error"));
        unsolicited.insert(QLatin1String("error_type"), QStringLiteral("auth_error"));
        unsolicited.insert(QLatin1String("description"), QStringLiteral("Unsolicited"));
        server.clientSocket()->write(makeFrame(unsolicited));
        server.clientSocket()->flush();

        QTRY_COMPARE(protoErrSpy.count(), 1);
        QTRY_COMPARE(disconnectedSpy.count(), 1);
        QVERIFY(!client.isConnected());
    }

    void reportsSynchronousConnectFailureOnce()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString missingSock = dir.filePath(QStringLiteral("does-not-exist.sock"));

        GreetdClient client;
        QSignalSpy protoErrSpy(&client, &GreetdClient::protocolError);
        QVERIFY(!client.connectToSocket(missingSock));
        QCOMPARE(protoErrSpy.count(), 1);
        QVERIFY(!client.isConnected());
    }

    void handlesUnexpectedDisconnectCleanly()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sock = dir.filePath(QStringLiteral("greetd.sock"));

        FakeGreetdServer server(sock, [](QLocalSocket* s, const QJsonObject&) {
            s->disconnectFromServer();
        });
        QVERIFY(server.isListening());

        GreetdClient client;
        QSignalSpy protoErrSpy(&client, &GreetdClient::protocolError);
        QSignalSpy disconnectedSpy(&client, &GreetdClient::disconnected);

        QVERIFY(client.connectToSocket(sock));
        client.createSession(QStringLiteral("maya"));

        QTRY_COMPARE(disconnectedSpy.count(), 1);
        QCOMPARE(protoErrSpy.count(), 1);
        QTest::qWait(50);
        QCOMPARE(disconnectedSpy.count(), 1);
    }
};

QTEST_GUILESS_MAIN(TestGreetdClient)
#include "test_greetd_client.moc"
