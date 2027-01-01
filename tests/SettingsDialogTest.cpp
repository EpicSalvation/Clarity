// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * The saved settings, and the dialogs for settings, songs and slides.
 *
 * WHY: a dialog shows more than the user came to change. OK must keep all the
 * rest as it was, even what the dialog can't show, and Cancel must keep all.
 */

#include "TestSupport.h"

#include "Confidence/ConfidenceDisplay.h"
#include "Control/AppStyle.h"
#include "Control/ControlWindow.h"
#include "Control/LivePreviewWidget.h"
#include "Control/SettingsDialog.h"
#include "Control/SlideEditorDialog.h"
#include "Control/SlideGridView.h"
#include "Control/SongEditorDialog.h"
#include "Control/SongLibraryDialog.h"
#include "Core/UndoManager.h"
#include "Core/BibleDatabase.h"
#include "Core/IpcClient.h"
#include "Core/IpcServer.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/ScriptureItem.h"
#include "Core/SettingsManager.h"
#include "Core/SlideGroupItem.h"
#include "Core/SongItem.h"
#include "Core/SongLibrary.h"
#include "Core/ThemeManager.h"

#include <QFontDatabase>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QGroupBox>
#include <QImage>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <QTextEdit>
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

Step answer(QMessageBox::StandardButton answer)
{
    return [=](QWidget* modal) {
        auto* box = qobject_cast<QMessageBox*>(modal);
        if (!box)
            return false;
        box->button(answer)->click();
        return true;
    };
}

/// A button or checkbox, by its text
template <typename T>
T* byText(const QWidget* dialog, const QString& text)
{
    for (T* widget : dialog->findChildren<T*>())
        if (widget->text().contains(text))
            return widget;
    qFatal("no widget \"%s\"", qPrintable(text));
}

template <typename T>
T* byPlaceholder(const QWidget* dialog, const QString& text)
{
    for (T* widget : dialog->findChildren<T*>())
        if (widget->placeholderText().contains(text))
            return widget;
    qFatal("no field \"%s\"", qPrintable(text));
}

/// The list that offers @p data
QComboBox* comboWith(const QWidget* dialog, const QVariant& data)
{
    for (QComboBox* box : dialog->findChildren<QComboBox*>())
        if (box->findData(data) >= 0)
            return box;
    qFatal("no list with \"%s\"", qPrintable(data.toString()));
}

void press(const QWidget* dialog, QDialogButtonBox::StandardButton button)
{
    dialog->findChild<QDialogButtonBox*>()->button(button)->click();
}

/// In the settings: does something and presses OK or Cancel
Step inSettings(const std::function<void(SettingsDialog*)>& change,
                QDialogButtonBox::StandardButton button = QDialogButtonBox::Ok)
{
    return [=](QWidget* modal) {
        auto* dialog = qobject_cast<SettingsDialog*>(modal);
        if (!dialog)
            return false;
        change(dialog);
        press(dialog, button);
        return true;
    };
}

/// In the song editor: does something and presses a button
Step inSongEditor(const std::function<void(SongEditorDialog*)>& change, const QString& button = "OK")
{
    return [=](QWidget* modal) {
        auto* dialog = qobject_cast<SongEditorDialog*>(modal);
        if (!dialog)
            return false;
        change(dialog);
        byText<QPushButton>(dialog, button)->click();
        return true;
    };
}

void checkWidths(const QWidget* dialog)
{
    int checked = 0;
    for (QScrollArea* area : dialog->findChildren<QScrollArea*>()) {
        if (!area->isVisible())
            continue;
        ++checked;
        QVERIFY2(area->widget()->minimumSizeHint().width() <= area->viewport()->width(),
                 qPrintable(QString("%1 > %2").arg(area->widget()->minimumSizeHint().width())
                                .arg(area->viewport()->width())));
    }
    QVERIFY(checked > 0);
}

/// Everything that is stored
QVariantMap stored()
{
    QSettings settings(QCoreApplication::organizationName(), QCoreApplication::applicationName());
    QVariantMap all;
    for (const QString& key : settings.allKeys())
        all[key] = settings.value(key);
    return all;
}

void store(const QString& key, const QVariant& value)
{
    QSettings settings(QCoreApplication::organizationName(), QCoreApplication::applicationName());
    settings.setValue(key, value);
}

/// The fields of a dialog that hold a value, without the parts of other fields
QList<QWidget*> fields(const QWidget* dialog)
{
    QList<QWidget*> result;
    for (QWidget* widget : dialog->findChildren<QWidget*>()) {
        const bool part = qobject_cast<QAbstractSpinBox*>(widget->parentWidget())
                       || qobject_cast<QComboBox*>(widget->parentWidget());
        if (!part && (qobject_cast<QCheckBox*>(widget) || qobject_cast<QComboBox*>(widget)
                      || qobject_cast<QSpinBox*>(widget) || qobject_cast<QLineEdit*>(widget)))
            result << widget;
    }
    return result;
}

QStringList values(const QWidget* dialog)
{
    QStringList result;
    for (QWidget* field : fields(dialog)) {
        if (auto* check = qobject_cast<QCheckBox*>(field))
            result << QString("%1: %2").arg(check->text()).arg(check->isChecked());
        else if (auto* combo = qobject_cast<QComboBox*>(field))
            result << combo->currentText();
        else if (auto* spin = qobject_cast<QSpinBox*>(field))
            result << QString::number(spin->value());
        else if (auto* edit = qobject_cast<QLineEdit*>(field))
            result << edit->text();
    }
    return result;
}

void changeEverything(const QWidget* dialog)
{
    for (QWidget* field : fields(dialog)) {
        if (auto* check = qobject_cast<QCheckBox*>(field))
            check->toggle();
        else if (auto* combo = qobject_cast<QComboBox*>(field))
            combo->setCurrentIndex(combo->currentIndex() == 0 ? combo->count() - 1 : 0);
        else if (auto* spin = qobject_cast<QSpinBox*>(field))
            spin->setValue(spin->value() + 1);
        else if (auto* edit = qobject_cast<QLineEdit*>(field))
            edit->setText("98765");
    }
}

Slide plain(const QString& text)
{
    Slide slide;
    slide.setText(text);
    return slide;
}

QByteArray picture(const QColor& color)
{
    QImage image(8, 8, QImage::Format_RGB32);
    image.fill(color);
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return buffer.data();
}

Song hymn(const QString& title = "Hymn")
{
    Song song;
    song.setTitle(title);
    song.setAuthor("Author");
    song.setCopyright("Public Domain");
    song.setCcliNumber("1234");
    song.setSections({{"verse", "Verse 1", "one"}, {"chorus", "Chorus", "two"},
                      {"bridge", "Bridge", "three"}});
    return song;
}

QString sections(const Song& song)
{
    QStringList result;
    for (const SongSection& section : song.sections())
        result << section.type + "/" + section.label + "/" + section.text;
    return result.join(" | ");
}

QListWidget* sectionList(SongEditorDialog* editor) { return editor->findChild<QListWidget*>(); }

/// Whether a color can be seen in a widget
/// The platform the tests run on has no fonts on Windows. It draws a box for each
/// letter, and nothing at all in a small preview. Loads the font slides use.
void loadArial()
{
#ifdef Q_OS_WIN
    const QString file = qEnvironmentVariable("SystemRoot") + "/Fonts/arial.ttf";
    QVERIFY(QFontDatabase::addApplicationFont(file) >= 0);
#endif
}

