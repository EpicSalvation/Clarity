// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include "Core/IpcServer.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QJsonObject>
#include <QTest>
#include <QString>

/**
 * Helpers shared by the data-safety tests.
 *
 * WHY: every class under test picks its own storage path from QStandardPaths.
 * Running the tests on a machine that also runs Clarity for real must never
 * touch that person's songs or settings, so everything is redirected first.
 */
namespace TestSupport {

/// Redirect all storage away from the real user profile. Call before creating
/// any Clarity object.
/// Settings start out empty, because those of the previous test program are
/// still there. A process started by a test keeps them: they are its parent's.
inline void isolateStorage(bool keepSettings = false)
{
    // QStandardPaths now returns throwaway ".qttest"-style locations.
    QStandardPaths::setTestModeEnabled(true);

    // QSettings ignores test mode (on Windows it is the registry), but
    // SettingsManager keys on these names, so a different name isolates it too.
    // Each test program has its own, which lets them run at the same time.
    const QString program = QFileInfo(QCoreApplication::applicationFilePath()).completeBaseName();
    QCoreApplication::setOrganizationName("ClarityTests");
    QCoreApplication::setApplicationName(program);
    Clarity::IpcServer::serverName = "clarity-ipc-" + program;
    if (!keepSettings)
        QSettings(QCoreApplication::organizationName(), QCoreApplication::applicationName()).clear();
}

/// Sends @p message and waits until the control window has handled it. A fixed
/// wait is too short when the computer is busy.
template <typename Client>
void sendAndWait(Client& client, const QObject& window, const QJsonObject& message)
{
    auto* server = window.findChild<Clarity::IpcServer*>();
    bool handled = false;
    const auto connection = QObject::connect(server, &Clarity::IpcServer::messageReceived, server,
        [&](QLocalSocket*, const QJsonObject& received) { handled |= received == message; });
    client.sendMessage(message);
    const bool inTime = QTest::qWaitFor([&] { return handled; });
    QObject::disconnect(connection);
    QVERIFY2(inTime, "The control window didn't receive the message");
}

/// Folder holding songs.json, slidegroups.json and themes.json.
inline QString configDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + "/Clarity";
}

/// Folder holding the media library, the user's bible.db and recovery files.
inline QString appDataDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

/// Start each test from a clean profile.
inline void wipeStorage()
{
    // Refuse to delete anything unless the redirect above is really active.
    if (!QStandardPaths::isTestModeEnabled())
        qFatal("wipeStorage() called without isolateStorage()");
    QDir(configDir()).removeRecursively();
    QDir(appDataDir()).removeRecursively();
    QDir().mkpath(configDir());
    QDir().mkpath(appDataDir());
}

inline bool writeFile(const QString& path, const QByteArray& data)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

inline QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/// True if any file in @p dir still holds exactly @p data. The tests use this
/// rather than a specific backup name: what matters is that the bytes survive.
inline bool contentSurvivesIn(const QString& dir, const QByteArray& data)
{
    const QFileInfoList files = QDir(dir).entryInfoList(QDir::Files | QDir::Hidden);
    for (const QFileInfo& info : files) {
        if (readFile(info.filePath()) == data)
            return true;
    }
    return false;
}

} // namespace TestSupport
