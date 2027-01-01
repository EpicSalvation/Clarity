// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * The media library and the themes: adding, changing and deleting them.
 *
 * WHY: both are used for years and collect files of the same name, copies, and
 * entries from older versions. Nothing of that may mix up or lose anything.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Control/MediaLibraryDialog.h"
#include "Control/SlideGridView.h"
#include "Control/ThemeEditorDialog.h"
#include "Control/ThemeSelectorDialog.h"
#include "Core/BibleDatabase.h"
#include "Core/CustomSlideItem.h"
#include "Core/IpcClient.h"
#include "Core/IpcServer.h"
#include "Core/MediaLibrary.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/ScriptureItem.h"
#include "Core/SettingsManager.h"
#include "Core/SlideGroupItem.h"
#include "Core/ThemeManager.h"
#include "Core/VideoThumbnailGenerator.h"

#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <functional>

using namespace Clarity;
using namespace TestSupport;

namespace {

/// Handles one dialog. Returns false if it isn't the one it waits for.
using Step = std::function<bool(QWidget*)>;

/// Runs a command that opens dialogs, which the steps handle one after another
void withDialogs(const std::function<void()>& command, QList<Step> steps)
{
    QObject context;   // nothing is handled anymore once it is gone
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &context, [&steps] {
        QWidget* modal = QApplication::activeModalWidget();
        if (!modal || steps.isEmpty())
            return;
        // Removed first, because the step may open the next dialog
        const Step step = steps.takeFirst();
        if (!step(modal))
            steps.prepend(step);
    }, Qt::QueuedConnection);   // so that the timer runs on inside the step
    QTimer::singleShot(4000, &timer, [&steps] {
        steps.clear();
        QStringList open;
        while (QWidget* modal = QApplication::activeModalWidget()) {
            auto* box = qobject_cast<QMessageBox*>(modal);
            open << (box ? box->text() : modal->windowTitle());
            modal->close();
        }
        QFAIL(qPrintable("unexpected dialog: " + open.join(", ")));
    });
    timer.start(10);
    command();
    QVERIFY2(steps.isEmpty(), "not all dialogs appeared");
}

QPushButton* button(const QWidget* dialog, const QString& text)
{
    for (QPushButton* button : dialog->findChildren<QPushButton*>())
        if (button->text() == text)
            return button;
    return nullptr;
}

/// In the theme editor: changes something and presses the button
Step inEditor(const std::function<void(ThemeEditorDialog*)>& change, const QString& press = "Save")
{
    return [=](QWidget* modal) {
        auto* editor = qobject_cast<ThemeEditorDialog*>(modal);
        if (!editor)
            return false;
        change(editor);
        button(editor, press)->click();
        return true;
    };
}

Step answer(QMessageBox::StandardButton answer, QString* text = nullptr)
{
    return [=](QWidget* modal) {
        auto* box = qobject_cast<QMessageBox*>(modal);
        if (!box)
            return false;
        if (text)
            *text = box->text();
        box->button(answer)->click();
        return true;
    };
}

void setName(ThemeEditorDialog* editor, const QString& name)
{
    for (QLineEdit* edit : editor->findChildren<QLineEdit*>())
        if (edit->placeholderText().contains("theme name"))
            edit->setText(name);
}

QSpinBox* bodySize(ThemeEditorDialog* editor)
{
    for (QSpinBox* box : editor->findChildren<QSpinBox*>())
        if (box->suffix() == " pt" && box->maximum() == 96)
            return box;
    return nullptr;
}

void selectTheme(const QWidget* dialog, const QString& name)
{
    auto* list = dialog->findChild<QListWidget*>();
    const auto items = list->findItems(name, Qt::MatchExactly);
    QVERIFY2(items.size() == 1, qPrintable(name));
    list->setCurrentItem(items.first());
}

Step chooseTheme(const QString& name, bool forAll = false)
{
    return [=](QWidget* modal) {
        auto* selector = qobject_cast<ThemeSelectorDialog*>(modal);
        if (!selector)
            return false;
        selectTheme(selector, name);
        selector->findChild<QCheckBox*>()->setChecked(forAll);
        button(selector, "Apply")->click();
        return true;
    };
}

Theme custom(const QString& name, const QColor& background = Qt::darkGreen)
{
    Theme theme(name, "Made for a test");
    theme.setBackgroundColor(background);
    return theme;
}

