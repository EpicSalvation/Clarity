// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * End-to-end data-safety tests that drive the real ControlWindow: crash
 * recovery, imported Bibles surviving an update, startup warnings, Save As.
 *
 * The crash tests start this same executable a second time (see main() at the
 * bottom), let it edit a presentation, then kill it. A real killed process is
 * needed because the feature depends on noticing that its owner is gone.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Core/BibleDatabase.h"
#include "Core/BibleImporter.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/SettingsManager.h"

#include <QAbstractButton>
#include <QApplication>
#include <QFileDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace Clarity;
using namespace TestSupport;

namespace {

const char* const EDITED_TEXT = "Edited before the crash";

/// Slots such as newPresentation() are private, but Qt can invoke any slot by
/// name - exactly what a menu click does - so no test-only API is needed.
bool call(ControlWindow& window, const char* slot)
{
    return QMetaObject::invokeMethod(&window, slot, Qt::DirectConnection);
}

Presentation* presentationOf(ControlWindow& window)
{
    return window.findChild<PresentationModel*>()->presentation();
}

QString allText(ControlWindow& window)
{
    QStringList text;
    if (Presentation* presentation = presentationOf(window)) {
        for (int i = 0; i < presentation->slideCount(); ++i)
            text << presentation->slideAt(i).text();
    }
    return text.join('|');
}

/// An edit made the way the UI makes it: through the model.
void edit(ControlWindow& window, const QString& text = EDITED_TEXT)
{
    window.findChild<PresentationModel*>()->addSlide(Slide(text, Qt::blue, Qt::white));
}

/// Recovery files on disk (lock files aside).
int recoveryFileCount()
{
    return QDir(appDataDir() + "/recovery").entryList({"*.json"}, QDir::Files).size();
}

/**
 * Answers message boxes while a blocking call runs.
 *
 * Message boxes run their own event loop, so the code that opened one does not
 * return until it is answered; a repeating timer still fires inside that loop.
 */
class DialogAnswerer : public QObject {
public:
    explicit DialogAnswerer(const QString& buttonText)
    {
        connect(&m_timer, &QTimer::timeout, this, [this, buttonText] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box)
                return;
            seen << box->text() + ' ' + box->informativeText();
            for (QAbstractButton* button : box->buttons()) {
                // '&' only marks the keyboard shortcut
                if (button->text().remove('&') == buttonText) {
                    button->click();
                    return;
                }
            }
            box->reject();   // Escape: never leave a test hanging
        });
        m_timer.start(20);
    }

    QStringList seen;   ///< Text of every box that appeared

private:
    QTimer m_timer;
};

/// Drives the (non-native) Save As dialog to choose @p path.
class SaveAsDriver : public QObject {
public:
    explicit SaveAsDriver(const QString& path)
    {
        connect(&m_timer, &QTimer::timeout, this, [this, path] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            m_timer.stop();
            // Type the path, as a user would; selectFile() does not reliably
            // fill in the name of a file that doesn't exist yet
            dialog->findChild<QLineEdit*>("fileNameEdit")->setText(path);
            QMetaObject::invokeMethod(dialog, "accept");
        });
        m_timer.start(20);
    }

private:
    QTimer m_timer;
};

/// Stands in for "some installed copy of Clarity" next to the executable.
QString installedBiblePath()
{
    return QCoreApplication::applicationDirPath() + "/data/bible.db";
}

/// What the installer does: put the stock database in the program folder.
void installStockBible()
{
    QDir().mkpath(QFileInfo(installedBiblePath()).path());
    QFile::remove(installedBiblePath());
    QVERIFY(QFile::copy(CLARITY_STOCK_BIBLE, installedBiblePath()));
    QFile::setPermissions(installedBiblePath(), QFile::ReadOwner | QFile::WriteOwner);
}

bool importTestBible(BibleDatabase* database)
{
    TranslationInfo info;
    info.code = "TEST";
    ImportedVerse verse;
    verse.book = "John";
    verse.chapter = 3;
    verse.verse = 16;
    verse.text = "Imported text";
    return database->importTranslation(info, {verse});
}

} // namespace

class ControlWindowDataSafetyTest : public QObject {
    Q_OBJECT

private:
    /// Start a second Clarity that opens @p file (or a new presentation), edits
    /// it, and keeps running. Returns once its work is safely on disk.
    static void startEditingProcess(QProcess& process, const QString& file = QString())
    {
        const int before = recoveryFileCount();
        process.setProcessChannelMode(QProcess::ForwardedChannels);
        process.start(QCoreApplication::applicationFilePath(), {"--edit-and-wait", file});
        QVERIFY(process.waitForStarted());
        QTRY_VERIFY2_WITH_TIMEOUT(recoveryFileCount() > before,
                                  "the edit was never autosaved", 15000);
    }

