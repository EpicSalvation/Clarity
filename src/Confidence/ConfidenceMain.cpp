// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "ConfidenceMain.h"
#include "ConfidenceDisplay.h"
#include "Core/DisplayWindow.h"
#include "Core/Version.h"
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QCommandLineParser>
#include <QWindow>
#include <QUrl>
#include <QDebug>

namespace Clarity {

int ConfidenceMain::run(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    // Use same org/app name as Control app so QSettings reads the same file
    app.setOrganizationName("Clarity");
    app.setApplicationName("Clarity");
    app.setApplicationVersion(CLARITY_VERSION);
    app.setWindowIcon(QIcon(":/icons/clarity.ico"));

    // Parse command line arguments
    QCommandLineParser parser;
    parser.setApplicationDescription("Clarity Confidence Monitor");
    parser.addHelpOption();
    parser.addVersionOption();

    // Add --confidence option (already processed by Main.cpp, but parser needs to know about it)
    QCommandLineOption confidenceOption("confidence", "Run in confidence monitor mode");
    parser.addOption(confidenceOption);

    QCommandLineOption screenOption("screen",
                                     "Screen index to display on, or -1 to choose automatically",
                                     "index",
                                     QString::number(DisplayWindow::AUTOMATIC));
    parser.addOption(screenOption);

    QCommandLineOption waitOption("wait-for-own-screen",
                                  "When choosing automatically, never use the primary screen");
    parser.addOption(waitOption);

    QCommandLineOption outputScreenOption("output-screen",
                                          "Screen setting of the output display, to stay off it",
                                          "index",
                                          QString::number(DisplayWindow::AUTOMATIC));
    parser.addOption(outputScreenOption);

    parser.process(app);

    // Get screen index from command line
    int screenIndex = parser.value(screenOption).toInt();

    QQmlApplicationEngine engine;

    // Create confidence display controller
    ConfidenceDisplay confidenceDisplay;

    // Expose to QML
    engine.rootContext()->setContextProperty("confidenceDisplay", &confidenceDisplay);

    // Load QML (but don't show window yet)
    engine.load(QUrl("qrc:/qml/ConfidenceMonitor.qml"));

    if (engine.rootObjects().isEmpty()) {
        qCritical() << "Failed to load ConfidenceMonitor.qml";
        return -1;
    }

    // Get the window object
    QWindow* window = qobject_cast<QWindow*>(engine.rootObjects().first());
    if (!window) {
        qWarning() << "ConfidenceMain: Failed to get window object";
        return -1;
    }

    // Shows the window on the right screen, and follows that screen if it is
    // unplugged and reconnected later
    DisplayWindow displayWindow(window, screenIndex);
    if (parser.isSet(waitOption))
        displayWindow.waitForOwnScreen();
    displayWindow.avoidScreenOf(parser.value(outputScreenOption).toInt());
    displayWindow.setIpcClient(confidenceDisplay.ipcClient());
    displayWindow.start();

    return app.exec();
}

} // namespace Clarity