/// How much the most red (or green) pixel differs from a gray one. Text in a small
/// preview is blended with the background, so the exact color isn't found there.
int strongest(QWidget* widget, int (QColor::*channel)() const)
{
    const QImage image = widget->grab().toImage();
    int most = 0;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            const int others = c.red() + c.green() + c.blue() - (c.*channel)();
            most = qMax(most, (c.*channel)() - others / 2);
        }
    return most;
}

bool shows(QWidget* widget, const QColor& color)
{
    const QImage image = widget->grab().toImage();
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (image.pixelColor(x, y) == color)
                return true;
    return false;
}

/// A control window with a presentation
class Service {
public:
    Service()
    {
        SettingsManager().setHasCompletedSettingsTour(true);
        window.resize(1200, 800);
        window.show();
        QMetaObject::invokeMethod(&window, "newPresentation", Qt::DirectConnection);
        model = window.findChild<PresentationModel*>();
        settings = window.findChild<SettingsManager*>();
        library = window.findChild<SongLibrary*>();
        model->updateSlide(0, plain("Welcome"));
    }

    Presentation* presentation() const { return model->presentation(); }
    PresentationItem* item(int index) const { return presentation()->itemAt(index); }
    void add(PresentationItem* item) { model->insertItem(presentation()->itemCount(), item); }
    SongItem* addSong()
    {
        auto* item = new SongItem(library->addSong(hymn()), library);
        item->setSettingsManager(settings);
        add(item);
        return item;
    }
    /// Saves it and opens it again, so that nothing is unsaved
    void reopen()
    {
        QTemporaryDir folder;
        const QString path = folder.filePath("Sunday.cly");
        QVERIFY(writeFile(path, QJsonDocument(presentation()->toJson()).toJson()));
        withDialogs([&] { window.openFromOutside(path); }, {answer(QMessageBox::Discard)});
        QTest::qWait(20);
        QVERIFY(!window.windowTitle().endsWith('*'));
    }

    SlideGridView* grid() const { return window.findChild<SlideGridView*>(); }
    void select(int itemIndex, int slide)
    {
        QTest::qWait(20);
        auto* list = window.findChild<QListView*>("playlistView");
        const QRect rect = list->visualRect(list->model()->index(itemIndex, 0));
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, rect.center());
        QTest::qWait(20);
        grid()->setCurrentIndex(grid()->model()->index(slide, 0));
    }
    /// What the audience would see
    Slide shown(int itemIndex, int slide) const
    {
        return presentation()->resolvedSlideAt(
            presentation()->flatIndexForPosition(itemIndex, slide));
    }
    void command(const char* slot) { QMetaObject::invokeMethod(&window, slot, Qt::DirectConnection); }
    void changeSettings(const std::function<void(SettingsDialog*)>& change,
                        QDialogButtonBox::StandardButton button = QDialogButtonBox::Ok)
    {
        withDialogs([&] { command("onSettings"); }, {inSettings(change, button)});
        QTest::qWait(20);
    }

    ControlWindow window;
    PresentationModel* model = nullptr;
    SettingsManager* settings = nullptr;
    SongLibrary* library = nullptr;
};

} // namespace

class SettingsDialogTest : public QObject {
    Q_OBJECT

private:
    /// KJV, as a copy, because opening a Bible can upgrade the file
    static void openBible(BibleDatabase& bible, const QTemporaryDir& folder)
    {
        const QString path = folder.filePath("bible.db");
        QVERIFY(QFile::copy(CLARITY_STOCK_BIBLE, path));
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
        QVERIFY(bible.initialize(path));
    }
    /// Gives the next control window a Bible
    static void addBible()
    {
        const QString path = appDataDir() + "/data/bible.db";
        QDir().mkpath(QFileInfo(path).path());
        QVERIFY(QFile::copy(CLARITY_STOCK_BIBLE, path));
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    }

private slots:
    void init()
    {
        wipeStorage();
        QSettings(QCoreApplication::organizationName(), QCoreApplication::applicationName()).clear();
        SettingsManager().setHasCompletedSettingsTour(true);
        // The port of the phone remote may be in use on this computer
        SettingsManager().setRemoteControlEnabled(false);
        AppStyle::apply(qApp, AppStyle::ThemeMode::Light);
    }

    // ---- Saved settings ----------------------------------------------------

    void everySettingSurvivesARestart()
    {
#define SURVIVES(getter, setter, value) { \
            SettingsManager before; \
            QVERIFY2(before.getter() != (value), #getter " already has this value"); \
            before.setter(value); \
            QCOMPARE(SettingsManager().getter(), (value)); }

        SURVIVES(outputScreenIndex, setOutputScreenIndex, 2)
        SURVIVES(confidenceScreenIndex, setConfidenceScreenIndex, 3)
        SURVIVES(confidenceFontFamily, setConfidenceFontFamily, QString("Georgia"))
        SURVIVES(confidenceFontSize, setConfidenceFontSize, 50)
        SURVIVES(confidenceTextColor, setConfidenceTextColor, QColor("#123456"))
        SURVIVES(confidenceBackgroundColor, setConfidenceBackgroundColor, QColor("#654321"))
        SURVIVES(transitionType, setTransitionType, QString("slideUp"))
        SURVIVES(transitionDuration, setTransitionDuration, 0)
        SURVIVES(scrollWheelChangesInputs, setScrollWheelChangesInputs, true)
        SURVIVES(remoteControlEnabled, setRemoteControlEnabled, true)
        SURVIVES(remoteControlPort, setRemoteControlPort, quint16(9000))
        SURVIVES(remoteControlPinEnabled, setRemoteControlPinEnabled, false)
        SURVIVES(remoteControlPin, setRemoteControlPin, QString("0042"))
        SURVIVES(showAllSlidesInGrid, setShowAllSlidesInGrid, true)
        SURVIVES(slidePreviewWidth, setSlidePreviewWidth, 400)
        SURVIVES(playlistWidth, setPlaylistWidth, 300)
        SURVIVES(language, setLanguage, QString("es"))
        SURVIVES(preferredBibleTranslation, setPreferredBibleTranslation, QString("WEB"))
        SURVIVES(rememberLastBibleTranslation, setRememberLastBibleTranslation, false)
        SURVIVES(lastBibleTranslation, setLastBibleTranslation, QString("NET"))
        SURVIVES(scriptureOneVersePerSlide, setScriptureOneVersePerSlide, true)
        SURVIVES(scriptureReferencePosition, setScriptureReferencePosition, QString("bottom"))
        SURVIVES(redLettersEnabled, setRedLettersEnabled, false)
        SURVIVES(redLetterColor, setRedLetterColor, QString("#ff8800"))
        SURVIVES(usageTrackingEnabled, setUsageTrackingEnabled, false)
        SURVIVES(promptForEventName, setPromptForEventName, true)
        SURVIVES(defaultEventName, setDefaultEventName, QString("Gottesdienst für alle"))
        SURVIVES(showCcliOnTitleSlides, setShowCcliOnTitleSlides, true)
        SURVIVES(ccliLicenseNumber, setCcliLicenseNumber, QString("0012345"))
        SURVIVES(showCopyrightSlide, setShowCopyrightSlide, true)
        SURVIVES(cascadingBackgrounds, setCascadingBackgrounds, false)
        SURVIVES(scriptureThemeOverride, setScriptureThemeOverride, true)
        SURVIVES(scriptureThemeOverrideName, setScriptureThemeOverrideName, QString("Mine"))
        SURVIVES(autoSyncLibraryGroups, setAutoSyncLibraryGroups, true)
        SURVIVES(esvApiKey, setEsvApiKey, QString("key1"))
        SURVIVES(esvCachedVerseCount, setEsvCachedVerseCount, 12)
        SURVIVES(apiBibleApiKey, setApiBibleApiKey, QString("key2"))
        SURVIVES(apiBibleLastBibleId, setApiBibleLastBibleId, QString("id"))
        SURVIVES(apiBibleLastLanguage, setApiBibleLastLanguage, QString("deu"))
        SURVIVES(themeMode, setThemeMode, QString("dark"))
        SURVIVES(hasCompletedMainTour, setHasCompletedMainTour, true)
        SURVIVES(hasCompletedSettingsTour, setHasCompletedSettingsTour, false)
        SURVIVES(autoCheckForUpdates, setAutoCheckForUpdates, false)
        { SettingsManager s; const bool beta = !s.includeBetaUpdates();
          SURVIVES(includeBetaUpdates, setIncludeBetaUpdates, beta) }
        SURVIVES(lastUpdateCheck, setLastUpdateCheck, QString("2026-01-01T10:00:00"))
#undef SURVIVES
    }

