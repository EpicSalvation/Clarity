// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Saving a service and opening it again: later, or on another computer.
 *
 * A "computer" here is a control window with its own, freshly wiped storage.
 * The .cly files live elsewhere, as if carried over on a USB stick. All
 * computers have the same folder names, as they do in reality when they were
 * set up with the same user name, so a path from one can exist on the other
 * and hold something else.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Control/StartupWidget.h"
#include "Core/BibleDatabase.h"
#include "Core/BibleImporter.h"
#include "Core/IpcClient.h"
#include "Core/MediaLibrary.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/ScriptureItem.h"
#include "Core/SettingsManager.h"
#include "Core/SlideGroupItem.h"
#include "Core/SongItem.h"
#include "Core/SongLibrary.h"

#include <QAbstractButton>
#include <QApplication>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMessageBox>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <memory>

using namespace Clarity;
using namespace TestSupport;

namespace {

Song makeSong(const QString& title, const QStringList& verses, const QString& ccli = {})
{
    Song song;
    song.setTitle(title);
    song.setAuthor("Author");
    song.setCcliNumber(ccli);
    for (int i = 0; i < verses.size(); ++i)
        song.addSection({"verse", QString("Verse %1").arg(i + 1), verses[i]});
    return song;
}

/// What can be read on a slide, wherever the text is stored
QString textOf(const Slide& slide)
{
    QStringList text{slide.text()};
    for (const TextZone& zone : slide.textZones())
        text << zone.text;
    text.removeAll(QString());
    return text.join(" / ");
}

class Computer {
public:
    Computer() : window(std::make_unique<ControlWindow>())
    {
        QMetaObject::invokeMethod(window.get(), "newPresentation", Qt::DirectConnection);
        library = window->findChild<SongLibrary*>();
        media = window->findChild<MediaLibrary*>();
        bible = window->findChild<BibleDatabase*>();
        model = window->findChild<PresentationModel*>();
    }

    PresentationItem* add(PresentationItem* item)
    {
        model->insertItem(presentation()->itemCount(), item);
        return item;
    }
    Presentation* presentation() const { return model->presentation(); }
    PresentationItem* last() const { return presentation()->itemAt(presentation()->itemCount() - 1); }

    /// The last item's slides
    QStringList slides() const
    {
        QStringList result;
        for (const Slide& slide : last()->cachedSlides())
            result << textOf(slide);
        return result;
    }

    void save(const QString& path)
    {
        QFile::remove(path);   // or the dialog asks whether to replace it
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            dialog->findChild<QLineEdit*>("fileNameEdit")->setText(path);
            QMetaObject::invokeMethod(dialog, "accept");
        });
        timer.start(10);
        QMetaObject::invokeMethod(window.get(), "saveAsPresentation", Qt::DirectConnection);
        QVERIFY(QFile::exists(path));
    }

    /// Returns the text of all message boxes, each answered with @p button
    QStringList open(const QString& path, const QString& button = "Not Now")
    {
        QStringList seen;
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, [&] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box)
                return;
            seen << box->text() + '\n' + box->informativeText();
            for (QAbstractButton* choice : box->buttons()) {
                if (choice->text().remove('&') == button)
                    return choice->click();
            }
            box->done(QMessageBox::Ok);
        });
        timer.start(10);
        emit window->findChild<StartupWidget*>()->openRecentRequested(path);
        QTest::qWait(30);
        return seen;
    }

    std::unique_ptr<ControlWindow> window;
    SongLibrary* library;
    MediaLibrary* media;
    BibleDatabase* bible;
    PresentationModel* model;
};

void importTranslation(BibleDatabase* bible, const QString& code, const QString& text)
{
    TranslationInfo info;
    info.code = code;
    info.name = code;
    ImportedVerse verse;
    verse.book = "John";
    verse.chapter = 3;
    verse.verse = 16;
    verse.text = text;
    QVERIFY(bible->importTranslation(info, {verse}));
}

/// Removes a field from every item, to imitate files saved by older versions
void removeFromItems(const QString& path, const QStringList& keys)
{
    QJsonObject root = QJsonDocument::fromJson(readFile(path)).object();
    QJsonArray items = root["items"].toArray();
    for (int i = 0; i < items.size(); ++i) {
        QJsonObject item = items[i].toObject();
        for (const QString& key : keys)
            item.remove(key);
        items[i] = item;
    }
    root["items"] = items;
    QVERIFY(writeFile(path, QJsonDocument(root).toJson()));
}

} // namespace

class SavedServiceTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        newComputer();
        m_usb = std::make_unique<QTemporaryDir>();
        m_path = m_usb->filePath("service.cly");
    }

    // ---- Songs -----------------------------------------------------------

    void songMissingOnTheOtherComputer()
    {
        saveSong(makeSong("Grace", {"grace one", "grace two"}));

        Computer other;
        other.library->addSong(makeSong("Wrong", {"wrong"}));
        const QStringList questions = other.open(m_path);
        QCOMPARE(other.slides(), QStringList({"Grace", "grace one", "grace two"}));
        QCOMPARE(other.last()->displayName(), "Grace");
        QCOMPARE(questions.size(), 1);
        QVERIFY2(questions[0].contains("Grace"), qPrintable(questions[0]));
        QCOMPARE(other.library->songCount(), 1);   // "Not Now"

        // Still complete after being saved here
        other.save(m_path);
        other.open(m_path);
        QCOMPARE(other.slides(), QStringList({"Grace", "grace one", "grace two"}));
    }

    void addingTheMissingSong()
    {
        saveSong(makeSong("Grace", {"grace one"}, "123"), 2);   // twice in the service

        Computer other;
        other.library->addSong(makeSong("Wrong", {"wrong"}));
        other.open(m_path, "Add to Library");
        QCOMPARE(other.library->songCount(), 2);
        const Song added = other.library->findByCcliNumber("123").value(0);
        QCOMPARE(added.title(), "Grace");
        QVERIFY(readFile(configDir() + "/songs.json").contains("grace one"));

        // From now on it is an ordinary song: edits in the library show
        Song edited = added;
        edited.setSections({{"verse", "Verse 1", "corrected"}});
        other.library->updateSong(added.id(), edited);
        QCOMPARE(other.slides(), QStringList({"Grace", "corrected"}));
        QCOMPARE(other.open(m_path), QStringList());
        QCOMPARE(other.slides(), QStringList({"Grace", "corrected"}));
    }

    void sameSongUnderAnotherNumber()
    {
        saveSong(makeSong("Grace", {"grace one"}));

        Computer other;
        other.library->addSong(makeSong("Wrong", {"wrong"}));
        const int id = other.library->addSong(makeSong("Grace", {"grace one"}));
        QCOMPARE(other.open(m_path), QStringList());
        QCOMPARE(other.slides(), QStringList({"Grace", "grace one"}));
        QCOMPARE(qobject_cast<SongItem*>(other.last())->songId(), id);
    }

    void anotherVersionOfTheSong()
    {
        saveSong(makeSong("Grace", {"grace one"}, "123"));

        // Show what was prepared, but count its use for the song they have
        Computer other;
        const int id = other.library->addSong(makeSong("Grace (short)", {"different"}, "123"));
        QCOMPARE(other.open(m_path), QStringList());
        QCOMPARE(other.slides(), QStringList({"Grace", "grace one"}));
        IpcClient display("output");   // only what the congregation sees counts
        display.connectToServer();
        other.window->findChild<QTimer*>("songUsageTimer")->setInterval(5);   // not a second
        QVERIFY(QMetaObject::invokeMethod(other.window.get(), "gotoLastSlide"));
        QTRY_COMPARE(other.library->getSong(id).usageCount(), 1);
    }

    void libraryEditsStillReachSavedServices()
    {
        Computer computer;
        const int id = computer.library->addSong(makeSong("Grace", {"grace one", "typo"}));
        computer.add(new SongItem(id, computer.library));
        computer.save(m_path);
        computer.library->updateSong(id, makeSong("Amazing Grace", {"grace one", "fixed"}));
        computer.library->saveLibrary();
        computer.window.reset();

        Computer later;
        QCOMPARE(later.open(m_path), QStringList());
        QCOMPARE(later.slides(), QStringList({"Amazing Grace", "grace one", "fixed"}));
    }

    void songCorrectedOnTheOtherComputer_data()
    {
        QTest::addColumn<bool>("correctedHere");
        QTest::newRow("before saving, there") << false;
        QTest::newRow("later, here") << true;
    }
    void songCorrectedOnTheOtherComputer()
    {
        // Both have the song, as after "Add to Library". The newer lyrics win.
        QFETCH(bool, correctedHere);
        saveSong(makeSong("Grace", {"typo"}, "123"));
        const QByteArray first = readFile(m_path);
        {
            Computer other;
            other.open(m_path, "Add to Library");
        }
        const QByteArray otherLibrary = readFile(configDir() + "/songs.json");
        newComputer();
        {
            Computer computer;
            QVERIFY(writeFile(m_path, first));
            computer.open(m_path, "Add to Library");
            const int id = computer.library->findByCcliNumber("123").value(0).id();
            computer.library->updateSong(id, makeSong("Grace", {"corrected"}, "123"));
            computer.save(m_path);
        }
        newComputer();
        QVERIFY(writeFile(configDir() + "/songs.json", otherLibrary));
        Computer other;
        if (correctedHere) {
            QTest::qWait(5);
            const int id = other.library->findByCcliNumber("123").value(0).id();
            other.library->updateSong(id, makeSong("Grace", {"corrected here"}, "123"));
        }
        QCOMPARE(other.open(m_path), QStringList());
        QCOMPARE(other.slides(), QStringList({"Grace", correctedHere ? "corrected here" : "corrected"}));
    }

    void librarySongLostSections()
    {
        Computer computer;
        const int id = computer.library->addSong(makeSong("Grace", {"one", "two", "three"}));
        auto* item = new SongItem(id, computer.library);
        computer.add(item);
        item->moveSongSection(2, 0);
        computer.save(m_path);
        computer.library->updateSong(id, makeSong("Grace", {"one", "two"}));
        computer.open(m_path);
        QCOMPARE(computer.slides(), QStringList({"Grace", "one", "two"}));
    }

    void deletedSong()
    {
        Computer computer;
        const int id = computer.library->addSong(makeSong("Grace", {"grace one"}));
        computer.add(new SongItem(id, computer.library));
        computer.save(m_path);
        computer.library->removeSong(id);
        QCOMPARE(computer.slides(), QStringList({"Grace", "grace one"}));
        computer.open(m_path);
        QCOMPARE(computer.slides(), QStringList({"Grace", "grace one"}));
    }

    void songsOfOlderFiles()
    {
        saveSong(makeSong("Grace", {"grace one"}));
        removeFromItems(m_path, {"song"});
        Computer same;
        same.library->addSong(makeSong("Grace", {"grace one"}));
        QCOMPARE(same.open(m_path), QStringList());
        QCOMPARE(same.slides(), QStringList({"Grace", "grace one"}));
    }

    void unknownSongOfAnOlderFile()
    {
        saveSong(makeSong("Grace", {"grace one"}));
        removeFromItems(m_path, {"song"});
        Computer other;
        const QStringList warnings = other.open(m_path);
        QCOMPARE(warnings.size(), 1);
        QVERIFY2(warnings[0].contains("1 song"), qPrintable(warnings[0]));
    }

    void songsOfOlderLibraries()
    {
        // Their songs have no identity yet. It must be the same at every start.
        QVERIFY(writeFile(configDir() + "/songs.json", R"({"version":"1.0","nextId":2,"songs":[
            {"id":1,"title":"Grace","sections":[{"type":"verse","label":"Verse 1","text":"typo"}]}]})"));
        {
            Computer computer;
            computer.add(new SongItem(1, computer.library));
            computer.save(m_path);
        }
        {
            Computer computer;
            computer.library->updateSong(1, makeSong("Grace", {"fixed"}));
            computer.library->saveLibrary();
        }
        Computer later;
        QCOMPARE(later.open(m_path), QStringList());
        QCOMPARE(later.slides(), QStringList({"Grace", "fixed"}));
    }

    // ---- Scripture -------------------------------------------------------

    void scriptureKeepsItsTranslation()
    {
        Computer computer;
        importTranslation(computer.bible, "TST", "test translation");
        computer.add(new ScriptureItem("John 3:16", "TST", computer.bible));
        computer.bible->setDefaultTranslation("KJV");   // as after inserting something else
        computer.save(m_path);
        computer.window.reset();

        Computer later;
        QCOMPARE(later.open(m_path), QStringList());
        QCOMPARE(later.slides().size(), 2);
        QVERIFY2(later.slides()[1].contains("test translation"), qPrintable(later.slides()[1]));
        QVERIFY2(later.slides()[1].contains("(TST)"), qPrintable(later.slides()[1]));
    }

    void twoTranslationsInOneService()
    {
        Computer computer;
        importTranslation(computer.bible, "TST", "test translation");
        computer.bible->setDefaultTranslation("TST");
        computer.add(new ScriptureItem("John 3:16", "KJV", computer.bible));
        QVERIFY(computer.slides()[1].contains("For God so loved"));
        computer.add(new ScriptureItem("John 3:16", "TST", computer.bible));
        QVERIFY(computer.slides()[1].contains("test translation"));
    }

    void translationMissingOnTheOtherComputer()
    {
        saveScripture();
        Computer other;
        QCOMPARE(other.open(m_path), QStringList());
        QVERIFY2(other.slides()[1].contains("test translation"), qPrintable(other.slides()[1]));
        other.save(m_path);
        other.open(m_path);
        QVERIFY(other.slides()[1].contains("test translation"));
    }

    void scriptureOfOlderFiles()
    {
        // The verses aren't in the file. Say so, rather than show another
        // translation under this one's name.
        saveScripture();
        removeFromItems(m_path, {"verses"});
        Computer other;
        const QStringList warnings = other.open(m_path);
        QCOMPARE(warnings.size(), 1);
        QVERIFY2(warnings[0].contains("John 3:16") && warnings[0].contains("TST"),
                 qPrintable(warnings[0]));
        QVERIFY(!other.slides().join("").contains("For God so loved"));

        importTranslation(other.bible, "TST", "test translation");
        QCOMPARE(other.open(m_path), QStringList());
        QVERIFY(other.slides()[1].contains("test translation"));
    }

    void changedReferenceShowsNewVerses()
    {
        Computer computer;
        auto* item = new ScriptureItem("John 3:16", "KJV", computer.bible);
        computer.add(item);
        computer.save(m_path);
        computer.open(m_path);
        item = qobject_cast<ScriptureItem*>(computer.last());
        item->setReference("John 3:17");
        QVERIFY2(!computer.slides().join("").contains("For God so loved"),
                 qPrintable(computer.slides().join("|")));
    }

    // ---- Videos ----------------------------------------------------------

    void videoFoundInTheOtherMediaLibrary()
    {
        saveVideo();
        Computer other;
        // The same path exists here, with another video in it
        const QString wrong = other.media->addVideo(videoFile("bg.mp4", "another video"));
        const QString right = other.media->addVideo(videoFile("renamed.mp4", "the video"));
        QCOMPARE(other.open(m_path), QStringList());
        QVERIFY(wrong != right);
        QCOMPARE(videosOf(other), QStringList({right, right}));
    }

    void videoFoundNextToTheFile_data()
    {
        QTest::addColumn<QString>("place");
        QTest::addColumn<bool>("older");
        QTest::newRow("same folder") << "bg.mp4" << false;
        QTest::newRow("same folder, older file") << "bg.mp4" << true;
        QTest::newRow("subfolder of the same name") << "videos/bg.mp4" << false;
    }
    void videoFoundNextToTheFile()
    {
        QFETCH(QString, place);
        QFETCH(bool, older);
        saveVideo();
        if (older) {
            QJsonObject root = QJsonDocument::fromJson(readFile(m_path)).object();
            root.remove("videos");
            QVERIFY(writeFile(m_path, QJsonDocument(root).toJson()));
        }
        QVERIFY(writeFile(m_usb->filePath(place), "the video"));
        Computer other;
        QCOMPARE(other.open(m_path), QStringList());
        QCOMPARE(videosOf(other), QStringList({m_usb->filePath(place), m_usb->filePath(place)}));
    }

    void videoWithAWindowsPath()
    {
        const QString path = saveVideo();
        QByteArray json = readFile(m_path);
        json.replace(path.toUtf8(), R"(C:\\Users\\Church\\bg.mp4)");
        QVERIFY(json.contains("Church"));
        QVERIFY(writeFile(m_path, json));
        QVERIFY(writeFile(m_usb->filePath("bg.mp4"), "the video"));
        Computer other;
        QCOMPARE(other.open(m_path), QStringList());
        QCOMPARE(videosOf(other).value(0), m_usb->filePath("bg.mp4"));
    }

    void missingVideo()
    {
        saveVideo();
        {
            Computer other;
            const QStringList warnings = other.open(m_path);
            QCOMPARE(warnings.size(), 1);   // one box, although two slides use it
            QCOMPARE(warnings[0].count("bg.mp4"), 1);
            other.save(m_path);   // must not forget which video it was
        }
        wipeStorage();
        Computer third;
        const QString right = third.media->addVideo(videoFile("renamed.mp4", "the video"));
        QCOMPARE(third.open(m_path), QStringList());
        QCOMPARE(videosOf(third), QStringList({right, right}));
    }

    void videoOnTheSameComputer()
    {
        Computer computer;
        const QString path = addVideoItems(computer);
        computer.save(m_path);
        QCOMPARE(computer.open(m_path), QStringList());
        QCOMPARE(videosOf(computer), QStringList({path, path}));
    }

