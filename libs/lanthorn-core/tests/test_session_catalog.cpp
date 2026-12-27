// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/SessionCatalog.h>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>

using namespace LanthornCore;

namespace {

bool writeText(const QString& path, const QByteArray& content)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    return f.write(content) == content.size();
}

} // namespace

class TestSessionCatalog : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void defaultDirsPreferUsrLocalOverUsrShare()
    {
        QCOMPARE(SessionCatalog::defaultWaylandDirs(),
                 QStringList({QStringLiteral("/usr/local/share/wayland-sessions"),
                              QStringLiteral("/usr/share/wayland-sessions")}));
        QCOMPARE(SessionCatalog::defaultX11Dirs(),
                 QStringList({QStringLiteral("/usr/local/share/xsessions"), QStringLiteral("/usr/share/xsessions")}));
    }

    void parsesExecQuotingAndStripsFieldCodes()
    {
        QCOMPARE(SessionCatalog::parseExec(QStringLiteral("phosphor-session --kiosk")),
                 QStringList({QStringLiteral("phosphor-session"), QStringLiteral("--kiosk")}));

        QCOMPARE(SessionCatalog::parseExec(
                     QStringLiteral("\"/usr/bin/my compositor\" --title=\"Hello \\\"World\\\"\" %f %F %u %U %i %c %k")),
                 QStringList({QStringLiteral("/usr/bin/my compositor"), QStringLiteral("--title=Hello \"World\"")}));

        QCOMPARE(SessionCatalog::parseExec(QStringLiteral("/usr/bin/demo --pct=%% --arg=%u")),
                 QStringList({QStringLiteral("/usr/bin/demo"), QStringLiteral("--pct=%"), QStringLiteral("--arg=")}));

        QVERIFY(SessionCatalog::parseExec(QStringLiteral("   ")).isEmpty());
        QVERIFY(SessionCatalog::parseExec(QStringLiteral("\"unclosed")).isEmpty());
    }

    void scansFiltersMasksDeduplicatesAndSortsSessions()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        const QString wl1 = temp.filePath(QStringLiteral("wl1"));
        const QString wl2 = temp.filePath(QStringLiteral("wl2"));
        const QString x11 = temp.filePath(QStringLiteral("x11"));
        const QString bin = temp.filePath(QStringLiteral("bin"));
        QVERIFY(QDir().mkpath(wl1));
        QVERIFY(QDir().mkpath(wl2));
        QVERIFY(QDir().mkpath(x11));
        QVERIFY(QDir().mkpath(bin));

        const QString existingExe = bin + QStringLiteral("/fake-wm");
        QVERIFY(writeText(existingExe, "#!/bin/sh\n"));
        QCOMPARE(::chmod(existingExe.toUtf8().constData(), 0755), 0);

        // Phosphor Wayland session sorts first with supportsHandoff set to true.
        QVERIFY(writeText(wl1 + QStringLiteral("/phosphor.desktop"),
                          "[Desktop Entry]\n"
                          "Name=Phosphor\n"
                          "Comment=Phosphor Wayland Compositor\n"
                          "Exec=phosphor-session %u\n"
                          "DesktopNames=Phosphor;\n"));

        // Sway Wayland session with TryExec pointing to a valid executable.
        QVERIFY(writeText(wl1 + QStringLiteral("/sway.desktop"),
                          QByteArray("[Desktop Entry]\n"
                                     "Name=Sway\n"
                                     "Exec=")
                              + existingExe.toUtf8()
                              + QByteArray(" --config=\"/etc/sway config\" %F\n"
                                           "TryExec=")
                              + existingExe.toUtf8() + QByteArray("\nDesktopNames=sway;\n")));

        // Duplicate sway in wl2 is shadowed by wl1.
        QVERIFY(writeText(wl2 + QStringLiteral("/sway.desktop"),
                          "[Desktop Entry]\n"
                          "Name=Sway Shadowed\n"
                          "Exec=/usr/bin/shadowed\n"));

        // Higher-precedence Hidden=true masks the lower-precedence entry in wl2.
        QVERIFY(writeText(wl1 + QStringLiteral("/masked.desktop"),
                          "[Desktop Entry]\nName=Masked\nExec=/bin/true\nHidden=true\n"));
        QVERIFY(
            writeText(wl2 + QStringLiteral("/masked.desktop"), "[Desktop Entry]\nName=Masked Lower\nExec=/bin/true\n"));

        // Alphabetically earlier Wayland session.
        QVERIFY(writeText(wl2 + QStringLiteral("/alpha.desktop"),
                          "[Desktop Entry]\n"
                          "Name=Alpha\n"
                          "Exec=/usr/bin/alpha\n"));

        // Entries that must be skipped.
        QVERIFY(writeText(wl1 + QStringLiteral("/nodisplay.desktop"),
                          "[Desktop Entry]\nName=NoDisplay\nExec=/bin/true\nNoDisplay=true\n"));
        QVERIFY(writeText(wl1 + QStringLiteral("/badtry.desktop"),
                          "[Desktop Entry]\nName=BadTry\nExec=/bin/true\nTryExec=/nonexistent/binary/xyz\n"));
        QVERIFY(writeText(wl1 + QStringLiteral("/emptyexec.desktop"), "[Desktop Entry]\nName=EmptyExec\nExec=\n"));

        // X11 sessions include a colliding sway.desktop and an X11 phosphor.desktop
        // whose supportsHandoff must remain false.
        QVERIFY(writeText(x11 + QStringLiteral("/openbox.desktop"),
                          "[Desktop Entry]\n"
                          "Name=Openbox\n"
                          "Exec=/usr/bin/openbox-session\n"
                          "DesktopNames=Openbox;\n"));
        QVERIFY(writeText(x11 + QStringLiteral("/sway.desktop"),
                          "[Desktop Entry]\n"
                          "Name=Sway X11\n"
                          "Exec=/usr/bin/sway-x11\n"));
        QVERIFY(writeText(x11 + QStringLiteral("/phosphor.desktop"),
                          "[Desktop Entry]\n"
                          "Name=Phosphor X11\n"
                          "Exec=phosphor-session\n"
                          "DesktopNames=Phosphor;\n"));

        SessionCatalog catalog;
        catalog.setWaylandDirs({wl1, wl2});
        catalog.setX11Dirs({x11});

        const QList<SessionEntry> list = catalog.scan();
        QCOMPARE(list.size(), 6);

        // Phosphor Wayland sorts first with supportsHandoff == true.
        QCOMPARE(list.at(0).id, QStringLiteral("wayland/phosphor"));
        QCOMPARE(list.at(0).kind, SessionKind::Wayland);
        QVERIFY(list.at(0).supportsHandoff);
        QCOMPARE(list.at(0).execArgs, QStringList({QStringLiteral("phosphor-session")}));
        QCOMPARE(list.at(0).desktopNames, QStringList({QStringLiteral("Phosphor")}));

        // Remaining sorted alphabetically by name: Alpha, Openbox, Phosphor X11, Sway, Sway X11.
        QCOMPARE(list.at(1).id, QStringLiteral("wayland/alpha"));
        QCOMPARE(list.at(1).name, QStringLiteral("Alpha"));
        QVERIFY(!list.at(1).supportsHandoff);

        QCOMPARE(list.at(2).id, QStringLiteral("x11/openbox"));
        QCOMPARE(list.at(2).kind, SessionKind::X11);
        QVERIFY(!list.at(2).supportsHandoff);

        QCOMPARE(list.at(3).id, QStringLiteral("x11/phosphor"));
        QCOMPARE(list.at(3).kind, SessionKind::X11);
        QVERIFY(!list.at(3).supportsHandoff);

        QCOMPARE(list.at(4).id, QStringLiteral("wayland/sway"));
        QCOMPARE(list.at(4).kind, SessionKind::Wayland);
        QCOMPARE(list.at(4).execArgs, QStringList({existingExe, QStringLiteral("--config=/etc/sway config")}));

        QCOMPARE(list.at(5).id, QStringLiteral("x11/sway"));
        QCOMPARE(list.at(5).kind, SessionKind::X11);

        // Colliding Wayland and X11 sway entries are independently addressable via findById.
        const auto wlSway = catalog.findById(QStringLiteral("wayland/sway"));
        const auto x11Sway = catalog.findById(QStringLiteral("x11/sway"));
        QVERIFY(wlSway.has_value());
        QVERIFY(x11Sway.has_value());
        QCOMPARE(wlSway->kind, SessionKind::Wayland);
        QCOMPARE(x11Sway->kind, SessionKind::X11);

        // Masked lower-precedence entry must not appear.
        QVERIFY(!catalog.findById(QStringLiteral("wayland/masked")).has_value());
    }

    void lastSessionStoreRoundTrip()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        LastSessionStore store(temp.filePath(QStringLiteral("state")));
        QVERIFY(!store.lastSessionForUser(QStringLiteral("maya")).has_value());

        const auto r1 = store.setLastSessionForUser(QStringLiteral("maya"), QStringLiteral("wayland/sway"));
        QVERIFY2(r1.has_value(), qPrintable(r1.error_or(QString())));
        const auto r2 = store.setLastSessionForUser(QStringLiteral("tomas"), QStringLiteral("x11/sway"));
        QVERIFY2(r2.has_value(), qPrintable(r2.error_or(QString())));

        QCOMPARE(store.lastSessionForUser(QStringLiteral("maya")).value_or(QString()), QStringLiteral("wayland/sway"));
        QCOMPARE(store.lastSessionForUser(QStringLiteral("tomas")).value_or(QString()), QStringLiteral("x11/sway"));

        // Overwrite existing user without clobbering sibling user.
        const auto r3 = store.setLastSessionForUser(QStringLiteral("maya"), QStringLiteral("x11/openbox"));
        QVERIFY(r3.has_value());
        QCOMPARE(store.lastSessionForUser(QStringLiteral("maya")).value_or(QString()), QStringLiteral("x11/openbox"));
        QCOMPARE(store.lastSessionForUser(QStringLiteral("tomas")).value_or(QString()), QStringLiteral("x11/sway"));

        // Empty sessionId clears the stored selection for that user.
        const auto r4 = store.setLastSessionForUser(QStringLiteral("maya"), QString());
        QVERIFY(r4.has_value());
        QVERIFY(!store.lastSessionForUser(QStringLiteral("maya")).has_value());
        QCOMPARE(store.lastSessionForUser(QStringLiteral("tomas")).value_or(QString()), QStringLiteral("x11/sway"));
    }
};

QTEST_GUILESS_MAIN(TestSessionCatalog)
#include "test_session_catalog.moc"