    /// From a damaged file, an edited registry or a later version
    void unusableValuesAreReplaced_data()
    {
        using Get = std::function<QVariant(const SettingsManager&)>;
        QTest::addColumn<QString>("key");
        QTest::addColumn<QVariant>("value");
        QTest::addColumn<Get>("get");
        QTest::addColumn<QVariant>("expected");

        const auto row = [](const char* key, const QVariant& value, Get get, const QVariant& expected) {
            QTest::addRow("%s=%s", key, qPrintable(value.toString()))
                << QString(key) << value << get << expected;
        };
        const Get output = [](const auto& s) { return s.outputScreenIndex(); };
        row("Display/OutputScreenIndex", "x", output, -1);   // 0 would cover the operator's screen
        row("Display/OutputScreenIndex", -7, output, -1);
        row("Display/ConfidenceScreenIndex", "x", [](const auto& s) { return s.confidenceScreenIndex(); }, -1);
        const Get size = [](const auto& s) { return s.confidenceFontSize(); };
        row("ConfidenceMonitor/FontSize", "x", size, 32);
        row("ConfidenceMonitor/FontSize", 0, size, 32);
        row("ConfidenceMonitor/FontSize", 9999, size, 32);
        row("ConfidenceMonitor/FontFamily", "", [](const auto& s) { return s.confidenceFontFamily(); }, "Arial");
        row("ConfidenceMonitor/TextColor", "x",
            [](const auto& s) { return s.confidenceTextColor().name(); }, "#ffffff");
        row("ConfidenceMonitor/BackgroundColor", "x",
            [](const auto& s) { return s.confidenceBackgroundColor().name(); }, "#2a2a2a");
        row("Transitions/Type", "spin", [](const auto& s) { return s.transitionType(); }, "fade");
        const Get duration = [](const auto& s) { return s.transitionDuration(); };
        row("Transitions/Duration", "x", duration, 500);
        row("Transitions/Duration", -1, duration, 500);
        row("Transitions/Duration", 600000, duration, 500);
        const Get port = [](const auto& s) { return s.remoteControlPort(); };
        row("RemoteControl/Port", "x", port, 8080);
        row("RemoteControl/Port", 80, port, 8080);
        row("RemoteControl/Port", 65535, port, 8080);
        row("RemoteControl/Port", 65536 + 2000, port, 8080);
        const Get width = [](const auto& s) { return s.slidePreviewWidth(); };
        const Get playlist = [](const auto& s) { return s.playlistWidth(); };
        row("UI/PlaylistWidth", "x", playlist, 220);
        row("UI/PlaylistWidth", 5, playlist, 220);
        row("UI/SlidePreviewWidth", "x", width, 280);
        row("UI/SlidePreviewWidth", 5, width, 280);
        row("UI/SlidePreviewWidth", 9999, width, 280);
        // What older versions stored
        row("UI/SlidePreviewSize", "small", width, 160);
        row("UI/SlidePreviewSize", "medium", width, 320);
        row("UI/SlidePreviewSize", "large", width, 640);
        row("UI/SlidePreviewSize", "huge", width, 280);
        row("UI/ThemeMode", "neon", [](const auto& s) { return s.themeMode(); }, "system");
        row("General/Language", "xx", [](const auto& s) { return s.language(); }, "system");
        row("Bible/ScriptureReferencePosition", "left",
            [](const auto& s) { return s.scriptureReferencePosition(); }, "top");
        row("Bible/RedLetterColor", "x", [](const auto& s) { return s.redLetterColor(); }, "#cc0000");
    }
    void unusableValuesAreReplaced()
    {
        QFETCH(QString, key);
        QFETCH(QVariant, value);
        QFETCH(std::function<QVariant(const SettingsManager&)>, get);
        store(key, value);
        QTEST(QVariant(get(SettingsManager()).toString()), "expected");
    }

    void unusablePinIsReplaced()
    {
        for (const char* pin : {"12", "abcd", "123456789"}) {
            store("RemoteControl/Pin", pin);
            const QString used = SettingsManager().remoteControlPin();
            QCOMPARE(used.length(), 6);
            QCOMPARE(SettingsManager().remoteControlPin(), used);   // the same one from now on
        }
    }

    void invalidColorsAreNotStored()
    {
        SettingsManager settings;
        settings.setConfidenceTextColor(QColor());
        settings.setConfidenceBackgroundColor(QColor());
        QCOMPARE(SettingsManager().confidenceTextColor(), QColor("#ffffff"));
        QCOMPARE(SettingsManager().confidenceBackgroundColor(), QColor("#2a2a2a"));
    }

    /// It reads the settings by itself, in another process
    void confidenceMonitorReplacesUnusableValuesToo()
    {
        store("ConfidenceMonitor/FontSize", 0);
        store("ConfidenceMonitor/TextColor", "x");
        store("ConfidenceMonitor/BackgroundColor", "x");
        store("Bible/RedLetterColor", "x");
        ConfidenceDisplay display;
        QCOMPARE(display.property("settingsFontSize").toInt(), 32);
        QCOMPARE(display.property("settingsTextColor").value<QColor>(), QColor("#ffffff"));
        QCOMPARE(display.property("settingsBackgroundColor").value<QColor>(), QColor("#2a2a2a"));
        QCOMPARE(display.property("redLetterColor").toString(), "#cc0000");
    }

    // ---- The settings dialog -----------------------------------------------

    void everyFieldIsSaved()
    {
        QTemporaryDir folder;
        BibleDatabase bible;
        openBible(bible, folder);
        ThemeManager themes;
        SettingsManager settings;
        const auto open = [&] {
            auto dialog = std::make_unique<SettingsDialog>(&settings);
            dialog->setBibleDatabase(&bible);
            dialog->setThemeManager(&themes);
            return dialog;
        };

        const auto first = open();
        const QStringList before = values(first.get());
        changeEverything(first.get());
        const QStringList changed = values(first.get());
        QVERIFY(changed.size() > 25);
        press(first.get(), QDialogButtonBox::Ok);
        QCOMPARE(first->result(), int(QDialog::Accepted));
        QCOMPARE(values(open().get()), changed);

        // And back again
        const auto second = open();
        changeEverything(second.get());
        press(second.get(), QDialogButtonBox::Cancel);
        QCOMPARE(values(open().get()), changed);
    }

