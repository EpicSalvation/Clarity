// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Preparing slides during a service without the audience noticing.
 *
 * WHY: selecting a slide and showing it used to be the same thing, so looking
 * ahead, adding a song or fixing a typo changed the screen. The tests operate
 * the real control window, and check every message the output receives.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Control/SlideEditorDialog.h"
#include "Control/SlideGridView.h"
#include "Control/StartupWidget.h"
#include "Core/AutoAdvanceTimer.h"
#include "Core/BibleDatabase.h"
#include "Core/CustomSlideItem.h"
#include "Core/IpcClient.h"
#include "Core/IpcServer.h"
#include "Core/ItemListModel.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/ScriptureItem.h"
#include "Core/SettingsManager.h"
#include "Core/SlideFilterProxyModel.h"
#include "Core/SlideGroupItem.h"
#include "Core/SlideGroupLibrary.h"
#include "Core/SongItem.h"
#include "Core/SongLibrary.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScopeGuard>
#include <QShortcut>
#include <QSlider>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <functional>

using namespace Clarity;
using namespace TestSupport;

namespace {

Slide plain(const QString& text) { return Slide(text, Qt::blue, Qt::white); }

/**
 * A control window in the middle of a service, with an output connected:
 *
 *     Welcome                            slide 0
 *     Song: title, one, chorus, two      slides 1-4    "one" is live
 *     Group: A, B, C                     slides 5-7
 *     Sermon                             slide 8
 */
class Service {
public:
    enum Item { WELCOME, SONG, GROUP, SERMON };

    Service()
    {
        window.resize(1200, 800);
        window.show();
        press("newPresentation");
        model = window.findChild<PresentationModel*>();
        library = window.findChild<SongLibrary*>();

        Song song;
        song.setTitle("Song");
        song.setSections({{"verse", "Verse 1", "one"}, {"chorus", "Chorus", "chorus"},
                          {"verse", "Verse 2", "two"}});
        songId = library->addSong(song);
        model->updateSlide(0, plain("Welcome"));
        model->insertItem(1, new SongItem(songId, library));
        model->insertItem(2, new SlideGroupItem("Group", {plain("A"), plain("B"), plain("C")}));
        model->insertItem(3, new CustomSlideItem(plain("Sermon")));

        LibrarySlideGroup group;
        group.name = "Extra";
        group.slides = {plain("extra 1"), plain("extra 2")};
        groupId = window.findChild<SlideGroupLibrary*>()->addGroup(group);

        connectDisplay(output, outputMessages);
        connectDisplay(confidence, confidenceMessages);
        QTest::qWait(150);   // the first slide is sent with a delay
        clickItem(SONG);
        clickSlide("one");
        settle();
        outputMessages.clear();
    }

    Presentation* presentation() { return model->presentation(); }

    void press(const char* slot)
    {
        QVERIFY(QMetaObject::invokeMethod(&window, slot, Qt::DirectConnection));
    }

    void clickItem(int item)
    {
        auto* list = window.findChild<QListView*>("playlistView");
        const QModelIndex index = list->model()->index(item, 0);
        list->scrollTo(index);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualRect(index).center());
    }

    /// The position of a slide in the grid, by its text
    QModelIndex inGrid(const QString& text)
    {
        auto* model = grid()->model();
        for (int row = 0; row < model->rowCount(); ++row)
            if (model->index(row, 0).data(PresentationModel::TextRole).toString() == text)
                return model->index(row, 0);
        return {};
    }
    void clickSlide(const QString& text)
    {
        const QModelIndex index = inGrid(text);
        QVERIFY2(index.isValid(), qPrintable(text + " is not in the grid"));
        grid()->scrollTo(index);
        QTest::mouseClick(grid()->viewport(), Qt::LeftButton, {}, grid()->visualRect(index).center());
    }
    /// Select without a click, as a right-click does
    void select(const QString& text)
    {
        const QModelIndex index = inGrid(text);
        QVERIFY2(index.isValid(), qPrintable(text + " is not in the grid"));
        grid()->setCurrentIndex(index);
    }

