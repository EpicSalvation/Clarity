// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * The report churches copy into CCLI's website: which songs were used how
 * often. SongUsageTest covers what counts as a use.
 */

#include "TestSupport.h"
#include "Control/CCLIReportDialog.h"
#include "Core/SongLibrary.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateEdit>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

using namespace Clarity;
using namespace TestSupport;

class CcliReportTest : public QObject {
    Q_OBJECT

    static void addSong(SongLibrary& library, const QString& title, const QString& number,
                        const QList<SongUsage>& uses, const QString& author = "Author")
    {
        Song song;
        song.setTitle(title);
        song.setCcliNumber(number);
        song.setAuthor(author);
        song.setUsageHistory(uses);
        library.addSong(song);
    }
    static SongUsage use(const QDate& date, const QString& event = QString(), const QTime& time = QTime(10, 0))
    {
        return SongUsage(QDateTime(date, time), event);
    }
    static QList<SongUsage> uses(int count, const QDate& date)
    {
        return QList<SongUsage>(count, use(date));
    }

    static void setPeriod(CCLIReportDialog& dialog, const QDate& from, const QDate& to)
    {
        const auto edits = dialog.findChildren<QDateEdit*>();
        edits[0]->setDate(from);
        edits[1]->setDate(to);
    }
    /// "title|number|uses", one per line of the table
    static QStringList table(const CCLIReportDialog& dialog)
    {
        auto* table = dialog.findChild<QTableWidget*>();
        QStringList rows;
        for (int row = 0; row < table->rowCount(); ++row) {
            QStringList cells;
            for (int column : {0, 1, 3})
                cells << (table->item(row, column) ? table->item(row, column)->text() : "(empty)");
            rows << cells.join('|');
        }
        return rows;
    }
    static bool summaryIs(const CCLIReportDialog& dialog, int songs, int uses)
    {
        for (const QLabel* label : dialog.findChildren<QLabel*>())
            if (label->text().startsWith(QString("Total: %1 song(s), %2 use(s)").arg(songs).arg(uses)))
                return true;
        return false;
    }
    static QPushButton* button(const CCLIReportDialog& dialog, const QString& text)
    {
        for (QPushButton* button : dialog.findChildren<QPushButton*>())
            if (button->text().startsWith(text))
                return button;
        return nullptr;
    }

    /// Exports like a user does, with the suggested file name, and returns what
    /// is in the file
    QByteArray exported(CCLIReportDialog& dialog, const QString& buttonText)
    {
        QTemporaryDir folder;
        QTimer timer;
        connect(&timer, &QTimer::timeout, [&folder] {
            QWidget* modal = QApplication::activeModalWidget();
            if (auto* files = qobject_cast<QFileDialog*>(modal)) {
                files->setDirectory(folder.path());
                QMetaObject::invokeMethod(files, "accept");
            } else if (auto* box = qobject_cast<QMessageBox*>(modal)) {
                box->accept();
            }
        });
        timer.start(10);
        button(dialog, buttonText)->click();
        const QStringList files = QDir(folder.path()).entryList({"ccli-report-*"}, QDir::Files);
        return files.size() == 1 ? readFile(folder.filePath(files.first())) : QByteArray();
    }

    /// A minimal CSV reader: quoted cells, doubled quotes
    static QList<QStringList> parseCsv(const QString& text)
    {
        QList<QStringList> rows{{QString()}};
        bool quoted = false;
        for (qsizetype i = 0; i < text.size(); ++i) {
            const QChar c = text[i];
            if (quoted && c == '"' && i + 1 < text.size() && text[i + 1] == '"') {
                rows.last().last() += c;
                ++i;
            } else if (c == '"') {
                quoted = !quoted;
            } else if (!quoted && c == ',') {
                rows.last() << QString();
            } else if (!quoted && c == '\n') {
                rows << QStringList{QString()};
            } else if (quoted || c != '\r') {
                rows.last().last() += c;
            }
        }
        if (rows.last() == QStringList{QString()})
            rows.removeLast();
        return rows;
    }

private slots:
    void init() { wipeStorage(); }

    void firstAndLastDayCount()
    {
        SongLibrary library;
        const QDate from(2026, 4, 1), to(2026, 9, 30);
        addSong(library, "Inside", "1", {use(from, {}, QTime(0, 0)), use(QDate(2026, 6, 7)), use(to, {}, QTime(23, 59))});
        addSong(library, "Outside", "2", {use(from.addDays(-1), {}, QTime(23, 59)), use(to.addDays(1), {}, QTime(0, 0))});
        addSong(library, "Both", "3", {use(from.addDays(-1)), use(from)});
        addSong(library, "Never", "4", {});
        CCLIReportDialog dialog(&library);
        setPeriod(dialog, from, to);
        QCOMPARE(table(dialog), (QStringList{"Inside|1|3", "Both|3|1"}));
        QVERIFY(summaryIs(dialog, 2, 4));
    }

    void presets_data()
    {
        QTest::addColumn<QString>("preset");
        QTest::addColumn<QDate>("first");
        const QDate today = QDate::currentDate();
        QTest::newRow("month") << "month" << QDate(today.year(), today.month(), 1);
        QTest::newRow("quarter") << "quarter" << QDate(today.year(), today.month() - (today.month() - 1) % 3, 1);
        QTest::newRow("year") << "year" << QDate(today.year(), 1, 1);
        QTest::newRow("30 days") << "30days" << today.addDays(-29);   // with today
        QTest::newRow("90 days") << "90days" << today.addDays(-89);
    }
    void presets()
    {
        QFETCH(QString, preset);
        QFETCH(QDate, first);
        SongLibrary library;
        addSong(library, "First day", "1", {use(first)});
        addSong(library, "Too early", "2", {use(first.addDays(-1))});
        addSong(library, "All today", "3", uses(2, QDate::currentDate()));
        CCLIReportDialog dialog(&library);
        auto* box = dialog.findChild<QComboBox*>();
        box->setCurrentIndex(box->findData("custom"));
        box->setCurrentIndex(box->findData(preset));
        QCOMPARE(table(dialog), (QStringList{"All today|3|2", "First day|1|1"}));
    }

