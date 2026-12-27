// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "lanthorncore_export.h"

#include <LanthornCore/PathSafety.h>

#include <QList>
#include <QSet>
#include <QString>

#include <expected>
#include <functional>
#include <sys/types.h>

namespace LanthornCore {

/// User account metadata shown by the greeter.
struct UserEntry
{
    QString username = {};
    QString displayName = {};
    uid_t uid = 0;
    QString avatarPath = {};
    bool sessionOpen = false;
    QString lookPath = {};
};

/// Discovers loginable users, active graphical sessions, and vetted per-user looks.
class LANTHORNCORE_EXPORT UserCatalog
{
public:
    using AccountsProvider = std::move_only_function<std::expected<QList<UserEntry>, QString>()>;
    using ActiveSessionsProvider = std::move_only_function<std::expected<QSet<QString>, QString>()>;

    UserCatalog() = default;

    void setPasswdPath(QString path);
    void setLooksDir(QString dir);
    void setLookPolicy(PathSecurityPolicy policy);
    void setHideUsers(bool hide);
    void setAccountLooks(bool enabled);

    void setAccountsProvider(AccountsProvider provider);
    void setActiveSessionsProvider(ActiveSessionsProvider provider);

    [[nodiscard]] QList<UserEntry> loadUsers();

    /// Parses a POSIX `/etc/passwd`-formatted file for loginable human accounts.
    [[nodiscard]] static std::expected<QList<UserEntry>, QString> parsePasswdFile(const QString& path);

private:
    [[nodiscard]] QString resolveUserLookPath(const QString& username) const;

    QString m_passwdPath = QStringLiteral("/etc/passwd");
    QString m_looksDir = QStringLiteral("/var/lib/lanthorn/looks");
    PathSecurityPolicy m_lookPolicy;
    bool m_hideUsers = false;
    bool m_accountLooks = true;

    AccountsProvider m_accountsProvider;
    ActiveSessionsProvider m_activeSessionsProvider;
};

} // namespace LanthornCore
