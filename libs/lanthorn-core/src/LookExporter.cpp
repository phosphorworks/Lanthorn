// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/LookExporter.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStringList>

#include <array>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace LanthornCore {

namespace {

constexpr qsizetype kMaxExportResolvedPathBytes = 65536;

constexpr std::array<QLatin1String, 8> kAllowedWallpaperSuffixes{
    QLatin1String("png"), QLatin1String("jpg"),  QLatin1String("jpeg"), QLatin1String("webp"),
    QLatin1String("bmp"), QLatin1String("avif"), QLatin1String("jxl"),  QLatin1String("svg"),
};

class ExportFdGuard
{
public:
    explicit ExportFdGuard(int fd = -1)
        : m_fd(fd)
    {
    }

    ~ExportFdGuard()
    {
        reset();
    }

    ExportFdGuard(const ExportFdGuard&) = delete;
    ExportFdGuard& operator=(const ExportFdGuard&) = delete;

    ExportFdGuard(ExportFdGuard&& other) noexcept
        : m_fd(other.m_fd)
    {
        other.m_fd = -1;
    }

    ExportFdGuard& operator=(ExportFdGuard&& other) noexcept
    {
        if (this != &other) {
            reset(other.m_fd);
            other.m_fd = -1;
        }
        return *this;
    }

    [[nodiscard]] int get() const noexcept
    {
        return m_fd;
    }

    void reset(int fd = -1) noexcept
    {
        if (m_fd >= 0) {
            ::close(m_fd);
        }
        m_fd = fd;
    }

private:
    int m_fd = -1;
};

QString lookExportErrno(int err)
{
    return QString::fromLocal8Bit(std::strerror(err));
}

bool isAllowedWallpaperSuffix(const QString& suffix)
{
    for (const QLatin1String ext : kAllowedWallpaperSuffixes) {
        if (suffix == ext) {
            return true;
        }
    }
    return false;
}

std::expected<QString, QString> resolveExportFdPath(int fd, const QString& displayPath)
{
    const QByteArray procPath = QStringLiteral("/proc/self/fd/%1").arg(fd).toUtf8();
    qsizetype bufSize = 4096;
    while (bufSize <= kMaxExportResolvedPathBytes) {
        QByteArray buf(bufSize, '\0');
        const ssize_t len = ::readlink(procPath.constData(), buf.data(), static_cast<size_t>(buf.size()));
        if (len < 0) {
            const int err = errno;
            const QString canonical = QFileInfo(displayPath).canonicalFilePath();
            if (!canonical.isEmpty()) {
                return canonical;
            }
            return std::unexpected(
                QStringLiteral("Cannot resolve canonical path for %1: %2").arg(displayPath, lookExportErrno(err)));
        }
        if (len < buf.size()) {
            buf.resize(static_cast<qsizetype>(len));
            return QString::fromUtf8(buf);
        }
        bufSize *= 2;
    }
    return std::unexpected(QStringLiteral("Resolved path exceeds maximum supported length: %1").arg(displayPath));
}

/// Validates and creates @p targetDir (mode 0755) via fd-pinned `openat` and
/// `mkdirat`, rejecting symlinks on every component of @p targetDir.
std::expected<std::pair<ExportFdGuard, QString>, QString> ensureSafeTargetDirectory(const QString& targetDir)
{
    if (targetDir.isEmpty()) {
        return std::unexpected(QStringLiteral("Target directory path is empty"));
    }
    if (targetDir.contains(QChar(0))) {
        return std::unexpected(QStringLiteral("Target directory path contains a NUL byte"));
    }

    const QString absPath = QFileInfo(targetDir).absoluteFilePath();
    if (!absPath.startsWith(QLatin1Char('/'))) {
        return std::unexpected(QStringLiteral("Target directory must resolve to an absolute path: %1").arg(targetDir));
    }

    const QStringList segments = absPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (segments.isEmpty()) {
        return std::unexpected(QStringLiteral("Target directory cannot be '/'"));
    }
    for (const QString& seg : segments) {
        if (seg == QLatin1String(".") || seg == QLatin1String("..")) {
            return std::unexpected(QStringLiteral("Target directory contains traversal segment: %1").arg(targetDir));
        }
    }

    ExportFdGuard currentFd(::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK));
    if (currentFd.get() < 0) {
        return std::unexpected(QStringLiteral("Cannot open root directory: %1").arg(lookExportErrno(errno)));
    }

