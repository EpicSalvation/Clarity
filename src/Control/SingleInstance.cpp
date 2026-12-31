// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "SingleInstance.h"
#include "Core/IpcServer.h"

#include <QDeadlineTimer>
#include <QDebug>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>

namespace Clarity {

QString SingleInstance::fileToOpen(const QStringList& arguments)
{
    for (const QString& argument : arguments.mid(1)) {
        if (!argument.startsWith('-'))
            return QFileInfo(argument).absoluteFilePath();
    }
    return {};
}

SingleInstance::Result SingleInstance::handOver(const QString& filePath, int timeoutMs)
{
    QLocalSocket socket;
    socket.connectToServer(IpcServer::SERVER_NAME);
    // Fails at once if nobody listens, also after a crash left the socket file
    if (!socket.waitForConnected(1000))
        return Result::NotRunning;

    const QJsonObject request{{"type", "openFile"}, {"path", filePath}};
    socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');

    // Being connected proves little: the system accepts connections for a
    // program that hangs. So wait for its answer.
    const QDeadlineTimer deadline(timeoutMs);
    while (!deadline.hasExpired()) {
        if (!socket.waitForReadyRead(int(deadline.remainingTime()))) {
            if (socket.state() == QLocalSocket::UnconnectedState)
                return Result::NotRunning;   // it was just closing
            break;
        }
        while (socket.canReadLine()) {
            const QJsonObject answer = QJsonDocument::fromJson(socket.readLine()).object();
            if (answer["type"].toString() == "openFileAccepted")
                return Result::HandedOver;
        }
    }
    qWarning() << "Another Clarity is running but doesn't answer";
    return Result::NoAnswer;
}

} // namespace Clarity
