// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/GreeterRegistry.h>

#include <PhosphorPackages/AppProfile.h>
#include <PhosphorPackages/Manifest.h>
#include <PhosphorRegistry/IFactoryBase.h>
#include <PhosphorRegistry/Registry.h>

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace LanthornCore {

namespace detail {

class WidgetFactory final : public PhosphorRegistry::IFactoryBase
{
public:
    explicit WidgetFactory(GreeterWidgetEntry entry)
        : m_entry(std::move(entry))
    {
    }

    [[nodiscard]] QString id() const override
    {
        return m_entry.id;
    }

    [[nodiscard]] QString displayName() const override
    {
        return m_entry.name;
    }

    [[nodiscard]] const GreeterWidgetEntry& entry() const
    {
        return m_entry;
    }

private:
    GreeterWidgetEntry m_entry;
};

class LayoutFactory final : public PhosphorRegistry::IFactoryBase
{
public:
    explicit LayoutFactory(GreeterLayoutEntry entry)
        : m_entry(std::move(entry))
    {
    }

    [[nodiscard]] QString id() const override
    {
        return m_entry.id;
    }

    [[nodiscard]] QString displayName() const override
    {
        return m_entry.name;
    }

    [[nodiscard]] const GreeterLayoutEntry& entry() const
    {
        return m_entry;
    }

private:
    GreeterLayoutEntry m_entry;
};

} // namespace detail

namespace {

constexpr qint64 kMaxManifestBytes = 64 * 1024;
constexpr int kMaxPackageDepth = 16;

bool isSafeId(const QString& id)
{
    if (id.isEmpty() || id == QLatin1String(".") || id == QLatin1String("..")) {
        return false;
    }
    return !id.contains(QLatin1Char('/')) && !id.contains(QLatin1Char('\\')) && !id.contains(QChar(0));
}

struct PackageTreeCounters
{
    int entries = 0;
    int files = 0;
    qint64 totalBytes = 0;
};

struct PackageTreeError
{
    QString path;
    QString reason;
};

std::optional<PackageTreeError> checkPolicyOnStat(const struct stat& st, const QString& fullPath,
                                                  const PathSecurityPolicy& policy)
{
    if (policy.requireOwner && st.st_uid != policy.expectedOwnerUid) {
        return PackageTreeError{
            fullPath,
            QStringLiteral("Path owner uid %1 does not match expected uid %2: %3")
                .arg(st.st_uid)
                .arg(policy.expectedOwnerUid)
                .arg(fullPath),
        };
    }
    if (policy.rejectGroupOrWorldWritable && (st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        return PackageTreeError{
            fullPath,
            QStringLiteral("Path is group- or world-writable: %1").arg(fullPath),
        };
    }
    return std::nullopt;
}

std::optional<PackageTreeError> vetPackageTreeRecursive(int dirFd, const QString& fullDirPath, const QString& relPrefix,
                                                        int depth, const PhosphorPackages::AppProfile& profile,
                                                        const PathSecurityPolicy& policy, PackageTreeCounters& counters)
{
    if (depth > kMaxPackageDepth) {
        return PackageTreeError{
            fullDirPath,
            QStringLiteral("Package directory nesting exceeds %1 levels").arg(kMaxPackageDepth),
        };
    }

    const int dupFd = ::fcntl(dirFd, F_DUPFD_CLOEXEC, 0);
    if (dupFd < 0) {
        return PackageTreeError{
            fullDirPath,
            QStringLiteral("Cannot duplicate directory descriptor for %1: %2")
                .arg(fullDirPath, QString::fromLocal8Bit(std::strerror(errno))),
        };
    }

    DIR* dirStream = ::fdopendir(dupFd);
    if (!dirStream) {
        const int err = errno;
        ::close(dupFd);
        return PackageTreeError{
            fullDirPath,
            QStringLiteral("Cannot enumerate package directory %1: %2")
                .arg(fullDirPath, QString::fromLocal8Bit(std::strerror(err))),
        };
    }

    struct DirCloser
    {
        DIR* stream = nullptr;
        ~DirCloser()
        {
            if (stream) {
                ::closedir(stream);
            }
        }
    } closer{dirStream};

    while (true) {
        errno = 0;
        const struct dirent* ent = ::readdir(dirStream);
        if (!ent) {
            if (errno != 0) {
                return PackageTreeError{
                    fullDirPath,
                    QStringLiteral("Error reading package directory %1: %2")
                        .arg(fullDirPath, QString::fromLocal8Bit(std::strerror(errno))),
                };
            }
            break;
        }

        if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) {
            continue;
        }

        const QString name = QString::fromUtf8(ent->d_name);
        const QString relPath = relPrefix.isEmpty() ? name : (relPrefix + QLatin1Char('/') + name);
        const QString fullPath = fullDirPath + QLatin1Char('/') + name;

        if (++counters.entries > profile.limits.maxEntries) {
            return PackageTreeError{
                fullPath, QStringLiteral("Package exceeds maximum entry count of %1").arg(profile.limits.maxEntries)};
        }

        struct stat lst{};
        if (::fstatat(dirFd, ent->d_name, &lst, AT_SYMLINK_NOFOLLOW) != 0) {
            return PackageTreeError{
                fullPath,
                QStringLiteral("Cannot stat package entry %1: %2")
                    .arg(fullPath, QString::fromLocal8Bit(std::strerror(errno))),
            };
        }

        if (S_ISLNK(lst.st_mode)) {
            return PackageTreeError{fullPath, QStringLiteral("Symlink is not allowed in package: %1").arg(relPath)};
        }

        if (S_ISDIR(lst.st_mode)) {
            int subFlags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK;
            if (policy.rejectSymlinks) {
                subFlags |= O_NOFOLLOW;
            }
            const int subFd = ::openat(dirFd, ent->d_name, subFlags);
            if (subFd < 0) {
                return PackageTreeError{
                    fullPath,
                    QStringLiteral("Cannot open package subdirectory %1: %2")
                        .arg(fullPath, QString::fromLocal8Bit(std::strerror(errno))),
                };
            }
            struct stat subSt{};
            if (::fstat(subFd, &subSt) != 0) {
                const int err = errno;
                ::close(subFd);
                return PackageTreeError{
                    fullPath,
                    QStringLiteral("Cannot stat package subdirectory %1: %2")
                        .arg(fullPath, QString::fromLocal8Bit(std::strerror(err))),
                };
            }
            if (const auto policyErr = checkPolicyOnStat(subSt, fullPath, policy)) {
                ::close(subFd);
                return policyErr;
            }
            const auto childErr =
                vetPackageTreeRecursive(subFd, fullPath, relPath, depth + 1, profile, policy, counters);
            ::close(subFd);
            if (childErr) {
                return childErr;
            }
            continue;
        }

        if (!S_ISREG(lst.st_mode)) {
            return PackageTreeError{fullPath,
                                    QStringLiteral("Special file is not allowed in package: %1").arg(relPath)};
        }

        if (++counters.files > profile.limits.maxFiles) {
            return PackageTreeError{
                fullPath, QStringLiteral("Package exceeds maximum file count of %1").arg(profile.limits.maxFiles)};
        }

        int fileFlags = O_RDONLY | O_CLOEXEC | O_NONBLOCK;
        if (policy.rejectSymlinks) {
            fileFlags |= O_NOFOLLOW;
        }
        const int fileFd = ::openat(dirFd, ent->d_name, fileFlags);
        if (fileFd < 0) {
            return PackageTreeError{
                fullPath,
                QStringLiteral("Cannot open package file %1: %2")
                    .arg(fullPath, QString::fromLocal8Bit(std::strerror(errno))),
            };
        }

        struct stat fileSt{};
        if (::fstat(fileFd, &fileSt) != 0) {
            const int err = errno;
            ::close(fileFd);
            return PackageTreeError{
                fullPath,
                QStringLiteral("Cannot stat package file %1: %2")
                    .arg(fullPath, QString::fromLocal8Bit(std::strerror(err))),
            };
        }

        if (!S_ISREG(fileSt.st_mode)) {
            ::close(fileFd);
            return PackageTreeError{fullPath, QStringLiteral("Package entry is not a regular file: %1").arg(relPath)};
        }
        if (const auto policyErr = checkPolicyOnStat(fileSt, fullPath, policy)) {
            ::close(fileFd);
            return policyErr;
        }

        const qint64 declaredSize = static_cast<qint64>(fileSt.st_size);
        if (declaredSize < 0 || declaredSize > profile.limits.maxFileBytes) {
            ::close(fileFd);
            return PackageTreeError{
                fullPath,
                QStringLiteral("Package file %1 exceeds %2 byte limit").arg(relPath).arg(profile.limits.maxFileBytes)};
        }
        if (counters.totalBytes + declaredSize > profile.limits.maxTotalBytes) {
            ::close(fileFd);
            return PackageTreeError{
                fullPath, QStringLiteral("Package exceeds %1 byte total size limit").arg(profile.limits.maxTotalBytes)};
        }

        QByteArray content;
        content.reserve(static_cast<qsizetype>(declaredSize));
        char buf[8192];
        while (true) {
            const ssize_t n = ::read(fileFd, buf, sizeof(buf));
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                const int err = errno;
                ::close(fileFd);
                return PackageTreeError{
                    fullPath,
                    QStringLiteral("Cannot read package file %1: %2")
                        .arg(fullPath, QString::fromLocal8Bit(std::strerror(err))),
                };
            }
            if (n == 0) {
                break;
            }
            if (content.size() + n > profile.limits.maxFileBytes) {
                ::close(fileFd);
                return PackageTreeError{fullPath,
                                        QStringLiteral("Package file %1 exceeds %2 byte limit")
                                            .arg(relPath)
                                            .arg(profile.limits.maxFileBytes)};
            }
            content.append(buf, static_cast<qsizetype>(n));
        }
        ::close(fileFd);

        counters.totalBytes += content.size();
        if (counters.totalBytes > profile.limits.maxTotalBytes) {
            return PackageTreeError{
                fullPath, QStringLiteral("Package exceeds %1 byte total size limit").arg(profile.limits.maxTotalBytes)};
        }

        const bool executable = (fileSt.st_mode & (S_IXUSR | S_IXGRP | S_IXOTH)) != 0;
        const QString checkReason = profile.checkFile(relPath, content, executable);
        if (!checkReason.isEmpty()) {
            return PackageTreeError{fullPath, checkReason};
        }
    }

    return std::nullopt;
}

std::optional<PackageTreeError> vetPackageDirectoryFiles(const QString& packageDir,
                                                         const PhosphorPackages::AppProfile& profile,
                                                         const PathSecurityPolicy& policy)
{
    int flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK;
    if (policy.rejectSymlinks) {
        flags |= O_NOFOLLOW;
    }
    const int rootFd = ::open(packageDir.toUtf8().constData(), flags);
    if (rootFd < 0) {
        return PackageTreeError{
            packageDir,
            QStringLiteral("Cannot open package directory %1: %2")
                .arg(packageDir, QString::fromLocal8Bit(std::strerror(errno))),
        };
    }

    PackageTreeCounters counters;
    const auto err = vetPackageTreeRecursive(rootFd, packageDir, QString(), 0, profile, policy, counters);
    ::close(rootFd);
    return err;
}

QSize parseMinimumSize(const QJsonObject& obj)
{
    const QJsonValue minVal = obj.value(QLatin1String("minimum"));
    if (!minVal.isObject()) {
        return {};
    }
    const QJsonObject minObj = minVal.toObject();
    const int w = minObj.value(QLatin1String("width")).toInt(0);
    const int h = minObj.value(QLatin1String("height")).toInt(0);
    if (w > 0 && h > 0) {
        return QSize(w, h);
    }
    return {};
}

QStringList parsePlaces(const QJsonObject& obj)
{
    QStringList places;
    if (const QJsonValue val = obj.value(QLatin1String("places")); val.isArray()) {
        for (const QJsonValue& item : val.toArray()) {
            const QString s = item.toString();
            if (s == QLatin1String("bar") || s == QLatin1String("free")) {
                places.append(s);
            }
        }
    }
    if (places.isEmpty()) {
        places.append(QStringLiteral("free"));
    }
    return places;
}

} // namespace

