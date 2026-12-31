// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Importing songs from files. Churches bring years of songs along from other
 * programs, and nobody proofreads hundreds of them: a mistake here is noticed
 * on the screen, during the service.
 */

#include "TestSupport.h"
#include "Core/SongLibrary.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace Clarity;
using namespace TestSupport;

namespace {

QString openLyrics(const QString& lyrics, const QString& titles = "<title>Song</title>")
{
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<song xmlns=\"http://openlyrics.info/namespace/2009/song\" version=\"0.8\">\n"
           "  <properties>\n"
           "    <titles>" + titles + "</titles>\n"
           "    <authors><author>John Newton</author><author>Someone Else</author></authors>\n"
           "    <copyright>Public Domain</copyright><ccliNo>22025</ccliNo>\n"
           "  </properties>\n"
           "  <lyrics>" + lyrics + "</lyrics>\n</song>\n";
}

/// "label: line|line", one per section
QStringList sections(const Song& song)
{
    QStringList list;
    for (const SongSection& section : song.sections())
        list << section.label + ": " + QString(section.text).replace('\n', '|');
    return list;
}

} // namespace

class SongImportTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_folder;

    Song import(const QString& name, const QByteArray& content)
    {
        const QString path = m_folder.filePath(name);
        if (!writeFile(path, content))
            qFatal("Can't write the test file");
        SongLibrary library;
        return library.importFromFile(path);
    }