void writeThemes(const QJsonArray& themes)
{
    QVERIFY(writeFile(configDir() + "/themes.json",
                      QJsonDocument(QJsonObject{{"version", "1.0"}, {"themes", themes}}).toJson()));
}

} // namespace

class MediaThemeTest : public QObject {
    Q_OBJECT

private:
    QTemporaryDir* m_folder = nullptr;

    QString file(const QString& name, const QByteArray& content)
    {
        const QString path = m_folder->filePath(name);
        writeFile(path, content);
        return path;
    }
    QString picture(const QString& name, const QColor& color)
    {
        QImage image(40, 30, QImage::Format_RGB32);
        image.fill(color);
        image.save(m_folder->filePath(name));
        return m_folder->filePath(name);
    }

private slots:
    void init()
    {
        wipeStorage();
        QSettings(QCoreApplication::organizationName(), QCoreApplication::applicationName()).clear();
        SettingsManager().setRemoteControlEnabled(false);   // all would want the same port
        m_folder = new QTemporaryDir;
    }
    void cleanup() { delete m_folder; }

    // ---- Adding media ------------------------------------------------------

    void copiesAreStoredOnce()
    {
        MediaLibrary library;
        const QString first = library.addImage(file("sky.png", "picture"));
        QCOMPARE(library.addImage(file("sky.png", "picture")), first);
        QCOMPARE(library.addImage(file("copy of sky.png", "picture")), first);
        QCOMPARE(library.addImage(first), first);   // chosen from the library's own folder
        QCOMPARE(library.getImages().size(), 1);
    }

    void sameNameOtherPicture()
    {
        MediaLibrary library;
        QStringList paths;
        for (const char* content : {"one", "two", "three"})
            paths << library.addImage(file("sky.png", content));
        QCOMPARE(QSet<QString>(paths.begin(), paths.end()).size(), 3);

        MediaLibrary restarted;
        QCOMPARE(restarted.getImages().size(), 3);
        QCOMPARE(readFile(paths[0]), "one");
        QCOMPARE(readFile(paths[1]), "two");
        QCOMPARE(readFile(paths[2]), "three");
    }

    /// Uncompressed pictures are all equally big, and often start with the
    /// same color. The second one was replaced by the first.
    void similarPicturesAreNotMixedUp()
    {
        QByteArray content(200000, '\0');
        MediaLibrary library;
        const QString first = library.addImage(file("slide1.bmp", content));
        content[150000] = 'x';
        const QString second = library.addImage(file("slide2.bmp", content));
        QVERIFY(first != second);
        QCOMPARE(readFile(second), content);
    }

    /// With "All Files", a video can be picked as an image
    void videoAddedAsImageByMistake()
    {
        MediaLibrary library;
        library.addImage(file("waves.mp4", "video"));
        const QString video = library.addVideo(file("waves.mp4", "video"));
        QCOMPARE(library.getVideos().size(), 1);
        QCOMPARE(library.getVideos().first().libraryPath, video);
    }

    void unusualNames_data()
    {
        QTest::addColumn<QString>("name");
        for (const char* name : {"Ostern f\xc3\xbcr alle.PNG", "\xe5\xa4\xa9\xe7\xa9\xba.jpg",
                                 "v1.2 final.jpeg", "no extension", "100% & more#.png"})
            QTest::newRow(name) << QString::fromUtf8(name);
    }
    void unusualNames()
    {
        QFETCH(QString, name);
        const QString path = MediaLibrary().addImage(file(name, "picture"));
        MediaLibrary restarted;
        QCOMPARE(restarted.getImages().size(), 1);
        QCOMPARE(restarted.getImages().first().filename, name);
        QCOMPARE(restarted.getImages().first().libraryPath, path);
        QCOMPARE(readFile(path), "picture");
    }

    void missingFileIsNotAdded()
    {
        MediaLibrary library;
        QCOMPARE(library.addImage(m_folder->filePath("gone.png")), QString());
        QCOMPARE(library.addImage(m_folder->path()), QString());
        QVERIFY(library.getImages().isEmpty());
    }

