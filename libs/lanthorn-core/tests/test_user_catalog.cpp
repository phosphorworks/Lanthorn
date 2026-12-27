// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/UserCatalog.h>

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

bool writeText(const QString& path, const QByteArray& content)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    return f.write(content) == content.size();
}

} // namespace

class TestUserCatalog : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parsesPasswdAndFiltersSystemAccountsAndShells()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString passwd = temp.filePath(QStringLiteral("passwd"));
        QVERIFY(writeText(passwd,
                          "root:x:0:0:root:/root:/bin/bash\n"
                          "daemon:x:1:1:daemon:/usr/sbin:/usr/sbin/nologin\n"
                          "greeter:x:998:998:Greeter:/var/lib/greeter:/usr/bin/nologin\n"
                          "maya:x:1000:1000:Maya Okafor,Room 1,,:/home/maya:/bin/zsh\n"
                          ":x:1009:1009:Empty Name:/home/empty:/bin/bash\n"
                          "tomas:x:1001:1001::/home/tomas:/bin/bash\n"
                          "disabled:x:1002:1002:Disabled:/home/disabled:/usr/bin/nologin\n"
                          "falsesh:x:1003:1003:False:/home/falsesh:/bin/false\n"
                          "syncuser:x:1004:1004:Sync:/home/sync:/bin/sync\n"
                          "haltuser:x:1005:1005:Halt:/home/halt:/sbin/halt\n"
                          "shutuser:x:1006:1006:Shutdown:/home/shut:/sbin/shutdown\n"
                          "nobody:x:65534:65534:Nobody:/:/usr/bin/nologin\n"
                          "nobodybash:x:65534:65534:Nobody:/:/bin/bash\n"));

        UserCatalog catalog;
        catalog.setPasswdPath(passwd);
        catalog.setLooksDir(QString());
        catalog.setAccountsProvider([]() -> std::expected<QList<UserEntry>, QString> {
            return std::unexpected(QStringLiteral("Simulated AccountsService unavailable"));
        });
        catalog.setActiveSessionsProvider([]() -> std::expected<QSet<QString>, QString> {
            return QSet<QString>{QStringLiteral("tomas")};
        });

        const QList<UserEntry> users = catalog.loadUsers();
        QCOMPARE(users.size(), 2);

        QCOMPARE(users.at(0).username, QStringLiteral("maya"));
        QCOMPARE(users.at(0).displayName, QStringLiteral("Maya Okafor"));
        QCOMPARE(users.at(0).uid, uid_t(1000));
        QVERIFY(!users.at(0).sessionOpen);

        QCOMPARE(users.at(1).username, QStringLiteral("tomas"));
        QCOMPARE(users.at(1).displayName, QStringLiteral("tomas"));
        QCOMPARE(users.at(1).uid, uid_t(1001));
        QVERIFY(users.at(1).sessionOpen);
    }

    void usesInjectableAccountsAndLogindProviders()
    {
        UserCatalog catalog;
        catalog.setLooksDir(QString());
        catalog.setAccountsProvider([]() -> std::expected<QList<UserEntry>, QString> {
            return QList<UserEntry>{
                UserEntry{.username = QStringLiteral("ines"),
                          .displayName = QStringLiteral("Ines Park"),
                          .uid = 1002,
                          .avatarPath = QStringLiteral("/var/lib/AccountsService/icons/ines")},
                UserEntry{.username = QStringLiteral("maya"),
                          .displayName = QStringLiteral("Maya Okafor"),
                          .uid = 1000,
                          .avatarPath = QStringLiteral("/var/lib/AccountsService/icons/maya")},
            };
        });
        catalog.setActiveSessionsProvider([]() -> std::expected<QSet<QString>, QString> {
            return QSet<QString>{QStringLiteral("ines")};
        });

        const QList<UserEntry> users = catalog.loadUsers();
        QCOMPARE(users.size(), 2);
        QCOMPARE(users.at(0).username, QStringLiteral("ines"));
        QVERIFY(users.at(0).sessionOpen);
        QCOMPARE(users.at(1).username, QStringLiteral("maya"));
        QVERIFY(!users.at(1).sessionOpen);
    }

    void respectsHideUsers()
    {
        UserCatalog catalog;
        catalog.setHideUsers(true);
        catalog.setAccountsProvider([]() -> std::expected<QList<UserEntry>, QString> {
            return QList<UserEntry>{
                UserEntry{.username = QStringLiteral("maya"), .displayName = QStringLiteral("Maya")}};
        });

        QVERIFY(catalog.loadUsers().isEmpty());
    }

    void vetsPerUserLooksAndRejectsTraversalAndSymlinks()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCOMPARE(::chmod(temp.path().toUtf8().constData(), 0755), 0);

        const QString looksDir = temp.filePath(QStringLiteral("looks"));
        const QString mayaLook = looksDir + QStringLiteral("/maya");
        const QString writableLook = looksDir + QStringLiteral("/writable");
        const QString outsideDir = temp.filePath(QStringLiteral("outside"));
        QVERIFY(QDir().mkpath(mayaLook));
        QVERIFY(QDir().mkpath(writableLook));
        QVERIFY(QDir().mkpath(outsideDir));
        QCOMPARE(::chmod(looksDir.toUtf8().constData(), 0755), 0);
        QCOMPARE(::chmod(mayaLook.toUtf8().constData(), 0755), 0);
        QCOMPARE(::chmod(writableLook.toUtf8().constData(), 0777), 0);
        QCOMPARE(::chmod(outsideDir.toUtf8().constData(), 0755), 0);

        const QString symlinkLook = looksDir + QStringLiteral("/symuser");
        QCOMPARE(::symlink(outsideDir.toUtf8().constData(), symlinkLook.toUtf8().constData()), 0);

        UserCatalog catalog;
        catalog.setLooksDir(looksDir);
        catalog.setLookPolicy(currentUserPolicy());
        catalog.setAccountsProvider([]() -> std::expected<QList<UserEntry>, QString> {
            return QList<UserEntry>{
                UserEntry{.username = QStringLiteral("maya"), .displayName = QStringLiteral("A Maya")},
                UserEntry{.username = QStringLiteral("symuser"), .displayName = QStringLiteral("B Sym")},
                UserEntry{.username = QStringLiteral("writable"), .displayName = QStringLiteral("C Writable")},
                UserEntry{.username = QStringLiteral("../outside"), .displayName = QStringLiteral("D Traversal")},
            };
        });
        catalog.setActiveSessionsProvider([]() -> std::expected<QSet<QString>, QString> {
            return QSet<QString>{};
        });

        const QList<UserEntry> users = catalog.loadUsers();
        QCOMPARE(users.size(), 4);
        QCOMPARE(users.at(0).lookPath, QFileInfo(mayaLook).canonicalFilePath());
        QVERIFY(users.at(1).lookPath.isEmpty());
        QVERIFY(users.at(2).lookPath.isEmpty());
        QVERIFY(users.at(3).lookPath.isEmpty());

        // Turning off accountLooks suppresses even valid per-user looks.
        catalog.setAccountLooks(false);
        const QList<UserEntry> suppressed = catalog.loadUsers();
        QCOMPARE(suppressed.size(), 4);
        QVERIFY(suppressed.at(0).lookPath.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestUserCatalog)
#include "test_user_catalog.moc"
