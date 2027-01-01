// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QJsonObject>
#include <QMap>
#include <QSet>

namespace Clarity {

/**
 * @brief IPC Server for the control application
 *
 * Listens for connections from output and confidence displays.
 * Routes messages to connected clients.
 */
class IpcServer : public QObject {
    Q_OBJECT

public:
    /// Where clients and a second Clarity find the control app. Only the tests
    /// change it, so that they don't talk to each other or to a real Clarity.
    static QString serverName;

    explicit IpcServer(QObject* parent = nullptr);
    ~IpcServer();

    bool start();
    void stop();
    bool isListening() const;

    // Send messages to clients
    void sendToAll(const QJsonObject& message);
    void sendToClient(QLocalSocket* client, const QJsonObject& message);

    /**
     * @brief Send a message to all clients of a specific type
     * @param clientType The type of client ("output" or "confidence")
     * @param message The message to send
     * @return true if at least one client received the message, false if no clients of this type are connected
     */
    bool sendToClientType(const QString& clientType, const QJsonObject& message);

    /**
     * @brief Check if any clients of a specific type are connected
     * @param clientType The type of client to check for
     * @return true if at least one client of this type is connected
     */
    bool hasClientType(const QString& clientType) const;

signals:
    void clientConnected(QLocalSocket* client);
    void clientDisconnected(QLocalSocket* client);

    /**
     * @brief A display vanished without saying goodbye: it crashed or was killed
     *
     * Emitted just before clientDisconnected(). Displays that exit normally send
     * a "closing" message first and don't cause this signal.
     */
    void clientLost(const QString& clientType);
    void messageReceived(QLocalSocket* client, const QJsonObject& message);
    void errorOccurred(const QString& error);

private slots:
    void onNewConnection();
    void onClientReadyRead();
    void onClientDisconnected();

private:
    bool writeTo(QLocalSocket* client, const QByteArray& data);
    void processMessage(QLocalSocket* client, const QByteArray& data);

    QLocalServer* m_server;
    QMap<QLocalSocket*, QString> m_clients; // Maps socket to client type
    QMap<QLocalSocket*, QByteArray> m_receiveBuffers; // Buffered data per client
    QSet<QLocalSocket*> m_closingClients; // Said they are about to exit

    // Slide messages can embed base64 image data, so allow large messages,
    // but still bound memory against a misbehaving client.
    static constexpr qsizetype MAX_RECEIVE_BUFFER_SIZE = 64 * 1024 * 1024;
};

} // namespace Clarity
