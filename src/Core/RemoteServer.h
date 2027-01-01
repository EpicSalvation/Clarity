// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include "Slide.h"
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QWebSocketServer>
#include <QWebSocket>
#include <QList>
#include <QHash>
#include <QImage>
#include <QSet>
#include <QTimer>
#include <QDateTime>

namespace Clarity {

/**
 * @brief HTTP and WebSocket server for remote control of presentations
 *
 * Provides a web interface accessible from mobile devices on the local network.
 * Supports real-time slide updates via WebSocket and navigation commands.
 */
class RemoteServer : public QObject {
    Q_OBJECT

public:
    explicit RemoteServer(quint16 port = 8080, QObject* parent = nullptr);
    ~RemoteServer();

    /**
     * @brief Start the server
     * @return true if started successfully
     */
    bool start();

    /**
     * @brief Stop the server
     */
    void stop();

    /**
     * @brief Check if server is running
     */
    bool isRunning() const;

    /**
     * @brief Get the server URL for display
     */
    QString serverUrl() const;

    /**
     * @brief The address for the QR code: includes the PIN, if one is required
     *
     * Scanning the code on the operator's screen then connects without typing.
     * Don't show this address where the congregation can see it.
     */
    QString connectUrl() const;

    /**
     * @brief Get the port number
     */
    quint16 port() const { return m_port; }

    /**
     * @brief Set the port number (must be stopped first)
     */
    void setPort(quint16 port);

    /**
     * @brief Configure PIN protection
     * @param enabled Whether PIN is required
     * @param pin The PIN (4-8 digits)
     */
    void setPin(bool enabled, const QString& pin);

    /// How long someone who entered too many wrong PINs has to wait
    void setPinLockout(int ms) { m_pinLockoutMs = ms; }

    /// How long a browser may keep a connection open without asking for a page
    void setHttpTimeout(int ms) { m_httpTimeoutMs = ms; }

    /// How often to check whether the phones are still there
    void setPingInterval(int ms) { m_pingIntervalMs = ms; }

    /**
     * @brief Check if PIN protection is enabled
     */
    bool pinEnabled() const { return m_pinEnabled; }

    /**
     * @brief Get number of connected clients
     */
    int connectedClientCount() const { return m_webSocketClients.size(); }

    /**
     * @brief Generate a QR code image for the server URL
     * @param moduleSize Size of each QR module in pixels
     * @param margin Quiet zone margin in modules
     * @return QImage containing the QR code
     */
    QImage qrCode(int moduleSize = 8, int margin = 4) const;

    /**
     * @brief Send slide update to all connected clients
     */
    void broadcastSlideUpdate(int currentIndex, int totalSlides,
                              const QString& currentText, const QString& nextText);

    /**
     * @brief Send connection status update
     */
    void broadcastStatus(bool outputConnected, bool confidenceConnected);

signals:
    /**
     * @brief Emitted when a client connects
     */
    void clientConnected();

    /**
     * @brief Emitted when a client disconnects
     */
    void clientDisconnected();

    /**
     * @brief Emitted when navigation is requested from remote
     * @param action "next", "prev", "first", "last", "goto:N", "clear", "black", "white"
     */
    void navigationRequested(const QString& action);

    /**
     * @brief Emitted when server starts or stops
     */
    void runningChanged(bool running);

private slots:
    void onHttpConnection();
    void onHttpReadyRead();
    void onHttpDisconnected();
    void onWebSocketConnection();
    void onWebSocketTextMessage(const QString& message);
    void onWebSocketDisconnected();

private:
    void handleHttpRequest(QTcpSocket* client, const QByteArray& request);
    QByteArray serveFile(const QString& path, const QString& contentType);
    QByteArray getIndexHtml();
    QByteArray getStyleCss();
    QByteArray getAppJs();
    QString getLocalIpAddress() const;

    /**
     * @brief Whether a client may receive slide content / issue commands
     */
    bool isAuthorized(QWebSocket* client) const;

    /**
     * @brief Build the current-state message sent to authorized clients
     */
    QJsonObject stateJson() const;

    /// Send to all clients that may see slides
    void sendToAuthorized(const QJsonObject& json);

    /// Drop clients that didn't answer the last ping, and ping the others
    void pingClients();

    quint16 m_port;
    QTcpServer* m_httpServer;
    QWebSocketServer* m_webSocketServer;
    QList<QWebSocket*> m_webSocketClients;
    QList<QWebSocket*> m_authenticatedClients;  // Clients that have entered correct PIN
    QSet<QWebSocket*> m_unansweredPings;        // Clients that have yet to answer a ping
    QTimer m_pingTimer;
    QList<QTcpSocket*> m_httpClients;
    QHash<QTcpSocket*, QByteArray> m_httpBuffers;  // Partial HTTP requests per client

    // PIN protection
    bool m_pinEnabled = false;
    QString m_pin;

    // PIN brute-force protection, tracked per peer address
    struct PinAttempts {
        int failures = 0;
        QDateTime lockedUntil;
    };
    QHash<QString, PinAttempts> m_pinAttempts;

    // Hard limits
    static constexpr int MAX_WS_CLIENTS = 16;
    static constexpr int MAX_HTTP_CLIENTS = 32;
    static constexpr int MAX_HTTP_REQUEST_SIZE = 8192;
    static constexpr int MAX_WS_MESSAGE_SIZE = 4096;   // they are commands and PINs
    static constexpr int MAX_PIN_FAILURES = 5;

    int m_pinLockoutMs = 60000;
    int m_httpTimeoutMs = 10000;
    int m_pingIntervalMs = 20000;

    // Current state for new clients
    int m_currentIndex = 0;
    int m_totalSlides = 0;
    QString m_currentText;
    QString m_nextText;
    bool m_outputConnected = false;
    bool m_confidenceConnected = false;
};

} // namespace Clarity
