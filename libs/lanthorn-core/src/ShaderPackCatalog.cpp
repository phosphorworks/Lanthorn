// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/ShaderPackCatalog.h>

#include <LanthornCore/GreeterRegistry.h>

#include <PhosphorPackages/AppProfile.h>
#include <PhosphorRegistry/Registry.h>
#include <PhosphorSurface/DecorationProfile.h>
#include <PhosphorSurface/SurfaceChainCompose.h>
#include <PhosphorSurface/SurfaceShaderContract.h>
#include <PhosphorSurface/SurfaceShaderRegistry.h>

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace LanthornCore {

namespace {

constexpr qint64 kMaxMetadataBytes = 1024 * 1024;

bool isSafePackId(const QString& id)
{
    if (id.isEmpty() || id == QLatin1String(".") || id == QLatin1String("..")) {
        return false;
    }
    return !id.contains(QLatin1Char('/')) && !id.contains(QLatin1Char('\\')) && !id.contains(QChar(0));
}

QString builtinBufferShaderFileName(const QString& token)
{
    static const QHash<QString, QString> kBuiltinMap = {
        {QStringLiteral("builtin:gaussian-h"), QStringLiteral("gaussian_h.frag")},
        {QStringLiteral("builtin:gaussian-v"), QStringLiteral("gaussian_v.frag")},
        {QStringLiteral("builtin:kawase-down-0"), QStringLiteral("kawase_down_0.frag")},
        {QStringLiteral("builtin:kawase-down-1"), QStringLiteral("kawase_down_1.frag")},
        {QStringLiteral("builtin:kawase-down-2"), QStringLiteral("kawase_down_2.frag")},
        {QStringLiteral("builtin:kawase-down-3"), QStringLiteral("kawase_down_3.frag")},
        {QStringLiteral("builtin:kawase-up-0"), QStringLiteral("kawase_up_0.frag")},
        {QStringLiteral("builtin:kawase-up-1"), QStringLiteral("kawase_up_1.frag")},
        {QStringLiteral("builtin:kawase-up-2"), QStringLiteral("kawase_up_2.frag")},
    };
    return kBuiltinMap.value(token);
}

std::expected<void, QString> checkPackFileSafety(const QString& vettedFilePath, const QString& relativeLabel,
                                                 const PhosphorPackages::AppProfile& profile,
                                                 const PathSecurityPolicy& policy)
{
    int flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK;
    if (policy.rejectSymlinks) {
        flags |= O_NOFOLLOW;
    }
    const int fd = ::open(vettedFilePath.toUtf8().constData(), flags);
    if (fd < 0) {
        return std::unexpected(QStringLiteral("Cannot open shader pack file %1: %2")
                                   .arg(vettedFilePath, QString::fromLocal8Bit(std::strerror(errno))));
    }

    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        const int err = errno;
        ::close(fd);
        return std::unexpected(QStringLiteral("Cannot stat shader pack file %1: %2")
                                   .arg(vettedFilePath, QString::fromLocal8Bit(std::strerror(err))));
    }

    if (!S_ISREG(st.st_mode)) {
        ::close(fd);
        return std::unexpected(QStringLiteral("Shader pack entry is not a regular file: %1").arg(relativeLabel));
    }
    if (policy.requireOwner && st.st_uid != policy.expectedOwnerUid) {
        ::close(fd);
        return std::unexpected(QStringLiteral("Shader pack file owner uid %1 does not match expected uid %2: %3")
                                   .arg(st.st_uid)
                                   .arg(policy.expectedOwnerUid)
                                   .arg(vettedFilePath));
    }
    if (policy.rejectGroupOrWorldWritable && (st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        ::close(fd);
        return std::unexpected(QStringLiteral("Shader pack file is group- or world-writable: %1").arg(vettedFilePath));
    }

    const qint64 size = static_cast<qint64>(st.st_size);
    if (size < 0 || size > profile.limits.maxFileBytes) {
        ::close(fd);
        return std::unexpected(QStringLiteral("Shader pack file %1 exceeds %2 byte limit")
                                   .arg(relativeLabel)
                                   .arg(profile.limits.maxFileBytes));
    }

    QByteArray content;
    content.reserve(static_cast<qsizetype>(size));
    char buf[8192];
    while (true) {
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            const int err = errno;
            ::close(fd);
            return std::unexpected(QStringLiteral("Cannot read shader pack file %1: %2")
                                       .arg(vettedFilePath, QString::fromLocal8Bit(std::strerror(err))));
        }
        if (n == 0) {
            break;
        }
        if (content.size() + n > profile.limits.maxFileBytes) {
            ::close(fd);
            return std::unexpected(QStringLiteral("Shader pack file %1 exceeds %2 byte limit")
                                       .arg(relativeLabel)
                                       .arg(profile.limits.maxFileBytes));
        }
        content.append(buf, static_cast<qsizetype>(n));
    }
    ::close(fd);

    const bool executable = (st.st_mode & (S_IXUSR | S_IXGRP | S_IXOTH)) != 0;
    const QString why = profile.checkFile(relativeLabel, content, executable);
    if (!why.isEmpty()) {
        return std::unexpected(why);
    }
    return {};
}

std::expected<QString, QString> vetPackRelativeFile(const QString& vettedPackDir, const QString& relativePath,
                                                    const PhosphorPackages::AppProfile& profile,
                                                    const PathSecurityPolicy& policy)
{
    const auto resolved = resolveContainmentPath(vettedPackDir, relativePath, policy);
    if (!resolved) {
        return std::unexpected(resolved.error());
    }
    const auto vettedFile = vetSystemFile(*resolved, policy);
    if (!vettedFile) {
        return std::unexpected(vettedFile.error());
    }
    if (const auto safe = checkPackFileSafety(*vettedFile, relativePath, profile, policy); !safe) {
        return std::unexpected(safe.error());
    }
    return *vettedFile;
}

} // namespace

