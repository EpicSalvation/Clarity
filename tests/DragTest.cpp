// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Dragging: slides and song sections in the grid, items in the playlist,
 * pictures onto slides and song files into the library.
 *
 * WHY: a drop says "between these two", which means another number for each
 * direction. One off, and the wrong verse is sung.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Control/SlideGridView.h"
#include "Control/SongLibraryDialog.h"
#include "Core/BibleDatabase.h"
#include "Core/CustomSlideItem.h"
#include "Core/ItemListModel.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/ScriptureItem.h"
#include "Core/SettingsManager.h"
#include "Core/SlideFilterProxyModel.h"
#include "Core/SlideGroupItem.h"
#include "Core/SongItem.h"
#include "Core/SongLibrary.h"
#include "Core/UndoManager.h"

#include <QApplication>
#include <QDataStream>
#include <QDialog>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListView>
#include <QMessageBox>
#include <QMimeData>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <memory>

using namespace Clarity;
using namespace TestSupport;

namespace {

const char* const SLIDE = "application/x-clarity-slide-index";
const char* const ITEM = "application/x-clarity-item-index";
const char* const MEDIA = "application/x-clarity-media-path";

Slide plain(const QString& text) { return Slide(text, Qt::blue, Qt::white); }

/**
 * A control window with this playlist:
 *
 *     Welcome                                            slide 0
 *     Song: title, one, chorus 1, chorus 2, two, three   slides 1-6
 *     Group: A, B, C, D                                  slides 7-10
 *     Sermon                                             slide 11
 *
 * The chorus takes two slides.
 */
class Service {
public:
    enum Item { WELCOME, SONG, GROUP, SERMON };

    Service()
    {
        window.resize(1200, 800);
        window.show();
        QMetaObject::invokeMethod(&window, "newPresentation", Qt::DirectConnection);
        model = window.findChild<PresentationModel*>();
        items = window.findChild<ItemListModel*>();
        undo = window.findChild<UndoManager*>();
        settings = window.findChild<SettingsManager*>();

        auto* library = window.findChild<SongLibrary*>();
        Song song;
        song.setTitle("Song");
        song.setSections({{"verse", "Verse 1", "one"}, {"chorus", "Chorus", "chorus 1\nchorus 2"},
                          {"verse", "Verse 2", "two"}, {"verse", "Verse 3", "three"}});
        auto* songItem = new SongItem(library->addSong(song), library);
        songItem->setMaxLinesPerSlide(1);
        model->updateSlide(0, plain("Welcome"));
        model->insertItem(1, songItem);
        model->insertItem(2, new SlideGroupItem("Group", {plain("A"), plain("B"), plain("C"), plain("D")}));
        model->insertItem(3, new CustomSlideItem(plain("Sermon")));
        undo->clear();
        QTest::qWait(20);
    }

    Presentation* presentation() const { return model->presentation(); }
    PresentationItem* item(int index) const { return presentation()->itemAt(index); }

    QString texts(int itemIndex) const
    {
        QStringList result;
        for (const Slide& slide : item(itemIndex)->cachedSlides())
            result << slide.text();
        return result.join('|');
    }
    QString playlist() const
    {
        QStringList names;
        for (int i = 0; i < items->rowCount(); ++i)
            names << items->index(i, 0).data().toString();
        return names.join('|');
    }

    /// Drops a slide before the one at @p gap, counting through all slides
    bool drop(int slide, int gap)
    {
        const std::unique_ptr<QMimeData> data(model->mimeData({model->index(slide, 0)}));
        const bool allowed = model->canDropMimeData(data.get(), Qt::MoveAction, gap, 0, {});
        const bool dropped = model->dropMimeData(data.get(), Qt::MoveAction, gap, 0, {});
        QTest::qWait(1);   // the refresh that follows a change
        if (dropped && !allowed)
            qWarning("dropped although it was shown as impossible");
        return dropped && allowed;
    }
    bool dropItem(int from, int gap)
    {
        const std::unique_ptr<QMimeData> data(items->mimeData({items->index(from, 0)}));
        const bool dropped = items->dropMimeData(data.get(), Qt::MoveAction, gap, gap < 0 ? -1 : 0, {});
        QTest::qWait(1);
        return dropped;
    }

    SlideGridView* grid() const { return window.findChild<SlideGridView*>(); }
    void showInGrid(int itemIndex)
    {
        auto* list = window.findChild<QListView*>("playlistView");
        const QRect rect = list->visualRect(list->model()->index(itemIndex, 0));
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, rect.center());
        QTest::qWait(20);
    }
    QRect inGrid(int row) const { return grid()->visualRect(grid()->model()->index(row, 0)); }