    void changedDateIsACustomPeriod()
    {
        SongLibrary library;
        CCLIReportDialog dialog(&library);
        setPeriod(dialog, QDate(2026, 1, 1), QDate(2026, 2, 1));
        QCOMPARE(dialog.findChild<QComboBox*>()->currentData().toString(), "custom");
    }

    // The numbers must stay with their song, whatever column the table is sorted by
    void rowsStayTogether_data()
    {
        QTest::addColumn<int>("column");
        QTest::addColumn<Qt::SortOrder>("order");
        for (int column = 0; column < 5; ++column) {
            QTest::addRow("column %d up", column) << column << Qt::AscendingOrder;
            QTest::addRow("column %d down", column) << column << Qt::DescendingOrder;
        }
    }
    void rowsStayTogether()
    {
        QFETCH(int, column);
        QFETCH(Qt::SortOrder, order);
        SongLibrary library;
        const QDate day(2026, 5, 3);
        addSong(library, "C", "30", uses(3, day), "Z");
        addSong(library, "A", "20", uses(12, day), "Y");
        addSong(library, "D", "10", uses(2, day), "X");
        addSong(library, "B", "40", uses(1, day), "W");
        CCLIReportDialog dialog(&library);
        dialog.findChild<QTableWidget*>()->sortByColumn(column, order);
        setPeriod(dialog, day, day);
        QStringList rows = table(dialog);
        rows.sort();
        QCOMPARE(rows, (QStringList{"A|20|12", "B|40|1", "C|30|3", "D|10|2"}));
    }

    void sortedByUsesAsNumbers()
    {
        SongLibrary library;
        const QDate day(2026, 5, 3);
        addSong(library, "Two", "1", uses(2, day));
        addSong(library, "Twelve", "2", uses(12, day));
        CCLIReportDialog dialog(&library);
        setPeriod(dialog, day, day);
        dialog.findChild<QTableWidget*>()->sortByColumn(3, Qt::AscendingOrder);
        QCOMPARE(table(dialog), (QStringList{"Two|1|2", "Twelve|2|12"}));
    }

    void csvExport()
    {
        SongLibrary library;
        const QDate day(2026, 5, 3);
        const QString title = QString::fromUtf8("100% \"Größer\", %2 %3");
        addSong(library, title, "22025", {use(day, "Youth \"Fire\" Night, late"), use(day.addDays(7))}, "Newton, John; \"X\"");
        addSong(library, "Other", "", {use(day)}, "");
        CCLIReportDialog dialog(&library);
        setPeriod(dialog, day, day.addDays(7));
        const QByteArray file = exported(dialog, "Export CSV");
        QVERIFY(file.startsWith("\xEF\xBB\xBF"));   // or Excel garbles the accents
        const QList<QStringList> rows = parseCsv(QString::fromUtf8(file.mid(3)));
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows[0], (QStringList{"Title", "CCLI #", "Author", "Uses", "Dates"}));
        QCOMPARE(rows[1], (QStringList{title, "22025", "Newton, John; \"X\"", "2",
                                       "2026-05-03 (Youth \"Fire\" Night, late); 2026-05-10"}));
        QCOMPARE(rows[2], (QStringList{"Other", "", "", "1", "2026-05-03"}));
    }

    void textExport()
    {
        SongLibrary library;
        const QDate day(2026, 5, 3);
        addSong(library, QString::fromUtf8("Größer"), "22025", uses(2, day), "John Newton");
        CCLIReportDialog dialog(&library);
        setPeriod(dialog, day, day);
        const QString text = QString::fromUtf8(exported(dialog, "Export Text"));
        for (const char* line : {"Period: 2026-05-03 to 2026-05-03", "Title: Größer", "CCLI #: 22025",
                                 "Author: John Newton", "Uses: 2", "Dates: 2026-05-03, 2026-05-03", "Total: 1 song(s)"})
            QVERIFY2(text.contains(QString::fromUtf8(line)), line);
    }

    void nothingToExport()
    {
        SongLibrary library;
        CCLIReportDialog dialog(&library);
        QVERIFY(summaryIs(dialog, 0, 0));
        QVERIFY(!button(dialog, "Export CSV")->isEnabled());
        QVERIFY(!button(dialog, "Export Text")->isEnabled());
        QVERIFY(!button(dialog, "Copy")->isEnabled());
    }

    // The uses are in the library file, which is all that is left after a restart
    void usesSurviveARestart()
    {
        const QDate day(2026, 5, 3);
        {
            SongLibrary library;
            QVERIFY(library.loadLibrary());
            addSong(library, "Song", "1", {use(day, "Late", QTime(23, 30))});
            QVERIFY(library.saveLibrary());
        }
        SongLibrary library;
        QVERIFY(library.loadLibrary());
        CCLIReportDialog dialog(&library);
        setPeriod(dialog, day, day);
        QVERIFY(table(dialog).contains("Song|1|1"));
        QVERIFY(summaryIs(dialog, 1, 1));
    }
};

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    isolateStorage();
    CcliReportTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "CcliReportTest.moc"
