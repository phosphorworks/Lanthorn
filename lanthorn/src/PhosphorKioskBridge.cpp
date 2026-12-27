// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PhosphorKioskBridge.h"

#include <QDir>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QPointer>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <utility>

namespace LanthornApp {

namespace {

Q_LOGGING_CATEGORY(lcKioskBridge, "lanthorn.kiosk", QtWarningMsg)

} // namespace

PhosphorKioskBridge::PhosphorKioskBridge(QObject* parent)
    : QObject(parent)
{
    m_client.setConnectTimeout(1000);

    m_reconnectTimer.setSingleShot(true);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &PhosphorKioskBridge::attemptConnect);

    connect(&m_client, &PhosphorIpc::IpcClient::connected, this, [this]() {
        const QPointer<PhosphorKioskBridge> self(this);
        ++m_connectionGeneration;
        m_reconnectDelayMs = InitialReconnectDelayMs;
        m_reconnectTimer.stop();
        if (!m_connected) {
            m_connected = true;
            Q_EMIT connectedChanged();
        }
        if (!self || !self->m_connected) {
            return;
        }
        subscribeEvents();
        queryInputStatus();
        queryAccessibilityStatus();
        if (m_desiredReducedMotion.has_value()) {
            setReducedMotion(*m_desiredReducedMotion);
        }
    });

    connect(&m_client, &PhosphorIpc::IpcClient::closed, this, [this](const QString& reason) {
        if (m_client.state() != PhosphorIpc::IpcClient::State::Unconnected) {
            return;
        }
        const QPointer<PhosphorKioskBridge> self(this);
        qCDebug(lcKioskBridge) << "Phosphor IPC closed:" << reason;
        ++m_connectionGeneration;
        if (m_connected) {
            m_connected = false;
            Q_EMIT connectedChanged();
        }
        if (self && self->m_started && self->m_available && !self->m_connected) {
            scheduleReconnect();
        }
    });

    connect(&m_client, &PhosphorIpc::IpcClient::eventReceived, this, &PhosphorKioskBridge::handleEvent);
    updateAvailability();
}

PhosphorKioskBridge::~PhosphorKioskBridge()
{
    m_started = false;
    m_connected = false;
    ++m_connectionGeneration;
    m_reconnectTimer.stop();
    m_client.disconnect(this);
}

void PhosphorKioskBridge::setSocketPathOverride(std::optional<QString> path)
{
    if (m_socketOverride == path) {
        return;
    }
    const bool wasStarted = m_started;
    if (wasStarted) {
        stop();
    }
    m_socketOverride = std::move(path);
    updateAvailability();
    if (wasStarted) {
        start();
    }
}

QString PhosphorKioskBridge::effectiveSocketPath() const
{
    const QString raw = m_socketOverride.has_value() ? *m_socketOverride : qEnvironmentVariable("PHOSPHOR_SOCKET");
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty() || !QDir::isAbsolutePath(trimmed)) {
        return {};
    }
    return trimmed;
}

void PhosphorKioskBridge::start()
{
    m_started = true;
    m_reconnectTimer.stop();
    updateAvailability();
    if (!m_available) {
        return;
    }
    m_reconnectDelayMs = InitialReconnectDelayMs;
    attemptConnect();
}

void PhosphorKioskBridge::stop()
{
    m_started = false;
    ++m_connectionGeneration;
    m_reconnectTimer.stop();
    m_client.close();
    if (m_connected) {
        m_connected = false;
        Q_EMIT connectedChanged();
    }
}

void PhosphorKioskBridge::setLayoutGroup(int group)
{
    if (group < 0) {
        return;
    }
    if (!m_connected) {
        if (group < m_keyboards.size() && m_currentKeyboardIndex != group) {
            m_currentKeyboardIndex = group;
            Q_EMIT currentKeyboardIndexChanged();
        }
        return;
    }
    const QPointer<PhosphorKioskBridge> self(this);
    const quint64 gen = m_connectionGeneration;
    m_client.call(QStringLiteral("input"), QStringLiteral("setLayoutGroup"), QJsonArray{group},
                  [self, gen, group](const PhosphorIpc::IpcReply& reply) {
                      if (!self || self->m_connectionGeneration != gen || !self->m_connected) {
                          return;
                      }
                      if (reply.isError() || !reply.result.toBool(false)) {
                          if (reply.isError()) {
                              qCDebug(lcKioskBridge)
                                  << "input.setLayoutGroup failed:" << reply.errorCode << reply.errorMessage;
                          }
                          self->queryInputStatus();
                          return;
                      }
                      if (self->m_currentKeyboardIndex != group) {
                          self->m_currentKeyboardIndex = group;
                          Q_EMIT self->currentKeyboardIndexChanged();
                      }
                  });
}