private slots:
    // ---- OpenLyrics -------------------------------------------------------

    void openLyricsSong()
    {
        const Song song = Song::fromOpenLyrics(openLyrics(
            "<verse name=\"v1\"><lines>One</lines></verse>"
            "<verse name=\"c\"><lines>Two</lines></verse>"));
        QCOMPARE(song.title(), "Song");
        QCOMPARE(song.author(), "John Newton, Someone Else");
        QCOMPARE(song.copyright(), "Public Domain");
        QCOMPARE(song.ccliNumber(), "22025");
        QCOMPARE(sections(song), (QStringList{"Verse 1: One", "Chorus: Two"}));
    }

    // This is how the format marks the end of a line. It used to hang Clarity.
    void openLyricsLineBreaks()
    {
        const Song song = Song::fromOpenLyrics(openLyrics(
            "<verse name=\"v1\">\n    <lines>One<br/>\n      two<br/>three</lines>\n"
            "    <lines part=\"men\">four</lines>\n  </verse>"));
        QCOMPARE(sections(song), QStringList{"Verse 1: One|two|three|four"});
    }

    void openLyricsWithoutLineBreakTags()
    {
        const Song song = Song::fromOpenLyrics(openLyrics(
            "<verse name=\"v1\"><lines>\n      One\n      two\n    </lines></verse>"));
        QCOMPARE(sections(song), QStringList{"Verse 1: One|two"});
    }

    void openLyricsChordsAndComments()
    {
        const Song song = Song::fromOpenLyrics(openLyrics(
            "<verse name=\"v1\"><lines><comment>softly</comment>A<chord name=\"D\"/>mazing "
            "<tag name=\"red\">grace</tag><br/>how <chord root=\"G\">sweet</chord></lines></verse>"));
        QCOMPARE(sections(song), QStringList{"Verse 1: Amazing grace|how sweet"});
    }

    void openLyricsFirstTitleIsTheMainOne()
    {
        const Song song = Song::fromOpenLyrics(openLyrics(
            "<verse name=\"v1\"><lines>One</lines></verse>",
            "<title>Amazing Grace</title><title>New Britain</title>"));
        QCOMPARE(song.title(), "Amazing Grace");
    }

    void damagedOpenLyrics_data()
    {
        QTest::addColumn<QString>("xml");
        const QString good = openLyrics("<verse name=\"v1\"><lines>One</lines></verse>");
        QTest::newRow("cut off in a line") << good.left(good.indexOf("One") + 1);
        QTest::newRow("cut off in a verse") << good.left(good.indexOf("</verse>"));
        QTest::newRow("cut off between verses") << good.left(good.indexOf("</lyrics>"));
        QTest::newRow("wrong end tag") << QString(good).replace("</lines>", "</line>");
        QTest::newRow("empty") << QString();
    }
    void damagedOpenLyrics()
    {
        // Not half a song: nobody would notice until the rest is missing.
        // The dialogs report a song without title and lyrics as a failure.
        QFETCH(QString, xml);
        const Song song = Song::fromOpenLyrics(xml);
        QCOMPARE(song.title(), QString());
        QCOMPARE(sections(song), QStringList());
    }

    // ---- SongSelect text --------------------------------------------------

    void songSelectText_data()
    {
        QTest::addColumn<QString>("ccliLine");
        QTest::newRow("with a space") << "CCLI Song # 22025";
        QTest::newRow("without a space") << "CCLI Song #22025";
    }
    void songSelectText()
    {
        QFETCH(QString, ccliLine);
        const Song song = Song::fromPlainText(
            "Amazing Grace\n\nVerse 1\nOne\nTwo\n\nChorus\nThree\n\n\nJohn Newton\n" + ccliLine
            + "\n© 1779 Public Domain\nFor use solely with the SongSelect Terms of Use.\n"
              "CCLI License # 1234567\n", "file name");
        QCOMPARE(sections(song), (QStringList{"Verse 1: One|Two", "Chorus: Three"}));
        QCOMPARE(song.title(), "Amazing Grace");
        QCOMPARE(song.author(), "John Newton");
        QCOMPARE(song.ccliNumber(), "22025");
        QCOMPARE(song.copyright(), "© 1779 Public Domain");
    }

    void plainText()
    {
        const Song song = Song::fromPlainText("[Verse 1]\nOne\n\n[Bridge]\nTwo", "file name");
        QCOMPARE(song.title(), "file name");
        QCOMPARE(sections(song), (QStringList{"Verse 1: One", "Bridge: Two"}));
    }

    void plainTextWithoutSections()
    {
        QCOMPARE(sections(Song::fromPlainText("One\nTwo", "x")), QStringList{"Verse 1: One|Two"});
    }

    // ---- SongSelect USR ---------------------------------------------------

    void usr_data()
    {
        QTest::addColumn<QString>("header");
        QTest::addColumn<QString>("tab");
        QTest::newRow("number with A, written tabs") << "[S A22025]" << "/t";
        QTest::newRow("plain number, real tabs") << "[S 22025]" << "\t";
    }
    void usr()
    {
        QFETCH(QString, header);
        QFETCH(QString, tab);
        const Song song = Song::fromUsrFile(
            "[File]\nType=SongSelect Import File\nVersion=3.0\n" + header
            + "\nTitle=Amazing Grace\nAuthor=John Newton | Someone Else\n"
              "Copyright=1779 Public Domain\nThemes=Grace/tMercy\n"
              "Fields=Vers 1" + tab + "Chorus 1\nWords=One/ntwo" + tab + "Three\n");
        QCOMPARE(song.title(), "Amazing Grace");
        QCOMPARE(song.ccliNumber(), "22025");
        QCOMPARE(song.author(), "John Newton, Someone Else");
        QCOMPARE(sections(song), (QStringList{"Verse 1: One|two", "Chorus 1: Three"}));
    }

    // ---- Files ------------------------------------------------------------

    void formatIsRecognized()
    {
        const QByteArray xml = openLyrics("<verse name=\"v1\"><lines>One</lines></verse>").toUtf8();
        QCOMPARE(import("a.xml", xml).title(), "Song");
        QCOMPARE(import("wrong ending.txt", xml).title(), "Song");
        QCOMPARE(import("b.usr", "[File]\n[S 1]\nTitle=Usr\n").title(), "Usr");
        QCOMPARE(import("My Song.txt", "Verse 1\nOne").title(), "My Song");
        // The dot is not the start of the file type
        QCOMPARE(import("St. Anne.txt", "Verse 1\nOne").title(), "St. Anne");
    }

    void encodings_data()
    {
        QTest::addColumn<QByteArray>("content");
        const QString text = QString::fromUtf8("Verse 1\r\nGod’s für\r\nTwo");
        const auto encoded = [&text](QStringConverter::Encoding encoding) {
            QStringEncoder encoder(encoding, QStringConverter::Flag::WriteBom);
            return QByteArray(encoder(text));
        };
        QTest::newRow("UTF-8") << text.toUtf8();
        QTest::newRow("UTF-8 with a mark") << encoded(QStringConverter::Utf8);
        QTest::newRow("UTF-16") << encoded(QStringConverter::Utf16LE);
        QTest::newRow("old Windows") << QByteArray("Verse 1\r\nGod\x92s f\xfcr\r\nTwo");
        QTest::newRow("old Mac line ends") << text.toUtf8().replace("\r\n", "\r");
    }
    void encodings()
    {
        QFETCH(QByteArray, content);
        QCOMPARE(sections(import("song.txt", content)),
                 QStringList{QString::fromUtf8("Verse 1: God’s für|Two")});
    }

    void missingFile()
    {
        SongLibrary library;
        const Song song = library.importFromFile(m_folder.filePath("missing.xml"));
        QVERIFY(song.title().isEmpty());
        QCOMPARE(song.sectionCount(), 0);
    }
};

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    isolateStorage();
    SongImportTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "SongImportTest.moc"
