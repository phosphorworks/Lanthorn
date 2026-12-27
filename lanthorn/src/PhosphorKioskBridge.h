// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <PhosphorIpc/IpcClient.h>

#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>

#include <optional>

namespace LanthornApp {

/// Optional IPC bridge to `phosphor --kiosk` over `PHOSPHOR_SOCKET`.
///
/// Queries keyboard layouts via `input.status`, switches groups via
/// `input.setLayoutGroup`, reads compositor accessibility status via
/// `accessibility.status`, and forwards toggles using the exact verbs of
/// Phosphor's `accessibility` IPC target (`setReducedMotion`, `setZoom`,
/// `setInvertColors`, `setGrayscale`). Stays inert when `PHOSPHOR_SOCKET` is
/// unset or unreachable.
class PhosphorKioskBridge final : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
    Q_PROPERTY(QVariantList keyboards READ keyboards NOTIFY keyboardsChanged)
    Q_PROPERTY(int currentKeyboardIndex READ currentKeyboardIndex NOTIFY currentKeyboardIndexChanged)
    Q_PROPERTY(bool compositorReducedMotion READ compositorReducedMotion NOTIFY accessibilityStatusChanged)
    Q_PROPERTY(bool inputMethodBound READ inputMethodBound NOTIFY accessibilityStatusChanged)
    Q_PROPERTY(bool inputMethodActive READ inputMethodActive NOTIFY accessibilityStatusChanged)

public:
    static constexpr int InitialReconnectDelayMs = 500;
    static constexpr int MaxReconnectDelayMs = 5000;

    explicit PhosphorKioskBridge(QObject* parent = nullptr);
    ~PhosphorKioskBridge() override;

    /// Overrides `PHOSPHOR_SOCKET` (empty disables, `std::nullopt` reads env).
    void setSocketPathOverride(std::optional<QString> path);
    [[nodiscard]] QString effectiveSocketPath() const;

    void start();
    void stop();

    [[nodiscard]] bool available() const noexcept
    {
        return m_available;
    }
    [[nodiscard]] bool connected() const noexcept
    {
        return m_connected;
    }
    [[nodiscard]] QVariantList keyboards() const
    {
        return m_keyboards;
    }
    [[nodiscard]] int currentKeyboardIndex() const noexcept
    {
        return m_currentKeyboardIndex;
    }
    [[nodiscard]] bool compositorReducedMotion() const noexcept
    {
        return m_compositorReducedMotion;
    }
    [[nodiscard]] bool inputMethodBound() const noexcept
    {
        return m_inputMethodBound;
    }
    [[nodiscard]] bool inputMethodActive() const noexcept
    {
        return m_inputMethodActive;
    }

    /// Calls `input.setLayoutGroup(group)` on Phosphor.
    Q_INVOKABLE void setLayoutGroup(int group);

    /// Calls `accessibility.setReducedMotion(enabled)` on Phosphor.
    Q_INVOKABLE void setReducedMotion(bool enabled);

    /// Calls `accessibility.setZoom(factor)` on Phosphor (1.0..16.0).
    Q_INVOKABLE void setZoom(double factor);

    /// Calls `accessibility.setInvertColors(enabled)` on Phosphor.
    Q_INVOKABLE void setInvertColors(bool enabled);

    /// Calls `accessibility.setGrayscale(enabled)` on Phosphor.
    Q_INVOKABLE void setGrayscale(bool enabled);

    /// Re-queries `input.status` and `accessibility.status` if connected.
    Q_INVOKABLE void refresh();

    /// Derives a short uppercase layout badge (e.g. "US", "DE", "FR") from an XKB layout name.
    [[nodiscard]] static QString deriveLayoutCode(const QString& layoutName, int fallbackIndex);

Q_SIGNALS:
    void availableChanged();
    void connectedChanged();
    void keyboardsChanged();
    void currentKeyboardIndexChanged();
    void accessibilityStatusChanged();

private:
    void updateAvailability();
    void attemptConnect();
    void scheduleReconnect();
    void subscribeEvents();
    void queryInputStatus();
    void queryAccessibilityStatus();
    void applyInputStatus(const QVariantMap& status);
    void applyAccessibilityStatus(const QVariantMap& status);
    void handleEvent(qint64 subscriptionId, const QString& target, const QString& signalName, const QJsonArray& args);

    PhosphorIpc::IpcClient m_client;
    QTimer m_reconnectTimer;
    std::optional<QString> m_socketOverride;
    quint64 m_connectionGeneration = 0;
    int m_reconnectDelayMs = InitialReconnectDelayMs;
    bool m_started = false;
    bool m_available = false;
    bool m_connected = false;

    QVariantList m_keyboards;
    int m_currentKeyboardIndex = 0;
    bool m_compositorReducedMotion = false;
    bool m_inputMethodBound = false;
    bool m_inputMethodActive = false;

    std::optional<bool> m_desiredReducedMotion;
};

} // namespace LanthornApp
