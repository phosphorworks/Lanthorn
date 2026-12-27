// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#include "GreeterAppController.h"
#include "OutputWindowManager.h"
#include "ShotController.h"

#include <LanthornCore/Version.h>
#include <PhosphorDesign/Fonts.h>
#include <PhosphorPaths/QmlRuntime.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorServiceNetwork/QmlRegistration.h>
#include <PhosphorServiceSession/QmlRegistration.h>
#include <PhosphorServiceUPower/QmlRegistration.h>
#include <PhosphorWayland/LayerShellPluginLoader.h>

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QIcon>
#include <QLoggingCategory>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QtQml/QQmlExtensionPlugin>

#include <cstring>
#include <iostream>

Q_IMPORT_QML_PLUGIN(org_phosphor_works_lanthornPlugin)
Q_IMPORT_QML_PLUGIN(Phosphor_DesignPlugin)
Q_IMPORT_QML_PLUGIN(Phosphor_PowerPlugin)

namespace {

Q_LOGGING_CATEGORY(lcLanthornMain, "lanthorn.main", QtWarningMsg)

bool hasShotArg(int argc, char* argv[])
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--shot") == 0 || std::strncmp(argv[i], "--shot=", 7) == 0) {
            return true;
        }
    }
    return false;
}

bool hasHeadlessInfoArg(int argc, char* argv[])
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "-h") == 0 || std::strcmp(argv[i], "--help") == 0
            || std::strcmp(argv[i], "--help-all") == 0 || std::strcmp(argv[i], "-v") == 0
            || std::strcmp(argv[i], "--version") == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

int main(int argc, char* argv[])
{
    (void)PhosphorPaths::applyQmlRuntimeFixes();
    PhosphorPaths::setAppDirectoryName(QStringLiteral("lanthorn"));

    const bool shotMode = hasShotArg(argc, argv);
    const bool infoMode = hasHeadlessInfoArg(argc, argv);

    if (shotMode || infoMode) {
        if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")
            && qEnvironmentVariableIsEmpty("DISPLAY")) {
            qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
        }
        if (shotMode && qEnvironmentVariable("QT_QPA_PLATFORM") == QLatin1String("offscreen")
            && qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND") && qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND")) {
            QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
        }
    } else {
        // Must run before QGuiApplication so Qt selects the phosphorwayland layer-shell integration.
        PhosphorWayland::registerLayerShellPlugin();
    }

    QGuiApplication app(argc, argv);
    // Before any QML loads: the greeter never follows a desktop appearance socket.
    app.setProperty("phosphorFollowDesktop", false);
    QGuiApplication::setApplicationName(QStringLiteral("lanthorn"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Lanthorn"));
    QGuiApplication::setApplicationVersion(LanthornCore::version());
    QGuiApplication::setDesktopFileName(QStringLiteral("org.phosphor_works.Lanthorn"));
    QGuiApplication::setQuitOnLastWindowClosed(false);

    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
    }
    if (QIcon::fallbackThemeName().isEmpty()) {
        QIcon::setFallbackThemeName(QStringLiteral("hicolor"));
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Moddable Wayland greeter for greetd and Phosphor."));
    parser.addHelpOption();
    parser.addVersionOption();

    const QCommandLineOption configOpt(QStringLiteral("config"), QStringLiteral("Path to system config.json."),
                                       QStringLiteral("path"));
    const QCommandLineOption socketOpt(QStringLiteral("socket"), QStringLiteral("Override GREETD_SOCK path."),
                                       QStringLiteral("path"));
    const QCommandLineOption shotOpt(
        QStringLiteral("shot"),
        QStringLiteral("Render a deterministic visual verification preset (%1) and exit.")
            .arg(LanthornApp::ShotController::supportedPresets().join(QStringLiteral(", "))),
        QStringLiteral("preset"));
    const QCommandLineOption outputOpt(QStringLiteral("output"), QStringLiteral("Output PNG path for --shot."),
                                       QStringLiteral("png"));
    const QCommandLineOption sizeOpt(QStringLiteral("size"), QStringLiteral("Capture size WxH for --shot (1280x800)."),
                                     QStringLiteral("WxH"), QStringLiteral("1280x800"));
    const QCommandLineOption schemeOpt(QStringLiteral("scheme"),
                                       QStringLiteral("Color scheme for --shot or live run (dark|light)."),
                                       QStringLiteral("scheme"), QStringLiteral("dark"));
    const QCommandLineOption layoutOpt(QStringLiteral("layout"),
                                       QStringLiteral("Override layout (centered|side|minimal|fallback)."),
                                       QStringLiteral("layout"));

    parser.addOption(configOpt);
    parser.addOption(socketOpt);
    parser.addOption(shotOpt);
    parser.addOption(outputOpt);
    parser.addOption(sizeOpt);
    parser.addOption(schemeOpt);
    parser.addOption(layoutOpt);
    parser.process(app);

    (void)PhosphorDesign::registerFonts();
    PhosphorServiceSession::registerQmlTypes();
    PhosphorServiceUPower::registerQmlTypes();
    PhosphorServiceNetwork::registerQmlTypes();

    if (parser.isSet(shotOpt)) {
        const auto parsedSize = LanthornApp::ShotController::parseSize(parser.value(sizeOpt));
        if (!parsedSize) {
            std::cerr << "lanthorn: " << parsedSize.error().toStdString() << '\n';
            return 2;
        }
        LanthornApp::ShotOptions opts;
        opts.preset = parser.value(shotOpt);
        opts.outputPath = parser.value(outputOpt);
        opts.size = *parsedSize;
        opts.scheme = parser.value(schemeOpt);
        opts.layoutOverride = parser.value(layoutOpt);

        const auto res = LanthornApp::ShotController::renderShot(opts);
        if (!res) {
            std::cerr << "lanthorn: " << res.error().toStdString() << '\n';
            return 1;
        }
        return 0;
    }

    // Declaration order: controller outlives engine and output manager so QML bindings
    // tear down before controller destruction.
    LanthornApp::GreeterAppController controller;
    LanthornApp::GreeterAppController::InitOptions initOpts;
    initOpts.configPath = parser.value(configOpt);
    initOpts.socketPath = parser.value(socketOpt);
    initOpts.layoutOverride = parser.value(layoutOpt);
    controller.initialize(initOpts);

    // Exit cleanly with status 0 once handoff animation finishes so `phosphor --kiosk`
    // exits and greetd launches the authenticated user session.
    QObject::connect(&controller, &LanthornApp::GreeterAppController::handoffCompleted, &app, []() {
        QCoreApplication::exit(0);
    });

    QQmlEngine engine;
    LanthornApp::OutputWindowManager windowManager(&engine, &controller);
    LanthornApp::OutputWindowManager::Options winOpts;
    winOpts.colorScheme = parser.value(schemeOpt).trimmed().toLower() == QLatin1String("light")
        ? QStringLiteral("light")
        : QStringLiteral("dark");
    if (!windowManager.start(winOpts)) {
        qCCritical(lcLanthornMain) << "Failed to start Lanthorn output surfaces";
        return 1;
    }

    const int rc = QGuiApplication::exec();
    windowManager.stop();
    // Flush PhosphorLayer::Surface deferred deletes while engine and controller are still alive.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return rc;
}