PhosphorPackages::AppProfile lanthornPackageProfile()
{
    PhosphorPackages::AppProfile profile;
    profile.appName = QStringLiteral("lanthorn");
    profile.apiVersion = 1;
    profile.permissionNames = {
        QStringLiteral("greeter.layout"),
        QStringLiteral("greeter.widget"),
        QStringLiteral("greeter.shader"),
    };
    profile.codeSuffixes = {
        QStringLiteral(".qml"),  QStringLiteral(".js"),   QStringLiteral(".glsl"),
        QStringLiteral(".frag"), QStringLiteral(".vert"),
    };
    return profile;
}

struct GreeterRegistry::Impl
{
    PhosphorRegistry::Registry<detail::WidgetFactory> widgets;
    PhosphorRegistry::Registry<detail::LayoutFactory> layouts;
    QHash<QString, QString> failedLayouts;
    QList<PackageLoadError> packageErrors;
};

GreeterRegistry::GreeterRegistry()
    : m_impl(std::make_unique<Impl>())
{
}

GreeterRegistry::~GreeterRegistry() = default;
GreeterRegistry::GreeterRegistry(GreeterRegistry&&) noexcept = default;
GreeterRegistry& GreeterRegistry::operator=(GreeterRegistry&&) noexcept = default;

void GreeterRegistry::registerBuiltins()
{
    const QList<GreeterLayoutEntry> builtinLayouts = {
        GreeterLayoutEntry{
            .id = QStringLiteral("centered"),
            .name = QStringLiteral("Centered"),
            .minimumSize = QSize{},
            .bare = false,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/layouts/Centered.qml"),
            .builtin = true,
            .packageId = {},
        },
        GreeterLayoutEntry{
            .id = QStringLiteral("side"),
            .name = QStringLiteral("Side panel"),
            .minimumSize = QSize(720, 520),
            .bare = false,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/layouts/Side.qml"),
            .builtin = true,
            .packageId = {},
        },
        GreeterLayoutEntry{
            .id = QStringLiteral("minimal"),
            .name = QStringLiteral("Minimal"),
            .minimumSize = QSize(560, 420),
            .bare = true,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/layouts/Minimal.qml"),
            .builtin = true,
            .packageId = {},
        },
        GreeterLayoutEntry{
            .id = QStringLiteral("fallback"),
            .name = QStringLiteral("Fallback"),
            .minimumSize = QSize{},
            .bare = false,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/layouts/Fallback.qml"),
            .builtin = true,
            .packageId = {},
        },
    };
    for (const GreeterLayoutEntry& entry : builtinLayouts) {
        registerLayout(entry, true);
    }

    const QList<GreeterWidgetEntry> builtinWidgets = {
        GreeterWidgetEntry{
            .id = QStringLiteral("clock"),
            .name = QStringLiteral("Clock"),
            .places = {QStringLiteral("free"), QStringLiteral("bar")},
            .hasPanel = false,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/widgets/ClockWidget.qml"),
            .builtin = true,
            .packageId = {},
        },
        GreeterWidgetEntry{
            .id = QStringLiteral("user"),
            .name = QStringLiteral("Account"),
            .places = {QStringLiteral("free")},
            .hasPanel = false,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/widgets/UserWidget.qml"),
            .builtin = true,
            .packageId = {},
        },
        GreeterWidgetEntry{
            .id = QStringLiteral("session"),
            .name = QStringLiteral("Session"),
            .places = {QStringLiteral("bar")},
            .hasPanel = true,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/widgets/SessionWidget.qml"),
            .builtin = true,
            .packageId = {},
        },
        GreeterWidgetEntry{
            .id = QStringLiteral("power"),
            .name = QStringLiteral("Power"),
            .places = {QStringLiteral("bar")},
            .hasPanel = true,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/widgets/PowerWidget.qml"),
            .builtin = true,
            .packageId = {},
        },
        GreeterWidgetEntry{
            .id = QStringLiteral("keyboard"),
            .name = QStringLiteral("Keyboard layout"),
            .places = {QStringLiteral("bar")},
            .hasPanel = true,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/widgets/KeyboardWidget.qml"),
            .builtin = true,
            .packageId = {},
        },
        GreeterWidgetEntry{
            .id = QStringLiteral("access"),
            .name = QStringLiteral("Accessibility"),
            .places = {QStringLiteral("bar")},
            .hasPanel = true,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/widgets/AccessWidget.qml"),
            .builtin = true,
            .packageId = {},
        },
        GreeterWidgetEntry{
            .id = QStringLiteral("host"),
            .name = QStringLiteral("Computer"),
            .places = {QStringLiteral("bar"), QStringLiteral("free")},
            .hasPanel = false,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/widgets/HostWidget.qml"),
            .builtin = true,
            .packageId = {},
        },
        GreeterWidgetEntry{
            .id = QStringLiteral("status"),
            .name = QStringLiteral("Status"),
            .places = {QStringLiteral("bar"), QStringLiteral("free")},
            .hasPanel = false,
            .qmlSource = QStringLiteral("qrc:/qt/qml/org/phosphor_works/lanthorn/widgets/StatusWidget.qml"),
            .builtin = true,
            .packageId = {},
        },
    };
    for (const GreeterWidgetEntry& entry : builtinWidgets) {
        registerWidget(entry, true);
    }
}

