// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/LookExporter.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>
#include <unistd.h>

using namespace LanthornCore;

namespace {

bool writeBytes(const QString& path, const QByteArray& content, mode_t mode = 0644)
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

QByteArray readAllBytes(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return f.readAll();
}

QJsonObject makePresetEnvelope(const QJsonObject& settings)
{
    return QJsonObject{
        {QStringLiteral("version"), 1},
        {QStringLiteral("settings"), settings},
    };
}

} // namespace

class TestLookExporter : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void exportsPresetWithWallpaperCopyAndPathRewrite()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString homeDir = temp.filePath(QStringLiteral("fake-home"));
        QVERIFY(QDir().mkpath(homeDir));
        const QString srcWallpaper = homeDir + QStringLiteral("/dusk-sky.png");
        const QString otherPrivateWallpaper = homeDir + QStringLiteral("/private-secondary.png");
        const QByteArray wallpaperBytes = QByteArrayLiteral("\x89PNG\r\n\x1a\nFAKE_PNG_DATA_12345");
        QVERIFY(writeBytes(srcWallpaper, wallpaperBytes, 0600));
        QVERIFY(writeBytes(otherPrivateWallpaper, QByteArrayLiteral("other"), 0600));

        const QString presetPath = homeDir + QStringLiteral("/preset.json");
        const QJsonObject settings{
            {QStringLiteral("palette"), QStringLiteral("wallpaper")},
            {QStringLiteral("wallpaperScheme"), QStringLiteral("tonal-spot")},
            {QStringLiteral("wallpapers"),
             QJsonObject{
                 {QString(),
                  QJsonObject{
                      {QStringLiteral("path"), srcWallpaper},
                      {QStringLiteral("fit"), QStringLiteral("fill")},
                  }},
                 {QStringLiteral("HDMI-A-1"),
                  QJsonObject{
                      {QStringLiteral("path"), otherPrivateWallpaper},
                      {QStringLiteral("fit"), QStringLiteral("fill")},
                  }},
             }},
            {QStringLiteral("wallpaperTraits"),
             QJsonObject{
                 {QStringLiteral("path"), srcWallpaper},
                 {QStringLiteral("luminance"), 0.25},
                 {QStringLiteral("luminanceLow"), 0.08},
                 {QStringLiteral("luminanceHigh"), 0.62},
             }},
            {QStringLiteral("wallpaperPalette"),
             QJsonObject{
                 {QStringLiteral("path"), srcWallpaper},
                 {QStringLiteral("scheme"), QStringLiteral("tonal-spot")},
             }},
        };
        QVERIFY(
            writeBytes(presetPath, QJsonDocument(makePresetEnvelope(settings)).toJson(QJsonDocument::Indented), 0600));

        const QString targetDir = temp.filePath(QStringLiteral("looks/alice"));
        const auto res = exportLookFromPreset(presetPath, targetDir);
        QVERIFY2(res.has_value(), qPrintable(res.error_or(QString())));

        const QString canonicalTarget = QFileInfo(targetDir).canonicalFilePath();
        const QString expectedAppearance = QDir(canonicalTarget).filePath(QStringLiteral("appearance.json"));
        const QString expectedWallpaper = QDir(canonicalTarget).filePath(QStringLiteral("wallpaper.png"));
        QCOMPARE(*res, expectedAppearance);

        struct stat dirSt{};
        QCOMPARE(::lstat(canonicalTarget.toUtf8().constData(), &dirSt), 0);
        QCOMPARE(dirSt.st_mode & 0777, mode_t(0755));

        struct stat appSt{};
        QCOMPARE(::lstat(expectedAppearance.toUtf8().constData(), &appSt), 0);
        QCOMPARE(appSt.st_mode & 0777, mode_t(0644));

        struct stat wpSt{};
        QCOMPARE(::lstat(expectedWallpaper.toUtf8().constData(), &wpSt), 0);
        QCOMPARE(wpSt.st_mode & 0777, mode_t(0644));
        QCOMPARE(readAllBytes(expectedWallpaper), wallpaperBytes);

        const QJsonObject exportedRoot = QJsonDocument::fromJson(readAllBytes(expectedAppearance)).object();
        QCOMPARE(exportedRoot.value(QLatin1String("version")).toInt(), 1);
        const QJsonObject exportedSettings = exportedRoot.value(QLatin1String("settings")).toObject();
        const QJsonObject exportedWallpapers = exportedSettings.value(QLatin1String("wallpapers")).toObject();
        QCOMPARE(exportedWallpapers.size(), 1);
        QVERIFY(!exportedWallpapers.contains(QStringLiteral("HDMI-A-1")));
        QCOMPARE(exportedWallpapers.value(QString()).toObject().value(QLatin1String("path")).toString(),
                 expectedWallpaper);
        QCOMPARE(
            exportedSettings.value(QLatin1String("wallpaperTraits")).toObject().value(QLatin1String("path")).toString(),
            expectedWallpaper);
        QCOMPARE(exportedSettings.value(QLatin1String("wallpaperPalette"))
                     .toObject()
                     .value(QLatin1String("path"))
                     .toString(),
                 expectedWallpaper);
    }

    void exportsPresetWithoutWallpaperAndCleansStaleWallpapers()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString targetDir = temp.filePath(QStringLiteral("looks/bob"));

        // First export with .png wallpaper.
        const QString wpPng = temp.filePath(QStringLiteral("first.png"));
        QVERIFY(writeBytes(wpPng, QByteArrayLiteral("png-bytes"), 0600));
        const QString pngPreset = temp.filePath(QStringLiteral("png-preset.json"));
        QVERIFY(
            writeBytes(pngPreset,
                       QJsonDocument(makePresetEnvelope(QJsonObject{
                                         {QStringLiteral("wallpapers"),
                                          QJsonObject{{QString(),
                                                       QJsonObject{{QStringLiteral("path"), wpPng},
                                                                   {QStringLiteral("fit"), QStringLiteral("fill")}}}}},
                                     }))
                           .toJson(),
                       0600));
        const auto pngRes = exportLookFromPreset(pngPreset, targetDir);
        QVERIFY2(pngRes.has_value(), qPrintable(pngRes.error_or(QString())));
        QVERIFY(QFileInfo::exists(QDir(targetDir).filePath(QStringLiteral("wallpaper.png"))));

        // Second export with .jpg wallpaper removes stale wallpaper.png.
        const QString wpJpg = temp.filePath(QStringLiteral("second.jpg"));
        QVERIFY(writeBytes(wpJpg, QByteArrayLiteral("jpg-bytes"), 0600));
        const QString jpgPreset = temp.filePath(QStringLiteral("jpg-preset.json"));
        QVERIFY(
            writeBytes(jpgPreset,
                       QJsonDocument(makePresetEnvelope(QJsonObject{
                                         {QStringLiteral("wallpapers"),
                                          QJsonObject{{QString(),
                                                       QJsonObject{{QStringLiteral("path"), wpJpg},
                                                                   {QStringLiteral("fit"), QStringLiteral("fill")}}}}},
                                     }))
                           .toJson(),
                       0600));
        const auto jpgRes = exportLookFromPreset(jpgPreset, targetDir);
        QVERIFY2(jpgRes.has_value(), qPrintable(jpgRes.error_or(QString())));
        QVERIFY(!QFileInfo::exists(QDir(targetDir).filePath(QStringLiteral("wallpaper.png"))));
        QVERIFY(QFileInfo::exists(QDir(targetDir).filePath(QStringLiteral("wallpaper.jpg"))));

        // Third export without any wallpaper removes stale wallpaper.jpg too.
        const QString noWpPreset = temp.filePath(QStringLiteral("no-wp.json"));
        QVERIFY(writeBytes(noWpPreset,
                           QJsonDocument(makePresetEnvelope(QJsonObject{
                                             {QStringLiteral("palette"), QStringLiteral("ember")},
                                             {QStringLiteral("accent"), QStringLiteral("amber")},
                                             {QStringLiteral("wallpapers"), QJsonObject{}},
                                         }))
                               .toJson(),
                           0600));
        const auto noWpRes = exportLookFromPreset(noWpPreset, targetDir);
        QVERIFY2(noWpRes.has_value(), qPrintable(noWpRes.error_or(QString())));

        const QStringList entries = QDir(targetDir).entryList(QDir::Files | QDir::NoDotAndDotDot);
        QCOMPARE(entries, QStringList({QStringLiteral("appearance.json")}));

        const QJsonObject exported = QJsonDocument::fromJson(readAllBytes(*noWpRes)).object();
        QCOMPARE(exported.value(QLatin1String("version")).toInt(), 1);
        QCOMPARE(exported.value(QLatin1String("settings")).toObject().value(QLatin1String("palette")).toString(),
                 QStringLiteral("ember"));
    }

    void rejectsMalformedJsonAndInvalidEnvelope()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString badJson = temp.filePath(QStringLiteral("broken.json"));
        QVERIFY(writeBytes(badJson, "{ not valid json"));
        const auto badRes = exportLookFromPreset(badJson, temp.filePath(QStringLiteral("out-bad")));
        QVERIFY(!badRes.has_value());
        QVERIFY(badRes.error().contains(QLatin1String("Malformed JSON")));

        const QString arrayJson = temp.filePath(QStringLiteral("array.json"));
        QVERIFY(writeBytes(arrayJson, "[1, 2, 3]"));
        const auto arrRes = exportLookFromPreset(arrayJson, temp.filePath(QStringLiteral("out-array")));
        QVERIFY(!arrRes.has_value());
        QVERIFY(arrRes.error().contains(QLatin1String("object")));

        // Flat object without version/settings envelope is rejected.
        const QString flatJson = temp.filePath(QStringLiteral("flat.json"));
        QVERIFY(writeBytes(flatJson, R"({"palette": "ember"})"));
        const auto flatRes = exportLookFromPreset(flatJson, temp.filePath(QStringLiteral("out-flat")));
        QVERIFY(!flatRes.has_value());
        QVERIFY(flatRes.error().contains(QLatin1String("version")));

        // Wrong version is rejected.
        const QString v2Json = temp.filePath(QStringLiteral("v2.json"));
        QVERIFY(writeBytes(v2Json, R"({"version": 2, "settings": {}})"));
        const auto v2Res = exportLookFromPreset(v2Json, temp.filePath(QStringLiteral("out-v2")));
        QVERIFY(!v2Res.has_value());
        QVERIFY(v2Res.error().contains(QLatin1String("version")));

        // Non-object settings is rejected.
        const QString badSettings = temp.filePath(QStringLiteral("bad-settings.json"));
        QVERIFY(writeBytes(badSettings, R"({"version": 1, "settings": []})"));
        const auto badSettingsRes =
            exportLookFromPreset(badSettings, temp.filePath(QStringLiteral("out-bad-settings")));
        QVERIFY(!badSettingsRes.has_value());
        QVERIFY(badSettingsRes.error().contains(QLatin1String("settings")));
    }

    void rejectsNulByteAndSymlinkWallpaperSources()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        // NUL-byte injection in wallpaper path.
        const QString nulPreset = temp.filePath(QStringLiteral("nul.json"));
        QVERIFY(writeBytes(
            nulPreset,
            R"({"version":1,"settings":{"wallpapers":{"":{"path":"/etc/shadow\u0000.png","fit":"fill"}}}})"));
        const auto nulRes = exportLookFromPreset(nulPreset, temp.filePath(QStringLiteral("out-nul")));
        QVERIFY(!nulRes.has_value());
        QVERIFY(nulRes.error().contains(QLatin1String("NUL")));

        // Symlinked wallpaper source is rejected.
        const QString realWp = temp.filePath(QStringLiteral("real.png"));
        QVERIFY(writeBytes(realWp, QByteArrayLiteral("pngdata"), 0600));
        const QString symWp = temp.filePath(QStringLiteral("sym.png"));
        QCOMPARE(::symlink(realWp.toUtf8().constData(), symWp.toUtf8().constData()), 0);
        const QString symPreset = temp.filePath(QStringLiteral("sym-wp.json"));
        QVERIFY(
            writeBytes(symPreset,
                       QJsonDocument(makePresetEnvelope(QJsonObject{
                                         {QStringLiteral("wallpapers"),
                                          QJsonObject{{QString(),
                                                       QJsonObject{{QStringLiteral("path"), symWp},
                                                                   {QStringLiteral("fit"), QStringLiteral("fill")}}}}},
                                     }))
                           .toJson(),
                       0600));
        const auto symRes = exportLookFromPreset(symPreset, temp.filePath(QStringLiteral("out-sym-wp")));
        QVERIFY(!symRes.has_value());
        QVERIFY(symRes.error().contains(QLatin1String("symlink")));

        // Missing wallpaper source fails cleanly without publishing dead private path.
        const QString missingPreset = temp.filePath(QStringLiteral("missing-wp.json"));
        const QString missingOut = temp.filePath(QStringLiteral("out-missing-wp"));
        QVERIFY(writeBytes(
            missingPreset,
            QJsonDocument(
                makePresetEnvelope(QJsonObject{
                    {QStringLiteral("wallpapers"),
                     QJsonObject{{QString(),
                                  QJsonObject{{QStringLiteral("path"), temp.filePath(QStringLiteral("nope.png"))},
                                              {QStringLiteral("fit"), QStringLiteral("fill")}}}}},
                }))
                .toJson(),
            0600));
        const auto missingRes = exportLookFromPreset(missingPreset, missingOut);
        QVERIFY(!missingRes.has_value());
        QVERIFY(!QFileInfo::exists(QDir(missingOut).filePath(QStringLiteral("appearance.json"))));
    }

    void rejectsOversizedPresetSerializedOverflowAndOversizedWallpaper()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        LookExportOptions smallLimits;
        smallLimits.maxPresetBytes = 256;
        smallLimits.maxWallpaperBytes = 64;

        // Oversized input preset JSON.
        const QString bigPreset = temp.filePath(QStringLiteral("big.json"));
        QVERIFY(writeBytes(bigPreset,
                           QByteArrayLiteral("{\"version\":1,\"settings\":{\"pad\":\"") + QByteArray(300, 'x')
                               + QByteArrayLiteral("\"}}")));
        const auto bigPresetRes =
            exportLookFromPreset(bigPreset, temp.filePath(QStringLiteral("out-big")), smallLimits);
        QVERIFY(!bigPresetRes.has_value());
        QVERIFY(bigPresetRes.error().contains(QLatin1String("limit")));

        // Compact fallback when indented serialization would exceed maxPresetBytes,
        // and rejection when rewritten path pushes even compact serialization over cap.
        const QString tinyWp = temp.filePath(QStringLiteral("a.png"));
        QVERIFY(writeBytes(tinyWp, QByteArrayLiteral("png")));
        const QString tightPreset = temp.filePath(QStringLiteral("tight.json"));
        const QByteArray tightBytes =
            QJsonDocument(makePresetEnvelope(QJsonObject{
                              {QStringLiteral("wallpapers"),
                               QJsonObject{{QString(),
                                            QJsonObject{{QStringLiteral("path"), tinyWp},
                                                        {QStringLiteral("fit"), QStringLiteral("fill")}}}}},
                          }))
                .toJson(QJsonDocument::Compact);
        QVERIFY(writeBytes(tightPreset, tightBytes));

        // Target path longer than source path -> serialized compact output exceeds cap.
        LookExportOptions tightCap;
        tightCap.maxPresetBytes = tightBytes.size() + 2;
        tightCap.maxWallpaperBytes = 64;
        const QString longTarget = temp.filePath(QStringLiteral("very-long-target-directory-name-exceeding-cap/look"));
        const auto overflowRes = exportLookFromPreset(tightPreset, longTarget, tightCap);
        QVERIFY(!overflowRes.has_value());
        QVERIFY(overflowRes.error().contains(QLatin1String("limit")));

        // Oversized wallpaper referenced by a small preset.
        const QString bigWp = temp.filePath(QStringLiteral("big.png"));
        QVERIFY(writeBytes(bigWp, QByteArray(128, 'w')));
        const QString smallPreset = temp.filePath(QStringLiteral("small.json"));
        QVERIFY(
            writeBytes(smallPreset,
                       QJsonDocument(makePresetEnvelope(QJsonObject{
                                         {QStringLiteral("wallpapers"),
                                          QJsonObject{{QString(),
                                                       QJsonObject{{QStringLiteral("path"), bigWp},
                                                                   {QStringLiteral("fit"), QStringLiteral("fill")}}}}},
                                     }))
                           .toJson(QJsonDocument::Compact)));
        const QString outDir = temp.filePath(QStringLiteral("out-big-wp"));
        const auto bigWpRes = exportLookFromPreset(smallPreset, outDir, smallLimits);
        QVERIFY(!bigWpRes.has_value());
        QVERIFY(bigWpRes.error().contains(QLatin1String("limit")));
        QVERIFY(!QFileInfo::exists(QDir(outDir).filePath(QStringLiteral("wallpaper.png"))));
        QVERIFY(!QFileInfo::exists(QDir(outDir).filePath(QStringLiteral("appearance.json"))));
    }

    void rejectsSymlinkTargetDirectoryAndFiles()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString presetPath = temp.filePath(QStringLiteral("preset.json"));
        const QString wpPath = temp.filePath(QStringLiteral("wp.png"));
        QVERIFY(writeBytes(wpPath, QByteArrayLiteral("pngdata")));
        QVERIFY(
            writeBytes(presetPath,
                       QJsonDocument(makePresetEnvelope(QJsonObject{
                                         {QStringLiteral("wallpapers"),
                                          QJsonObject{{QString(),
                                                       QJsonObject{{QStringLiteral("path"), wpPath},
                                                                   {QStringLiteral("fit"), QStringLiteral("fill")}}}}},
                                     }))
                           .toJson()));

        // Symlinked target directory.
        const QString realDir = temp.filePath(QStringLiteral("real-dir"));
        QVERIFY(QDir().mkpath(realDir));
        const QString symDir = temp.filePath(QStringLiteral("sym-dir"));
        QCOMPARE(::symlink(realDir.toUtf8().constData(), symDir.toUtf8().constData()), 0);
        const auto symDirRes = exportLookFromPreset(presetPath, symDir);
        QVERIFY(!symDirRes.has_value());
        QVERIFY(symDirRes.error().contains(QLatin1String("symlink")));

        // Pre-planted symlink for appearance.json inside a real target dir.
        const QString poisonedDir = temp.filePath(QStringLiteral("poisoned-app"));
        QVERIFY(QDir().mkpath(poisonedDir));
        const QString victimFile = temp.filePath(QStringLiteral("victim.txt"));
        QVERIFY(writeBytes(victimFile, QByteArrayLiteral("do-not-overwrite")));
        QCOMPARE(::symlink(victimFile.toUtf8().constData(),
                           (poisonedDir + QStringLiteral("/appearance.json")).toUtf8().constData()),
                 0);
        const auto symAppRes = exportLookFromPreset(presetPath, poisonedDir);
        QVERIFY(!symAppRes.has_value());
        QVERIFY(symAppRes.error().contains(QLatin1String("symlink")));
        QCOMPARE(readAllBytes(victimFile), QByteArrayLiteral("do-not-overwrite"));

        // Pre-planted symlink for wallpaper.png inside a real target dir.
        const QString poisonedWpDir = temp.filePath(QStringLiteral("poisoned-wp"));
        QVERIFY(QDir().mkpath(poisonedWpDir));
        QCOMPARE(::symlink(victimFile.toUtf8().constData(),
                           (poisonedWpDir + QStringLiteral("/wallpaper.png")).toUtf8().constData()),
                 0);
        const auto symWpRes = exportLookFromPreset(presetPath, poisonedWpDir);
        QVERIFY(!symWpRes.has_value());
        QVERIFY(symWpRes.error().contains(QLatin1String("symlink")));
        QCOMPARE(readAllBytes(victimFile), QByteArrayLiteral("do-not-overwrite"));
    }
};

QTEST_GUILESS_MAIN(TestLookExporter)
#include "test_look_exporter.moc"
