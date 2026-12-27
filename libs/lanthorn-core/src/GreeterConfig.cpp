// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <LanthornCore/GreeterConfig.h>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace LanthornCore {

namespace {

constexpr qint64 kMaxConfigFileBytes = 1024 * 1024;

QStringList readStringArray(const QJsonObject& obj, QLatin1String key, const QStringList& fallback,
                            QStringList& warnings)
{
    if (!obj.contains(key)) {
        return fallback;
    }
    const QJsonValue val = obj.value(key);
    if (!val.isArray()) {
        warnings.append(QStringLiteral("Ignored '%1': expected a JSON array").arg(key));
        return fallback;
    }
    const QJsonArray arr = val.toArray();
    if (arr.isEmpty()) {
        return {};
    }

    QStringList out;
    for (qsizetype i = 0; i < arr.size(); ++i) {
        const QJsonValue item = arr.at(i);
        if (!item.isString() || item.toString().isEmpty()) {
            warnings.append(QStringLiteral("Ignored invalid item %1 in '%2'").arg(i).arg(key));
            continue;
        }
        out.append(item.toString());
    }
    if (out.isEmpty()) {
        warnings.append(QStringLiteral("Kept defaults for '%1': array contained no valid entries").arg(key));
        return fallback;
    }
    return out;
}

void readOptionalNonEmptyString(const QJsonObject& obj, QLatin1String key, QString& target, QStringList& warnings)
{
    if (!obj.contains(key)) {
        return;
    }
    const QJsonValue val = obj.value(key);
    if (!val.isString() || val.toString().isEmpty()) {
        warnings.append(QStringLiteral("Ignored '%1': expected a non-empty string").arg(key));
        return;
    }
    target = val.toString();
}

void readOptionalBool(const QJsonObject& obj, QLatin1String key, bool& target, QStringList& warnings)
{
    if (!obj.contains(key)) {
        return;
    }
    const QJsonValue val = obj.value(key);
    if (!val.isBool()) {
        warnings.append(QStringLiteral("Ignored '%1': expected a boolean").arg(key));
        return;
    }
    target = val.toBool();
}

} // namespace

QString GreeterConfig::defaultConfigPath()
{
    return QStringLiteral("/etc/lanthorn/config.json");
}

QStringList GreeterConfig::defaultModSearchPaths()
{
    return {
        QStringLiteral("/usr/share/lanthorn/packages"),
        QStringLiteral("/usr/local/share/lanthorn/packages"),
    };
}

QStringList GreeterConfig::defaultShaderPackPaths()
{
    return {
        QStringLiteral("/usr/share/lanthorn/shaders"),
        QStringLiteral("/usr/local/share/lanthorn/shaders"),
    };
}