void PhosphorKioskBridge::setReducedMotion(bool enabled)
{
    m_desiredReducedMotion = enabled;
    if (!m_connected) {
        return;
    }
    m_client.call(QStringLiteral("accessibility"), QStringLiteral("setReducedMotion"), QJsonArray{enabled},
                  [](const PhosphorIpc::IpcReply& reply) {
                      if (reply.isError()) {
                          qCDebug(lcKioskBridge)
                              << "accessibility.setReducedMotion failed:" << reply.errorCode << reply.errorMessage;
                      }
                  });
}

void PhosphorKioskBridge::setZoom(double factor)
{
    if (!m_connected || !std::isfinite(factor)) {
        return;
    }
    const double clamped = std::clamp(factor, 1.0, 16.0);
    m_client.call(QStringLiteral("accessibility"), QStringLiteral("setZoom"), QJsonArray{clamped},
                  [](const PhosphorIpc::IpcReply& reply) {
                      if (reply.isError()) {
                          qCDebug(lcKioskBridge)
                              << "accessibility.setZoom failed:" << reply.errorCode << reply.errorMessage;
                      }
                  });
}

void PhosphorKioskBridge::setInvertColors(bool enabled)
{
    if (!m_connected) {
        return;
    }
    m_client.call(QStringLiteral("accessibility"), QStringLiteral("setInvertColors"), QJsonArray{enabled},
                  [](const PhosphorIpc::IpcReply& reply) {
                      if (reply.isError()) {
                          qCDebug(lcKioskBridge)
                              << "accessibility.setInvertColors failed:" << reply.errorCode << reply.errorMessage;
                      }
                  });
}

void PhosphorKioskBridge::setGrayscale(bool enabled)
{
    if (!m_connected) {
        return;
    }
    m_client.call(QStringLiteral("accessibility"), QStringLiteral("setGrayscale"), QJsonArray{enabled},
                  [](const PhosphorIpc::IpcReply& reply) {
                      if (reply.isError()) {
                          qCDebug(lcKioskBridge)
                              << "accessibility.setGrayscale failed:" << reply.errorCode << reply.errorMessage;
                      }
                  });
}

void PhosphorKioskBridge::refresh()
{
    if (!m_connected) {
        return;
    }
    queryInputStatus();
    queryAccessibilityStatus();
}

QString PhosphorKioskBridge::deriveLayoutCode(const QString& layoutName, int fallbackIndex)
{
    const QString trimmed = layoutName.trimmed();
    if (trimmed.isEmpty()) {
        return QStringLiteral("L%1").arg(fallbackIndex + 1);
    }
    // Check parenthesized region/code like "English (US)" -> "US" or "English (UK)" -> "UK".
    const qsizetype openParen = trimmed.indexOf(QLatin1Char('('));
    const qsizetype closeParen = trimmed.indexOf(QLatin1Char(')'), openParen + 1);
    if (openParen >= 0 && closeParen > openParen + 1) {
        const QString inside = trimmed.mid(openParen + 1, closeParen - openParen - 1).trimmed();
        if (inside.size() >= 2 && inside.size() <= 3 && inside == inside.toUpper()) {
            return inside;
        }
    }
    if (trimmed.startsWith(QLatin1String("German"), Qt::CaseInsensitive)) {
        return QStringLiteral("DE");
    }
    if (trimmed.startsWith(QLatin1String("French"), Qt::CaseInsensitive)) {
        return QStringLiteral("FR");
    }
    if (trimmed.startsWith(QLatin1String("Spanish"), Qt::CaseInsensitive)) {
        return QStringLiteral("ES");
    }
    if (trimmed.startsWith(QLatin1String("English"), Qt::CaseInsensitive)) {
        return QStringLiteral("EN");
    }
    QString letters;
    for (const QChar ch : trimmed) {
        if (ch.isLetter()) {
            letters.append(ch.toUpper());
            if (letters.size() == 2) {
                break;
            }
        }
    }
    return letters.isEmpty() ? QStringLiteral("L%1").arg(fallbackIndex + 1) : letters;
}