    /// The index has absolute paths. With another user name, or on a new
    /// computer, the library was empty, and the next import made that final.
    void libraryMovedToAnotherComputer()
    {
        const QString path = MediaLibrary().addImage(picture("sky.png", Qt::blue));
        const QString index = appDataDir() + "/MediaLibrary/index.json";
        QByteArray json = readFile(index);
        json.replace(appDataDir().toUtf8(), "C:/Users/someone else/AppData/Roaming/Clarity");
        QVERIFY(writeFile(index, json));

        MediaLibrary library;
        QCOMPARE(library.getImages().size(), 1);
        QCOMPARE(library.getImages().first().libraryPath, path);
    }

    // ---- Deleting media ----------------------------------------------------

    void deletedMediaStaysDeleted()
    {
        MediaLibrary library;
        const QString path = library.addImage(file("sky.png", "one"));
        const QString other = library.addImage(file("sea.png", "two"));
        QVERIFY(library.removeMedia(path));
        QVERIFY(!QFile::exists(path));
        QVERIFY(!library.removeMedia(path));
        QVERIFY(!library.removeMedia(m_folder->filePath("sky.png")));   // not in the library
        QVERIFY(QFile::exists(m_folder->filePath("sky.png")));

        MediaLibrary restarted;
        QCOMPARE(restarted.getImages().size(), 1);
        QCOMPARE(restarted.getImages().first().libraryPath, other);
        QVERIFY(!restarted.addImage(file("sky.png", "one")).isEmpty());   // can be added again
        QCOMPARE(restarted.getImages().size(), 2);
    }

    /// Files from a CD or a protected folder are write-protected
    void writeProtectedFileCanBeDeleted()
    {
        const QString source = file("sky.png", "picture");
        QFile::setPermissions(source, QFile::ReadOwner | QFile::ReadUser);
        MediaLibrary library;
        const QString path = library.addImage(source);
        QFile::setPermissions(source, QFile::ReadOwner | QFile::WriteOwner);
        QVERIFY(!path.isEmpty());
        QVERIFY(library.removeMedia(path));
        QVERIFY(!QFile::exists(path));
    }

    void fileThatIsAlreadyGoneCanBeDeleted()
    {
        MediaLibrary library;
        const QString path = library.addImage(file("sky.png", "picture"));
        QVERIFY(QFile::remove(path));
        QVERIFY(library.removeMedia(path));
        QVERIFY(library.getImages().isEmpty());
    }

    /// Slides contain their pictures, but only the path of a video
    void warningBeforeDeleting()
    {
        MediaLibrary library;
        library.addImage(picture("sky.png", Qt::blue));
        library.addVideo(file("waves.mp4", "video"));
        QString forImage, forVideo;
        for (const auto type : {MediaLibrary::Image, MediaLibrary::Video}) {
            MediaLibraryDialog dialog(&library, type, nullptr);
            auto* list = dialog.findChild<QListWidget*>();
            QCOMPARE(list->count(), 1);
            list->setCurrentRow(0);
            QString& text = type == MediaLibrary::Image ? forImage : forVideo;
            withDialogs([&] { button(&dialog, "Delete")->click(); }, {answer(QMessageBox::No, &text)});
            QCOMPARE(list->count(), 1);
            withDialogs([&] { button(&dialog, "Delete")->click(); }, {answer(QMessageBox::Yes)});
            QCOMPARE(list->count(), 0);
        }
        QVERIFY(forImage.contains("will not affect slides"));
        QVERIFY2(forVideo.contains("will lose their background"), qPrintable(forVideo));
        QVERIFY(library.getImages().isEmpty() && library.getVideos().isEmpty());
    }

    void videoOfTheOpenPresentationIsPointedOut()
    {
        ControlWindow window;
        QMetaObject::invokeMethod(&window, "newPresentation", Qt::DirectConnection);
        auto* library = window.findChild<MediaLibrary*>();
        const QString used = library->addVideo(file("waves.mp4", "one"));
        library->addVideo(file("sky.mp4", "two"));
        Slide slide;
        slide.setBackgroundType(Slide::Video);
        slide.setBackgroundVideoPath(used);
        window.findChild<PresentationModel*>()->insertItem(1, new SlideGroupItem("Group", {Slide(), slide}));

        MediaLibraryDialog dialog(library, MediaLibrary::Video, nullptr);
        auto* list = dialog.findChild<QListWidget*>();
        QCOMPARE(list->count(), 2);
        for (int i = 0; i < 2; ++i) {
            list->setCurrentRow(i);
            QString text;
            withDialogs([&] { button(&dialog, "Delete")->click(); }, {answer(QMessageBox::No, &text)});
            QCOMPARE(text.contains("open presentation"), list->item(i)->data(Qt::UserRole).toString() == used);
        }
    }

