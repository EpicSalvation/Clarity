// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * What the control window does when a display process dies, is closed, never
 * starts, or has no screen to show on.
 *
 * ControlWindow launches displays by running its own executable with
 * "--output". Here that executable is this test, so main() plays the part of
 * the display (see runFakeDisplay()). The processes, the crashes and the IPC
 * are therefore all real; only the rendering is left out.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Control/SettingsDialog.h"
#include "Core/IpcClient.h"
#include "Core/IpcServer.h"
#include "Core/PresentationModel.h"
#include "Core/SettingsManager.h"

#include <QApplication>
#include <QJsonDocument>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <cstdlib>

using namespace Clarity;
using namespace TestSupport;

namespace {

// Slide texts that tell the fake display to do something
const char* const CRASH = "CRASH NOW";
const char* const CLOSE = "CLOSE THE WINDOW";

bool call(ControlWindow& window, const char* slot)
{
    return QMetaObject::invokeMethod(&window, slot, Qt::DirectConnection);
}

QString logPath() { return qEnvironmentVariable("CLARITY_TEST_LOG"); }

/// Everything the fake displays logged: one "start" line per process, and one
/// line per message received.
QStringList displayLog()
{
    return QString::fromUtf8(readFile(logPath())).split('\n', Qt::SkipEmptyParts);
}
int starts() { return displayLog().count("start"); }

QString alertText(ControlWindow& window)
{
    auto* label = window.findChild<QLabel*>("displayAlertText");
    return label && label->isVisible() ? label->text() : QString();
}

bool outputConnected(ControlWindow& window)
{
    return window.findChild<IpcServer*>()->hasClientType("output");
}

} // namespace

class DisplayFailureTest : public QObject {
    Q_OBJECT

private:
    /// A window with a presentation (slide 0 is harmless) and a running output.
    static void startService(ControlWindow& window, const QStringList& moreSlides = {})
    {
        window.show();
        QVERIFY(call(window, "newPresentation"));
        for (const QString& text : moreSlides) {
            window.findChild<PresentationModel*>()->addSlide(Slide(text, Qt::blue, Qt::white));
        }
        QVERIFY(call(window, "toggleOutputDisplay"));
        QTRY_VERIFY_WITH_TIMEOUT(displayLog().contains("slide New Slide"), 10000);
    }

private slots:
    void init()
    {
        wipeStorage();
        QFile::remove(logPath());
        qunsetenv("CLARITY_TEST_NEVER_CONNECT");
    }

    void cleanup()
    {
        // Displays outlive the window that launched them, by design. Give them
        // a moment to act on "quit" so they can't join the next test.
        QTest::qWait(300);
    }

    // ---- The control app itself -----------------------------------------

    // Writing to a dead client reports the disconnection from inside the write.
    // The server then removed it from the list it was still looping over.
    void sendingToDeadDisplaysDoesNotCrash_data()
    {
        QTest::addColumn<bool>("toAll");
        QTest::newRow("one type") << false;
        QTest::newRow("all") << true;
    }
    void sendingToDeadDisplaysDoesNotCrash()
    {
        QFETCH(bool, toAll);
        IpcServer server;
        QVERIFY(server.start());
        for (int round = 0; round < 20; ++round) {
            QList<IpcClient*> clients;
            for (int i = 0; i < 6; ++i) {
                clients << new IpcClient("output", this);
                clients.last()->connectToServer();
            }
            QSignalSpy identified(&server, &IpcServer::messageReceived);
            QTRY_COMPARE(identified.count(), 6);

            // All gone before the server's event loop can notice
            qDeleteAll(clients);
            const QJsonObject message{{"type", "clearOutput"}};
            for (int i = 0; i < 3; ++i) {
                if (toAll)
                    server.sendToAll(message);
                else
                    server.sendToClientType("output", message);
            }
            QTRY_VERIFY(!server.hasClientType("output"));
        }
    }

    // ---- Output crashes --------------------------------------------------

