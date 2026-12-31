// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QObject>
#include <QLocalSocket>
#include <QJsonObject>
#include <QTimer>

namespace Clarity {

/**
 * @brief IPC Client for output and confidence displays
 *
 * Connects to the control application's IPC server.
 * Receives slide data and display commands.
 * Automatically reconnects when the server disconnects or crashes.
 */
class IpcClient : public QObject {
    Q_OBJECT

public:
    explicit IpcClient(const QString& clientType, QObject* parent = nullptr);
    ~IpcClient();

    void connectToServer();
    void disconnectFromServer();
    bool isConnected() const;
    QString clientType() const { return m_clientType; }

    void sendMessage(const QJsonObject& message);

signals:
    void connected();
    void disconnected();
    void messageReceived(const QJsonObject& message);
    void errorOccurred(const QString& error);

private slots:
    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void onError(QLocalSocket::LocalSocketError error);
    void attemptReconnect();
    void announceClosing();

private:
    void processMessage(const QByteArray& data);

    QLocalSocket* m_socket;
    QString m_clientType;
    QByteArray m_receiveBuffer;
    QTimer* m_reconnectTimer;

    static const QString SERVER_NAME;
    static const int RECONNECT_INTERVAL_MS = 2000;

    // Slide messages can embed base64 image data, so allow large messages,
    // but still bound memory against a runaway stream.
    static constexpr qsizetype MAX_RECEIVE_BUFFER_SIZE = 64 * 1024 * 1024;
};

} // namespace Clarity