void PhosphorKioskBridge::updateAvailability()
{
    const bool next = !effectiveSocketPath().isEmpty();
    if (m_available == next) {
        return;
    }
    m_available = next;
    Q_EMIT availableChanged();
}

void PhosphorKioskBridge::attemptConnect()
{
    if (!m_started) {
        return;
    }
    const QString path = effectiveSocketPath();
    if (path.isEmpty() || m_client.state() != PhosphorIpc::IpcClient::State::Unconnected) {
        return;
    }
    if (!m_client.connectToServer(path)) {
        scheduleReconnect();
    }
}

void PhosphorKioskBridge::scheduleReconnect()
{
    if (!m_started || !m_available || m_reconnectTimer.isActive()) {
        return;
    }
    m_reconnectTimer.start(m_reconnectDelayMs);
    m_reconnectDelayMs = std::min(m_reconnectDelayMs * 2, MaxReconnectDelayMs);
}

void PhosphorKioskBridge::subscribeEvents()
{
    auto sub = [this](const QString& target, const QString& sig) {
        m_client.subscribe(target, sig, [target, sig](const PhosphorIpc::IpcReply& reply) {
            if (reply.isError()) {
                qCDebug(lcKioskBridge) << "Subscribe failed for" << target << sig << ":" << reply.errorCode;
            }
        });
    };
    sub(QStringLiteral("input"), QStringLiteral("layoutChanged"));
    sub(QStringLiteral("accessibility"), QStringLiteral("changed"));
}

void PhosphorKioskBridge::queryInputStatus()
{
    if (!m_connected) {
        return;
    }
    const QPointer<PhosphorKioskBridge> self(this);
    const quint64 gen = m_connectionGeneration;
    m_client.call(QStringLiteral("input"), QStringLiteral("status"), {},
                  [self, gen](const PhosphorIpc::IpcReply& reply) {
                      if (!self || self->m_connectionGeneration != gen || !self->m_connected) {
                          return;
                      }
                      if (!reply.isError() && reply.result.isObject()) {
                          self->applyInputStatus(reply.result.toObject().toVariantMap());
                      } else if (reply.isError()) {
                          qCDebug(lcKioskBridge) << "input.status failed:" << reply.errorCode << reply.errorMessage;
                      }
                  });
}

void PhosphorKioskBridge::queryAccessibilityStatus()
{
    if (!m_connected) {
        return;
    }
    const QPointer<PhosphorKioskBridge> self(this);
    const quint64 gen = m_connectionGeneration;
    m_client.call(
        QStringLiteral("accessibility"), QStringLiteral("status"), {}, [self, gen](const PhosphorIpc::IpcReply& reply) {
            if (!self || self->m_connectionGeneration != gen || !self->m_connected) {
                return;
            }
            if (!reply.isError() && reply.result.isObject()) {
                self->applyAccessibilityStatus(reply.result.toObject().toVariantMap());
            } else if (reply.isError()) {
                qCDebug(lcKioskBridge) << "accessibility.status failed:" << reply.errorCode << reply.errorMessage;
            }
        });
}