bool GreeterRegistry::registerWidget(const GreeterWidgetEntry& entry, bool replace)
{
    if (!isSafeId(entry.id) || entry.qmlSource.isEmpty()) {
        return false;
    }
    const auto policy =
        replace ? PhosphorRegistry::DuplicatePolicy::Replace : PhosphorRegistry::DuplicatePolicy::Reject;
    return m_impl->widgets.registerFactory(std::make_shared<detail::WidgetFactory>(entry), entry.packageId, policy);
}

bool GreeterRegistry::registerLayout(const GreeterLayoutEntry& entry, bool replace)
{
    if (!isSafeId(entry.id) || entry.qmlSource.isEmpty()) {
        return false;
    }
    // The built-in fallback layout cannot be overridden by any mod.
    if (entry.id == QLatin1String("fallback") && !entry.builtin) {
        return false;
    }
    const auto policy =
        replace ? PhosphorRegistry::DuplicatePolicy::Replace : PhosphorRegistry::DuplicatePolicy::Reject;
    const bool registered =
        m_impl->layouts.registerFactory(std::make_shared<detail::LayoutFactory>(entry), entry.packageId, policy);
    if (registered) {
        m_impl->failedLayouts.remove(entry.id);
    }
    return registered;
}

std::optional<GreeterWidgetEntry> GreeterRegistry::widget(const QString& id) const
{
    const auto factory = m_impl->widgets.factory(id);
    if (!factory) {
        return std::nullopt;
    }
    return factory->entry();
}

