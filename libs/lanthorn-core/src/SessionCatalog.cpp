// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/SessionCatalog.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>

#include <algorithm>
#include <ranges>

namespace LanthornCore {

namespace {

enum class DesktopParseStatus {
    Parsed,
    Masked,
    Invalid,
};

struct DesktopParseResult
{
    DesktopParseStatus status = DesktopParseStatus::Invalid;
    SessionEntry entry = {};
};

QString qualifySessionId(SessionKind kind, const QString& baseName)
{
    const QString prefix = (kind == SessionKind::Wayland) ? QStringLiteral("wayland/") : QStringLiteral("x11/");
    return prefix + baseName;
}

QString unescapeDesktopString(const QString& raw)
{
    QString out;
    out.reserve(raw.size());
    for (qsizetype i = 0; i < raw.size(); ++i) {
        const QChar ch = raw.at(i);
        if (ch == QLatin1Char('\\') && i + 1 < raw.size()) {
            const QChar next = raw.at(i + 1);
            switch (next.unicode()) {
            case 's':
                out.append(QLatin1Char(' '));
                ++i;
                continue;
            case 'n':
                out.append(QLatin1Char('\n'));
                ++i;
                continue;
            case 't':
                out.append(QLatin1Char('\t'));
                ++i;
                continue;
            case 'r':
                out.append(QLatin1Char('\r'));
                ++i;
                continue;
            case '\\':
                out.append(QLatin1Char('\\'));
                ++i;
                continue;
            default:
                break;
            }
        }
        out.append(ch);
    }
    return out;
}

bool isFieldCodeLetter(QChar ch)
{
    switch (ch.unicode()) {
    case 'f':
    case 'F':
    case 'u':
    case 'U':
    case 'd':
    case 'D':
    case 'n':
    case 'N':
    case 'i':
    case 'c':
    case 'k':
    case 'v':
    case 'm':
        return true;
    default:
        return false;
    }
}

struct ParsedExecToken
{
    QString text;
    bool hadExplicitEmptyQuotes = false;
    bool strippedOnlyFieldCodes = false;
};

ParsedExecToken stripFieldCodes(const QString& token, bool wasQuoted)
{
    QString out;
    out.reserve(token.size());
    bool sawFieldCode = false;
    bool sawNonFieldChar = false;

    for (qsizetype i = 0; i < token.size(); ++i) {
        const QChar ch = token.at(i);
        if (ch == QLatin1Char('%') && i + 1 < token.size()) {
            const QChar next = token.at(i + 1);
            if (next == QLatin1Char('%')) {
                out.append(QLatin1Char('%'));
                sawNonFieldChar = true;
                ++i;
                continue;
            }
            if (isFieldCodeLetter(next)) {
                sawFieldCode = true;
                ++i;
                continue;
            }
        }
        out.append(ch);
        sawNonFieldChar = true;
    }

    return ParsedExecToken{
        .text = std::move(out),
        .hadExplicitEmptyQuotes = wasQuoted && token.isEmpty(),
        .strippedOnlyFieldCodes = sawFieldCode && !sawNonFieldChar,
    };
}

bool checkTryExec(const QString& tryExec)
{
    if (tryExec.isEmpty()) {
        return true;
    }
    if (QDir::isAbsolutePath(tryExec)) {
        const QFileInfo info(tryExec);
        return info.exists() && info.isFile() && info.isExecutable();
    }
    return !QStandardPaths::findExecutable(tryExec).isEmpty();
}

bool isPhosphorSession(const SessionEntry& entry, const QString& baseName)
{
    if (baseName.compare(QLatin1String("phosphor"), Qt::CaseInsensitive) == 0) {
        return true;
    }
    for (const QString& desktopName : entry.desktopNames) {
        if (desktopName.compare(QLatin1String("Phosphor"), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    if (!entry.execArgs.isEmpty()) {
        const QString base = QFileInfo(entry.execArgs.first()).fileName();
        if (base.compare(QLatin1String("phosphor"), Qt::CaseInsensitive) == 0
            || base.compare(QLatin1String("phosphor-session"), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

DesktopParseResult parseDesktopFile(const QString& filePath, SessionKind kind)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }

    QHash<QString, QString> fields;
    QTextStream stream(&file);
    bool inDesktopEntry = false;

    while (!stream.atEnd()) {
        const QString line = stream.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            inDesktopEntry = (line == QLatin1String("[Desktop Entry]"));
            continue;
        }
        if (!inDesktopEntry) {
            continue;
        }
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            continue;
        }
        const QString key = line.left(eq).trimmed();
        const QString val = line.mid(eq + 1).trimmed();
        if (!fields.contains(key)) {
            fields.insert(key, val);
        }
    }

    const QString noDisplay = fields.value(QStringLiteral("NoDisplay"));
    const QString hidden = fields.value(QStringLiteral("Hidden"));
    if (noDisplay.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0
        || hidden.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0) {
        return DesktopParseResult{.status = DesktopParseStatus::Masked};
    }

    const QString tryExec = unescapeDesktopString(fields.value(QStringLiteral("TryExec")));
    if (!checkTryExec(tryExec)) {
        return {};
    }

    const QStringList execArgs = SessionCatalog::parseExec(fields.value(QStringLiteral("Exec")));
    if (execArgs.isEmpty()) {
        return {};
    }

    const QString baseName = QFileInfo(filePath).completeBaseName();
    QString name = unescapeDesktopString(fields.value(QStringLiteral("Name")));
    if (name.isEmpty()) {
        name = baseName;
    }

    SessionEntry entry;
    entry.id = qualifySessionId(kind, baseName);
    entry.name = name;
    entry.comment = unescapeDesktopString(fields.value(QStringLiteral("Comment")));
    entry.execArgs = execArgs;
    entry.desktopNames =
        unescapeDesktopString(fields.value(QStringLiteral("DesktopNames"))).split(QLatin1Char(';'), Qt::SkipEmptyParts);
    entry.kind = kind;
    entry.supportsHandoff = (kind == SessionKind::Wayland) && isPhosphorSession(entry, baseName);
    return DesktopParseResult{.status = DesktopParseStatus::Parsed, .entry = std::move(entry)};
}

} // namespace

SessionCatalog::SessionCatalog()
    : m_waylandDirs(defaultWaylandDirs())
    , m_x11Dirs(defaultX11Dirs())
{
}

QStringList SessionCatalog::defaultWaylandDirs()
{
    return {
        QStringLiteral("/usr/local/share/wayland-sessions"),
        QStringLiteral("/usr/share/wayland-sessions"),
    };
}

QStringList SessionCatalog::defaultX11Dirs()
{
    return {
        QStringLiteral("/usr/local/share/xsessions"),
        QStringLiteral("/usr/share/xsessions"),
    };
}

void SessionCatalog::setWaylandDirs(QStringList dirs)
{
    m_waylandDirs = std::move(dirs);
}

void SessionCatalog::setX11Dirs(QStringList dirs)
{
    m_x11Dirs = std::move(dirs);
}

QStringList SessionCatalog::waylandDirs() const
{
    return m_waylandDirs;
}

QStringList SessionCatalog::x11Dirs() const
{
    return m_x11Dirs;
}

QList<SessionEntry> SessionCatalog::scan()
{
    m_sessions.clear();
    QSet<QString> seenIds;

    auto scanKind = [&](const QStringList& dirs, SessionKind kind) {
        for (const QString& dirPath : dirs) {
            const QDir dir(dirPath);
            if (!dir.exists()) {
                continue;
            }
            const QStringList files = dir.entryList({QStringLiteral("*.desktop")}, QDir::Files, QDir::Name);
            for (const QString& fileName : files) {
                const QString fullPath = dir.filePath(fileName);
                const QString baseName = QFileInfo(fullPath).completeBaseName();
                const QString qualifiedId = qualifySessionId(kind, baseName);
                if (seenIds.contains(qualifiedId)) {
                    continue;
                }
                DesktopParseResult parsed = parseDesktopFile(fullPath, kind);
                if (parsed.status == DesktopParseStatus::Masked) {
                    seenIds.insert(qualifiedId);
                    continue;
                }
                if (parsed.status != DesktopParseStatus::Parsed) {
                    continue;
                }
                seenIds.insert(qualifiedId);
                m_sessions.append(std::move(parsed.entry));
            }
        }
    };

    scanKind(m_waylandDirs, SessionKind::Wayland);
    scanKind(m_x11Dirs, SessionKind::X11);

    std::ranges::sort(m_sessions, [](const SessionEntry& a, const SessionEntry& b) {
        if (a.supportsHandoff != b.supportsHandoff) {
            return a.supportsHandoff;
        }
        const int nameCmp = QString::compare(a.name, b.name, Qt::CaseInsensitive);
        if (nameCmp != 0) {
            return nameCmp < 0;
        }
        if (a.id != b.id) {
            return a.id < b.id;
        }
        return static_cast<int>(a.kind) < static_cast<int>(b.kind);
    });

    return m_sessions;
}

const QList<SessionEntry>& SessionCatalog::sessions() const
{
    return m_sessions;
}

std::optional<SessionEntry> SessionCatalog::findById(const QString& id) const
{
    for (const SessionEntry& entry : m_sessions) {
        if (entry.id == id) {
            return entry;
        }
    }
    return std::nullopt;
}

QStringList SessionCatalog::parseExec(const QString& execValue)
{
    const QString unescaped = unescapeDesktopString(execValue);
    QStringList args;
    QString current;
    bool inToken = false;
    bool inDoubleQuotes = false;
    bool tokenHadQuotes = false;

    auto flushToken = [&]() {
        if (!inToken) {
            return;
        }
        const ParsedExecToken cleaned = stripFieldCodes(current, tokenHadQuotes);
        if (!cleaned.strippedOnlyFieldCodes && (!cleaned.text.isEmpty() || cleaned.hadExplicitEmptyQuotes)) {
            args.append(cleaned.text);
        }
        current.clear();
        inToken = false;
        tokenHadQuotes = false;
    };

    for (qsizetype i = 0; i < unescaped.size(); ++i) {
        const QChar ch = unescaped.at(i);
        if (inDoubleQuotes) {
            if (ch == QLatin1Char('\\') && i + 1 < unescaped.size()) {
                const QChar next = unescaped.at(i + 1);
                if (next == QLatin1Char('"') || next == QLatin1Char('`') || next == QLatin1Char('$')
                    || next == QLatin1Char('\\')) {
                    current.append(next);
                    ++i;
                    continue;
                }
            }
            if (ch == QLatin1Char('"')) {
                inDoubleQuotes = false;
                continue;
            }
            current.append(ch);
            continue;
        }

        if (ch == QLatin1Char(' ') || ch == QLatin1Char('\t')) {
            flushToken();
            continue;
        }
        if (ch == QLatin1Char('"')) {
            inDoubleQuotes = true;
            inToken = true;
            tokenHadQuotes = true;
            continue;
        }
        if (ch == QLatin1Char('\\') && i + 1 < unescaped.size()) {
            inToken = true;
            current.append(unescaped.at(++i));
            continue;
        }
        inToken = true;
        current.append(ch);
    }

    if (inDoubleQuotes) {
        return {};
    }
    flushToken();
    return args;
}

LastSessionStore::LastSessionStore(QString stateDir)
    : m_stateDir(std::move(stateDir))
{
}

QString LastSessionStore::filePath() const
{
    return QDir(m_stateDir).filePath(QStringLiteral("last-sessions.json"));
}

std::optional<QString> LastSessionStore::lastSessionForUser(const QString& username) const
{
    if (username.isEmpty() || m_stateDir.isEmpty()) {
        return std::nullopt;
    }

    QFile file(filePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }

    const QByteArray raw = file.read(kMaxStoreFileBytes + 1);
    if (raw.size() > kMaxStoreFileBytes) {
        return std::nullopt;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject()) {
        return std::nullopt;
    }
    const QJsonValue value = doc.object().value(username);
    if (!value.isString()) {
        return std::nullopt;
    }
    const QString sessionId = value.toString();
    return sessionId.isEmpty() ? std::nullopt : std::optional<QString>(sessionId);
}

std::expected<void, QString> LastSessionStore::setLastSessionForUser(const QString& username, const QString& sessionId)
{
    if (username.isEmpty()) {
        return std::unexpected(QStringLiteral("Username must not be empty"));
    }
    if (m_stateDir.isEmpty()) {
        return std::unexpected(QStringLiteral("State directory is not configured"));
    }

    if (!QDir().mkpath(m_stateDir)) {
        return std::unexpected(QStringLiteral("Cannot create state directory: %1").arg(m_stateDir));
    }

    QJsonObject map;
    {
        QFile existing(filePath());
        if (existing.open(QIODevice::ReadOnly)) {
            const QByteArray raw = existing.read(kMaxStoreFileBytes + 1);
            if (raw.size() <= kMaxStoreFileBytes) {
                const QJsonDocument doc = QJsonDocument::fromJson(raw);
                if (doc.isObject()) {
                    map = doc.object();
                }
            }
        }
    }

    if (sessionId.isEmpty()) {
        map.remove(username);
    } else {
        map.insert(username, sessionId);
    }

    QSaveFile saveFile(filePath());
    if (!saveFile.open(QIODevice::WriteOnly)) {
        return std::unexpected(
            QStringLiteral("Cannot open %1 for writing: %2").arg(filePath(), saveFile.errorString()));
    }

    const QByteArray payload = QJsonDocument(map).toJson(QJsonDocument::Indented);
    if (saveFile.write(payload) != payload.size()) {
        saveFile.cancelWriting();
        return std::unexpected(QStringLiteral("Failed to write %1: %2").arg(filePath(), saveFile.errorString()));
    }

    if (!saveFile.commit()) {
        return std::unexpected(QStringLiteral("Failed to commit %1: %2").arg(filePath(), saveFile.errorString()));
    }
    return {};
}

} // namespace LanthornCore