    /// After deleting sky.mp4, another sky.mp4 gets the same path
    void thumbnailOfAReplacedVideo()
    {
        VideoThumbnailGenerator generator;
        const QString path = file("sky.mp4", "one");
        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(QMetaObject::invokeMethod(&generator, "onThumbnailGenerated", Qt::DirectConnection,
                                          Q_ARG(QString, QDir::toNativeSeparators(path)), Q_ARG(QImage, image)));
        QVERIFY(generator.hasCachedThumbnail(path));

        QFile video(path);
        QVERIFY(video.open(QIODevice::ReadWrite));
        QVERIFY(video.setFileTime(QDateTime::currentDateTime().addDays(-3), QFile::FileModificationTime));
        video.close();
        QVERIFY(!generator.hasCachedThumbnail(path));
    }

    // ---- themes.json -------------------------------------------------------

    void themesAreKept()
    {
        const Theme ocean = ThemeManager().getTheme("Ocean");
        Theme theme = ocean;
        theme.setName("Mine");
        {
            ThemeManager manager;
            manager.addTheme(theme);
            manager.saveCustomThemes();
        }
        QJsonObject expected = theme.toJson();
        expected["isBuiltIn"] = false;
        QCOMPARE(ThemeManager().getTheme("Mine").toJson(), expected);
    }

    /// Unreadable colors became black text, and a size of 0 made it invisible
    void damagedValues()
    {
        QJsonObject json = custom("Mine").toJson();
        for (const char* key : {"backgroundColor", "textColor", "accentColor", "dropShadowColor"})
            json[key] = "blurple";
        json["titleFontSize"] = -5;
        json["bodyFontSize"] = 0;
        json["backgroundType"] = "gradient";
        json["gradientStops"] = QJsonArray{QJsonObject{{"position", 0.0}, {"color", "nope"}},
                                           QJsonObject{{"position", 1.0}, {"color", 7}}};
        writeThemes({json});

        const Theme theme = ThemeManager().getTheme("Mine");
        QCOMPARE(theme.textColor(), QColor("#ffffff"));
        QCOMPARE(theme.backgroundColor(), QColor("#1e3a8a"));
        QCOMPARE(theme.accentColor(), QColor("#fbbf24"));
        QCOMPARE(theme.dropShadowColor(), QColor("#000000"));
        QCOMPARE(theme.titleFontSize(), 72);
        QCOMPARE(theme.bodyFontSize(), 48);
        for (const GradientStop& stop : theme.gradientStops())
            QVERIFY(stop.color.isValid());
    }

    void damagedGradientOfOldVersions()
    {
        QJsonObject json = custom("Mine").toJson();
        json.remove("gradientStops");
        json["gradientStartColor"] = json["gradientEndColor"] = "nope";
        writeThemes({json});
        const Theme theme = ThemeManager().getTheme("Mine");
        QVERIFY(theme.gradientStartColor().isValid() && theme.gradientEndColor().isValid());
    }

    /// An update can bring a built-in theme with the name of a custom one,
    /// which then couldn't be used, edited or deleted anymore
    void themesOfTheSameName()
    {
        writeThemes({custom("Ocean", Qt::red).toJson(), custom("Mine", Qt::green).toJson(),
                     custom("Mine", Qt::yellow).toJson()});
        ThemeManager manager;
        QCOMPARE(manager.customThemes().size(), 3);
        const QStringList names = manager.themeNames();
        QCOMPARE(QSet<QString>(names.begin(), names.end()).size(), names.size());
        QList<QColor> colors;
        for (const QString& name : manager.customThemeNames())
            colors << manager.getTheme(name).backgroundColor();
        QCOMPARE(colors, QList<QColor>({Qt::red, Qt::green, Qt::yellow}));
        QCOMPARE(manager.customThemeNames()[1], "Mine");
        QVERIFY(manager.getTheme("Ocean").isBuiltIn());
    }

    // ---- The theme editor --------------------------------------------------