    /// Runs a command that opens a dialog, and calls @p react once it is there
    void withDialog(const std::function<void()>& command, const std::function<void(QWidget*)>& react)
    {
        QTimer timer;
        bool opened = false;
        QObject::connect(&timer, &QTimer::timeout, [&] {
            if (QWidget* dialog = QApplication::activeModalWidget()) {
                timer.stop();
                opened = true;
                react(dialog);
            }
        });
        timer.start(10);
        command();
        QVERIFY(opened);
    }
    void edit(const std::function<void(Slide&)>& change)
    {
        withDialog([this] { press("onEditSlide"); }, [change](QWidget* dialog) {
            auto* editor = qobject_cast<SlideEditorDialog*>(dialog);
            if (!editor) {
                dialog->close();
                QFAIL("no slide editor");
            }
            Slide slide = editor->slide();
            change(slide);
            editor->setSlide(slide);
            editor->accept();
        });
    }
    /// Returns the question that was asked
    QString remove(const char* slot = "onDeleteSlide")
    {
        QString question;
        withDialog([this, slot] { press(slot); }, [&question](QWidget* dialog) {
            auto* box = qobject_cast<QMessageBox*>(dialog);
            question = box->text();
            box->button(QMessageBox::Yes)->click();
        });
        return question;
    }
    void insertGroup()
    {
        QVERIFY(QMetaObject::invokeMethod(&window, "onInsertSlideGroupFromLibrary",
                                          Qt::DirectConnection, Q_ARG(int, groupId)));
    }
    void changeSong(const QList<SongSection>& sections)
    {
        Song song = library->getSong(songId);
        song.setSections(sections);
        library->updateSong(songId, song);
    }

    /// Everything the audience's screen was told to do since the last call
    QStringList screenChanges()
    {
        settle();
        QStringList changes;
        for (const QJsonObject& message : std::as_const(outputMessages)) {
            if (message["type"] == "slideData")
                changes << message["slide"].toObject()["text"].toString();
            else if (message["type"] == "clearOutput")
                changes << "(black)";
        }
        outputMessages.clear();
        return changes;
    }
    /// How often the output was told to appear or disappear since the last call
    int toggles()
    {
        settle();
        int count = 0;
        for (const QJsonObject& message : std::as_const(outputMessages))
            count += message["type"] == "toggleVisibility" ? 1 : 0;
        outputMessages.clear();
        return count;
    }
    QString nextOnConfidence()
    {
        settle();
        for (auto it = confidenceMessages.crbegin(); it != confidenceMessages.crend(); ++it)
            if ((*it)["type"] == "confidenceData")
                return (*it)["nextSlide"].toObject()["text"].toString();
        return {};
    }
    QString playlist()
    {
        QStringList names;
        for (PresentationItem* item : presentation()->items())
            names << (item->type() == PresentationItem::CustomSlideItemType
                          ? item->cachedSlides().first().text() : item->displayName());
        return names.join('|');
    }
    SlideGridView* grid() { return window.findChild<SlideGridView*>(); }
    QAbstractButton* button(const char* name) { return window.findChild<QAbstractButton*>(name); }

    void setOutputVisible(bool visible)
    {
        sendAndWait(output, window, {{"type", "screenStatus"}, {"clientType", "output"},
                                     {"available", true}, {"visible", visible}});
        QTest::qWait(30);
    }

    void settle()
    {
        // Updates are bundled and sent from the event loop
        QTest::qWait(20);
        const auto arrived = [](const QList<QJsonObject>& messages) {
            return !messages.isEmpty() && messages.last()["type"] == "testMarker";
        };
        window.findChild<IpcServer*>()->sendToAll({{"type", "testMarker"}});
        QTRY_VERIFY(arrived(outputMessages) && arrived(confidenceMessages));
        outputMessages.removeLast();
        confidenceMessages.removeLast();
    }

