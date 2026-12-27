// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/UserCatalog.h>

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QVariantMap>

#include <algorithm>
#include <ranges>

namespace LanthornCore {

namespace {

constexpr uid_t kMinHumanUid = 1000;
constexpr uid_t kMaxHumanUid = 65534;

bool isRejectedShell(const QString& shell)
{
    if (shell.isEmpty()) {
        return true;
    }
    const QString base = QFileInfo(shell).fileName();
    return base == QLatin1String("nologin") || base == QLatin1String("false") || base == QLatin1String("sync")
        || base == QLatin1String("halt") || base == QLatin1String("shutdown");
}

bool isSafeUsernameSegment(const QString& username)
{
    if (username.isEmpty() || username == QLatin1String(".") || username == QLatin1String("..")) {
        return false;
    }
    return !username.contains(QLatin1Char('/')) && !username.contains(QLatin1Char('\\'))
        && !username.contains(QChar(0));
}

std::optional<QVariantMap> getAllProperties(QDBusConnection& bus, const QString& service, const QString& path,
                                            const QString& interface)
{
    QDBusMessage call = QDBusMessage::createMethodCall(service, path, QStringLiteral("org.freedesktop.DBus.Properties"),
                                                       QStringLiteral("GetAll"));
    call.setArguments({interface});
    const QDBusMessage reply = bus.call(call);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return std::nullopt;
    }
    const QVariant first = reply.arguments().first();
    if (!first.canConvert<QDBusArgument>()) {
        return std::nullopt;
    }
    const QDBusArgument mapArg = first.value<QDBusArgument>();
    if (mapArg.currentType() != QDBusArgument::MapType) {
        return std::nullopt;
    }
    return qdbus_cast<QVariantMap>(mapArg);
}

std::expected<QList<UserEntry>, QString> queryAccountsService()
{
    QDBusConnection bus = QDBusConnection::systemBus();
    if (!bus.isConnected()) {
        return std::unexpected(QStringLiteral("System D-Bus is not connected"));
    }

    const QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.Accounts"), QStringLiteral("/org/freedesktop/Accounts"),
        QStringLiteral("org.freedesktop.Accounts"), QStringLiteral("ListCachedUsers"));
    const QDBusMessage reply = bus.call(call);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return std::unexpected(reply.errorMessage());
    }

    const QVariant first = reply.arguments().first();
    if (!first.canConvert<QDBusArgument>()) {
        return std::unexpected(QStringLiteral("AccountsService returned unexpected reply format"));
    }
    const QDBusArgument arrayArg = first.value<QDBusArgument>();
    if (arrayArg.currentType() != QDBusArgument::ArrayType) {
        return std::unexpected(QStringLiteral("AccountsService reply is not an object path array"));
    }

    QList<QDBusObjectPath> userPaths;
    arrayArg.beginArray();
    while (!arrayArg.atEnd()) {
        QDBusObjectPath objPath;
        arrayArg >> objPath;
        if (!objPath.path().isEmpty()) {
            userPaths.append(objPath);
        }
    }
    arrayArg.endArray();

    QList<UserEntry> users;
    for (const QDBusObjectPath& userPath : userPaths) {
        const auto props = getAllProperties(bus, QStringLiteral("org.freedesktop.Accounts"), userPath.path(),
                                            QStringLiteral("org.freedesktop.Accounts.User"));
        if (!props) {
            continue;
        }
        if (props->value(QStringLiteral("SystemAccount")).toBool()) {
            continue;
        }

        const QString username = props->value(QStringLiteral("UserName")).toString();
        if (username.isEmpty()) {
            continue;
        }
        const QString realName = props->value(QStringLiteral("RealName")).toString();

        UserEntry entry;
        entry.username = username;
        entry.displayName = realName.isEmpty() ? username : realName;
        entry.uid = static_cast<uid_t>(props->value(QStringLiteral("Uid")).toULongLong());
        entry.avatarPath = props->value(QStringLiteral("IconFile")).toString();
        users.append(std::move(entry));
    }

    return users;
}