    void cancelChangesNothing()
    {
        SettingsManager settings;
        settings.remoteControlPin();   // made up the first time it is needed
        const QVariantMap before = stored();
        SettingsDialog dialog(&settings);
        changeEverything(&dialog);
        press(&dialog, QDialogButtonBox::Cancel);
        QCOMPARE(stored(), before);
    }

    /// The appearance is shown at once, as a preview
    void cancelRestoresTheAppearance_data()
    {
        QTest::addColumn<bool>("escape");
        QTest::newRow("Cancel") << false;
        QTest::newRow("Escape") << true;
    }
    void cancelRestoresTheAppearance()
    {
        QFETCH(bool, escape);
        SettingsManager settings;
        settings.setThemeMode("light");
        const QColor before = qApp->palette().color(QPalette::Window);
        SettingsDialog dialog(&settings);
        dialog.show();
        QComboBox* appearance = comboWith(&dialog, "dark");
        appearance->setCurrentIndex(appearance->findData("dark"));
        QVERIFY(qApp->palette().color(QPalette::Window) != before);

        if (escape)
            QTest::keyClick(&dialog, Qt::Key_Escape);
        else
            press(&dialog, QDialogButtonBox::Cancel);
        QCOMPARE(qApp->palette().color(QPalette::Window), before);
        QCOMPARE(AppStyle::currentMode(), AppStyle::ThemeMode::Light);
    }

