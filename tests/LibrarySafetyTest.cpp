// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Regression tests for "one damaged byte in songs.json wiped the library".
 *
 * The libraries used to treat a file they could not read as an empty library,
 * then write that empty library back over the file.
 */

#include "TestSupport.h"

#include "Core/MediaLibrary.h"
#include "Core/SlideGroupLibrary.h"
#include "Core/SongLibrary.h"
#include "Core/ThemeManager.h"

#include <QImage>
#include <QTemporaryDir>
#include <QTest>

using namespace Clarity;
using namespace TestSupport;

class LibrarySafetyTest : public QObject {
    Q_OBJECT

private:
    /// Each library, plus the most ordinary thing a user does that saves it.
    static void useLibrary(const QString& kind)
    {
        if (kind == "songs") {
            SongLibrary library;   // saves itself when destroyed
            library.loadLibrary();
        } else if (kind == "groups") {
            SlideGroupLibrary library;   // saves itself when destroyed
            library.loadLibrary();
        } else if (kind == "themes") {
            ThemeManager manager;   // loads itself when created
            manager.addTheme(Theme("New theme", ""));
            manager.saveCustomThemes();
        } else {
            QTemporaryDir source;
            const QString picture = source.filePath("picture.png");
            QImage image(4, 4, QImage::Format_RGB32);
            image.fill(Qt::red);
            QVERIFY(image.save(picture));
            MediaLibrary library;   // loads itself when created
            library.addImage(picture);
        }
    }

    static void addLibraries()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QString>("path");
        QTest::newRow("songs") << "songs" << configDir() + "/songs.json";
        QTest::newRow("slide groups") << "groups" << configDir() + "/slidegroups.json";
        QTest::newRow("themes") << "themes" << configDir() + "/themes.json";
        QTest::newRow("media") << "media" << appDataDir() + "/MediaLibrary/index.json";
    }

private slots:
    void initTestCase() { isolateStorage(); }
    void init() { wipeStorage(); }

    void damagedFileIsPreserved_data() { addLibraries(); }
    void damagedFileIsPreserved()
    {
        QFETCH(QString, kind);
        QFETCH(QString, path);
        const QByteArray damaged = "{\"version\":\"1.0\",\"songs\":[{\"title\":\"Amazing \x01 Gr";
        QVERIFY(writeFile(path, damaged));

        useLibrary(kind);

        QVERIFY2(contentSurvivesIn(QFileInfo(path).path(), damaged),
                 "the damaged file's contents are gone");
    }

    // Parses as JSON but isn't a library: just as unusable, so just as precious.
    void unrecognizedJsonIsPreserved_data() { addLibraries(); }
    void unrecognizedJsonIsPreserved()
    {
        QFETCH(QString, kind);
        QFETCH(QString, path);
        const QByteArray unrecognized = "{\"something\":\"else\"}";
        QVERIFY(writeFile(path, unrecognized));

        useLibrary(kind);

        QVERIFY2(contentSurvivesIn(QFileInfo(path).path(), unrecognized),
                 "the unrecognized file's contents are gone");
    }

    // A file locked by antivirus or with broken permissions may be perfectly
    // healthy, so it must be left exactly where it is.
    void unreadableFileIsLeftAlone_data() { addLibraries(); }
    void unreadableFileIsLeftAlone()
    {
        QFETCH(QString, kind);
        QFETCH(QString, path);
        const QByteArray healthy = "{\"version\":\"1.0\",\"songs\":[],\"groups\":[],\"themes\":[],\"items\":[]}";
        QVERIFY(writeFile(path, healthy));
        // Writable but not readable: the state in which a save would succeed
        QFile::setPermissions(path, QFileDevice::WriteOwner);
        if (QFile(path).open(QIODevice::ReadOnly))
            QSKIP("This user can read files without read permission (root or Windows)");

        useLibrary(kind);

        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
        QCOMPARE(readFile(path), healthy);
    }

    // The destructor saves; it must not do so for a library nobody loaded.
    void libraryThatWasNeverLoadedIsNotOverwritten()
    {
        const QByteArray original = "{\"version\":\"1.0\",\"nextId\":9,\"songs\":[]}";
        const QString path = configDir() + "/songs.json";
        QVERIFY(writeFile(path, original));

        { SongLibrary library; }

        QCOMPARE(readFile(path), original);
    }

    // Guards against over-correcting: after a damaged file has been set aside
    // the user must still be able to build a new library that persists.
    void newSongsAreSavedAfterDamage()
    {
        QVERIFY(writeFile(configDir() + "/songs.json", "not json"));
        {
            SongLibrary library;
            library.loadLibrary();
            library.addSong(Song::fromPlainText("Verse 1\nHello", "Hello"));
            QVERIFY(library.saveLibrary());
        }

        SongLibrary reopened;
        QVERIFY(reopened.loadLibrary());
        QCOMPARE(reopened.songCount(), 1);
    }
};

QTEST_MAIN(LibrarySafetyTest)
#include "LibrarySafetyTest.moc"
