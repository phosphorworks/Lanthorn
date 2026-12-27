// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#include "GreeterAppController.h"
#include "OutputWindowManager.h"
#include "ShotController.h"

#include <PhosphorDesign/Fonts.h>
#include <PhosphorServiceNetwork/QmlRegistration.h>
#include <PhosphorServiceSession/QmlRegistration.h>
#include <PhosphorServiceUPower/QmlRegistration.h>

#include <QGuiApplication>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTest>
#include <QtQml/QQmlExtensionPlugin>

Q_IMPORT_QML_PLUGIN(org_phosphor_works_lanthornPlugin)
Q_IMPORT_QML_PLUGIN(Phosphor_DesignPlugin)
Q_IMPORT_QML_PLUGIN(Phosphor_PowerPlugin)
Q_IMPORT_QML_PLUGIN(org_phosphor_surfacePlugin)

class TestMainWindow : public QObject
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

    void theWindowLoadsWithTheAppName()
    {
        QGuiApplication::setApplicationDisplayName(QStringLiteral("Lanthorn"));

        LanthornApp::GreeterAppController controller;
        auto state = LanthornApp::ShotController::buildPresetState(QStringLiteral("centered"));
        QVERIFY2(state.has_value(), qPrintable(state.error_or(QString())));
        controller.applyShotState(*state);

        QQmlEngine engine;
        LanthornApp::OutputWindowManager manager(&engine, &controller);
        LanthornApp::OutputWindowManager::Options opts;
        opts.forceWindowed = true;
        opts.showWindows = false;
        QVERIFY(manager.start(opts));

        QQuickWindow* window = manager.activeWindow();
        QVERIFY(window != nullptr);
        QCOMPARE(window->title(), QStringLiteral("Lanthorn"));
        manager.stop();
    }
};

QTEST_MAIN(TestMainWindow)
#include "test_main_window.moc"