    /// Drags something over the grid and lets go. Returns whether it was accepted.
    bool dropInGrid(const QMimeData* data, const QPoint& position)
    {
        QWidget* target = grid()->viewport();
        QDragEnterEvent enter(position, Qt::MoveAction, data, Qt::LeftButton, {});
        QApplication::sendEvent(target, &enter);
        QDragMoveEvent move(position, Qt::MoveAction, data, Qt::LeftButton, {});
        move.ignore();
        QApplication::sendEvent(target, &move);
        QDropEvent drop(position, Qt::MoveAction, data, Qt::LeftButton, {});
        drop.ignore();
        QApplication::sendEvent(target, &drop);
        QTest::qWait(1);
        return move.isAccepted() && drop.isAccepted();
    }
    bool dragInGrid(int row, const QPoint& position)
    {
        QAbstractItemModel* shown = grid()->model();
        const std::unique_ptr<QMimeData> data(shown->mimeData({shown->index(row, 0)}));
        return dropInGrid(data.get(), position);
    }

    void command(const char* slot)
    {
        QVERIFY(QMetaObject::invokeMethod(&window, slot, Qt::DirectConnection));
        QTest::qWait(1);
    }

    ControlWindow window;
    PresentationModel* model = nullptr;
    ItemListModel* items = nullptr;
    UndoManager* undo = nullptr;
    SettingsManager* settings = nullptr;
};

/// Scripture with its reference has its text in zones
QString allText(const Slide& slide)
{
    QStringList texts{slide.text()};
    for (const TextZone& zone : slide.textZones())
        texts << zone.text;
    return texts.join('/');
}

QByteArray encoded(const QList<int>& rows)
{
    QByteArray data;
    QDataStream stream(&data, QIODevice::WriteOnly);
    for (int row : rows)
        stream << row;
    return data;
}

QByteArray media(const QString& path, bool forGroup, const QString& type = "image")
{
    return QJsonDocument(QJsonObject{{"path", path}, {"mediaType", type}, {"applyToGroup", forGroup}})
        .toJson(QJsonDocument::Compact);
}

} // namespace

class DragTest : public QObject {
    Q_OBJECT

private:
    /// KJV, as a copy, because opening a Bible can upgrade the file
    static void openBible(BibleDatabase& bible, const QTemporaryDir& folder)
    {
        const QString path = folder.filePath("bible.db");
        QVERIFY(QFile::copy(CLARITY_STOCK_BIBLE, path));
        QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));
        QVERIFY(bible.initialize(path));
    }

