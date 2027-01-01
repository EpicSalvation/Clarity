// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * What counts as a use of a song in the CCLI report.
 *
 * Churches report these numbers for licensing. A use is a song that the
 * congregation could read, once per service.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Core/IpcClient.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/SettingsManager.h"
#include "Core/SongItem.h"
#include "Core/SongLibrary.h"
#include "Core/SongUsageTracker.h"

#include <QApplication>
#include <QTemporaryDir>
#include <QTest>
#include <QSignalSpy>
#include <QTimer>

#include <memory>

using namespace Clarity;
using namespace TestSupport;

namespace {

/// A control window with two songs, each with one verse. The first is live.
class Church {
public:
    Church()
    {
        library = window.findChild<SongLibrary*>();
        if (library->songCount() == 0) {
            for (const char* title : {"First", "Second"}) {
                Song song;
                song.setTitle(title);
                song.addSection({"verse", "Verse 1", title});
                library->addSong(song);
            }
            library->saveLibrary();
        }
        first = library->allSongs()[0].id();
        second = library->allSongs()[1].id();

        // One "second" on screen passes in a few milliseconds
        if (auto* clock = window.findChild<QTimer*>("songUsageTimer"))
            clock->setInterval(TICK_MS);

        window.show();
        press("newPresentation");
        model = window.findChild<PresentationModel*>();
        model->insertItem(1, new SongItem(first, library));
        model->insertItem(2, new SongItem(second, library));
        model->presentation()->removeItem(0);
    }

    void connect(const QString& type)
    {
        display = std::make_unique<IpcClient>(type);
        display->connectToServer();
        QTest::qWait(150);
    }
    void setVisible(bool visible)
    {
        sendAndWait(*display, window, {{"type", "screenStatus"}, {"clientType", "output"},
                                       {"available", true}, {"visible", visible}});
        QTest::qWait(30);
    }
    void press(const char* slot)
    {
        QVERIFY(QMetaObject::invokeMethod(&window, slot, Qt::DirectConnection));
    }
    void show(int songId)
    {
        QVERIFY(QMetaObject::invokeMethod(&window, songId == first ? "gotoFirstSlide" : "gotoLastSlide",
                                          Qt::DirectConnection));
    }
    /// Long enough for a song to count (10 ticks). Waits for the clock to tick rather than
    /// for some time to pass: on a busy Mac it ticks much slower than it should.
    void sing()
    {
        QSignalSpy ticks(window.findChild<QTimer*>("songUsageTimer"), &QTimer::timeout);
        QTRY_VERIFY_WITH_TIMEOUT(ticks.count() >= 15, 20000);
    }
    int uses(int id) const { return library->getSong(id).usageCount(); }

    /// As if everything so far had happened earlier
    void makeEarlier(int id, int minutes)
    {
        Song song = library->getSong(id);
        QList<SongUsage> history = song.usageHistory();
        for (SongUsage& usage : history)
            usage.dateTime = usage.dateTime.addSecs(-60 * minutes);
        library->removeSong(id);
        song.setUsageHistory(history);
        // The file is what a restarted Clarity goes by
        library->addSong(song);
        library->saveLibrary();
    }

    static constexpr int TICK_MS = 5;
    ControlWindow window;
    SongLibrary* library;
    PresentationModel* model;
    std::unique_ptr<IpcClient> display;
    int first, second;
};

} // namespace

class SongUsageTest : public QObject {
    Q_OBJECT

private slots:
    void init() { wipeStorage(); }

    void preparingWithoutADisplayDoesNotCount()
    {
        Church church;
        church.show(church.second);
        church.sing();
        church.show(church.first);
        church.sing();
        QCOMPARE(church.uses(church.first), 0);
        QCOMPARE(church.uses(church.second), 0);
    }

    void shownSongCountsOnce_data()
    {
        QTest::addColumn<QString>("display");
        QTest::addColumn<int>("uses");
        QTest::newRow("output") << "output" << 1;
        QTest::newRow("livestream") << "ndi" << 1;
        QTest::newRow("only the stage sees it") << "confidence" << 0;
    }
    void shownSongCountsOnce()
    {
        QFETCH(QString, display);
        QFETCH(int, uses);
        Church church;
        church.connect(display);
        church.show(church.first);
        church.sing();
        church.show(church.second);
        church.sing();
        church.show(church.first);   // sung again at the end
        church.sing();
        QCOMPARE(church.uses(church.first), uses);
        QCOMPARE(church.uses(church.second), uses);
    }

    // The operator never clicked: the song was live before the output opened
    void songThatWasAlreadyLiveCounts()
    {
        Church church;
        church.show(church.second);
        church.connect("output");
        church.sing();
        QCOMPARE(church.uses(church.second), 1);
    }

