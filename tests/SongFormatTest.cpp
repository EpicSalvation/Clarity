// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * The format of songs, slide breaks of their own, and other resolutions.
 *
 * WHY: text had a fixed number of pixels, so a slide was unreadable on a 4K
 * screen and too large on a 720p projector. And a song whose lyrics don't make
 * sense when split at the usual number of lines had to be fixed each time.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Control/SettingsDialog.h"
#include "Control/SongEditorDialog.h"
#include "Core/IpcClient.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/SettingsManager.h"
#include "Core/SongItem.h"
#include "Core/SongLibrary.h"
#include "Output/OutputDisplay.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QTextBlock>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QQmlContext>
#include <QQuickView>
#include <QSpinBox>
#include <QTextEdit>
#include <QTimer>
#include <QtTest/QtTest>

using namespace Clarity;

namespace {

/// "1 2 3|4 5"
QString show(const QList<QStringList>& slides)
{
    QStringList result;
    for (const QStringList& lines : slides)
        result << lines.join(' ');
    return result.join('|');
}

SongSection numbered(int lines)
{
    QStringList text;
    for (int i = 1; i <= lines; ++i)
        text << QString::number(i);
    return {"verse", "Verse 1", text.join('\n')};
}

Song song(const QList<SongSection>& sections, const QString& title = "Song")
{
    Song result;
    result.setTitle(title);
    result.setSections(sections);
    return result;
}

QString text(const PresentationItem* item)
{
    QStringList result;
    for (const Slide& slide : item->cachedSlides())
        result << QString(slide.text()).replace('\n', ' ');
    return result.join('|');
}

struct Window : ControlWindow {
    Window()
    {
        resize(1200, 800);
        show();
        press("newPresentation");
    }
    void press(const char* slot) { QVERIFY(QMetaObject::invokeMethod(this, slot, Qt::DirectConnection)); }
    PresentationModel* model() { return findChild<PresentationModel*>(); }
    Presentation* presentation() { return model()->presentation(); }
    SongLibrary* library() { return findChild<SongLibrary*>(); }
    /// As files of older versions have them: no style and no limit
    SongItem* addOldSong(const Song& song)
    {
        auto* item = new SongItem(library()->addSong(song), library());
        model()->insertItem(presentation()->itemCount(), item);
        return item;
    }
    SongItem* songAt(int index) { return qobject_cast<SongItem*>(presentation()->itemAt(index)); }

    template <typename Dialog>
    void answer(const char* slot, const std::function<void(Dialog*)>& react)
    {
        bool opened = false;
        QTimer timer;
        connect(&timer, &QTimer::timeout, this, [&] {
            auto* dialog = qobject_cast<Dialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            timer.stop();
            opened = true;
            react(dialog);
        });
        timer.start(10);
        press(slot);
        QVERIFY(opened);
    }
    void insertFirstSong()
    {
        answer<QDialog>("onInsertSong", [](QDialog* dialog) {
            dialog->findChild<QListWidget*>()->setCurrentRow(0);
            dialog->accept();
        });
    }
};

template <typename T>
T* byText(const QWidget* dialog, const QString& text)
{
    for (T* widget : dialog->findChildren<T*>())
        if (widget->text().contains(text))
            return widget;
    qFatal("no widget \"%s\"", qPrintable(text));
}

/// What the output draws on a screen of this size, reduced to 320 pixels
QImage onScreen(const Slide& slide, const QSize& size)
{
    OutputDisplay output;
    QQuickView view;
    view.rootContext()->setContextProperty("displayController", &output);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.setSource(QUrl("qrc:/qml/OutputDisplayContent.qml"));
    view.resize(size);
    view.show();
    emit output.ipcClient()->messageReceived({{"type", "slideData"}, {"index", 0}, {"slide", slide.toJson()},
                                              {"transitionType", "cut"}, {"transitionDuration", 0}});
    QTest::qWait(150);
    return view.grabWindow().scaled(320, 320 * size.height() / size.width(), Qt::IgnoreAspectRatio,
                                    Qt::SmoothTransformation);
}

double difference(const QImage& a, const QImage& b)
{
    if (a.size() != b.size()) return 1000;
    double sum = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
            sum += qAbs(qGray(a.pixel(x, y)) - qGray(b.pixel(x, y)));
    return sum / (a.width() * a.height());
}

/// The part that isn't background, as fractions of the picture
QRectF textArea(const QImage& image)
{
    QRect area;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (qGray(image.pixel(x, y)) > 60)
                area |= QRect(x, y, 1, 1);
    return {double(area.x()) / image.width(), double(area.y()) / image.height(),
            double(area.width()) / image.width(), double(area.height()) / image.height()};
}

} // namespace

class SongFormatTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        TestSupport::isolateStorage();
#ifdef Q_OS_WIN
        QVERIFY(QFontDatabase::addApplicationFont(qEnvironmentVariable("SystemRoot") + "/Fonts/arial.ttf") >= 0);
#endif
    }
    void init()
    {
        TestSupport::isolateStorage();
        TestSupport::wipeStorage();
        SettingsManager settings;
        settings.setRemoteControlEnabled(false);
        settings.setHasCompletedMainTour(true);
        settings.setHasCompletedSettingsTour(true);
    }

    // ---- Resolutions -------------------------------------------------------

    void sameSlideOnEveryScreen_data()
    {
        QTest::addColumn<Slide>("slide");
        const QString words = "Amazing grace how sweet the sound that saved a wretch like me";
        Slide plain(words, Qt::black, Qt::white);
        plain.setFontSize(96);
        QTest::newRow("plain") << plain;

        Slide effects = plain;
        effects.setDropShadowBlur(10);
        effects.setDropShadowOffsetX(20);
        effects.setBackgroundColor("#204060");
        effects.setTextContainerEnabled(true);
        effects.setTextContainerColor(Qt::red);
        effects.setTextContainerPadding(60);
        QTest::newRow("container") << effects;
        effects.setTextContainerEnabled(false);
        effects.setTextBandEnabled(true);
        effects.setTextBandColor(Qt::darkGreen);
        QTest::newRow("band") << effects;

        Slide zones = plain;
        zones.setSlideTemplate(SlideTemplate::TitleBody);
        QList<TextZone> list = Slide::newTemplateZones(SlideTemplate::TitleBody);
        for (TextZone& zone : list) zone.text = words;
        zones.setTextZones(list);
        QTest::newRow("zones") << zones;
    }
    void sameSlideOnEveryScreen()
    {
        QFETCH(Slide, slide);
        const QImage fullHd = onScreen(slide, {1920, 1080});
        QVERIFY(textArea(fullHd).height() > 0.1);
        for (const QSize size : {QSize(1280, 720), QSize(2560, 1440), QSize(3840, 2160)}) {
            const double different = difference(onScreen(slide, size), fullHd);
            QVERIFY2(different < 1.5, qPrintable(QString("%1: %2").arg(size.width()).arg(different)));
        }
    }

    /// Two lines stay two lines, and everything is on the screen
    void screensOfOtherShapes()
    {
        Slide slide("Amazing grace how sweet\nthe sound that saved a wretch", Qt::black, Qt::white);
        slide.setFontSize(96);
        const QRectF wide = textArea(onScreen(slide, {1920, 1080}));
        const QRectF narrow = textArea(onScreen(slide, {1024, 768}));
        QVERIFY(qAbs(narrow.width() - wide.width()) < 0.02);
        QVERIFY(qAbs(narrow.height() * 768 / 1024 - wide.height() * 1080 / 1920) < 0.02);
    }

    // ---- Splitting ---------------------------------------------------------

    void splitting_data()
    {
        QTest::addColumn<int>("lines");
        QTest::addColumn<int>("limit");
        QTest::addColumn<QString>("evenly");
        QTest::addColumn<QString>("before");
        QTest::newRow("fits") << 4 << 4 << "1 2 3 4" << "1 2 3 4";
        QTest::newRow("five") << 5 << 4 << "1 2 3|4 5" << "1 2 3 4|5";
        QTest::newRow("six") << 6 << 4 << "1 2 3|4 5 6" << "1 2 3 4|5 6";
        QTest::newRow("seven by three") << 7 << 3 << "1 2 3|4 5|6 7" << "1 2 3|4 5 6|7";
        QTest::newRow("single lines") << 3 << 1 << "1|2|3" << "1|2|3";
        QTest::newRow("no limit") << 9 << 0 << "1 2 3 4 5 6 7 8 9" << "1 2 3 4 5 6 7 8 9";
    }
    void splitting()
    {
        QFETCH(int, lines);
        QFETCH(int, limit);
        QTEST(show(numbered(lines).split(limit)), "evenly");
        QTEST(show(numbered(lines).split(limit, false)), "before");
    }

    void breaksOfASection()
    {
        SongSection section = numbered(6);
        section.breaks = QList<int>{2};
        QCOMPARE(show(section.split(4)), "1 2|3 4 5 6");
        section.breaks = QList<int>{};
        QCOMPARE(show(section.split(4)), "1 2 3 4 5 6");   // kept together
        section.breaks = QList<int>{9, 5, 0, -3, 5, 2, 6};   // a damaged file
        QCOMPARE(show(section.split(4)), "1 2|3 4 5|6");
        QCOMPARE(SongSection().split(4).size(), 1);
    }

    void breaksInTheEditorsText_data()
    {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("lyrics");
        QTest::addColumn<QString>("slides");
        QTest::newRow("one") << "a\nb\n---\nc" << "a\nb\nc" << "a b|c";
        QTest::newRow("empty lines around it") << "\n a\n\n ---- \n\nb\n" << "a\nb" << "a|b";
        QTest::newRow("at both ends") << "---\na\nb\n---" << "a\nb" << "a b";
        QTest::newRow("twice") << "a\n---\n---\nb" << "a\nb" << "a|b";
        QTest::newRow("not a break") << "a -- b\n--\nc --- d" << "a -- b\n--\nc --- d" << "a -- b -- c --- d";
        QTest::newRow("only breaks") << "---\n---" << "" << "";
    }
    void breaksInTheEditorsText()
    {
        QFETCH(QString, typed);
        QFETCH(QString, slides);
        SongSection section;
        section.setTextWithBreaks(typed, false);
        QTEST(section.text, "lyrics");
        QCOMPARE(show(section.split(0)), slides);
        SongSection again;
        again.setTextWithBreaks(section.textWithBreaks(), section.breaks.has_value());
        QCOMPARE(again.text, section.text);
        QVERIFY(again.breaks == section.breaks);
    }

    // ---- Saving ------------------------------------------------------------

    void breaksAreKeptWithTheSong()
    {
        SongSection verse = numbered(5);
        verse.breaks = QList<int>{};
        SongSection chorus = numbered(5);
        chorus.breaks = QList<int>{1};
        SongLibrary library;
        const int id = library.addSong(song({verse, chorus, numbered(5)}));
        QVERIFY(library.saveLibrary());
        SongLibrary restarted;
        QVERIFY(restarted.loadLibrary());
        SongItem item(id, &restarted);
        item.setMaxLinesPerSlide(4);
        const QString expected = "Song|1 2 3 4 5|1|2 3 4 5|1 2 3|4 5";
        QCOMPARE(text(&item), expected);

        // On a computer without the song
        SongLibrary empty;
        std::unique_ptr<SongItem> opened(SongItem::fromJson(item.toJson(), &empty));
        QCOMPARE(text(opened.get()), expected);
        QVERIFY(!restarted.getSong(id).sections()[2].toJson().contains("slideBreaks"));
    }

    /// Breaks fixed on another computer are newer, like corrected lyrics
    void newerBreaksInAFile()
    {
        SongLibrary library;
        const int id = library.addSong(song({numbered(5)}));
        SongItem item(id, &library);
        item.setMaxLinesPerSlide(4);
        const QJsonArray before{library.getSong(id).toJson()};
        Song changed = library.getSong(id);
        QList<SongSection> sections = changed.sections();
        sections[0].breaks = QList<int>{4};
        changed.setSections(sections);
        QTest::qWait(5);
        QVERIFY(library.updateSong(id, changed));
        QCOMPARE(text(&item), "Song|1 2 3 4|5");

        SongLibrary other;
        other.addSong(Song::fromJson(before[0].toObject()));
        std::unique_ptr<SongItem> opened(SongItem::fromJson(item.toJson(), &other));
        QCOMPARE(text(opened.get()), "Song|1 2 3 4|5");
    }

    void olderFilesKeepTheirSlides()
    {
        SongLibrary library;
        SongItem item(library.addSong(song({numbered(6)})), &library);
        item.setMaxLinesPerSlide(4);
        QJsonObject json = item.toJson();
        std::unique_ptr<SongItem> opened(SongItem::fromJson(json, &library));
        QCOMPARE(text(opened.get()), "Song|1 2 3|4 5 6");
        json.remove("splitEvenly");
        opened.reset(SongItem::fromJson(json, &library));
        QCOMPARE(text(opened.get()), "Song|1 2 3 4|5 6");
        // Still so after saving it again, until the format is applied
        opened.reset(SongItem::fromJson(opened->toJson(), &library));
        QCOMPARE(text(opened.get()), "Song|1 2 3 4|5 6");
        opened->setMaxLinesPerSlide(4);
        QCOMPARE(text(opened.get()), "Song|1 2 3|4 5 6");
    }

    // ---- Settings ----------------------------------------------------------

    void presets()
    {
        SettingsManager settings;
        QVERIFY(settings.songFormat() == SongFormat());
        SettingsDialog dialog(&settings);
        auto* preset = dialog.findChild<QComboBox*>("songPreset");
        auto* size = dialog.findChild<QSpinBox*>("songFontSize");
        auto* lines = dialog.findChild<QSpinBox*>("songMaxLines");
        const auto choose = [&](int index) {
            preset->setCurrentIndex(index);
            emit preset->activated(index);
        };
        QCOMPARE(preset->currentText(), "Standard");
        const QImage standard = dialog.findChild<QLabel*>("songPreview")->pixmap().toImage();
        QVERIFY(!standard.isNull());
        choose(0);
        QCOMPARE(size->value(), 96);
        QCOMPARE(lines->value(), 2);
        QVERIFY(dialog.findChild<QLabel*>("songPreview")->pixmap().toImage() != standard);
        size->setValue(80);
        QCOMPARE(preset->currentText(), "Custom");
        size->setValue(56);
        lines->setValue(6);
        QVERIFY(preset->currentText().startsWith("Compact"));
        choose(3);
        QCOMPARE(size->value(), 56);   // starts from what was there
        lines->setValue(5);
        dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(SettingsManager().songFormat().fontSize, 56);
        QCOMPARE(SettingsManager().songFormat().maxLines, 5);
    }

    void damagedSettings()
    {
        QSettings stored(QCoreApplication::organizationName(), QCoreApplication::applicationName());
        stored.setValue("Songs/FontSize", 100000);
        stored.setValue("Songs/MaxLines", "many");
        stored.setValue("Songs/FontFamily", "Not Installed");
        stored.sync();
        SettingsManager settings;
        QCOMPARE(settings.songFormat().fontSize, 72);
        QCOMPARE(settings.songFormat().maxLines, 4);
        SettingsDialog dialog(&settings);
        dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(SettingsManager().songFormat().fontFamily, "Not Installed");
    }

    // ---- In the main window ------------------------------------------------

    void newSongsUseTheFormat()
    {
        SongFormat format;
        format.fontFamily = "Courier New";
        format.fontSize = 90;
        format.maxLines = 2;
        format.sectionLabels = true;
        format.titleSlide = false;
        SettingsManager().setSongFormat(format);

        Window window;
        for (const Song& sample : window.library()->allSongs())
            window.library()->removeSong(sample.id());
        window.library()->addSong(song({numbered(3)}));
        window.insertFirstSong();
        QCOMPARE(text(window.songAt(1)), "Verse 1 (1)  1 2|Verse 1 (2)  3");
        QCOMPARE(window.songAt(1)->cachedSlides().first().fontSize(), 90);
        QCOMPARE(window.songAt(1)->cachedSlides().first().fontFamily(), "Courier New");

        // Only for that song
        window.answer<QDialog>("onInsertSong", [](QDialog* dialog) {
            dialog->findChild<QListWidget*>()->setCurrentRow(0);
            byText<QCheckBox>(dialog, "section labels")->setChecked(false);
            byText<QCheckBox>(dialog, "Title")->setChecked(true);
            dialog->accept();
        });
        QCOMPARE(text(window.songAt(2)), "Song|1 2|3");
        QVERIFY(SettingsManager().songFormat() == format);

        // Too long for 90
        window.library()->removeSong(window.library()->allSongs().first().id());
        SongSection longLines("verse", "Verse 1", QString("word ").repeated(150));
        window.library()->addSong(song({longLines}));
        window.insertFirstSong();
        const int smaller = window.songAt(3)->cachedSlides().first().fontSize();
        QVERIFY2(smaller >= 48 && smaller < 90, qPrintable(QString::number(smaller)));
    }

    void applyingTheFormat()
    {
        Window window;
        SongItem* first = window.addOldSong(song({numbered(6)}, "First"));
        SlideStyle look;
        look.backgroundColor = Qt::darkRed;
        look.fontFamily = "Courier New";
        first->setItemStyle(look);
        window.addOldSong(song({numbered(2)}, "Second"));
        window.press("onApplySongFormat");
        QCOMPARE(text(window.songAt(1)), "First|1 2 3|4 5 6");
        const Slide slide = window.songAt(1)->cachedSlides().last();
        QCOMPARE(slide.fontSize(), 72);
        QCOMPARE(slide.fontFamily(), "Courier New");
        QCOMPARE(slide.backgroundColor(), QColor(Qt::darkRed));
        QCOMPARE(window.songAt(2)->cachedSlides().last().fontSize(), 72);

        window.press("onUndo");
        QCOMPARE(text(window.songAt(1)), "First|1 2 3 4 5 6");
        QCOMPARE(window.songAt(1)->cachedSlides().last().fontSize(), 48);
    }

    void songsEditedByHand_data()
    {
        QTest::addColumn<QString>("button");
        QTest::addColumn<QString>("edited");
        QTest::addColumn<int>("size");   // of the other song
        QTest::newRow("leave") << "Leave" << "Edited|mine" << 72;
        QTest::newRow("change") << "Change" << "Edited|1 2 3|4 5 6" << 72;
        QTest::newRow("cancel") << "Cancel" << "Edited|mine" << 48;
    }
    void songsEditedByHand()
    {
        QFETCH(QString, button);
        QFETCH(int, size);
        Window window;
        SongItem* edited = window.addOldSong(song({numbered(6)}, "Edited"));
        Slide slide = edited->cachedSlides().last();
        slide.setText("mine");
        edited->editSlide(1, slide);
        window.addOldSong(song({numbered(2)}, "Other"));
        window.answer<QMessageBox>("onApplySongFormat", [&](QMessageBox* box) {
            QVERIFY(box->text().contains("Edited") && !box->text().contains("Other"));
            byText<QPushButton>(box, button)->click();
        });
        QTEST(text(window.songAt(1)), "edited");
        QCOMPARE(window.songAt(2)->cachedSlides().last().fontSize(), size);
    }

    /// Notice a bad break, fix it, and it is right in every service
    void fixingABreakFromTheMainWindow()
    {
        Window window;
        SongItem* item = window.addOldSong(song({numbered(2), numbered(5)}));
        item->setMaxLinesPerSlide(4);
        QCOMPARE(text(item), "Song|1 2|1 2 3|4 5");
        window.presentation()->viewSlide(4);   // the last one
        const int live = window.presentation()->currentSlideIndex();
        window.answer<SongEditorDialog>("onEditSong", [](SongEditorDialog* editor) {
            QCOMPARE(editor->findChild<QListWidget*>()->currentRow(), 1);
            auto* lyrics = editor->findChild<QTextEdit*>();
            QTextCursor cursor(lyrics->document()->findBlockByNumber(4));
            lyrics->setTextCursor(cursor);
            byText<QPushButton>(editor, "Insert Slide Break")->click();
            byText<QPushButton>(editor, "OK")->click();
        });
        QCOMPARE(text(window.songAt(1)), "Song|1 2|1 2 3 4|5");
        QCOMPARE(window.presentation()->currentSlideIndex(), live);
        SongLibrary restarted;
        QVERIFY(restarted.loadLibrary());
        QVERIFY(restarted.getSong(item->songId()).sections()[1].breaks == QList<int>{4});
        // and in the next service
        SongItem again(item->songId(), &restarted);
        again.setMaxLinesPerSlide(2);
        QCOMPARE(text(&again), "Song|1 2|1 2 3 4|5");
    }

    void editSongNeedsASongOfTheLibrary()
    {
        Window window;
        SongItem* item = window.addOldSong(song({numbered(2)}));
        const auto enabled = [&](const QString& name) {
            QMetaObject::invokeMethod(&window, [&] { emit window.findChild<QMenuBar*>()->actions()[1]->menu()->aboutToShow(); });
            for (QAction* action : window.findChildren<QAction*>())
                if (action->text().remove('&').startsWith(name)) return action->isEnabled();
            qFatal("no such command");
        };
        window.presentation()->viewSlide(0);
        QVERIFY(!enabled("Edit Song"));
        QVERIFY(enabled("Apply Song Format"));
        window.presentation()->viewSlide(1);
        QVERIFY(enabled("Edit Song"));
        window.library()->removeSong(item->songId());
        QVERIFY(!enabled("Edit Song"));
        window.press("onEditSong");   // no dialog
    }

    // ---- The song editor ---------------------------------------------------

    void choosingBreaks()
    {
        SongEditorDialog editor;
        editor.setSong(song({numbered(6), numbered(2)}));
        editor.show();
        auto* lyrics = editor.findChild<QTextEdit*>();
        auto* own = byText<QCheckBox>(&editor, "slide breaks");
        auto* count = editor.findChild<QLabel*>("slideCount");
        QCOMPARE(count->text(), "2 slides");
        own->click();
        QCOMPARE(lyrics->toPlainText(), "1\n2\n3\n---\n4\n5\n6");
        lyrics->setPlainText("1\n2\n3\n4\n5\n6");   // all breaks deleted
        QVERIFY(own->isChecked());
        QCOMPARE(count->text(), "1 slide");

        // Each section has its own
        editor.selectSection(1);
        QVERIFY(!own->isChecked());
        lyrics->setPlainText("1\n---\n2");   // typed
        QVERIFY(own->isChecked());
        editor.selectSection(0);
        QVERIFY(own->isChecked());
        const QList<SongSection> sections = editor.song().sections();
        QVERIFY(sections[0].breaks == QList<int>{});
        QVERIFY(sections[1].breaks == QList<int>{1});

        own->click();   // back to the usual ones
        QCOMPARE(count->text(), "2 slides");
        QVERIFY(!editor.song().sections()[0].breaks);
    }

    void insertingBreaksWithTheKeyboard()
    {
        SongEditorDialog editor;
        editor.setSong(song({numbered(4)}));
        editor.show();
        QVERIFY(QTest::qWaitForWindowActive(&editor));
        auto* lyrics = editor.findChild<QTextEdit*>();
        lyrics->setFocus();
        lyrics->setTextCursor(QTextCursor(lyrics->document()->findBlockByNumber(1)));
        QTest::keyClick(lyrics, Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(editor.isVisible());
        QCOMPARE(lyrics->toPlainText(), "1\n---\n2\n3\n4");
        // At the end of a line: after it
        QTextCursor cursor = lyrics->textCursor();
        cursor.movePosition(QTextCursor::NextBlock);
        cursor.movePosition(QTextCursor::EndOfBlock);
        lyrics->setTextCursor(cursor);
        QTest::keyClick(lyrics, Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(lyrics->toPlainText(), "1\n---\n2\n3\n---\n4");
        lyrics->undo();
        QCOMPARE(lyrics->toPlainText(), "1\n---\n2\n3\n4");
    }
};

QTEST_MAIN(SongFormatTest)
#include "SongFormatTest.moc"