    ControlWindow window;
    PresentationModel* model = nullptr;
    SongLibrary* library = nullptr;
    int songId = 0;
    int groupId = 0;

private:
    void connectDisplay(IpcClient& client, QList<QJsonObject>& messages)
    {
        QObject::connect(&client, &IpcClient::messageReceived, &window,
                         [&messages](const QJsonObject& message) { messages << message; });
        client.connectToServer();
        QTRY_VERIFY(window.findChild<IpcServer*>()->hasClientType(client.clientType()));
    }

    QList<QJsonObject> outputMessages;
    QList<QJsonObject> confidenceMessages;
    IpcClient output{"output"};
    IpcClient confidence{"confidence"};
};

/// How much of an entry has the color of the live markers
int redPixels(QAbstractItemView* view, const QModelIndex& index)
{
    const QRect visible = view->visualRect(index) & view->viewport()->rect();
    const QImage image = view->viewport()->grab(visible).toImage();
    int red = 0;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            red += c.red() > 200 && c.green() < 60 && c.blue() < 60 ? 1 : 0;
        }
    return red;
}

using Action = std::function<void(Service&)>;

} // namespace
Q_DECLARE_METATYPE(Action)

class PrepareTest : public QObject {
    Q_OBJECT

private slots:
    void init() { wipeStorage(); }

    // ---- Preparing leaves the screen alone --------------------------------

    void preparingDoesNotChangeTheScreen_data()
    {
        QTest::addColumn<Action>("prepare");
        QTest::addColumn<bool>("blackedOut");
        const QList<std::pair<const char*, Action>> actions{
            {"look at another item", [](Service& s) { s.clickItem(Service::GROUP); }},
            {"look at the live item", [](Service& s) { s.clickItem(Service::SONG); }},
            {"right-click", [](Service& s) {
                QTimer::singleShot(50, [] {
                    if (QWidget* menu = QApplication::activePopupWidget()) menu->close();
                });
                const QPoint position = s.grid()->visualRect(s.inGrid("chorus")).center();
                QMetaObject::invokeMethod(&s.window, "onSlideContextMenu", Qt::DirectConnection,
                                          Q_ARG(QPoint, position));
            }},
            {"insert after the live item", [](Service& s) { s.insertGroup(); }},
            {"insert before the live item", [](Service& s) {
                s.clickItem(Service::WELCOME);
                s.insertGroup();
                QCOMPARE(s.playlist(), "Welcome|Extra|Song|Group|Sermon");
            }},
            {"add a slide", [](Service& s) {
                s.withDialog([&s] { s.press("onAddSlide"); }, [](QWidget* dialog) {
                    qobject_cast<QDialog*>(dialog)->accept();
                });
                QCOMPARE(s.playlist(), "Welcome|Song|New Slide|Group|Sermon");
            }},
            {"add to a group", [](Service& s) {
                s.clickItem(Service::GROUP);
                s.press("onAddSlideToGroup");
            }},
            {"duplicate in a group", [](Service& s) {
                s.clickItem(Service::GROUP);
                s.press("onDuplicateSlideInGroup");
            }},
            {"duplicate the live section", [](Service& s) { s.press("onDuplicateSection"); }},
            {"move an item past the live one", [](Service& s) {
                s.clickItem(Service::GROUP);
                s.press("onMoveSlideUp");
                QCOMPARE(s.playlist(), "Welcome|Group|Song|Sermon");
            }},
            {"move the live item", [](Service& s) {
                s.press("onMoveSlideUp");
                QCOMPARE(s.playlist(), "Song|Welcome|Group|Sermon");
            }},
            {"drag a slide", [](Service& s) {
                std::unique_ptr<QMimeData> data(s.model->mimeData({s.model->index(5, 0)}));
                QVERIFY(s.model->dropMimeData(data.get(), Qt::MoveAction, 8, 0, {}));
                QCOMPARE(s.presentation()->slideAt(7).text(), "A");
            }},
            {"delete an earlier slide", [](Service& s) {
                s.clickItem(Service::WELCOME);
                s.remove();
            }},
            {"delete a section of the live song", [](Service& s) {
                s.select("chorus");
                s.remove("onDeleteSection");
                s.press("onUndo");
            }},
            {"delete the title slide", [](Service& s) {
                s.select("Song");
                s.remove();
            }},
            {"edit another slide", [](Service& s) {
                s.clickItem(Service::GROUP);
                s.edit([](Slide& slide) { slide.setText("changed"); });
                QCOMPARE(s.presentation()->slideAt(5).text(), "changed");
            }},
            {"clone a format", [](Service& s) {
                s.clickItem(Service::GROUP);
                s.press("onCloneFormatToGroup");
            }},
            {"undo and redo", [](Service& s) {
                s.clickItem(Service::WELCOME);
                s.insertGroup();
                s.press("onUndo");
                s.press("onRedo");
                s.press("onUndo");
                QCOMPARE(s.playlist(), "Welcome|Song|Group|Sermon");
            }},
            {"a new verse in the library", [](Service& s) {
                s.changeSong({{"verse", "Intro", "intro"}, {"verse", "Verse 1", "one"},
                              {"chorus", "Chorus", "chorus"}, {"verse", "Verse 2", "two"}});
            }},
        };
        for (const auto& [name, action] : actions) {
            QTest::newRow(name) << action << false;
            QTest::newRow(QByteArray(name) + " in a blackout") << action << true;
        }
    }
    void preparingDoesNotChangeTheScreen()
    {
        QFETCH(Action, prepare);
        QFETCH(bool, blackedOut);
        Service service;
        if (blackedOut) {
            service.press("blackScreen");
            QCOMPARE(service.screenChanges(), QStringList{"(black)"});
        }

        prepare(service);
        QCOMPARE(service.screenChanges(), QStringList());

        // The slide itself is still the live one, not just its picture
        QCOMPARE(service.presentation()->currentSlide().text(), "one");
        if (blackedOut) {
            service.press("blackScreen");
            QCOMPARE(service.screenChanges(), QStringList{"one"});
        }
    }

