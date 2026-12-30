// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Editing and deleting slides that are generated from a song or a scripture
 * passage.
 *
 * WHY THESE NEED THEIR OWN TESTS: such slides are regenerated from the library
 * whenever something changes, so an edit has to be remembered separately and
 * put back on the right slide. Getting that wrong either loses the edit or puts
 * the wrong lyrics on screen.
 *
 * Edits go through the real control window and the real editor dialog.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Control/SlideEditorDialog.h"
#include "Control/SlideGridView.h"
#include "Core/ApiBibleScriptureItem.h"
#include "Core/CustomSlideItem.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/SettingsManager.h"
#include "Core/SlideFilterProxyModel.h"
#include "Core/SongItem.h"
#include "Core/SongLibrary.h"

#include <QAbstractButton>
#include <QApplication>
#include <QMessageBox>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <functional>

using namespace Clarity;
using namespace TestSupport;

namespace {

using Edit = std::function<void(Slide&)>;

/// A control window with one song: title, Verse 1, Chorus, Verse 2, Chorus.
class Service {
public:
    explicit Service(int maxLinesPerSlide = 0)
    {
        QMetaObject::invokeMethod(&window, "newPresentation", Qt::DirectConnection);
        model = window.findChild<PresentationModel*>();
        library = window.findChild<SongLibrary*>();

        Song song;
        song.setTitle("Song");
        song.setSections({{"verse", "Verse 1", "one\none b"}, {"chorus", "Chorus", "chorus"},
                          {"verse", "Verse 2", "two"}, {"chorus", "Chorus", "chorus"}});
        songId = library->addSong(song);

        // A new presentation starts with one "New Slide"
        model->removeItem(0);
        item = new SongItem(songId, library);
        item->setMaxLinesPerSlide(maxLinesPerSlide);
        model->insertItem(0, item);
    }

    Presentation* presentation() { return model->presentation(); }

    /// The text of every slide, e.g. "Song|one|chorus"
    QString text()
    {
        QStringList texts;
        for (int i = 0; i < presentation()->slideCount(); ++i)
            texts << presentation()->slideAt(i).text().replace('\n', ' ');
        return texts.join('|');
    }

    void select(int slide)
    {
        auto* proxy = window.findChild<SlideFilterProxyModel*>();
        proxy->setShowAllSlides(true);   // not only the current item's
        window.findChild<SlideGridView*>()->setCurrentIndex(
            proxy->mapFromSource(model->index(slide, 0)));
    }

    /// Slide > Edit Slide, make the change, OK.
    void edit(int slide, const Edit& change)
    {
        select(slide);
        QTimer timer;
        bool opened = false;
        QObject::connect(&timer, &QTimer::timeout, [&] {
            // "Please select a slide": fail instead of waiting forever
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                box->reject();
            if (auto* editor = qobject_cast<SlideEditorDialog*>(QApplication::activeModalWidget())) {
                timer.stop();
                opened = true;
                Slide edited = editor->slide();
                change(edited);
                editor->setSlide(edited);
                editor->accept();
            }
        });
        timer.start(10);
        QMetaObject::invokeMethod(&window, "onEditSlide", Qt::DirectConnection);
        QVERIFY(opened);
    }

    void editText(int slide, const QString& text)
    {
        edit(slide, [text](Slide& s) { s.setText(text); });
    }

    /// Runs a menu command, answers its message box, returns what the box said.
    QString answer(const char* slot, int slide, QMessageBox::StandardButton choice)
    {
        select(slide);
        QTimer timer;
        QString question;
        QObject::connect(&timer, &QTimer::timeout, [&] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                question = box->text();
                if (auto* button = box->button(choice))
                    button->click();
                else
                    box->reject();
            }
        });
        timer.start(10);
        QMetaObject::invokeMethod(&window, slot, Qt::DirectConnection);
        return question;
    }

    QString remove(int slide, QMessageBox::StandardButton choice = QMessageBox::Yes)
    {
        return answer("onDeleteSlide", slide, choice);
    }

    void changeLibrarySong(const QList<SongSection>& sections)
    {
        Song song = library->getSong(songId);
        song.setSections(sections);
        library->updateSong(songId, song);
    }

    ControlWindow window;
    PresentationModel* model;
    SongLibrary* library;
    int songId;
    SongItem* item;
};

