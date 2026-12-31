// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Finding Bible passages, however the reference is written, and putting exactly
 * the chosen verses on the slides.
 */

#include "TestSupport.h"
#include "Control/ScriptureDialog.h"
#include "Core/BibleDatabase.h"
#include "Core/BibleImporter.h"
#include <QApplication>
#include <QLineEdit>
#include <QListWidget>
#include <QTemporaryDir>
#include <QtTest>

using namespace Clarity;
using namespace TestSupport;

namespace {

/// "John 3:16", one per verse
QStringList names(const QList<BibleVerse>& verses)
{
    QStringList list;
    for (const BibleVerse& verse : verses)
        list << verse.reference();
    return list;
}

} // namespace

class BibleReferenceTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_folder;
    BibleDatabase m_bible;

    QStringList find(const QString& reference) { return names(m_bible.lookupReference(reference)); }

private slots:
    void initTestCase()
    {
        // A copy, because opening a Bible can upgrade the file
        const QString path = m_folder.filePath("bible.db");
        QVERIFY(QFile::copy(CLARITY_STOCK_BIBLE, path));
        QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));
        QVERIFY(m_bible.initialize(path));

        // The stock Bible has only a few verses per chapter. In this one, John 3
        // ends with verse 18 and Psalms have two verses.
        QList<ImportedVerse> verses;
        const auto add = [&verses](const QString& book, int chapter, int first, int last) {
            for (int number = first; number <= last; ++number) {
                ImportedVerse verse;
                verse.book = book;
                verse.chapter = chapter;
                verse.verse = number;
                verse.text = QString("The Lord's word, %1 %2 %3").arg(book).arg(chapter).arg(number);
                verses << verse;
            }
        };
        add("John", 3, 14, 18);
        add("John", 4, 1, 3);
        add("Romans", 5, 8, 9);
        add("1 John", 4, 19, 19);
        add("Psalms", 23, 1, 2);
        add("Psalms", 24, 1, 2);
        TranslationInfo info;
        info.code = "TST";
        info.name = "Test";
        QVERIFY(m_bible.importTranslation(info, verses));
        m_bible.setDefaultTranslation("TST");
    }

    void lookup_data()
    {
        QTest::addColumn<QString>("reference");
        QTest::addColumn<QStringList>("expected");
        const QStringList one{"John 3:16"};
        const QStringList two{"John 3:16", "John 3:17"};
        const QStringList firstJohn{"1 John 4:19"};
        const QStringList psalm{"Psalms 23:1", "Psalms 23:2"};
        const auto row = [](const char* reference, const QStringList& expected) {
            QTest::newRow(reference) << QString::fromUtf8(reference) << expected;
        };
        row("John 3:16", one);
        row("  john   3:16 ", one);
        row("Jn 3:16", one);
        row("Jn. 3:16", one);
        row("Jn.3:16", one);
        row("John 3 : 16", one);
        row("John 3:16-17", two);
        row("John 3:16 - 17", two);
        row("John 3:16–17", two);   // en dash, from Word and most websites
        row("John 3:16—17", two);   // em dash
        row("John 3:17-4:2", {"John 3:17", "John 3:18", "John 4:1", "John 4:2"});
        row("John 3:17 – 4:1", {"John 3:17", "John 3:18", "John 4:1"});
        row("John 3:16,17", two);
        row("John 3:14, 16-17", QStringList{"John 3:14"} + two);
        row("John 3:16, 4:1-2", {"John 3:16", "John 4:1", "John 4:2"});
        row("John 3:16; Romans 5:8", {"John 3:16", "Romans 5:8"});
        row("John 3:17-4:1,3", {"John 3:17", "John 3:18", "John 4:1", "John 4:3"});
        row("1 John 4:19", firstJohn);
        row("1John 4:19", firstJohn);
        row("1st John 4:19", firstJohn);
        row("First John 4:19", firstJohn);
        row("I John 4:19", firstJohn);
        row("1 Jn. 4:19", firstJohn);
        row("Psalm 23", psalm);
        row("Ps. 23", psalm);
        row("Psalm 23,24", psalm + QStringList{"Psalms 24:1", "Psalms 24:2"});

        // Rather nothing than the wrong verses
        row("", {});
        row("John", {});
        row("John 3:", {});
        row("John 3:99", {});
        row("John 3:17-16", {});
        row("Nobody 3:16", {});
        row("John 3:16,", {});
        row("John 3:16, Nobody 1:1", {});
        row("John 3:16,x", {});
    }
    void lookup()
    {
        QFETCH(QString, reference);
        QFETCH(QStringList, expected);
        QCOMPARE(find(reference), expected);
    }

    void bookNames_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("expected");
        QTest::newRow("Song of Songs") << "Song of Songs" << "Song of Solomon";
        QTest::newRow("II Kings") << "II Kings" << "2 Kings";
        QTest::newRow("III John") << "III John" << "3 John";
        QTest::newRow("Isaiah") << "Isaiah" << "Isaiah";   // not "1 saiah"
        QTest::newRow("unknown") << "Nobody" << "";
    }
    void bookNames()
    {
        QFETCH(QString, name);
        QFETCH(QString, expected);
        QCOMPARE(m_bible.normalizeBookName(name), expected);
    }

    void keywordSearch_data()
    {
        QTest::addColumn<QString>("keyword");
        QTest::addColumn<bool>("found");
        QTest::newRow("word") << "word" << true;
        QTest::newRow("apostrophe") << "Lord's" << true;
        QTest::newRow("comma") << "word, John" << true;
        QTest::newRow("unfinished quote") << "\"word" << true;
        QTest::newRow("phrase") << "\"s word\"" << true;
        QTest::newRow("beginning of a word") << "wor*" << true;
        QTest::newRow("only punctuation") << "," << false;
        QTest::newRow("missing word") << "word, giraffe" << false;
    }
    void keywordSearch()
    {
        QFETCH(QString, keyword);
        QFETCH(bool, found);
        QCOMPARE(!m_bible.searchKeyword(keyword).isEmpty(), found);
    }

    // The dialog hands over a reference, not verses. What is looked up from it
    // later must be what was selected.
    void selectedVersesAreInserted_data()
    {
        QTest::addColumn<QStringList>("selection");
        QTest::addColumn<QString>("reference");
        const auto row = [](const char* reference, const QStringList& selection) {
            QTest::newRow(reference) << selection << QString(reference);
        };
        row("John 3:16", {"John 3:16"});
        row("John 3:16-18", {"John 3:16", "John 3:17", "John 3:18"});
        row("John 3:16,18", {"John 3:16", "John 3:18"});
        row("John 3:14,16-17", {"John 3:14", "John 3:16", "John 3:17"});
        row("John 3:17-4:2", {"John 3:17", "John 3:18", "John 4:1", "John 4:2"});
        row("John 3:16,4:1", {"John 3:16", "John 4:1"});
        row("John 3:16; Romans 5:8-9", {"John 3:16", "Romans 5:8", "Romans 5:9"});
    }
    void selectedVersesAreInserted()
    {
        QFETCH(QStringList, selection);
        QFETCH(QString, reference);
        ScriptureDialog dialog(&m_bible);
        m_bible.setDefaultTranslation("TST");
        dialog.findChild<QLineEdit*>()->setText("word");
        QVERIFY(QMetaObject::invokeMethod(&dialog, "onKeywordSearch", Qt::DirectConnection));
        auto* results = dialog.findChild<QListWidget*>();
        results->clearSelection();
        for (const QString& verse : std::as_const(selection)) {
            const auto items = results->findItems(verse + " - ", Qt::MatchStartsWith);
            QCOMPARE(items.size(), 1);
            items.first()->setSelected(true);
        }
        QCOMPARE(dialog.reference(), reference);
        QCOMPARE(find(dialog.reference()), selection);
    }
};

int main(int argc, char** argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    isolateStorage();
    BibleReferenceTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "BibleReferenceTest.moc"