    void changedBackgroundsAreNotPassedOnToTheLiveSlide()
    {
        // With cascading backgrounds the live slide shows the background of an
        // earlier slide. Restyling that one is still preparing.
        Service service;
        auto* settings = service.window.findChild<SettingsManager*>();
        settings->setCascadingBackgrounds(true);
        service.clickSlide("one");
        service.screenChanges();
        service.clickItem(Service::WELCOME);
        service.edit([](Slide& slide) { slide.setBackgroundColor(Qt::red); });
        QCOMPARE(service.screenChanges(), QStringList());
    }

    // ---- Going live -------------------------------------------------------

    void clickingASlideShowsIt()
    {
        Service service;
        service.clickItem(Service::GROUP);
        service.clickSlide("B");
        QCOMPARE(service.screenChanges(), QStringList{"B"});
    }

    void nextContinuesFromTheLiveSlide()
    {
        Service service;
        service.clickItem(Service::GROUP);
        service.press("onNextSlide");
        QCOMPARE(service.screenChanges(), QStringList{"chorus"});
        QVERIFY(service.inGrid("A").isValid());   // still looking at the group
    }

    void gridFollowsTheLiveSlideToTheNextItem()
    {
        Service service;
        service.clickSlide("two");
        service.press("onNextSlide");
        QCOMPARE(service.grid()->currentIndex(), service.inGrid("A"));
        QVERIFY(service.inGrid("A").isValid());
    }

    void newItemGoesAfterTheOneBeingViewed()
    {
        // ... even if someone else changes slides while the dialog is open
        Service service;
        service.clickSlide("two");
        service.withDialog([&] { service.press("onAddSlide"); }, [&](QWidget* dialog) {
            service.press("onNextSlide");
            service.press("onNextSlide");
            qobject_cast<QDialog*>(dialog)->accept();
        });
        QCOMPARE(service.playlist(), "Welcome|Song|New Slide|Group|Sermon");
        QVERIFY(service.inGrid("New Slide").isValid());
    }

