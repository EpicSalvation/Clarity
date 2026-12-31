// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "LogFile.h"
#include "Core/Version.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QMutex>
#include <QStandardPaths>
#include <QSysInfo>

namespace Clarity {

namespace {
// Qt's message handler is a plain function, so it needs a global to find the file
LogFile* s_current = nullptr;
QMutex s_mutex;   // messages come from several threads

QString typeName(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:    return "DEBUG";
    case QtInfoMsg:     return "INFO";
    case QtWarningMsg:  return "WARNING";
    case QtCriticalMsg: return "ERROR";
    case QtFatalMsg:    return "FATAL";
    }
    return {};
}
}

LogFile::LogFile(const QString& mode, const QString& folder)
    : m_mode(mode)
    , m_folder(folder)
{
    // Clarity must also run where no log can be written
    if (!QDir().mkpath(m_folder))
        qWarning() << "No log file, because this folder can't be created:" << m_folder;
    else
        startFile();

    const QMutexLocker lock(&s_mutex);
    s_current = this;
    m_previousHandler = qInstallMessageHandler(handleMessage);
}

LogFile::~LogFile()
{
    qInstallMessageHandler(m_previousHandler);
    const QMutexLocker lock(&s_mutex);   // another thread may still be writing
    s_current = nullptr;
    write("Ended normally");
}

QString LogFile::defaultFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/logs";
}

void LogFile::startFile()
{
    m_file.close();
    removeOldFiles();

    // Milliseconds, so that sorting by name is sorting by time
    m_file.setFileName(QString("%1/%2_%3_%4.log")
                           .arg(m_folder, QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss-zzz"),
                                m_mode, QString::number(QCoreApplication::applicationPid())));
    // Unbuffered: what a crash leaves in a buffer is lost
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Unbuffered)) {
        qWarning() << "No log file:" << m_file.fileName() << m_file.errorString();
        return;
    }
    write(QString("Clarity %1, %2, Qt %3, %4 (%5), %6")
              .arg(CLARITY_VERSION, m_mode, qVersion(), QSysInfo::prettyProductName(),
                   QSysInfo::currentCpuArchitecture(), QDate::currentDate().toString(Qt::ISODate)));
}

void LogFile::removeOldFiles() const
{
    // By the time of the last message, not by name: an output that has been
    // running for weeks has an old name
    const QFileInfoList files = QDir(m_folder).entryInfoList({"*.log"}, QDir::Files, QDir::Time);
    const QDateTime oldest = QDateTime::currentDateTime().addDays(-MAX_AGE_DAYS);
    qint64 total = 0;
    for (const QFileInfo& file : files) {   // newest first
        total += file.size();
        // Failing is no problem: another try is made at the next start
        if (total > MAX_TOTAL_SIZE || file.lastModified() < oldest)
            QFile::remove(file.filePath());
    }
}

void LogFile::write(const QString& text)
{
    if (!m_file.isOpen())
        return;
    // In one piece. A failure (disk full) can't be reported anywhere.
    m_file.write((QTime::currentTime().toString("HH:mm:ss.zzz ") + text + '\n').toUtf8());
}

void LogFile::handleMessage(QtMsgType type, const QMessageLogContext& context,
                            const QString& message)
{
    // Writing the log can itself cause a message, which would wait forever for
    // the lock that its own thread holds. Such a message only goes to the console.
    thread_local bool t_writing = false;
    if (t_writing) {
        fprintf(stderr, "%s\n", qPrintable(message));
        return;
    }
    t_writing = true;
    QtMessageHandler previous = nullptr;
    {
        const QMutexLocker lock(&s_mutex);
        if (s_current) {
            previous = s_current->m_previousHandler;
            s_current->write(typeName(type) + ' ' + message);
            if (s_current->m_file.isOpen() && s_current->m_file.size() > MAX_FILE_SIZE)
                s_current->startFile();
        }
    }
    t_writing = false;
    if (previous)
        previous(type, context, message);
}

} // namespace Clarity
