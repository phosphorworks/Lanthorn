// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/PathSafety.h>

#include <QFileInfo>
#include <QStringList>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace LanthornCore {

namespace {

constexpr qsizetype kMaxResolvedPathBytes = 65536;

class FdGuard
{
public:
    explicit FdGuard(int fd = -1)
        : m_fd(fd)
    {
    }

    ~FdGuard()
    {
        reset();
    }

    FdGuard(const FdGuard&) = delete;
    FdGuard& operator=(const FdGuard&) = delete;

    FdGuard(FdGuard&& other) noexcept
        : m_fd(other.m_fd)
    {
        other.m_fd = -1;
    }

    FdGuard& operator=(FdGuard&& other) noexcept
    {
        if (this != &other) {
            reset(other.m_fd);
            other.m_fd = -1;
        }
        return *this;
    }

    [[nodiscard]] int get() const
    {
        return m_fd;
    }

    void reset(int fd = -1)
    {
        if (m_fd >= 0) {
            ::close(m_fd);
        }
        m_fd = fd;
    }

private:
    int m_fd = -1;
};

enum class TargetKind {
    Directory,
    RegularFile,
    FileOrDirectory,
};

struct OpenError
{
    QString message;
    bool isNotFound = false;
};

QString formatErrno(int err)
{
    return QString::fromLocal8Bit(std::strerror(err));
}

bool isGroupOrWorldWritable(mode_t mode)
{
    return (mode & (S_IWGRP | S_IWOTH)) != 0;
}

std::expected<void, QString> checkTargetStat(const struct stat& st, const QString& displayPath, TargetKind kind,
                                             const PathSecurityPolicy& policy)
{
    if (kind == TargetKind::Directory && !S_ISDIR(st.st_mode)) {
        return std::unexpected(QStringLiteral("Path is not a directory: %1").arg(displayPath));
    }
    if (kind == TargetKind::RegularFile && !S_ISREG(st.st_mode)) {
        return std::unexpected(QStringLiteral("Path is not a regular file: %1").arg(displayPath));
    }
    if (kind == TargetKind::FileOrDirectory && !S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) {
        return std::unexpected(QStringLiteral("Path is neither a regular file nor a directory: %1").arg(displayPath));
    }
    if (S_ISREG(st.st_mode) && st.st_nlink == 0) {
        return std::unexpected(QStringLiteral("Regular file has been unlinked: %1").arg(displayPath));
    }
    if (policy.requireOwner && st.st_uid != policy.expectedOwnerUid) {
        return std::unexpected(QStringLiteral("Path owner uid %1 does not match expected uid %2: %3")
                                   .arg(st.st_uid)
                                   .arg(policy.expectedOwnerUid)
                                   .arg(displayPath));
    }
    if (policy.rejectGroupOrWorldWritable && isGroupOrWorldWritable(st.st_mode)) {
        return std::unexpected(QStringLiteral("Path is group- or world-writable: %1").arg(displayPath));
    }
    return {};
}

std::expected<void, QString> checkAncestorStat(const struct stat& st, const QString& displayPath,
                                               const PathSecurityPolicy& policy, bool strictOwnerAndPermissions)
{
    if (!S_ISDIR(st.st_mode)) {
        return std::unexpected(QStringLiteral("Path component is not a directory: %1").arg(displayPath));
    }
    if (policy.requireOwner) {
        const bool ownerOk = strictOwnerAndPermissions ? (st.st_uid == policy.expectedOwnerUid)
                                                       : (st.st_uid == 0 || st.st_uid == policy.expectedOwnerUid);
        if (!ownerOk) {
            return std::unexpected(QStringLiteral("Directory owner uid %1 does not match expected uid %2: %3")
                                       .arg(st.st_uid)
                                       .arg(policy.expectedOwnerUid)
                                       .arg(displayPath));
        }
    }
    if (policy.rejectGroupOrWorldWritable && isGroupOrWorldWritable(st.st_mode)) {
        const bool allowedSticky = !strictOwnerAndPermissions && st.st_uid == 0 && ((st.st_mode & S_ISVTX) != 0);
        if (!allowedSticky) {
            return std::unexpected(QStringLiteral("Directory is group- or world-writable: %1").arg(displayPath));
        }
    }
    return {};
}

std::expected<int, OpenError> openChildChecked(int parentFd, const QString& segment, const QString& displayPath,
                                               bool requireDirectory, const PathSecurityPolicy& policy)
{
    const QByteArray segBytes = segment.toUtf8();
    int flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK;
    if (policy.rejectSymlinks) {
        flags |= O_NOFOLLOW;
    }
    if (requireDirectory) {
        flags |= O_DIRECTORY;
    }

    const int fd = ::openat(parentFd, segBytes.constData(), flags);
    if (fd >= 0) {
        return fd;
    }

    const int openErr = errno;
    if (policy.rejectSymlinks) {
        struct stat lst{};
        if (::fstatat(parentFd, segBytes.constData(), &lst, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(lst.st_mode)) {
            return std::unexpected(OpenError{QStringLiteral("Symlink is not allowed: %1").arg(displayPath), false});
        }
    }

    if (openErr == ELOOP) {
        return std::unexpected(OpenError{QStringLiteral("Symlink is not allowed: %1").arg(displayPath), false});
    }
    if (openErr == ENOENT) {
        return std::unexpected(OpenError{QStringLiteral("Path does not exist: %1").arg(displayPath), true});
    }
    if (openErr == ENOTDIR) {
        return std::unexpected(OpenError{QStringLiteral("Path is not a directory: %1").arg(displayPath), false});
    }
    return std::unexpected(
        OpenError{QStringLiteral("Cannot open path %1: %2").arg(displayPath, formatErrno(openErr)), false});
}

std::expected<QString, QString> resolveFdPath(int fd, const QString& displayPath)
{
    const QByteArray procPath = QStringLiteral("/proc/self/fd/%1").arg(fd).toUtf8();
    qsizetype bufSize = 4096;
    while (bufSize <= kMaxResolvedPathBytes) {
        QByteArray buf(bufSize, '\0');
        const ssize_t len = ::readlink(procPath.constData(), buf.data(), static_cast<size_t>(buf.size()));
        if (len < 0) {
            const int err = errno;
            const QString canonical = QFileInfo(displayPath).canonicalFilePath();
            if (!canonical.isEmpty()) {
                return canonical;
            }
            return std::unexpected(
                QStringLiteral("Cannot resolve canonical path for %1: %2").arg(displayPath, formatErrno(err)));
        }
        if (len < buf.size()) {
            buf.resize(static_cast<qsizetype>(len));
            return QString::fromUtf8(buf);
        }
        bufSize *= 2;
    }
    return std::unexpected(QStringLiteral("Resolved path exceeds maximum supported length: %1").arg(displayPath));
}

std::expected<std::pair<FdGuard, QString>, OpenError> openVettedAbsolutePath(const QString& path, TargetKind targetKind,
                                                                             const PathSecurityPolicy& policy)
{
    if (path.isEmpty()) {
        return std::unexpected(OpenError{QStringLiteral("Path is empty"), false});
    }
    if (path.contains(QChar(0))) {
        return std::unexpected(OpenError{QStringLiteral("Path contains a NUL byte"), false});
    }
    if (!path.startsWith(QLatin1Char('/'))) {
        return std::unexpected(OpenError{QStringLiteral("Path must be absolute: %1").arg(path), false});
    }
    if (targetKind == TargetKind::RegularFile && path.endsWith(QLatin1Char('/'))) {
        return std::unexpected(
            OpenError{QStringLiteral("Regular file path must not end with '/': %1").arg(path), false});
    }

    const QStringList rawSegments = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString& seg : rawSegments) {
        if (seg == QLatin1String(".") || seg == QLatin1String("..")) {
            return std::unexpected(OpenError{QStringLiteral("Path contains traversal segment: %1").arg(path), false});
        }
    }

    FdGuard currentFd(::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK));
    if (currentFd.get() < 0) {
        return std::unexpected(
            OpenError{QStringLiteral("Cannot open root directory: %1").arg(formatErrno(errno)), false});
    }

