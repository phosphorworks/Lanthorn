// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PhosphorKioskBridge.h"

#include <PhosphorIpc/IpcRouter.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantList>
#include <QVariantMap>

namespace {

class MockInputTarget : public QObject
{
    Q_OBJECT

public:
    explicit MockInputTarget(QObject* parent = nullptr)
        : QObject(parent)
    {
    }

    int activeGroup = 0;
    bool includeLayoutsArray = true;
    int statusCallCount = 0;
    QStringList layoutNames = {
        QStringLiteral("English (US)"),
        QStringLiteral("German"),
        QStringLiteral("French"),
    };

    Q_INVOKABLE QVariantMap status()
    {
        ++statusCallCount;
        QVariantMap map{
            {QStringLiteral("layoutIndex"), activeGroup},
            {QStringLiteral("layoutCount"), static_cast<int>(layoutNames.size())},
            {QStringLiteral("layoutName"), layoutNames.value(activeGroup)},
        };
        if (includeLayoutsArray) {
            QVariantList layouts;
            for (const QString& name : layoutNames) {
                layouts.append(name);
            }
            map.insert(QStringLiteral("layouts"), layouts);
        }
        return map;
    }

    Q_INVOKABLE bool setLayoutGroup(int group)
    {
        if (group < 0 || group >= layoutNames.size()) {
            return false;
        }
        activeGroup = group;
        return true;
    }

Q_SIGNALS:
    void layoutChanged(const QVariantMap& layout);
};

class MockAccessibilityTarget : public QObject
{
    Q_OBJECT

public:
    explicit MockAccessibilityTarget(QObject* parent = nullptr)
        : QObject(parent)
    {
    }

    bool reducedMotion = false;
    double zoom = 1.0;
    bool invertColors = false;
    bool grayscale = false;
    bool inputMethodActive = false;

    Q_INVOKABLE QVariantMap status() const
    {
        return QVariantMap{
            {QStringLiteral("zoom"), zoom},
            {QStringLiteral("invertColors"), invertColors},
            {QStringLiteral("grayscale"), grayscale},
            {QStringLiteral("reducedMotion"), reducedMotion},
            {QStringLiteral("inputMethodBound"), true},
            {QStringLiteral("inputMethodActive"), inputMethodActive},
        };
    }

    Q_INVOKABLE bool setReducedMotion(bool enabled)
    {
        reducedMotion = enabled;
        return true;
    }

    Q_INVOKABLE bool setZoom(double factor)
    {
        zoom = factor;
        return true;
    }

    Q_INVOKABLE bool setInvertColors(bool enabled)
    {
        invertColors = enabled;
        return true;
    }

    Q_INVOKABLE bool setGrayscale(bool enabled)
    {
        grayscale = enabled;
        return true;
    }

Q_SIGNALS:
    void changed();
};

} // namespace

