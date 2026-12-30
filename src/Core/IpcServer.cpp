// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "IpcServer.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QDebug>

namespace Clarity {

const QString IpcServer::SERVER_NAME = QStringLiteral("clarity-ipc");

IpcServer::IpcServer(QObject* parent)
    : QObject(parent)
    , m_server(new QLocalServer(this))
{
    connect(m_server, &QLocalServer::newConnection, this, &IpcServer::onNewConnection);
}

IpcServer::~IpcServer()
{
    stop();
}

bool IpcServer::start()
{
    // Remove any existing server (in case of previous crash)
    QLocalServer::removeServer(SERVER_NAME);

    // Restrict the socket to the current user so other local accounts
    // cannot connect and inject slide/control messages.
    m_server->setSocketOptions(QLocalServer::UserAccessOption);

    if (!m_server->listen(SERVER_NAME)) {
        qCritical() << "IpcServer: Failed to start server:" << m_server->errorString();
        emit errorOccurred(m_server->errorString());
        return false;
    }

    qDebug() << "IpcServer: Server started, listening on" << SERVER_NAME;
    return true;
}

void IpcServer::stop()
{
    if (m_server->isListening()) {
        m_server->close();
        qDebug() << "IpcServer: Server stopped";
    }

    // Disconnect all clients
    for (QLocalSocket* client : m_clients.keys()) {
        // Stop listening first. This runs while the control window is being
        // destroyed, and reporting each disconnection to that half-gone window
        // could hang or crash the app as it closed.
        client->disconnect(this);
        client->disconnectFromServer();
        client->deleteLater();
    }
    m_clients.clear();
    m_receiveBuffers.clear();
    m_closingClients.clear();
}

bool IpcServer::isListening() const
{
    return m_server->isListening();
}

void IpcServer::sendToAll(const QJsonObject& message)
{
    QJsonDocument doc(message);
    QByteArray data = doc.toJson(QJsonDocument::Compact) + "\n";

    for (QLocalSocket* client : m_clients.keys())
        writeTo(client, data);
}

bool IpcServer::writeTo(QLocalSocket* client, const QByteArray& data)
{
    // Writing to a display that has just died reports the disconnection from
    // inside this call, and onClientDisconnected() then removes it from
    // m_clients. So callers must loop over a COPY of the client list (looping
    // over m_clients itself used to crash the control app), and any client in
    // that copy may already be gone when its turn comes.
    if (!m_clients.contains(client))
        return false;

    client->write(data);
    client->flush();
    return m_clients.contains(client);
}

void IpcServer::sendToClient(QLocalSocket* client, const QJsonObject& message)
{
    if (!client || !m_clients.contains(client)) {
        qWarning() << "IpcServer: Attempted to send to invalid client";
        return;
    }

    QJsonDocument doc(message);
    QByteArray data = doc.toJson(QJsonDocument::Compact) + "\n";

    writeTo(client, data);
}

bool IpcServer::sendToClientType(const QString& clientType, const QJsonObject& message)
{
    QJsonDocument doc(message);
    QByteArray data = doc.toJson(QJsonDocument::Compact) + "\n";

    bool sentToAny = false;
    for (QLocalSocket* client : m_clients.keys(clientType)) {
        if (writeTo(client, data))
            sentToAny = true;
    }
    return sentToAny;
}

bool IpcServer::hasClientType(const QString& clientType) const
{
    for (auto it = m_clients.constBegin(); it != m_clients.constEnd(); ++it) {
        if (it.value() == clientType) {
            return true;
        }
    }
    return false;
}

void IpcServer::onNewConnection()
{
    QLocalSocket* client = m_server->nextPendingConnection();
    if (!client) {
        return;
    }

    qDebug() << "IpcServer: New client connection";

    // Store client with unknown type initially
    m_clients.insert(client, QString());
    m_receiveBuffers.insert(client, QByteArray());

    connect(client, &QLocalSocket::readyRead, this, &IpcServer::onClientReadyRead);
    connect(client, &QLocalSocket::disconnected, this, &IpcServer::onClientDisconnected);

    emit clientConnected(client);
}

void IpcServer::onClientReadyRead()
{
    QLocalSocket* client = qobject_cast<QLocalSocket*>(sender());
    if (!client) {
        return;
    }

    // Work on our own copy. Handling a message can disconnect this client (see
    // writeTo()), which would delete the stored buffer while we use it.
    QByteArray buffer = m_receiveBuffers.take(client);
    buffer.append(client->readAll());

    // Guard against a runaway client streaming data with no message
    // delimiter, which would grow the buffer without bound.
    if (buffer.size() > MAX_RECEIVE_BUFFER_SIZE) {
        qWarning() << "IpcServer: Receive buffer limit exceeded for client"
                   << m_clients.value(client, "unknown") << "- disconnecting";
        client->disconnectFromServer();
        return;
    }

    // Process complete messages (newline-delimited)
    int newlineIndex;

    while ((newlineIndex = buffer.indexOf('\n')) != -1) {
        QByteArray message = buffer.left(newlineIndex);
        buffer.remove(0, newlineIndex + 1);

        if (!message.isEmpty()) {
            processMessage(client, message);
        }
    }

    // Keep the incomplete rest for next time, unless the client has gone
    if (m_clients.contains(client))
        m_receiveBuffers[client] = buffer;
}

void IpcServer::onClientDisconnected()
{
    QLocalSocket* client = qobject_cast<QLocalSocket*>(sender());
    if (!client) {
        return;
    }

    const QString clientType = m_clients.take(client);
    const bool expected = m_closingClients.remove(client);
    m_receiveBuffers.remove(client);
    qDebug() << "IpcServer: Client disconnected:" << clientType
             << (expected ? "(closed)" : "(lost)");

    // No type means it never identified itself, so it wasn't a display yet
    if (!expected && !clientType.isEmpty())
        emit clientLost(clientType);
    emit clientDisconnected(client);

    client->deleteLater();
}

void IpcServer::processMessage(QLocalSocket* client, const QByteArray& data)
{
    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        qWarning() << "IpcServer: JSON parse error:" << parseError.errorString();
        return;
    }

    if (!doc.isObject()) {
        qWarning() << "IpcServer: Received non-object JSON";
        return;
    }

    QJsonObject message = doc.object();

    // Handle client identification
    if (message["type"].toString() == "connect") {
        QString clientType = message["clientType"].toString();
        m_clients[client] = clientType;
        qDebug() << "IpcServer: Client identified as" << clientType;
    } else if (message["type"].toString() == "closing") {
        m_closingClients.insert(client);
    }

    emit messageReceived(client, message);
}

} // namespace Clarity
