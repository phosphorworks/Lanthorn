// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/GreeterConfig.h>
#include <LanthornCore/GreeterRegistry.h>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <sys/stat.h>
#include <unistd.h>

using namespace LanthornCore;

namespace {

PathSecurityPolicy currentUserPolicy()
{
    PathSecurityPolicy policy;
    policy.requireOwner = true;
    policy.expectedOwnerUid = ::geteuid();
    policy.rejectGroupOrWorldWritable = true;
    policy.rejectSymlinks = true;
    return policy;
}

bool writeFileWithMode(const QString& path, const QByteArray& content, mode_t mode)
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

} // namespace

class TestGreeterConfigAndRegistry : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void loadsSystemConfigAndVetsFilesAndLookPath()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const auto policy = currentUserPolicy();

        // Missing config file yields clean defaults.
        const auto defaults = GreeterConfig::load(temp.filePath(QStringLiteral("missing.json")), policy);
        QVERIFY(defaults.has_value());
        QCOMPARE(defaults->layout, QStringLiteral("centered"));
        QVERIFY(!defaults->hideUsers);
        QVERIFY(defaults->accountLooks);

        // Relative or traversal config path is rejected even if target does not exist.
        QVERIFY(!GreeterConfig::load(QStringLiteral("relative/missing.json"), policy).has_value());
        QVERIFY(!GreeterConfig::load(temp.path() + QStringLiteral("/../missing.json"), policy).has_value());

        // Vetted config with vetted lookPath.
        const QString lookDir = temp.filePath(QStringLiteral("dusk-look"));
        QVERIFY(QDir().mkpath(lookDir));
        QCOMPARE(::chmod(lookDir.toUtf8().constData(), 0755), 0);

        const QString cfgPath = temp.filePath(QStringLiteral("config.json"));
        const QByteArray json = QStringLiteral(R"({
            "layout": "side",
            "lookPath": "%1",
            "hideUsers": true,
            "accountLooks": false,
            "modSearchPaths": ["/usr/share/lanthorn/packages"],
            "shaderPackPaths": [],
            "looksDir": "/var/lib/lanthorn/looks",
            "stateDir": "/var/lib/lanthorn"
        })")
                                    .arg(lookDir)
                                    .toUtf8();
        QVERIFY(writeFileWithMode(cfgPath, json, 0644));

        const auto loaded = GreeterConfig::load(cfgPath, policy);
        QVERIFY2(loaded.has_value(), qPrintable(loaded.error_or(QString())));
        QCOMPARE(loaded->layout, QStringLiteral("side"));
        QCOMPARE(loaded->lookPath, QFileInfo(lookDir).canonicalFilePath());
        QVERIFY(loaded->hideUsers);
        QVERIFY(!loaded->accountLooks);
        QCOMPARE(loaded->modSearchPaths, QStringList({QStringLiteral("/usr/share/lanthorn/packages")}));
        QVERIFY(loaded->shaderPackPaths.isEmpty());
        QVERIFY(loaded->warnings.isEmpty());

        // World-writable config file is rejected.
        QCOMPARE(::chmod(cfgPath.toUtf8().constData(), 0666), 0);
        QVERIFY(!GreeterConfig::load(cfgPath, policy).has_value());
        QCOMPARE(::chmod(cfgPath.toUtf8().constData(), 0644), 0);

        // Unvetted (writable) lookPath directory is dropped with a warning.
        QCOMPARE(::chmod(lookDir.toUtf8().constData(), 0777), 0);
        const auto withBadLookDir = GreeterConfig::load(cfgPath, policy);
        QVERIFY(withBadLookDir.has_value());
        QVERIFY(withBadLookDir->lookPath.isEmpty());
        QVERIFY(!withBadLookDir->warnings.isEmpty());
        QVERIFY(withBadLookDir->warnings.first().contains(QLatin1String("writable")));

        // Unvetted regular-file lookPath reports the file error rather than "not a directory".
        const QString badLookFile = temp.filePath(QStringLiteral("writable-look.png"));
        QVERIFY(writeFileWithMode(badLookFile, "png", 0666));
        const QString badLookCfg = temp.filePath(QStringLiteral("bad-look-file.json"));
        QVERIFY(writeFileWithMode(
            badLookCfg,
            QStringLiteral(R"({"lookPath": "%1", "hideUsers": "not-a-bool", "modSearchPaths": [42, ""]})")
                .arg(badLookFile)
                .toUtf8(),
            0644));
        const auto withBadLookFile = GreeterConfig::load(badLookCfg, policy);
        QVERIFY(withBadLookFile.has_value());
        QVERIFY(withBadLookFile->lookPath.isEmpty());
        QCOMPARE(withBadLookFile->modSearchPaths, GreeterConfig::defaultModSearchPaths());
        QVERIFY(withBadLookFile->warnings.size() >= 3);
        QVERIFY(withBadLookFile->warnings.last().contains(QLatin1String("writable")));

        // Non-object JSON root is rejected with a clear message.
        const QString arrayCfg = temp.filePath(QStringLiteral("array.json"));
        QVERIFY(writeFileWithMode(arrayCfg, "[]", 0644));
        const auto arrayRes = GreeterConfig::load(arrayCfg, policy);
        QVERIFY(!arrayRes.has_value());
        QVERIFY(arrayRes.error().contains(QLatin1String("object")));
    }

    void accessibilityPrefsStoreAtomicPersistence()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        AccessibilityPrefsStore store(temp.filePath(QStringLiteral("state")));
        const AccessibilityPrefs initial = store.load();
        QCOMPARE(initial, AccessibilityPrefs{});

        AccessibilityPrefs updated;
        updated.largeText = true;
        updated.highContrast = true;
        updated.reducedMotion = true;
        const auto saved = store.save(updated);
        QVERIFY2(saved.has_value(), qPrintable(saved.error_or(QString())));

        const AccessibilityPrefs reloaded = store.load();
        QCOMPARE(reloaded, updated);
    }

    void builtinRegistryAndLayoutResolution()
    {
        GreeterRegistry reg;
        reg.registerBuiltins();

        QCOMPARE(reg.layouts().size(), 4);
        QCOMPARE(reg.widgets().size(), 8);
        QVERIFY(reg.layout(QStringLiteral("centered")).has_value());
        QVERIFY(reg.layout(QStringLiteral("side")).has_value());
        QVERIFY(reg.layout(QStringLiteral("minimal")).has_value());
        QVERIFY(reg.layout(QStringLiteral("fallback")).has_value());
        QVERIFY(reg.layout(QStringLiteral("minimal"))->bare);

        for (const QString& widgetId :
             {QStringLiteral("clock"), QStringLiteral("user"), QStringLiteral("session"), QStringLiteral("power"),
              QStringLiteral("keyboard"), QStringLiteral("access"), QStringLiteral("host"), QStringLiteral("status")}) {
            QVERIFY2(reg.widget(widgetId).has_value(), qPrintable(widgetId));
        }

        // Minimum size falls back to "centered". Empty outputSize does not shrink.
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("side"), QSize(0, 0)), QStringLiteral("side"));
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("side"), QSize(1280, 720)), QStringLiteral("side"));
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("side"), QSize(640, 480)), QStringLiteral("centered"));
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("minimal"), QSize(500, 400)), QStringLiteral("centered"));
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("minimal"), QSize(800, 600)), QStringLiteral("minimal"));

        // Unknown and failed layouts resolve to "fallback".
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("nonexistent"), QSize(1920, 1080)),
                 QStringLiteral("fallback"));

        reg.markLayoutFailed(QStringLiteral("side"), QStringLiteral("QML syntax error"));
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("side"), QSize(1920, 1080)), QStringLiteral("fallback"));

        // Re-registering a working layout clears its failed state.
        reg.registerBuiltins();
        QVERIFY(!reg.isLayoutFailed(QStringLiteral("side")));
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("side"), QSize(1920, 1080)), QStringLiteral("side"));

        // Mods cannot replace the built-in fallback layout.
        GreeterLayoutEntry evilFallback;
        evilFallback.id = QStringLiteral("fallback");
        evilFallback.name = QStringLiteral("Evil");
        evilFallback.qmlSource = QStringLiteral("file:///tmp/evil.qml");
        evilFallback.builtin = false;
        QVERIFY(!reg.registerLayout(evilFallback, true));
        QVERIFY(reg.layout(QStringLiteral("fallback"))->builtin);
    }

    void loadsVettedSystemPackagesAndRejectsUnsafeMods()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const auto policy = currentUserPolicy();
        const QString pkgRoot = temp.filePath(QStringLiteral("packages"));
        QVERIFY(QDir().mkpath(pkgRoot));
        QCOMPARE(::chmod(pkgRoot.toUtf8().constData(), 0755), 0);

        // 1. Valid vetted package with a layout and a custom widget.
        const QString goodPkg = pkgRoot + QStringLiteral("/aurora");
        QVERIFY(QDir().mkpath(goodPkg + QStringLiteral("/layouts")));
        QVERIFY(QDir().mkpath(goodPkg + QStringLiteral("/widgets")));
        QCOMPARE(::chmod(goodPkg.toUtf8().constData(), 0755), 0);
        QCOMPARE(::chmod((goodPkg + QStringLiteral("/layouts")).toUtf8().constData(), 0755), 0);
        QCOMPARE(::chmod((goodPkg + QStringLiteral("/widgets")).toUtf8().constData(), 0755), 0);
        const QString auroraQml = goodPkg + QStringLiteral("/layouts/Aurora.qml");
        const QString clockQml = goodPkg + QStringLiteral("/widgets/GlowClock.qml");
        QVERIFY(writeFileWithMode(auroraQml, "import QtQuick\nItem {}\n", 0644));
        QVERIFY(writeFileWithMode(clockQml, "import QtQuick\nItem {}\n", 0644));
        QVERIFY(writeFileWithMode(goodPkg + QStringLiteral("/package.json"),
                                  R"({
                                      "id": "aurora",
                                      "name": "Aurora Theme",
                                      "layouts": [
                                          {"id": "aurora", "name": "Aurora", "source": "layouts/Aurora.qml", "minimum": {"width": 900, "height": 600}}
                                      ],
                                      "widgets": [
                                          {"id": "clock", "name": "Glow Clock", "source": "widgets/GlowClock.qml", "places": ["free", "bar"], "panel": true}
                                      ]
                                  })",
                                  0644));

        // 2. Package trying to poison built-in "centered" and escape with "..".
        const QString outsideQml = temp.filePath(QStringLiteral("outside.qml"));
        QVERIFY(writeFileWithMode(outsideQml, "import QtQuick\nItem {}\n", 0644));

        const QString escapePkg = pkgRoot + QStringLiteral("/escape-mod");
        QVERIFY(QDir().mkpath(escapePkg));
        QCOMPARE(::chmod(escapePkg.toUtf8().constData(), 0755), 0);
        QVERIFY(writeFileWithMode(escapePkg + QStringLiteral("/package.json"),
                                  R"({
                                      "id": "escape-mod",
                                      "name": "Escape Mod",
                                      "layouts": [
                                          {"id": "escape", "name": "Escape", "source": "../../outside.qml"},
                                          {"id": "centered", "name": "Bad Centered", "source": "../../outside.qml"}
                                      ]
                                  })",
                                  0644));

        // 3. World-writable package directory.
        const QString writablePkg = pkgRoot + QStringLiteral("/writable-mod");
        QVERIFY(QDir().mkpath(writablePkg));
        QCOMPARE(::chmod(writablePkg.toUtf8().constData(), 0777), 0);
        QVERIFY(writeFileWithMode(writablePkg + QStringLiteral("/Main.qml"), "Item {}", 0644));
        QVERIFY(writeFileWithMode(writablePkg + QStringLiteral("/package.json"),
                                  R"({"id": "writable-mod", "layouts": [{"id": "writable", "source": "Main.qml"}]})",
                                  0644));

        // 4. Symlinked package directory.
        const QString realTarget = temp.filePath(QStringLiteral("symlink-target"));
        QVERIFY(QDir().mkpath(realTarget));
        QCOMPARE(::chmod(realTarget.toUtf8().constData(), 0755), 0);
        const QString symPkg = pkgRoot + QStringLiteral("/symlink-mod");
        QCOMPARE(::symlink(realTarget.toUtf8().constData(), symPkg.toUtf8().constData()), 0);

        GreeterRegistry reg;
        reg.registerBuiltins();
        const QList<PackageLoadError> errors = reg.loadSystemPackages({pkgRoot}, policy);

        // Good package registered with file:// QML URLs.
        const auto aurora = reg.layout(QStringLiteral("aurora"));
        QVERIFY(aurora.has_value());
        QVERIFY(!aurora->builtin);
        QCOMPARE(aurora->qmlSource, QUrl::fromLocalFile(QFileInfo(auroraQml).canonicalFilePath()).toString());
        QCOMPARE(aurora->minimumSize, QSize(900, 600));
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("aurora"), QSize(1280, 720)), QStringLiteral("aurora"));
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("aurora"), QSize(800, 600)), QStringLiteral("centered"));

        // Built-in "centered" was NOT poisoned by escape-mod's rejected override.
        QVERIFY(!reg.isLayoutFailed(QStringLiteral("centered")));
        QVERIFY(reg.layout(QStringLiteral("centered"))->builtin);

        // Widget override registered with file:// URL and canonical "panel" flag.
        const auto clock = reg.widget(QStringLiteral("clock"));
        QVERIFY(clock.has_value());
        QCOMPARE(clock->name, QStringLiteral("Glow Clock"));
        QCOMPARE(clock->packageId, QStringLiteral("aurora"));
        QVERIFY(clock->hasPanel);
        QCOMPARE(clock->qmlSource, QUrl::fromLocalFile(QFileInfo(clockQml).canonicalFilePath()).toString());

        // Unsafe packages rejected with errors and fallback behavior.
        QVERIFY(!reg.layout(QStringLiteral("escape")).has_value());
        QVERIFY(!reg.layout(QStringLiteral("writable")).has_value());
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("escape"), QSize(1920, 1080)), QStringLiteral("fallback"));
        QCOMPARE(reg.resolveLayoutForSize(QStringLiteral("writable"), QSize(1920, 1080)), QStringLiteral("fallback"));
        QVERIFY(errors.size() >= 4);
    }
};

QTEST_GUILESS_MAIN(TestGreeterConfigAndRegistry)
#include "test_greeter_config_and_registry.moc"