class TestKioskBridge : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void degradesCleanlyWhenSocketAbsent()
    {
        LanthornApp::PhosphorKioskBridge bridge;
        bridge.setSocketPathOverride(QString());
        bridge.start();

        QVERIFY(!bridge.available());
        QVERIFY(!bridge.connected());
        bridge.setLayoutGroup(1);
        bridge.setReducedMotion(true);
        bridge.stop();
    }

    void queriesLayoutsAndForwardsAccessibilityVerbs()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sockPath = temp.filePath(QStringLiteral("phosphor-kiosk.sock"));

        PhosphorIpc::IpcRouter router;
        MockInputTarget inputTarget;
        MockAccessibilityTarget accessTarget;
        QVERIFY(router.registerTarget(QStringLiteral("input"), &inputTarget));
        QVERIFY(router.registerTarget(QStringLiteral("accessibility"), &accessTarget));
        QVERIFY(router.start(sockPath));

        LanthornApp::PhosphorKioskBridge bridge;
        bridge.setSocketPathOverride(sockPath);
        bridge.start();

        QTRY_VERIFY(bridge.connected());
        QTRY_COMPARE(bridge.keyboards().size(), 3);
        QCOMPARE(bridge.keyboards().at(0).toMap().value(QStringLiteral("code")).toString(), QStringLiteral("US"));
        QCOMPARE(bridge.keyboards().at(1).toMap().value(QStringLiteral("code")).toString(), QStringLiteral("DE"));
        QCOMPARE(bridge.keyboards().at(2).toMap().value(QStringLiteral("code")).toString(), QStringLiteral("FR"));
        QTRY_VERIFY(bridge.inputMethodBound());

        bridge.setLayoutGroup(2);
        QTRY_COMPARE(inputTarget.activeGroup, 2);
        QTRY_COMPARE(bridge.currentKeyboardIndex(), 2);

        bridge.setReducedMotion(true);
        QTRY_VERIFY(accessTarget.reducedMotion);

        bridge.setZoom(1.5);
        QTRY_COMPARE(accessTarget.zoom, 1.5);

        bridge.setInvertColors(true);
        QTRY_VERIFY(accessTarget.invertColors);

        bridge.setGrayscale(true);
        QTRY_VERIFY(accessTarget.grayscale);

        bridge.stop();
        QVERIFY(!bridge.connected());
    }

    void handlesLayoutCountOnlyStatus()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sockPath = temp.filePath(QStringLiteral("phosphor-count-only.sock"));

        PhosphorIpc::IpcRouter router;
        MockInputTarget inputTarget;
        inputTarget.includeLayoutsArray = false;
        inputTarget.layoutNames = {QStringLiteral("German"), QStringLiteral("French")};
        inputTarget.activeGroup = 0;
        MockAccessibilityTarget accessTarget;
        QVERIFY(router.registerTarget(QStringLiteral("input"), &inputTarget));
        QVERIFY(router.registerTarget(QStringLiteral("accessibility"), &accessTarget));
        QVERIFY(router.start(sockPath));

        LanthornApp::PhosphorKioskBridge bridge;
        bridge.setSocketPathOverride(sockPath);
        bridge.start();

        QTRY_VERIFY(bridge.connected());
        QTRY_COMPARE(bridge.keyboards().size(), 2);
        QCOMPARE(bridge.keyboards().at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("German"));
        QCOMPARE(bridge.keyboards().at(0).toMap().value(QStringLiteral("code")).toString(), QStringLiteral("DE"));
        QCOMPARE(bridge.keyboards().at(1).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Layout 2"));
        QCOMPARE(bridge.currentKeyboardIndex(), 0);

        bridge.stop();
    }

    void handlesLayoutChangedAndAccessibilityEvents()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sockPath = temp.filePath(QStringLiteral("phosphor-events.sock"));

        PhosphorIpc::IpcRouter router;
        MockInputTarget inputTarget;
        MockAccessibilityTarget accessTarget;
        QVERIFY(router.registerTarget(QStringLiteral("input"), &inputTarget));
        QVERIFY(router.registerTarget(QStringLiteral("accessibility"), &accessTarget));
        QVERIFY(router.start(sockPath));

        LanthornApp::PhosphorKioskBridge bridge;
        bridge.setSocketPathOverride(sockPath);
        bridge.start();

        QTRY_VERIFY(bridge.connected());
        QTRY_COMPARE(bridge.keyboards().size(), 3);
        QTRY_VERIFY(router.hasSubscribers(QStringLiteral("input"), QStringLiteral("layoutChanged")));
        QTRY_VERIFY(router.hasSubscribers(QStringLiteral("accessibility"), QStringLiteral("changed")));

        QSignalSpy keyboardsSpy(&bridge, &LanthornApp::PhosphorKioskBridge::keyboardsChanged);
        QSignalSpy indexSpy(&bridge, &LanthornApp::PhosphorKioskBridge::currentKeyboardIndexChanged);

        // Broadcast unchanged entry name at index 1 -> index updates without spurious keyboardsChanged.
        router.broadcastEvent(
            QStringLiteral("input"), QStringLiteral("layoutChanged"),
            QJsonArray{QJsonObject{{QStringLiteral("index"), 1}, {QStringLiteral("name"), QStringLiteral("German")}}});
        QTRY_COMPARE(bridge.currentKeyboardIndex(), 1);
        QCOMPARE(indexSpy.count(), 1);
        QCOMPARE(keyboardsSpy.count(), 0);

        // Broadcast renamed entry at index 1 -> keyboardsChanged emits once.
        router.broadcastEvent(
            QStringLiteral("input"), QStringLiteral("layoutChanged"),
            QJsonArray{QJsonObject{{QStringLiteral("index"), 1}, {QStringLiteral("name"), QStringLiteral("Spanish")}}});
        QTRY_COMPARE(keyboardsSpy.count(), 1);
        QCOMPARE(bridge.keyboards().at(1).toMap().value(QStringLiteral("code")).toString(), QStringLiteral("ES"));

        // Out-of-range index triggers input.status refresh.
        const int beforeStatusCalls = inputTarget.statusCallCount;
        router.broadcastEvent(
            QStringLiteral("input"), QStringLiteral("layoutChanged"),
            QJsonArray{QJsonObject{{QStringLiteral("index"), 9}, {QStringLiteral("name"), QStringLiteral("Other")}}});
        QTRY_VERIFY(inputTarget.statusCallCount > beforeStatusCalls);

        // Broadcast accessibility.changed -> refreshes status from compositor.
        accessTarget.reducedMotion = true;
        accessTarget.inputMethodActive = true;
        router.broadcastEvent(QStringLiteral("accessibility"), QStringLiteral("changed"), QJsonArray{});
        QTRY_VERIFY(bridge.compositorReducedMotion());
        QTRY_VERIFY(bridge.inputMethodActive());

        bridge.stop();
    }

    void reconnectsAfterRouterRestart()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString sockPath = temp.filePath(QStringLiteral("phosphor-reconnect.sock"));

        PhosphorIpc::IpcRouter router;
        MockInputTarget inputTarget;
        MockAccessibilityTarget accessTarget;
        QVERIFY(router.registerTarget(QStringLiteral("input"), &inputTarget));
        QVERIFY(router.registerTarget(QStringLiteral("accessibility"), &accessTarget));
        QVERIFY(router.start(sockPath));

        LanthornApp::PhosphorKioskBridge bridge;
        bridge.setSocketPathOverride(sockPath);
        bridge.start();

        QTRY_VERIFY(bridge.connected());
        QTRY_COMPARE(bridge.keyboards().size(), 3);

        // Stop router -> bridge disconnects.
        router.stop();
        QTRY_VERIFY(!bridge.connected());

        // Restart router on same path -> bridge reconnects and re-syncs state.
        inputTarget.activeGroup = 2;
        QVERIFY(router.start(sockPath));
        QTRY_VERIFY_WITH_TIMEOUT(bridge.connected(), 5000);
        QTRY_COMPARE(bridge.currentKeyboardIndex(), 2);

        bridge.stop();
    }
};

QTEST_MAIN(TestKioskBridge)
#include "test_kiosk_bridge.moc"
