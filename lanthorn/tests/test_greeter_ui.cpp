// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#include "GreeterAppController.h"
#include "OutputWindowManager.h"
#include "ShotController.h"

#include <LanthornCore/GreeterRegistry.h>
#include <PhosphorDesign/Fonts.h>
#include <PhosphorServiceNetwork/QmlRegistration.h>
#include <PhosphorServiceSession/QmlRegistration.h>
#include <PhosphorServiceUPower/QmlRegistration.h>

#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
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

namespace {

QStringList* g_capturedWarnings = nullptr;
QtMessageHandler g_previousHandler = nullptr;

void warningCaptureHandler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg)
{
    if (g_capturedWarnings && (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)) {
        g_capturedWarnings->append(msg);
    }
    if (g_previousHandler) {
        g_previousHandler(type, ctx, msg);
    }
}

struct ScopedWarningCapture
{
    QStringList warnings;

    ScopedWarningCapture()
    {
        g_capturedWarnings = &warnings;
        g_previousHandler = qInstallMessageHandler(warningCaptureHandler);
    }
    ~ScopedWarningCapture()
    {
        qInstallMessageHandler(g_previousHandler);
        g_capturedWarnings = nullptr;
        g_previousHandler = nullptr;
    }
};

QByteArray makeGreetdFrame(const QJsonObject& obj)
{
    const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    const auto len = static_cast<uint32_t>(payload.size());
    QByteArray frame(static_cast<qsizetype>(sizeof(uint32_t)) + payload.size(), '\0');
    std::memcpy(frame.data(), &len, sizeof(uint32_t));
    std::memcpy(frame.data() + sizeof(uint32_t), payload.constData(), static_cast<size_t>(payload.size()));
    return frame;
}

bool writeTextFile(const QString& path, const QByteArray& content, mode_t mode = 0644)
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

QList<QQuickItem*> findVisualChildrenByName(QQuickItem* root, const QString& name)
{
    QList<QQuickItem*> out;
    if (!root) {
        return out;
    }
    for (QQuickItem* child : root->childItems()) {
        if (child->objectName() == name) {
            out.append(child);
        }
        out.append(findVisualChildrenByName(child, name));
    }
    return out;
}

class FakeGreetdServer : public QObject
{
    Q_OBJECT

public:
    using Handler = std::function<void(QLocalSocket*, const QJsonObject&)>;

    FakeGreetdServer(const QString& socketPath, Handler handler, QObject* parent = nullptr)
        : QObject(parent)
        , m_handler(std::move(handler))
    {
        QLocalServer::removeServer(socketPath);
        m_listening = m_server.listen(socketPath);
        connect(&m_server, &QLocalServer::newConnection, this, [this]() {
            QLocalSocket* client = m_server.nextPendingConnection();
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

private:
    QLocalServer m_server;
    Handler m_handler;
    bool m_listening = false;
};

} // namespace

class TestGreeterUi : public QObject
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

    void allFourBuiltinLayoutsInstantiateWithZeroWarnings()
    {
        const QStringList layouts = {
            QStringLiteral("centered"),
            QStringLiteral("side"),
            QStringLiteral("minimal"),
            QStringLiteral("fallback"),
        };

        for (const QString& layoutId : layouts) {
            ScopedWarningCapture capture;

            LanthornApp::GreeterAppController controller;
            auto state = LanthornApp::ShotController::buildPresetState(layoutId);
            QVERIFY2(state.has_value(), qPrintable(state.error_or(QString())));
            controller.applyShotState(*state);

            QQmlEngine engine;
            LanthornApp::OutputWindowManager manager(&engine, &controller);
            LanthornApp::OutputWindowManager::Options opts;
            opts.forceWindowed = true;
            opts.fallbackWindowSize = QSize(1280, 800);
            opts.showWindows = true;
            QVERIFY2(manager.start(opts), qPrintable(layoutId));

            QQuickWindow* win = manager.activeWindow();
            QVERIFY(win != nullptr);
            controller.setActiveOutputName(win->property("outputName").toString());
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

            auto* loader = win->findChild<QQuickItem*>(QStringLiteral("layoutLoader"));
            QVERIFY2(loader != nullptr, qPrintable(layoutId));
            QCOMPARE(loader->property("status").toInt(), 1); // Loader.Ready == 1
            QVERIFY2(loader->property("item").value<QQuickItem*>() != nullptr, qPrintable(layoutId));

            manager.stop();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);

            QVERIFY2(capture.warnings.isEmpty(),
                     qPrintable(QStringLiteral("Layout '%1' emitted warnings:\n%2")
                                    .arg(layoutId, capture.warnings.join(QLatin1Char('\n')))));
        }
    }