    void onlySongsThatWentLiveCountAsUsed()
    {
        Service service;
        service.window.findChild<SettingsManager*>()->setUsageTrackingEnabled(true);
        Song other;
        other.setTitle("Other");
        other.setSections({{"verse", "Verse 1", "other"}});
        const int id = service.library->addSong(other);
        service.model->insertItem(0, new SongItem(id, service.library));
        service.window.findChild<QTimer*>("songUsageTimer")->setInterval(5);   // instead of a second
        service.clickItem(0);
        QTest::qWait(200);
        const auto uses = [&] {
            return service.library->getSong(id).usageCount();
        };
        QCOMPARE(uses(), 0);
        service.clickSlide("other");
        QTRY_COMPARE(uses(), 1);
    }

    // ---- Changing the live slide itself -----------------------------------

    void editingTheLiveSlideShowsTheChange()
    {
        Service service;
        service.edit([](Slide& slide) { slide.setText("fixed"); });
        QCOMPARE(service.screenChanges(), QStringList{"fixed"});
    }

    void editingInABlackoutShowsNothingUntilItEnds()
    {
        Service service;
        service.press("blackScreen");
        service.screenChanges();
        service.edit([](Slide& slide) { slide.setText("fixed"); });
        QCOMPARE(service.screenChanges(), QStringList());
        service.press("blackScreen");
        QCOMPARE(service.screenChanges(), QStringList{"fixed"});
    }

    void editingKeepsClearedText()
    {
        Service service;
        service.press("clearText");
        QCOMPARE(service.screenChanges(), QStringList{""});
        service.edit([](Slide& slide) { slide.setText("fixed"); });
        const QStringList changes = service.screenChanges();
        QVERIFY2(!changes.contains("fixed"), qPrintable(changes.join('|')));
        service.press("clearText");
        QCOMPARE(service.screenChanges(), QStringList{"fixed"});
    }

    void editingOnlyTheNotesDoesNotRedrawTheScreen()
    {
        // It would restart a background video
        Service service;
        service.edit([](Slide& slide) { slide.setNotes("slower"); });
        QCOMPARE(service.screenChanges(), QStringList());
    }

    void confidenceMonitorLearnsAboutANewNextSlide()
    {
        Service service;
        QCOMPARE(service.nextOnConfidence(), "chorus");
        service.select("chorus");
        service.edit([](Slide& slide) { slide.setText("new chorus"); });
        QCOMPARE(service.nextOnConfidence(), "new chorus");
    }

    // ---- The live slide goes away -----------------------------------------

    void deletingTheLiveSlideBlacksOutTheScreen()
    {
        Service service;
        const QString question = service.remove();
        QVERIFY2(question.contains("on screen"), qPrintable(question));
        QCOMPARE(service.screenChanges(), QStringList{"(black)"});

        service.press("onNextSlide");   // the one that took its place
        QCOMPARE(service.screenChanges(), QStringList{"chorus"});
    }

    void blackoutCanBeEndedAfterDeletingTheLiveSlide()
    {
        Service service;
        service.remove();
        service.screenChanges();
        service.press("blackScreen");
        QCOMPARE(service.screenChanges(), QStringList{"chorus"});
        service.insertGroup();   // no longer in the "deleted" state
        QCOMPARE(service.screenChanges(), QStringList());
    }

    void deletingOneOfTwoIdenticalSlides()
    {
        Service service;
        service.clickItem(Service::GROUP);
        service.clickSlide("B");
        service.press("onDuplicateSlideInGroup");
        service.clickSlide("B");
        service.screenChanges();
        service.remove();
        QCOMPARE(service.screenChanges(), QStringList{"(black)"});
    }

    void undoThatRemovesTheLiveSlideBlacksOutTheScreen()
    {
        Service service;
        service.insertGroup();
        service.clickSlide("extra 1");
        service.screenChanges();
        service.press("onUndo");
        QCOMPARE(service.screenChanges(), QStringList{"(black)"});
    }