std::optional<GreeterLayoutEntry> GreeterRegistry::layout(const QString& id) const
{
    const auto factory = m_impl->layouts.factory(id);
    if (!factory) {
        return std::nullopt;
    }
    return factory->entry();
}

QList<GreeterWidgetEntry> GreeterRegistry::widgets() const
{
    QList<GreeterWidgetEntry> out;
    out.reserve(m_impl->widgets.size());
    m_impl->widgets.forEach([&out](const std::shared_ptr<detail::WidgetFactory>& factory) {
        out.append(factory->entry());
    });
    return out;
}

QList<GreeterLayoutEntry> GreeterRegistry::layouts() const
{
    QList<GreeterLayoutEntry> out;
    out.reserve(m_impl->layouts.size());
    m_impl->layouts.forEach([&out](const std::shared_ptr<detail::LayoutFactory>& factory) {
        out.append(factory->entry());
    });
    return out;
}

QStringList GreeterRegistry::widgetIds() const
{
    return m_impl->widgets.ids();
}

QStringList GreeterRegistry::layoutIds() const
{
    return m_impl->layouts.ids();
}

void GreeterRegistry::markLayoutFailed(const QString& id, const QString& reason)
{
    if (id.isEmpty() || id == QLatin1String("fallback")) {
        return;
    }
    m_impl->failedLayouts.insert(id, reason);
}

