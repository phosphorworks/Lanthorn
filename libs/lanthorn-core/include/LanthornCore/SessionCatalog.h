// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "lanthorncore_export.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <expected>
#include <optional>

namespace LanthornCore {

/// Display protocol kind for a desktop session entry.
enum class SessionKind {
    Wayland,
    X11,
};

/// Parsed `.desktop` session descriptor.
/// `id` is kind-qualified (`wayland/<name>` or `x11/<name>`) so sessions sharing
/// a basename across Wayland and X11 stay distinct.
struct SessionEntry
{
    QString id = {};
    QString name = {};
    QString comment = {};
    QStringList execArgs = {};
    QStringList desktopNames = {};
    SessionKind kind = SessionKind::Wayland;
    bool supportsHandoff = false;
};

/// Discovers Wayland and X11 desktop sessions from system session directories.
class LANTHORNCORE_EXPORT SessionCatalog
{
public:
    SessionCatalog();

    static QStringList defaultWaylandDirs();
    static QStringList defaultX11Dirs();

    void setWaylandDirs(QStringList dirs);
    void setX11Dirs(QStringList dirs);

    [[nodiscard]] QStringList waylandDirs() const;
    [[nodiscard]] QStringList x11Dirs() const;

    /// Scans the configured directories, deduplicates, sorts, and caches the result.
    QList<SessionEntry> scan();

    [[nodiscard]] const QList<SessionEntry>& sessions() const;
    [[nodiscard]] std::optional<SessionEntry> findById(const QString& id) const;

    /// Parses a Freedesktop Desktop Entry `Exec` string into argv tokens,
    /// stripping desktop field codes (`%f`, `%F`, `%u`, `%U`, `%i`, `%c`, `%k`, etc.).
    [[nodiscard]] static QStringList parseExec(const QString& execValue);

private:
    QStringList m_waylandDirs;
    QStringList m_x11Dirs;
    QList<SessionEntry> m_sessions;
};

/// Atomically stores the last selected session ID per user in `<stateDir>/last-sessions.json`.
class LANTHORNCORE_EXPORT LastSessionStore
{
public:
    static constexpr qint64 kMaxStoreFileBytes = 1024 * 1024;

    explicit LastSessionStore(QString stateDir);

    [[nodiscard]] QString filePath() const;
    [[nodiscard]] std::optional<QString> lastSessionForUser(const QString& username) const;
    /// Persists @p sessionId for @p username, or removes the entry when @p sessionId is empty.
    [[nodiscard]] std::expected<void, QString> setLastSessionForUser(const QString& username, const QString& sessionId);

private:
    QString m_stateDir;
};

} // namespace LanthornCore
