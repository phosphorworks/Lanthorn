// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#include "GreeterAppController.h"
#include "OutputWindowManager.h"

#include <LanthornCore/GreeterRegistry.h>
#include <PhosphorDesign/Fonts.h>
#include <PhosphorServiceNetwork/QmlRegistration.h>
#include <PhosphorServiceSession/QmlRegistration.h>
#include <PhosphorServiceUPower/QmlRegistration.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QtQml/QQmlExtensionPlugin>

#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

Q_IMPORT_QML_PLUGIN(org_phosphor_works_lanthornPlugin)
Q_IMPORT_QML_PLUGIN(Phosphor_DesignPlugin)
Q_IMPORT_QML_PLUGIN(Phosphor_PowerPlugin)
Q_IMPORT_QML_PLUGIN(org_phosphor_surfacePlugin)

namespace {

QByteArray makeGreetdFrame(const QJsonObject& obj)
{
    const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    const auto len = static_cast<uint32_t>(payload.size());
    QByteArray frame(static_cast<qsizetype>(sizeof(uint32_t)) + payload.size(), '\0');
    std::memcpy(frame.data(), &len, sizeof(uint32_t));
    std::memcpy(frame.data() + sizeof(uint32_t), payload.constData(), static_cast<size_t>(payload.size()));
    return frame;
}

bool writeFileMode(const QString& path, const QByteArray& content, mode_t mode = 0644)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (f.write(content) != content.size()) {
        return false;
    }
    f.close();
    return ::chmod(path.toUtf8().constData(), mode) == 0;
}

LanthornCore::PathSecurityPolicy currentUserPolicy()
{
    LanthornCore::PathSecurityPolicy policy;
    policy.requireOwner = true;
    policy.expectedOwnerUid = ::geteuid();
    policy.rejectGroupOrWorldWritable = true;
    policy.rejectSymlinks = true;
    return policy;
}

void stopProcessCleanly(QProcess& proc)
{
    if (proc.state() == QProcess::NotRunning) {
        return;
    }
    proc.terminate();
    if (!proc.waitForFinished(3000)) {
        proc.kill();
        proc.waitForFinished(2000);
    }
}

/// Builds a strictly isolated child environment inside @p rootDir so spawned
/// `lanthorn` and `phosphor` processes never inherit host desktop buses,
/// theme plugins, placement sockets, or user XDG directories.
QProcessEnvironment isolatedChildEnvironment(const QString& rootDir)
{
    const QString homeDir = QDir(rootDir).filePath(QStringLiteral("home"));
    const QString cfgDir = QDir(rootDir).filePath(QStringLiteral("xdg-config"));
    const QString dataDir = QDir(rootDir).filePath(QStringLiteral("xdg-data"));
    const QString cacheDir = QDir(rootDir).filePath(QStringLiteral("xdg-cache"));
    const QString stateDir = QDir(rootDir).filePath(QStringLiteral("xdg-state"));
    const QString noBusSock = QDir(rootDir).filePath(QStringLiteral("no-system-bus.sock"));
    QDir().mkpath(homeDir);
    QDir().mkpath(cfgDir);
    QDir().mkpath(dataDir);
    QDir().mkpath(cacheDir);
    QDir().mkpath(stateDir);

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("QT_QPA_PLATFORM"));
    env.remove(QStringLiteral("QT_QUICK_BACKEND"));
    env.remove(QStringLiteral("PHOSPHOR_PLACEMENT_SOCKET"));
    env.remove(QStringLiteral("PHOSPHOR_APPEARANCE_SOCKET"));
    env.remove(QStringLiteral("PHOSPHOR_SOCKET"));
    env.remove(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"));
    env.remove(QStringLiteral("WAYLAND_DISPLAY"));
    env.remove(QStringLiteral("DISPLAY"));
    env.remove(QStringLiteral("GREETD_SOCK"));

    env.insert(QStringLiteral("QT_QPA_PLATFORMTHEME"), QStringLiteral("generic"));
    env.insert(QStringLiteral("DBUS_SYSTEM_BUS_ADDRESS"), QStringLiteral("unix:path=") + noBusSock);
    env.insert(QStringLiteral("HOME"), homeDir);
    env.insert(QStringLiteral("XDG_CONFIG_HOME"), cfgDir);
    env.insert(QStringLiteral("XDG_DATA_HOME"), dataDir);
    env.insert(QStringLiteral("XDG_CACHE_HOME"), cacheDir);
    env.insert(QStringLiteral("XDG_STATE_HOME"), stateDir);
    return env;
}