    void undoKeepsTheSlideThatIsLiveNow()
    {
        Service service;
        service.clickItem(Service::GROUP);
        service.press("onDuplicateSlideInGroup");   // A A B C
        service.clickSlide("C");
        service.screenChanges();
        service.press("onUndo");
        QCOMPARE(service.screenChanges(), QStringList());
        QCOMPARE(service.presentation()->currentSlideIndex(), 7);
        service.press("onRedo");
        QCOMPARE(service.screenChanges(), QStringList());
        QCOMPARE(service.presentation()->currentSlideIndex(), 8);
    }

    void draggingScriptureKeepsTheLiveSlide()
    {
        // Rearranged scripture is replaced by a slide group
        Service service;
        // A copy, because opening a Bible can upgrade the file
        QTemporaryDir folder;
        const QString biblePath = folder.filePath("bible.db");
        QVERIFY(QFile::copy(CLARITY_STOCK_BIBLE, biblePath));
        QVERIFY(QFile::setPermissions(biblePath, QFile::ReadOwner | QFile::WriteOwner));
        BibleDatabase bible;
        QVERIFY(bible.initialize(biblePath));
        auto* passage = new ScriptureItem("John 3:16-18", "KJV", &bible);
        passage->setOneVersePerSlide(true);
        service.model->insertItem(4, passage);
        service.settle();
        const int first = service.presentation()->flatIndexForPosition(4, 0);
        const int count = passage->slideCount();
        QVERIFY(count >= 3);
        const int live = first + count - 1;
        const QString text = service.presentation()->slideAt(live).text();
        QVERIFY(QMetaObject::invokeMethod(&service.window, "gotoSlide", Qt::DirectConnection,
                                          Q_ARG(int, live)));
        service.screenChanges();

        std::unique_ptr<QMimeData> data(service.model->mimeData({service.model->index(live, 0)}));
        service.press("onUndo");   // nothing to undo: must be harmless
        QMetaObject::invokeMethod(&service.window, "saveUndoSnapshot", Qt::DirectConnection,
                                  Q_ARG(QString, "test"));
        QVERIFY(service.model->dropMimeData(data.get(), Qt::MoveAction, live - 1, 0, {}));
        QCOMPARE(service.screenChanges(), QStringList());
        QCOMPARE(service.presentation()->currentSlide().text(), text);
        QCOMPARE(service.presentation()->currentSlideIndex(), live - 1);

        service.press("onUndo");
        QCOMPARE(service.screenChanges(), QStringList());
        QCOMPARE(service.presentation()->currentSlideIndex(), live);
        service.model->removeItem(4);   // it uses the database, which goes first
    }

    void openingAnotherFileShowsIt()
    {
        Service service;
        service.press("blackScreen");
        service.screenChanges();
        service.withDialog([&] { service.press("newPresentation"); }, [](QWidget* dialog) {
            qobject_cast<QMessageBox*>(dialog)->button(QMessageBox::Discard)->click();
        });
        QCOMPARE(service.screenChanges(), QStringList{"New Slide"});
    }

    void deletingTheLiveSongFromTheLibraryKeepsItOnScreen()
    {
        // All that is left to generate is an error message
        Service service;
        service.library->removeSong(service.songId);
        QCOMPARE(service.screenChanges(), QStringList());
    }

    void preparingDoesNotRestartTheCountdown()
    {
        Service service;
        auto* timer = service.window.findChild<AutoAdvanceTimer*>();
        service.edit([](Slide& slide) { slide.setAutoAdvanceDuration(60); });
        service.settle();
        QCOMPARE(timer->totalDuration(), 60);
        QTRY_VERIFY(timer->remainingSeconds() < 60);
        service.insertGroup();
        service.settle();
        QVERIFY(timer->isActive());
        QVERIFY(timer->remainingSeconds() < 60);
    }

    // ---- What the operator sees -------------------------------------------