    /// Kill without warning. No destructor or closeEvent runs.
    static void crash(QProcess& process)
    {
        process.kill();
        QVERIFY(process.waitForFinished());
    }

private slots:
    void init()
    {
        wipeStorage();
        installStockBible();
    }

    // ---- Crash recovery -------------------------------------------------

    void unsavedWorkIsRestoredAfterCrash()
    {
        QProcess process;
        startEditingProcess(process);
        if (QTest::currentTestFailed()) return;
        crash(process);

        ControlWindow window;
        DialogAnswerer answer("Restore");
        QVERIFY(call(window, "runStartupChecks"));

        QCOMPARE(answer.seen.size(), 1);
        QVERIFY2(allText(window).contains(EDITED_TEXT), qPrintable(allText(window)));
        // Restored work is still unsaved, and must be shown as such
        QVERIFY(window.windowTitle().endsWith('*'));
        // ...and still protected if the program goes down again straight away
        QCOMPARE(recoveryFileCount(), 1);
    }

    void restoredWorkStillBelongsToItsFile()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("Sunday.cly");
        QVERIFY(writeFile(path, QJsonDocument(Presentation("Sunday").toJson()).toJson()));
        QProcess process;
        startEditingProcess(process, path);
        if (QTest::currentTestFailed()) return;
        crash(process);
        // Autosave must never write into the user's own file
        QVERIFY(!readFile(path).contains(EDITED_TEXT));

        ControlWindow window;
        DialogAnswerer answer("Restore");
        QVERIFY(call(window, "runStartupChecks"));
        QVERIFY(call(window, "savePresentation"));