    void brokenLayoutModTriggersFallbackWithFailedModNameAndControls()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString brokenPath = temp.filePath(QStringLiteral("BrokenLayout.qml"));
        QVERIFY(writeTextFile(brokenPath, "import QtQuick\nItem { this is invalid syntax }\n"));

        LanthornApp::GreeterAppController controller;
        auto state = LanthornApp::ShotController::buildPresetState(QStringLiteral("centered"));
        QVERIFY(state.has_value());
        state->layoutId = QStringLiteral("broken-mod");
        controller.applyShotState(*state);

        LanthornCore::GreeterLayoutEntry brokenEntry;
        brokenEntry.id = QStringLiteral("broken-mod");
        brokenEntry.name = QStringLiteral("Broken Tide");
        brokenEntry.qmlSource = QUrl::fromLocalFile(brokenPath).toString();
        brokenEntry.builtin = false;
        brokenEntry.packageId = QStringLiteral("broken-pkg");
        QVERIFY(controller.model().registry().registerLayout(brokenEntry, true));

        QQmlEngine engine;
        LanthornApp::OutputWindowManager manager(&engine, &controller);
        LanthornApp::OutputWindowManager::Options opts;
        opts.forceWindowed = true;
        opts.fallbackWindowSize = QSize(1280, 800);
        opts.showWindows = true;
        QVERIFY(manager.start(opts));

        QQuickWindow* win = manager.activeWindow();
        QVERIFY(win != nullptr);
        controller.setActiveOutputName(win->property("outputName").toString());

        QTRY_VERIFY(controller.failed());
        QCOMPARE(controller.activeLayoutId(), QStringLiteral("fallback"));
        QCOMPARE(controller.failedModName(), QStringLiteral("Broken Tide"));

        QTRY_VERIFY(win->findChild<QQuickItem*>(QStringLiteral("fallbackLayout")) != nullptr);
        auto* notice = win->findChild<QQuickItem*>(QStringLiteral("fallbackNotice"));
        QVERIFY(notice != nullptr);
        QVERIFY(notice->property("text").toString().contains(QStringLiteral("Broken Tide")));

        // Verify essential recovery controls exist inside Fallback.qml.
        QVERIFY(win->findChild<QQuickItem*>(QStringLiteral("fallbackUserField")) != nullptr);
        QVERIFY(win->findChild<QQuickItem*>(QStringLiteral("fallbackPromptField")) != nullptr);
        QVERIFY(win->findChild<QQuickItem*>(QStringLiteral("fallbackSessionPicker")) != nullptr);
        QVERIFY(win->findChild<QQuickItem*>(QStringLiteral("fallbackRestartButton")) != nullptr);
        QVERIFY(win->findChild<QQuickItem*>(QStringLiteral("fallbackShutdownButton")) != nullptr);
        QVERIFY(win->findChild<QQuickItem*>(QStringLiteral("fallbackLoginButton")) != nullptr);