    void openedFileStartsAtTheLiveSlide()
    {
        QTemporaryDir folder;
        const QString path = folder.filePath("service.cly");
        {
            Service service;
            QJsonObject json = service.presentation()->toJson();
            json["currentSlideIndex"] = 6;   // B
            QVERIFY(writeFile(path, QJsonDocument(json).toJson()));
        }
        // From the start page: the lists get the keyboard focus on the way
        ControlWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        emit window.findChild<StartupWidget*>()->openRecentRequested(path);
        QTest::qWait(50);
        QCOMPARE(window.findChild<SlideGridView*>()->currentIndex()
                     .data(PresentationModel::TextRole).toString(), "B");
        QVERIFY(!window.findChild<QAbstractButton*>("backToLiveButton")->isVisible());
    }

    void backToLive()
    {
        Service service;
        QAbstractButton* back = service.button("backToLiveButton");
        QVERIFY(back);
        QVERIFY(!back->isVisible());
        service.clickItem(Service::GROUP);
        QVERIFY(back->isVisible());
        QVERIFY2(back->text().contains("Song"), qPrintable(back->text()));
        back->click();
        QVERIFY(!back->isVisible());
        QCOMPARE(service.grid()->currentIndex(), service.inGrid("one"));
        QCOMPARE(service.screenChanges(), QStringList());
    }

    void liveMarkers()
    {
        Service service;
        const auto hasRed = [](QAbstractItemView* view, const QModelIndex& index) {
            return redPixels(view, index) > 100;
        };
        auto* list = service.window.findChild<QListView*>("playlistView");
        // Wider than the playlist: the badge must still be in sight
        Song song = service.library->getSong(service.songId);
        song.setTitle("A song with a name that is much too long for the playlist");
        service.library->updateSong(service.songId, song);
        service.insertGroup();   // makes the playlist measure its entries again
        service.settle();
        const QRect entry = list->visualRect(list->model()->index(Service::SONG, 0));
        QCOMPARE(entry.width(), list->viewport()->width());   // shortened, no sideways scrolling
        service.clickItem(Service::SONG);
        QVERIFY(hasRed(service.grid(), service.inGrid("one")));
        QVERIFY(!hasRed(service.grid(), service.inGrid("chorus")));
        service.clickItem(Service::GROUP + 1);
        QVERIFY(!hasRed(service.grid(), service.inGrid("A")));
        QVERIFY(hasRed(list, list->model()->index(Service::SONG, 0)));
        QVERIFY(!hasRed(list, list->model()->index(Service::GROUP + 1, 0)));
    }

    void noLiveBadgesWithoutAnOutput()
    {
        Service service;
        auto* list = service.window.findChild<QListView*>("playlistView");
        const auto inPlaylist = [&] {
            return redPixels(list, list->model()->index(Service::SONG, 0));
        };
        const auto inGrid = [&] { return redPixels(service.grid(), service.inGrid("one")); };
        const int playlistBadge = inPlaylist();
        const int badgeAndBorder = inGrid();
        QVERIFY(playlistBadge > 100);

        // The confidence monitor is still connected, but it isn't the audience's
        service.setOutputVisible(false);
        QCOMPARE(inPlaylist(), 0);
        QCOMPARE(inGrid(), 0);   // red means that the audience sees it

        service.setOutputVisible(true);
        QCOMPARE(inPlaylist(), playlistBadge);
        QCOMPARE(inGrid(), badgeAndBorder);

        // A livestream is an audience too
        service.setOutputVisible(false);
        {
            IpcClient ndi("ndi");
            ndi.connectToServer();
            QTRY_COMPARE(inPlaylist(), playlistBadge);
            QCOMPARE(inGrid(), badgeAndBorder);
        }
        QTRY_COMPARE(inPlaylist(), 0);
        QCOMPARE(inGrid(), 0);
    }

    // ---- Go Live button ---------------------------------------------------

    void goLiveButtonFollowsTheOutput()
    {
        Service service;
        QAbstractButton* button = service.button("goLiveButton");
        QVERIFY(button);
        QVERIFY(button->isEnabled());
        QCOMPARE(button->property("live").toBool(), true);
        QVERIFY(button->text().contains("Turn Off"));

        service.setOutputVisible(false);
        QCOMPARE(button->property("live").toBool(), false);
        QCOMPARE(button->text(), "Go Live");

        service.setOutputVisible(true);
        QCOMPARE(button->property("live").toBool(), true);

        button->click();   // the output is asked to hide
        QCOMPARE(button->property("live").toBool(), false);
        QCOMPARE(service.toggles(), 1);
        button->click();
        QCOMPARE(button->property("live").toBool(), true);
        QCOMPARE(service.toggles(), 1);
    }