    QString walked;
    for (const QString& seg : segments) {
        walked += QLatin1Char('/') + seg;
        const QByteArray segBytes = seg.toUtf8();

        int nextFd = ::openat(currentFd.get(), segBytes.constData(),
                              O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        bool created = false;
        if (nextFd < 0) {
            const int openErr = errno;
            if (openErr == ENOENT) {
                if (::mkdirat(currentFd.get(), segBytes.constData(), 0755) != 0 && errno != EEXIST) {
                    return std::unexpected(
                        QStringLiteral("Cannot create target directory %1: %2").arg(walked, lookExportErrno(errno)));
                }
                created = true;
                nextFd = ::openat(currentFd.get(), segBytes.constData(),
                                  O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
                if (nextFd < 0) {
                    const int retryErr = errno;
                    struct stat lst{};
                    if (::fstatat(currentFd.get(), segBytes.constData(), &lst, AT_SYMLINK_NOFOLLOW) == 0
                        && S_ISLNK(lst.st_mode)) {
                        return std::unexpected(QStringLiteral("Target path component is a symlink: %1").arg(walked));
                    }
                    if (retryErr == ELOOP) {
                        return std::unexpected(QStringLiteral("Target path component is a symlink: %1").arg(walked));
                    }
                    return std::unexpected(QStringLiteral("Cannot open created target directory %1: %2")
                                               .arg(walked, lookExportErrno(retryErr)));
                }
            } else {
                struct stat lst{};
                if (::fstatat(currentFd.get(), segBytes.constData(), &lst, AT_SYMLINK_NOFOLLOW) == 0
                    && S_ISLNK(lst.st_mode)) {
                    return std::unexpected(QStringLiteral("Target path component is a symlink: %1").arg(walked));
                }
                if (openErr == ELOOP) {
                    return std::unexpected(QStringLiteral("Target path component is a symlink: %1").arg(walked));
                }
                if (openErr == ENOTDIR) {
                    return std::unexpected(QStringLiteral("Target path component is not a directory: %1").arg(walked));
                }
                return std::unexpected(
                    QStringLiteral("Cannot open target directory %1: %2").arg(walked, lookExportErrno(openErr)));
            }
        }

        ExportFdGuard nextGuard(nextFd);
        struct stat st{};
        if (::fstat(nextGuard.get(), &st) != 0) {
            return std::unexpected(
                QStringLiteral("Cannot stat target path %1: %2").arg(walked, lookExportErrno(errno)));
        }
        if (!S_ISDIR(st.st_mode)) {
            return std::unexpected(QStringLiteral("Target path component is not a directory: %1").arg(walked));
        }
        if (created && ::fchmod(nextGuard.get(), 0755) != 0) {
            return std::unexpected(
                QStringLiteral("Cannot set mode 0755 on %1: %2").arg(walked, lookExportErrno(errno)));
        }
        currentFd = std::move(nextGuard);
    }

    // Ensure the leaf target directory itself has 0755 so the greeter user can traverse it.
    if (::fchmod(currentFd.get(), 0755) != 0) {
        return std::unexpected(QStringLiteral("Cannot set mode 0755 on %1: %2").arg(walked, lookExportErrno(errno)));
    }

    auto canonical = resolveExportFdPath(currentFd.get(), walked);
    if (!canonical) {
        return std::unexpected(canonical.error());
    }
    return std::pair<ExportFdGuard, QString>{std::move(currentFd), std::move(*canonical)};
}

std::expected<void, QString> rejectExistingSymlinkOrNonRegularAt(int dirFd, const QString& fileName,
                                                                 const QString& displayPath)
{
    struct stat st{};
    const QByteArray nameBytes = fileName.toUtf8();
    if (::fstatat(dirFd, nameBytes.constData(), &st, AT_SYMLINK_NOFOLLOW) == 0) {
        if (S_ISLNK(st.st_mode)) {
            return std::unexpected(QStringLiteral("Target file must not be a symlink: %1").arg(displayPath));
        }
        if (!S_ISREG(st.st_mode)) {
            return std::unexpected(QStringLiteral("Target file is not a regular file: %1").arg(displayPath));
        }
    } else if (errno != ENOENT) {
        return std::unexpected(
            QStringLiteral("Cannot stat target file %1: %2").arg(displayPath, lookExportErrno(errno)));
    }
    return {};
}

std::expected<void, QString> writeAtomicFileMode0644(int dirFd, const QString& canonicalTargetDir,
                                                     const QString& fileName, const QByteArray& bytes)
{
    const QString targetPath = QDir(canonicalTargetDir).filePath(fileName);
    if (const auto safe = rejectExistingSymlinkOrNonRegularAt(dirFd, fileName, targetPath); !safe) {
        return std::unexpected(safe.error());
    }

    QSaveFile saveFile(targetPath);
    if (!saveFile.open(QIODevice::WriteOnly)) {
        return std::unexpected(
            QStringLiteral("Cannot open %1 for writing: %2").arg(targetPath, saveFile.errorString()));
    }
    if (saveFile.write(bytes) != bytes.size()) {
        saveFile.cancelWriting();
        return std::unexpected(QStringLiteral("Failed to write %1: %2").arg(targetPath, saveFile.errorString()));
    }
    if (!saveFile.flush()) {
        saveFile.cancelWriting();
        return std::unexpected(QStringLiteral("Failed to flush %1: %2").arg(targetPath, saveFile.errorString()));
    }
    if (::fchmod(saveFile.handle(), 0644) != 0) {
        const int err = errno;
        saveFile.cancelWriting();
        return std::unexpected(QStringLiteral("Cannot set mode 0644 on %1: %2").arg(targetPath, lookExportErrno(err)));
    }
    if (!saveFile.commit()) {
        return std::unexpected(QStringLiteral("Failed to commit %1: %2").arg(targetPath, saveFile.errorString()));
    }
    return {};
}

QString extractPrimaryWallpaperPath(const QJsonObject& settings)
{
    const QJsonValue wpVal = settings.value(QLatin1String("wallpapers"));
    if (!wpVal.isObject()) {
        return {};
    }
    const QJsonObject wallpapers = wpVal.toObject();
    if (wallpapers.isEmpty()) {
        return {};
    }

    const QString screen = settings.value(QLatin1String("paletteScreen")).toString();
    if (!screen.isEmpty()) {
        if (wallpapers.contains(screen)) {
            return wallpapers.value(screen).toObject().value(QLatin1String("path")).toString();
        }
        if (wallpapers.contains(QString())) {
            return wallpapers.value(QString()).toObject().value(QLatin1String("path")).toString();
        }
        return {};
    }

    if (wallpapers.contains(QString())) {
        return wallpapers.value(QString()).toObject().value(QLatin1String("path")).toString();
    }
    return wallpapers.constBegin().value().toObject().value(QLatin1String("path")).toString();
}

/// Rewrites matching wallpaper paths inside @p settings to @p newPath and
/// strips any uncopied `$HOME` wallpaper entries so private paths never appear
/// in the `0644` exported `appearance.json`.
void sanitizeAndRewriteWallpaperPaths(QJsonObject& settings, const QString& oldPath, const QString& newPath)
{
    if (settings.contains(QLatin1String("wallpapers"))) {
        QJsonObject cleanedWallpapers;
        if (!oldPath.isEmpty() && !newPath.isEmpty() && settings.value(QLatin1String("wallpapers")).isObject()) {
            const QJsonObject wallpapers = settings.value(QLatin1String("wallpapers")).toObject();
            for (auto it = wallpapers.constBegin(); it != wallpapers.constEnd(); ++it) {
                if (!it.value().isObject()) {
                    continue;
                }
                QJsonObject entry = it.value().toObject();
                if (entry.value(QLatin1String("path")).toString() == oldPath) {
                    entry.insert(QLatin1String("path"), newPath);
                    cleanedWallpapers.insert(it.key(), entry);
                }
            }
        }
        settings.insert(QLatin1String("wallpapers"), cleanedWallpapers);
    }

    for (const QLatin1String derivedKey : {QLatin1String("wallpaperTraits"), QLatin1String("wallpaperPalette")}) {
        if (!settings.contains(derivedKey)) {
            continue;
        }
        if (!settings.value(derivedKey).isObject()) {
            settings.remove(derivedKey);
            continue;
        }
        QJsonObject derived = settings.value(derivedKey).toObject();
        const QString derivedPath = derived.value(QLatin1String("path")).toString();
        if (!oldPath.isEmpty() && !newPath.isEmpty() && derivedPath == oldPath) {
            derived.insert(QLatin1String("path"), newPath);
            settings.insert(derivedKey, derived);
        } else if (!derivedPath.isEmpty()) {
            settings.remove(derivedKey);
        }
    }
}

struct CopiedWallpaper
{
    QString path;
    QString suffix;
};

std::expected<CopiedWallpaper, QString> copyWallpaperAtomically(const QString& sourcePath, int leafDirFd,
                                                                const QString& canonicalTargetDir, uid_t presetUid,
                                                                qint64 maxWallpaperBytes)
{
    if (sourcePath.contains(QChar(0))) {
        return std::unexpected(QStringLiteral("Wallpaper path contains a NUL byte"));
    }
    if (!QFileInfo(sourcePath).isAbsolute()) {
        return std::unexpected(QStringLiteral("Wallpaper path must be absolute: %1").arg(sourcePath));
    }

    const QString suffix = QFileInfo(sourcePath).suffix().toLower();
    if (!isAllowedWallpaperSuffix(suffix)) {
        return std::unexpected(
            QStringLiteral("Unsupported wallpaper file extension '.%1': %2").arg(suffix, sourcePath));
    }

    const int srcFd = ::open(sourcePath.toUtf8().constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (srcFd < 0) {
        const int openErr = errno;
        if (openErr == ELOOP) {
            return std::unexpected(QStringLiteral("Wallpaper path must not be a symlink: %1").arg(sourcePath));
        }
        return std::unexpected(
            QStringLiteral("Cannot open wallpaper file %1: %2").arg(sourcePath, lookExportErrno(openErr)));
    }
    ExportFdGuard srcGuard(srcFd);

    struct stat st{};
    if (::fstat(srcGuard.get(), &st) != 0) {
        return std::unexpected(
            QStringLiteral("Cannot stat wallpaper file %1: %2").arg(sourcePath, lookExportErrno(errno)));
    }
    if (!S_ISREG(st.st_mode)) {
        return std::unexpected(QStringLiteral("Wallpaper path is not a regular file: %1").arg(sourcePath));
    }
    const bool systemReadable = (st.st_uid == 0 && (st.st_mode & S_IROTH) != 0);
    if (::geteuid() == 0 && st.st_uid != presetUid && !systemReadable) {
        return std::unexpected(QStringLiteral("Wallpaper owner uid %1 does not match preset owner uid %2: %3")
                                   .arg(st.st_uid)
                                   .arg(presetUid)
                                   .arg(sourcePath));
    }
    if (st.st_size <= 0) {
        return std::unexpected(QStringLiteral("Wallpaper file is empty: %1").arg(sourcePath));
    }
    if (static_cast<qint64>(st.st_size) > maxWallpaperBytes) {
        return std::unexpected(
            QStringLiteral("Wallpaper file exceeds %1 byte limit: %2").arg(maxWallpaperBytes).arg(sourcePath));
    }

    const QString fileName = QStringLiteral("wallpaper.%1").arg(suffix);
    const QString destPath = QDir(canonicalTargetDir).filePath(fileName);
    if (const auto safe = rejectExistingSymlinkOrNonRegularAt(leafDirFd, fileName, destPath); !safe) {
        return std::unexpected(safe.error());
    }

    QSaveFile saveFile(destPath);
    if (!saveFile.open(QIODevice::WriteOnly)) {
        return std::unexpected(QStringLiteral("Cannot open %1 for writing: %2").arg(destPath, saveFile.errorString()));
    }

    qint64 copied = 0;
    char buffer[65536];
    while (true) {
        const ssize_t n = ::read(srcGuard.get(), buffer, sizeof(buffer));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            saveFile.cancelWriting();
            return std::unexpected(
                QStringLiteral("Failed to read wallpaper %1: %2").arg(sourcePath, lookExportErrno(errno)));
        }
        if (n == 0) {
            break;
        }
        copied += static_cast<qint64>(n);
        if (copied > maxWallpaperBytes) {
            saveFile.cancelWriting();
            return std::unexpected(
                QStringLiteral("Wallpaper file exceeds %1 byte limit: %2").arg(maxWallpaperBytes).arg(sourcePath));
        }
        if (saveFile.write(buffer, static_cast<qint64>(n)) != static_cast<qint64>(n)) {
            saveFile.cancelWriting();
            return std::unexpected(
                QStringLiteral("Failed to write wallpaper %1: %2").arg(destPath, saveFile.errorString()));
        }
    }

    if (!saveFile.flush()) {
        saveFile.cancelWriting();
        return std::unexpected(
            QStringLiteral("Failed to flush wallpaper %1: %2").arg(destPath, saveFile.errorString()));
    }
    if (::fchmod(saveFile.handle(), 0644) != 0) {
        const int err = errno;
        saveFile.cancelWriting();
        return std::unexpected(QStringLiteral("Cannot set mode 0644 on %1: %2").arg(destPath, lookExportErrno(err)));
    }
    if (!saveFile.commit()) {
        return std::unexpected(
            QStringLiteral("Failed to commit wallpaper %1: %2").arg(destPath, saveFile.errorString()));
    }
    return CopiedWallpaper{destPath, suffix};
}

void removeStaleWallpapers(int leafDirFd, const QString& keepSuffix)
{
    for (const QLatin1String ext : kAllowedWallpaperSuffixes) {
        if (!keepSuffix.isEmpty() && keepSuffix == ext) {
            continue;
        }
        const QByteArray nameBytes = QStringLiteral("wallpaper.%1").arg(ext).toUtf8();
        struct stat st{};
        if (::fstatat(leafDirFd, nameBytes.constData(), &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(st.st_mode)) {
            (void)::unlinkat(leafDirFd, nameBytes.constData(), 0);
        }
    }
}

} // namespace

std::expected<QString, QString> exportLookFromPreset(const QString& presetJsonPath, const QString& targetDir,
                                                     const LookExportOptions& options)
{
    if (presetJsonPath.isEmpty()) {
        return std::unexpected(QStringLiteral("Preset JSON path is empty"));
    }
    if (presetJsonPath.contains(QChar(0))) {
        return std::unexpected(QStringLiteral("Preset JSON path contains a NUL byte"));
    }
    if (options.maxPresetBytes <= 0 || options.maxWallpaperBytes <= 0) {
        return std::unexpected(QStringLiteral("Look export size limits must be positive"));
    }

    const int presetFd = ::open(presetJsonPath.toUtf8().constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (presetFd < 0) {
        return std::unexpected(
            QStringLiteral("Cannot open preset file %1: %2").arg(presetJsonPath, lookExportErrno(errno)));
    }
    ExportFdGuard presetGuard(presetFd);

    struct stat presetSt{};
    if (::fstat(presetGuard.get(), &presetSt) != 0) {
        return std::unexpected(
            QStringLiteral("Cannot stat preset file %1: %2").arg(presetJsonPath, lookExportErrno(errno)));
    }
    if (!S_ISREG(presetSt.st_mode)) {
        return std::unexpected(QStringLiteral("Preset path is not a regular file: %1").arg(presetJsonPath));
    }
    if (presetSt.st_size < 0 || static_cast<qint64>(presetSt.st_size) > options.maxPresetBytes) {
        return std::unexpected(
            QStringLiteral("Preset file exceeds %1 byte limit: %2").arg(options.maxPresetBytes).arg(presetJsonPath));
    }

    QByteArray raw;
    raw.reserve(static_cast<qsizetype>(presetSt.st_size));
    char buf[8192];
    while (true) {
        const ssize_t n = ::read(presetGuard.get(), buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(
                QStringLiteral("Failed to read preset file %1: %2").arg(presetJsonPath, lookExportErrno(errno)));
        }
        if (n == 0) {
            break;
        }
        if (raw.size() + n > options.maxPresetBytes) {
            return std::unexpected(QStringLiteral("Preset file exceeds %1 byte limit: %2")
                                       .arg(options.maxPresetBytes)
                                       .arg(presetJsonPath));
        }
        raw.append(buf, static_cast<qsizetype>(n));
    }

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        return std::unexpected(
            QStringLiteral("Malformed JSON in preset %1: %2").arg(presetJsonPath, parseError.errorString()));
    }
    if (!doc.isObject()) {
        return std::unexpected(QStringLiteral("Preset JSON root must be an object: %1").arg(presetJsonPath));
    }

    const QJsonObject rootObj = doc.object();
    const QJsonValue versionVal = rootObj.value(QLatin1String("version"));
    if (!versionVal.isDouble() || versionVal.toDouble() != 1.0) {
        return std::unexpected(QStringLiteral("Preset envelope 'version' must be integer 1: %1").arg(presetJsonPath));
    }
    const QJsonValue settingsVal = rootObj.value(QLatin1String("settings"));
    if (!settingsVal.isObject()) {
        return std::unexpected(
            QStringLiteral("Preset envelope 'settings' must be a JSON object: %1").arg(presetJsonPath));
    }

    auto safeTarget = ensureSafeTargetDirectory(targetDir);
    if (!safeTarget) {
        return std::unexpected(safeTarget.error());
    }
    const int leafDirFd = safeTarget->first.get();
    const QString canonicalTargetDir = safeTarget->second;

    QJsonObject settingsObj = settingsVal.toObject();
    const QString primaryWallpaper = extractPrimaryWallpaperPath(settingsObj);
    QString exportedWallpaperSuffix;
    if (!primaryWallpaper.isEmpty()) {
        const auto copiedWallpaper = copyWallpaperAtomically(primaryWallpaper, leafDirFd, canonicalTargetDir,
                                                             presetSt.st_uid, options.maxWallpaperBytes);
        if (!copiedWallpaper) {
            return std::unexpected(copiedWallpaper.error());
        }
        exportedWallpaperSuffix = copiedWallpaper->suffix;
        sanitizeAndRewriteWallpaperPaths(settingsObj, primaryWallpaper, copiedWallpaper->path);
    } else {
        sanitizeAndRewriteWallpaperPaths(settingsObj, QString(), QString());
    }

    const QJsonObject envelope{
        {QStringLiteral("version"), 1},
        {QStringLiteral("settings"), settingsObj},
    };
    QByteArray outputBytes = QJsonDocument(envelope).toJson(QJsonDocument::Indented);
    if (outputBytes.size() > options.maxPresetBytes) {
        outputBytes = QJsonDocument(envelope).toJson(QJsonDocument::Compact);
    }
    if (outputBytes.size() > options.maxPresetBytes) {
        return std::unexpected(
            QStringLiteral("Exported appearance.json exceeds %1 byte limit").arg(options.maxPresetBytes));
    }

    const QString appearanceName = QStringLiteral("appearance.json");
    if (const auto written = writeAtomicFileMode0644(leafDirFd, canonicalTargetDir, appearanceName, outputBytes);
        !written) {
        return std::unexpected(written.error());
    }

    removeStaleWallpapers(leafDirFd, exportedWallpaperSuffix);
    return QDir(canonicalTargetDir).filePath(appearanceName);
}

} // namespace LanthornCore