    void savingWithoutChangesKeepsEverything_data()
    {
        QTest::addColumn<Theme>("theme");
        for (const Theme& theme : ThemeManager().builtInThemes())
            QTest::newRow(qPrintable(theme.name())) << theme;
        Theme font = custom("Font of another computer");
        font.setFontFamily("Not Installed Sans");
        QTest::newRow("missing font") << font;
        Theme gradient = custom("Solid, gradient kept");
        gradient.setGradientStops({GradientStop(0.25, Qt::red), GradientStop(0.5, Qt::green),
                                   GradientStop(1.0, Qt::blue)});
        gradient.setGradientAngle(20);
        QTest::newRow("gradient not in use") << gradient;
    }
    void savingWithoutChangesKeepsEverything()
    {
        QFETCH(Theme, theme);
        theme.setBuiltIn(false);
        SettingsManager settings;
        ThemeEditorDialog editor(&settings, theme);
        QCOMPARE(editor.theme().toJson(), theme.toJson());
    }

    void editing()
    {
        ThemeManager manager;
        SettingsManager settings;
        manager.addTheme(custom("Mine"));
        ThemeSelectorDialog selector(&manager, &settings);
        selectTheme(&selector, "Mine");

        // Canceled
        withDialogs([&] { button(&selector, "Edit")->click(); },
                    {inEditor([](auto* e) { bodySize(e)->setValue(33); }, "Cancel")});
        QCOMPARE(manager.getTheme("Mine").bodyFontSize(), 48);

        withDialogs([&] { button(&selector, "Edit")->click(); },
                    {inEditor([](auto* e) { bodySize(e)->setValue(33); })});
        QCOMPARE(ThemeManager().getTheme("Mine").bodyFontSize(), 33);
        QCOMPARE(selector.selectedTheme().name(), "Mine");

        // Renamed
        withDialogs([&] { button(&selector, "Edit")->click(); },
                    {inEditor([](auto* e) { setName(e, "Yours"); })});
        QCOMPARE(ThemeManager().customThemeNames(), QStringList("Yours"));
        QCOMPARE(ThemeManager().getTheme("Yours").bodyFontSize(), 33);
        QCOMPARE(selector.selectedTheme().name(), "Yours");
    }

    void renamingKeepsThePlaceInTheList()
    {
        ThemeManager manager;
        SettingsManager settings;
        for (const char* name : {"A", "B", "C"})
            manager.addTheme(custom(name));
        ThemeSelectorDialog selector(&manager, &settings);
        selectTheme(&selector, "A");
        withDialogs([&] { button(&selector, "Edit")->click(); },
                    {inEditor([](auto* e) { setName(e, "Z"); })});
        QCOMPARE(ThemeManager().customThemeNames(), QStringList({"Z", "B", "C"}));
    }

    /// "Please choose a different name", but everything entered was gone
    void nameThatIsTaken_data()
    {
        QTest::addColumn<QString>("command");
        QTest::addColumn<QString>("save");
        QTest::newRow("new") << "New" << "Create";
        QTest::newRow("edit") << "Edit" << "Save";
        QTest::newRow("duplicate") << "Duplicate" << "Save";
    }
    void nameThatIsTaken()
    {
        QFETCH(QString, command);
        QFETCH(QString, save);
        ThemeManager manager;
        SettingsManager settings;
        manager.addTheme(custom("Mine"));
        ThemeSelectorDialog selector(&manager, &settings);
        selectTheme(&selector, "Mine");
        withDialogs([&] { button(&selector, command)->click(); }, {
            inEditor([](auto* e) { setName(e, "Ocean"); bodySize(e)->setValue(33); }, save),
            answer(QMessageBox::Ok),
            inEditor([](auto* e) { setName(e, "Free"); }, save)});
        QCOMPARE(ThemeManager().getTheme("Free").bodyFontSize(), 33);
        QCOMPARE(ThemeManager().hasTheme("Mine"), command != "Edit");
    }

    void nameIsRequired()
    {
        ThemeManager manager;
        SettingsManager settings;
        ThemeSelectorDialog selector(&manager, &settings);
        withDialogs([&] { button(&selector, "New")->click(); }, {
            inEditor([](auto* e) { setName(e, "  "); }, "Create"), answer(QMessageBox::Ok),
            inEditor([](auto*) {}, "Cancel")});
        QVERIFY(manager.customThemes().isEmpty());
    }

