// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Importing Bible translations. A verse with a footnote in it, or one that is
 * missing, is found by nobody until it is on the screen.
 */

#include "TestSupport.h"
#include "Core/BibleDatabase.h"
#include "Core/BibleImporter.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace Clarity;
using namespace TestSupport;

namespace {

const QString RED = "<span class=\"jesus\">";

QByteArray osis(const QByteArray& content)
{
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<osis><osisText osisIDWork=\"tst\">"
           "<header><work osisWork=\"tst\"><title>Test Bible</title><language>en</language>"
           "<rights>Public Domain</rights></work></header>" + content + "</osisText></osis>";
}
QByteArray usx(const QByteArray& content)
{
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<usx version=\"3.0\">" + content + "</usx>";
}
QByteArray usfx(const QByteArray& content)
{
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<usfx>" + content + "</usfx>";
}
QByteArray zefania(const QByteArray& content)
{
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<XMLBIBLE><INFORMATION><title>Test Bible</title>"
           "<identifier>tst</identifier><language>en</language><rights>Public Domain</rights>"
           "</INFORMATION>" + content + "</XMLBIBLE>";
}
const QByteArray TSV_HEADER = "orig_book_index\torig_chapter\torig_verse\torig_subverse\ttext\n";

} // namespace

class BibleImporterTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_folder;

    ImportResult import(const QString& name, const QByteArray& content)
    {
        const QString path = m_folder.filePath(name);
        if (!writeFile(path, content))
            qFatal("Can't write the test file");
        const auto importer = BibleImporterFactory::createForFile(path);
        if (!importer) {
            ImportResult result;
            result.error = "not recognized";
            return result;
        }
        return importer->import(path);
    }

    /// "Genesis 1:1 In the beginning", one per verse
    static QStringList list(const ImportResult& result)
    {
        QStringList verses;
        for (const ImportedVerse& verse : result.verses)
            verses << QString("%1 %2:%3 ").arg(verse.book).arg(verse.chapter).arg(verse.verse) + verse.text;
        return verses;
    }

    /// The same content in every format. Chapter and book change on the way.
    static QStringList expectedVerses()
    {
        return {"Genesis 1:1 In the beginning", "Genesis 1:2 And the earth", "Genesis 2:1 Thus the heavens",
                QString::fromUtf8("1 John 4:19 We love – him")};
    }