    void goLiveButtonLeavesTheKeyboardAlone()
    {
        // Space means "next slide". It must not press the button instead.
        Service service;
        QCOMPARE(service.button("goLiveButton")->focusPolicy(), Qt::NoFocus);
        QCOMPARE(service.window.findChild<QSlider*>("previewSizeSlider")->focusPolicy(), Qt::NoFocus);
    }

    void outputCanBeTurnedOffWithoutAPresentation()
    {
        Service service;
        service.withDialog([&] { 
            for (QAction* action : service.window.findChildren<QAction*>())
                if (action->shortcut() == QKeySequence("Ctrl+W"))
                    action->trigger();
        }, [](QWidget* dialog) {
            qobject_cast<QMessageBox*>(dialog)->button(QMessageBox::Discard)->click();
        });
        QAbstractButton* button = service.button("goLiveButton");
        QVERIFY(button->isEnabled());
        service.setOutputVisible(false);
        QVERIFY(!button->isEnabled());   // nothing to show
    }

    void previewSizeSlider()
    {
        Service service;
        auto* slider = service.window.findChild<QSlider*>("previewSizeSlider");
        QCOMPARE(slider->value(), 280);
        const int before = service.grid()->gridSize().width();
        slider->setValue(500);
        QCOMPARE(service.grid()->gridSize().width(), before + 220);
        QCOMPARE(SettingsManager().slidePreviewWidth(), 500);
    }

    // ---- Escape and clickers ----------------------------------------------

    void escapeIsABlackoutThatStays()
    {
        Service service;
        const auto pressEscape = [&] {
            for (QShortcut* shortcut : service.window.findChildren<QShortcut*>())
                if (shortcut->key() == QKeySequence(Qt::Key_Escape))
                    emit shortcut->activated();
        };
        pressEscape();
        QCOMPARE(service.screenChanges(), QStringList{"(black)"});
        pressEscape();
        QCOMPARE(service.screenChanges(), QStringList());
        service.insertGroup();
        QCOMPARE(service.screenChanges(), QStringList());
        service.press("blackScreen");   // it is an ordinary blackout
        QCOMPARE(service.screenChanges(), QStringList{"one"});
    }

    void clickerWorksWhileEditing()
    {
        Service service;
        service.withDialog([&] { service.press("onEditSlide"); }, [&](QWidget* dialog) {
            const auto close = qScopeGuard([dialog] { qobject_cast<QDialog*>(dialog)->reject(); });
            QTest::keyClick(dialog->focusWidget() ? dialog->focusWidget() : dialog, Qt::Key_PageDown);
            QCOMPARE(service.screenChanges(), QStringList{"chorus"});
            QTest::keyClick(dialog, Qt::Key_PageUp);
            QCOMPARE(service.screenChanges(), QStringList{"one"});
        });
    }
};

int main(int argc, char** argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QTemporaryDir runtimeDir;   // the IPC socket goes here, not where a real Clarity listens
    qputenv("XDG_RUNTIME_DIR", runtimeDir.path().toLocal8Bit());
    qputenv("TMPDIR", runtimeDir.path().toLocal8Bit());
    QApplication app(argc, argv);
    isolateStorage();
    {
        // Keep unrelated pop-ups and network access out of the tests
        SettingsManager settings;
        settings.setHasCompletedMainTour(true);
        settings.setAutoCheckForUpdates(false);
        settings.setRemoteControlEnabled(false);
        settings.setShowCopyrightSlide(false);
        settings.setCascadingBackgrounds(false);
        settings.setTransitionType("cut");
    }
    PrepareTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "PrepareTest.moc"
