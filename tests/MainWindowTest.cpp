// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * The toolbar, menus, playlist and right panel of the control window, and the
 * size of the text in what is added there.
 *
 * WHY: many commands were only in a long menu or behind an icon without a name.
 * Moving them around must not lose one of them or its shortcut.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Control/LivePreviewWidget.h"
#include "Control/SettingsDialog.h"
#include "Core/CustomSlideItem.h"
#include "Core/IpcClient.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/ScriptureItem.h"
#include "Core/SettingsManager.h"
#include "Core/SlideGroupItem.h"
#include "Core/SlidePreviewRenderer.h"
#include "Core/SongItem.h"
#include "Core/SongLibrary.h"
#include "Core/Theme.h"
#include "Core/ThemeManager.h"

#include <QFontDatabase>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QSplitter>
#include <QSplitterHandle>
#include <QToolBar>
#include <QtTest/QtTest>

using namespace Clarity;

namespace {

Slide plain(const QString& text) { return Slide(text, Qt::darkBlue, Qt::white); }

struct Window : ControlWindow {
    Window()
    {
        resize(1200, 800);
        show();
    }
    void press(const char* slot) { QVERIFY(QMetaObject::invokeMethod(this, slot, Qt::DirectConnection)); }
    PresentationModel* model() { return findChild<PresentationModel*>(); }
    Presentation* presentation() { return model()->presentation(); }
    QListView* playlist() { return findChild<QListView*>("playlistView"); }
    QPushButton* button(const char* name) { return findChild<QPushButton*>(name); }
    LivePreviewWidget* next() { return findChild<LivePreviewWidget*>("nextPreview"); }

    /// Welcome, Group (A, B), Last
    void fill()
    {
        press("newPresentation");
        model()->updateSlide(0, plain("Welcome"));
        model()->insertItem(1, new SlideGroupItem("Group", {plain("A"), plain("B")}));
        model()->insertItem(2, new CustomSlideItem(plain("Last")));
        QTest::qWait(50);
    }
    void clickItem(int row)
    {
        const QModelIndex index = playlist()->model()->index(row, 0);
        QTest::mouseClick(playlist()->viewport(), Qt::LeftButton, {}, playlist()->visualRect(index).center());
    }

    /// Calls @p react with the dialog or menu that @p command opens
    void answer(const std::function<void()>& command, const std::function<void(QWidget*)>& react)
    {
        bool opened = false;
        QTimer timer;
        connect(&timer, &QTimer::timeout, this, [&] {
            QWidget* widget = QApplication::activePopupWidget();
            if (!widget) widget = QApplication::activeModalWidget();
            if (!widget) return;
            timer.stop();
            opened = true;
            react(widget);
        });
        timer.start(10);
        command();
        QVERIFY(opened);
    }
    /// The question asked before removing the item being viewed
    QString removeItem(QMessageBox::StandardButton choice)
    {
        QString question;
        answer([this] { press("onRemoveItem"); }, [&](QWidget* dialog) {
            auto* box = qobject_cast<QMessageBox*>(dialog);
            question = box->text();
            box->button(choice)->click();
        });
        return question;
    }
    void insertSong(const std::function<void(QDialog*)>& change = {})
    {
        answer([this] { press("onInsertSong"); }, [&](QWidget* widget) {
            auto* dialog = qobject_cast<QDialog*>(widget);
            dialog->findChild<QListWidget*>()->setCurrentRow(0);
            if (change) change(dialog);
            dialog->accept();
        });
    }
    void addSong(const QString& line, int lines)
    {
        auto* library = findChild<SongLibrary*>();
        for (const Song& song : library->allSongs())
            library->removeSong(song.id());
        Song song;
        song.setTitle("Song");
        song.setSections({{"verse", "Verse 1", QStringList(lines, line).join('\n')}});
        library->addSong(song);
    }
};

} // namespace

class MainWindowTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        TestSupport::isolateStorage();
#ifdef Q_OS_WIN
        // The platform the tests run on has no fonts there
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
    }

    // ---- Menus and toolbar -------------------------------------------------

    void everyCommandKeepsItsShortcut()
    {
        Window window;
        const QStringList needsPresentation{
            "Ctrl+S", "Ctrl+W", "Ctrl+Shift+N", "Ctrl+E", "Del", "Ctrl+B", "Ctrl+L", "Ctrl+G",
            "Ctrl+Shift+P", "Ctrl+Shift+I", "Ctrl+T", "Ctrl+Shift+T", "Ctrl+Shift+F", "Ctrl+M"};
        const auto actions = [&](const QString& shortcut) {
            QSet<QAction*> found;
            for (QAction* action : window.findChildren<QAction*>())
                if (action->shortcut() == QKeySequence(shortcut)) found << action;
            return found;
        };
        for (const QString& shortcut : needsPresentation + QStringList{"Ctrl+N", "Ctrl+O", "F1"})
            QVERIFY2(actions(shortcut).size() == 1, qPrintable(shortcut));   // two would block each other

        for (QAction* action : window.findChild<QToolBar*>("insertToolBar")->actions())
            QVERIFY(action->text() == "Settings" || !action->isEnabled() || action->text().isEmpty());
        window.press("newPresentation");
        for (const QString& shortcut : needsPresentation)
            QVERIFY2((*actions(shortcut).begin())->isEnabled(), qPrintable(shortcut));
    }

    /// The commands of the Add Slide menu aren't in the menu bar
    void shortcutOfAClosedMenu()
    {
        Window window;
        window.press("newPresentation");
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        bool opened = false;
        QTimer::singleShot(200, &window, [&] {
            if (QWidget* dialog = QApplication::activeModalWidget()) {
                opened = true;
                dialog->close();
            }
        });
        QTest::keyClick(&window, Qt::Key_N, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(opened);
    }

    void menusOfTheMenuBar()
    {
        Window window;
        QStringList titles;
        for (QAction* action : window.menuBar()->actions())
            if (action->text() != "&Debug") titles << action->text().remove('&');
        QCOMPARE(titles, QStringList({"File", "Edit", "View", "Help"}));
    }

    /// Space and the arrow keys change slides, and must never press a button
    void noButtonTakesTheKeyboard()
    {
        Window window;
        window.fill();
        for (QAbstractButton* button : window.findChildren<QAbstractButton*>()) {
            const bool ours = button->parentWidget()->objectName() == "insertToolBar"
                || QStringList({"blackButton", "moreButton", "stageButton", "ndiButton", "timerStartButton",
                                "timerPauseButton", "timerResetButton", "goLiveButton"}).contains(button->objectName());
            QVERIFY2(!ours || button->focusPolicy() == Qt::NoFocus, qPrintable(button->objectName()));
        }
    }

    void purgingEsvFromTheSettings()
    {
        Window window;
        const auto enabled = [&] {
            bool result = false;
            window.answer([&] { window.press("onSettings"); }, [&](QWidget* dialog) {
                result = dialog->findChild<QPushButton*>("purgeEsvButton")->isEnabled();
                dialog->close();
            });
            return result;
        };
        QVERIFY(!enabled());
        window.fill();
        QVERIFY(enabled());
    }

    // ---- Playlist ----------------------------------------------------------

    void playlistWidthIsKept()
    {
        int dragged = 0;
        {
            Window window;
            window.fill();
            QCOMPARE(window.playlist()->width(), SettingsManager::DEFAULT_PLAYLIST_WIDTH);
            auto* handle = window.findChild<QSplitter*>("playlistSplitter")->handle(1);
            const QPoint at = handle->rect().center();
            QTest::mousePress(handle, Qt::LeftButton, {}, at);
            QTest::mouseMove(handle, at + QPoint(90, 0));
            QTest::mouseRelease(handle, Qt::LeftButton, {}, at);
            dragged = window.playlist()->width();
            QVERIFY(dragged > SettingsManager::DEFAULT_PLAYLIST_WIDTH + 50);
            QTRY_COMPARE(SettingsManager().playlistWidth(), dragged);
        }
        Window window;
        window.fill();
        QCOMPARE(window.playlist()->width(), dragged);
        window.resize(1500, 800);   // the slides get the space
        QCOMPARE(window.playlist()->width(), dragged);
    }

    void removingAnItem()
    {
        Window window;
        window.fill();
        window.clickItem(1);
        QVERIFY(!window.removeItem(QMessageBox::No).contains("on screen"));
        QCOMPARE(window.presentation()->itemCount(), 3);
        QVERIFY(window.removeItem(QMessageBox::Yes).contains("Group"));
        QCOMPARE(window.presentation()->itemCount(), 2);   // the group with all its slides
        QVERIFY(!window.presentation()->currentSlideRemoved());
        window.press("onUndo");
        QCOMPARE(window.presentation()->itemCount(), 3);

        window.clickItem(0);
        QVERIFY(window.removeItem(QMessageBox::Yes).contains("on screen"));
        QVERIFY(window.presentation()->currentSlideRemoved());
        QTRY_VERIFY(window.button("blackButton")->isChecked());
        // What the Next command shows now
        QCOMPARE(window.next()->currentSlide().text(), "A");
    }

    void rightClickActsOnTheItemUnderTheMouse()
    {
        Window window;
        window.fill();
        const QModelIndex last = window.playlist()->model()->index(2, 0);
        window.answer([&] { emit window.playlist()->customContextMenuRequested(window.playlist()->visualRect(last).center()); },
                      [&](QWidget* widget) {
            auto* menu = qobject_cast<QMenu*>(widget);
            QCOMPARE(menu->objectName(), "playlistMenu");
            QVERIFY(menu->actions().at(0)->isEnabled());
            QVERIFY(!menu->actions().at(1)->isEnabled());   // can't go further down
            menu->actions().at(0)->trigger();
            menu->close();
        });
        QCOMPARE(window.presentation()->itemAt(1)->displayName(), "Last");
        QCOMPARE(window.presentation()->currentSlideIndex(), 0);   // nothing went live
    }

    // ---- Right panel -------------------------------------------------------

    void nextSlide()
    {
        Window window;
        window.fill();
        QTRY_COMPARE(window.next()->currentSlide().text(), "A");
        window.press("onNextSlide");
        QCOMPARE(window.next()->currentSlide().text(), "B");

        // Also while the screen is black
        window.press("blackScreen");
        window.model()->updateSlide(2, plain("B, edited"));
        QTRY_COMPARE(window.next()->currentSlide().text(), "B, edited");

        window.press("gotoLastSlide");
        QVERIFY(!window.next()->hasSlide());
    }

    void theMoreButtonSaysWhatIsHidden()
    {
        Window window;
        window.fill();
        QPushButton* more = window.button("moreButton");
        QCOMPARE(more->text(), "More");
        window.press("whiteScreen");
        QCOMPARE(more->text(), "White");
        QVERIFY(more->property("primary").toBool());
        window.press("clearText");
        QCOMPARE(more->text(), "No Text");
        window.press("blackScreen");
        QCOMPARE(more->text(), "More");
        QVERIFY(window.button("blackButton")->isChecked());

        for (QAction* action : more->menu()->actions())
            if (action->text().startsWith("White")) action->trigger();
        QCOMPARE(more->text(), "White");
        window.press("onNextSlide");
        QCOMPARE(more->text(), "More");
        QVERIFY(!more->property("primary").toBool());
    }

    void timerOnlyWithAConfidenceMonitor()
    {
        Window window;
        window.fill();
        auto* timer = window.findChild<QWidget*>("timerControls");
        QVERIFY(!timer->isVisible());
        {
            IpcClient stage("confidence");
            stage.connectToServer();
            QTRY_VERIFY(timer->isVisible());
            QVERIFY(window.button("stageButton")->isChecked());
        }
        QTRY_VERIFY(!timer->isVisible());
        QVERIFY(!window.button("stageButton")->isChecked());
    }

    // ---- Text size ---------------------------------------------------------

    void newSlidesHaveLargeText()
    {
        Window window;
        window.press("newPresentation");
        QCOMPARE(window.presentation()->slideAt(0).fontSize(), 72);
        window.addSong("Amazing grace how sweet the sound", 4);
        window.insertSong();
        for (const Slide& slide : window.presentation()->itemAt(1)->cachedSlides())
            QCOMPARE(slide.fontSize(), 72);
    }

    /// The output doesn't shrink text. It would run off the slide.
    void longTextIsSmaller()
    {
        Window window;
        window.press("newPresentation");
        window.addSong(QString("A line that is long enough to be broken on the output ").repeated(3), 7);
        window.insertSong();
        const auto sizeOf = [&](int item) { return window.presentation()->itemAt(item)->cachedSlides().last().fontSize(); };
        QVERIFY2(sizeOf(1) < 72 && sizeOf(1) >= 48, qPrintable(QString::number(sizeOf(1))));

        // The one after it isn't long, so there is no reason to make it smaller
        window.addSong("Short", 2);
        window.insertSong();
        QCOMPARE(sizeOf(2), 72);

        // The user's choice counts
        window.insertSong([](QDialog* dialog) {
            for (QSpinBox* box : dialog->findChildren<QSpinBox*>())
                if (box->suffix() == " pt") box->setValue(56);
        });
        QCOMPARE(sizeOf(3), 56);
        window.insertSong();
        QCOMPARE(sizeOf(4), 72);   // only for that song
    }

    void longPassages()
    {
        const auto passage = [](int words) {
            Slide slide;
            slide.setSlideTemplate(SlideTemplate::Scripture);
            QList<TextZone> zones = Slide::createTemplateZones(SlideTemplate::Scripture);
            for (TextZone& zone : zones) zone.text = zone.id == "body" ? QString("righteous ").repeated(words) : "Romans 8";
            slide.setTextZones(zones);
            return slide;
        };
        const auto size = [](const QList<Slide>& slides) { return SlidePreviewRenderer::fittingFontSize(slides, 72, 48); };
        QCOMPARE(size({passage(15)}), 72);
        const int medium = size({passage(45)});
        QVERIFY2(medium > 48 && medium < 72, qPrintable(QString::number(medium)));
        QCOMPARE(size({passage(15), passage(45)}), medium);   // the same on all slides
        QCOMPARE(size({passage(400)}), 48);   // never smaller than it used to be
    }

    /// Files don't say so if something has the standard size of the older versions
    void savedPresentationsStayAsTheyAre()
    {
        QCOMPARE(Slide::fromJson({{"text", "old"}}).fontSize(), 48);
        QCOMPARE(TextZone::fromJson({{"text", "old"}}).fontSize, 48);
        SongLibrary library;
        Song song;
        song.setTitle("Song");
        song.setSections({{"verse", "Verse 1", "one"}});
        SongItem item(library.addSong(song), &library);   // no style of its own
        std::unique_ptr<SongItem> opened(SongItem::fromJson(item.toJson(), &library));
        QCOMPARE(opened->cachedSlides().last().fontSize(), 48);
        // Scripture slides are generated again each time
        QCOMPARE(Slide::createTemplateZones(SlideTemplate::Scripture).first().fontSize, 36);
        QCOMPARE(Slide::newTemplateZones(SlideTemplate::Scripture).first().fontSize, 54);
    }

    void builtInThemesKeepTheTextSize()
    {
        ThemeManager themes;
        Slide slide = plain("text");
        slide.setFontSize(72);
        slide.setTextZones(Slide::newTemplateZones(SlideTemplate::TitleBody));
        const QList<TextZone> before = slide.textZones();
        Theme theme = themes.getTheme("Plain Black");
        QVERIFY(theme.isBuiltIn());
        theme.applyByUser(slide);
        QCOMPARE(slide.backgroundColor(), QColor(Qt::black));
        QCOMPARE(slide.fontSize(), 72);
        for (int i = 0; i < before.size(); ++i)
            QCOMPARE(slide.textZones()[i].fontSize, before[i].fontSize);

        theme.setBuiltIn(false);
        theme.setBodyFontSize(60);
        theme.applyByUser(slide);
        QCOMPARE(slide.fontSize(), 60);
    }
};

QTEST_MAIN(MainWindowTest)
#include "MainWindowTest.moc"