/// A passage with red-letter markup, laid out in reference and body zones.
ApiBibleScriptureItem* redLetterPassage(SettingsManager* settings)
{
    settings->setRedLettersEnabled(true);
    const QJsonObject json{
        {"type", "apiBibleScripture"}, {"reference", "John 11"}, {"oneVersePerSlide", true},
        {"includeHeaderSlide", false}, {"includeVerseReferences", true},
        {"verses", QJsonArray{
            QJsonObject{{"number", 35}, {"text", "Jesus wept."},
                        {"richText", "<span style=\"color:#ff0000\">Jesus</span> wept."}},
            QJsonObject{{"number", 36}, {"text", "See how he loved him!"}}}}};
    auto* item = ApiBibleScriptureItem::fromJson(json);
    item->setSettingsManager(settings);
    return item;
}

} // namespace

class SlideEditTest : public QObject {
    Q_OBJECT

private slots:
    void init() { wipeStorage(); }

    // ---- Editing ----------------------------------------------------------

    void everythingEditedIsKept()
    {
        Service service;
        service.edit(3, [](Slide& s) {
            s.setText("second");
            s.setNotes("Slower");
            s.setTransitionType("cut");
            s.setTransitionDuration(1000);
            s.setAutoAdvanceDuration(7);
        });

        // As saved and reopened
        QScopedPointer<Presentation> reopened(Presentation::fromJson(
            service.presentation()->toJson(), service.library, nullptr, nullptr));
        for (Presentation* presentation : {service.presentation(), reopened.data()}) {
            const Slide slide = presentation->slideAt(3);
            QCOMPARE(slide.text(), QString("second"));
            QCOMPARE(slide.notes(), QString("Slower"));
            QCOMPARE(slide.transitionType(), QString("cut"));
            QCOMPARE(slide.transitionDuration(), 1000);
            QCOMPARE(slide.autoAdvanceDuration(), 7);
            QCOMPARE(slide.groupLabel(), QString("Verse 2"));
            QCOMPARE(presentation->slideAt(1).text(), QString("one\none b"));
        }
        QCOMPARE(service.library->getSong(service.songId).sections()[2].text, QString("two"));
    }

    void editCanBeUndone()
    {
        Service service;
        service.editText(3, "second");
        QCOMPARE(service.text(), QString("Song|one one b|chorus|second|chorus"));
        QMetaObject::invokeMethod(&service.window, "onUndo", Qt::DirectConnection);
        QCOMPARE(service.text(), QString("Song|one one b|chorus|two|chorus"));
    }

    void addingANoteKeepsTheInheritedBackground()
    {
        Service service;
        service.edit(1, [](Slide& s) { s.setNotes("Slower"); });
        QCOMPARE(service.presentation()->slideAt(1).notes(), QString("Slower"));
        QVERIFY(!service.presentation()->slideAt(1).hasExplicitBackground());
    }

    void ownBackgroundCanBeTurnedOnAndOff()
    {
        Service service;
        service.edit(1, [](Slide& s) {
            s.setHasExplicitBackground(true);
            s.setBackgroundColor(Qt::red);
        });
        QVERIFY(service.presentation()->slideAt(1).hasExplicitBackground());
        QCOMPARE(service.presentation()->slideAt(1).backgroundColor(), QColor(Qt::red));

        service.edit(1, [](Slide& s) { s.setHasExplicitBackground(false); });
        QVERIFY(!service.presentation()->slideAt(1).hasExplicitBackground());

        // Choosing a style for it later is a new choice of background
        SlideStyle green;
        green.backgroundColor = Qt::green;
        service.item->setSlideStyleOverride(1, green);
        QVERIFY(service.presentation()->slideAt(1).hasExplicitBackground());
    }

    void addingANoteKeepsRedLetters()
    {
        Service service;
        auto* passage = redLetterPassage(service.window.findChild<SettingsManager*>());
        service.model->insertItem(0, passage);
        const Slide before = service.presentation()->slideAt(0);
        QVERIFY(before.textZones()[1].richText.contains("ff0000"));

        service.edit(0, [](Slide& s) { s.setNotes("Pause"); });

        const Slide after = service.presentation()->slideAt(0);
        QCOMPARE(after.notes(), QString("Pause"));
        QVERIFY(after.textZones() == before.textZones());
    }

