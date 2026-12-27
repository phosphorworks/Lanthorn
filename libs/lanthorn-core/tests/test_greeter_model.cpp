// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/GreeterModel.h>

#include <QDir>
#include <QFile>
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
#include <sys/stat.h>
#include <unistd.h>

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

bool writeText(const QString& path, const QByteArray& content)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    return f.write(content) == content.size();
}

PathSecurityPolicy currentUserPolicy()
{
    PathSecurityPolicy policy;
    policy.requireOwner = true;
    policy.expectedOwnerUid = ::geteuid();
    policy.rejectGroupOrWorldWritable = true;
    policy.rejectSymlinks = true;
    return policy;
}

class FakeGreetd : public QObject
{
    Q_OBJECT

public:
    using Handler = std::function<void(QLocalSocket*, const QJsonObject&)>;

    explicit FakeGreetd(const QString& socketPath, Handler handler, QObject* parent = nullptr)
        : QObject(parent)
        , m_handler(std::move(handler))
    {
        QLocalServer::removeServer(socketPath);
        m_listening = m_server.listen(socketPath);
        connect(&m_server, &QLocalServer::newConnection, this, [this]() {
            QLocalSocket* client = m_server.nextPendingConnection();
            m_lastClient = client;
            auto buf = std::make_shared<QByteArray>();
            connect(client, &QLocalSocket::readyRead, this, [this, client, buf]() {
                buf->append(client->readAll());
                while (buf->size() >= static_cast<qsizetype>(sizeof(uint32_t))) {
                    uint32_t len = 0;
                    std::memcpy(&len, buf->constData(), sizeof(uint32_t));
                    if (buf->size() < static_cast<qsizetype>(sizeof(uint32_t)) + static_cast<qsizetype>(len)) {
                        return;
                    }
                    const QByteArray payload =
                        buf->mid(static_cast<qsizetype>(sizeof(uint32_t)), static_cast<qsizetype>(len));
                    buf->remove(0, static_cast<qsizetype>(sizeof(uint32_t)) + static_cast<qsizetype>(len));
                    const QJsonObject obj = QJsonDocument::fromJson(payload).object();
                    m_requests.append(obj);
                    if (m_handler) {
                        m_handler(client, obj);
                    }
                }
            });
        });
    }

    [[nodiscard]] bool isListening() const
    {
        return m_listening;
    }

    [[nodiscard]] const QList<QJsonObject>& requests() const
    {
        return m_requests;
    }

    [[nodiscard]] QLocalSocket* lastClient() const
    {
        return m_lastClient;
    }

private:
    QLocalServer m_server;
    Handler m_handler;
    bool m_listening = false;
    QLocalSocket* m_lastClient = nullptr;
    QList<QJsonObject> m_requests;
};

struct TestFixture
{
    QTemporaryDir temp;
    QString wlDir;
    QString x11Dir;
    QString stateDir;
    QString sockPath;

    bool init()
    {
        if (!temp.isValid()) {
            return false;
        }
        ::chmod(temp.path().toUtf8().constData(), 0755);
        wlDir = temp.filePath(QStringLiteral("wayland-sessions"));
        x11Dir = temp.filePath(QStringLiteral("xsessions"));
        stateDir = temp.filePath(QStringLiteral("state"));
        sockPath = temp.filePath(QStringLiteral("greetd.sock"));
        if (!QDir().mkpath(wlDir) || !QDir().mkpath(x11Dir) || !QDir().mkpath(stateDir)) {
            return false;
        }
        if (!writeText(wlDir + QStringLiteral("/phosphor.desktop"),
                       "[Desktop Entry]\n"
                       "Name=Phosphor\n"
                       "Exec=phosphor-session\n"
                       "DesktopNames=Phosphor;\n")) {
            return false;
        }
        if (!writeText(wlDir + QStringLiteral("/sway.desktop"),
                       "[Desktop Entry]\n"
                       "Name=Sway Wayland\n"
                       "Exec=/usr/bin/sway\n"
                       "DesktopNames=sway;\n")) {
            return false;
        }
        if (!writeText(x11Dir + QStringLiteral("/sway.desktop"),
                       "[Desktop Entry]\n"
                       "Name=Sway X11\n"
                       "Exec=/usr/bin/sway-x11\n"
                       "DesktopNames=sway-x11;\n")) {
            return false;
        }
        if (!writeText(x11Dir + QStringLiteral("/openbox.desktop"),
                       "[Desktop Entry]\n"
                       "Name=Openbox\n"
                       "Exec=/usr/bin/openbox-session\n"
                       "DesktopNames=Openbox;\n")) {
            return false;
        }
        return true;
    }

