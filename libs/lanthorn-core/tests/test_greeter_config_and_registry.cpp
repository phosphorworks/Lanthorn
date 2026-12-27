// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/GreeterConfig.h>
#include <LanthornCore/GreeterRegistry.h>
#include <LanthornCore/ShaderPackCatalog.h>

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
            "shaderPack": "frost-border",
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
        QCOMPARE(loaded->shaderPack, QStringLiteral("frost-border"));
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
                                      "version": "1.0.0",
                                      "api_version": 1,
                                      "name": "Aurora Theme",
                                      "permissions": {
                                          "greeter.layout": "Provides Aurora login layout",
                                          "greeter.widget": "Provides Glow Clock widget"
                                      },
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
                                      "version": "1.0.0",
                                      "api_version": 1,
                                      "name": "Escape Mod",
                                      "permissions": {
                                          "greeter.layout": "Tests path containment"
                                      },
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

    void phosphorPackagesVettingRejectsDisallowedPermissionsAndBinaries()
    {
        const PhosphorPackages::AppProfile profile = lanthornPackageProfile();
        QCOMPARE(profile.appName, QStringLiteral("lanthorn"));
        QCOMPARE(profile.apiVersion, 1);
        QVERIFY(profile.permissionNames.contains(QStringLiteral("greeter.layout")));
        QVERIFY(profile.permissionNames.contains(QStringLiteral("greeter.widget")));
        QVERIFY(profile.permissionNames.contains(QStringLiteral("greeter.shader")));
        QVERIFY(profile.codeSuffixes.contains(QStringLiteral(".qml")));
        QVERIFY(profile.codeSuffixes.contains(QStringLiteral(".js")));
        QVERIFY(profile.codeSuffixes.contains(QStringLiteral(".glsl")));
        QVERIFY(profile.codeSuffixes.contains(QStringLiteral(".frag")));
        QVERIFY(profile.codeSuffixes.contains(QStringLiteral(".vert")));
        QVERIFY(!profile.codeSuffixes.contains(QStringLiteral(".sh")));
        QVERIFY(!profile.codeSuffixes.contains(QStringLiteral(".so")));

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const auto policy = currentUserPolicy();
        const QString pkgRoot = temp.filePath(QStringLiteral("packages"));
        QVERIFY(QDir().mkpath(pkgRoot));
        QCOMPARE(::chmod(pkgRoot.toUtf8().constData(), 0755), 0);

        auto makePkgDir = [&](const QString& name) {
            const QString dir = pkgRoot + QLatin1Char('/') + name;
            QDir().mkpath(dir);
            ::chmod(dir.toUtf8().constData(), 0755);
            return dir;
        };

        // 1. Disallowed permission (shell.exec).
        const QString badPermPkg = makePkgDir(QStringLiteral("bad-perm"));
        QVERIFY(writeFileWithMode(badPermPkg + QStringLiteral("/Layout.qml"), "import QtQuick\nItem {}\n", 0644));
        QVERIFY(writeFileWithMode(badPermPkg + QStringLiteral("/package.json"),
                                  R"({
                                      "id": "bad-perm",
                                      "version": "1.0.0",
                                      "api_version": 1,
                                      "permissions": {
                                          "greeter.layout": "Custom layout",
                                          "shell.exec": "Run arbitrary shell commands"
                                      },
                                      "layouts": [{"id": "bad-perm-layout", "source": "Layout.qml"}]
                                  })",
                                  0644));

        // 2. Missing required capability permission (declares layouts without greeter.layout).
        const QString missingPermPkg = makePkgDir(QStringLiteral("missing-perm"));
        QVERIFY(writeFileWithMode(missingPermPkg + QStringLiteral("/Layout.qml"), "import QtQuick\nItem {}\n", 0644));
        QVERIFY(writeFileWithMode(missingPermPkg + QStringLiteral("/package.json"),
                                  R"({
                                      "id": "missing-perm",
                                      "version": "1.0.0",
                                      "api_version": 1,
                                      "permissions": {},
                                      "layouts": [{"id": "missing-perm-layout", "source": "Layout.qml"}]
                                  })",
                                  0644));

        // 3. Contains an ELF binary file.
        const QString elfPkg = makePkgDir(QStringLiteral("elf-pkg"));
        QVERIFY(writeFileWithMode(elfPkg + QStringLiteral("/Layout.qml"), "import QtQuick\nItem {}\n", 0644));
        QVERIFY(writeFileWithMode(elfPkg + QStringLiteral("/payload.dat"),
                                  QByteArray("\x7f"
                                             "ELF\x02\x01\x01\x00",
                                             8),
                                  0644));
        QVERIFY(writeFileWithMode(elfPkg + QStringLiteral("/package.json"),
                                  R"({
                                      "id": "elf-pkg",
                                      "version": "1.0.0",
                                      "api_version": 1,
                                      "permissions": {"greeter.layout": "Provides ELF layout"},
                                      "layouts": [{"id": "elf-layout", "source": "Layout.qml"}]
                                  })",
                                  0644));

        // 4. Contains a shebang script file.
        const QString shebangPkg = makePkgDir(QStringLiteral("shebang-pkg"));
        QVERIFY(writeFileWithMode(shebangPkg + QStringLiteral("/Layout.qml"), "import QtQuick\nItem {}\n", 0644));
        QVERIFY(writeFileWithMode(shebangPkg + QStringLiteral("/helper.txt"), "#!/bin/sh\necho pwn\n", 0644));
        QVERIFY(writeFileWithMode(shebangPkg + QStringLiteral("/package.json"),
                                  R"({
                                      "id": "shebang-pkg",
                                      "version": "1.0.0",
                                      "api_version": 1,
                                      "permissions": {"greeter.layout": "Provides shebang layout"},
                                      "layouts": [{"id": "shebang-layout", "source": "Layout.qml"}]
                                  })",
                                  0644));

        // 5. Contains an executable-mode file.
        const QString execBitPkg = makePkgDir(QStringLiteral("execbit-pkg"));
        QVERIFY(writeFileWithMode(execBitPkg + QStringLiteral("/Layout.qml"), "import QtQuick\nItem {}\n", 0755));
        QVERIFY(writeFileWithMode(execBitPkg + QStringLiteral("/package.json"),
                                  R"({
                                      "id": "execbit-pkg",
                                      "version": "1.0.0",
                                      "api_version": 1,
                                      "permissions": {"greeter.layout": "Provides exec layout"},
                                      "layouts": [{"id": "execbit-layout", "source": "Layout.qml"}]
                                  })",
                                  0644));

        // 6. Valid package beside the rejected ones still loads cleanly.
        const QString cleanPkg = makePkgDir(QStringLiteral("clean-pkg"));
        QVERIFY(writeFileWithMode(cleanPkg + QStringLiteral("/Layout.qml"), "import QtQuick\nItem {}\n", 0644));
        QVERIFY(writeFileWithMode(cleanPkg + QStringLiteral("/package.json"),
                                  R"({
                                      "id": "clean-pkg",
                                      "version": "1.2.3",
                                      "api_version": 1,
                                      "permissions": {"greeter.layout": "Provides clean login layout"},
                                      "layouts": [{"id": "clean-layout", "name": "Clean", "source": "Layout.qml"}]
                                  })",
                                  0644));

        GreeterRegistry reg;
        reg.registerBuiltins();
        const QList<PackageLoadError> errors = reg.loadSystemPackages({pkgRoot}, policy);

        QVERIFY(reg.layout(QStringLiteral("clean-layout")).has_value());
        QVERIFY(!reg.layout(QStringLiteral("bad-perm-layout")).has_value());
        QVERIFY(!reg.layout(QStringLiteral("missing-perm-layout")).has_value());
        QVERIFY(!reg.layout(QStringLiteral("elf-layout")).has_value());
        QVERIFY(!reg.layout(QStringLiteral("shebang-layout")).has_value());
        QVERIFY(!reg.layout(QStringLiteral("execbit-layout")).has_value());

        auto hasErrorFor = [&](const QString& id, const QString& needle) {
            for (const PackageLoadError& err : errors) {
                if (err.packageId == id && err.reason.contains(needle, Qt::CaseInsensitive)) {
                    return true;
                }
            }
            return false;
        };

        QVERIFY2(hasErrorFor(QStringLiteral("bad-perm"), QStringLiteral("permission")),
                 "Expected permission rejection diagnostic for bad-perm");
        QVERIFY2(hasErrorFor(QStringLiteral("missing-perm"), QStringLiteral("greeter.layout")),
                 "Expected greeter.layout permission diagnostic for missing-perm");
        QVERIFY2(hasErrorFor(QStringLiteral("elf-pkg"), QStringLiteral("binary")),
                 "Expected binary rejection diagnostic for elf-pkg");
        QVERIFY2(hasErrorFor(QStringLiteral("shebang-pkg"), QStringLiteral("#!")),
                 "Expected shebang rejection diagnostic for shebang-pkg");
        QVERIFY2(hasErrorFor(QStringLiteral("execbit-pkg"), QStringLiteral("executable")),
                 "Expected executable bit rejection diagnostic for execbit-pkg");
    }

    void shaderPackCatalogDiscoversVettedPacksAndRejectsUnsafePacks()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const auto policy = currentUserPolicy();
        const QString shaderRoot = temp.filePath(QStringLiteral("shaders"));
        QVERIFY(QDir().mkpath(shaderRoot));
        QCOMPARE(::chmod(shaderRoot.toUtf8().constData(), 0755), 0);

        // 1. Valid vetted shader pack.
        const QString goodPack = shaderRoot + QStringLiteral("/frost-border");
        QVERIFY(QDir().mkpath(goodPack));
        QCOMPARE(::chmod(goodPack.toUtf8().constData(), 0755), 0);
        const QString fragPath = goodPack + QStringLiteral("/effect.frag");
        QVERIFY(writeFileWithMode(fragPath, "vec4 pSurface(vec2 uv) { return texture(uTexture0, uv); }\n", 0644));
        QVERIFY(writeFileWithMode(goodPack + QStringLiteral("/metadata.json"),
                                  R"({
                                      "id": "frost-border",
                                      "name": "Frost Border",
                                      "fragmentShader": "effect.frag",
                                      "paddingParam": "glowSize",
                                      "parameters": [
                                          {"id": "glowSize", "type": "float", "default": 12.0, "min": 0.0, "max": 48.0}
                                      ]
                                  })",
                                  0644));

        // 2. World-writable shader pack directory.
        const QString writablePack = shaderRoot + QStringLiteral("/writable-pack");
        QVERIFY(QDir().mkpath(writablePack));
        QCOMPARE(::chmod(writablePack.toUtf8().constData(), 0777), 0);
        QVERIFY(writeFileWithMode(writablePack + QStringLiteral("/effect.frag"),
                                  "vec4 pSurface(vec2 uv) { return vec4(1.0); }\n", 0644));
        QVERIFY(writeFileWithMode(writablePack + QStringLiteral("/metadata.json"),
                                  R"({"id": "writable-pack", "fragmentShader": "effect.frag"})", 0644));

        // 3. Symlinked shader pack directory.
        const QString symTarget = temp.filePath(QStringLiteral("sym-shader-target"));
        QVERIFY(QDir().mkpath(symTarget));
        QCOMPARE(::chmod(symTarget.toUtf8().constData(), 0755), 0);
        QVERIFY(writeFileWithMode(symTarget + QStringLiteral("/effect.frag"),
                                  "vec4 pSurface(vec2 uv) { return vec4(1.0); }\n", 0644));
        QVERIFY(writeFileWithMode(symTarget + QStringLiteral("/metadata.json"),
                                  R"({"id": "symlink-pack", "fragmentShader": "effect.frag"})", 0644));
        QCOMPARE(::symlink(symTarget.toUtf8().constData(),
                           (shaderRoot + QStringLiteral("/symlink-pack")).toUtf8().constData()),
                 0);

        // 4. Path escape in fragmentShader.
        const QString outsideFrag = temp.filePath(QStringLiteral("outside.frag"));
        QVERIFY(writeFileWithMode(outsideFrag, "vec4 pSurface(vec2 uv) { return vec4(1.0); }\n", 0644));
        const QString escapePack = shaderRoot + QStringLiteral("/escape-pack");
        QVERIFY(QDir().mkpath(escapePack));
        QCOMPARE(::chmod(escapePack.toUtf8().constData(), 0755), 0);
        QVERIFY(writeFileWithMode(escapePack + QStringLiteral("/metadata.json"),
                                  R"({"id": "escape-pack", "fragmentShader": "../../outside.frag"})", 0644));

        // 5. Executable fragment shader file.
        const QString execPack = shaderRoot + QStringLiteral("/exec-pack");
        QVERIFY(QDir().mkpath(execPack));
        QCOMPARE(::chmod(execPack.toUtf8().constData(), 0755), 0);
        QVERIFY(writeFileWithMode(execPack + QStringLiteral("/effect.frag"),
                                  "vec4 pSurface(vec2 uv) { return vec4(1.0); }\n", 0755));
        QVERIFY(writeFileWithMode(execPack + QStringLiteral("/metadata.json"),
                                  R"({"id": "exec-pack", "fragmentShader": "effect.frag"})", 0644));

        ShaderPackCatalog catalog;
        const QList<ShaderPackLoadError> errors =
            catalog.loadSystemPacks({temp.filePath(QStringLiteral("absent-shaders")), shaderRoot}, policy);

        QVERIFY(catalog.hasPack(QStringLiteral("frost-border")));
        QCOMPARE(catalog.packIds(), QStringList({QStringLiteral("frost-border")}));
        QVERIFY(!catalog.hasPack(QStringLiteral("writable-pack")));
        QVERIFY(!catalog.hasPack(QStringLiteral("symlink-pack")));
        QVERIFY(!catalog.hasPack(QStringLiteral("escape-pack")));
        QVERIFY(!catalog.hasPack(QStringLiteral("exec-pack")));
        QCOMPARE(errors.size(), 4);

        const auto packOpt = catalog.pack(QStringLiteral("frost-border"));
        QVERIFY(packOpt.has_value());
        QCOMPARE(packOpt->fragmentShaderPath, QFileInfo(fragPath).canonicalFilePath());
        QCOMPARE(catalog.outerPadding(QStringLiteral("frost-border")), 12.0);

        const PhosphorSurfaceShaders::SurfaceThemeColors theme{
            QColor(0x3b, 0x82, 0xf6),
            QColor(0x33, 0x41, 0x55),
            QColor(0x0b, 0x10, 0x20),
            QColor(0xe6, 0xed, 0xff),
        };
        const QVariantMap stage = catalog.composeStageMap(QStringLiteral("frost-border"), theme);
        QVERIFY(!stage.isEmpty());
        QCOMPARE(stage.value(QStringLiteral("source")).toUrl(),
                 QUrl::fromLocalFile(QFileInfo(fragPath).canonicalFilePath()));
        QVERIFY(stage.value(QStringLiteral("preamble")).toString().contains(QStringLiteral("p_glowSize")));
    }
};

QTEST_GUILESS_MAIN(TestGreeterConfigAndRegistry)
#include "test_greeter_config_and_registry.moc"
