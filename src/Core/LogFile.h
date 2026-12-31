// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QFile>
#include <QString>

namespace Clarity {

/**
 * Writes everything reported with qDebug(), qWarning() and so on to a file.
 *
 * WHY THIS EXISTS: on Windows, Clarity has no console, so these messages went
 * nowhere. When something failed during a service, nobody could find out why.
 *
 * HOW IT WORKS: create one at the start of main(). Each process has a file of
 * its own, named after the time, its mode and its process ID, so the control
 * app and the displays never write to the same one. Every message is written at
 * once, because after a crash it would be too late. For the same reason, a file
 * without "Ended normally" at its end is from a process that crashed or was
 * killed.
 *
 * People send these files to others for help. Don't log what is on slides
 * (prayer requests, for example), nor passwords, PINs or API keys.
 */
class LogFile {
public:
    static constexpr qint64 MAX_FILE_SIZE = 2 * 1000 * 1000;     ///< Then the next one is started
    static constexpr qint64 MAX_TOTAL_SIZE = 50 * 1000 * 1000;   ///< Then the oldest are removed
    static constexpr int MAX_AGE_DAYS = 30;

    /// @param mode What the process does, e.g. "output"
    explicit LogFile(const QString& mode, const QString& folder = defaultFolder());
    ~LogFile();
    LogFile(const LogFile&) = delete;
    LogFile& operator=(const LogFile&) = delete;

    /// Needs the application and organization name to be set
    static QString defaultFolder();

private:
    static void handleMessage(QtMsgType type, const QMessageLogContext& context,
                              const QString& message);
    void startFile();
    void removeOldFiles() const;
    void write(const QString& text);

    QString m_mode;
    QString m_folder;
    QFile m_file;   ///< Not open if there can't be a log
    QtMessageHandler m_previousHandler = nullptr;   ///< Prints to the console, if there is one
};

} // namespace Clarity