private:
    /// Save a service on computer A, then "leave" that computer
    void saveSong(const Song& song, int times = 1)
    {
        {
            Computer computer;
            const int id = computer.library->addSong(song);
            for (int i = 0; i < times; ++i)
                computer.add(new SongItem(id, computer.library));
            computer.save(m_path);
        }
        newComputer();
    }

    void saveScripture()
    {
        {
            Computer computer;
            importTranslation(computer.bible, "TST", "test translation");
            computer.add(new ScriptureItem("John 3:16", "TST", computer.bible));
            computer.save(m_path);
        }
        newComputer();
    }

    /// Returns where the video was on computer A
    QString saveVideo()
    {
        QString path;
        {
            Computer computer;
            path = addVideoItems(computer);
            computer.save(m_path);
        }
        newComputer();
        return path;
    }

    /// A new computer; the USB stick stays
    void newComputer()
    {
        wipeStorage();
        QVERIFY(QDir().mkpath(appDataDir() + "/data"));
        QVERIFY(QFile::copy(CLARITY_STOCK_BIBLE, appDataDir() + "/data/bible.db"));
        QFile(appDataDir() + "/data/bible.db").setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    }

    QString videoFile(const QString& name, const QByteArray& content)
    {
        const QString path = m_downloads.filePath(name);
        if (!writeFile(path, content))
            qFatal("Can't write the test video");
        return path;
    }

    /// One video on a slide, and the same as the style of an item
    QString addVideoItems(Computer& computer)
    {
        const QString path = computer.media->addVideo(videoFile("bg.mp4", "the video"));
        Slide slide("on video", Qt::black, Qt::white);
        slide.setBackgroundType(Slide::Video);
        slide.setBackgroundVideoPath(path);
        computer.add(new SlideGroupItem("Slides", {slide}));
        auto* scripture = new ScriptureItem("John 3:16", "KJV", computer.bible);
        scripture->setItemStyle(SlideStyle::fromSlide(slide));
        computer.add(scripture);
        return path;
    }

    static QStringList videosOf(const Computer& computer)
    {
        QStringList paths;
        for (int i = 1; i < computer.presentation()->itemCount(); ++i)
            paths << computer.presentation()->itemAt(i)->cachedSlides().value(0).backgroundVideoPath();
        return paths;
    }

    std::unique_ptr<QTemporaryDir> m_usb;
    QTemporaryDir m_downloads;
    QString m_path;
};

int main(int argc, char* argv[])
{
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QTemporaryDir runtimeDir;   // the IPC socket goes here, not where a real Clarity listens
    qputenv("XDG_RUNTIME_DIR", runtimeDir.path().toLocal8Bit());
    qputenv("TMPDIR", runtimeDir.path().toLocal8Bit());
    QApplication app(argc, argv);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);   // so that save() can fill it in
    isolateStorage();
    {
        SettingsManager settings;
        settings.setHasCompletedMainTour(true);
        settings.setAutoCheckForUpdates(false);
        settings.setRemoteControlEnabled(false);
        settings.setShowCopyrightSlide(false);
        settings.setUsageTrackingEnabled(true);
    }
    SavedServiceTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "SavedServiceTest.moc"