    if (rawSegments.isEmpty()) {
        struct stat st{};
        if (::fstat(currentFd.get(), &st) != 0) {
            return std::unexpected(
                OpenError{QStringLiteral("Cannot stat root directory: %1").arg(formatErrno(errno)), false});
        }
        if (auto check = checkTargetStat(st, QStringLiteral("/"), targetKind, policy); !check) {
            return std::unexpected(OpenError{check.error(), false});
        }
        return std::pair<FdGuard, QString>{std::move(currentFd), QStringLiteral("/")};
    }

    QString walked;
    for (qsizetype i = 0; i < rawSegments.size(); ++i) {
        const QString& seg = rawSegments.at(i);
        const bool isLast = (i + 1 == rawSegments.size());
        walked += QLatin1Char('/') + seg;

        const bool needDir = !isLast || targetKind == TargetKind::Directory;
        auto nextFdRes = openChildChecked(currentFd.get(), seg, walked, needDir, policy);
        if (!nextFdRes) {
            return std::unexpected(nextFdRes.error());
        }
        FdGuard nextFd(*nextFdRes);

        struct stat st{};
        if (::fstat(nextFd.get(), &st) != 0) {
            return std::unexpected(
                OpenError{QStringLiteral("Cannot stat path %1: %2").arg(walked, formatErrno(errno)), false});
        }

        if (isLast) {
            if (auto check = checkTargetStat(st, walked, targetKind, policy); !check) {
                return std::unexpected(OpenError{check.error(), false});
            }
        } else {
            if (auto check = checkAncestorStat(st, walked, policy, false); !check) {
                return std::unexpected(OpenError{check.error(), false});
            }
        }

        currentFd = std::move(nextFd);
    }