    void duplicating()
    {
        ThemeManager manager;
        SettingsManager settings;
        ThemeSelectorDialog selector(&manager, &settings);
        selectTheme(&selector, "Plain Black");
        QVERIFY(!button(&selector, "Edit")->isEnabled());
        QVERIFY(!button(&selector, "Delete")->isEnabled());
        for (int i = 0; i < 2; ++i) {
            selectTheme(&selector, "Plain Black");
            withDialogs([&] { button(&selector, "Duplicate")->click(); }, {inEditor([](auto*) {})});
        }
        QCOMPARE(ThemeManager().customThemeNames(),
                 QStringList({"Plain Black Copy", "Plain Black Copy 2"}));
        QVERIFY(button(&selector, "Edit")->isEnabled());
    }

    void deleting()
    {
        ThemeManager manager;
        SettingsManager settings;
        manager.addTheme(custom("Mine"));
        manager.addTheme(custom("Yours"));
        ThemeSelectorDialog selector(&manager, &settings);
        selectTheme(&selector, "Mine");
        withDialogs([&] { button(&selector, "Delete")->click(); }, {answer(QMessageBox::No)});
        QCOMPARE(manager.customThemes().size(), 2);
        withDialogs([&] { button(&selector, "Delete")->click(); }, {answer(QMessageBox::Yes)});
        QCOMPARE(ThemeManager().customThemeNames(), QStringList("Yours"));
    }

    /// Scripture uses the first theme then, which nobody would expect
    void deletingTheThemeForScriptureIsPointedOut()
    {
        ThemeManager themes;
        themes.addTheme(custom("Mine"));
        themes.addTheme(custom("Other"));
        SettingsManager settings;
        settings.setScriptureThemeOverrideName("Mine");
        const auto question = [&](const QString& name) {
            ThemeSelectorDialog dialog(&themes, &settings);
            selectTheme(&dialog, name);
            QString text;
            withDialogs([&] { button(&dialog, "Delete")->click(); }, {answer(QMessageBox::No, &text)});
            return text;
        };
        QVERIFY(!question("Mine").contains("scripture"));   // chosen, but turned off
        settings.setScriptureThemeOverride(true);
        QVERIFY(!question("Other").contains("scripture"));
        const QString text = question("Mine");
        QVERIFY2(text.contains("scripture") && text.contains(themes.allThemes().first().name()), qPrintable(text));
        QVERIFY(themes.hasTheme("Mine"));
    }

    /// Scripture silently changed to the first theme in the list
    void renamingTheThemeForScripture()
    {
        ThemeManager manager;
        SettingsManager settings;
        manager.addTheme(custom("Mine"));
        settings.setScriptureThemeOverrideName("Mine");
        ThemeSelectorDialog selector(&manager, &settings);
        selectTheme(&selector, "Mine");
        withDialogs([&] { button(&selector, "Edit")->click(); },
                    {inEditor([](auto* e) { setName(e, "Yours"); })});
        QCOMPARE(settings.scriptureThemeOverrideName(), "Yours");
    }

    // ---- Applying themes ---------------------------------------------------

