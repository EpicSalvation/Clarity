// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * What a new user runs into first: opening a presentation by double-clicking
 * it, the sample songs, and hearing about updates.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Control/SingleInstance.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/SettingsManager.h"
#include "Core/SongLibrary.h"
#include "Core/UpdateChecker.h"
#include "Core/Version.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDialog>
#include <QJsonDocument>
#include <QJsonArray>
#include <QLocalServer>
#include <QMessageBox>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <future>

using namespace Clarity;
using namespace TestSupport;

namespace {

/// Answers message boxes and remembers them
class Answerer : public QObject {
public:
    explicit Answerer(const QString& buttonText)
    {
        connect(&m_timer, &QTimer::timeout, this, [this, buttonText] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box)
                return;
            seen << box->text();
            for (QAbstractButton* button : box->buttons())
                if (button->text().remove('&') == buttonText)
                    return button->click();
            box->reject();
        });
        m_timer.start(10);
    }
    QStringList seen;

private:
    QTimer m_timer;
};

QString samplesPath()
{
    return QCoreApplication::applicationDirPath() + "/config/Clarity/songs.json";
}

QString firstSlide(ControlWindow& window)
{
    Presentation* presentation = window.findChild<PresentationModel*>()->presentation();
    return presentation && presentation->slideCount() > 0 ? presentation->slideAt(0).text() : QString();
}

/// Does what a second Clarity does when it starts. That blocks until the first
/// one answers, so it needs a thread of its own here.
SingleInstance::Result startAgain(const QString& file, int timeoutMs = 5000)
{
    auto result = std::async(std::launch::async,
                             [=] { return SingleInstance::handOver(file, timeoutMs); });
    while (result.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
        QTest::qWait(10);
    QTest::qWait(50);
    return result.get();
}

} // namespace

class FirstUseTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        wipeStorage();
        QFile::remove(samplesPath());
        m_folder = std::make_unique<QTemporaryDir>();
        m_easter = save("Easter är här.cly", "Easter");
        m_sunday = save("sunday.cly", "Sunday");
    }
    void cleanupTestCase() { QFile::remove(samplesPath()); }

    // ---- Double-clicking a presentation ----------------------------------

    void fileFromTheCommandLine_data()
    {
        QTest::addColumn<QStringList>("arguments");
        QTest::addColumn<QString>("file");
        const QString path = QDir::temp().absoluteFilePath("a b.cly");
        QTest::newRow("none") << QStringList{"clarity"} << "";
        QTest::newRow("file") << QStringList{"clarity", path} << path;
        QTest::newRow("option") << QStringList{"clarity", "--control"} << "";
        QTest::newRow("both") << QStringList{"clarity", "--control", path} << path;
        QTest::newRow("relative") << QStringList{"clarity", "a.cly"}
                                  << QDir::current().absoluteFilePath("a.cly");
    }
    void fileFromTheCommandLine()
    {
        QFETCH(QStringList, arguments);
        QTEST(SingleInstance::fileToOpen(arguments), "file");
    }

    void notRunningYet()
    {
        QCOMPARE(startAgain(m_easter), SingleInstance::Result::NotRunning);
    }

    void openedInTheRunningClarity()
    {
        ControlWindow window;
        window.show();
        QCOMPARE(startAgain(m_easter), SingleInstance::Result::HandedOver);
        QCOMPARE(firstSlide(window), "Easter");
        QCOMPARE(startAgain(m_sunday), SingleInstance::Result::HandedOver);
        QCOMPARE(firstSlide(window), "Sunday");
    }

    void startedAgainWithoutAFile()
    {
        ControlWindow window;
        window.show();
        window.openFromOutside(m_easter);
        window.showMinimized();
        QCOMPARE(startAgain(QString()), SingleInstance::Result::HandedOver);
        QCOMPARE(firstSlide(window), "Easter");
        QVERIFY(!window.isMinimized());
    }

    void runningClarityHangs()
    {
        // Connecting works even then: the system accepts for it
        QLocalServer hanging;
        QLocalServer::removeServer(IpcServer::serverName);
        QVERIFY(hanging.listen(IpcServer::serverName));
        QCOMPARE(startAgain(m_easter, 300), SingleInstance::Result::NoAnswer);
    }

    void theOpenFileIsNotLoadedAgain()
    {
        ControlWindow window;
        window.show();
        window.openFromOutside(m_easter);
        window.findChild<PresentationModel*>()->updateSlide(0, Slide("Edited", Qt::blue, Qt::white));
        Answerer answerer("Discard");
        window.openFromOutside(m_easter);
        QTest::qWait(50);
        QCOMPARE(firstSlide(window), "Edited");
        QCOMPARE(answerer.seen, QStringList());
    }

    void unsavedChangesArentLost()
    {
        ControlWindow window;
        window.show();
        window.openFromOutside(m_easter);
        window.findChild<PresentationModel*>()->updateSlide(0, Slide("Edited", Qt::blue, Qt::white));
        QTest::qWait(20);
        Answerer answerer("Cancel");
        window.openFromOutside(m_sunday);
        QCOMPARE(answerer.seen.size(), 1);
        QCOMPARE(firstSlide(window), "Edited");
    }

    void askedDuringAService_data()
    {
        QTest::addColumn<QString>("answer");
        QTest::addColumn<QString>("shown");
        QTest::newRow("open") << "Open" << "Sunday";
        QTest::newRow("cancel") << "Cancel" << "Easter";
    }
    void askedDuringAService()
    {
        QFETCH(QString, answer);
        ControlWindow window;
        window.show();
        window.openFromOutside(m_easter);

        // An output display connects
        QLocalSocket display;
        display.connectToServer(IpcServer::serverName);
        display.write("{\"type\":\"connect\",\"clientType\":\"output\"}\n");
        QTest::qWait(150);

        Answerer answerer(answer);
        window.openFromOutside(m_sunday);
        QCOMPARE(answerer.seen.size(), 1);
        QVERIFY2(answerer.seen[0].contains("sunday.cly"), qPrintable(answerer.seen[0]));
        QTEST(firstSlide(window), "shown");
        display.write("{\"type\":\"closing\"}\n");
        QTest::qWait(20);
    }

    void waitsForAnOpenDialog()
    {
        ControlWindow window;
        window.show();
        QDialog dialog(&window);
        dialog.setModal(true);
        dialog.show();
        window.openFromOutside(m_easter);
        QTest::qWait(400);
        QCOMPARE(firstSlide(window), QString());
        dialog.close();
        QTRY_COMPARE(firstSlide(window), "Easter");
    }

    // ---- Sample songs ----------------------------------------------------

    void sampleSongsOnTheFirstStart()
    {
        installSamples();
        {
            ControlWindow window;
            auto* library = window.findChild<SongLibrary*>();
            QVERIFY(library->songCount() >= 3);
            for (const Song& song : library->allSongs())
                QVERIFY(library->removeSong(song.id()));
        }
        ControlWindow again;   // deleted ones don't come back
        QCOMPARE(again.findChild<SongLibrary*>()->songCount(), 0);
    }

    // Files of older versions only have the number of a song. On a new computer
    // they must report it as missing, not show a sample that has that number.
    void sampleSongsAreNotMistakenForOthers()
    {
        installSamples();
        ControlWindow window;
        auto* library = window.findChild<SongLibrary*>();
        QVERIFY(library->songCount() >= 3);
        const int id = library->addSong(Song());
        for (int old = 1; old <= 1000; ++old)
            QVERIFY(library->indexOf(old) < 0);
        QVERIFY(id > 1000);   // nor one that is added next
    }

    void existingLibraryIsLeftAlone_data()
    {
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<int>("songs");
        QTest::newRow("songs") << QByteArray(R"({"version":"1.0","nextId":2,"songs":[{"id":1,"title":"Mine"}]})") << 1;
        QTest::newRow("empty") << QByteArray(R"({"version":"1.0","nextId":1,"songs":[]})") << 0;
        QTest::newRow("damaged") << QByteArray("damaged") << 0;
    }
    void existingLibraryIsLeftAlone()
    {
        QFETCH(QByteArray, content);
        installSamples();
        QVERIFY(writeFile(configDir() + "/songs.json", content));
        ControlWindow window;
        QTEST(window.findChild<SongLibrary*>()->songCount(), "songs");
    }

    void sampleSongsAreComplete()
    {
        const QJsonArray songs = QJsonDocument::fromJson(readFile(CLARITY_SAMPLES)).object()["songs"].toArray();
        QVERIFY(songs.size() >= 3);
        for (const QJsonValue& value : songs) {
            const Song song = Song::fromJson(value.toObject());
            QVERIFY(!song.title().isEmpty() && !song.author().isEmpty());
            QCOMPARE(song.copyright(), "Public Domain");
            QVERIFY(song.sectionCount() >= 3);
            // Still under copyright, although an earlier list said otherwise
            QVERIFY(!song.title().contains("How Great Thou Art"));
        }
    }

    // ---- Updates ---------------------------------------------------------

    void betaUsersHearAboutBetas()
    {
        const bool runningBeta = QString(CLARITY_VERSION).contains('-');
        // Settings outlive a test run, and a stored choice hides the default
        QSettings(QCoreApplication::organizationName(), QCoreApplication::applicationName())
            .remove("Updates/IncludeBeta");
        SettingsManager settings;
        QCOMPARE(settings.includeBetaUpdates(), runningBeta);

        settings.setIncludeBetaUpdates(!runningBeta);   // their own choice counts
        QCOMPARE(SettingsManager().includeBetaUpdates(), !runningBeta);
    }

    void newerVersion_data()
    {
        QTest::addColumn<QString>("newer");
        QTest::addColumn<QString>("older");
        QTest::newRow("patch") << "0.1.10" << "0.1.9";
        QTest::newRow("release") << "0.1.2" << "0.1.2-beta.1.2";
        QTest::newRow("beta") << "0.1.2-beta.1.3" << "0.1.2-beta.1.2";
        QTest::newRow("tenth beta") << "0.1.2-beta.1.10" << "0.1.2-beta.1.9";
        QTest::newRow("more parts") << "0.1.2-beta.1.1" << "0.1.2-beta.1";
        QTest::newRow("rc") << "0.1.2-rc.1" << "0.1.2-beta.7";
    }
    void newerVersion()
    {
        QFETCH(QString, newer);
        QFETCH(QString, older);
        QCOMPARE(UpdateChecker::compareVersions(newer, older), 1);
        QCOMPARE(UpdateChecker::compareVersions(older, newer), -1);
        QCOMPARE(UpdateChecker::compareVersions(newer, newer), 0);
    }

private:
    QString save(const QString& name, const QString& text)
    {
        Presentation presentation(text);
        presentation.addSlide(Slide(text, Qt::blue, Qt::white));
        const QString path = m_folder->filePath(name);
        if (!writeFile(path, QJsonDocument(presentation.toJson()).toJson()))
            qFatal("Can't write %s", qPrintable(path));
        return path;
    }

    void installSamples() { QVERIFY(writeFile(samplesPath(), readFile(CLARITY_SAMPLES))); }

    std::unique_ptr<QTemporaryDir> m_folder;
    QString m_easter, m_sunday;
};

int main(int argc, char* argv[])
{
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QTemporaryDir runtimeDir;   // the IPC socket goes here, not where a real Clarity listens
    qputenv("XDG_RUNTIME_DIR", runtimeDir.path().toLocal8Bit());
    qputenv("TMPDIR", runtimeDir.path().toLocal8Bit());
    QApplication app(argc, argv);
    isolateStorage();
    {
        SettingsManager settings;
        settings.setHasCompletedMainTour(true);
        settings.setAutoCheckForUpdates(false);
        settings.setRemoteControlEnabled(false);
    }
    FirstUseTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "FirstUseTest.moc"