struct ShaderPackCatalog::Impl
{
    PhosphorRegistry::Registry<PhosphorSurfaceShaders::SurfaceShaderRegistry::SurfacePack> registry;
    QList<ShaderPackLoadError> errors;
};

ShaderPackCatalog::ShaderPackCatalog()
    : m_impl(std::make_unique<Impl>())
{
}

ShaderPackCatalog::~ShaderPackCatalog() = default;
ShaderPackCatalog::ShaderPackCatalog(ShaderPackCatalog&&) noexcept = default;
ShaderPackCatalog& ShaderPackCatalog::operator=(ShaderPackCatalog&&) noexcept = default;

QList<ShaderPackLoadError> ShaderPackCatalog::loadSystemPacks(const QStringList& searchPaths,
                                                              const PathSecurityPolicy& policy)
{
    m_impl->registry.clear();
    m_impl->errors.clear();
    QList<ShaderPackLoadError> errors;

    const PhosphorPackages::AppProfile profile = lanthornPackageProfile();

    auto recordError = [&](const QString& packId, const QString& path, const QString& reason) {
        const ShaderPackLoadError err{packId, path, reason};
        errors.append(err);
        m_impl->errors.append(err);
    };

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
            if (::lstat(childPath.toUtf8().constData(), &childStat) != 0) {
                continue;
            }
            if (!S_ISDIR(childStat.st_mode) && !S_ISLNK(childStat.st_mode)) {
                continue;
            }

            // Skip a system `shared/` GLSL helper directory when it has no metadata.json.
            if (childName == QLatin1String("shared") && S_ISDIR(childStat.st_mode)) {
                const QString maybeMeta = QDir(childPath).filePath(QStringLiteral("metadata.json"));
                struct stat metaStat{};
                if (::lstat(maybeMeta.toUtf8().constData(), &metaStat) != 0) {
                    continue;
                }
            }

            const auto vettedPackDir = vetSystemDirectory(childPath, policy);
            if (!vettedPackDir) {
                recordError(childName, childPath, vettedPackDir.error());
                continue;
            }

            const auto resolvedMeta = resolveContainmentPath(*vettedPackDir, QStringLiteral("metadata.json"), policy);
            if (!resolvedMeta) {
                recordError(childName, *vettedPackDir, resolvedMeta.error());
                continue;
            }
            const auto vettedMeta = vetSystemFile(*resolvedMeta, policy);
            if (!vettedMeta) {
                recordError(childName, *resolvedMeta, vettedMeta.error());
                continue;
            }
            if (const auto safeMeta =
                    checkPackFileSafety(*vettedMeta, QStringLiteral("metadata.json"), profile, policy);
                !safeMeta) {
                recordError(childName, *vettedMeta, safeMeta.error());
                continue;
            }

            QFile metaFile(*vettedMeta);
            if (!metaFile.open(QIODevice::ReadOnly)) {
                recordError(childName, *vettedMeta,
                            QStringLiteral("Cannot open metadata.json: %1").arg(metaFile.errorString()));
                continue;
            }

            const QByteArray raw = metaFile.read(kMaxMetadataBytes + 1);
            if (raw.size() > kMaxMetadataBytes) {
                recordError(childName, *vettedMeta, QStringLiteral("metadata.json exceeds 1 MiB limit"));
                continue;
            }

            QJsonParseError parseError{};
            const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
            if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                recordError(childName, *vettedMeta,
                            QStringLiteral("Malformed metadata.json: %1")
                                .arg(parseError.error != QJsonParseError::NoError
                                         ? parseError.errorString()
                                         : QStringLiteral("JSON root must be an object")));
                continue;
            }

            PhosphorSurfaceShaders::SurfaceShaderEffect effect =
                PhosphorSurfaceShaders::SurfaceShaderEffect::fromJson(doc.object());
            if (!isSafePackId(effect.id)) {
                recordError(childName, *vettedMeta, QStringLiteral("Shader pack metadata has missing or invalid id"));
                continue;
            }
            if (effect.fragmentShaderPath.isEmpty()) {
                recordError(effect.id, *vettedMeta, QStringLiteral("Shader pack declares no fragmentShader"));
                continue;
            }

            const auto vettedFrag = vetPackRelativeFile(*vettedPackDir, effect.fragmentShaderPath, profile, policy);
            if (!vettedFrag) {
                recordError(effect.id, *vettedPackDir, vettedFrag.error());
                continue;
            }
            effect.fragmentShaderPath = *vettedFrag;

            if (!effect.vertexShaderPath.isEmpty()) {
                const auto vettedVert = vetPackRelativeFile(*vettedPackDir, effect.vertexShaderPath, profile, policy);
                if (!vettedVert) {
                    recordError(effect.id, *vettedPackDir, vettedVert.error());
                    continue;
                }
                effect.vertexShaderPath = *vettedVert;
            }

            if (!effect.previewPath.isEmpty()) {
                const auto vettedPreview = vetPackRelativeFile(*vettedPackDir, effect.previewPath, profile, policy);
                if (!vettedPreview) {
                    recordError(effect.id, *vettedPackDir, vettedPreview.error());
                    continue;
                }
                effect.previewPath = *vettedPreview;
            }

            bool buffersValid = true;
            QStringList vettedBuffers;
            vettedBuffers.reserve(effect.bufferShaderPaths.size());
            for (const QString& bufPath : effect.bufferShaderPaths) {
                if (PhosphorSurfaceShaders::SurfaceShaderRegistry::isBuiltinBufferShader(bufPath)) {
                    const QString fileName = builtinBufferShaderFileName(bufPath);
                    if (fileName.isEmpty()) {
                        recordError(effect.id, *vettedPackDir,
                                    QStringLiteral("Unknown builtin buffer shader token '%1'").arg(bufPath));
                        buffersValid = false;
                        break;
                    }
                    const QString sharedRel = QStringLiteral("shared/") + fileName;
                    const auto resolvedBuiltin = resolveContainmentPath(vettedSearch, sharedRel, policy);
                    if (!resolvedBuiltin) {
                        recordError(effect.id, vettedSearch, resolvedBuiltin.error());
                        buffersValid = false;
                        break;
                    }
                    const auto vettedBuiltin = vetSystemFile(*resolvedBuiltin, policy);
                    if (!vettedBuiltin) {
                        recordError(effect.id, *resolvedBuiltin, vettedBuiltin.error());
                        buffersValid = false;
                        break;
                    }
                    if (const auto safe = checkPackFileSafety(*vettedBuiltin, sharedRel, profile, policy); !safe) {
                        recordError(effect.id, *vettedBuiltin, safe.error());
                        buffersValid = false;
                        break;
                    }
                    vettedBuffers.append(*vettedBuiltin);
                } else {
                    const auto vettedBuf = vetPackRelativeFile(*vettedPackDir, bufPath, profile, policy);
                    if (!vettedBuf) {
                        recordError(effect.id, *vettedPackDir, vettedBuf.error());
                        buffersValid = false;
                        break;
                    }
                    vettedBuffers.append(*vettedBuf);
                }
            }
            if (!buffersValid) {
                continue;
            }
            effect.bufferShaderPaths = std::move(vettedBuffers);

            bool texturesValid = true;
            for (auto& slot : effect.textures) {
                if (slot.path.isEmpty()) {
                    continue;
                }
                const auto vettedTex = vetPackRelativeFile(*vettedPackDir, slot.path, profile, policy);
                if (!vettedTex) {
                    recordError(effect.id, *vettedPackDir, vettedTex.error());
                    texturesValid = false;
                    break;
                }
                slot.path = *vettedTex;
            }
            if (!texturesValid) {
                continue;
            }

            effect.sourceDir = *vettedPackDir;
            effect.isUserEffect = false;

            auto surfacePack =
                std::make_shared<PhosphorSurfaceShaders::SurfaceShaderRegistry::SurfacePack>(std::move(effect));
            m_impl->registry.registerFactory(std::move(surfacePack), QString(),
                                             PhosphorRegistry::DuplicatePolicy::Replace);
        }
    }

    return errors;
}

