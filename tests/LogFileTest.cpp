// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/// The log files that show afterwards what went wrong during a service.

#include "TestSupport.h"

#include "Core/LogFile.h"
#include "Core/Version.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <memory>

using namespace Clarity;
using namespace TestSupport;

class LogFileTest : public QObject {
    Q_OBJECT

private:
    QStringList logs() const { return QDir(m_folder->path()).entryList(QDir::Files, QDir::Name); }
    QString content() const
    {
        QString all;
        for (const QString& name : logs())
            all += QString::fromUtf8(readFile(m_folder->filePath(name)));
        return all;
    }
    void addFile(const QString& name, qint64 size, int daysOld)
    {
        QFile file(m_folder->filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.resize(size));
        QVERIFY(file.setFileTime(QDateTime::currentDateTime().addDays(-daysOld),
                                 QFileDevice::FileModificationTime));
    }

    std::unique_ptr<QTemporaryDir> m_folder;

private slots:
    void init() { m_folder = std::make_unique<QTemporaryDir>(); }

    void messagesAreInTheFileAtOnce()
    {
        LogFile log("output", m_folder->path());
        qDebug() << "first" << 1;
        qWarning("Straße");
        // Read while the log is open: a crash gives no chance to write the rest
        const QString text = content();
        QVERIFY2(text.contains("DEBUG first 1\n"), qPrintable(text));
        QVERIFY(text.contains("WARNING Straße\n"));
        QVERIFY(text.contains(CLARITY_VERSION));
        QVERIFY(text.contains("output"));
        QCOMPARE(logs().size(), 1);
        QVERIFY(logs().first().contains("output"));
    }

    void tellsWhetherItEndedNormally()
    {
        {
            LogFile log("control", m_folder->path());
            QVERIFY(!content().contains("Ended normally"));
        }
        QVERIFY(content().trimmed().endsWith("Ended normally"));
        qDebug() << "afterwards";   // must not crash, nor go to the file
        QVERIFY(!content().contains("afterwards"));
    }

    void folderIsCreated()
    {
        const QString folder = m_folder->filePath("new/logs");
        LogFile log("control", folder);
        QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 1);
    }

    // Clarity must run without a log, e.g. when the disk is full
    void folderCannotBeUsed()
    {
        QVERIFY(writeFile(m_folder->filePath("file"), "x"));
        LogFile log("control", m_folder->filePath("file/logs"));
        qWarning() << "still works";
    }

    void threads()
    {
        LogFile log("control", m_folder->path());
        QList<QThread*> threads;
        for (int t = 0; t < 4; ++t) {
            threads << QThread::create([] {
                for (int i = 0; i < 500; ++i)
                    qDebug("whole line");
            });
            threads.last()->start();
        }
        for (QThread* thread : threads) {
            QVERIFY(thread->wait(20000));
            delete thread;
        }
        QCOMPARE(content().count(" DEBUG whole line\n"), 2000);
    }

    void oldFilesAreRemoved()
    {
        addFile("old_control.log", 10, 31);
        addFile("recent_control.log", 10, 29);
        addFile("old_notes.txt", 10, 99);   // not ours
        LogFile log("control", m_folder->path());
        QVERIFY(!logs().contains("old_control.log"));
        QVERIFY(logs().contains("recent_control.log"));
        QVERIFY(logs().contains("old_notes.txt"));
    }

    void allFilesTogetherStaySmall()
    {
        const qint64 third = LogFile::MAX_TOTAL_SIZE / 3;
        addFile("a.log", third, 1);
        addFile("b.log", third, 3);   // the oldest, whatever its name
        addFile("c.log", third, 2);
        addFile("d.log", third, 0);
        LogFile log("control", m_folder->path());
        QVERIFY(!logs().contains("b.log"));
        QVERIFY(logs().contains("a.log"));
        QVERIFY(logs().contains("c.log"));
        QVERIFY(logs().contains("d.log"));
    }

    // An output display can run for weeks, or log the same error constantly
    void endlessLogDoesNotGrowForever()
    {
        LogFile log("output", m_folder->path());
        const QByteArray line(10000, 'x');
        for (qint64 written = 0; written < LogFile::MAX_FILE_SIZE * 5 / 2; written += line.size())
            qWarning("%s", line.constData());
        qWarning("the end");
        QCOMPARE(logs().size(), 3);
        for (const QString& name : logs())
            QVERIFY(QFileInfo(m_folder->filePath(name)).size() < LogFile::MAX_FILE_SIZE + 20000);
        QVERIFY(content().trimmed().endsWith("the end"));   // names are in order
    }
};

QTEST_GUILESS_MAIN(LogFileTest)
#include "LogFileTest.moc"