    void hiddenLyricsDoNotCount_data()
    {
        QTest::addColumn<QByteArray>("slot");
        QTest::newRow("black") << QByteArray("blackScreen");
        QTest::newRow("white") << QByteArray("whiteScreen");
        QTest::newRow("no text") << QByteArray("clearText");
        QTest::newRow("hidden output") << QByteArray();
    }
    void hiddenLyricsDoNotCount()
    {
        QFETCH(QByteArray, slot);
        Church church;
        church.connect("output");
        const int before = church.uses(church.second);
        church.show(church.second);
        if (slot.isEmpty())
            church.setVisible(false);
        else
            church.press(slot);
        church.sing();
        QCOMPARE(church.uses(church.second), before);

        if (slot.isEmpty())
            church.setVisible(true);
        else
            church.press(slot);
        church.sing();
        QCOMPARE(church.uses(church.second), before + 1);
    }

    void passingThroughDoesNotCount()
    {
        Church church;
        church.connect("output");
        if (auto* clock = church.window.findChild<QTimer*>("songUsageTimer"))
            clock->setInterval(100);   // 10 "seconds" take a second now
        for (int i = 0; i < 4; ++i) {
            church.show(church.second);
            QTest::qWait(150);
            church.show(church.first);
            QTest::qWait(150);
        }
        QCOMPARE(church.uses(church.second), 0);
    }

    void restartDuringTheServiceDoesNotCountAgain()
    {
        for (int start = 0; start < 2; ++start) {
            Church church;
            church.connect("output");
            church.show(church.second);
            church.sing();
            QCOMPARE(church.uses(church.second), 1);
        }
    }

    void secondServiceCountsAgain_data()
    {
        QTest::addColumn<int>("minutes");
        QTest::addColumn<int>("uses");
        QTest::newRow("same service") << 40 << 1;
        QTest::newRow("next service") << 90 << 2;
        QTest::newRow("clock was wrong") << -5000 << 2;
    }
    void secondServiceCountsAgain()
    {
        QFETCH(int, minutes);
        {
            Church church;
            church.connect("output");
            church.show(church.second);
            church.sing();
            church.makeEarlier(church.second, minutes);
        }
        Church church;
        church.connect("output");
        church.show(church.second);
        church.sing();
        QTEST(church.uses(church.second), "uses");
    }

    // Clarity stays open between the services
    void twoServicesWithoutARestart()
    {
        SongUsageTracker tracker;
        QDateTime now(QDate(2026, 12, 27), QTime(9, 0));
        const auto show = [&](int song, int seconds) {
            int uses = 0;
            for (int i = 0; i < seconds; ++i, now = now.addSecs(1))
                uses += tracker.update(song, {}, now);
            return uses;
        };
        QCOMPARE(show(1, 300), 1);
        QCOMPARE(show(2, 300), 1);
        QCOMPARE(show(0, 2400), 0);
        QCOMPARE(show(1, 300), 0);   // reprise at the end
        now = now.addSecs(5400);
        QCOMPARE(show(1, 300), 1);   // next service
        QCOMPARE(show(2, 9), 0);
        QCOMPARE(show(0, 5), 0);     // a short blackout in the middle of a song
        QCOMPARE(show(2, 1), 1);     // doesn't start its ten seconds again
    }

    void turnedOff()
    {
        Church church;
        church.window.findChild<SettingsManager*>()->setUsageTrackingEnabled(false);
        church.connect("output");
        church.show(church.second);
        church.sing();
        church.window.findChild<SettingsManager*>()->setUsageTrackingEnabled(true);
        QCOMPARE(church.uses(church.second), 0);
    }

    // Counting is no change to the presentation: it used to ask "save
    // changes?" afterwards, and rebuild the song's slides while it was live
    void countingDoesNotTouchThePresentation()
    {
        Song song;
        song.setTitle("Song");
        song.addSection({"verse", "Verse 1", "text"});
        SongLibrary library;
        const int id = library.addSong(song);
        SongItem item(id, &library);
        int changes = 0;
        QObject::connect(&item, &PresentationItem::itemChanged, [&] { ++changes; });
        library.recordUsage(id, "Sunday");
        QCOMPARE(library.getSong(id).usageCount(), 1);
        QCOMPARE(changes, 0);
    }

    // "Update existing" of the batch import brings a song without any history
    void replacingASongKeepsItsUses()
    {
        Song song;
        song.setTitle("Song");
        SongLibrary library;
        const int id = library.addSong(song);
        library.recordUsage(id, "Sunday");
        library.updateSong(id, song);
        QCOMPARE(library.getSong(id).usageCount(), 1);
        QVERIFY(library.getSong(id).lastUsed().isValid());
    }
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
        settings.setShowCopyrightSlide(false);   // so that the last slide is a song
        settings.setUsageTrackingEnabled(true);
    }
    SongUsageTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "SongUsageTest.moc"