class FakeGreetdServer : public QObject
{
    Q_OBJECT

public:
    using Handler = std::function<void(QLocalSocket*, const QJsonObject&)>;

    FakeGreetdServer(const QString& socketPath, Handler handler = {}, QObject* parent = nullptr)
        : QObject(parent)
        , m_handler(std::move(handler))
    {
        QLocalServer::removeServer(socketPath);
        m_listening = m_server.listen(socketPath);
        connect(&m_server, &QLocalServer::newConnection, this, [this]() {
            QLocalSocket* client = m_server.nextPendingConnection();
            ++m_clientCount;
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

    [[nodiscard]] bool isListening() const noexcept
    {
        return m_listening;
    }

    [[nodiscard]] int clientCount() const noexcept
    {
        return m_clientCount;
    }

    [[nodiscard]] const QList<QJsonObject>& requests() const noexcept
    {
        return m_requests;
    }

private:
    QLocalServer m_server;
    Handler m_handler;
    bool m_listening = false;
    int m_clientCount = 0;
    QList<QJsonObject> m_requests;
};

} // namespace

class TestKioskIntegration : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QCoreApplication::instance()->setProperty("phosphorFollowDesktop", false);
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        (void)PhosphorDesign::registerFonts();
        PhosphorServiceSession::registerQmlTypes();
        PhosphorServiceUPower::registerQmlTypes();
        PhosphorServiceNetwork::registerQmlTypes();
    }

    void exportLookCliRoundTrip()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString srcWallpaper = temp.filePath(QStringLiteral("source-bg.png"));
        const QByteArray wpBytes = QByteArrayLiteral("\x89PNG\r\n\x1a\nCLI_TEST_IMAGE");
        QVERIFY(writeFileMode(srcWallpaper, wpBytes, 0600));

        const QString presetPath = temp.filePath(QStringLiteral("preset.json"));
        const QJsonObject preset{
            {QStringLiteral("version"), 1},
            {QStringLiteral("settings"),
             QJsonObject{
                 {QStringLiteral("palette"), QStringLiteral("wallpaper")},
                 {QStringLiteral("wallpapers"),
                  QJsonObject{
                      {QString(),
                       QJsonObject{
                           {QStringLiteral("path"), srcWallpaper},
                           {QStringLiteral("fit"), QStringLiteral("fill")},
                       }},
                  }},
             }},
        };
        QVERIFY(writeFileMode(presetPath, QJsonDocument(preset).toJson(QJsonDocument::Indented), 0600));

        const QString targetDir = temp.filePath(QStringLiteral("exported-look"));

        QProcess proc;
        const auto guard = qScopeGuard([&proc]() {
            stopProcessCleanly(proc);
        });
        proc.setProcessEnvironment(isolatedChildEnvironment(temp.path()));
        proc.start(QStringLiteral(LANTHORN_BIN_PATH),
                   {QStringLiteral("--export-look"), presetPath, QStringLiteral("--target"), targetDir});
        QVERIFY2(proc.waitForFinished(10000), qPrintable(proc.errorString()));
        QCOMPARE(proc.exitStatus(), QProcess::NormalExit);
        QCOMPARE(proc.exitCode(), 0);