private slots:
    void init()
    {
        wipeStorage();
        QSettings(QCoreApplication::organizationName(), QCoreApplication::applicationName()).clear();
        SettingsManager().setRemoteControlEnabled(false);   // all would want the same port
    }

    // ---- Slide groups ------------------------------------------------------

    void slideInAGroup_data()
    {
        QTest::addColumn<int>("slide");
        QTest::addColumn<int>("gap");
        QTest::addColumn<QString>("result");
        QTest::newRow("down by one") << 7 << 9 << "B|A|C|D";
        QTest::newRow("down to the end") << 7 << 11 << "B|C|D|A";
        QTest::newRow("up by one") << 9 << 8 << "A|C|B|D";
        QTest::newRow("up to the start") << 10 << 7 << "D|A|B|C";
    }
    void slideInAGroup()
    {
        QFETCH(int, slide);
        QFETCH(int, gap);
        QFETCH(QString, result);
        Service service;
        const QString text = service.presentation()->slideAt(slide).text();
        QVERIFY(service.drop(slide, gap));
        QCOMPARE(service.texts(Service::GROUP), result);
        QCOMPARE(service.texts(Service::SONG), "Song|one|chorus 1|chorus 2|two|three");
        // The dragged slide stays selected
        QCOMPARE(service.presentation()->slideAt(service.presentation()->viewedSlideIndex()).text(), text);

        service.command("onUndo");
        QCOMPARE(service.texts(Service::GROUP), "A|B|C|D");
        QVERIFY(!service.undo->canUndo());   // one step
        service.command("onRedo");
        QCOMPARE(service.texts(Service::GROUP), result);
    }

    // ---- Songs -------------------------------------------------------------

    void songSection_data()
    {
        QTest::addColumn<int>("slide");
        QTest::addColumn<int>("gap");
        QTest::addColumn<QString>("result");
        const QString chorusFirst = "Song|chorus 1|chorus 2|one|two|three";
        QTest::newRow("down by one") << 2 << 5 << chorusFirst;
        QTest::newRow("down, into the chorus") << 2 << 4 << chorusFirst;
        QTest::newRow("down to the end") << 2 << 7 << "Song|chorus 1|chorus 2|two|three|one";
        QTest::newRow("up by one") << 3 << 2 << chorusFirst;
        QTest::newRow("by its 2nd slide") << 4 << 2 << chorusFirst;
        QTest::newRow("2nd slide down") << 4 << 6 << "Song|one|two|chorus 1|chorus 2|three";
        QTest::newRow("up, before the title") << 6 << 1 << "Song|three|one|chorus 1|chorus 2|two";
    }
    void songSection()
    {
        QFETCH(int, slide);
        QFETCH(int, gap);
        QFETCH(QString, result);
        Service service;
        QVERIFY(service.drop(slide, gap));
        QCOMPARE(service.texts(Service::SONG), result);
        QCOMPARE(service.item(Service::SONG)->type(), PresentationItem::SongItemType);
        QCOMPARE(service.texts(Service::GROUP), "A|B|C|D");
        service.command("onUndo");
        QCOMPARE(service.texts(Service::SONG), "Song|one|chorus 1|chorus 2|two|three");
        QVERIFY(!service.undo->canUndo());
    }

    void liveSlideStaysLive()
    {
        Service service;
        QMetaObject::invokeMethod(&service.window, "gotoSlide", Qt::DirectConnection, Q_ARG(int, 4));
        QCOMPARE(service.presentation()->currentSlide().text(), "chorus 2");
        QVERIFY(service.drop(6, 2));
        QCOMPARE(service.presentation()->currentSlide().text(), "chorus 2");
        QCOMPARE(service.presentation()->currentSlideIndex(), 5);
        QVERIFY(service.dropItem(Service::SONG, 4));
        QCOMPARE(service.presentation()->currentSlide().text(), "chorus 2");
        QVERIFY(!service.presentation()->currentSlideRemoved());
    }

    // ---- Scripture ---------------------------------------------------------

    /// Only the first verse had its background from the theme, the others
    /// only looked like it. A verse dragged to the front changed its look.
    void scriptureKeepsItsLook_data()
    {
        QTest::addColumn<QString>("look");
        QTest::newRow("own style") << "style";
        QTest::newRow("theme from the settings") << "theme";
        QTest::newRow("inherited") << "inherited";
    }
    void scriptureKeepsItsLook()
    {
        QFETCH(QString, look);
        QTemporaryDir folder;
        BibleDatabase bible;
        openBible(bible, folder);
        Service service;
        auto* passage = new ScriptureItem("John 3:16-18", "KJV", &bible);
        passage->setOneVersePerSlide(true);
        if (look == "style")
            passage->setItemStyle(SlideStyle(Qt::darkGreen, Qt::yellow, "Arial", 40));
        service.settings->setScriptureThemeOverride(look == "theme");
        service.settings->setScriptureThemeOverrideName("Plain Black");
        service.model->insertItem(1, passage);
        QCOMPARE(passage->slideCount(), 3);

        QHash<QString, QJsonObject> before;
        for (int i = 1; i <= 3; ++i) {
            const Slide slide = service.presentation()->resolvedSlideAt(i);
            before[allText(slide)] = slide.toJson();
        }
        QCOMPARE(before.size(), 3);
        const QString third = allText(service.presentation()->slideAt(3));
        QVERIFY(service.drop(3, 1));
        QCOMPARE(allText(service.presentation()->slideAt(1)), third);
        for (int i = 1; i <= 3; ++i) {
            const Slide slide = service.presentation()->resolvedSlideAt(i);
            QJsonObject expected = before.value(allText(slide));
            QJsonObject actual = slide.toJson();
            expected.remove("hasExplicitBackground");
            actual.remove("hasExplicitBackground");
            QCOMPARE(actual, expected);
        }
        QCOMPARE(service.presentation()->slideAt(1).hasExplicitBackground(), look != "inherited");
        service.undo->clear();
    }

    // ---- Playlist ----------------------------------------------------------

    void playlistItem_data()
    {
        QTest::addColumn<int>("from");
        QTest::addColumn<int>("gap");
        QTest::addColumn<QString>("result");
        QTest::newRow("down by one") << 0 << 2 << "Song|Welcome|Group|Sermon";
        QTest::newRow("down to the end") << 0 << 4 << "Song|Group|Sermon|Welcome";
        QTest::newRow("below the list") << 1 << -1 << "Welcome|Group|Sermon|Song";
        QTest::newRow("up by one") << 2 << 1 << "Welcome|Group|Song|Sermon";
        QTest::newRow("up to the start") << 3 << 0 << "Sermon|Welcome|Song|Group";
    }
    void playlistItem()
    {
        QFETCH(int, from);
        QFETCH(int, gap);
        QFETCH(QString, result);
        Service service;
        PresentationItem* const item = service.item(from);
        service.showInGrid(from);
        QVERIFY(service.dropItem(from, gap));
        QCOMPARE(service.playlist(), result);
        QCOMPARE(service.item(service.presentation()->viewedItemIndex()), item);
        QCOMPARE(service.model->rowCount(), 12);
        service.command("onUndo");
        QCOMPARE(service.playlist(), "Welcome|Song|Group|Sermon");
        QVERIFY(!service.undo->canUndo());
    }

    // ---- Drops that do nothing ---------------------------------------------

    /// They left an undo step that did nothing, and made redo impossible
    void invalidDropsChangeNothing_data()
    {
        QTest::addColumn<QString>("format");
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<int>("gap");
        QTest::newRow("slide to where it is") << SLIDE << encoded({8}) << 8;
        QTest::newRow("slide after itself") << SLIDE << encoded({8}) << 9;
        QTest::newRow("slide into another item") << SLIDE << encoded({8}) << 3;
        QTest::newRow("slide after another item") << SLIDE << encoded({8}) << 12;
        QTest::newRow("song into a group") << SLIDE << encoded({2}) << 9;
        QTest::newRow("single slide") << SLIDE << encoded({11}) << 0;
        QTest::newRow("title of a song") << SLIDE << encoded({1}) << 4;
        QTest::newRow("within its section") << SLIDE << encoded({3}) << 5;
        QTest::newRow("slide that doesn't exist") << SLIDE << encoded({99}) << 8;
        QTest::newRow("negative slide") << SLIDE << encoded({-1}) << 8;
        QTest::newRow("empty slide data") << SLIDE << QByteArray() << 8;
        QTest::newRow("damaged slide data") << SLIDE << QByteArray("\x01") << 8;
        QTest::newRow("item to where it is") << ITEM << encoded({1}) << 1;
        QTest::newRow("item after itself") << ITEM << encoded({1}) << 2;
        QTest::newRow("item that doesn't exist") << ITEM << encoded({99}) << 1;
        QTest::newRow("negative item") << ITEM << encoded({-1}) << 1;
        QTest::newRow("empty item data") << ITEM << QByteArray() << 1;
        QTest::newRow("something else") << "text/plain" << QByteArray("Hello") << 1;
    }
    void invalidDropsChangeNothing()
    {
        QFETCH(QString, format);
        QFETCH(QByteArray, data);
        QFETCH(int, gap);
        Service service;
        QVERIFY(service.drop(7, 9));
        service.command("onUndo");
        QVERIFY(service.undo->canRedo() && !service.undo->canUndo());
        const QJsonObject before = service.presentation()->toJson();

        QMimeData mime;
        mime.setData(format, data);
        QAbstractItemModel* target = service.model;
        if (format == ITEM)
            target = service.items;
        QVERIFY(!target->dropMimeData(&mime, Qt::MoveAction, gap, 0, {}));

        QCOMPARE(service.presentation()->toJson()["items"], before["items"]);
        QVERIFY(!service.undo->canUndo());
        QVERIFY(service.undo->canRedo());
    }

    /// With a copyright slide after it, nothing could be dragged to the end
    void endOfTheListBeforeTheCopyrightSlide()
    {
        Service service;
        auto* library = service.window.findChild<SongLibrary*>();
        Song song = library->allSongs().first();
        song.setAuthor("John Newton");
        library->updateSong(song.id(), song);
        service.settings->setShowCopyrightSlide(true);
        service.model->removeItem(Service::SERMON);   // the group is last now
        const int total = service.presentation()->totalSlideCount();
        QCOMPARE(total, 1 + 6 + 4 + 1);
        QVERIFY(service.drop(7, total - 1));
        QCOMPARE(service.texts(Service::GROUP), "B|C|D|A");
        QVERIFY(!service.drop(total - 1, 8));   // the copyright slide itself
    }

    // ---- The grid ----------------------------------------------------------

    void draggingInTheGrid()
    {
        Service service;
        service.showInGrid(Service::GROUP);
        QCOMPARE(service.grid()->model()->rowCount(), 4);

        QVERIFY(service.dragInGrid(0, service.inGrid(3).center() + QPoint(40, 0)));
        QCOMPARE(service.texts(Service::GROUP), "B|C|D|A");
        QVERIFY(service.dragInGrid(3, service.inGrid(0).center() - QPoint(40, 0)));
        QCOMPARE(service.texts(Service::GROUP), "A|B|C|D");
        QVERIFY(service.dragInGrid(0, service.grid()->viewport()->rect().bottomRight()));
        QCOMPARE(service.texts(Service::GROUP), "B|C|D|A");
    }

    void draggingWithAllSlidesShown()
    {
        {
            SettingsManager settings;
            settings.setShowAllSlidesInGrid(true);
        }
        Service service;
        QCOMPARE(service.grid()->model()->rowCount(), 12);
        service.grid()->scrollTo(service.grid()->model()->index(10, 0));
        QVERIFY(service.dragInGrid(7, service.inGrid(10).center() + QPoint(40, 0)));
        QCOMPARE(service.texts(Service::GROUP), "B|C|D|A");
        QVERIFY(!service.dragInGrid(7, service.inGrid(11).center() + QPoint(40, 0)));
        QCOMPARE(service.texts(Service::GROUP), "B|C|D|A");
    }

    /// Between two rows, the slide landed at the very start
    void dropBetweenTwoRows()
    {
        Service service;
        for (int i = 0; i < 8; ++i)
            service.model->insertSlide(0, plain("x"));   // enough rows
        auto* group = new SlideGroupItem("Long", {});
        for (int i = 0; i < 12; ++i)
            group->addSlide(plain(QString::number(i)));
        service.model->insertItem(0, group);
        service.showInGrid(0);

        // The first slide of the 2nd row, and the strip above it
        int second = 1;
        while (second < 12 && service.inGrid(second).top() == service.inGrid(0).top())
            ++second;
        QVERIFY2(second > 1 && second < 11, "one row only");
        const QRect above = service.inGrid(second - 1), below = service.inGrid(second);
        for (int y = above.bottom() - 2; y <= below.top() + 2; ++y) {
            QStringList order;
            for (const Slide& slide : group->slides())
                order << slide.text();
            QVERIFY(service.dragInGrid(11, QPoint(below.left() + 5, y)));
            const int landed = [&] {
                for (int i = 0; i < 12; ++i)
                    if (group->slides()[i].text() == order.last()) return i;
                return -1;
            }();
            const bool nearSecondRow = landed == second;
            QVERIFY2(nearSecondRow || (y < below.top() && landed == 0),
                     qPrintable(QString("at %1 (rows at %2 and %3) it landed at %4")
                                    .arg(y).arg(above.top()).arg(below.top()).arg(landed)));
            // Between the rows, the nearer one counts
            if (y > (above.bottom() + below.top()) / 2 + 1)
                QVERIFY2(nearSecondRow, qPrintable(QString("y = %1").arg(y)));
            service.command("onUndo");
            group = qobject_cast<SlideGroupItem*>(service.item(0));
            service.showInGrid(0);
        }
    }

    // ---- Pictures and videos onto slides -----------------------------------

    /// Slides that take the background of the slide before kept doing so
    void pictureOntoASlide_data()
    {
        QTest::addColumn<int>("item");
        QTest::addColumn<bool>("forGroup");
        QTest::addColumn<QString>("type");
        for (const char* type : {"image", "video"}) {
            for (int item : {Service::WELCOME, Service::SONG, Service::GROUP}) {
                const QByteArray name = QByteArray(type) + (item == Service::WELCOME ? ", single slide"
                    : item == Service::SONG ? ", song" : ", group");
                QTest::newRow(name) << item << false << type;
                QTest::newRow(name + ", right button") << item << true << type;
            }
        }
    }
    void pictureOntoASlide()
    {
        QFETCH(int, item);
        QFETCH(bool, forGroup);
        QFETCH(QString, type);
        QTemporaryDir folder;
        const QString path = folder.filePath("sky.png");
        QImage image(8, 8, QImage::Format_RGB32);
        image.fill(Qt::cyan);
        QVERIFY(image.save(path));

        Service service;
        // First slide of the item, with text settings that must survive
        const int first = service.presentation()->flatIndexForPosition(item, 0);
        for (int i = 0; i < service.item(item)->slideCount(); ++i) {
            Slide slide = service.presentation()->slideAt(first + i);
            slide.setTextColor(Qt::yellow);
            slide.setDropShadowBlur(17);
            slide.setOverlayEnabled(true);
            slide.setHasExplicitBackground(false);
            service.model->updateSlide(first + i, slide);
        }
        service.model->insertSlide(0, plain("before"));
        item += 1;
        service.showInGrid(item);
        service.undo->clear();

        QMimeData mime;
        mime.setData(MEDIA, media(path, forGroup, type));
        QVERIFY(service.dropInGrid(&mime, service.inGrid(0).center()));
        const int start = service.presentation()->flatIndexForPosition(item, 0);
        for (int i = 0; i < service.item(item)->slideCount(); ++i) {
            const Slide slide = service.presentation()->resolvedSlideAt(start + i);
            const auto background = type == "video" ? Slide::Video : Slide::Image;
            QCOMPARE(slide.backgroundType(), background);   // the others inherit it from the first
            QCOMPARE(slide.textColor(), QColor(Qt::yellow));
            QCOMPARE(slide.dropShadowBlur(), 17);
            QVERIFY(slide.overlayEnabled());
        }
        service.command("onUndo");
        QCOMPARE(service.presentation()->resolvedSlideAt(start).backgroundType(), Slide::SolidColor);
        QVERIFY(!service.undo->canUndo());
    }

    void unreadablePictureChangesNothing()
    {
        Service service;
        service.showInGrid(Service::GROUP);
        QMimeData mime;
        mime.setData(MEDIA, media("C:/does/not/exist.png", false));
        service.dropInGrid(&mime, service.inGrid(0).center());
        QCOMPARE(service.presentation()->slideAt(7).backgroundType(), Slide::SolidColor);
        QVERIFY(!service.undo->canUndo());

        for (const QByteArray& data : {QByteArray(), QByteArray("{]"), QByteArray("{}")}) {
            QMimeData damaged;
            damaged.setData(MEDIA, data);
            service.dropInGrid(&damaged, service.inGrid(0).center());
            QVERIFY(!service.undo->canUndo());
        }
    }

    void pictureBesideTheSlides()
    {
        Service service;
        service.showInGrid(Service::GROUP);
        QMimeData mime;
        mime.setData(MEDIA, media("C:/picture.png", false));
        QVERIFY(!service.dropInGrid(&mime, service.grid()->viewport()->rect().bottomRight()));
        QVERIFY(!service.undo->canUndo());
    }

    // ---- Song files into the library ---------------------------------------

    /// The program the file comes from waits for the end of the drop. While
    /// Clarity showed a dialog, the Explorer was frozen.
    void songFileDoesNotBlockItsSource()
    {
        QTemporaryDir folder;
        QVERIFY(writeFile(folder.filePath("Song.TXT"), "Dropped Song\n\nVerse 1\nFirst line\nSecond line\n"));
        SongLibrary library;
        SongLibraryDialog dialog(&library);
        dialog.show();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(folder.filePath("Song.TXT"))});

        bool dropFinished = false, openedDuringDrop = false;
        int dialogs = 0;
        QTimer timer;
        connect(&timer, &QTimer::timeout, [&] {
            if (auto* open = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                openedDuringDrop |= !dropFinished;
                ++dialogs;
                open->accept();
            }
        });
        timer.start(10);
        QDragEnterEvent enter(QPoint(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, {});
        QApplication::sendEvent(&dialog, &enter);
        QDropEvent drop(QPointF(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, {});
        QApplication::sendEvent(&dialog, &drop);
        dropFinished = true;
        QVERIFY(drop.isAccepted());
        QTRY_COMPARE(library.allSongs().size(), 1);
        QTRY_VERIFY(dialogs >= 2);   // the editor and the confirmation
        QVERIFY(!openedDuringDrop);
    }

    void otherFilesAreRefused()
    {
        SongLibrary library;
        SongLibraryDialog dialog(&library);
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile("C:/picture.png"), QUrl("https://example.com/song.txt")});
        QDragEnterEvent enter(QPoint(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, {});
        enter.ignore();
        QApplication::sendEvent(&dialog, &enter);
        QVERIFY(!enter.isAccepted());
        QVERIFY(library.allSongs().isEmpty());
    }
};

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    isolateStorage();
    DragTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "DragTest.moc"