    /// A slide that took its background from the one before kept doing so
    void themeReplacesTheInheritedBackground_data()
    {
        QTest::addColumn<QString>("command");
        QTest::addColumn<bool>("forAll");
        QTest::addColumn<int>("slide");
        for (int slide : {1, 2}) {
            const QByteArray where = slide == 1 ? "single slide, " : "group, ";
            QTest::newRow(where + "apply theme") << "onApplyTheme" << false << slide;
            QTest::newRow(where + "for all") << "onApplyTheme" << true << slide;
            QTest::newRow(where + "to slide") << "onApplyThemeToSlide" << false << slide;
            QTest::newRow(where + "to group") << "onApplyThemeToGroup" << false << slide;
        }
    }
    void themeReplacesTheInheritedBackground()
    {
        QFETCH(QString, command);
        QFETCH(bool, forAll);
        QFETCH(int, slide);
        ControlWindow window;
        window.show();
        QMetaObject::invokeMethod(&window, "newPresentation", Qt::DirectConnection);
        auto* model = window.findChild<PresentationModel*>();
        Slide inherits("text", Qt::red, Qt::white);
        inherits.setHasExplicitBackground(false);
        model->updateSlide(0, Slide("first", Qt::red, Qt::white));
        model->insertItem(1, new CustomSlideItem(inherits));
        model->insertItem(2, new SlideGroupItem("Group", {inherits, inherits}));
        QCOMPARE(model->presentation()->resolvedSlideAt(slide).backgroundColor(), QColor(Qt::red));
        auto* list = window.findChild<QListView*>("playlistView");
        const QModelIndex item = list->model()->index(slide, 0);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualRect(item).center());
        auto* grid = window.findChild<SlideGridView*>();
        for (int row = 0; row < grid->model()->rowCount(); ++row) {
            if (grid->model()->index(row, 0).data(PresentationModel::TextRole) == "text") {
                grid->setCurrentIndex(grid->model()->index(row, 0));
                break;
            }
        }
        QCOMPARE(grid->currentIndex().data(PresentationModel::TextRole).toString(), "text");
        withDialogs([&] { QMetaObject::invokeMethod(&window, qPrintable(command), Qt::DirectConnection); },
                    {chooseTheme("Plain Black", forAll)});
        QCOMPARE(model->presentation()->resolvedSlideAt(slide).backgroundColor(), QColor(Qt::black));
        QCOMPARE(model->presentation()->resolvedSlideAt(0).backgroundColor(),
                 QColor(forAll ? Qt::black : Qt::red));
    }

    /// The theme was applied again after each edit, which undid it
    void singleSlideCanBeEditedAfterATheme()
    {
        Presentation presentation;
        auto* item = new CustomSlideItem(Slide("text", Qt::red, Qt::white));
        presentation.addItem(item);
        item->setItemStyle(custom("Mine").toSlideStyle());
        Slide slide = presentation.getSlide(0);
        QCOMPARE(slide.backgroundColor(), QColor(Qt::darkGreen));
        slide.setBackgroundColor(Qt::yellow);
        slide.setFontSize(99);
        presentation.updateSlide(0, slide);
        QCOMPARE(presentation.getSlide(0).backgroundColor(), QColor(Qt::yellow));
        QCOMPARE(presentation.getSlide(0).fontSize(), 99);
    }

    /// The screen kept the old look until some later, unrelated change
    void editingTheThemeOnScreen()
    {
        {
            ThemeManager manager;
            manager.addTheme(custom("Mine"));
            manager.saveCustomThemes();
            SettingsManager settings;
            settings.setScriptureThemeOverride(true);
            settings.setScriptureThemeOverrideName("Mine");
        }
        ControlWindow window;
        window.show();
        QMetaObject::invokeMethod(&window, "newPresentation", Qt::DirectConnection);
        auto* model = window.findChild<PresentationModel*>();
        // A copy, because opening a Bible can upgrade the file
        const QString biblePath = m_folder->filePath("bible.db");
        QVERIFY(QFile::copy(CLARITY_STOCK_BIBLE, biblePath));
        QVERIFY(QFile::setPermissions(biblePath, QFile::ReadOwner | QFile::WriteOwner));
        BibleDatabase bible;
        QVERIFY(bible.initialize(biblePath));
        model->insertItem(0, new ScriptureItem("John 11:35", "KJV", &bible));

        QJsonObject last;
        IpcClient output("output");
        connect(&output, &IpcClient::messageReceived, &window, [&last](const QJsonObject& message) {
            if (message["type"] == "slideData")
                last = message["slide"].toObject();
        });
        output.connectToServer();
        QTRY_VERIFY(window.findChild<IpcServer*>()->hasClientType("output"));
        QMetaObject::invokeMethod(&window, "gotoFirstSlide", Qt::DirectConnection);
        QTRY_COMPARE(last["fontSize"].toInt(), 48);

        withDialogs([&] { QMetaObject::invokeMethod(&window, "onManageThemes", Qt::DirectConnection); }, {
            [](QWidget* modal) {
                if (!qobject_cast<ThemeSelectorDialog*>(modal))
                    return false;
                selectTheme(modal, "Mine");
                QTimer::singleShot(0, button(modal, "Edit"), &QPushButton::click);
                return true;
            },
            inEditor([](auto* e) { bodySize(e)->setValue(33); }),
            [](QWidget* modal) {
                if (!qobject_cast<ThemeSelectorDialog*>(modal))
                    return false;
                modal->close();
                return true;
            }});
        QTRY_COMPARE_WITH_TIMEOUT(last["fontSize"].toInt(), 33, 2000);
    }
};

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    isolateStorage();
    MediaThemeTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "MediaThemeTest.moc"