        const QString exportedAppearance = QDir(targetDir).filePath(QStringLiteral("appearance.json"));
        const QString exportedWallpaper = QDir(targetDir).filePath(QStringLiteral("wallpaper.png"));
        QVERIFY(QFileInfo::exists(exportedAppearance));
        QVERIFY(QFileInfo::exists(exportedWallpaper));

        QFile appFile(exportedAppearance);
        QVERIFY(appFile.open(QIODevice::ReadOnly));
        const QJsonObject exportedObj = QJsonDocument::fromJson(appFile.readAll()).object();
        QCOMPARE(exportedObj.value(QLatin1String("version")).toInt(), 1);
        QCOMPARE(exportedObj.value(QLatin1String("settings"))
                     .toObject()
                     .value(QLatin1String("wallpapers"))
                     .toObject()
                     .value(QString())
                     .toObject()
                     .value(QLatin1String("path"))
                     .toString(),
                 QFileInfo(exportedWallpaper).canonicalFilePath());

        // Missing --target fails cleanly with non-zero exit code.
        QProcess badProc;
        const auto badGuard = qScopeGuard([&badProc]() {
            stopProcessCleanly(badProc);
        });
        badProc.setProcessEnvironment(isolatedChildEnvironment(temp.path()));
        badProc.start(QStringLiteral(LANTHORN_BIN_PATH), {QStringLiteral("--export-look"), presetPath});
        QVERIFY(badProc.waitForFinished(10000));
        QCOMPARE(badProc.exitStatus(), QProcess::NormalExit);
        QCOMPARE(badProc.exitCode(), 1);
        QVERIFY(!badProc.readAllStandardError().isEmpty());
    }

    void headlessBinaryWithBrokenModConnectsToFakeGreetdWithoutCrashing()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString sockPath = temp.filePath(QStringLiteral("greetd-headless.sock"));
        FakeGreetdServer server(sockPath);
        QVERIFY(server.isListening());

        const QString cfgPath = temp.filePath(QStringLiteral("unvetted-config.json"));
        QVERIFY(writeFileMode(cfgPath, R"({"layout":"nonexistent-mod","modSearchPaths":[]})"));

        QProcess proc;
        const auto guard = qScopeGuard([&proc]() {
            stopProcessCleanly(proc);
        });

        QProcessEnvironment env = isolatedChildEnvironment(temp.path());
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("QT_QUICK_BACKEND"), QStringLiteral("software"));
        proc.setProcessEnvironment(env);

        proc.start(QStringLiteral(LANTHORN_BIN_PATH),
                   {QStringLiteral("--config"), cfgPath, QStringLiteral("--socket"), sockPath,
                    QStringLiteral("--layout"), QStringLiteral("broken-nonexistent-mod")});
        QVERIFY2(proc.waitForStarted(5000), qPrintable(proc.errorString()));

        // Real lanthorn binary boots, loads Fallback.qml cleanly, and connects to fake greetd.
        QTRY_VERIFY_WITH_TIMEOUT(server.clientCount() >= 1, 10000);
        QCOMPARE(proc.state(), QProcess::Running);

        stopProcessCleanly(proc);
        QCOMPARE(proc.state(), QProcess::NotRunning);
    }

    void endToEndLoginRetryMultiStepSessionAndFallbackUi()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString wlDir = temp.filePath(QStringLiteral("wayland-sessions"));
        const QString x11Dir = temp.filePath(QStringLiteral("xsessions"));
        const QString stateDir = temp.filePath(QStringLiteral("state"));
        const QString sockPath = temp.filePath(QStringLiteral("greetd-e2e.sock"));
        QVERIFY(QDir().mkpath(wlDir));
        QVERIFY(QDir().mkpath(x11Dir));
        QVERIFY(QDir().mkpath(stateDir));
        QVERIFY(
            writeFileMode(wlDir + QStringLiteral("/phosphor.desktop"),
                          "[Desktop Entry]\nName=Phosphor\nExec=/usr/bin/phosphor-session\nDesktopNames=Phosphor;\n"));
        QVERIFY(writeFileMode(wlDir + QStringLiteral("/sway.desktop"),
                              "[Desktop Entry]\nName=Sway\nExec=/usr/bin/sway\nDesktopNames=sway;\n"));

        const QString cfgPath = temp.filePath(QStringLiteral("config.json"));
        QVERIFY(writeFileMode(
            cfgPath,
            QStringLiteral(R"({"layout":"centered","modSearchPaths":[],"shaderPackPaths":[],"stateDir":"%1"})")
                .arg(stateDir)
                .toUtf8()));

        int pamStep = 0;
        QStringList startedCmd;
        QStringList startedEnv;
        FakeGreetdServer server(
            sockPath, [&pamStep, &startedCmd, &startedEnv](QLocalSocket* s, const QJsonObject& req) {
                const QString type = req.value(QLatin1String("type")).toString();
                QJsonObject resp;
                if (type == QLatin1String("create_session")) {
                    pamStep = 0;
                    resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                    resp.insert(QLatin1String("auth_message_type"), QStringLiteral("secret"));
                    resp.insert(QLatin1String("auth_message"), QStringLiteral("Password"));
                } else if (type == QLatin1String("post_auth_message_response")) {
                    const QString answer = req.value(QLatin1String("response")).toString();
                    if (pamStep == 0) {
                        if (answer == QLatin1String("bad-pass")) {
                            resp.insert(QLatin1String("type"), QStringLiteral("error"));
                            resp.insert(QLatin1String("error_type"), QStringLiteral("auth_error"));
                            resp.insert(QLatin1String("description"), QStringLiteral("Incorrect password"));
                        } else {
                            pamStep = 1;
                            resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                            resp.insert(QLatin1String("auth_message_type"), QStringLiteral("visible"));
                            resp.insert(QLatin1String("auth_message"), QStringLiteral("OTP code"));
                        }
                    } else if (pamStep == 1) {
                        pamStep = 2;
                        resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                        resp.insert(QLatin1String("auth_message_type"), QStringLiteral("info"));
                        resp.insert(QLatin1String("auth_message"), QStringLiteral("Verified second factor"));
                    } else if (pamStep == 2) {
                        pamStep = 3;
                        resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                        resp.insert(QLatin1String("auth_message_type"), QStringLiteral("error"));
                        resp.insert(QLatin1String("auth_message"), QStringLiteral("Password expires soon"));
                    } else {
                        resp.insert(QLatin1String("type"), QStringLiteral("success"));
                    }
                } else if (type == QLatin1String("start_session")) {
                    startedCmd.clear();
                    for (const QJsonValue& v : req.value(QLatin1String("cmd")).toArray()) {
                        startedCmd.append(v.toString());
                    }
                    startedEnv.clear();
                    for (const QJsonValue& v : req.value(QLatin1String("env")).toArray()) {
                        startedEnv.append(v.toString());
                    }
                    resp.insert(QLatin1String("type"), QStringLiteral("success"));
                } else if (type == QLatin1String("cancel_session")) {
                    resp.insert(QLatin1String("type"), QStringLiteral("success"));
                }
                s->write(makeGreetdFrame(resp));
                s->flush();
            });
        QVERIFY(server.isListening());

        // Scenario A: Session selection + wrong password -> retry -> multi-step PAM -> handoffCompleted.
        {
            LanthornApp::GreeterAppController controller;
            controller.model().sessionCatalog().setWaylandDirs({wlDir});
            controller.model().sessionCatalog().setX11Dirs({x11Dir});
            controller.model().userCatalog().setAccountsProvider(
                []() -> std::expected<QList<LanthornCore::UserEntry>, QString> {
                    return QList<LanthornCore::UserEntry>{
                        LanthornCore::UserEntry{.username = QStringLiteral("maya"),
                                                .displayName = QStringLiteral("Maya Okafor"),
                                                .uid = 1000},
                    };
                });
            controller.model().userCatalog().setActiveSessionsProvider([]() -> std::expected<QSet<QString>, QString> {
                return QSet<QString>{};
            });

            LanthornApp::GreeterAppController::InitOptions initOpts;
            initOpts.configPath = cfgPath;
            initOpts.socketPath = sockPath;
            initOpts.connectSystemServices = false;
            initOpts.connectKioskBridge = false;
            initOpts.startClock = false;
            initOpts.pathPolicy = currentUserPolicy();
            controller.initialize(initOpts);
            controller.setAnimated(false);

            QQmlEngine engine;
            LanthornApp::OutputWindowManager manager(&engine, &controller);
            LanthornApp::OutputWindowManager::Options winOpts;
            winOpts.forceWindowed = true;
            winOpts.fallbackWindowSize = QSize(1280, 800);
            winOpts.showWindows = true;
            QVERIFY(manager.start(winOpts));
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

            // Pick Sway session instead of default Phosphor.
            controller.selectSession(QStringLiteral("wayland/sway"));
            QCOMPARE(controller.currentSessionId(), QStringLiteral("wayland/sway"));

            QSignalSpy refusedSpy(&controller, &LanthornApp::GreeterAppController::refused);
            QSignalSpy handoffSpy(&controller, &LanthornApp::GreeterAppController::handoffCompleted);

            // Wrong password.
            controller.setDraft(QStringLiteral("bad-pass"));
            controller.submit();
            QTRY_COMPARE(refusedSpy.count(), 1);
            QCOMPARE(controller.phase(), QStringLiteral("error"));

            // Retry with valid password -> advances to visible OTP prompt.
            controller.setDraft(QStringLiteral("good-pass"));
            controller.submit();
            QTRY_COMPARE(controller.promptText(), QStringLiteral("OTP code"));
            QVERIFY(!controller.promptSecret());

            // Submit OTP -> info + error PAM notices auto-ack -> start_session -> handoffCompleted.
            controller.setDraft(QStringLiteral("123456"));
            controller.submit();
            QTRY_COMPARE(handoffSpy.count(), 1);
            QCOMPARE(controller.stage(), QStringLiteral("session"));
            QCOMPARE(startedCmd, QStringList({QStringLiteral("/usr/bin/sway")}));
            QVERIFY(startedEnv.contains(QStringLiteral("XDG_SESSION_TYPE=wayland")));
            QVERIFY(startedEnv.contains(QStringLiteral("XDG_CURRENT_DESKTOP=sway")));

            manager.stop();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }

        // Scenario B: Broken mod -> Fallback.qml login completes end-to-end.
        {
            const QString brokenQml = temp.filePath(QStringLiteral("BrokenMod.qml"));
            QVERIFY(writeFileMode(brokenQml, "import QtQuick\nItem { broken syntax !!! }\n"));

            LanthornApp::GreeterAppController controller;
            controller.model().sessionCatalog().setWaylandDirs({wlDir});
            controller.model().sessionCatalog().setX11Dirs({x11Dir});
            controller.model().userCatalog().setAccountsProvider(
                []() -> std::expected<QList<LanthornCore::UserEntry>, QString> {
                    return QList<LanthornCore::UserEntry>{
                        LanthornCore::UserEntry{.username = QStringLiteral("maya"),
                                                .displayName = QStringLiteral("Maya Okafor"),
                                                .uid = 1000},
                    };
                });
            controller.model().userCatalog().setActiveSessionsProvider([]() -> std::expected<QSet<QString>, QString> {
                return QSet<QString>{};
            });

            LanthornApp::GreeterAppController::InitOptions initOpts;
            initOpts.configPath = cfgPath;
            initOpts.socketPath = sockPath;
            initOpts.layoutOverride = QStringLiteral("broken-mod");
            initOpts.connectSystemServices = false;
            initOpts.connectKioskBridge = false;
            initOpts.startClock = false;
            initOpts.pathPolicy = currentUserPolicy();
            controller.initialize(initOpts);
            controller.setAnimated(false);

            LanthornCore::GreeterLayoutEntry brokenEntry;
            brokenEntry.id = QStringLiteral("broken-mod");
            brokenEntry.name = QStringLiteral("Broken Mod");
            brokenEntry.qmlSource = QUrl::fromLocalFile(brokenQml).toString();
            brokenEntry.builtin = false;
            brokenEntry.packageId = QStringLiteral("broken-pkg");
            QVERIFY(controller.model().registry().registerLayout(brokenEntry, true));

            QQmlEngine engine;
            LanthornApp::OutputWindowManager manager(&engine, &controller);
            LanthornApp::OutputWindowManager::Options winOpts;
            winOpts.forceWindowed = true;
            winOpts.fallbackWindowSize = QSize(1280, 800);
            winOpts.showWindows = true;
            QVERIFY(manager.start(winOpts));
            QQuickWindow* win = manager.activeWindow();
            QVERIFY(win != nullptr);
            controller.setActiveOutputName(win->property("outputName").toString());

            QTRY_VERIFY(controller.failed());
            QTRY_VERIFY(win->findChild<QQuickItem*>(QStringLiteral("fallbackLayout")) != nullptr);

            QSignalSpy handoffSpy(&controller, &LanthornApp::GreeterAppController::handoffCompleted);
            controller.setDraft(QStringLiteral("good-pass"));
            controller.submit();
            QTRY_COMPARE(controller.promptText(), QStringLiteral("OTP code"));
            controller.setDraft(QStringLiteral("654321"));
            controller.submit();
            QTRY_COMPARE(handoffSpy.count(), 1);
            QCOMPARE(controller.stage(), QStringLiteral("session"));

            manager.stop();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }

    void phosphorHeadlessKioskSmokeCheck()
    {
        QString phosphorBin = qEnvironmentVariable("LANTHORN_PHOSPHOR_BIN");
#ifdef LANTHORN_DEFAULT_PHOSPHOR_BIN
        if (phosphorBin.isEmpty()) {
            phosphorBin = QStringLiteral(LANTHORN_DEFAULT_PHOSPHOR_BIN);
        }
#endif
        if (phosphorBin.isEmpty() || !QFileInfo(phosphorBin).isExecutable()) {
            QSKIP("LANTHORN_PHOSPHOR_BIN is not set to an executable phosphor binary; skipping kiosk smoke test");
        }

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString runtimeDir = temp.filePath(QStringLiteral("runtime"));
        QVERIFY(QDir().mkpath(runtimeDir));
        QCOMPARE(::chmod(runtimeDir.toUtf8().constData(), 0700), 0);

        const QProcessEnvironment baseEnv = isolatedChildEnvironment(temp.path());

        // Probe whether this phosphor build supports --kiosk.
        QProcess helpProc;
        const auto helpGuard = qScopeGuard([&helpProc]() {
            stopProcessCleanly(helpProc);
        });
        helpProc.setProcessEnvironment(baseEnv);
        helpProc.start(phosphorBin, {QStringLiteral("--help")});
        QVERIFY(helpProc.waitForFinished(5000));
        const QString helpText =
            QString::fromUtf8(helpProc.readAllStandardOutput()) + QString::fromUtf8(helpProc.readAllStandardError());
        const bool supportsKioskFlag = helpText.contains(QLatin1String("--kiosk"));

        const QString greetdSock = temp.filePath(QStringLiteral("greetd-kiosk.sock"));
        const QString missingConfig = temp.filePath(QStringLiteral("missing-config.json"));
        FakeGreetdServer server(greetdSock);
        QVERIFY(server.isListening());

        QProcessEnvironment kioskEnv = baseEnv;
        kioskEnv.insert(QStringLiteral("XDG_RUNTIME_DIR"), runtimeDir);
        kioskEnv.insert(QStringLiteral("GREETD_SOCK"), greetdSock);

        if (supportsKioskFlag) {
            QProcess kioskProc;
            const auto guard = qScopeGuard([&kioskProc]() {
                stopProcessCleanly(kioskProc);
            });
            kioskProc.setProcessEnvironment(kioskEnv);
            kioskProc.start(phosphorBin,
                            {QStringLiteral("--backend"), QStringLiteral("headless"), QStringLiteral("--kiosk"),
                             QStringLiteral("--test-mode"), QStringLiteral("--"), QStringLiteral(LANTHORN_BIN_PATH),
                             QStringLiteral("--config"), missingConfig, QStringLiteral("--socket"), greetdSock,
                             QStringLiteral("--layout"), QStringLiteral("fallback")});
            QVERIFY2(kioskProc.waitForStarted(5000), qPrintable(kioskProc.errorString()));
            QTRY_VERIFY_WITH_TIMEOUT(server.clientCount() >= 1, 15000);
            QCOMPARE(kioskProc.state(), QProcess::Running);
            return;
        }

        // Fallback smoke check when Phosphor has headless mode + Wayland/IPC sockets without --kiosk yet.
        QProcess phosphorProc;
        QProcess lanthornProc;
        const auto guard = qScopeGuard([&lanthornProc, &phosphorProc]() {
            stopProcessCleanly(lanthornProc);
            stopProcessCleanly(phosphorProc);
        });

        phosphorProc.setProcessEnvironment(kioskEnv);
        phosphorProc.start(phosphorBin,
                           {QStringLiteral("--backend"), QStringLiteral("headless"), QStringLiteral("--test-mode"),
                            QStringLiteral("--null-rhi"), QStringLiteral("--print-socket"),
                            QStringLiteral("--print-ipc-socket"), QStringLiteral("--no-xwayland")});
        QVERIFY2(phosphorProc.waitForStarted(5000), qPrintable(phosphorProc.errorString()));

        QString waylandSocket;
        QString ipcSocket;
        QByteArray stdoutBuf;
        QTRY_VERIFY_WITH_TIMEOUT(([&]() {
                                     stdoutBuf.append(phosphorProc.readAllStandardOutput());
                                     const QList<QByteArray> lines = stdoutBuf.split('\n');
                                     for (const QByteArray& rawLine : lines) {
                                         const QString line = QString::fromUtf8(rawLine).trimmed();
                                         if (line.isEmpty()) {
                                             continue;
                                         }
                                         if (line.startsWith(QLatin1Char('/'))) {
                                             ipcSocket = line;
                                         } else if (waylandSocket.isEmpty()
                                                    && line.startsWith(QLatin1String("wayland-"))) {
                                             waylandSocket = line;
                                         }
                                     }
                                     return !waylandSocket.isEmpty() && !ipcSocket.isEmpty();
                                 }()),
                                 10000);

        QProcessEnvironment lanthornEnv = kioskEnv;
        lanthornEnv.insert(QStringLiteral("WAYLAND_DISPLAY"), waylandSocket);
        lanthornEnv.insert(QStringLiteral("PHOSPHOR_SOCKET"), ipcSocket);
        lanthornEnv.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("wayland"));
        lanthornEnv.insert(QStringLiteral("QT_QUICK_BACKEND"), QStringLiteral("software"));
        lanthornProc.setProcessEnvironment(lanthornEnv);
        lanthornProc.start(QStringLiteral(LANTHORN_BIN_PATH),
                           {QStringLiteral("--config"), missingConfig, QStringLiteral("--socket"), greetdSock,
                            QStringLiteral("--layout"), QStringLiteral("fallback")});
        QVERIFY2(lanthornProc.waitForStarted(5000), qPrintable(lanthornProc.errorString()));

        QTRY_VERIFY_WITH_TIMEOUT(server.clientCount() >= 1, 15000);
        QCOMPARE(phosphorProc.state(), QProcess::Running);
        QCOMPARE(lanthornProc.state(), QProcess::Running);
    }
};

QTEST_MAIN(TestKioskIntegration)
#include "test_kiosk_integration.moc"
