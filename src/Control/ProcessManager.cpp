// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "ProcessManager.h"
#include "Core/DisplayWindow.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QDebug>
#include <QTimer>

namespace Clarity {

ProcessManager::ProcessManager(QObject* parent)
    : QObject(parent)
    , m_settingsManager(nullptr)
    , m_ipcServer(nullptr)
{
}

ProcessManager::~ProcessManager()
{
    // Intentionally empty — detached processes survive controller shutdown.
    // Use quitAll() for intentional shutdown before destruction if desired.
}

void ProcessManager::setSettingsManager(SettingsManager* settingsManager)
{
    m_settingsManager = settingsManager;
}

void ProcessManager::setIpcServer(IpcServer* ipcServer)
{
    m_ipcServer = ipcServer;
}

bool ProcessManager::launchOutput(bool waitForOwnScreen)
{
    QStringList args{"--output", screenArgument("--screen", outputScreen())};
    if (waitForOwnScreen)
        args << "--wait-for-own-screen";
    return launch("output", args);
}

bool ProcessManager::launchConfidence(bool waitForOwnScreen)
{
    const int screen = m_settingsManager ? m_settingsManager->confidenceScreenIndex()
                                         : DisplayWindow::AUTOMATIC;
    // It is told about the output's screen so it can stay off it
    QStringList args{"--confidence", screenArgument("--screen", screen),
                     screenArgument("--output-screen", outputScreen())};
    if (waitForOwnScreen)
        args << "--wait-for-own-screen";
    return launch("confidence", args);
}

bool ProcessManager::launchNdi()
{
    return launch("ndi", {"--ndi"});
}

int ProcessManager::outputScreen() const
{
    return m_settingsManager ? m_settingsManager->outputScreenIndex()
                             : DisplayWindow::AUTOMATIC;
}

QString ProcessManager::screenArgument(const QString& option, int screen)
{
    // One argument with '=', because "automatic" is -1 and a separate "-1"
    // could be mistaken for an option
    return option + '=' + QString::number(screen);
}

bool ProcessManager::launch(const QString& clientType, const QStringList& args)
{
    // Don't launch a duplicate if one is already connected via IPC
    if (m_ipcServer && m_ipcServer->hasClientType(clientType)) {
        qDebug() << "ProcessManager:" << clientType << "already connected, skipping launch";
        return true;
    }
    // ...or is still starting up. Without this, pressing the shortcut again
    // because nothing has appeared yet starts a second one.
    if (m_starting.contains(clientType)) {
        qDebug() << "ProcessManager:" << clientType << "already starting, skipping launch";
        return true;
    }

    const QString execPath = getExecutablePath();
    if (execPath.isEmpty()) {
        qWarning() << "ProcessManager: Cannot determine executable path";
        emit launchFailed(clientType);
        return false;
    }

    qDebug() << "ProcessManager: Launching" << clientType << args;
    qint64 pid = 0;
    if (!QProcess::startDetached(execPath, args, QString(), &pid)) {
        qWarning() << "ProcessManager: Failed to start detached process for" << clientType;
        emit launchFailed(clientType);
        return false;
    }
    m_pids[clientType] = pid;
    qDebug() << "ProcessManager:" << clientType << "launched (detached, PID:" << pid << ")";

    // Starting the process proves little: it may die before it can show
    // anything, and detached processes don't report back. Only its IPC
    // connection shows that it works, so wait for that (see displayConnected()).
    QTimer* timeout = new QTimer(this);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, this, [this, clientType] {
        qWarning() << "ProcessManager:" << clientType << "didn't connect after launch";
        displayConnected(clientType);   // no longer "starting": allow another try
        emit launchFailed(clientType);
    });
    timeout->start(CONNECT_TIMEOUT_MS);
    m_starting.insert(clientType, timeout);
    emit startingChanged();
    return true;
}

void ProcessManager::displayConnected(const QString& clientType)
{
    if (QTimer* timeout = m_starting.take(clientType)) {
        timeout->stop();
        timeout->deleteLater();
        emit startingChanged();
    }
}

bool ProcessManager::restartAfterCrash(const QString& clientType, bool waitForOwnScreen)
{
    // Forget old restarts: two crashes an hour apart are not a crash loop
    QList<QDateTime>& restarts = m_restarts[clientType];
    const QDateTime now = QDateTime::currentDateTime();
    while (!restarts.isEmpty() && restarts.first().secsTo(now) > RESTART_WINDOW_S)
        restarts.removeFirst();

    if (restarts.size() >= MAX_RESTARTS) {
        qCritical() << "ProcessManager:" << clientType << "keeps crashing, giving up";
        restarts.clear();   // the operator can still launch it by hand
        return false;
    }
    restarts.append(now);

    if (clientType == "output")
        return launchOutput(waitForOwnScreen);
    if (clientType == "confidence")
        return launchConfidence(waitForOwnScreen);
    if (clientType == "ndi")
        return launchNdi();
    return false;
}

void ProcessManager::quitAll()
{
    if (!m_ipcServer) {
        qWarning() << "ProcessManager: No IPC server, cannot send quit messages";
        return;
    }

    QJsonObject message;
    message["type"] = "quit";

    QStringList types = {"output", "confidence", "ndi"};
    for (const QString& type : types) {
        if (m_ipcServer->hasClientType(type)) {
            m_ipcServer->sendToClientType(type, message);
            qDebug() << "ProcessManager: Sent quit to" << type;
        }
    }

    m_pids.clear();
}

void ProcessManager::quitByType(const QString& clientType)
{
    if (!m_ipcServer) {
        qWarning() << "ProcessManager: No IPC server, cannot send quit message";
        return;
    }

    QJsonObject message;
    message["type"] = "quit";

    if (m_ipcServer->sendToClientType(clientType, message)) {
        qDebug() << "ProcessManager: Sent quit to" << clientType;
    } else {
        qDebug() << "ProcessManager: No" << clientType << "client connected to quit";
    }

    m_pids.remove(clientType);
}

QString ProcessManager::getExecutablePath() const
{
    // Get the path to the current executable
    QString execPath = QCoreApplication::applicationFilePath();

    // Verify it exists
    QFileInfo fileInfo(execPath);
    if (!fileInfo.exists() || !fileInfo.isExecutable()) {
        qWarning() << "ProcessManager: Executable not found or not executable:" << execPath;
        return QString();
    }

    return execPath;
}

} // namespace Clarity