    auto resolved = resolveFdPath(currentFd.get(), walked);
    if (!resolved) {
        return std::unexpected(OpenError{resolved.error(), false});
    }
    return std::pair<FdGuard, QString>{std::move(currentFd), std::move(*resolved)};
}

} // namespace

std::expected<QString, QString> vetSystemDirectory(const QString& path, const PathSecurityPolicy& policy)
{
    auto opened = openVettedAbsolutePath(path, TargetKind::Directory, policy);
    if (!opened) {
        return std::unexpected(opened.error().message);
    }
    return std::move(opened->second);
}

std::expected<QString, QString> vetSystemFile(const QString& path, const PathSecurityPolicy& policy)
{
    auto opened = openVettedAbsolutePath(path, TargetKind::RegularFile, policy);
    if (!opened) {
        return std::unexpected(opened.error().message);
    }
    return std::move(opened->second);
}

std::expected<std::optional<QString>, QString> vetOptionalSystemDirectory(const QString& path,
                                                                          const PathSecurityPolicy& policy)
{
    auto opened = openVettedAbsolutePath(path, TargetKind::Directory, policy);
    if (!opened) {
        if (opened.error().isNotFound) {
            return std::optional<QString>{std::nullopt};
        }
        return std::unexpected(opened.error().message);
    }
    return std::optional<QString>{std::move(opened->second)};
}

std::expected<std::optional<QString>, QString> vetOptionalSystemFile(const QString& path,
                                                                     const PathSecurityPolicy& policy)
{
    auto opened = openVettedAbsolutePath(path, TargetKind::RegularFile, policy);
    if (!opened) {
        if (opened.error().isNotFound) {
            return std::optional<QString>{std::nullopt};
        }
        return std::unexpected(opened.error().message);
    }
    return std::optional<QString>{std::move(opened->second)};
}

