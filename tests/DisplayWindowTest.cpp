// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Where a display window goes, and what happens when screens come and go.
 *
 * Qt's "offscreen" platform can be told at runtime which screens exist. That
 * uses Qt-internal headers, as Qt's own screen tests do; there is no public way
 * to simulate unplugging a projector.
 */

#include "Core/DisplayWindow.h"
#include "Core/SleepBlocker.h"

#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <QWindow>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformnativeinterface.h>
#include <private/qguiapplication_p.h>

using namespace Clarity;

namespace {

const char* const LAPTOP = "Laptop";
const char* const PROJECTOR = "Projector";
const char* const STAGE = "Stage";

/// Connect exactly these screens, side by side. The first one is primary.
void connectScreens(const QStringList& names)
{
    QJsonArray screens;
    for (const QString& name : names) {
        // Position by name, so a screen keeps its place when others go away
        const int column = QStringList{LAPTOP, PROJECTOR, STAGE}.indexOf(name);
        screens.append(QJsonObject{{"name", name}, {"x", column * 1000}, {"y", 0},
                                   {"width", 1000}, {"height", 700},
                                   {"logicalDpi", 96}, {"logicalBaseDpi", 96}, {"dpr", 1.0}});
    }
    const QJsonObject configuration{{"synchronousWindowSystemEvents", true},
                                    {"windowFrameMargins", false},
                                    {"screens", screens}};

    auto* platform = QGuiApplicationPrivate::platformIntegration()->nativeInterface();
    using SetConfiguration = void (*)(const QJsonObject&, QPlatformNativeInterface*);
    auto setConfiguration = reinterpret_cast<SetConfiguration>(
        platform->nativeResourceForIntegration("setConfiguration"));
    QVERIFY(setConfiguration);
    setConfiguration(configuration, platform);
    QCOMPARE(QGuiApplication::screens().size(), names.size());
}

/// Name of the screen the window is showing on, or "hidden"
QString placeOf(const QWindow& window)
{
    if (!window.isVisible())
        return "hidden";
    // Judge by where the window really is, not only by what it claims
    const QScreen* screen = window.screen();
    return window.geometry() == screen->geometry() ? screen->name() : "misplaced";
}

} // namespace

class DisplayWindowTest : public QObject {
    Q_OBJECT

private slots:
    void screenChoice_data()
    {
        QTest::addColumn<int>("setting");
        QTest::addColumn<int>("count");
        QTest::addColumn<int>("primary");
        QTest::addColumn<int>("avoid");
        QTest::addColumn<int>("expected");
        const int A = DisplayWindow::AUTOMATIC;
        const int NONE = DisplayWindow::NO_SCREEN;

        QTest::newRow("automatic uses the other screen")        << A << 2 << 0 << NONE << 1;
        QTest::newRow("automatic when the primary is second")   << A << 2 << 1 << NONE << 0;
        QTest::newRow("automatic with a single screen")         << A << 1 << 0 << NONE << 0;
        QTest::newRow("automatic leaves the output's screen")   << A << 3 << 0 << 1    << 2;
        QTest::newRow("automatic, output has the only other")   << A << 2 << 0 << 1    << 0;
        QTest::newRow("chosen screen")                          << 1 << 3 << 0 << NONE << 1;
        QTest::newRow("chosen screen may be the primary")       << 0 << 2 << 0 << NONE << 0;
        QTest::newRow("chosen screen isn't connected")          << 1 << 1 << 0 << NONE << NONE;
    }
    void screenChoice()
    {
        QFETCH(int, setting);
        QFETCH(int, count);
        QFETCH(int, primary);
        QFETCH(int, avoid);
        QTEST(DisplayWindow::chooseScreen(setting, count, primary, avoid), "expected");
    }

    void unpluggedScreenHidesTheWindowUntilItReturns_data()
    {
        QTest::addColumn<int>("setting");
        QTest::newRow("automatic") << DisplayWindow::AUTOMATIC;
        QTest::newRow("chosen screen") << 1;
    }
    void unpluggedScreenHidesTheWindowUntilItReturns()
    {
        QFETCH(int, setting);
        connectScreens({LAPTOP, PROJECTOR});
        QWindow window;
        DisplayWindow display(&window, setting);
        display.start();
        QTRY_COMPARE(placeOf(window), PROJECTOR);
        QVERIFY(display.available());

        // Qt quits an app when its last window closes; hiding must not count
        QSignalSpy closed(qGuiApp, &QGuiApplication::lastWindowClosed);
        connectScreens({LAPTOP});
        // Watch for a while: it must never appear over the operator's controls
        for (int i = 0; i < 50; ++i) {
            QCOMPARE(placeOf(window), QString("hidden"));
            QTest::qWait(20);
        }
        QVERIFY(!display.available());

        connectScreens({LAPTOP, PROJECTOR});
        QTRY_COMPARE(placeOf(window), PROJECTOR);
        QVERIFY(display.available());
        QCOMPARE(closed.count(), 0);
    }