        QVERIFY(readFile(path).contains(EDITED_TEXT));
    }

    void postponedRecoveryIsOfferedAgain()
    {
        QProcess process;
        startEditingProcess(process);
        if (QTest::currentTestFailed()) return;
        crash(process);

        for (int launch = 0; launch < 2; ++launch) {
            ControlWindow window;
            DialogAnswerer answer("(press Escape)");
            QVERIFY(call(window, "runStartupChecks"));
            QCOMPARE(answer.seen.size(), 1);
        }
    }

    void deletedRecoveryIsNotOfferedAgain()
    {
        QProcess process;
        startEditingProcess(process);
        if (QTest::currentTestFailed()) return;
        crash(process);

        {
            ControlWindow window;
            DialogAnswerer answer("Delete");
            QVERIFY(call(window, "runStartupChecks"));
            QCOMPARE(answer.seen.size(), 1);
        }
        QCOMPARE(recoveryFileCount(), 0);
    }

    // A second window must not offer (or delete) work still open in the first.
    void workOpenInAnotherInstanceIsNotOffered()
    {
        QProcess process;
        startEditingProcess(process);
        if (QTest::currentTestFailed()) return;

        ControlWindow window;
        DialogAnswerer answer("Delete");
        QVERIFY(call(window, "runStartupChecks"));

        QCOMPARE(answer.seen, QStringList());
        QCOMPARE(recoveryFileCount(), 1);
        crash(process);
    }

    void savingRemovesTheRecoveryFile()
    {
        QTemporaryDir dir;
        ControlWindow window;
        QVERIFY(call(window, "newPresentation"));
        edit(window);
        QTRY_COMPARE_WITH_TIMEOUT(recoveryFileCount(), 1, 15000);

        SaveAsDriver driver(dir.filePath("Saved.cly"));
        QVERIFY(call(window, "saveAsPresentation"));

        QVERIFY(readFile(dir.filePath("Saved.cly")).contains(EDITED_TEXT));
        QCOMPARE(recoveryFileCount(), 0);
    }

    void discardingOnCloseRemovesTheRecoveryFile()
    {
        ControlWindow window;
        window.show();
        QVERIFY(call(window, "newPresentation"));
        edit(window);
        QTRY_COMPARE_WITH_TIMEOUT(recoveryFileCount(), 1, 15000);

        DialogAnswerer answer("Discard");
        QVERIFY(window.close());

        QCOMPARE(recoveryFileCount(), 0);
    }

    // ---- Warnings about libraries ---------------------------------------

    void damagedSongLibraryIsReported()
    {
        QVERIFY(writeFile(configDir() + "/songs.json", "not json"));

        ControlWindow window;
        DialogAnswerer answer("OK");
        QVERIFY(call(window, "runStartupChecks"));

        QCOMPARE(answer.seen.size(), 1);
        // The message must lead the user to the preserved copy
        const QStringList kept = QDir(configDir()).entryList({"songs.json.*"}, QDir::Files);
        QCOMPARE(kept.size(), 1);
        QVERIFY2(answer.seen.first().contains(kept.first()), qPrintable(answer.seen.first()));
    }

    void healthyStartIsSilent()
    {
        ControlWindow window;
        DialogAnswerer answer("OK");
        QVERIFY(call(window, "runStartupChecks"));
        QCOMPARE(answer.seen, QStringList());
    }

    // ---- Imported Bibles ------------------------------------------------

    void importedBibleSurvivesAnUpdate()
    {
        {
            ControlWindow window;
            QVERIFY(importTestBible(window.findChild<BibleDatabase*>()));
        }
        installStockBible();   // the update

        ControlWindow window;
        QVERIFY(window.findChild<BibleDatabase*>()->translationExists("TEST"));
        QVERIFY(window.findChild<BibleDatabase*>()->translationExists("KJV"));
    }

    // Versions before this fix stored imports in the program folder. Those
    // must be carried over the first time the fixed version runs.
    void bibleImportedByAnOlderVersionIsCarriedOver()
    {
        {
            BibleDatabase old;
            QVERIFY(old.initialize(installedBiblePath()));
            QVERIFY(importTestBible(&old));
        }
        { ControlWindow firstRunOfFixedVersion; }
        installStockBible();   // a later update

        ControlWindow window;
        QVERIFY(window.findChild<BibleDatabase*>()->translationExists("TEST"));
    }

    // Scripture must keep working even if the personal copy is damaged, and
    // the damaged copy (which may hold imports) must not be destroyed.
    void damagedPersonalBibleFallsBackToInstalledOne()
    {
        const QString personal = appDataDir() + "/data/bible.db";
        QVERIFY(writeFile(personal, "this is not a database"));

        ControlWindow window;
        QVERIFY(window.findChild<BibleDatabase*>()->translationExists("KJV"));
        QCOMPARE(readFile(personal), QByteArray("this is not a database"));

        DialogAnswerer answer("OK");
        QVERIFY(call(window, "runStartupChecks"));
        QCOMPARE(answer.seen.size(), 1);
        QVERIFY(answer.seen.first().contains("bible.db"));
    }

    // ---- Save As --------------------------------------------------------

    // A Save As that failed used to redirect every later Ctrl+S to the bad
    // location, so work stopped reaching the original file.
    void failedSaveAsKeepsTheOriginalFile()
    {
        QTemporaryDir dir;
        const QString original = dir.filePath("Original.cly");
        // A folder with the target's name makes the write fail on every platform
        QVERIFY(QDir(dir.path()).mkdir("Blocked.cly"));
        ControlWindow window;
        QVERIFY(call(window, "newPresentation"));
        {
            SaveAsDriver driver(original);
            QVERIFY(call(window, "saveAsPresentation"));
        }
        edit(window);
        {
            // Typed without the extension so the dialog doesn't enter the folder
            SaveAsDriver driver(dir.filePath("Blocked"));
            DialogAnswerer answer("OK");
            QVERIFY(call(window, "saveAsPresentation"));
            QVERIFY(!answer.seen.isEmpty());
        }

        DialogAnswerer answer("OK");   // an error box must fail the test, not hang it
        QVERIFY(call(window, "savePresentation"));

        QVERIFY(readFile(original).contains(EDITED_TEXT));
    }

    // ".cly" is added after the file dialog has done its own overwrite check,
    // so typing "Easter" silently replaced an existing Easter.cly.
    void saveAsAsksBeforeReplacingAfterAddingExtension()
    {
        QTemporaryDir dir;
        const QString existing = dir.filePath("Easter.cly");
        QVERIFY(writeFile(existing, "last year's service"));
        ControlWindow window;
        QVERIFY(call(window, "newPresentation"));

        SaveAsDriver driver(dir.filePath("Easter"));
        DialogAnswerer answer("No");
        QVERIFY(call(window, "saveAsPresentation"));

        QCOMPARE(readFile(existing), QByteArray("last year's service"));
    }
};

/// Body of the second process: make an unsaved edit, then idle until killed.
static int editAndWait(const QString& file)
{
    ControlWindow window;
    if (file.isEmpty()) {
        call(window, "newPresentation");
    } else {
        // openFile() is not a slot; the start page's recent list leads to it
        QMetaObject::invokeMethod(window.findChild<StartupWidget*>(), "openRecentRequested",
                                  Qt::DirectConnection, Q_ARG(QString, file));
    }
    edit(window);
    return QApplication::exec();
}

int main(int argc, char* argv[])
{
    // No screen needed, and no native dialogs the tests could not drive.
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);

    // Each process gets its own temp folder: ControlWindow claims the
    // "clarity-ipc" socket there on Unix, and must not take it from a real,
    // running Clarity (or from the other test process).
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
    }

    const QStringList args = app.arguments();
    if (args.value(1) == "--edit-and-wait")
        return editAndWait(args.value(2));

    ControlWindowDataSafetyTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "ControlWindowDataSafetyTest.moc"