std::expected<QString, QString> resolveContainmentPath(const QString& rootDir, const QString& relativePath,
                                                       const PathSecurityPolicy& policy)
{
    auto openedRoot = openVettedAbsolutePath(rootDir, TargetKind::Directory, policy);
    if (!openedRoot) {
        return std::unexpected(openedRoot.error().message);
    }
    FdGuard currentFd = std::move(openedRoot->first);
    const QString vettedRoot = std::move(openedRoot->second);

    if (relativePath.isEmpty()) {
        return std::unexpected(QStringLiteral("Relative path is empty"));
    }
    if (relativePath.contains(QChar(0))) {
        return std::unexpected(QStringLiteral("Relative path contains a NUL byte"));
    }
    if (relativePath.startsWith(QLatin1Char('/'))) {
        return std::unexpected(QStringLiteral("Relative path must not be absolute: %1").arg(relativePath));
    }

    const bool hadTrailingSlash = relativePath.endsWith(QLatin1Char('/'));
    QString trimmed = relativePath;
    while (trimmed.size() > 1 && trimmed.endsWith(QLatin1Char('/'))) {
        trimmed.chop(1);
    }

    const QStringList segments = trimmed.split(QLatin1Char('/'));
    if (segments.isEmpty()) {
        return std::unexpected(QStringLiteral("Relative path is empty"));
    }
    for (const QString& seg : segments) {
        if (seg.isEmpty() || seg == QLatin1String(".") || seg == QLatin1String("..")) {
            return std::unexpected(QStringLiteral("Relative path contains invalid segment: %1").arg(relativePath));
        }
    }

    QString walked = vettedRoot;
    for (qsizetype i = 0; i < segments.size(); ++i) {
        const QString& seg = segments.at(i);
        const bool isLast = (i + 1 == segments.size());
        if (!walked.endsWith(QLatin1Char('/'))) {
            walked += QLatin1Char('/');
        }
        walked += seg;

        const bool requireDir = !isLast || hadTrailingSlash;
        auto nextFdRes = openChildChecked(currentFd.get(), seg, walked, requireDir, policy);
        if (!nextFdRes) {
            return std::unexpected(nextFdRes.error().message);
        }
        FdGuard nextFd(*nextFdRes);

        struct stat st{};
        if (::fstat(nextFd.get(), &st) != 0) {
            return std::unexpected(QStringLiteral("Cannot stat path %1: %2").arg(walked, formatErrno(errno)));
        }

        if (isLast) {
            const TargetKind targetKind = hadTrailingSlash ? TargetKind::Directory : TargetKind::FileOrDirectory;
            if (auto check = checkTargetStat(st, walked, targetKind, policy); !check) {
                return std::unexpected(check.error());
            }
        } else {
            if (auto check = checkAncestorStat(st, walked, policy, true); !check) {
                return std::unexpected(check.error());
            }
        }

        currentFd = std::move(nextFd);
    }

    const auto resolved = resolveFdPath(currentFd.get(), walked);
    if (!resolved) {
        return std::unexpected(resolved.error());
    }
    const QString requiredPrefix = vettedRoot.endsWith(QLatin1Char('/')) ? vettedRoot : (vettedRoot + QLatin1Char('/'));
    if (!resolved->startsWith(requiredPrefix) || resolved->size() <= requiredPrefix.size()) {
        return std::unexpected(QStringLiteral("Resolved path escapes root directory: %1").arg(relativePath));
    }

    return *resolved;
}

void wipeByteArray(QByteArray& buffer)
{
    if (!buffer.isEmpty() && buffer.isDetached()) {
        ::explicit_bzero(buffer.data(), static_cast<size_t>(buffer.size()));
    }
    buffer.clear();
}

void wipeString(QString& text)
{
    if (!text.isEmpty() && text.isDetached()) {
        ::explicit_bzero(text.data(), static_cast<size_t>(text.size()) * sizeof(QChar));
    }
    text.clear();
}

} // namespace LanthornCore
