// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/PathSafety.h>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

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

class TestPathSafety : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void acceptsVettedDirectoryAndFile()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString subDir = temp.filePath(QStringLiteral("pkg"));
        QVERIFY(QDir().mkpath(subDir));
        QCOMPARE(::chmod(subDir.toUtf8().constData(), 0755), 0);

        const QString file = subDir + QStringLiteral("/entry.qml");
        QVERIFY(writeFileWithMode(file, "import QtQuick\n", 0644));

        const auto policy = currentUserPolicy();
        const auto vettedDir = vetSystemDirectory(subDir, policy);
        QVERIFY2(vettedDir.has_value(), qPrintable(vettedDir.error_or(QString())));
        QCOMPARE(*vettedDir, QFileInfo(subDir).canonicalFilePath());

        const auto vettedFile = vetSystemFile(file, policy);
        QVERIFY2(vettedFile.has_value(), qPrintable(vettedFile.error_or(QString())));
        QCOMPARE(*vettedFile, QFileInfo(file).canonicalFilePath());

        const auto contained = resolveContainmentPath(subDir, QStringLiteral("entry.qml"), policy);
        QVERIFY2(contained.has_value(), qPrintable(contained.error_or(QString())));
        QCOMPARE(*contained, QFileInfo(file).canonicalFilePath());
    }

    void rejectsWrongOwner()
    {
        if (::geteuid() == 0) {
            QSKIP("Running as root. Skipping non-root owner rejection against uid 0.");
        }

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString file = temp.filePath(QStringLiteral("cfg.json"));
        QVERIFY(writeFileWithMode(file, "{}", 0644));

        // Default policy requires root (uid == 0).
        const PathSecurityPolicy rootPolicy;
        const auto dirRes = vetSystemDirectory(temp.path(), rootPolicy);
        QVERIFY(!dirRes.has_value());

        const auto fileRes = vetSystemFile(file, rootPolicy);
        QVERIFY(!fileRes.has_value());
    }

    void rejectsGroupAndWorldWritable()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const auto policy = currentUserPolicy();

        const QString groupWritableDir = temp.filePath(QStringLiteral("gw_dir"));
        QVERIFY(QDir().mkpath(groupWritableDir));
        QCOMPARE(::chmod(groupWritableDir.toUtf8().constData(), 0775), 0);
        QVERIFY(!vetSystemDirectory(groupWritableDir, policy).has_value());

        const QString worldWritableDir = temp.filePath(QStringLiteral("ww_dir"));
        QVERIFY(QDir().mkpath(worldWritableDir));
        QCOMPARE(::chmod(worldWritableDir.toUtf8().constData(), 0777), 0);
        QVERIFY(!vetSystemDirectory(worldWritableDir, policy).has_value());

        // Safe file inside a group-writable parent directory must also be rejected.
        const QString nestedFile = groupWritableDir + QStringLiteral("/safe.qml");
        QVERIFY(writeFileWithMode(nestedFile, "Item {}", 0644));
        QVERIFY(!vetSystemFile(nestedFile, policy).has_value());

        // Group-writable file inside a safe directory must be rejected.
        const QString safeDir = temp.filePath(QStringLiteral("safe_dir"));
        QVERIFY(QDir().mkpath(safeDir));
        QCOMPARE(::chmod(safeDir.toUtf8().constData(), 0755), 0);
        const QString writableFile = safeDir + QStringLiteral("/writable.qml");
        QVERIFY(writeFileWithMode(writableFile, "Item {}", 0664));
        QVERIFY(!vetSystemFile(writableFile, policy).has_value());
        QVERIFY(!resolveContainmentPath(safeDir, QStringLiteral("writable.qml"), policy).has_value());
    }

    void rejectsSymlinksEverywhere()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const auto policy = currentUserPolicy();

        const QString realDir = temp.filePath(QStringLiteral("real"));
        QVERIFY(QDir().mkpath(realDir));
        QCOMPARE(::chmod(realDir.toUtf8().constData(), 0755), 0);

        const QString realFile = realDir + QStringLiteral("/file.qml");
        QVERIFY(writeFileWithMode(realFile, "Item {}", 0644));

        const QString dirLink = temp.filePath(QStringLiteral("dir_link"));
        QCOMPARE(::symlink(realDir.toUtf8().constData(), dirLink.toUtf8().constData()), 0);

        const QString fileLink = realDir + QStringLiteral("/file_link.qml");
        QCOMPARE(::symlink(realFile.toUtf8().constData(), fileLink.toUtf8().constData()), 0);

        // Symlink directory itself.
        QVERIFY(!vetSystemDirectory(dirLink, policy).has_value());
        // File reached through an intermediate symlink directory.
        QVERIFY(!vetSystemFile(dirLink + QStringLiteral("/file.qml"), policy).has_value());
        // Optional lookup must also reject a symlink parent rather than treating missing child as ENOENT.
        QVERIFY(!vetOptionalSystemFile(dirLink + QStringLiteral("/missing.json"), policy).has_value());
        // Symlink file itself.
        QVERIFY(!vetSystemFile(fileLink, policy).has_value());
        // Symlink escape inside resolveContainmentPath.
        const QString outsideFile = temp.filePath(QStringLiteral("outside.qml"));
        QVERIFY(writeFileWithMode(outsideFile, "Item {}", 0644));
        const QString escapeLink = realDir + QStringLiteral("/escape.qml");
        QCOMPARE(::symlink(outsideFile.toUtf8().constData(), escapeLink.toUtf8().constData()), 0);
        QVERIFY(!resolveContainmentPath(realDir, QStringLiteral("escape.qml"), policy).has_value());
    }

    void rejectsTraversalTrailingSlashOnFileAndFifo()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const auto policy = currentUserPolicy();

        const QString root = temp.filePath(QStringLiteral("root"));
        QVERIFY(QDir().mkpath(root));
        QCOMPARE(::chmod(root.toUtf8().constData(), 0755), 0);

        const QString outside = temp.filePath(QStringLiteral("outside.qml"));
        QVERIFY(writeFileWithMode(outside, "Item {}", 0644));

        const QString inside = root + QStringLiteral("/inside.qml");
        QVERIFY(writeFileWithMode(inside, "Item {}", 0644));

        QVERIFY(!vetSystemDirectory(QString(), policy).has_value());
        QVERIFY(!vetSystemDirectory(QStringLiteral("relative/path"), policy).has_value());
        QVERIFY(!vetSystemFile(root + QStringLiteral("/../outside.qml"), policy).has_value());
        QVERIFY(!vetSystemFile(inside + QLatin1Char('/'), policy).has_value());

        QVERIFY(!resolveContainmentPath(root, QString(), policy).has_value());
        QVERIFY(!resolveContainmentPath(root, QStringLiteral("."), policy).has_value());
        QVERIFY(!resolveContainmentPath(root, QStringLiteral(".."), policy).has_value());
        QVERIFY(!resolveContainmentPath(root, QStringLiteral("../outside.qml"), policy).has_value());
        QVERIFY(!resolveContainmentPath(root, outside, policy).has_value());
        QVERIFY(!resolveContainmentPath(root, QStringLiteral("inside.qml/"), policy).has_value());

        // FIFO must be rejected without blocking.
        const QString fifoPath = root + QStringLiteral("/pipe.fifo");
        QCOMPARE(::mkfifo(fifoPath.toUtf8().constData(), 0644), 0);
        QVERIFY(!vetSystemFile(fifoPath, policy).has_value());
        QVERIFY(!resolveContainmentPath(root, QStringLiteral("pipe.fifo"), policy).has_value());
    }

    void wipesDetachedAndSharedBuffersSafely()
    {
        QByteArray detachedBytes;
        detachedBytes.append("super-secret-token");
        QVERIFY(detachedBytes.isDetached());
        wipeByteArray(detachedBytes);
        QVERIFY(detachedBytes.isEmpty());

        QByteArray sharedA;
        sharedA.append("shared-secret");
        const QByteArray sharedB = sharedA;
        QVERIFY(!sharedA.isDetached());
        wipeByteArray(sharedA);
        QVERIFY(sharedA.isEmpty());
        QCOMPARE(sharedB, QByteArray("shared-secret"));

        QString detachedText = QString::fromUtf8("hunter2");
        QVERIFY(detachedText.isDetached());
        wipeString(detachedText);
        QVERIFY(detachedText.isEmpty());

        QString sharedTextA = QString::fromUtf8("shared-pass");
        const QString sharedTextB = sharedTextA;
        QVERIFY(!sharedTextA.isDetached());
        wipeString(sharedTextA);
        QVERIFY(sharedTextA.isEmpty());
        QCOMPARE(sharedTextB, QStringLiteral("shared-pass"));
    }
};

QTEST_GUILESS_MAIN(TestPathSafety)
#include "test_path_safety.moc"