    /// The user came for something else. What the dialog can't show must stay.
    void okKeepsWhatItCannotShow_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<QVariant>("value");
        QTest::addColumn<bool>("withBible");
        QTest::newRow("font of another computer") << "ConfidenceMonitor/FontFamily" << QVariant("No Such Font") << true;
        QTest::newRow("duration between two") << "Transitions/Duration" << QVariant(300) << true;
        QTest::newRow("translation not installed") << "Bible/PreferredTranslation" << QVariant("NIV") << true;
        QTest::newRow("no Bible") << "Bible/PreferredTranslation" << QVariant("WEB") << false;
        QTest::newRow("remember, no Bible") << "Bible/RememberLastTranslation" << QVariant(true) << false;
    }
    void okKeepsWhatItCannotShow()
    {
        QFETCH(QString, key);
        QFETCH(QVariant, value);
        QFETCH(bool, withBible);
        store(key, value);
        QTemporaryDir folder;
        BibleDatabase bible;
        if (withBible)
            openBible(bible, folder);
        SettingsManager settings;
        settings.remoteControlPin();
        const QVariantMap before = stored();

        SettingsDialog dialog(&settings);
        dialog.setBibleDatabase(&bible);
        press(&dialog, QDialogButtonBox::Ok);
        QCOMPARE(stored(), before);
    }

    void colorsAreChosen()
    {
        SettingsManager settings;
        SettingsDialog dialog(&settings);
        const auto choose = [&](const QString& from, const QColor& color, bool accept) {
            QPushButton* button = byText<QPushButton>(&dialog, from);
            withDialogs([&] { button->click(); }, {[&](QWidget* modal) {
                auto* chooser = qobject_cast<QColorDialog*>(modal);
                if (!chooser)
                    return false;
                chooser->setCurrentColor(color);
                accept ? chooser->accept() : chooser->reject();
                return true;
            }});
        };
        choose("#FFFFFF", "#112233", true);
        choose("#2A2A2A", "#445566", false);
        choose("#CC0000", "#778899", true);
        press(&dialog, QDialogButtonBox::Ok);
        QCOMPARE(settings.confidenceTextColor(), QColor("#112233"));
        QCOMPARE(settings.confidenceBackgroundColor(), QColor("#2a2a2a"));
        QCOMPARE(settings.redLetterColor(), "#778899");
    }

    /// Copying from a web page or e-mail easily includes a space
    void pastedKeysAreTrimmed()
    {
        SettingsManager settings;
        SettingsDialog dialog(&settings);
        byPlaceholder<QLineEdit>(&dialog, "ESV")->setText(" abc ");
        byPlaceholder<QLineEdit>(&dialog, "API.bible")->setText("def ");
        byPlaceholder<QLineEdit>(&dialog, "1234567")->setText(" 42");
        press(&dialog, QDialogButtonBox::Ok);
        QCOMPARE(settings.esvApiKey(), "abc");
        QCOMPARE(settings.apiBibleApiKey(), "def");
        QCOMPARE(settings.ccliLicenseNumber(), "42");
    }

    // ---- Settings and the open presentation --------------------------------

    void creditsAppearAtOnce()
    {
        Service service;
        service.addSong();
        service.settings->setShowAllSlidesInGrid(true);
        service.reopen();
        QTest::qWait(20);
        QCOMPARE(service.grid()->model()->rowCount(), 5);

        service.changeSettings([](auto* dialog) {
            byText<QCheckBox>(dialog, "CCLI info")->setChecked(true);
            byText<QCheckBox>(dialog, "copyright slide")->setChecked(true);
        });
        QCOMPARE(service.grid()->model()->rowCount(), 6);
        QVERIFY(service.item(1)->cachedSlides().first().text().contains("1234"));

        // The presentation itself is the same
        QVERIFY(!service.window.windowTitle().endsWith('*'));
        QVERIFY(!service.window.findChild<UndoManager*>()->canUndo());

        service.changeSettings([](auto* dialog) {
            byText<QCheckBox>(dialog, "CCLI info")->setChecked(false);
            byText<QCheckBox>(dialog, "copyright slide")->setChecked(false);
        });
        QCOMPARE(service.grid()->model()->rowCount(), 5);
        QVERIFY(!service.item(1)->cachedSlides().first().text().contains("1234"));
    }

    /// Its text changes, but it is still the same slide. It must not count as
    /// deleted, which blanks the screen.
    void liveTitleSlideStaysOnScreen()
    {
        Service service;
        service.addSong();
        IpcClient output("output");
        QString text;
        bool cleared = false;
        connect(&output, &IpcClient::messageReceived, &service.window, [&](const QJsonObject& message) {
            if (message["type"] == "slideData")
                text = message["slide"].toObject()["text"].toString();
            cleared = cleared || message["type"] == "clearOutput";
        });
        output.connectToServer();
        QTRY_VERIFY(service.window.findChild<IpcServer*>()->hasClientType("output"));
        QMetaObject::invokeMethod(&service.window, "gotoSlide", Qt::DirectConnection, Q_ARG(int, 1));
        QTRY_COMPARE(text, "Hymn");
        cleared = false;

        service.changeSettings([](auto* dialog) { byText<QCheckBox>(dialog, "CCLI info")->setChecked(true); });
        QTRY_VERIFY(text.contains("1234"));
        QVERIFY(!service.presentation()->currentSlideRemoved());
        QCOMPARE(service.presentation()->currentSlideIndex(), 1);
        QVERIFY(!cleared);
    }

    /// The pictures in the grid are kept, and showed the old background
    void inheritedBackgroundsChangeAtOnce()
    {
        Service service;
        Slide welcome = plain("Welcome");
        welcome.setBackgroundColor("#00dd00");
        service.model->updateSlide(0, welcome);
        service.addSong();
        service.select(1, 0);
        QVERIFY(shows(service.grid()->viewport(), "#00dd00"));
        service.changeSettings([](auto* dialog) { byText<QCheckBox>(dialog, "Cascade")->setChecked(false); });
        QVERIFY(!shows(service.grid()->viewport(), "#00dd00"));
    }

    void editedSlidesSurviveAChangeOfSettings()
    {
        Service service;
        service.addSong();
        Slide title = service.shown(1, 0);
        title.setNotes("Slowly");
        service.model->updateSlide(1, title);
        service.changeSettings([](auto* dialog) { byText<QCheckBox>(dialog, "CCLI info")->setChecked(true); });
        QCOMPARE(service.item(1)->cachedSlides().first().notes(), "Slowly");
        QVERIFY(service.item(1)->cachedSlides().first().text().contains("1234"));
    }

    void editedScriptureSurvivesAnotherReferencePosition()
    {
        addBible();
        Service service;
        auto* passage = new ScriptureItem("John 3:16", "KJV", service.window.findChild<BibleDatabase*>());
        passage->setSettingsManager(service.settings);
        passage->setIncludeHeaderSlide(false);
        service.add(passage);
        Slide slide = service.shown(1, 0);
        QList<TextZone> zones = slide.textZones();
        QCOMPARE(zones.size(), 2);
        zones[1].text = "my own words";
        slide.setTextZones(zones);
        slide.setNotes("Slowly");
        service.model->updateSlide(1, slide);

        service.changeSettings([](auto* dialog) {
            QComboBox* position = comboWith(dialog, "bottom");
            position->setCurrentIndex(position->findData("bottom"));
        });
        QCOMPARE(passage->cachedSlides().first().notes(), "Slowly");
        QCOMPARE(passage->cachedSlides().first().textZones()[1].text, "my own words");
    }

    void redLettersChangeAtOnce()
    {
        addBible();
        Service service;
        loadArial();
        auto* bible = service.window.findChild<BibleDatabase*>();
        QVERIFY(bible && bible->isValid());
        {
            // The installed Bible has no red letters
            auto database = QSqlDatabase::addDatabase("QSQLITE", "test");
            database.setDatabaseName(appDataDir() + "/data/bible.db");
            QVERIFY(database.open());
            QSqlQuery query(database);
            query.prepare("UPDATE verses SET rich_text = ? WHERE chapter = 3 AND verse = 16");
            query.addBindValue("<span class=\"jesus\">" + QString(QChar(0x2588)).repeated(20) + "</span>");
            QVERIFY(query.exec());
            QVERIFY(query.numRowsAffected() > 0);
        }
        QSqlDatabase::removeDatabase("test");
        auto* passage = new ScriptureItem("John 3:16", "KJV", bible);
        passage->setSettingsManager(service.settings);
        passage->setIncludeHeaderSlide(false);
        service.add(passage);
        service.select(1, 0);

        service.command("gotoLastSlide");
        auto* preview = service.window.findChild<LivePreviewWidget*>();
        const auto marked = [&] {
            for (const TextZone& zone : passage->cachedSlides().last().textZones())
                if (zone.richText.contains("jesus"))
                    return true;
            return false;
        };
        QVERIFY(marked());

        QWidget* const grid = service.grid()->viewport();
        const int redInGrid = strongest(grid, &QColor::red);
        const int redInPreview = strongest(preview, &QColor::red);
        const int greenInGrid = strongest(grid, &QColor::green);
        const int greenInPreview = strongest(preview, &QColor::green);
        service.changeSettings([&](auto* dialog) {
            QPushButton* button = byText<QPushButton>(dialog, "#CC0000");
            withDialogs([&] { button->click(); }, {[](QWidget* modal) {
                auto* chooser = qobject_cast<QColorDialog*>(modal);
                if (!chooser)
                    return false;
                chooser->setCurrentColor("#00dd00");
                chooser->accept();
                return true;
            }});
        });
        QVERIFY(strongest(grid, &QColor::red) < redInGrid);
        QVERIFY(strongest(preview, &QColor::red) < redInPreview);
        QVERIFY(strongest(grid, &QColor::green) > greenInGrid);
        QVERIFY(strongest(preview, &QColor::green) > greenInPreview);

        service.changeSettings([](auto* dialog) { byText<QCheckBox>(dialog, "words of Jesus")->setChecked(false); });
        QVERIFY(!marked());
    }

    /// Sending it again would restart a background video
    void screenIsLeftAloneIfNothingChanged()
    {
        Service service;
        service.addSong();
        int sent = 0;
        IpcClient output("output");
        connect(&output, &IpcClient::messageReceived, &service.window, [&](const QJsonObject& message) {
            sent += message["type"] == "slideData";
        });
        output.connectToServer();
        QTRY_VERIFY(service.window.findChild<IpcServer*>()->hasClientType("output"));
        service.command("gotoFirstSlide");
        QTRY_VERIFY(sent > 0);
        QTest::qWait(300);   // a new display gets the slide a moment later
        sent = 0;

        service.changeSettings([](auto*) {});
        service.changeSettings([](auto* dialog) { changeEverything(dialog); }, QDialogButtonBox::Cancel);
        service.changeSettings([](auto* dialog) { byText<QCheckBox>(dialog, "CCLI info")->setChecked(true); });
        QTest::qWait(100);
        QCOMPARE(sent, 0);
    }

    // ---- The song editor ---------------------------------------------------

    void openingASongChangesNothing()
    {
        Song song = hymn();
        song.addSection({"interlude", "Interlude", "la"});
        song.addSection({"misc", "Vamp", "oh"});
        song.addSection({"", "Untyped", "ah"});
        SongEditorDialog editor;
        editor.setSong(song);
        for (int i = 0; i < 6; ++i)
            sectionList(&editor)->setCurrentRow(i);
        sectionList(&editor)->setCurrentRow(3);
        QCOMPARE(sections(editor.song()), sections(song));
        QVERIFY(editor.song().hasSameContent(song));
    }

    void movedSectionsKeepTheirLyrics()
    {
        SongEditorDialog editor;
        editor.setSong(hymn());
        sectionList(&editor)->setCurrentRow(1);
        byPlaceholder<QTextEdit>(&editor, "lyrics")->setPlainText("two changed");
        byText<QPushButton>(&editor, QString(QChar(0x2191)))->click();
        QCOMPARE(sections(editor.song()),
                 "chorus/Chorus/two changed | verse/Verse 1/one | bridge/Bridge/three");
        QCOMPARE(sectionList(&editor)->currentRow(), 0);

        byText<QPushButton>(&editor, QString(QChar(0x2193)))->click();
        byText<QPushButton>(&editor, QString(QChar(0x2193)))->click();
        QCOMPARE(sections(editor.song()),
                 "verse/Verse 1/one | bridge/Bridge/three | chorus/Chorus/two changed");
        QCOMPARE(sectionList(&editor)->currentRow(), 2);
    }

    void removingASectionKeepsTheOthers()
    {
        SongEditorDialog editor;
        editor.setSong(hymn());
        sectionList(&editor)->setCurrentRow(1);
        byText<QPushButton>(&editor, "-")->click();
        QCOMPARE(sections(editor.song()), "verse/Verse 1/one | bridge/Bridge/three");
        QCOMPARE(sectionList(&editor)->currentRow(), 1);   // the one that took its place
        byText<QPushButton>(&editor, "-")->click();
        QCOMPARE(sectionList(&editor)->currentRow(), 0);
        byText<QPushButton>(&editor, "-")->click();
        QCOMPARE(sections(editor.song()), "");
    }

    void addedVersesAreNumberedOn()
    {
        Song song = hymn();
        song.setSections({{"verse", "Verse 2", "two"}, {"verse", "Verse 3", "three"}});
        SongEditorDialog editor;
        editor.setSong(song);
        byText<QPushButton>(&editor, "+")->click();
        QVERIFY(sections(editor.song()).endsWith("verse/Verse 4/"));
    }

    /// The warning came after the editor had closed, and the lyrics were gone
    void missingTitleKeepsTheEditorOpen()
    {
        SongLibrary library;
        SongLibraryDialog dialog(&library);
        withDialogs([&] { byText<QPushButton>(&dialog, "New")->click(); }, {
            [](QWidget* modal) {
                auto* editor = qobject_cast<SongEditorDialog*>(modal);
                if (!editor)
                    return false;
                byText<QPushButton>(editor, "+")->click();
                byPlaceholder<QTextEdit>(editor, "lyrics")->setPlainText("typed for an hour");
                byText<QPushButton>(editor, "OK")->click();
                return true;
            },
            answer(QMessageBox::Ok),
            inSongEditor([](auto* editor) { byPlaceholder<QLineEdit>(editor, "title")->setText("New Song"); })});
        QCOMPARE(library.allSongs().size(), 1);
        QCOMPARE(library.allSongs().first().title(), "New Song");
        QCOMPARE(library.allSongs().first().sections().first().text, "typed for an hour");
    }

    void titleCannotBeRemoved()
    {
        SongEditorDialog editor;
        editor.setSong(hymn());
        editor.show();
        byPlaceholder<QLineEdit>(&editor, "title")->setText("  ");
        withDialogs([&] { byText<QPushButton>(&editor, "OK")->click(); }, {answer(QMessageBox::Ok)});
        QVERIFY(editor.isVisible());
    }

    // ---- The song library --------------------------------------------------

    void editingASong()
    {
        SongLibrary library;
        library.loadLibrary();
        library.addSong(hymn("Another"));
        const int id = library.addSong(hymn("Hymn"));
        library.addSong(hymn("Zion"));
        QVERIFY(library.saveLibrary());

        SongLibraryDialog dialog(&library);
        auto* list = dialog.findChild<QListWidget*>();
        const auto select = [&](const QString& title) {
            list->setCurrentItem(list->findItems(title, Qt::MatchStartsWith).first());
        };
        const QByteArray before = readFile(configDir() + "/songs.json");

        select("Hymn");
        withDialogs([&] { byText<QPushButton>(&dialog, "Edit")->click(); },
                    {inSongEditor([](auto* editor) {
                        byPlaceholder<QLineEdit>(editor, "title")->setText("Changed");
                        byPlaceholder<QTextEdit>(editor, "lyrics")->setPlainText("changed");
                    }, "Cancel"), answer(QMessageBox::Discard)});
        QCOMPARE(readFile(configDir() + "/songs.json"), before);
        QCOMPARE(library.getSong(id).title(), "Hymn");
        QCOMPARE(dialog.selectedSongId(), id);

        withDialogs([&] { byText<QPushButton>(&dialog, "Edit")->click(); },
                    {inSongEditor([](auto* editor) {
                        byPlaceholder<QLineEdit>(editor, "title")->setText("Changed");
                    })});
        SongLibrary restarted;
        QVERIFY(restarted.loadLibrary());
        QCOMPARE(restarted.getSong(id).title(), "Changed");
        QCOMPARE(sections(restarted.getSong(id)), sections(hymn()));
        QCOMPARE(dialog.selectedSongId(), id);   // still selected
    }

    /// Type a few letters, press Enter
    void pickingASong()
    {
        SongLibrary library;
        library.loadLibrary();
        library.addSong(hymn("Abide with Me"));
        const int second = library.addSong(hymn("Be Thou My Vision"));
        const int third = library.addSong(hymn("Be Still"));
        SongLibraryDialog dialog(&library, nullptr, SongLibraryDialog::Pick);
        dialog.show();
        auto* search = byPlaceholder<QLineEdit>(&dialog, "Search");
        auto* list = dialog.findChild<QListWidget*>();
        QVERIFY(dialog.selectedSongId() > 0);

        QTest::keyClicks(search, "be ");
        QCOMPARE(list->count(), 2);
        const int first = dialog.selectedSongId();
        QTest::keyClick(search, Qt::Key_Down);
        QVERIFY(dialog.selectedSongId() != first);
        QCOMPARE(QSet<int>({first, dialog.selectedSongId()}), QSet<int>({second, third}));
        const int chosen = dialog.selectedSongId();
        QTest::keyClick(search, Qt::Key_Return);
        QVERIFY(!dialog.isVisible());
        QCOMPARE(dialog.result(), int(QDialog::Accepted));
        QCOMPARE(dialog.selectedSongId(), chosen);
    }

    void enterWithoutAMatchKeepsTheDialogOpen()
    {
        SongLibrary library;
        library.loadLibrary();
        library.addSong(hymn());
        SongLibraryDialog dialog(&library, nullptr, SongLibraryDialog::Pick);
        dialog.show();
        auto* search = byPlaceholder<QLineEdit>(&dialog, "Search");
        QTest::keyClicks(search, "no such song");
        QCOMPARE(dialog.selectedSongId(), 0);
        QTest::keyClick(search, Qt::Key_Return);
        QVERIFY(dialog.isVisible());
    }

    void optionsOfASongAreTuckedAway()
    {
        SongLibrary library;
        library.loadLibrary();
        library.addSong(hymn());
        SongLibraryDialog dialog(&library, nullptr, SongLibraryDialog::Pick);
        dialog.show();
        auto* labels = byText<QCheckBox>(&dialog, "section labels");
        QVERIFY(!labels->isVisible());
        QVERIFY(!byText<QPushButton>(&dialog, "Delete")->isVisible());
        byText<QPushButton>(&dialog, "Options")->click();
        QVERIFY(labels->isVisible());
        labels->click();
        QVERIFY(dialog.includeSectionLabels());
    }

    void songCreatedWhileManagingIsChosen()
    {
        SongLibrary library;
        library.loadLibrary();
        library.addSong(hymn("Abide with Me"));
        SongLibraryDialog dialog(&library, nullptr, SongLibraryDialog::Pick);
        dialog.show();
        byPlaceholder<QLineEdit>(&dialog, "Search")->setText("abide");
        const Step create = [&](QWidget* modal) {
            auto* manage = qobject_cast<SongLibraryDialog*>(modal);
            if (!manage)
                return false;
            // Enter must not close it or press a button
            QTest::keyClick(byPlaceholder<QLineEdit>(manage, "Search"), Qt::Key_Return);
            if (!manage->isVisible() || byText<QPushButton>(manage, "Add")->isVisible())
                qFatal("Enter closed the library");
            byText<QPushButton>(manage, "New")->click();
            byText<QPushButton>(manage, "Close")->click();
            return true;
        };
        withDialogs([&] { byText<QPushButton>(&dialog, "Manage")->click(); },
                    {create, inSongEditor([](auto* editor) {
                        byPlaceholder<QLineEdit>(editor, "title")->setText("Brand New");
                    })});
        QVERIFY(dialog.isVisible());
        QCOMPARE(library.getSong(dialog.selectedSongId()).title(), "Brand New");
    }

    // ---- Layout ------------------------------------------------------------

    /// Settings were cut off at the right
    void nothingScrollsSideways()
    {
        SettingsManager settings;
        SettingsDialog preferences(&settings);
        SlideEditorDialog editor(&settings, nullptr, nullptr);
        editor.setSlide(plain("Text"));
        for (QDialog* dialog : std::initializer_list<QDialog*>{&preferences, &editor}) {
            dialog->resize(dialog->minimumSizeHint().expandedTo(dialog->minimumSize()));
            dialog->show();
            if (auto* pages = dialog->findChild<QListWidget*>()) {
                for (int row = 0; row < pages->count(); ++row) {
                    pages->setCurrentRow(row);
                    checkWidths(dialog);
                }
            }
            for (QCheckBox* box : dialog->findChildren<QCheckBox*>())
                if (dialog == &editor && !box->isChecked())
                    box->click();
            QCoreApplication::processEvents();
            checkWidths(dialog);
        }
    }

    void effectShowsItsSettingsWhenItIsOn()
    {
        SettingsManager settings;
        SlideEditorDialog editor(&settings, nullptr, nullptr);
        Slide slide = plain("Text");
        slide.setTextBandEnabled(true);
        slide.setTextContainerEnabled(false);
        editor.setSlide(slide);
        editor.show();
        const auto blur = [&](const char* group) {
            return editor.findChild<QGroupBox*>(group)->findChildren<QSpinBox*>().last();
        };
        QVERIFY(blur("Text Band")->isVisible());
        QVERIFY(!blur("Text Container")->isVisible());
        byText<QCheckBox>(&editor, "Text Container")->click();
        QVERIFY(blur("Text Container")->isVisible());
        QVERIFY(editor.slide().textContainerEnabled());
    }

    void deletingASongAsksFirst()
    {
        SongLibrary library;
        library.loadLibrary();
        library.addSong(hymn());
        SongLibraryDialog dialog(&library);
        dialog.findChild<QListWidget*>()->setCurrentRow(0);
        QPushButton* button = byText<QPushButton>(&dialog, "Delete");
        withDialogs([&] { button->click(); }, {answer(QMessageBox::No)});
        QCOMPARE(library.allSongs().size(), 1);
        withDialogs([&] { button->click(); }, {answer(QMessageBox::Yes)});
        QCOMPARE(library.allSongs().size(), 0);
        QCOMPARE(dialog.selectedSongId(), 0);
        SongLibrary restarted;
        restarted.loadLibrary();
        QCOMPARE(restarted.allSongs().size(), 0);
    }

    // ---- The slide editor --------------------------------------------------

    void openingASlideChangesNothing_data()
    {
        QTest::addColumn<Slide>("slide");

        Slide slide = plain("Text\n  indented");
        slide.setNotes("Notes");
        slide.setFontFamily("No Such Font");
        slide.setFontSize(200);
        slide.setTextColor("#123456");
        slide.setTransitionType("slideUp");
        slide.setTransitionDuration(300);
        slide.setAutoAdvanceDuration(600);
        slide.setHasExplicitBackground(false);
        QTest::newRow("unusual values") << slide;

        slide = plain("Text");
        slide.setDropShadowEnabled(false);
        slide.setDropShadowColor(QColor(1, 2, 3, 40));
        slide.setDropShadowOffsetX(-7);
        slide.setDropShadowOffsetY(30);
        slide.setDropShadowBlur(60);
        slide.setOverlayEnabled(true);
        slide.setOverlayColor(QColor(4, 5, 6, 70));
        slide.setOverlayBlur(60);
        slide.setTextContainerEnabled(true);
        slide.setTextContainerColor(QColor(7, 8, 9, 10));
        slide.setTextContainerPadding(120);
        slide.setTextContainerRadius(60);
        slide.setTextContainerBlur(60);
        slide.setTextBandEnabled(true);
        slide.setTextBandColor(QColor(11, 12, 13, 14));
        slide.setTextBandBlur(60);
        QTest::newRow("effects") << slide;

        slide = plain("Text");
        slide.setBackgroundType(Slide::Gradient);
        slide.setGradientStops({{0.0, Qt::red}, {0.333, QColor(0, 255, 0, 128)}, {1.0, Qt::blue}});
        slide.setGradientType(RadialGradient);
        slide.setGradientAngle(33);
        slide.setRadialCenterX(0.333);
        slide.setRadialCenterY(0.777);
        slide.setRadialRadius(0.555);
        QTest::newRow("gradient") << slide;

        slide = plain("Text");
        slide.setBackgroundType(Slide::Image);
        slide.setBackgroundImagePath("C:/gone.png");
        slide.setBackgroundImageData(picture(Qt::red));
        QTest::newRow("picture") << slide;

        slide = plain("Text");
        slide.setBackgroundType(Slide::Video);
        slide.setBackgroundVideoPath("C:/gone.mp4");
        slide.setVideoLoop(false);
        QTest::newRow("video") << slide;

        slide = plain("");
        slide.setSlideTemplate(SlideTemplate::TitleBody);
        QList<TextZone> zones = Slide::createTemplateZones(SlideTemplate::TitleBody);
        zones[0].text = "Title";
        zones[0].fontFamily = "No Such Font";
        zones[0].dropShadowBlur = 60;
        zones[1].text = "Body";
        zones[1].fontSize = 200;
        zones[1].textBandEnabled = true;
        slide.setTextZones(zones);
        slide.setOverlayEnabled(true);
        slide.setTextContainerBlur(5);
        slide.setTextBandBlur(6);
        QTest::newRow("template") << slide;
    }
    void openingASlideChangesNothing()
    {
        QFETCH(Slide, slide);
        SettingsManager settings;
        SlideEditorDialog editor(&settings, nullptr, nullptr);
        editor.setSlide(slide);
        editor.show();
        QTest::qWait(1);
        const auto text = [](const Slide& s) { return QString(QJsonDocument(s.toJson()).toJson()).split('\n'); };
        QCOMPARE(text(editor.slide()), text(slide));
    }

    void overlayOfATemplateSlideIsShown()
    {
        Slide slide;
        slide.setSlideTemplate(SlideTemplate::Title);
        slide.setTextZones(Slide::createTemplateZones(SlideTemplate::Title));
        slide.setOverlayEnabled(true);
        slide.setTextContainerBlur(5);
        slide.setTextBandBlur(6);
        SettingsManager settings;
        SlideEditorDialog editor(&settings, nullptr, nullptr);
        editor.setSlide(slide);
        const auto in = [&](const QString& group) {
            for (QGroupBox* box : editor.findChildren<QGroupBox*>())
                if (box->objectName() == group)
                    return box;
            qFatal("no group");
        };
        QVERIFY(in("Overlay")->findChild<QCheckBox*>()->isChecked());
        in("Overlay")->findChild<QCheckBox*>()->click();
        QVERIFY(!editor.slide().overlayEnabled());
        QCOMPARE(in("Text Container")->findChildren<QSpinBox*>().last()->value(), 5);
        QCOMPARE(in("Text Band")->findChildren<QSpinBox*>().last()->value(), 6);
    }

    /// It showed "Arial", so choosing Arial had no effect
    void fontThatIsNotOfferedIsShown()
    {
        Slide slide = plain("Text");
        slide.setFontFamily("Calibri");
        SettingsManager settings;
        SlideEditorDialog editor(&settings, nullptr, nullptr);
        editor.setSlide(slide);
        QComboBox* fonts = nullptr;
        for (QComboBox* box : editor.findChildren<QComboBox*>())
            if (box->findText("Georgia") >= 0)
                fonts = box;
        QVERIFY(fonts);
        QCOMPARE(fonts->currentText(), "Calibri");
        fonts->setCurrentText("Arial");
        QCOMPARE(editor.slide().fontFamily(), "Arial");
    }

    void cancelledSlideIsUnchanged()
    {
        Service service;
        service.reopen();
        service.select(0, 0);
        const QJsonObject before = service.item(0)->toJson();
        withDialogs([&] { service.command("onEditSlide"); }, {[](QWidget* modal) {
            auto* editor = qobject_cast<SlideEditorDialog*>(modal);
            if (!editor)
                return false;
            byPlaceholder<QTextEdit>(editor, "slide text")->setPlainText("changed");
            byPlaceholder<QTextEdit>(editor, "Notes")->setPlainText("changed");
            byText<QPushButton>(editor, "Cancel")->click();
            return true;
        }, answer(QMessageBox::Discard)});
        QCOMPARE(service.item(0)->toJson(), before);
        QVERIFY(!service.window.findChild<UndoManager*>()->canUndo());
        QVERIFY(!service.window.windowTitle().endsWith('*'));
    }

    // ---- Closing an editor -------------------------------------------------

    void typedTextIsNotLostByAccident_data()
    {
        QTest::addColumn<bool>("song");
        QTest::newRow("song") << true;
        QTest::newRow("slide") << false;
    }
    void typedTextIsNotLostByAccident()
    {
        QFETCH(bool, song);
        SettingsManager settings;
        std::unique_ptr<QDialog> editor;
        if (song) {
            auto* dialog = new SongEditorDialog;
            editor.reset(dialog);
            dialog->setSong(hymn());
        } else {
            auto* dialog = new SlideEditorDialog(&settings, nullptr, nullptr);
            editor.reset(dialog);
            dialog->setSlide(plain("Text"));
        }
        editor->show();
        auto* text = byPlaceholder<QTextEdit>(editor.get(), song ? "lyrics" : "slide text");
        text->setPlainText("typed for an hour");
        withDialogs([&] { QTest::keyClick(editor.get(), Qt::Key_Escape); }, {answer(QMessageBox::Cancel)});
        QVERIFY(editor->isVisible());
        QCOMPARE(text->toPlainText(), "typed for an hour");
        withDialogs([&] { editor->close(); }, {answer(QMessageBox::Cancel)});
        QVERIFY(editor->isVisible());
        withDialogs([&] { byText<QPushButton>(editor.get(), "Cancel")->click(); }, {answer(QMessageBox::Discard)});
        QVERIFY(!editor->isVisible());
        QCOMPARE(editor->result(), int(QDialog::Rejected));
    }

    void unchangedEditorsCloseWithoutAQuestion()
    {
        SettingsManager settings;
        Song song = hymn();
        song.setTitle(" Hymn ");   // spaces are removed, which isn't a change
        song.setSections({{"verse", "Verse 1", "one\n"}, {"interlude", "Interlude", " la\r\nla"}});
        SongEditorDialog songEditor;
        songEditor.setSong(song);
        sectionList(&songEditor)->setCurrentRow(1);
        SongEditorDialog newSong;
        SlideEditorDialog slideEditor(&settings, nullptr, nullptr);
        Slide slide = plain("A\nB");
        slide.setFontSize(200);
        slide.setSlideTemplate(SlideTemplate::Title);
        slide.setTextZones(Slide::createTemplateZones(SlideTemplate::Title));
        slideEditor.setSlide(slide);
        for (QDialog* dialog : std::initializer_list<QDialog*>{&songEditor, &newSong, &slideEditor}) {
            dialog->show();
            withDialogs([&] { byText<QPushButton>(dialog, "Cancel")->click(); }, {});
            QVERIFY(!dialog->isVisible());
        }
    }

    // ---- Clone format ------------------------------------------------------

    void cloningTheFormatOfASongSlide()
    {
        Service service;
        SongItem* song = service.addSong();
        Slide look;
        look.setBackgroundType(Slide::Image);
        look.setBackgroundImageData(picture(Qt::red));
        look.setTextColor("#112233");
        look.setFontSize(61);
        look.setDropShadowBlur(9);
        look.setOverlayEnabled(true);
        look.setTextContainerEnabled(true);
        look.setTextBandEnabled(true);
        const SlideStyle style = SlideStyle::fromSlide(look);
        song->setSlideStyleOverride(1, style);
        service.select(1, 1);
        service.command("onCloneFormatToGroup");
        for (int i = 0; i < song->slideCount(); ++i) {
            const Slide slide = service.shown(1, i);
            QVERIFY2(SlideStyle::fromSlide(slide) == style, qPrintable(slide.text()));
        }
        QCOMPARE(service.shown(1, 3).text(), "three");
    }

    /// Slides without their own background were given the blue one they had
    /// stored but never shown
    void cloningAnInheritedBackground()
    {
        Service service;
        Slide welcome = plain("Welcome");
        welcome.setBackgroundColor(Qt::darkGreen);
        service.model->updateSlide(0, welcome);
        service.addSong();
        service.select(1, 1);
        QCOMPARE(service.shown(1, 1).backgroundColor(), QColor(Qt::darkGreen));
        service.command("onCloneFormatToGroup");
        for (int i = 0; i < 4; ++i)
            QCOMPARE(service.shown(1, i).backgroundColor(), QColor(Qt::darkGreen));
    }

    void cloningWithinAGroup()
    {
        Service service;
        Slide first = plain("A");
        first.setBackgroundColor(Qt::darkRed);
        Slide second = plain("B");
        second.setHasExplicitBackground(false);
        Slide third = plain("C");
        third.setBackgroundColor(Qt::darkGreen);
        third.setTextColor("#112233");
        third.setDropShadowBlur(9);
        service.add(new SlideGroupItem("Group", {first, second, third}));

        service.select(1, 2);
        service.command("onCloneFormatToGroup");
        for (int i = 0; i < 3; ++i) {
            QCOMPARE(service.shown(1, i).backgroundColor(), QColor(Qt::darkGreen));
            QCOMPARE(service.shown(1, i).textColor(), QColor("#112233"));
            QCOMPARE(service.shown(1, i).dropShadowBlur(), 9);
        }
        QCOMPARE(service.shown(1, 0).text(), "A");
    }

    /// Their text has its look in the zones
    void cloningTemplateSlides()
    {
        Service service;
        const auto make = [](const QString& title, const QString& body) {
            Slide slide;
            slide.setSlideTemplate(SlideTemplate::TitleBody);
            QList<TextZone> zones = Slide::createTemplateZones(SlideTemplate::TitleBody);
            zones[0].text = title;
            zones[1].text = body;
            slide.setTextZones(zones);
            return slide;
        };
        Slide styled = make("T1", "B1");
        QList<TextZone> zones = styled.textZones();
        zones[0].textColor = "#112233";
        zones[0].fontSize = 70;
        zones[1].fontFamily = "Georgia";
        zones[1].textBandEnabled = true;
        styled.setTextZones(zones);
        service.add(new SlideGroupItem("Group", {styled, make("T2", "B2")}));

        service.select(1, 0);
        service.command("onCloneFormatToGroup");
        const QList<TextZone> cloned = service.shown(1, 1).textZones();
        QCOMPARE(cloned.size(), 2);
        QCOMPARE(cloned[0].text, "T2");
        QCOMPARE(cloned[0].textColor, QColor("#112233"));
        QCOMPARE(cloned[0].fontSize, 70);
        QCOMPARE(cloned[1].text, "B2");
        QCOMPARE(cloned[1].fontFamily, "Georgia");
        QVERIFY(cloned[1].textBandEnabled);
    }
};

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    isolateStorage();
    SettingsDialogTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "SettingsDialogTest.moc"