        manager.stop();
    }

    void brokenWidgetModTriggersFallback()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString brokenWidget = temp.filePath(QStringLiteral("BrokenClock.qml"));
        QVERIFY(writeTextFile(brokenWidget, "import QtQuick\nItem { broken !!! }\n"));

        LanthornApp::GreeterAppController controller;
        auto state = LanthornApp::ShotController::buildPresetState(QStringLiteral("centered"));
        QVERIFY(state.has_value());
        controller.applyShotState(*state);

        LanthornCore::GreeterWidgetEntry badClock;
        badClock.id = QStringLiteral("clock");
        badClock.name = QStringLiteral("Broken Clock");
        badClock.places = {QStringLiteral("free"), QStringLiteral("bar")};
        badClock.qmlSource = QUrl::fromLocalFile(brokenWidget).toString();
        badClock.builtin = false;
        badClock.packageId = QStringLiteral("bad-clock-pkg");
        QVERIFY(controller.model().registry().registerWidget(badClock, true));

        QQmlEngine engine;
        LanthornApp::OutputWindowManager manager(&engine, &controller);
        LanthornApp::OutputWindowManager::Options opts;
        opts.forceWindowed = true;
        opts.showWindows = true;
        QVERIFY(manager.start(opts));

        QQuickWindow* win = manager.activeWindow();
        QVERIFY(win != nullptr);
        controller.setActiveOutputName(win->property("outputName").toString());

        QTRY_VERIFY(controller.failed());
        QCOMPARE(controller.activeLayoutId(), QStringLiteral("fallback"));
        QCOMPARE(controller.failedModName(), QStringLiteral("clock"));
        QTRY_VERIFY(win->findChild<QQuickItem*>(QStringLiteral("fallbackLayout")) != nullptr);

        manager.stop();
    }

    void multiStepPamWrongPasswordAndClearOnEdit()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString wlDir = temp.filePath(QStringLiteral("wayland-sessions"));
        const QString x11Dir = temp.filePath(QStringLiteral("xsessions"));
        const QString stateDir = temp.filePath(QStringLiteral("state"));
        const QString sockPath = temp.filePath(QStringLiteral("greetd.sock"));
        QVERIFY(QDir().mkpath(wlDir));
        QVERIFY(QDir().mkpath(x11Dir));
        QVERIFY(QDir().mkpath(stateDir));
        QVERIFY(writeTextFile(wlDir + QStringLiteral("/phosphor.desktop"),
                              "[Desktop Entry]\nName=Phosphor\nExec=phosphor-session\nDesktopNames=Phosphor;\n"));

        const QString cfgPath = temp.filePath(QStringLiteral("config.json"));
        QVERIFY(
            writeTextFile(cfgPath,
                          QStringLiteral(R"({"layout":"centered","modSearchPaths":[],"looksDir":"","stateDir":"%1"})")
                              .arg(stateDir)
                              .toUtf8()));

        int stageStep = 0;
        FakeGreetdServer server(sockPath, [&stageStep](QLocalSocket* s, const QJsonObject& req) {
            const QString type = req.value(QLatin1String("type")).toString();
            QJsonObject resp;
            if (type == QLatin1String("create_session")) {
                resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                resp.insert(QLatin1String("auth_message_type"), QStringLiteral("secret"));
                resp.insert(QLatin1String("auth_message"), QStringLiteral("Password"));
            } else if (type == QLatin1String("post_auth_message_response")) {
                const QString answer = req.value(QLatin1String("response")).toString();
                if (stageStep == 0) {
                    if (answer == QLatin1String("wrong")) {
                        resp.insert(QLatin1String("type"), QStringLiteral("error"));
                        resp.insert(QLatin1String("error_type"), QStringLiteral("auth_error"));
                        resp.insert(QLatin1String("description"), QStringLiteral("Wrong password"));
                    } else {
                        ++stageStep;
                        resp.insert(QLatin1String("type"), QStringLiteral("auth_message"));
                        resp.insert(QLatin1String("auth_message_type"), QStringLiteral("visible"));
                        resp.insert(QLatin1String("auth_message"), QStringLiteral("Verification code"));
                    }
                } else {
                    resp.insert(QLatin1String("type"), QStringLiteral("success"));
                }
            } else if (type == QLatin1String("start_session")) {
                resp.insert(QLatin1String("type"), QStringLiteral("success"));
            }
            s->write(makeGreetdFrame(resp));
            s->flush();
        });
        QVERIFY(server.isListening());

        LanthornApp::GreeterAppController controller;
        controller.model().sessionCatalog().setWaylandDirs({wlDir});
        controller.model().sessionCatalog().setX11Dirs({x11Dir});
        controller.model().userCatalog().setAccountsProvider(
            []() -> std::expected<QList<LanthornCore::UserEntry>, QString> {
                return QList<LanthornCore::UserEntry>{
                    LanthornCore::UserEntry{.username = QStringLiteral("tomas"),
                                            .displayName = QStringLiteral("Tomas Lind"),
                                            .uid = 1001},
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

        QSignalSpy refusedSpy(&controller, &LanthornApp::GreeterAppController::refused);
        QSignalSpy handoffDoneSpy(&controller, &LanthornApp::GreeterAppController::handoffCompleted);

        // 1. Wrong password sets error phase and wipes draft.
        controller.setDraft(QStringLiteral("wrong"));
        controller.submit();
        QTRY_COMPARE(refusedSpy.count(), 1);
        QCOMPARE(controller.phase(), QStringLiteral("error"));
        QCOMPARE(controller.message(), QStringLiteral("Wrong password"));
        QVERIFY(controller.draft().isEmpty());

        // 2. Editing draft clears error phase immediately.
        controller.setDraft(QStringLiteral("correct"));
        QCOMPARE(controller.phase(), QStringLiteral("idle"));

        // 3. Submit password -> advances to visible second PAM prompt.
        controller.submit();
        QTRY_COMPARE(controller.promptText(), QStringLiteral("Verification code"));
        QVERIFY(!controller.promptSecret());
        QCOMPARE(controller.completedPrompts(), QVariantList({QStringLiteral("Password")}));
        QCOMPARE(controller.phase(), QStringLiteral("idle"));

        // 4. Submit OTP -> starts session and emits handoffCompleted.
        controller.setDraft(QStringLiteral("482193"));
        controller.submit();
        QTRY_COMPARE(handoffDoneSpy.count(), 1);
        QCOMPARE(controller.stage(), QStringLiteral("session"));
    }

    void powerWidgetOmitsLockAndLogout()
    {
        ScopedWarningCapture capture;

        LanthornApp::GreeterAppController controller;
        auto state = LanthornApp::ShotController::buildPresetState(QStringLiteral("centered"));
        QVERIFY(state.has_value());
        controller.applyShotState(*state);

        QQmlEngine engine;
        LanthornApp::OutputWindowManager manager(&engine, &controller);
        LanthornApp::OutputWindowManager::Options opts;
        opts.forceWindowed = true;
        opts.showWindows = true;
        QVERIFY(manager.start(opts));

        QQuickWindow* win = manager.activeWindow();
        QVERIFY(win != nullptr);
        controller.setActiveOutputName(win->property("outputName").toString());
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        // Open the Power panel.
        controller.togglePanel(QStringLiteral("power"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        auto* powerMenu = win->findChild<QQuickItem*>(QStringLiteral("greeterPowerMenu"));
        QVERIFY(powerMenu != nullptr);

        const QStringList excluded = powerMenu->property("excludedActions").toStringList();
        QVERIFY(excluded.contains(QStringLiteral("lock")));
        QVERIFY(excluded.contains(QStringLiteral("logout")));

        // Verify PowerRow items for "Lock" and "Log out" exist and are hidden.
        const QList<QQuickItem*> rows = findVisualChildrenByName(powerMenu, QStringLiteral("powerRow"));
        QVERIFY(!rows.isEmpty());
        bool sawLock = false;
        bool sawLogout = false;
        for (QQuickItem* row : rows) {
            const QString label = row->property("label").toString();
            if (label == QLatin1String("Lock")) {
                sawLock = true;
                QVERIFY2(!row->isVisible(), "Power row 'Lock' must be hidden");
            } else if (label == QLatin1String("Log out")) {
                sawLogout = true;
                QVERIFY2(!row->isVisible(), "Power row 'Log out' must be hidden");
            }
        }
        QVERIFY(sawLock);
        QVERIFY(sawLogout);

        manager.stop();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QVERIFY2(capture.warnings.isEmpty(), qPrintable(capture.warnings.join(QLatin1Char('\n'))));
    }

    void fallbackUserFieldPreservesFirstKeystrokeFromListMode()
    {
        ScopedWarningCapture capture;

        LanthornApp::GreeterAppController controller;
        auto state = LanthornApp::ShotController::buildPresetState(QStringLiteral("fallback"));
        QVERIFY(state.has_value());
        state->captureMode = false;
        controller.applyShotState(*state);
        QCOMPARE(controller.entryMode(), QStringLiteral("list"));
        QVERIFY(controller.hasCurrentAccount());

        QQmlEngine engine;
        LanthornApp::OutputWindowManager manager(&engine, &controller);
        LanthornApp::OutputWindowManager::Options opts;
        opts.forceWindowed = true;
        opts.showWindows = true;
        QVERIFY(manager.start(opts));

        QQuickWindow* win = manager.activeWindow();
        QVERIFY(win != nullptr);
        controller.setActiveOutputName(win->property("outputName").toString());
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        auto* userField = win->findChild<QQuickItem*>(QStringLiteral("fallbackUserField"));
        QVERIFY(userField != nullptr);
        const QString initialName = userField->property("text").toString();
        QCOMPARE(initialName, controller.currentUsername());

        const QString edited = initialName + QStringLiteral("x");
        userField->setProperty("text", edited);
        QVERIFY(QMetaObject::invokeMethod(userField, "textEdited"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);

        QCOMPARE(controller.entryMode(), QStringLiteral("name"));
        QCOMPARE(controller.typedName(), edited);
        QCOMPARE(userField->property("text").toString(), edited);

        manager.stop();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QVERIFY2(capture.warnings.isEmpty(), qPrintable(capture.warnings.join(QLatin1Char('\n'))));
    }

    void washRecomputesWhenLookChanges()
    {
        ScopedWarningCapture capture;

        LanthornApp::GreeterAppController controller;
        auto state = LanthornApp::ShotController::buildPresetState(QStringLiteral("centered"));
        QVERIFY(state.has_value());
        state->backdropLuminance = 0.04;
        state->backdropLuminanceLow = 0.02;
        state->backdropLuminanceHigh = 0.06;
        controller.applyShotState(*state);

        QQmlEngine engine;
        LanthornApp::OutputWindowManager manager(&engine, &controller);
        LanthornApp::OutputWindowManager::Options opts;
        opts.forceWindowed = true;
        opts.showWindows = true;
        QVERIFY(manager.start(opts));

        QQuickWindow* win = manager.activeWindow();
        QVERIFY(win != nullptr);
        controller.setActiveOutputName(win->property("outputName").toString());
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        // Find root GreeterScreen item (first child of Window contentItem).
        QQuickItem* screenItem = nullptr;
        for (QQuickItem* child : win->contentItem()->childItems()) {
            if (child->property("wash").isValid()) {
                screenItem = child;
                break;
            }
        }
        QVERIFY(screenItem != nullptr);
        const double darkWash = screenItem->property("wash").toDouble();
        QVERIFY2(darkWash <= 0.501,
                 qPrintable(QStringLiteral("Expected baseline wash (0.5) on dark backdrop, got %1").arg(darkWash)));

        // Switch to a bright backdrop -> lookChanged() must recompute wash upward.
        state->backdropLuminance = 0.90;
        state->backdropLuminanceLow = 0.85;
        state->backdropLuminanceHigh = 0.95;
        controller.applyShotState(*state);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        const double brightWash = screenItem->property("wash").toDouble();
        QVERIFY2(brightWash > darkWash + 0.2,
                 qPrintable(QStringLiteral("Expected higher wash on bright backdrop, got %1 (was %2)")
                                .arg(brightWash)
                                .arg(darkWash)));

        manager.stop();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QVERIFY2(capture.warnings.isEmpty(), qPrintable(capture.warnings.join(QLatin1Char('\n'))));
    }

    void escapeClosesPanelAndRestoresFocusToPromptField()
    {
        ScopedWarningCapture capture;

        LanthornApp::GreeterAppController controller;
        auto state = LanthornApp::ShotController::buildPresetState(QStringLiteral("centered"));
        QVERIFY(state.has_value());
        state->captureMode = false;
        controller.applyShotState(*state);

        QQmlEngine engine;
        LanthornApp::OutputWindowManager manager(&engine, &controller);
        LanthornApp::OutputWindowManager::Options opts;
        opts.forceWindowed = true;
        opts.showWindows = true;
        QVERIFY(manager.start(opts));

        QQuickWindow* win = manager.activeWindow();
        QVERIFY(win != nullptr);
        controller.setActiveOutputName(win->property("outputName").toString());
        win->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(win, 2000));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        auto* promptField = win->findChild<QQuickItem*>(QStringLiteral("promptField"));
        QVERIFY(promptField != nullptr);

        controller.togglePanel(QStringLiteral("access"));
        QCOMPARE(controller.openPanel(), QStringLiteral("access"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        QTest::keyClick(win, Qt::Key_Escape);
        QTRY_COMPARE(controller.openPanel(), QString());
        QTRY_VERIFY(promptField->hasActiveFocus());

        manager.stop();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QVERIFY2(capture.warnings.isEmpty(), qPrintable(capture.warnings.join(QLatin1Char('\n'))));
    }

    void powerWidgetReopenResetsArmingAndFocusesMenu()
    {
        ScopedWarningCapture capture;

        LanthornApp::GreeterAppController controller;
        auto state = LanthornApp::ShotController::buildPresetState(QStringLiteral("centered"));
        QVERIFY(state.has_value());
        state->captureMode = false;
        controller.applyShotState(*state);

        QQmlEngine engine;
        LanthornApp::OutputWindowManager manager(&engine, &controller);
        LanthornApp::OutputWindowManager::Options opts;
        opts.forceWindowed = true;
        opts.showWindows = true;
        QVERIFY(manager.start(opts));

        QQuickWindow* win = manager.activeWindow();
        QVERIFY(win != nullptr);
        controller.setActiveOutputName(win->property("outputName").toString());
        win->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(win, 2000));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        // First open.
        controller.togglePanel(QStringLiteral("power"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        auto* powerMenu = win->findChild<QQuickItem*>(QStringLiteral("greeterPowerMenu"));
        QVERIFY(powerMenu != nullptr);
        QTRY_VERIFY(powerMenu->hasActiveFocus());

        // Arm a destructive action, close panel, verify disarm.
        powerMenu->setProperty("armed", QStringLiteral("reboot"));
        QCOMPARE(powerMenu->property("armed").toString(), QStringLiteral("reboot"));
        controller.closePanel();
        QTRY_COMPARE(powerMenu->property("armed").toString(), QString());

        // Re-arm artificially while closed to verify reopen also resets arming and restores focus.
        powerMenu->setProperty("armed", QStringLiteral("poweroff"));
        controller.togglePanel(QStringLiteral("power"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QTRY_COMPARE(powerMenu->property("armed").toString(), QString());
        QTRY_VERIFY(powerMenu->hasActiveFocus());

        manager.stop();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QVERIFY2(capture.warnings.isEmpty(), qPrintable(capture.warnings.join(QLatin1Char('\n'))));
    }

    void greeterScreenDirectCreateWithInitialPropertiesLoadsLayout()
    {
        ScopedWarningCapture capture;

        LanthornApp::GreeterAppController controller;
        auto state = LanthornApp::ShotController::buildPresetState(QStringLiteral("centered"));
        QVERIFY(state.has_value());
        state->activeOutputName = QStringLiteral("DP-1");
        controller.applyShotState(*state);

        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/GreeterScreen.qml")),
                                QQmlComponent::PreferSynchronous);
        QVERIFY2(!component.isError(), qPrintable(component.errorString()));

        const QVariantMap initialProps{
            {QStringLiteral("greeter"), QVariant::fromValue(&controller)},
            {QStringLiteral("outputName"), QStringLiteral("DP-1")},
            {QStringLiteral("colorScheme"), QStringLiteral("light")},
        };
        std::unique_ptr<QObject> created(component.createWithInitialProperties(initialProps, engine.rootContext()));
        auto* screenItem = qobject_cast<QQuickItem*>(created.get());
        QVERIFY(screenItem != nullptr);
        QQmlEngine::setObjectOwnership(screenItem, QQmlEngine::CppOwnership);
        created.release();
        std::unique_ptr<QQuickItem> ownedScreen(screenItem);

        QQuickWindow window;
        window.resize(1280, 800);
        ownedScreen->setParentItem(window.contentItem());
        ownedScreen->setSize(QSizeF(1280, 800));
        window.show();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        QCOMPARE(ownedScreen->property("greeter").value<QObject*>(), static_cast<QObject*>(&controller));
        QCOMPARE(ownedScreen->property("outputName").toString(), QStringLiteral("DP-1"));
        QCOMPARE(ownedScreen->property("colorScheme").toString(), QStringLiteral("light"));
        QVERIFY(ownedScreen->property("isActiveOutput").toBool());

        auto* loader = ownedScreen->findChild<QQuickItem*>(QStringLiteral("layoutLoader"));
        QVERIFY(loader != nullptr);
        QCOMPARE(loader->property("status").toInt(), 1); // Loader.Ready == 1
        QVERIFY(loader->property("item").value<QQuickItem*>() != nullptr);

        ownedScreen.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(capture.warnings.isEmpty(), qPrintable(capture.warnings.join(QLatin1Char('\n'))));
    }

    void accessibilityTogglesAndReducedMotionStaticErrorIcon()
    {
        ScopedWarningCapture capture;

        LanthornApp::GreeterAppController controller;
        auto state = LanthornApp::ShotController::buildPresetState(QStringLiteral("auth-error"));
        QVERIFY(state.has_value());
        controller.applyShotState(*state);

        QQmlEngine engine;
        LanthornApp::OutputWindowManager manager(&engine, &controller);
        LanthornApp::OutputWindowManager::Options opts;
        opts.forceWindowed = true;
        opts.showWindows = true;
        QVERIFY(manager.start(opts));

        QQuickWindow* win = manager.activeWindow();
        QVERIFY(win != nullptr);
        controller.setActiveOutputName(win->property("outputName").toString());
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        // Reduced motion off initially -> static error icon hidden.
        auto* errorIcon = win->findChild<QQuickItem*>(QStringLiteral("reducedMotionErrorIcon"));
        QVERIFY(errorIcon != nullptr);
        QVERIFY(!errorIcon->isVisible());

        // Toggle accessibility properties.
        controller.setLargeText(true);
        controller.setHighContrast(true);
        controller.setReducedMotion(true);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        QVERIFY(controller.largeText());
        QVERIFY(controller.highContrast());
        QVERIFY(controller.reducedMotion());
        QVERIFY(errorIcon->isVisible());

        // Secondary output renders only clock and hides layout + bar.
        controller.setActiveOutputName(QStringLiteral("__other_output__"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        auto* secondaryClock = win->findChild<QQuickItem*>(QStringLiteral("secondaryClockSlot"));
        auto* shellBody = win->findChild<QQuickItem*>(QStringLiteral("shellBody"));
        QVERIFY(secondaryClock != nullptr);
        QVERIFY(secondaryClock->isVisible());
        QVERIFY(shellBody != nullptr);
        QVERIFY(!shellBody->isVisible());

        manager.stop();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QVERIFY2(capture.warnings.isEmpty(), qPrintable(capture.warnings.join(QLatin1Char('\n'))));
    }

    void shotControllerRendersDeterministicPngsWithZeroWarnings()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        const QStringList presets = {
            QStringLiteral("centered"),       QStringLiteral("side"),
            QStringLiteral("minimal"),        QStringLiteral("fallback"),
            QStringLiteral("auth-error"),     QStringLiteral("multi-step"),
            QStringLiteral("reduced-motion"), QStringLiteral("secondary-output"),
            QStringLiteral("handoff"),
        };

        for (const QString& preset : presets) {
            ScopedWarningCapture capture;

            LanthornApp::ShotOptions opts;
            opts.preset = preset;
            opts.outputPath = temp.filePath(preset + QStringLiteral(".png"));
            opts.size = QSize(1280, 800);
            opts.scheme = QStringLiteral("dark");

            const auto res = LanthornApp::ShotController::renderShot(opts);
            QVERIFY2(res.has_value(), qPrintable(res.error_or(QString())));

            const QImage rendered(opts.outputPath);
            QVERIFY2(!rendered.isNull(), qPrintable(preset));
            QCOMPARE(rendered.size(), QSize(1280, 800));
            QVERIFY2(capture.warnings.isEmpty(),
                     qPrintable(QStringLiteral("Shot '%1' emitted warnings:\n%2")
                                    .arg(preset, capture.warnings.join(QLatin1Char('\n')))));
        }

        // Also verify light scheme renders cleanly with zero warnings.
        {
            ScopedWarningCapture capture;
            LanthornApp::ShotOptions lightOpts;
            lightOpts.preset = QStringLiteral("centered");
            lightOpts.outputPath = temp.filePath(QStringLiteral("centered-light.png"));
            lightOpts.size = QSize(1280, 800);
            lightOpts.scheme = QStringLiteral("light");

            const auto res = LanthornApp::ShotController::renderShot(lightOpts);
            QVERIFY2(res.has_value(), qPrintable(res.error_or(QString())));
            const QImage rendered(lightOpts.outputPath);
            QVERIFY(!rendered.isNull());
            QCOMPARE(rendered.size(), QSize(1280, 800));
            QVERIFY2(capture.warnings.isEmpty(), qPrintable(capture.warnings.join(QLatin1Char('\n'))));
        }
    }
};

QTEST_MAIN(TestGreeterUi)
#include "test_greeter_ui.moc"