    void editedPassageFollowsALaterTheme()
    {
        Service service;
        auto* passage = redLetterPassage(service.window.findChild<SettingsManager*>());
        service.model->insertItem(0, passage);
        service.edit(1, [](Slide& s) {
            auto zones = s.textZones();
            zones[1].text = "See!";
            zones[1].richText.clear();
            s.setTextZones(zones);
        });
        QCOMPARE(service.presentation()->slideAt(1).textZones()[1].text, QString("See!"));

        SlideStyle style;
        style.textColor = Qt::yellow;
        style.fontSize = 33;
        passage->setItemStyle(style);

        const auto edited = service.presentation()->slideAt(1).textZones();
        const auto untouched = service.presentation()->slideAt(0).textZones();
        for (int zone : {0, 1}) {
            QCOMPARE(edited[zone].textColor, untouched[zone].textColor);
            QCOMPARE(edited[zone].fontSize, untouched[zone].fontSize);
        }
        QCOMPARE(edited[1].text, QString("See!"));
    }

    // ---- Edits stay with their slide --------------------------------------

    void editsFollowTheirSection()
    {
        Service service;
        SlideStyle green;
        green.backgroundColor = Qt::green;
        service.item->setSlideStyleOverride(4, green);
        // The SECOND chorus: identical text to the first until edited
        service.editText(4, "last chorus");
        QCOMPARE(service.text(), QString("Song|one one b|chorus|two|last chorus"));

        const auto styled = [&service] {
            for (int i = 0; i < service.presentation()->slideCount(); ++i)
                if (service.presentation()->slideAt(i).backgroundColor() == QColor(Qt::green))
                    return i;
            return -1;
        };

        service.item->moveSongSection(3, 0);
        QCOMPARE(service.text(), QString("Song|last chorus|one one b|chorus|two"));
        QCOMPARE(styled(), 1);

        service.item->removeSongSection(1);
        QCOMPARE(service.text(), QString("Song|last chorus|chorus|two"));

        service.item->moveSongSection(0, 2);
        QCOMPARE(service.text(), QString("Song|chorus|two|last chorus"));
        QCOMPARE(styled(), 3);

        service.item->duplicateSongSection(2);
        QCOMPARE(service.text(), QString("Song|chorus|two|last chorus|last chorus"));

        service.item->setIncludeTitleSlide(false);
        QCOMPARE(service.text(), QString("chorus|two|last chorus|last chorus"));
        QCOMPARE(styled(), 2);
    }

    void editsFollowTheirSectionWhenTheLibrarySongChanges()
    {
        Service service;
        service.editText(4, "last chorus");
        service.changeLibrarySong({{"intro", "Intro", "intro"},
                                   {"verse", "Verse 1", "one"}, {"chorus", "Chorus", "chorus"},
                                   {"verse", "Verse 2", "two"}, {"chorus", "Chorus", "chorus"}});
        QCOMPARE(service.text(), QString("Song|intro|one|chorus|two|last chorus"));
    }

    /// Text edited here must not hide a correction made in the library, or land
    /// on different lyrics. Notes don't depend on the exact words.
    void libraryCorrectionReplacesTheEditedText()
    {
        Service service;
        service.edit(3, [](Slide& s) {
            s.setText("tow, edited");
            s.setNotes("Slower");
        });
        service.changeLibrarySong({{"verse", "Verse 1", "one"}, {"chorus", "Chorus", "chorus"},
                                   {"verse", "Verse 2", "corrected"}, {"chorus", "Chorus", "chorus"}});
        QCOMPARE(service.text(), QString("Song|one|chorus|corrected|chorus"));
        QCOMPARE(service.presentation()->slideAt(3).notes(), QString("Slower"));

        // Rearranging must not bring the outdated text back
        service.item->moveSongSection(2, 0);
        QCOMPARE(service.text(), QString("Song|corrected|one|chorus|chorus"));
        QCOMPARE(service.presentation()->slideAt(1).notes(), QString("Slower"));
    }

    // ---- Deleting ---------------------------------------------------------