void PhosphorKioskBridge::applyInputStatus(const QVariantMap& status)
{
    const int layoutIndex = status.value(QStringLiteral("layoutIndex"), 0).toInt();
    QVariantList nextKeyboards;

    if (status.contains(QStringLiteral("layouts"))) {
        const QVariantList rawLayouts = status.value(QStringLiteral("layouts")).toList();
        int idx = 0;
        for (const QVariant& item : rawLayouts) {
            if (item.typeId() == QMetaType::QVariantMap) {
                QVariantMap m = item.toMap();
                const QString name = m.value(QStringLiteral("name")).toString();
                QString code = m.value(QStringLiteral("code")).toString();
                if (code.isEmpty()) {
                    code = deriveLayoutCode(name, idx);
                }
                nextKeyboards.append(QVariantMap{
                    {QStringLiteral("code"), code},
                    {QStringLiteral("name"), name.isEmpty() ? code : name},
                });
            } else {
                const QString name = item.toString();
                nextKeyboards.append(QVariantMap{
                    {QStringLiteral("code"), deriveLayoutCode(name, idx)},
                    {QStringLiteral("name"), name.isEmpty() ? QStringLiteral("Layout %1").arg(idx + 1) : name},
                });
            }
            ++idx;
        }
    } else {
        const int count = std::max(0, status.value(QStringLiteral("layoutCount"), 0).toInt());
        const QString activeName = status.value(QStringLiteral("layoutName")).toString();
        for (int i = 0; i < count; ++i) {
            QString name;
            if (i == layoutIndex && !activeName.isEmpty()) {
                name = activeName;
            } else if (i < m_keyboards.size()) {
                name = m_keyboards.at(i).toMap().value(QStringLiteral("name")).toString();
            }
            if (name.isEmpty()) {
                name = QStringLiteral("Layout %1").arg(i + 1);
            }
            nextKeyboards.append(QVariantMap{
                {QStringLiteral("code"), deriveLayoutCode(name, i)},
                {QStringLiteral("name"), name},
            });
        }
    }

    if (!nextKeyboards.isEmpty() && m_keyboards != nextKeyboards) {
        m_keyboards = std::move(nextKeyboards);
        Q_EMIT keyboardsChanged();
    }

    const int clampedIndex =
        m_keyboards.isEmpty() ? 0 : std::clamp(layoutIndex, 0, static_cast<int>(m_keyboards.size()) - 1);
    if (m_currentKeyboardIndex != clampedIndex) {
        m_currentKeyboardIndex = clampedIndex;
        Q_EMIT currentKeyboardIndexChanged();
    }
}

void PhosphorKioskBridge::applyAccessibilityStatus(const QVariantMap& status)
{
    const bool reduced = status.value(QStringLiteral("reducedMotion"), m_compositorReducedMotion).toBool();
    const bool imBound = status.value(QStringLiteral("inputMethodBound"), m_inputMethodBound).toBool();
    const bool imActive = status.value(QStringLiteral("inputMethodActive"), m_inputMethodActive).toBool();
    if (reduced != m_compositorReducedMotion || imBound != m_inputMethodBound || imActive != m_inputMethodActive) {
        m_compositorReducedMotion = reduced;
        m_inputMethodBound = imBound;
        m_inputMethodActive = imActive;
        Q_EMIT accessibilityStatusChanged();
    }
}

void PhosphorKioskBridge::handleEvent(qint64 /*subscriptionId*/, const QString& target, const QString& signalName,
                                      const QJsonArray& args)
{
    if (target == QLatin1String("input") && signalName == QLatin1String("layoutChanged")) {
        if (!args.isEmpty() && args.first().isObject()) {
            const QVariantMap layout = args.first().toObject().toVariantMap();
            const int idx = layout.value(QStringLiteral("index"), -1).toInt();
            const QString name = layout.value(QStringLiteral("name")).toString();
            if (idx < 0 || idx >= m_keyboards.size()) {
                queryInputStatus();
                return;
            }
            if (!name.isEmpty()) {
                QVariantMap entry = m_keyboards.at(idx).toMap();
                entry.insert(QStringLiteral("name"), name);
                entry.insert(QStringLiteral("code"), deriveLayoutCode(name, idx));
                if (m_keyboards.at(idx) != entry) {
                    m_keyboards[idx] = entry;
                    Q_EMIT keyboardsChanged();
                }
            }
            if (m_currentKeyboardIndex != idx) {
                m_currentKeyboardIndex = idx;
                Q_EMIT currentKeyboardIndexChanged();
            }
        } else {
            queryInputStatus();
        }
    } else if (target == QLatin1String("accessibility") && signalName == QLatin1String("changed")) {
        queryAccessibilityStatus();
    }
}

} // namespace LanthornApp