    void crashedOutputIsRestartedWithTheLiveSlide()
    {
        ControlWindow window;
        startService(window, {CRASH, "After the crash"});
        if (QTest::currentTestFailed()) return;

        // The operator carries on. Done straight from the signal, because the
        // replacement is too quick to reliably catch the output being away.
        connect(window.findChild<IpcServer*>(), &IpcServer::clientLost, &window,
                [&window] { call(window, "onNextSlide"); });
        QVERIFY(call(window, "onNextSlide"));            // crashes the output

        QTRY_COMPARE_WITH_TIMEOUT(starts(), 2, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(displayLog().last(), QString("slide After the crash"), 10000);
        QVERIFY(!alertText(window).isEmpty());           // and is told about it
    }

    // Coming back with the slide showing would defeat a deliberate blackout.
    void restartedOutputStaysBlackedOut()
    {
        ControlWindow window;
        startService(window, {"Second"});
        if (QTest::currentTestFailed()) return;
        QVERIFY(call(window, "blackScreen"));
        QTRY_COMPARE(displayLog().last(), QString("clearOutput"));

        window.findChild<IpcServer*>()->sendToClientType("output", {{"type", "crash"}});

        QTRY_COMPARE_WITH_TIMEOUT(starts(), 2, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(displayLog().last(), QString("clearOutput"), 10000);
        QTest::qWait(300);   // nothing may follow it either
        QCOMPARE(displayLog().last(), QString("clearOutput"));
    }

    void connectingConfidenceMonitorKeepsBlackout()
    {
        ControlWindow window;
        startService(window);
        if (QTest::currentTestFailed()) return;
        QVERIFY(call(window, "blackScreen"));
        QTRY_COMPARE(displayLog().last(), QString("clearOutput"));

        IpcClient confidence("confidence");
        QSignalSpy received(&confidence, &IpcClient::messageReceived);
        confidence.connectToServer();
        QTRY_VERIFY(!received.isEmpty());
        QTest::qWait(200);

        QCOMPARE(displayLog().last(), QString("clearOutput"));
    }

    void closedOutputIsNotRestarted()
    {
        ControlWindow window;
        startService(window, {CLOSE});
        if (QTest::currentTestFailed()) return;

        QVERIFY(call(window, "onNextSlide"));
        QTRY_VERIFY(!outputConnected(window));
        QTest::qWait(1500);

        QCOMPARE(starts(), 1);
        QCOMPARE(alertText(window), QString());
        QCOMPARE(window.findChild<QPushButton*>("goLiveButton")->text(), "Go Live");
    }

    void hiddenOutputIsNotRestarted()
    {
        ControlWindow window;
        startService(window);
        if (QTest::currentTestFailed()) return;
        QVERIFY(call(window, "toggleOutputDisplay"));    // operator hides it
        QTRY_COMPARE(displayLog().last(), QString("toggleVisibility"));

        window.findChild<IpcServer*>()->sendToClientType("output", {{"type", "crash"}});
        QTRY_VERIFY(!outputConnected(window));
        QTest::qWait(1500);

        QCOMPARE(starts(), 1);
    }

    // A slide that always crashes the output must not cause an endless loop.
    void outputThatKeepsCrashingIsGivenUpOn()
    {
        ControlWindow window;
        startService(window, {CRASH});
        if (QTest::currentTestFailed()) return;

        QVERIFY(call(window, "onNextSlide"));
        QTRY_COMPARE_WITH_TIMEOUT(starts(), 4, 20000);   // the first plus 3 restarts
        QTest::qWait(2000);

        QCOMPARE(starts(), 4);
        QVERIFY(!alertText(window).isEmpty());
    }

    void outputThatNeverStartsIsReported()
    {
        qputenv("CLARITY_TEST_NEVER_CONNECT", "1");
        ControlWindow window;
        window.show();
        QVERIFY(call(window, "newPresentation"));
        QVERIFY(call(window, "toggleOutputDisplay"));
        auto* goLive = window.findChild<QPushButton*>("goLiveButton");
        QVERIFY(!goLive->isEnabled());
        QCOMPARE(goLive->text(), "Starting...");
        QTRY_VERIFY_WITH_TIMEOUT(!alertText(window).isEmpty(), 20000);
        QVERIFY(goLive->isEnabled());   // for another try
        QCOMPARE(goLive->text(), "Go Live");
    }

    void pressingLaunchTwiceStartsOneOutput()
    {
        ControlWindow window;
        window.show();
        QVERIFY(call(window, "newPresentation"));
        QVERIFY(call(window, "toggleOutputDisplay"));
        QVERIFY(call(window, "toggleOutputDisplay"));
        QTRY_VERIFY(outputConnected(window));
        QTest::qWait(500);
        QCOMPARE(starts(), 1);
    }

    // ---- Screens ---------------------------------------------------------

    void missingScreenIsReportedUntilItReturns()
    {
        ControlWindow window;
        window.show();
        IpcClient output("output");
        output.connectToServer();
        QTRY_VERIFY(outputConnected(window));

        QJsonObject status{{"type", "screenStatus"}, {"clientType", "output"},
                           {"available", false}, {"visible", false}};
        output.sendMessage(status);
        QTRY_VERIFY(!alertText(window).isEmpty());

        status["available"] = true;
        status["visible"] = true;
        output.sendMessage(status);
        QTRY_COMPARE(alertText(window), QString());
    }

    void closingAWaitingDisplayClearsItsAlert()
    {
        ControlWindow window;
        window.show();
        auto output = std::make_unique<IpcClient>("output");
        output->connectToServer();
        QTRY_VERIFY(outputConnected(window));
        output->sendMessage({{"type", "screenStatus"}, {"clientType", "output"},
                             {"available", false}, {"visible", false}});
        QTRY_VERIFY(!alertText(window).isEmpty());

        output->sendMessage({{"type", "closing"}});
        output.reset();

        QTRY_COMPARE(alertText(window), QString());
        QCOMPARE(starts(), 0);
    }

    // Unplugging a projector can itself crash the output (graphics drivers).
    // The replacement can't know there ever was a projector unless it's told,
    // and would then settle for the operator's own screen.
    void outputRestartedAfterUnpluggingWaitsForTheProjector()
    {
        ControlWindow window;
        startService(window);
        if (QTest::currentTestFailed()) return;
        QVERIFY(!displayLog().contains("must wait for own screen"));

        auto* server = window.findChild<IpcServer*>();
        server->sendToClientType("output", {{"type", "reportOwnScreen"}});
        QTRY_COMPARE(displayLog().last(), QString("reportOwnScreen"));
        server->sendToClientType("output", {{"type", "crash"}});

        QTRY_VERIFY_WITH_TIMEOUT(displayLog().contains("must wait for own screen"), 10000);
    }

    void changingTheScreenSettingReachesARunningOutput()
    {
        ControlWindow window;
        IpcClient output("output");
        QSignalSpy received(&output, &IpcClient::messageReceived);
        output.connectToServer();
        QTRY_VERIFY(outputConnected(window));

        window.findChild<SettingsManager*>()->setOutputScreenIndex(2);

        const auto wasTold = [&received] {
            for (const auto& arguments : received) {
                const QJsonObject message = arguments.first().toJsonObject();
                if (message["type"] == "setScreen")
                    return message["screen"].toInt(-99) == 2;
            }
            return false;
        };
        QTRY_VERIFY(wasTold());
    }

    // Preparing slides at home, without the church's projector, and changing
    // any setting used to replace the chosen screen with the first one.
    void settingsDialogKeepsAScreenThatIsNotConnected()
    {
        SettingsManager settings;
        settings.setOutputScreenIndex(5);
        settings.setConfidenceScreenIndex(6);

        SettingsDialog dialog(&settings);
        auto* buttons = dialog.findChild<QDialogButtonBox*>();
        QVERIFY(buttons);
        buttons->button(QDialogButtonBox::Ok)->click();

        QCOMPARE(dialog.result(), int(QDialog::Accepted));
        QCOMPARE(settings.outputScreenIndex(), 5);
        QCOMPARE(settings.confidenceScreenIndex(), 6);
    }
};

/// Stands in for "Clarity --output": logs what it is told and dies on request.
static int runFakeDisplay()
{
    const auto log = [](const QString& line) {
        QFile file(logPath());
        if (file.open(QIODevice::Append))
            file.write(line.toUtf8() + '\n');
    };
    log("start");
    if (QCoreApplication::arguments().contains("--wait-for-own-screen"))
        log("must wait for own screen");
    if (qEnvironmentVariableIsSet("CLARITY_TEST_NEVER_CONNECT"))
        return 1;

    IpcClient client("output");
    QObject::connect(&client, &IpcClient::messageReceived, [&client, log](const QJsonObject& message) {
        const QString type = message["type"].toString();
        const QString text = message["slide"].toObject()["text"].toString();
        log(type == "slideData" ? "slide " + text : type);
        if (type == "reportOwnScreen") {
            client.sendMessage({{"type", "screenStatus"}, {"clientType", "output"},
                                {"available", true}, {"visible", true}, {"ownScreen", true}});
        }
        // _Exit() skips all cleanup, as a real crash would
        if (type == "crash" || text == CRASH)
            std::_Exit(3);
        if (type == "quit" || text == CLOSE)
            QCoreApplication::quit();
    });
    // Don't outlive the test if its control window goes away or never answers
    QObject::connect(&client, &IpcClient::disconnected, qApp, &QCoreApplication::quit);
    QTimer::singleShot(60000, qApp, &QCoreApplication::quit);
    client.connectToServer();
    return QCoreApplication::exec();
}

int main(int argc, char* argv[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    const bool isDisplay = argc > 1 && qstrcmp(argv[1], "--output") == 0;

    // Private temp folder: it holds the IPC socket (see
    // ControlWindowDataSafetyTest). Displays inherit it, to find that socket.
    std::unique_ptr<QTemporaryDir> temp;
    if (!isDisplay) {
        temp = std::make_unique<QTemporaryDir>();
        qputenv("TMPDIR", temp->path().toLocal8Bit());
        qputenv("CLARITY_TEST_LOG", temp->filePath("display.log").toLocal8Bit());
    }

    QApplication app(argc, argv);
    isolateStorage(isDisplay);
    if (isDisplay)
        return runFakeDisplay();

    {
        SettingsManager settings;
        settings.setHasCompletedMainTour(true);
        settings.setAutoCheckForUpdates(false);
        settings.setRemoteControlEnabled(false);
    }
    DisplayFailureTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "DisplayFailureTest.moc"