std::expected<QSet<QString>, QString> queryLogindActiveSessions()
{
    QDBusConnection bus = QDBusConnection::systemBus();
    if (!bus.isConnected()) {
        return std::unexpected(QStringLiteral("System D-Bus is not connected"));
    }

    const QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.login1"), QStringLiteral("/org/freedesktop/login1"),
        QStringLiteral("org.freedesktop.login1.Manager"), QStringLiteral("ListSessions"));
    const QDBusMessage reply = bus.call(call);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return std::unexpected(reply.errorMessage());
    }

    const QVariant first = reply.arguments().first();
    if (!first.canConvert<QDBusArgument>()) {
        return std::unexpected(QStringLiteral("logind returned unexpected reply format"));
    }
    const QDBusArgument arrayArg = first.value<QDBusArgument>();
    if (arrayArg.currentType() != QDBusArgument::ArrayType) {
        return std::unexpected(QStringLiteral("logind ListSessions reply is not an array"));
    }

    QSet<QString> activeUsers;
    arrayArg.beginArray();
    while (!arrayArg.atEnd()) {
        QString sessionId;
        quint32 uid = 0;
        QString username;
        QString seat;
        QDBusObjectPath sessionPath;

        arrayArg.beginStructure();
        arrayArg >> sessionId >> uid >> username >> seat >> sessionPath;
        arrayArg.endStructure();

        if (username.isEmpty() || sessionPath.path().isEmpty()) {
            continue;
        }

        const auto props = getAllProperties(bus, QStringLiteral("org.freedesktop.login1"), sessionPath.path(),
                                            QStringLiteral("org.freedesktop.login1.Session"));
        if (!props) {
            continue;
        }

        const QString state = props->value(QStringLiteral("State")).toString();
        const QString sessionClass = props->value(QStringLiteral("Class")).toString();
        const QString sessionType = props->value(QStringLiteral("Type")).toString();

        const bool isActiveOrOnline = (state == QLatin1String("active") || state == QLatin1String("online"));
        const bool isUserClass = (sessionClass == QLatin1String("user"));
        const bool isGraphical = (sessionType == QLatin1String("wayland") || sessionType == QLatin1String("x11"));

        if (isActiveOrOnline && isUserClass && isGraphical) {
            activeUsers.insert(username);
        }
    }
    arrayArg.endArray();

    return activeUsers;
}

} // namespace

void UserCatalog::setPasswdPath(QString path)
{
    m_passwdPath = std::move(path);
}

void UserCatalog::setLooksDir(QString dir)
{
    m_looksDir = std::move(dir);
}

void UserCatalog::setLookPolicy(PathSecurityPolicy policy)
{
    m_lookPolicy = policy;
}

void UserCatalog::setHideUsers(bool hide)
{
    m_hideUsers = hide;
}

void UserCatalog::setAccountLooks(bool enabled)
{
    m_accountLooks = enabled;
}

void UserCatalog::setAccountsProvider(AccountsProvider provider)
{
    m_accountsProvider = std::move(provider);
}

void UserCatalog::setActiveSessionsProvider(ActiveSessionsProvider provider)
{
    m_activeSessionsProvider = std::move(provider);
}

QList<UserEntry> UserCatalog::loadUsers()
{
    if (m_hideUsers) {
        return {};
    }

    const bool usingDefaultAccounts = !static_cast<bool>(m_accountsProvider);
    std::expected<QList<UserEntry>, QString> loaded =
        usingDefaultAccounts ? queryAccountsService() : m_accountsProvider();
    if (!loaded || (usingDefaultAccounts && loaded->isEmpty())) {
        loaded = parsePasswdFile(m_passwdPath);
    }
    if (!loaded) {
        return {};
    }

    QList<UserEntry> users = std::move(*loaded);

    std::expected<QSet<QString>, QString> activeResult =
        m_activeSessionsProvider ? m_activeSessionsProvider() : queryLogindActiveSessions();
    const QSet<QString> activeUsers = activeResult ? *activeResult : QSet<QString>{};

    for (UserEntry& entry : users) {
        if (entry.displayName.isEmpty()) {
            entry.displayName = entry.username;
        }
        entry.sessionOpen = activeUsers.contains(entry.username);
        entry.lookPath = resolveUserLookPath(entry.username);
    }

    std::ranges::sort(users, [](const UserEntry& a, const UserEntry& b) {
        const int cmp = QString::compare(a.displayName, b.displayName, Qt::CaseInsensitive);
        if (cmp != 0) {
            return cmp < 0;
        }
        return a.username < b.username;
    });

    return users;
}

std::expected<QList<UserEntry>, QString> UserCatalog::parsePasswdFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return std::unexpected(QStringLiteral("Cannot open passwd file %1: %2").arg(path, file.errorString()));
    }

    QList<UserEntry> users;
    QTextStream stream(&file);
    while (!stream.atEnd()) {
        const QString line = stream.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        const QStringList fields = line.split(QLatin1Char(':'));
        if (fields.size() < 7) {
            continue;
        }

        const QString& username = fields.at(0);
        if (username.isEmpty()) {
            continue;
        }
        bool uidOk = false;
        const qulonglong rawUid = fields.at(2).toULongLong(&uidOk);
        if (!uidOk || rawUid < kMinHumanUid || rawUid >= kMaxHumanUid) {
            continue;
        }
        if (isRejectedShell(fields.at(6))) {
            continue;
        }

        const QString gecosName = fields.at(4).section(QLatin1Char(','), 0, 0).trimmed();

        UserEntry entry;
        entry.username = username;
        entry.displayName = gecosName.isEmpty() ? username : gecosName;
        entry.uid = static_cast<uid_t>(rawUid);
        users.append(std::move(entry));
    }

    return users;
}

QString UserCatalog::resolveUserLookPath(const QString& username) const
{
    if (!m_accountLooks || m_looksDir.isEmpty() || !isSafeUsernameSegment(username)) {
        return {};
    }

    const auto resolved = resolveContainmentPath(m_looksDir, username, m_lookPolicy);
    if (!resolved) {
        return {};
    }

    const auto vettedDir = vetSystemDirectory(*resolved, m_lookPolicy);
    if (!vettedDir) {
        return {};
    }
    return *vettedDir;
}

} // namespace LanthornCore
