// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "OutputMain.h"
#include "OutputDisplay.h"
#include "Core/DisplayWindow.h"
#include "Core/SleepBlocker.h"
#include "Core/Version.h"
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QCommandLineParser>
#include <QWindow>
#include <QDebug>
#include <QUrl>

namespace Clarity {

int OutputMain::run(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    // Use same org/app name as Control app so QSettings reads the same file
    app.setOrganizationName("Clarity");
    app.setApplicationName("Clarity");
    app.setApplicationVersion(CLARITY_VERSION);
    app.setWindowIcon(QIcon(":/icons/clarity.ico"));

    // Parse command line arguments
    QCommandLineParser parser;
    parser.setApplicationDescription("Clarity Output Display");
    parser.addHelpOption();
    parser.addVersionOption();

    // Add --output option (already processed by Main.cpp, but parser needs to know about it)
    QCommandLineOption outputOption("output", "Run in output display mode");
    parser.addOption(outputOption);

    QCommandLineOption screenOption("screen",
                                     "Screen index to display on, or -1 to choose automatically",
                                     "index",
                                     QString::number(DisplayWindow::AUTOMATIC));
    parser.addOption(screenOption);

    QCommandLineOption waitOption("wait-for-own-screen",
                                  "When choosing automatically, never use the primary screen");
    parser.addOption(waitOption);

    parser.process(app);

    // Get screen index from command line
    int screenIndex = parser.value(screenOption).toInt();

    QQmlApplicationEngine engine;

    // Create display controller
    OutputDisplay displayController;

    // Expose to QML
    engine.rootContext()->setContextProperty("displayController", &displayController);

    // Load QML (but don't show window yet)
    engine.load(QUrl("qrc:/qml/OutputDisplay.qml"));

    if (engine.rootObjects().isEmpty()) {
        return -1;
    }

    // Get the window object
    QWindow* window = qobject_cast<QWindow*>(engine.rootObjects().first());
    if (!window) {
        qWarning() << "OutputMain: Failed to get window object";
        return -1;
    }

    // Lives in this process rather than the control app, so the projector stays
    // on even if the control app crashes. Declared before displayWindow, which
    // uses it.
    SleepBlocker sleepBlocker;

    // Shows the window on the right screen, and follows that screen if it is
    // unplugged and reconnected later
    DisplayWindow displayWindow(window, screenIndex);
    if (parser.isSet(waitOption))
        displayWindow.waitForOwnScreen();
    displayWindow.setIpcClient(displayController.ipcClient());
    displayWindow.setSleepBlocker(&sleepBlocker);
    displayWindow.start();

    return app.exec();
}

} // namespace Clarity