    void missingScreenAtLaunchIsWaitedFor()
    {
        connectScreens({LAPTOP});
        QWindow window;
        DisplayWindow display(&window, 1);
        display.start();
        QTest::qWait(100);
        QCOMPARE(placeOf(window), QString("hidden"));
        QVERIFY(!display.available());

        connectScreens({LAPTOP, PROJECTOR});
        QTRY_COMPARE(placeOf(window), PROJECTOR);
    }

    void projectorPluggedInLateIsUsed()
    {
        connectScreens({LAPTOP});
        QWindow window;
        DisplayWindow display(&window, DisplayWindow::AUTOMATIC);
        display.start();
        QTRY_COMPARE(placeOf(window), LAPTOP);

        connectScreens({LAPTOP, PROJECTOR});
        QTRY_COMPARE(placeOf(window), PROJECTOR);
    }

    void hiddenWindowStaysHiddenWhenItsScreenReturns()
    {
        connectScreens({LAPTOP, PROJECTOR});
        QWindow window;
        DisplayWindow display(&window, 1);
        display.start();
        display.toggleVisibility();
        QCOMPARE(placeOf(window), QString("hidden"));

        connectScreens({LAPTOP});
        QTest::qWait(600);
        connectScreens({LAPTOP, PROJECTOR});
        QTest::qWait(600);
        QCOMPARE(placeOf(window), QString("hidden"));

        display.toggleVisibility();
        QTRY_COMPARE(placeOf(window), PROJECTOR);
    }

    // For an output restarted after a crash: see DisplayFailureTest
    void automaticCanBeToldToWaitForAnotherScreen()
    {
        connectScreens({LAPTOP});
        QWindow window;
        DisplayWindow display(&window, DisplayWindow::AUTOMATIC);
        display.waitForOwnScreen();
        display.start();
        QTest::qWait(100);
        QCOMPARE(placeOf(window), QString("hidden"));
        QVERIFY(!display.available());

        connectScreens({LAPTOP, PROJECTOR});
        QTRY_COMPARE(placeOf(window), PROJECTOR);
    }

    // Pressing "show" while the projector is missing must not put the slides
    // on the operator's screen, but must say again why nothing appeared.
    void showingWithoutAScreenOnlyRepeatsTheStatus()
    {
        connectScreens({LAPTOP});
        QWindow window;
        DisplayWindow display(&window, 1);
        display.start();
        QTest::qWait(100);
        QSignalSpy status(&display, &DisplayWindow::statusChanged);

        display.toggleVisibility();

        QCOMPARE(placeOf(window), QString("hidden"));
        QCOMPARE(status.count(), 1);
        connectScreens({LAPTOP, PROJECTOR});
        QTRY_COMPARE(placeOf(window), PROJECTOR);
    }

    // Only checks when it is requested; that Windows obeys needs a manual test
    void computerIsKeptAwakeOnlyWhileShowing()
    {
        connectScreens({LAPTOP, PROJECTOR});
        QWindow window;
        SleepBlocker blocker;
        DisplayWindow display(&window, 1);
        display.setSleepBlocker(&blocker);
        QVERIFY(!blocker.isActive());

        display.start();
        QVERIFY(blocker.isActive());

        display.toggleVisibility();       // hidden by the operator
        QVERIFY(!blocker.isActive());
        display.toggleVisibility();
        QVERIFY(blocker.isActive());

        connectScreens({LAPTOP});         // unplugged
        QTRY_VERIFY(!blocker.isActive());
        connectScreens({LAPTOP, PROJECTOR});
        QTRY_VERIFY(blocker.isActive());
    }

    void changedSettingMovesTheWindow()
    {
        connectScreens({LAPTOP, PROJECTOR, STAGE});
        QWindow window;
        DisplayWindow display(&window, 1);
        display.start();
        QTRY_COMPARE(placeOf(window), PROJECTOR);

        display.setScreenSetting(2);
        QTRY_COMPARE(placeOf(window), STAGE);
    }

    void confidenceMonitorLeavesTheOutputAlone()
    {
        connectScreens({LAPTOP, PROJECTOR, STAGE});
        QWindow window;
        DisplayWindow display(&window, DisplayWindow::AUTOMATIC);
        display.avoidScreenOf(DisplayWindow::AUTOMATIC);
        display.start();
        QTRY_COMPARE(placeOf(window), STAGE);
    }
};

int main(int argc, char* argv[])
{
    // Screens can only be simulated on this platform
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    DisplayWindowTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "DisplayWindowTest.moc"