bool ShaderPackCatalog::hasPack(const QString& id) const
{
    return m_impl->registry.factory(id) != nullptr;
}

std::optional<PhosphorSurfaceShaders::SurfaceShaderEffect> ShaderPackCatalog::pack(const QString& id) const
{
    const auto found = m_impl->registry.factory(id);
    if (!found) {
        return std::nullopt;
    }
    return found->effect();
}

QList<PhosphorSurfaceShaders::SurfaceShaderEffect> ShaderPackCatalog::packs() const
{
    QList<PhosphorSurfaceShaders::SurfaceShaderEffect> out;
    out.reserve(m_impl->registry.size());
    m_impl->registry.forEach(
        [&out](const std::shared_ptr<PhosphorSurfaceShaders::SurfaceShaderRegistry::SurfacePack>& p) {
            out.append(p->effect());
        });
    return out;
}

QStringList ShaderPackCatalog::packIds() const
{
    return m_impl->registry.ids();
}

const QList<ShaderPackLoadError>& ShaderPackCatalog::loadErrors() const
{
    return m_impl->errors;
}

QVariantMap ShaderPackCatalog::composeStageMap(const QString& id,
                                               const PhosphorSurfaceShaders::SurfaceThemeColors& themeColors) const
{
    const auto found = m_impl->registry.factory(id);
    if (!found) {
        return {};
    }
    const PhosphorSurfaceShaders::SurfaceShaderEffect& effect = found->effect();
    if (!effect.isValid()) {
        return {};
    }

    QVariantMap friendlyParams;
    PhosphorSurfaceShaders::resolveThemeParamColors(effect, friendlyParams, themeColors);
    return PhosphorSurfaceShaders::composeStageMap(effect, friendlyParams, 1.0);
}

double ShaderPackCatalog::outerPadding(const QString& id) const
{
    const auto found = m_impl->registry.factory(id);
    if (!found) {
        return 0.0;
    }
    const double raw = PhosphorSurfaceShaders::paddingRequest(found->effect(), QVariantMap{});
    return std::clamp(raw, 0.0, static_cast<double>(PhosphorSurfaceShaders::kMaxDecorationOuterPaddingPx));
}

} // namespace LanthornCore