bool GreeterRegistry::isLayoutFailed(const QString& id) const
{
    return m_impl->failedLayouts.contains(id);
}

QString GreeterRegistry::layoutFailureReason(const QString& id) const
{
    return m_impl->failedLayouts.value(id);
}

QString GreeterRegistry::resolveLayoutForSize(const QString& requestedId, const QSize& outputSize) const
{
    const QString fallbackId = QStringLiteral("fallback");
    if (requestedId.isEmpty() || isLayoutFailed(requestedId)) {
        return fallbackId;
    }
    const auto entry = layout(requestedId);
    if (!entry) {
        return fallbackId;
    }
    if (entry->minimumSize.isValid() && !outputSize.isEmpty()
        && (outputSize.width() < entry->minimumSize.width() || outputSize.height() < entry->minimumSize.height())) {
        const QString centeredId = QStringLiteral("centered");
        if (layout(centeredId).has_value() && !isLayoutFailed(centeredId)) {
            return centeredId;
        }
        return fallbackId;
    }
    return requestedId;
}

QList<PackageLoadError> GreeterRegistry::loadSystemPackages(const QStringList& searchPaths,
                                                            const PathSecurityPolicy& policy)
{
    m_impl->packageErrors.clear();
    QList<PackageLoadError> errors;

    auto recordError = [&](const QString& pkgId, const QString& path, const QString& reason) {
        const PackageLoadError err{pkgId, path, reason};
        errors.append(err);
        m_impl->packageErrors.append(err);
    };

    auto markModLayoutFailedIfNotBuiltin = [&](const QString& layoutId, const QString& reason) {
        const auto existing = layout(layoutId);
        if (existing && existing->builtin) {
            return;
        }
        markLayoutFailed(layoutId, reason);
    };

    const PhosphorPackages::AppProfile profile = lanthornPackageProfile();

    for (const QString& searchPath : searchPaths) {
        if (searchPath.isEmpty()) {
            continue;
        }

        const auto vettedSearchOpt = vetOptionalSystemDirectory(searchPath, policy);
        if (!vettedSearchOpt) {
            recordError(searchPath, searchPath, vettedSearchOpt.error());
            continue;
        }
        if (!vettedSearchOpt->has_value()) {
            continue;
        }
        const QString vettedSearch = **vettedSearchOpt;

        const QDir dir(vettedSearch);
        const QStringList children =
            dir.entryList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::System, QDir::Name);
        for (const QString& childName : children) {
            const QString childPath = dir.filePath(childName);

            struct stat childStat{};
            const QByteArray childBytes = childPath.toUtf8();
            if (::lstat(childBytes.constData(), &childStat) != 0) {
                continue;
            }
            if (!S_ISDIR(childStat.st_mode) && !S_ISLNK(childStat.st_mode)) {
                continue;
            }

            const auto vettedPkgDir = vetSystemDirectory(childPath, policy);
            if (!vettedPkgDir) {
                recordError(childName, childPath, vettedPkgDir.error());
                continue;
            }

            const QString manifestRel = QStringLiteral("package.json");
            const auto resolvedManifest = resolveContainmentPath(*vettedPkgDir, manifestRel, policy);
            if (!resolvedManifest) {
                recordError(childName, *vettedPkgDir, resolvedManifest.error());
                continue;
            }
            const auto vettedManifest = vetSystemFile(*resolvedManifest, policy);
            if (!vettedManifest) {
                recordError(childName, *resolvedManifest, vettedManifest.error());
                continue;
            }

            QFile manifestFile(*vettedManifest);
            if (!manifestFile.open(QIODevice::ReadOnly)) {
                recordError(childName, *vettedManifest,
                            QStringLiteral("Cannot open package.json: %1").arg(manifestFile.errorString()));
                continue;
            }

            const QByteArray manifestRaw = manifestFile.read(kMaxManifestBytes + 1);
            if (manifestRaw.size() > kMaxManifestBytes) {
                recordError(childName, *vettedManifest, QStringLiteral("package.json exceeds 64 KiB limit"));
                continue;
            }

            PhosphorPackages::Manifest parsedManifest;
            const QString manifestErr = PhosphorPackages::Manifest::parse(manifestRaw, profile, parsedManifest);
            if (!manifestErr.isEmpty()) {
                recordError(childName, *vettedManifest, manifestErr);
                continue;
            }
            if (parsedManifest.kind != PhosphorPackages::Manifest::Kind::Package) {
                recordError(parsedManifest.id, *vettedManifest,
                            QStringLiteral("Library packages cannot load directly as greeter mods"));
                continue;
            }

            if (const auto treeErr = vetPackageDirectoryFiles(*vettedPkgDir, profile, policy)) {
                recordError(parsedManifest.id, treeErr->path, treeErr->reason);
                continue;
            }

            QJsonParseError parseError{};
            const QJsonDocument doc = QJsonDocument::fromJson(manifestRaw, &parseError);
            if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                recordError(parsedManifest.id, *vettedManifest,
                            QStringLiteral("package.json root must be a JSON object"));
                continue;
            }

            const QJsonObject root = doc.object();
            const QString pkgId = parsedManifest.id;

            if (root.contains(QLatin1String("layouts"))) {
                const QJsonValue layoutsVal = root.value(QLatin1String("layouts"));
                if (!layoutsVal.isArray()) {
                    recordError(pkgId, *vettedManifest, QStringLiteral("Package 'layouts' field must be a JSON array"));
                } else if (!layoutsVal.toArray().isEmpty()
                           && !parsedManifest.permissions.contains(QStringLiteral("greeter.layout"))) {
                    recordError(pkgId, *vettedManifest,
                                QStringLiteral("Package registers layouts without 'greeter.layout' permission"));
                } else {
                    for (const QJsonValue& item : layoutsVal.toArray()) {
                        if (!item.isObject()) {
                            recordError(pkgId, *vettedManifest, QStringLiteral("Layout entry is not a JSON object"));
                            continue;
                        }
                        const QJsonObject layoutObj = item.toObject();
                        const QString layoutId = layoutObj.value(QLatin1String("id")).toString();
                        const QString sourceRel = layoutObj.value(QLatin1String("source")).toString();

                        if (!isSafeId(layoutId)) {
                            recordError(pkgId, *vettedManifest, QStringLiteral("Layout entry has invalid id"));
                            continue;
                        }
                        if (layoutId == QLatin1String("fallback")) {
                            recordError(pkgId, *vettedManifest,
                                        QStringLiteral("Package cannot override fallback layout"));
                            continue;
                        }
                        if (sourceRel.isEmpty()) {
                            const QString reason = QStringLiteral("Layout '%1' has empty source").arg(layoutId);
                            recordError(pkgId, *vettedManifest, reason);
                            markModLayoutFailedIfNotBuiltin(layoutId, reason);
                            continue;
                        }
                        if (!sourceRel.endsWith(QLatin1String(".qml"))) {
                            const QString reason =
                                QStringLiteral("Layout '%1' source must be a .qml file").arg(layoutId);
                            recordError(pkgId, *vettedManifest, reason);
                            markModLayoutFailedIfNotBuiltin(layoutId, reason);
                            continue;
                        }

                        const auto resolvedQml = resolveContainmentPath(*vettedPkgDir, sourceRel, policy);
                        if (!resolvedQml) {
                            recordError(pkgId, *vettedPkgDir, resolvedQml.error());
                            markModLayoutFailedIfNotBuiltin(layoutId, resolvedQml.error());
                            continue;
                        }
                        const auto vettedQml = vetSystemFile(*resolvedQml, policy);
                        if (!vettedQml) {
                            recordError(pkgId, *resolvedQml, vettedQml.error());
                            markModLayoutFailedIfNotBuiltin(layoutId, vettedQml.error());
                            continue;
                        }

                        QString layoutName = layoutObj.value(QLatin1String("name")).toString();
                        if (layoutName.isEmpty()) {
                            layoutName = layoutId;
                        }

                        const GreeterLayoutEntry entry{
                            .id = layoutId,
                            .name = layoutName,
                            .minimumSize = parseMinimumSize(layoutObj),
                            .bare = layoutObj.value(QLatin1String("bare")).toBool(false),
                            .qmlSource = QUrl::fromLocalFile(*vettedQml).toString(),
                            .builtin = false,
                            .packageId = pkgId,
                        };
                        registerLayout(entry, true);
                    }
                }
            }

            if (root.contains(QLatin1String("widgets"))) {
                const QJsonValue widgetsVal = root.value(QLatin1String("widgets"));
                if (!widgetsVal.isArray()) {
                    recordError(pkgId, *vettedManifest, QStringLiteral("Package 'widgets' field must be a JSON array"));
                } else if (!widgetsVal.toArray().isEmpty()
                           && !parsedManifest.permissions.contains(QStringLiteral("greeter.widget"))) {
                    recordError(pkgId, *vettedManifest,
                                QStringLiteral("Package registers widgets without 'greeter.widget' permission"));
                } else {
                    for (const QJsonValue& item : widgetsVal.toArray()) {
                        if (!item.isObject()) {
                            recordError(pkgId, *vettedManifest, QStringLiteral("Widget entry is not a JSON object"));
                            continue;
                        }
                        const QJsonObject widgetObj = item.toObject();
                        const QString widgetId = widgetObj.value(QLatin1String("id")).toString();
                        const QString sourceRel = widgetObj.value(QLatin1String("source")).toString();

                        if (!isSafeId(widgetId)) {
                            recordError(pkgId, *vettedManifest, QStringLiteral("Widget entry has invalid id"));
                            continue;
                        }
                        if (sourceRel.isEmpty()) {
                            recordError(pkgId, *vettedManifest,
                                        QStringLiteral("Widget '%1' has empty source").arg(widgetId));
                            continue;
                        }
                        if (!sourceRel.endsWith(QLatin1String(".qml"))) {
                            recordError(pkgId, *vettedManifest,
                                        QStringLiteral("Widget '%1' source must be a .qml file").arg(widgetId));
                            continue;
                        }

                        const auto resolvedQml = resolveContainmentPath(*vettedPkgDir, sourceRel, policy);
                        if (!resolvedQml) {
                            recordError(pkgId, *vettedPkgDir, resolvedQml.error());
                            continue;
                        }
                        const auto vettedQml = vetSystemFile(*resolvedQml, policy);
                        if (!vettedQml) {
                            recordError(pkgId, *resolvedQml, vettedQml.error());
                            continue;
                        }

                        QString widgetName = widgetObj.value(QLatin1String("name")).toString();
                        if (widgetName.isEmpty()) {
                            widgetName = widgetId;
                        }

                        const GreeterWidgetEntry entry{
                            .id = widgetId,
                            .name = widgetName,
                            .places = parsePlaces(widgetObj),
                            .hasPanel = widgetObj.value(QLatin1String("panel")).toBool(false),
                            .qmlSource = QUrl::fromLocalFile(*vettedQml).toString(),
                            .builtin = false,
                            .packageId = pkgId,
                        };
                        registerWidget(entry, true);
                    }
                }
            }
        }
    }

    return errors;
}

const QList<PackageLoadError>& GreeterRegistry::packageLoadErrors() const
{
    return m_impl->packageErrors;
}

} // namespace LanthornCore