std::expected<GreeterConfig, QString> GreeterConfig::load(const QString& configPath, const PathSecurityPolicy& policy)
{
    if (configPath.isEmpty()) {
        return GreeterConfig{};
    }

    const auto vettedOpt = vetOptionalSystemFile(configPath, policy);
    if (!vettedOpt) {
        return std::unexpected(vettedOpt.error());
    }
    if (!vettedOpt->has_value()) {
        return GreeterConfig{};
    }
    const QString vettedPath = **vettedOpt;

    QFile file(vettedPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return std::unexpected(QStringLiteral("Cannot open config file %1: %2").arg(vettedPath, file.errorString()));
    }

    const QByteArray raw = file.read(kMaxConfigFileBytes + 1);
    if (raw.size() > kMaxConfigFileBytes) {
        return std::unexpected(QStringLiteral("Config file exceeds 1 MiB limit: %1").arg(vettedPath));
    }

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        return std::unexpected(QStringLiteral("Malformed JSON in %1: %2").arg(vettedPath, parseError.errorString()));
    }
    if (!doc.isObject()) {
        return std::unexpected(QStringLiteral("JSON root must be an object: %1").arg(vettedPath));
    }

    const QJsonObject root = doc.object();
    GreeterConfig cfg;

    readOptionalNonEmptyString(root, QLatin1String("layout"), cfg.layout, cfg.warnings);
    if (root.contains(QLatin1String("shaderPack"))) {
        const QJsonValue v = root.value(QLatin1String("shaderPack"));
        if (!v.isString()) {
            cfg.warnings.append(QStringLiteral("Ignored 'shaderPack': expected a string"));
        } else {
            cfg.shaderPack = v.toString().trimmed();
        }
    }
    readOptionalBool(root, QLatin1String("hideUsers"), cfg.hideUsers, cfg.warnings);
    readOptionalBool(root, QLatin1String("accountLooks"), cfg.accountLooks, cfg.warnings);
    cfg.modSearchPaths = readStringArray(root, QLatin1String("modSearchPaths"), cfg.modSearchPaths, cfg.warnings);
    cfg.shaderPackPaths = readStringArray(root, QLatin1String("shaderPackPaths"), cfg.shaderPackPaths, cfg.warnings);
    readOptionalNonEmptyString(root, QLatin1String("looksDir"), cfg.looksDir, cfg.warnings);
    readOptionalNonEmptyString(root, QLatin1String("stateDir"), cfg.stateDir, cfg.warnings);

    if (root.contains(QLatin1String("lookPath"))) {
        const QJsonValue v = root.value(QLatin1String("lookPath"));
        if (!v.isString()) {
            cfg.warnings.append(QStringLiteral("Ignored 'lookPath': expected a string"));
        } else if (!v.toString().isEmpty()) {
            const QString rawLook = v.toString();
            const auto vettedDir = vetSystemDirectory(rawLook, policy);
            if (vettedDir) {
                cfg.lookPath = *vettedDir;
            } else {
                const auto vettedFile = vetSystemFile(rawLook, policy);
                if (vettedFile) {
                    cfg.lookPath = *vettedFile;
                } else {
                    const QString& reason = vettedDir.error().startsWith(QLatin1String("Path is not a directory"))
                        ? vettedFile.error()
                        : vettedDir.error();
                    cfg.warnings.append(QStringLiteral("Rejected lookPath '%1': %2").arg(rawLook, reason));
                }
            }
        }
    }

    return cfg;
}

AccessibilityPrefsStore::AccessibilityPrefsStore(QString stateDir)
    : m_stateDir(std::move(stateDir))
{
}

QString AccessibilityPrefsStore::filePath() const
{
    return QDir(m_stateDir).filePath(QStringLiteral("accessibility.json"));
}

AccessibilityPrefs AccessibilityPrefsStore::load() const
{
    AccessibilityPrefs prefs;
    if (m_stateDir.isEmpty()) {
        return prefs;
    }

    QFile file(filePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return prefs;
    }

    const QByteArray raw = file.read(kMaxConfigFileBytes + 1);
    if (raw.size() > kMaxConfigFileBytes) {
        return prefs;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject()) {
        return prefs;
    }

    const QJsonObject obj = doc.object();
    prefs.largeText = obj.value(QLatin1String("largeText")).toBool(false);
    prefs.highContrast = obj.value(QLatin1String("highContrast")).toBool(false);
    prefs.screenReader = obj.value(QLatin1String("screenReader")).toBool(false);
    prefs.screenKeyboard = obj.value(QLatin1String("screenKeyboard")).toBool(false);
    prefs.reducedMotion = obj.value(QLatin1String("reducedMotion")).toBool(false);
    return prefs;
}

std::expected<void, QString> AccessibilityPrefsStore::save(const AccessibilityPrefs& prefs) const
{
    if (m_stateDir.isEmpty()) {
        return std::unexpected(QStringLiteral("State directory is not configured"));
    }

    if (!QDir().mkpath(m_stateDir)) {
        return std::unexpected(QStringLiteral("Cannot create state directory: %1").arg(m_stateDir));
    }

    QJsonObject obj;
    obj.insert(QLatin1String("largeText"), prefs.largeText);
    obj.insert(QLatin1String("highContrast"), prefs.highContrast);
    obj.insert(QLatin1String("screenReader"), prefs.screenReader);
    obj.insert(QLatin1String("screenKeyboard"), prefs.screenKeyboard);
    obj.insert(QLatin1String("reducedMotion"), prefs.reducedMotion);

    QSaveFile saveFile(filePath());
    if (!saveFile.open(QIODevice::WriteOnly)) {
        return std::unexpected(
            QStringLiteral("Cannot open %1 for writing: %2").arg(filePath(), saveFile.errorString()));
    }

    const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Indented);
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