private slots:
    void everyFormat_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<QString>("format");
        QTest::newRow("OSIS") << "a.xml" << osis(
            "<div type=\"book\" osisID=\"Gen\"><chapter osisID=\"Gen.1\">"
            "<verse osisID=\"Gen.1.1\">In the\n  beginning</verse><verse osisID=\"Gen.1.2\">And the earth</verse></chapter>"
            "<chapter osisID=\"Gen.2\"><verse osisID=\"Gen.2.1\">Thus the heavens</verse></chapter></div>"
            "<div type=\"book\" osisID=\"1John\"><chapter osisID=\"1John.4\">"
            "<verse osisID=\"1John.4.19\">We love – him</verse></chapter></div>") << "OSIS";
        QTest::newRow("OSIS with milestones") << "b.xml" << osis(
            "<div type=\"book\" osisID=\"Gen\"><chapter sID=\"Gen.1\" osisID=\"Gen.1\"/><p>"
            "<verse sID=\"Gen.1.1\" osisID=\"Gen.1.1\"/>In the\n  beginning<verse eID=\"Gen.1.1\"/>\n"
            "<verse sID=\"Gen.1.2\" osisID=\"Gen.1.2\"/>And the</p><p>earth<verse eID=\"Gen.1.2\"/></p><chapter eID=\"Gen.1\"/>"
            "<title>Not a verse</title>"
            "<verse sID=\"Gen.2.1\" osisID=\"Gen.2.1\"/>Thus the heavens<verse eID=\"Gen.2.1\"/></div>"
            "<div type=\"book\" osisID=\"1John\"><verse sID=\"1John.4.19\" osisID=\"1John.4.19\"/>We love – him"
            "<verse eID=\"1John.4.19\"/></div>") << "OSIS";
        QTest::newRow("USFM") << "c.usfm" << QByteArray(
            "\\id GEN Test\r\n\\h Genesis\r\n\\mt1 Genesis\r\n\\c 1\r\n\\s The Creation\r\n\\p\r\n\\v 1 In the\r\nbeginning\r\n"
            "\\v 2 And the\r\n\\q1 earth\r\n\\c 2\r\n\\p\r\n\\v 1 Thus the heavens\r\n"
            "\\id 1JN Test\r\n\\c 4\r\n\\p \\v 19 We love – him\r\n") << "USFM";
        QTest::newRow("USX 3") << "d.usx" << usx(
            "<book code=\"GEN\" style=\"id\">Test</book><chapter number=\"1\" style=\"c\" sid=\"GEN 1\"/>"
            "<para style=\"p\"><verse number=\"1\" style=\"v\" sid=\"GEN 1:1\"/>In the\n beginning<verse eid=\"GEN 1:1\"/>"
            "<verse number=\"2\" style=\"v\" sid=\"GEN 1:2\"/>And the</para><para style=\"q1\">earth<verse eid=\"GEN 1:2\"/></para>"
            "<chapter eid=\"GEN 1\"/><chapter number=\"2\" style=\"c\" sid=\"GEN 2\"/>"
            "<para style=\"p\"><verse number=\"1\" style=\"v\" sid=\"GEN 2:1\"/>Thus the heavens<verse eid=\"GEN 2:1\"/></para>"
            "<book code=\"1JN\" style=\"id\"/><chapter number=\"4\" style=\"c\"/>"
            "<para style=\"p\"><verse number=\"19\" style=\"v\"/>We love – him</para>") << "USX";
        QTest::newRow("USX 2, without verse ends") << "e.usx" << usx(
            "<book code=\"GEN\" style=\"id\">Test</book><chapter number=\"1\" style=\"c\"/>"
            "<para style=\"s\">The Creation</para><para style=\"p\"><verse number=\"1\" style=\"v\"/>In the beginning "
            "<verse number=\"2\" style=\"v\"/>And the</para><para style=\"q1\">earth</para><para style=\"s\">The Seventh Day</para>"
            "<chapter number=\"2\" style=\"c\"/><para style=\"p\"><verse number=\"1\" style=\"v\"/>Thus the heavens</para>"
            "<book code=\"1JN\" style=\"id\">Test</book><chapter number=\"4\" style=\"c\"/>"
            "<para style=\"p\"><verse number=\"19\" style=\"v\"/>We love – him</para>") << "USX";
        QTest::newRow("USFX") << "f.xml" << usfx(
            "<book id=\"GEN\"><id id=\"GEN\">Test</id><c id=\"1\"/><s>The Creation</s><p><v id=\"1\"/>In the\n beginning<ve/>"
            "<v id=\"2\"/>And the</p><p>earth<ve/></p><c id=\"2\"/><p><v id=\"1\"/>Thus the heavens<ve/></p></book>"
            "<book id=\"1JN\"><c id=\"4\"/><p><v id=\"19\"/>We love – him<ve/></p></book>") << "USFX";
        QTest::newRow("USFX without verse ends") << "g.xml" << usfx(
            "<book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>In the beginning <v id=\"2\"/>And the earth</p>"
            "<c id=\"2\"/><p><v id=\"1\"/>Thus the heavens</p></book>"
            "<book id=\"1JN\"><c id=\"4\"/><p><v id=\"19\"/>We love – him</p></book>") << "USFX";
        QTest::newRow("Zefania") << "h.xml" << zefania(
            "<BIBLEBOOK bnumber=\"1\"><CHAPTER cnumber=\"1\"><CAPTION>The Creation</CAPTION>"
            "<VERS vnumber=\"1\">In the\n beginning</VERS><VERS vnumber=\"2\">And the earth</VERS></CHAPTER>"
            "<CHAPTER cnumber=\"2\"><VERS vnumber=\"1\">Thus the heavens</VERS></CHAPTER></BIBLEBOOK>"
            "<BIBLEBOOK bname=\"1 John\"><CHAPTER cnumber=\"4\"><VERS vnumber=\"19\">We love – him</VERS></CHAPTER></BIBLEBOOK>")
            << "Zefania";
        QTest::newRow("TSV") << "i.tsv" << TSV_HEADER + QByteArray(
            "01O\t1\t1\t\tIn the beginning\r\n01O\t1\t2\t\tAnd the earth\r\n01O\t2\t1\t\tThus the heavens\r\n"
            "62N\t4\t19\t\tWe love – him\r\n") << "TSV";
    }
    void everyFormat()
    {
        QFETCH(QString, name);
        QFETCH(QByteArray, content);
        QFETCH(QString, format);
        const ImportResult result = import(name, content);
        QVERIFY2(BibleImporterFactory::detectFormat(m_folder.filePath(name)).contains(format),
                 qPrintable(BibleImporterFactory::detectFormat(m_folder.filePath(name))));
        QCOMPARE(result.error, QString());
        QVERIFY(result.success);
        QCOMPARE(list(result), expectedVerses());
        QVERIFY(result.verses.first().richText.isEmpty());
    }

    // Everything that is printed between or below the words, but isn't Scripture
    void onlyTheWordsOfTheVerse_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("content");
        QTest::newRow("OSIS") << "a.xml" << osis(
            "<verse osisID=\"John.3.16\">For God <note type=\"study\">Or <hi>thus</hi></note>so "
            "<w lemma=\"strong:G25\">loved</w><title>Heading</title> the <transChange type=\"added\">world</transChange></verse>");
        QTest::newRow("OSIS with milestones") << "b.xml" << osis(
            "<verse sID=\"John.3.16\" osisID=\"John.3.16\"/>For God <note>Or thus</note>so <w>loved</w>"
            "<title>Heading</title> the world<verse eID=\"John.3.16\"/>");
        const QByteArray usfm = "\\id JHN\n\\c 3\n\\p\n";
        QTest::newRow("USFM") << "c.usfm" << usfm +
            "\\v 16 For God \\f + \\fr 3:16 \\ft Or thus\\f*so \\x - \\xo 3:16 \\xt Rom 5:8\\x*\\add loved\\add*\n"
            "\\s1 Heading\n\\r (Romans 5:8)\n\\p the \\nd world\\nd*\n";
        QTest::newRow("USFM word lists") << "d.usfm" << usfm +
            "\\v 16 \\w For|strong=\"G1063\"\\w* \\w God|lemma=\"theos\" strong=\"G2316\" x-morph=\"Gr,N\"\\w* so "
            "\\w loved|agapao\\w* \\+w the|strong=\"G3588\"\\+w* world\n";
        QTest::newRow("USX") << "e.usx" << usx(
            "<book code=\"JHN\"/><chapter number=\"3\"/><para style=\"p\"><verse number=\"16\"/>For God "
            "<note caller=\"+\" style=\"f\"><char style=\"ft\">Or thus</char></note>so <char style=\"w\">loved</char></para>"
            "<para style=\"s1\">Heading</para><para style=\"r\">(Romans 5:8)</para><para style=\"p\">the world</para>");
        QTest::newRow("USFX") << "f.xml" << usfx(
            "<book id=\"JHN\"><c id=\"3\"/><p><v id=\"16\"/>For God <f caller=\"+\"><ft>Or thus</ft></f>so "
            "<x><xt>Rom 5:8</xt></x><w s=\"G25\">loved</w></p><s>Heading</s><p>the world<ve/></p></book>");
        QTest::newRow("Zefania") << "g.xml" << zefania(
            "<BIBLEBOOK bnumber=\"43\"><CHAPTER cnumber=\"3\"><VERS vnumber=\"16\">For God <NOTE>Or thus</NOTE>so "
            "<gr str=\"25\">loved</gr><BR/>the <STYLE css=\"font-style:italic\">world</STYLE></VERS></CHAPTER></BIBLEBOOK>");
    }
    void onlyTheWordsOfTheVerse()
    {
        QFETCH(QString, name);
        QFETCH(QByteArray, content);
        const ImportResult result = import(name, content);
        QCOMPARE(result.error, QString());
        QCOMPARE(list(result), QStringList{"John 3:16 For God so loved the world"});
    }

    void wordsOfJesus_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("content");
        // The middle word is marked up once more, as divine names and additions are
        QTest::newRow("OSIS") << "a.xml" << osis(
            "<verse osisID=\"John.8.58\">Jesus said, <q who=\"Jesus\">I <q>am</q> &amp; he</q> to them</verse>"
            "<verse osisID=\"John.8.59\">Then</verse>");
        QTest::newRow("OSIS with milestones") << "b.xml" << osis(
            "<verse sID=\"John.8.58\" osisID=\"John.8.58\"/>Jesus said, <q who=\"Jesus\">I <hi>am</hi> &amp; he</q>"
            " to them<verse eID=\"John.8.58\"/><verse sID=\"John.8.59\" osisID=\"John.8.59\"/>Then<verse eID=\"John.8.59\"/>");
        QTest::newRow("USFM") << "c.usfm" << QByteArray(
            "\\id JHN\n\\c 8\n\\p\n\\v 58 Jesus said, \\wj I \\+nd am\\+nd* & he\\wj* to them\n\\v 59 Then\n");
        QTest::newRow("USX") << "d.usx" << usx(
            "<book code=\"JHN\"/><chapter number=\"8\"/><para style=\"p\"><verse number=\"58\"/>Jesus said, "
            "<char style=\"wj\">I <char style=\"nd\">am</char> &amp; he</char> to them<verse eid=\"x\"/>"
            "<verse number=\"59\"/>Then</para>");
        QTest::newRow("USFX") << "e.xml" << usfx(
            "<book id=\"JHN\"><c id=\"8\"/><p><v id=\"58\"/>Jesus said, <wj>I <nd>am</nd> &amp; he</wj> to them<ve/>"
            "<v id=\"59\"/>Then<ve/></p></book>");
    }
    void wordsOfJesus()
    {
        QFETCH(QString, name);
        QFETCH(QByteArray, content);
        const ImportResult result = import(name, content);
        QCOMPARE(list(result), (QStringList{"John 8:58 Jesus said, I am & he to them", "John 8:59 Then"}));
        QCOMPARE(result.verses[0].richText, "Jesus said, " + RED + "I am &amp; he</span> to them");
        QVERIFY(result.verses[1].richText.isEmpty());
    }

    // A speech goes on for verses; the tags don't start again in each one
    void wordsOfJesusAcrossVerses_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("content");
        QTest::newRow("OSIS with milestones") << "a.xml" << osis(
            "<verse sID=\"John.3.10\" osisID=\"John.3.10\"/>He said, <q who=\"Jesus\">One<verse eID=\"John.3.10\"/>"
            "<verse sID=\"John.3.11\" osisID=\"John.3.11\"/>Two</q><verse eID=\"John.3.11\"/>");
        QTest::newRow("OSIS with milestone quotes") << "b.xml" << osis(
            "<verse osisID=\"John.3.10\">He said, <q who=\"Jesus\" sID=\"q1\"/>One</verse>"
            "<verse osisID=\"John.3.11\">Two<q who=\"Jesus\" eID=\"q1\"/></verse>");
        QTest::newRow("USX") << "c.usx" << usx(
            "<book code=\"JHN\"/><chapter number=\"3\"/><para style=\"p\"><verse number=\"10\"/>He said, "
            "<char style=\"wj\">One<verse eid=\"x\"/><verse number=\"11\"/>Two</char><verse eid=\"y\"/></para>");
        QTest::newRow("USFX") << "d.xml" << usfx(
            "<book id=\"JHN\"><c id=\"3\"/><v id=\"10\"/>He said, <wj>One<ve/><v id=\"11\"/>Two</wj><ve/></book>");
    }
    void wordsOfJesusAcrossVerses()
    {
        QFETCH(QString, name);
        QFETCH(QByteArray, content);
        const ImportResult result = import(name, content);
        QCOMPARE(list(result), (QStringList{"John 3:10 He said, One", "John 3:11 Two"}));
        QCOMPARE(result.verses[0].richText, "He said, " + RED + "One</span>");
        QCOMPARE(result.verses[1].richText, RED + "Two</span>");
    }

    // Some translations merge verses. They are filed under the first number.
    void mergedVerses_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("content");
        QTest::newRow("OSIS range") << "a.xml" << osis("<verse osisID=\"Gen.1.1-Gen.1.2\">Text</verse>");
        QTest::newRow("OSIS list") << "b.xml" << osis("<verse osisID=\"Gen.1.1 Gen.1.2\">Text</verse>");
        QTest::newRow("USFM") << "c.usfm" << QByteArray("\\id GEN\n\\c 1\n\\v 1-2 Text\n");
        QTest::newRow("USX") << "d.usx" << usx("<book code=\"GEN\"/><chapter number=\"1\"/><para style=\"p\"><verse number=\"1-2\"/>Text</para>");
        QTest::newRow("USFX") << "e.xml" << usfx("<book id=\"GEN\"><c id=\"1\"/><v id=\"1-2\"/>Text<ve/></book>");
    }
    void mergedVerses()
    {
        QFETCH(QString, name);
        QFETCH(QByteArray, content);
        QCOMPARE(list(import(name, content)), QStringList{"Genesis 1:1 Text"});
    }

    void damagedFiles_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("content");
        const auto cut = [](const QByteArray& file) { return file.left(file.indexOf("CUT")); };
        QTest::newRow("OSIS") << "a.xml" << cut(osis("<verse osisID=\"Gen.1.1\">Text</verse><verse osisID=\"Gen.1.2\">TeCUTxt</verse>"));
        QTest::newRow("USX") << "b.usx" << cut(usx("<book code=\"GEN\"/><chapter number=\"1\"/><verse number=\"1\"/>Text<verse number=\"2\"/>TeCUT"));
        QTest::newRow("USFX") << "c.xml" << cut(usfx("<book id=\"GEN\"><c id=\"1\"/><v id=\"1\"/>Text<ve/><v id=\"2\"/>TeCUT</book>"));
        QTest::newRow("Zefania") << "d.xml" << cut(zefania("<BIBLEBOOK bnumber=\"1\"><CHAPTER cnumber=\"1\"><VERS vnumber=\"1\">Text</VERS><VERS vnumber=\"2\">TeCUT"));
        QTest::newRow("OSIS without verses") << "e.xml" << osis("");
        QTest::newRow("USFM without verses") << "f.usfm" << QByteArray("\\id FRT\n\\ip Introduction\n");
        QTest::newRow("TSV without verses") << "g.tsv" << TSV_HEADER;
        QTest::newRow("TSV without a verse column") << "h.tsv" << QByteArray("orig_book_index\torig_chapter\ttext\n01O\t1\tText\n");
        QTest::newRow("something else") << "i.txt" << QByteArray("Shopping list");
        QTest::newRow("empty") << "j.xml" << QByteArray();
    }
    void damagedFiles()
    {
        QFETCH(QString, name);
        QFETCH(QByteArray, content);
        const ImportResult result = import(name, content);
        QVERIFY(!result.success);
        QVERIFY(!result.error.isEmpty());
    }

    void incompleteTsvLinesAreSkipped()
    {
        // The text comes first here, so that a short line has a text but no book
        const ImportResult result = import("a.tsv",
            "text\torig_book_index\torig_chapter\torig_verse\n"
            "Text\t01O\t1\t1\nno book\n\nApocrypha\t67A\t1\t1\nno verse\t01O\t1\t\nMore\t01O\t1\t2\n");
        QCOMPARE(list(result), (QStringList{"Genesis 1:1 Text", "Genesis 1:2 More"}));
    }

    void aboutTheTranslation()
    {
        for (const QByteArray& content : {osis("<verse osisID=\"Gen.1.1\">Text</verse>"),
                                          zefania("<BIBLEBOOK bnumber=\"1\"><CHAPTER cnumber=\"1\"><VERS vnumber=\"1\">Text</VERS></CHAPTER></BIBLEBOOK>")}) {
            const TranslationInfo info = import("file.xml", content).translation;
            QCOMPARE(info.code, "TST");
            QCOMPARE(info.name, "Test Bible");
            QCOMPARE(info.language, "en");
            QCOMPARE(info.copyright, "Public Domain");
        }
        // Formats that don't say it are named after the file
        const TranslationInfo info = import("web.usfm", "\\id GEN\n\\c 1\n\\v 1 Text\n").translation;
        QCOMPARE(info.code, "WEB");
        QCOMPARE(info.name, "WEB");
    }

    // The names must be those in the database, or the whole book is skipped
    void everyBookIsKnown()
    {
        const QString path = m_folder.filePath("bible.db");
        QVERIFY(QFile::copy(CLARITY_STOCK_BIBLE, path));
        QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));
        BibleDatabase bible;
        QVERIFY(bible.initialize(path));

        const QStringList osisIds = QString(
            "Gen Exod Lev Num Deut Josh Judg Ruth 1Sam 2Sam 1Kgs 2Kgs 1Chr 2Chr Ezra Neh Esth Job Ps Prov Eccl Song "
            "Isa Jer Lam Ezek Dan Hos Joel Amos Obad Jonah Mic Nah Hab Zeph Hag Zech Mal Matt Mark Luke John Acts Rom "
            "1Cor 2Cor Gal Eph Phil Col 1Thess 2Thess 1Tim 2Tim Titus Phlm Heb Jas 1Pet 2Pet 1John 2John 3John Jude Rev").split(' ');
        const QStringList usfmIds = QString(
            "GEN EXO LEV NUM DEU JOS JDG RUT 1SA 2SA 1KI 2KI 1CH 2CH EZR NEH EST JOB PSA PRO ECC SNG ISA JER LAM EZK "
            "DAN HOS JOL AMO OBA JON MIC NAM HAB ZEP HAG ZEC MAL MAT MRK LUK JHN ACT ROM 1CO 2CO GAL EPH PHP COL 1TH "
            "2TH 1TI 2TI TIT PHM HEB JAS 1PE 2PE 1JN 2JN 3JN JUD REV").split(' ');
        const QStringList books = bible.bookNames();
        QCOMPARE(books.size(), 66);
        QByteArray numbered;
        for (int i = 0; i < 66; ++i) {
            QCOMPARE(BibleImporter::normalizeBookName(osisIds[i]), books[i]);
            QCOMPARE(BibleImporter::normalizeBookName(usfmIds[i]), books[i]);
            QCOMPARE(BibleImporter::normalizeBookName(books[i]), books[i]);
            numbered += "<BIBLEBOOK bnumber=\"" + QByteArray::number(i + 1)
                + "\"><CHAPTER cnumber=\"1\"><VERS vnumber=\"1\">Text</VERS></CHAPTER></BIBLEBOOK>";
        }

        // All the way into the database
        const ImportResult result = import("numbered.xml", zefania(numbered));
        QCOMPARE(result.verses.size(), 66);
        QVERIFY(bible.importTranslation(result.translation, result.verses));
        for (const QString& book : books) {
            const QList<BibleVerse> found = bible.lookupReference(book + " 1:1", "TST");
            QVERIFY2(found.size() == 1, qPrintable(book));
            QCOMPARE(found.first().text, "Text");
        }
    }
};

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    isolateStorage();
    BibleImporterTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "BibleImporterTest.moc"