    void deletingASongSlideDeletesOnlyThat()
    {
        Service service;
        QVERIFY(service.remove(3, QMessageBox::No).contains("Verse 2"));
        QCOMPARE(service.text(), QString("Song|one one b|chorus|two|chorus"));

        service.remove(3);
        QCOMPARE(service.text(), QString("Song|one one b|chorus|chorus"));
        service.remove(0);
        QCOMPARE(service.text(), QString("one one b|chorus|chorus"));
        QCOMPARE(service.library->getSong(service.songId).sectionCount(), 4);
    }

    void deletingMoreThanOneSlideSaysSo()
    {
        Service service(1);   // one line per slide, so Verse 1 takes two
        QCOMPARE(service.text(), QString("Song|one|one b|chorus|two|chorus"));
        const QString question = service.remove(2);
        QVERIFY2(question.contains("Verse 1") && question.contains("2"), qPrintable(question));
        QCOMPARE(service.text(), QString("Song|chorus|two|chorus"));
    }

    void deletingTheLastSectionDeletesTheSong()
    {
        Service service;
        service.changeLibrarySong({{"verse", "Verse 1", "one"}});
        const QString question = service.remove(1);
        QVERIFY2(question.contains("\"Song\""), qPrintable(question));
        QCOMPARE(service.presentation()->itemCount(), 0);
    }

    void deletingAScriptureSlideNamesThePassage()
    {
        Service service;
        service.model->insertItem(0, redLetterPassage(service.window.findChild<SettingsManager*>()));
        const QString question = service.remove(1, QMessageBox::No);
        QVERIFY2(question.contains("John 11"), qPrintable(question));
        QCOMPARE(service.presentation()->itemCount(), 2);
    }

    void deletingACustomSlideIsUnchanged()
    {
        Service service;
        service.model->insertItem(0, new CustomSlideItem(Slide("Welcome", Qt::blue, Qt::white)));
        service.remove(0);
        QCOMPARE(service.text(), QString("Song|one one b|chorus|two|chorus"));
    }

    void screenStaysOnTheSameSlideWhenAnEarlierOneIsDeleted()
    {
        Service service;
        service.presentation()->setCurrentSlideIndex(3);
        service.presentation()->removeSlide(1);
        QCOMPARE(service.presentation()->currentSlide().text(), QString("two"));
    }

    // ---- The automatic copyright slide ------------------------------------

    void copyrightSlideExplainsWhyItCannotBeChanged_data()
    {
        QTest::addColumn<QByteArray>("slot");
        QTest::newRow("edit") << QByteArray("onEditSlide");
        QTest::newRow("delete") << QByteArray("onDeleteSlide");
        QTest::newRow("auto-advance") << QByteArray("onSetSlideAutoAdvance");
    }

    void copyrightSlideExplainsWhyItCannotBeChanged()
    {
        QFETCH(QByteArray, slot);
        Service service;
        service.window.findChild<SettingsManager*>()->setShowCopyrightSlide(true);
        service.presentation()->setSettingsManager(service.window.findChild<SettingsManager*>());
        Song song = service.library->getSong(service.songId);
        song.setAuthor("Author");
        service.library->updateSong(service.songId, song);
        const int slides = service.presentation()->totalSlideCount();
        QCOMPARE(slides, 6);

        // Whatever opens instead of the explanation must not hang the test
        QTimer::singleShot(3000, [] {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                dialog->reject();
        });
        const QString message = service.answer(slot, slides - 1, QMessageBox::Ok);
        QVERIFY2(message.contains("Settings"), qPrintable(message));
        QCOMPARE(service.presentation()->totalSlideCount(), slides);
    }
};

int main(int argc, char** argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    // ControlWindow claims the "clarity-ipc" socket in the temp folder on Unix;
    // it must not take it from a real, running Clarity
    QTemporaryDir temp;
    qputenv("TMPDIR", temp.path().toLocal8Bit());

    QApplication app(argc, argv);
    isolateStorage();
    {
        // Keep unrelated pop-ups and network access out of the tests
        SettingsManager settings;
        settings.setHasCompletedMainTour(true);
        settings.setAutoCheckForUpdates(false);
        settings.setRemoteControlEnabled(false);
        settings.setShowCopyrightSlide(false);
        settings.setRedLettersEnabled(false);
    }
    SlideEditTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "SlideEditTest.moc"