    void configureModel(GreeterModel& model, bool hideUsers = false) const
    {
        GreeterConfig cfg;
        cfg.layout = QStringLiteral("centered");
        cfg.hideUsers = hideUsers;
        cfg.modSearchPaths.clear();
        cfg.looksDir.clear();
        cfg.stateDir = stateDir;

        model.setConfig(cfg);
        model.setPathSecurityPolicy(currentUserPolicy());
        model.setSocketPath(sockPath);
        model.sessionCatalog().setWaylandDirs({wlDir});
        model.sessionCatalog().setX11Dirs({x11Dir});
        model.userCatalog().setAccountsProvider([]() -> std::expected<QList<UserEntry>, QString> {
            return QList<UserEntry>{
                UserEntry{.username = QStringLiteral("maya"),
                          .displayName = QStringLiteral("Maya Okafor"),
                          .uid = 1000},
                UserEntry{.username = QStringLiteral("tomas"),
                          .displayName = QStringLiteral("Tomas Lind"),
                          .uid = 1001},
            };
        });
        model.userCatalog().setActiveSessionsProvider([]() -> std::expected<QSet<QString>, QString> {
            return QSet<QString>{};
        });
    }
};

} // namespace

class TestGreeterModel : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void loginSuccessStartsSessionAndEmitsHandoffReady()
    {
        TestFixture fx;
        QVERIFY(fx.init());

        FakeGreetd server(fx.sockPath, [](QLocalSocket* s, const QJsonObject& req) {
            const QString type = req.value(QLatin1String("type")).toString();
            QJsonObject resp;
            if (type == QLatin1String("create_session")) {
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("secret"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("Password:"));
            } else if (type == QLatin1String("post_auth_message_response")) {
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
            } else if (type == QLatin1String("start_session")) {
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
            }
            s->write(makeFrame(resp));
            s->flush();
        });
        QVERIFY(server.isListening());

        GreeterModel model;
        fx.configureModel(model);
        QSignalSpy handoffSpy(&model, &GreeterModel::handoffReady);

        model.initialize();
        QCOMPARE(model.stage(), QStringLiteral("greeter"));
        QCOMPARE(model.entryMode(), QStringLiteral("list"));
        QCOMPARE(model.currentUsername(), QStringLiteral("maya"));
        QCOMPARE(model.currentSessionId(), QStringLiteral("wayland/phosphor"));

        model.submitResponse(QStringLiteral("s3cr3t"));
        QTRY_COMPARE(handoffSpy.count(), 1);
        QCOMPARE(model.stage(), QStringLiteral("session"));
        QCOMPARE(model.phase(), QStringLiteral("open"));

        QCOMPARE(server.requests().size(), 3);
        const QJsonObject startReq = server.requests().at(2);
        QCOMPARE(startReq.value(QLatin1String("type")).toString(), QStringLiteral("start_session"));
        QCOMPARE(startReq.value(QLatin1String("cmd")).toArray().at(0).toString(), QStringLiteral("phosphor-session"));

        const QJsonArray env = startReq.value(QLatin1String("env")).toArray();
        QStringList envList;
        for (const QJsonValue& v : env) {
            envList.append(v.toString());
        }
        QVERIFY(envList.contains(QStringLiteral("XDG_SESSION_TYPE=wayland")));
        QVERIFY(envList.contains(QStringLiteral("XDG_CURRENT_DESKTOP=Phosphor")));
    }

    void selectsCollidingWaylandAndX11SessionsIndependently()
    {
        TestFixture fx;
        QVERIFY(fx.init());

        FakeGreetd server(fx.sockPath, [](QLocalSocket* s, const QJsonObject& req) {
            const QString type = req.value(QLatin1String("type")).toString();
            QJsonObject resp;
            if (type == QLatin1String("create_session")) {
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

        GreeterModel model;
        fx.configureModel(model);
        QSignalSpy handoffSpy(&model, &GreeterModel::handoffReady);

        model.initialize();
        model.selectSession(QStringLiteral("x11/sway"));
        QCOMPARE(model.currentSessionId(), QStringLiteral("x11/sway"));

        model.submitResponse(QStringLiteral("pw"));
        QTRY_COMPARE(handoffSpy.count(), 1);

        QCOMPARE(server.requests().size(), 3);
        const QJsonObject startReq = server.requests().at(2);
        QCOMPARE(startReq.value(QLatin1String("cmd")).toArray().at(0).toString(), QStringLiteral("/usr/bin/sway-x11"));
        const QJsonArray env = startReq.value(QLatin1String("env")).toArray();
        QStringList envList;
        for (const QJsonValue& v : env) {
            envList.append(v.toString());
        }
        QVERIFY(envList.contains(QStringLiteral("XDG_SESSION_TYPE=x11")));
        QVERIFY(envList.contains(QStringLiteral("XDG_CURRENT_DESKTOP=sway-x11")));
    }

    void wrongPasswordShowsErrorAndAllowsImmediateRetry()
    {
        TestFixture fx;
        QVERIFY(fx.init());

        FakeGreetd server(fx.sockPath, [](QLocalSocket* s, const QJsonObject& req) {
            const QString type = req.value(QLatin1String("type")).toString();
            QJsonObject resp;
            if (type == QLatin1String("create_session")) {
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("secret"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("Password:"));
            } else if (type == QLatin1String("post_auth_message_response")) {
                if (req.value(QLatin1String("response")).toString() == QLatin1String("good-pass")) {
                    resp.insert(QLatin1String("type"), QStringLiteral("success"));
                } else {
                    resp.insert(QLatin1String("type"), QStringLiteral("error"));
                    resp.insert(QLatin1String("error_type"), QStringLiteral("auth_error"));
                    resp.insert(QLatin1String("description"), QStringLiteral("Wrong password"));
                }
            } else if (type == QLatin1String("start_session")) {
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
            }
            s->write(makeFrame(resp));
            s->flush();
        });
        QVERIFY(server.isListening());

        GreeterModel model;
        fx.configureModel(model);
        QSignalSpy refusedSpy(&model, &GreeterModel::refused);
        QSignalSpy handoffSpy(&model, &GreeterModel::handoffReady);

        model.initialize();
        model.submitResponse(QStringLiteral("bad-pass"));

        QTRY_COMPARE(refusedSpy.count(), 1);
        QCOMPARE(model.phase(), QStringLiteral("error"));
        QCOMPARE(model.message(), QStringLiteral("Wrong password"));
        QCOMPARE(model.messageKind(), QStringLiteral("error"));
        QVERIFY(model.completedPrompts().isEmpty());

        model.clearErrorOnEdit();
        QCOMPARE(model.phase(), QStringLiteral("idle"));

        model.submitResponse(QStringLiteral("good-pass"));
        QTRY_COMPARE(handoffSpy.count(), 1);
        QCOMPARE(model.stage(), QStringLiteral("session"));
    }

    void multiStepPamTracksCompletedPromptsAndAutoAcksInfoAndError()
    {
        TestFixture fx;
        QVERIFY(fx.init());

        int step = 0;
        FakeGreetd server(fx.sockPath, [&step](QLocalSocket* s, const QJsonObject& req) {
            const QString type = req.value(QLatin1String("type")).toString();
            QJsonObject resp;
            if (type == QLatin1String("start_session")) {
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
            } else {
                switch (step++) {
                case 0:
                    resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                    resp.insert(QLatin1String("auth_message_type"), QStringLiteral("secret"));
                    resp.insert(QLatin1String("auth_message"), QStringLiteral("Password:"));
                    break;
                case 1:
                    resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                    resp.insert(QLatin1String("auth_message_type"), QStringLiteral("visible"));
                    resp.insert(QLatin1String("auth_message"), QStringLiteral("One-time code:"));
                    break;
                case 2:
                    resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                    resp.insert(QLatin1String("auth_message_type"), QStringLiteral("info"));
                    resp.insert(QLatin1String("auth_message"), QStringLiteral("Touch security key"));
                    break;
                case 3:
                    resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                    resp.insert(QLatin1String("auth_message_type"), QStringLiteral("error"));
                    resp.insert(QLatin1String("auth_message"), QStringLiteral("Key firmware notice"));
                    break;
                default:
                    resp.insert(QLatin1String("type"), QStringLiteral("success"));
                    break;
                }
            }
            s->write(makeFrame(resp));
            s->flush();
        });
        QVERIFY(server.isListening());

        GreeterModel model;
        fx.configureModel(model);
        QSignalSpy handoffSpy(&model, &GreeterModel::handoffReady);

        model.initialize();
        model.submitUsername(QStringLiteral("tomas"));

        QTRY_COMPARE(model.phase(), QStringLiteral("idle"));
        QCOMPARE(model.promptText(), QStringLiteral("Password:"));
        QVERIFY(model.promptSecret());

        model.submitResponse(QStringLiteral("pw1"));
        QTRY_COMPARE(model.promptText(), QStringLiteral("One-time code:"));
        QCOMPARE(model.phase(), QStringLiteral("idle"));
        QVERIFY(!model.promptSecret());
        QCOMPARE(model.completedPrompts(), QVariantList({QStringLiteral("Password:")}));

        model.submitResponse(QStringLiteral("987654"));
        QTRY_COMPARE(handoffSpy.count(), 1);
        QCOMPARE(model.completedPrompts(),
                 QVariantList({QStringLiteral("Password:"), QStringLiteral("One-time code:")}));
        QCOMPARE(model.message(), QStringLiteral("Key firmware notice"));
        QCOMPARE(model.messageKind(), QStringLiteral("error"));

        // Requests: create_session, resp(pw1), resp(987654), ack(null) for info, ack(null) for error, start_session.
        QCOMPARE(server.requests().size(), 6);
        QVERIFY(server.requests().at(3).value(QLatin1String("response")).isNull());
        QVERIFY(server.requests().at(4).value(QLatin1String("response")).isNull());
    }

    void cancelAuthDuringInFlightCheckingIgnoresStaleReply()
    {
        TestFixture fx;
        QVERIFY(fx.init());

        FakeGreetd server(fx.sockPath, [](QLocalSocket* s, const QJsonObject& req) {
            const QString type = req.value(QLatin1String("type")).toString();
            if (type == QLatin1String("create_session")) {
                // Delay the reply so cancelAuth() runs while checking is in flight.
                QTimer::singleShot(30, s, [s]() {
                    QJsonObject resp;
                    resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                    resp.insert(QLatin1String("auth_message_type"), QStringLiteral("visible"));
                    resp.insert(QLatin1String("auth_message"), QStringLiteral("Stale prompt"));
                    s->write(makeFrame(resp));
                    s->flush();
                });
            } else if (type == QLatin1String("cancel_session")) {
                QJsonObject resp;
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
                s->write(makeFrame(resp));
                s->flush();
            }
        });
        QVERIFY(server.isListening());

        GreeterModel model;
        fx.configureModel(model);
        QSignalSpy handoffSpy(&model, &GreeterModel::handoffReady);

        model.initialize();
        model.submitUsername(QStringLiteral("maya"));
        QCOMPARE(model.phase(), QStringLiteral("checking"));

        model.cancelAuth();
        QCOMPARE(model.phase(), QStringLiteral("idle"));
        QCOMPARE(model.promptText(), QStringLiteral("Password"));

        QTest::qWait(80);
        // Stale delayed auth_message must not overwrite the reset state.
        QCOMPARE(model.phase(), QStringLiteral("idle"));
        QCOMPARE(model.promptText(), QStringLiteral("Password"));
        QVERIFY(model.promptSecret());
        QCOMPARE(handoffSpy.count(), 0);
    }

    void cancelAuthThenImmediateUserSwitchIgnoresStaleReplyAndLogsInNewUser()
    {
        TestFixture fx;
        QVERIFY(fx.init());

        FakeGreetd server(fx.sockPath, [](QLocalSocket* s, const QJsonObject& req) {
            const QString type = req.value(QLatin1String("type")).toString();
            if (type == QLatin1String("create_session")) {
                const QString user = req.value(QLatin1String("username")).toString();
                if (user == QLatin1String("maya")) {
                    // Delay user A's reply so cancelAuth() and user B's submitUsername() run first.
                    QTimer::singleShot(30, s, [s]() {
                        QJsonObject resp;
                        resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                        resp.insert(QLatin1String("auth_message_type"), QStringLiteral("visible"));
                        resp.insert(QLatin1String("auth_message"), QStringLiteral("Stale prompt for maya"));
                        s->write(makeFrame(resp));
                        s->flush();
                    });
                } else {
                    QJsonObject resp;
                    resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                    resp.insert(QLatin1String("auth_message_type"), QStringLiteral("secret"));
                    resp.insert(QLatin1String("auth_message"), QStringLiteral("Password for tomas:"));
                    s->write(makeFrame(resp));
                    s->flush();
                }
            } else if (type == QLatin1String("cancel_session")) {
                QJsonObject resp;
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
                s->write(makeFrame(resp));
                s->flush();
            } else if (type == QLatin1String("post_auth_message_response") || type == QLatin1String("start_session")) {
                QJsonObject resp;
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
                s->write(makeFrame(resp));
                s->flush();
            }
        });
        QVERIFY(server.isListening());

        GreeterModel model;
        fx.configureModel(model);
        QSignalSpy handoffSpy(&model, &GreeterModel::handoffReady);

        model.initialize();
        model.submitUsername(QStringLiteral("maya"));
        QCOMPARE(model.phase(), QStringLiteral("checking"));

        model.cancelAuth();
        model.submitUsername(QStringLiteral("tomas"));
        QCOMPARE(model.currentUsername(), QStringLiteral("tomas"));
        QCOMPARE(model.phase(), QStringLiteral("checking"));

        // Stale reply for maya must be dropped behind the cancel barrier. Tomas receives his prompt.
        QTRY_COMPARE(model.promptText(), QStringLiteral("Password for tomas:"));
        QCOMPARE(model.phase(), QStringLiteral("idle"));
        QVERIFY(model.promptSecret());

        model.submitResponse(QStringLiteral("tomas-pw"));
        QTRY_COMPARE(handoffSpy.count(), 1);
        QCOMPARE(model.stage(), QStringLiteral("session"));
    }

    void disconnectMidPamResetsPromptAndCompletedPrompts()
    {
        TestFixture fx;
        QVERIFY(fx.init());

        int step = 0;
        FakeGreetd server(fx.sockPath, [&step](QLocalSocket* s, const QJsonObject&) {
            QJsonObject resp;
            if (step == 0) {
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("secret"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("Password:"));
            } else {
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("visible"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("OTP:"));
            }
            ++step;
            s->write(makeFrame(resp));
            s->flush();
        });
        QVERIFY(server.isListening());

        GreeterModel model;
        fx.configureModel(model);
        model.initialize();

        model.submitUsername(QStringLiteral("tomas"));
        QTRY_COMPARE(model.phase(), QStringLiteral("idle"));
        model.submitResponse(QStringLiteral("pw"));
        QTRY_COMPARE(model.promptText(), QStringLiteral("OTP:"));
        QCOMPARE(model.completedPrompts(), QVariantList({QStringLiteral("Password:")}));

        QVERIFY(server.lastClient() != nullptr);
        server.lastClient()->disconnectFromServer();

        QTRY_VERIFY(model.completedPrompts().isEmpty());
        QCOMPARE(model.promptText(), QStringLiteral("Password"));
        QVERIFY(model.promptSecret());
        QCOMPARE(model.phase(), QStringLiteral("idle"));
    }

    void hideUsersManualUsernameModeAndPerUserLastSessionRestore()
    {
        TestFixture fx;
        QVERIFY(fx.init());

        // Pre-seed per-user last sessions.
        LastSessionStore store(fx.stateDir);
        QVERIFY(store.setLastSessionForUser(QStringLiteral("tomas"), QStringLiteral("x11/openbox")).has_value());

        FakeGreetd server(fx.sockPath, [](QLocalSocket* s, const QJsonObject& req) {
            const QString type = req.value(QLatin1String("type")).toString();
            QJsonObject resp;
            if (type == QLatin1String("create_session")) {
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

        // 1. hideUsers -> entryMode == "name", empty users, manual submitUsername restores last session.
        GreeterModel hiddenModel;
        fx.configureModel(hiddenModel, true);
        QSignalSpy handoffSpy(&hiddenModel, &GreeterModel::handoffReady);

        hiddenModel.initialize();
        QCOMPARE(hiddenModel.entryMode(), QStringLiteral("name"));
        QVERIFY(hiddenModel.users().isEmpty());
        QVERIFY(hiddenModel.currentUsername().isEmpty());

        hiddenModel.submitUsername(QStringLiteral("tomas"));
        QCOMPARE(hiddenModel.currentUsername(), QStringLiteral("tomas"));
        QCOMPARE(hiddenModel.currentSessionId(), QStringLiteral("x11/openbox"));

        QTRY_COMPARE(hiddenModel.phase(), QStringLiteral("idle"));
        hiddenModel.submitResponse(QStringLiteral("pw"));
        QTRY_COMPARE(handoffSpy.count(), 1);

        // 2. List mode switching users restores each user's saved session.
        GreeterModel listModel;
        fx.configureModel(listModel, false);
        listModel.initialize();
        QCOMPARE(listModel.currentUsername(), QStringLiteral("maya"));
        QCOMPARE(listModel.currentSessionId(), QStringLiteral("wayland/phosphor"));

        listModel.selectUser(QStringLiteral("tomas"));
        QCOMPARE(listModel.currentUsername(), QStringLiteral("tomas"));
        QCOMPARE(listModel.currentSessionId(), QStringLiteral("x11/openbox"));
    }

    void modLoadFailureSwitchesToFallbackAndAccessibilityWritePropertiesPersist()
    {
        TestFixture fx;
        QVERIFY(fx.init());

        GreeterModel model;
        fx.configureModel(model);
        model.setSocketPath(QString());
        model.initialize();

        QCOMPARE(model.activeLayoutId(), QStringLiteral("centered"));
        model.reportModLoadFailure(QStringLiteral("tide"), QStringLiteral("QML component error"));
        QCOMPARE(model.activeLayoutId(), QStringLiteral("fallback"));
        QCOMPARE(model.failedModName(), QStringLiteral("tide"));
        QCOMPARE(model.failedModError(), QStringLiteral("QML component error"));
        // Built-in "centered" must not be poisoned when a mod fails to load.
        QVERIFY(!model.registry().isLayoutFailed(QStringLiteral("centered")));

        // Verify Q_PROPERTY WRITE accessors work via QObject::setProperty.
        QVERIFY(model.setProperty("largeText", true));
        QVERIFY(model.setProperty("highContrast", true));
        QVERIFY(model.setProperty("reducedMotion", true));
        QVERIFY(model.setProperty("screenReader", true));
        QVERIFY(model.setProperty("screenKeyboard", false));

        GreeterModel reloaded;
        fx.configureModel(reloaded);
        reloaded.setSocketPath(QString());
        reloaded.initialize();
        QVERIFY(reloaded.largeText());
        QVERIFY(reloaded.highContrast());
        QVERIFY(reloaded.reducedMotion());
        QVERIFY(reloaded.screenReader());
        QVERIFY(!reloaded.screenKeyboard());
    }
};

QTEST_GUILESS_MAIN(TestGreeterModel)
#include "test_greeter_model.moc"
