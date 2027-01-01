// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "ControlWindow.h"
#include "AppStyle.h"
#include "TourOverlay.h"
#include "SettingsDialog.h"
#include "SlideEditorDialog.h"
#include "ScriptureInsertDialog.h"
#include "SongEditorDialog.h"
#include "SongLibraryDialog.h"
#include "ThemeSelectorDialog.h"
#include "Core/LogFile.h"
#include "Core/SlidePreviewRenderer.h"
#include "Core/PresentationItem.h"
#include "Core/SongItem.h"
#include "Core/PictureJson.h"
#include "Core/SavedVideos.h"
#include "Core/ScriptureItem.h"
#include "Core/EsvScriptureItem.h"
#include "Core/ApiBibleScriptureItem.h"
#include "Core/CustomSlideItem.h"
#include "Core/SlideGroupItem.h"
#include "Core/Version.h"
#include <QApplication>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QToolBar>
#include <QStatusBar>
#include <QMenuBar>
#include <QMenu>
#include <QFileDialog>
#include <QMessageBox>
#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QCloseEvent>
#include <QMouseEvent>
#include <QDir>
#include <QStandardPaths>
#include <QTimer>
#include <QLocale>
#include <QShortcut>
#include <QInputDialog>
#include <QDialog>
#include <QPixmap>
#include <QBuffer>
#include <QDebug>
#include <QProcess>
#include <QProgressDialog>
#include <QTemporaryDir>
#include <QEventLoop>
#include <QCollator>
#include <QFileInfo>
#include <QDesktopServices>
#include <cstdlib>
#include <utility>

namespace Clarity {

// How long an edit may stay unprotected against a crash. Short enough to lose
// next to nothing, long enough that a burst of edits is written only once.
static constexpr int AUTOSAVE_DELAY_MS = 5000;

ControlWindow::ControlWindow(QWidget* parent)
    : QMainWindow(parent)
    , m_insertToolBar(nullptr)
    , m_settingsAction(nullptr)
    , m_stackedWidget(nullptr)
    , m_startupWidget(nullptr)
    , m_editingWidget(nullptr)
    , m_slideListView(nullptr)
    , m_slideGridView(nullptr)
    , m_slideDelegate(nullptr)
    , m_livePreviewPanel(nullptr)
    , m_mediaDrawer(nullptr)
    , m_addSlideToGroupBtn(nullptr)
    , m_mainSplitter(nullptr)
    , m_toggleMediaDrawerAction(nullptr)
    , m_statusLabel(nullptr)
    , m_saveAction(nullptr)
    , m_saveAsAction(nullptr)
    , m_closeAction(nullptr)
    , m_editMenu(nullptr)
    , m_viewMenu(nullptr)
    , m_presentationModel(new PresentationModel(this))
    , m_itemListModel(new ItemListModel(this))
    , m_slideFilterProxy(new SlideFilterProxyModel(this))
    , m_ipcServer(new IpcServer(this))
    , m_processManager(new ProcessManager(this))
    , m_settingsManager(new SettingsManager(this))
    , m_bibleDatabase(new BibleDatabase(this))
    , m_songLibrary(new SongLibrary(this))
    , m_slideGroupLibrary(new SlideGroupLibrary(this))
    , m_themeManager(new ThemeManager(this))
    , m_mediaLibrary(new MediaLibrary(this))
    , m_thumbnailGenerator(new VideoThumbnailGenerator(this))
    , m_remoteServer(new RemoteServer(8080, this))
    , m_autoAdvanceTimer(new AutoAdvanceTimer(this))
    , m_undoManager(new UndoManager(this))
    , m_esvApiClient(new EsvApiClient(this))
    , m_apiBibleClient(new ApiBibleClient(this))
    , m_undoAction(nullptr)
    , m_redoAction(nullptr)
    , m_remoteStatusLabel(nullptr)
    , m_currentFilePath("")
    , m_isDirty(false)
    , m_recoveryStore(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                      + "/recovery")
    , m_autosaveTimer(new QTimer(this))
{
    m_autosaveTimer->setSingleShot(true);
    m_autosaveTimer->setInterval(AUTOSAVE_DELAY_MS);
    connect(m_autosaveTimer, &QTimer::timeout, this, &ControlWindow::autosaveForRecovery);

    auto* usageTimer = new QTimer(this);
    usageTimer->setObjectName("songUsageTimer");   // for the tests, which can't wait that long
    connect(usageTimer, &QTimer::timeout, this, &ControlWindow::trackSongUsage);
    usageTimer->start(1000);   // SongUsageTracker counts seconds

    setupUI();
    setupShortcuts();

    // Set up video thumbnail generator for slide previews
    SlidePreviewRenderer::setVideoThumbnailGenerator(m_thumbnailGenerator);

    // Refresh slide views when video thumbnails are generated
    connect(m_thumbnailGenerator, &VideoThumbnailGenerator::thumbnailReady,
            this, [this](const QString& /*videoPath*/, const QImage& /*thumbnail*/) {
        // Invalidate cached thumbnails and repaint
        m_slideDelegate->invalidateCache();
        m_slideGridView->viewport()->update();
        m_slideListView->viewport()->update();
    });

    showStartupScreen();

    // Initialize Bible database
    initializeBibleDatabase();

    // Load song library
    const bool firstStart = !QFile::exists(m_songLibrary->storage().path());
    m_songLibrary->loadLibrary();
    // Something to try things out with. Only once: after that the library
    // exists, even if all songs were deleted from it.
    if (firstStart)
        m_songLibrary->addSamples(QCoreApplication::applicationDirPath()
                                  + "/config/Clarity/songs.json");

    // Load slide group library
    m_slideGroupLibrary->loadLibrary();

    // Pass settings manager and IPC server to process manager
    m_processManager->setSettingsManager(m_settingsManager);
    m_processManager->setIpcServer(m_ipcServer);

    // Start IPC server
    if (m_ipcServer->start()) {
        m_statusLabel->clear();
    } else {
        m_statusLabel->setText(tr("The output can't connect to this window. Close Clarity and start it again."));
    }

    // Connect IPC signals
    connect(m_ipcServer, &IpcServer::clientConnected, this, &ControlWindow::onClientConnected);
    connect(m_ipcServer, &IpcServer::clientDisconnected, this, &ControlWindow::onClientDisconnected);
    connect(m_ipcServer, &IpcServer::messageReceived, this, &ControlWindow::onMessageReceived);

    // Notice displays that crash, don't start, or need to move
    connect(m_ipcServer, &IpcServer::clientLost, this, &ControlWindow::onDisplayLost);
    connect(m_processManager, &ProcessManager::launchFailed,
            this, &ControlWindow::onDisplayLaunchFailed);
    connect(m_settingsManager, &SettingsManager::outputScreenIndexChanged,
            this, &ControlWindow::sendScreenSettings);
    connect(m_settingsManager, &SettingsManager::confidenceScreenIndexChanged,
            this, &ControlWindow::sendScreenSettings);

    // Start remote control server if enabled
    if (m_settingsManager->remoteControlEnabled()) {
        m_remoteServer->setPort(m_settingsManager->remoteControlPort());
        m_remoteServer->setPin(m_settingsManager->remoteControlPinEnabled(),
                               m_settingsManager->remoteControlPin());
        startRemoteServer();
    }

    // Connect remote server signals
    connect(m_remoteServer, &RemoteServer::navigationRequested,
            this, &ControlWindow::onRemoteNavigation);
    connect(m_remoteServer, &RemoteServer::clientConnected, this, [this]() {
        updateRemoteServer();
        // Update status label with client count
        int clients = m_remoteServer->connectedClientCount();
        m_remoteStatusLabel->setText(tr("Remote: %1 (%n client(s))", "", clients)
            .arg(m_remoteServer->serverUrl()));
    });
    connect(m_remoteServer, &RemoteServer::clientDisconnected, this, [this]() {
        int clients = m_remoteServer->connectedClientCount();
        if (clients > 0) {
            m_remoteStatusLabel->setText(tr("Remote: %1 (%n client(s))", "", clients)
                .arg(m_remoteServer->serverUrl()));
        } else {
            m_remoteStatusLabel->setText(tr("Remote: %1").arg(m_remoteServer->serverUrl()));
        }
    });
    connect(m_remoteServer, &RemoteServer::runningChanged, this, [this](bool running) {
        if (running) {
            m_remoteStatusLabel->setText(tr("Remote: %1").arg(m_remoteServer->serverUrl()));
        } else {
            m_remoteStatusLabel->setText("");
        }
    });

    m_mediaLibrary->setUsageCheck([this](const QString& path) { return usesVideo(path); });

    // Update remote server settings when they change
    connect(m_settingsManager, &SettingsManager::remoteControlSettingsChanged, this, [this]() {
        bool shouldBeRunning = m_settingsManager->remoteControlEnabled();
        quint16 newPort = m_settingsManager->remoteControlPort();
        bool isRunning = m_remoteServer->isRunning();
        quint16 currentPort = m_remoteServer->port();

        // Handle enable/disable and port changes
        if (shouldBeRunning) {
            if (!isRunning) {
                // Start the server
                m_remoteServer->setPort(newPort);
                m_remoteServer->setPin(m_settingsManager->remoteControlPinEnabled(),
                                       m_settingsManager->remoteControlPin());
                startRemoteServer();
            } else if (currentPort != newPort) {
                // Port changed - restart on new port
                m_remoteServer->stop();
                m_remoteServer->setPort(newPort);
                m_remoteServer->setPin(m_settingsManager->remoteControlPinEnabled(),
                                       m_settingsManager->remoteControlPin());
                startRemoteServer();
            } else {
                // Just update PIN settings
                m_remoteServer->setPin(m_settingsManager->remoteControlPinEnabled(),
                                       m_settingsManager->remoteControlPin());
            }
        } else {
            // Stop the server
            if (isRunning)
                m_remoteServer->stop();
            m_remoteStatusLabel->setText("");   // or a message that it couldn't start
        }
    });

    // Connect auto-advance timer
    connect(m_autoAdvanceTimer, &AutoAdvanceTimer::expired, this, &ControlWindow::onAutoAdvanceExpired);
    connect(m_autoAdvanceTimer, &AutoAdvanceTimer::tick, this, [this](int seconds) {
        m_livePreviewPanel->setAutoAdvanceCountdown(seconds, m_autoAdvanceTimer->totalDuration());
        broadcastAutoAdvanceState();
    });
    connect(m_autoAdvanceTimer, &AutoAdvanceTimer::stateChanged, this, [this]() {
        m_livePreviewPanel->setAutoAdvanceActive(m_autoAdvanceTimer->isActive());
        // First the time, which also removes an earlier "(paused)"
        m_livePreviewPanel->setAutoAdvanceCountdown(m_autoAdvanceTimer->remainingSeconds(),
                                                    m_autoAdvanceTimer->totalDuration());
        m_livePreviewPanel->setAutoAdvancePaused(m_autoAdvanceTimer->isPaused());
        broadcastAutoAdvanceState();
    });

    // Connect presentation modification signal
    connect(m_presentationModel, &PresentationModel::presentationModified, this, &ControlWindow::onPresentationModified);

    // Connect undo/redo state updates
    connect(m_undoManager, &UndoManager::undoRedoStateChanged, this, [this]() {
        m_undoAction->setEnabled(m_undoManager->canUndo());
        m_redoAction->setEnabled(m_undoManager->canRedo());
        m_undoAction->setText(m_undoManager->canUndo()
            ? tr("&Undo %1").arg(m_undoManager->undoDescription())
            : tr("&Undo"));
        m_redoAction->setText(m_undoManager->canRedo()
            ? tr("&Redo %1").arg(m_undoManager->redoDescription())
            : tr("&Redo"));
    });

    // Connect drag-drop aboutToMutate signals for undo snapshots
    connect(m_presentationModel, &PresentationModel::aboutToMutate,
            this, &ControlWindow::saveUndoSnapshot);
    connect(m_itemListModel, &ItemListModel::aboutToMutate,
            this, &ControlWindow::saveUndoSnapshot);

    connect(m_presentationModel, &PresentationModel::itemsChanged,
            m_slideDelegate, &SlideGridDelegate::invalidateCache);

    // The one place that reacts to changes of the presentation, whether they
    // come from a command, drag and drop, undo or the song library. Queued,
    // because one command can cause several signals, some of them while the
    // models are still being updated.
    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setSingleShot(true);
    m_refreshTimer->setInterval(0);
    connect(m_refreshTimer, &QTimer::timeout, this, &ControlWindow::refreshLive);
    connect(m_presentationModel, &PresentationModel::presentationModified,
            m_refreshTimer, qOverload<>(&QTimer::start));

    // Selecting with the keyboard, a right-click or by dragging. Two cases are
    // not the operator's doing: updateUI() moving the selection, and Qt picking
    // the first entry when a list gets the focus while nothing is selected. The
    // latter happens between a model reset and the refresh that follows it.
    connect(m_slideListView->selectionModel(), &QItemSelectionModel::currentChanged,
            this, [this](const QModelIndex& index) {
        if (!m_updatingUI && !m_refreshTimer->isActive())
            onItemClicked(index);
    });
    connect(m_slideGridView->selectionModel(), &QItemSelectionModel::currentChanged,
            this, [this](const QModelIndex& index) {
        const QModelIndex source = m_slideFilterProxy->mapToSource(index);
        if (!m_updatingUI && !m_refreshTimer->isActive() && source.isValid()
            && m_presentationModel->presentation())
            m_presentationModel->presentation()->viewSlide(source.row());
    });

    qApp->installEventFilter(this);   // for clickers, see eventFilter()

    // Invalidate thumbnail cache when model data changes
    connect(m_presentationModel, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex& topLeft, const QModelIndex& bottomRight) {
        for (int i = topLeft.row(); i <= bottomRight.row(); i++) {
            m_slideDelegate->invalidateCacheFor(i);
        }
        m_slideGridView->viewport()->update();
    });
    connect(m_presentationModel, &QAbstractItemModel::modelReset, this, [this]() {
        m_slideDelegate->invalidateCache();
    });
    connect(m_presentationModel, &QAbstractItemModel::rowsMoved, this, [this]() {
        m_slideDelegate->invalidateCache();
        m_slideGridView->viewport()->update();
    });

    // Broadcast settings changes to confidence monitor
    connect(m_settingsManager, &SettingsManager::confidenceDisplaySettingsChanged, this, [this]() {
        QJsonObject message;
        message["type"] = "settingsChanged";
        m_ipcServer->sendToClientType("confidence", message);
    });

    // Handle slide grid mode changes from settings
    connect(m_settingsManager, &SettingsManager::slideGridModeChanged, this, [this](bool showAll) {
        m_slideFilterProxy->setShowAllSlides(showAll);

        // Invalidate the delegate cache and refresh the view
        m_slideDelegate->invalidateCache();
        m_slideGridView->viewport()->update();
        updateUI();
    });

    // E.g. all settings were reset
    connect(m_settingsManager, &SettingsManager::slidePreviewWidthChanged,
            m_previewSizeSlider, &QSlider::setValue);

    // Silent startup update check — at most once per day, guarded by flag so it fires only once
    if (!m_updateCheckInitiated) {
        m_updateCheckInitiated = true;
        if (m_settingsManager->autoCheckForUpdates()) {
            QDateTime last = QDateTime::fromString(m_settingsManager->lastUpdateCheck(), Qt::ISODate);
            if (!last.isValid() || last.daysTo(QDateTime::currentDateTime()) >= 1) {
                m_settingsManager->setLastUpdateCheck(QDateTime::currentDateTime().toString(Qt::ISODate));
                QTimer::singleShot(3000, this, [this]{ onCheckForUpdates(true); });
            }
        }
    }
}

ControlWindow::~ControlWindow()
{
    qApp->removeEventFilter(this);
}

void ControlWindow::setupUI()
{
    setWindowTitle(tr("Clarity - Control"));
    resize(1000, 700);  // Larger default size for new layout

    // Menu bar
    QMenuBar* menuBar = new QMenuBar(this);
    QMenu* fileMenu = menuBar->addMenu(tr("&File"));

    fileMenu->addAction(tr("&New"), QKeySequence::New, this, &ControlWindow::newPresentation);
    fileMenu->addAction(tr("&Open..."), QKeySequence::Open, this, &ControlWindow::openPresentation);
    m_saveAction = fileMenu->addAction(tr("&Save"), QKeySequence::Save, this, &ControlWindow::savePresentation);
    m_saveAsAction = fileMenu->addAction(tr("Save &As..."), QKeySequence::SaveAs, this, &ControlWindow::saveAsPresentation);
    m_closeAction = fileMenu->addAction(tr("&Close"), QKeySequence("Ctrl+W"), this, &ControlWindow::closePresentation);
    fileMenu->addSeparator();
    fileMenu->addAction(tr("&Settings..."), this, &ControlWindow::onSettings);
    fileMenu->addSeparator();
    fileMenu->addAction(tr("E&xit"), QKeySequence::Quit, this, &QWidget::close);

    // Edit menu
    m_editMenu = menuBar->addMenu(tr("&Edit"));
    m_undoAction = m_editMenu->addAction(tr("&Undo"), QKeySequence::Undo, this, &ControlWindow::onUndo);
    m_redoAction = m_editMenu->addAction(tr("&Redo"), QKeySequence::Redo, this, &ControlWindow::onRedo);
    m_undoAction->setEnabled(false);
    m_redoAction->setEnabled(false);
    m_editMenu->addSeparator();
    m_editSlideAction = m_editMenu->addAction(tr("&Edit Slide..."), QKeySequence("Ctrl+E"), this, &ControlWindow::onEditSlide);
    m_deleteSlideAction = m_editMenu->addAction(tr("&Delete Slide..."), QKeySequence::Delete, this, &ControlWindow::onDeleteSlide);
    m_editMenu->addSeparator();

    m_editSongAction = m_editMenu->addAction(tr("Edit S&ong..."), this, &ControlWindow::onEditSong);
    m_songFormatAction = m_editMenu->addAction(tr("Apply Song &Format to All Songs"), this, &ControlWindow::onApplySongFormat);
    connect(m_editMenu, &QMenu::aboutToShow, this, &ControlWindow::updateSongActions);
    m_editMenu->addSeparator();

    // These two are also in the right-click menu of the slides. Sharing them
    // keeps each shortcut on one action; on two it would do nothing.
    m_themeMenu = m_editMenu->addMenu(tr("&Theme"));
    m_themeMenu->addAction(tr("&Apply Theme..."), QKeySequence("Ctrl+T"), this, &ControlWindow::onApplyTheme);
    m_themeMenu->addAction(tr("Apply Theme to This &Slide..."), this, &ControlWindow::onApplyThemeToSlide);
    m_themeMenu->addAction(tr("Apply Theme to Whole &Item..."), QKeySequence("Ctrl+Shift+T"), this, &ControlWindow::onApplyThemeToGroup);
    m_themeMenu->addAction(tr("&Copy This Slide's Look to Whole Item"), QKeySequence("Ctrl+Shift+F"), this, &ControlWindow::onCloneFormatToGroup);
    m_themeMenu->addSeparator();
    m_themeMenu->addAction(tr("&Manage Themes..."), this, &ControlWindow::onManageThemes);

    m_autoAdvanceMenu = m_editMenu->addMenu(tr("&Auto-Advance"));
    m_autoAdvanceMenu->addAction(tr("For This &Slide..."), this, &ControlWindow::onSetSlideAutoAdvance);
    m_autoAdvanceMenu->addAction(tr("For Whole &Item..."), this, &ControlWindow::onSetGroupAutoAdvance);

    // View menu
    m_viewMenu = menuBar->addMenu(tr("&View"));
    m_toggleMediaDrawerAction = m_viewMenu->addAction(tr("&Library"), QKeySequence("Ctrl+M"),
                                                     this, &ControlWindow::toggleMediaDrawer);
    m_toggleMediaDrawerAction->setCheckable(true);
    m_toggleMediaDrawerAction->setChecked(false);
    m_viewMenu->addAction(tr("&Song Library..."), this, [this] { SongLibraryDialog(m_songLibrary, this).exec(); });

    // Help menu
    QMenu* helpMenu = menuBar->addMenu(tr("&Help"));
    helpMenu->addAction(tr("&Keyboard Shortcuts..."), QKeySequence("F1"), this, &ControlWindow::showKeyboardShortcuts);
    helpMenu->addSeparator();
    helpMenu->addAction(tr("&Welcome Tour..."), this, &ControlWindow::startMainTour);
    helpMenu->addAction(tr("Check for &Updates..."), this, [this]{ onCheckForUpdates(false); });
    helpMenu->addAction(tr("Open &Log Folder"), this, [this] {
        const QString folder = LogFile::defaultFolder();
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(folder)))
            QMessageBox::information(this, tr("Log Folder"),
                                     tr("The log files are in this folder:\n%1")
                                         .arg(QDir::toNativeSeparators(folder)));
    });
    helpMenu->addSeparator();
    helpMenu->addAction(tr("&About Clarity..."), this, &ControlWindow::showAbout);

#ifndef QT_NO_DEBUG
    // Debug menu — testing tools for development, not part of releases
    QMenu* debugMenu = menuBar->addMenu(tr("&Debug"));
    debugMenu->addAction(tr("Simulate &Crash"), this, []() {
        // Immediate unclean termination — bypasses all destructors and cleanup.
        // Used to verify that output screens survive a controller crash.
        qWarning() << "ControlWindow: Simulating crash via abort()";
        std::abort();
    });
#endif

    setMenuBar(menuBar);

    // Everything that can be added. Disabled until a presentation is open (see
    // updateMenuStates).
    m_insertToolBar = new QToolBar(tr("Insert"), this);
    m_insertToolBar->setObjectName("insertToolBar");
    m_insertToolBar->setIconSize(QSize(20, 20));
    m_insertToolBar->setMovable(false);
    m_insertToolBar->setFloatable(false);
    m_insertToolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_insertToolBar->toggleViewAction()->setVisible(false);   // the only way to these commands
    addToolBar(Qt::TopToolBarArea, m_insertToolBar);

    const auto insertAction = [this](const QString& icon, const QString& text, const QKeySequence& shortcut,
                                     auto slot) {
        auto* action = new QAction(AppStyle::themedIcon(":/icons/" + icon + ".svg"), text, this);
        action->setShortcut(shortcut);
        action->setIconText(" " + text);   // or the button has no space between the two
        connect(action, &QAction::triggered, this, slot);
        addAction(action);   // a shortcut needs a widget that is always there
        m_insertActions.append(action);
        return action;
    };
    const auto templateAction = [&](const QString& icon, const QString& text, SlideTemplate tmpl) {
        return insertAction(icon, text, {}, [this, tmpl] { addSlideWithTemplate(tmpl); });
    };

    QAction* song = insertAction("toolbar-song", tr("Add Song"), QKeySequence("Ctrl+L"), &ControlWindow::onInsertSong);
    song->setToolTip(tr("Add a song from your library (Ctrl+L)"));
    m_insertToolBar->addAction(song);
    QAction* scripture = insertAction("toolbar-scripture", tr("Add Scripture"), QKeySequence("Ctrl+B"), &ControlWindow::onInsertScripture);
    scripture->setToolTip(tr("Add a Bible passage (Ctrl+B)"));
    m_insertToolBar->addAction(scripture);

    QMenu* slideMenu = new QMenu(this);
    slideMenu->setObjectName("addSlideMenu");
    slideMenu->addAction(insertAction("toolbar-slide-blank", tr("&Text Slide..."), QKeySequence("Ctrl+Shift+N"), &ControlWindow::onAddSlide));
    slideMenu->addAction(templateAction("toolbar-slide-title", tr("T&itle..."), SlideTemplate::Title));
    slideMenu->addAction(templateAction("toolbar-slide-title-body", tr("Title and &Body..."), SlideTemplate::TitleBody));
    slideMenu->addAction(templateAction("toolbar-slide-scripture", tr("&Verse and Reference..."), SlideTemplate::Scripture));
    slideMenu->addSeparator();
    slideMenu->addAction(insertAction("toolbar-slide-group", tr("Slide &Group..."), QKeySequence("Ctrl+G"), &ControlWindow::onInsertSlideGroup));
    slideMenu->addSeparator();
    slideMenu->addAction(insertAction("import", tr("Import &PowerPoint..."), QKeySequence("Ctrl+Shift+P"), &ControlWindow::onImportPowerPoint));
    slideMenu->addAction(insertAction("import", tr("Import Slide I&mages..."), QKeySequence("Ctrl+Shift+I"), &ControlWindow::onImportSlideImages));
    m_addSlideMenuButton = new QToolButton(this);
    m_addSlideMenuButton->setObjectName("addSlideMenuButton");
    m_addSlideMenuButton->setIcon(AppStyle::themedIcon(":/icons/toolbar-slide-blank.svg"));
    m_addSlideMenuButton->setText(" " + tr("Add Slide"));
    m_addSlideMenuButton->setToolTip(tr("Add a slide or a group of slides, or import them"));
    m_addSlideMenuButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_addSlideMenuButton->setPopupMode(QToolButton::InstantPopup);
    m_addSlideMenuButton->setMenu(slideMenu);
    m_insertToolBar->addWidget(m_addSlideMenuButton);

    // Spacer to push Settings to the right
    QWidget* toolbarSpacer = new QWidget(this);
    toolbarSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_insertToolBar->addWidget(toolbarSpacer);

    // Puts the output on screen and takes it off again. It must never have the
    // keyboard focus: Space would press it instead of showing the next slide.
    m_goLiveButton = new QPushButton(this);
    m_goLiveButton->setObjectName("goLiveButton");
    m_goLiveButton->setFocusPolicy(Qt::NoFocus);
    m_goLiveButton->setMinimumSize(170, 38);
    connect(m_goLiveButton, &QPushButton::clicked, this, &ControlWindow::toggleOutputDisplay);
    connect(m_processManager, &ProcessManager::startingChanged, this, &ControlWindow::updateGoLiveButton);
    m_insertToolBar->addWidget(m_goLiveButton);
    updateGoLiveButton();

    // Settings button — always enabled regardless of presentation state
    m_settingsAction = m_insertToolBar->addAction(
        AppStyle::themedIcon(":/icons/toolbar-settings.svg"),
        tr("Settings"));
    m_settingsAction->setToolTip(tr("Open Settings"));
    connect(m_settingsAction, &QAction::triggered, this, &ControlWindow::onSettings);

    auto* settingsButton = qobject_cast<QToolButton*>(m_insertToolBar->widgetForAction(m_settingsAction));
    settingsButton->setToolButtonStyle(Qt::ToolButtonIconOnly);

    // Space and the arrow keys change slides
    for (QToolButton* button : m_insertToolBar->findChildren<QToolButton*>())
        button->setFocusPolicy(Qt::NoFocus);

    // Stacked widget: page 0 = startup, page 1 = editing
    m_stackedWidget = new QStackedWidget(this);
    setCentralWidget(m_stackedWidget);

    // Page 0: Startup/welcome screen
    m_startupWidget = new StartupWidget(this);
    m_stackedWidget->addWidget(m_startupWidget);
    connect(m_startupWidget, &StartupWidget::newPresentationRequested, this, &ControlWindow::newPresentation);
    connect(m_startupWidget, &StartupWidget::openPresentationRequested, this, &ControlWindow::openPresentation);
    connect(m_startupWidget, &StartupWidget::openRecentRequested, this, [this](const QString& path) {
        if (!QFile::exists(path)) {
            QMessageBox::warning(this, tr("File Not Found"),
                tr("The file could not be found:\n%1").arg(path));
            m_settingsManager->removeRecentFile(path);
            m_startupWidget->setRecentFiles(m_settingsManager->recentFiles());
            return;
        }
        openFile(path);
    });

    // Page 1: Editing UI
    m_editingWidget = new QWidget(this);
    m_stackedWidget->addWidget(m_editingWidget);

    // Main layout - vertical with content area on top and buttons at bottom.
    // Zero margins so the media drawer's toggle bar runs edge-to-edge.
    QVBoxLayout* mainLayout = new QVBoxLayout(m_editingWidget);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    // Content area: horizontal layout with list on left, grid in center, preview on right
    QHBoxLayout* contentLayout = new QHBoxLayout();
    contentLayout->setContentsMargins(8, 8, 8, 8);
    contentLayout->setSpacing(8);

    // Left: the playlist
    m_slideListView = new QListView(this);
    m_slideListView->setObjectName("playlistView");
    m_slideListView->setModel(m_itemListModel);
    m_slideListView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_slideListView->setDragEnabled(true);
    m_slideListView->setAcceptDrops(true);
    m_slideListView->setDropIndicatorShown(true);
    m_slideListView->setDragDropMode(QAbstractItemView::InternalMove);
    m_slideListView->setDefaultDropAction(Qt::MoveAction);
    m_slideListView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_slideListView->setMinimumWidth(SettingsManager::MIN_PLAYLIST_WIDTH);
    m_slideListView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_slideListView, &QListView::customContextMenuRequested, this, &ControlWindow::onPlaylistContextMenu);
    connect(m_slideListView, &QListView::clicked, this, &ControlWindow::onItemClicked);
    connect(m_slideListView, &QListView::doubleClicked, this, &ControlWindow::onItemDoubleClicked);
    m_playlistDelegate = new PlaylistDelegate(this);
    m_slideListView->setItemDelegate(m_playlistDelegate);
    // Center panel: Slide grid view (custom subclass for insert-between drag-and-drop)
    // objectName enables the recessed "canvas" styling in the theme stylesheets
    m_slideGridView = new SlideGridView(this);
    m_slideGridView->setObjectName("slideGridView");

    // Set up proxy model for filtering slides by item
    m_slideFilterProxy->setSourceModel(m_presentationModel);
    m_slideFilterProxy->setShowAllSlides(m_settingsManager->showAllSlidesInGrid());
    m_slideGridView->setModel(m_slideFilterProxy);

    // Configure for grid/icon mode
    m_slideGridView->setViewMode(QListView::IconMode);
    m_slideGridView->setGridSize(QSize(180, 120));  // Thumbnail size + spacing
    m_slideGridView->setResizeMode(QListView::Adjust);
    m_slideGridView->setWrapping(true);
    m_slideGridView->setFlow(QListView::LeftToRight);
    m_slideGridView->setSpacing(8);
    m_slideGridView->setUniformItemSizes(true);
    m_slideGridView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_slideGridView->setDragEnabled(true);
    m_slideGridView->setAcceptDrops(true);
    m_slideGridView->setDropIndicatorShown(false);  // SlideGridView draws its own indicator
    m_slideGridView->setDragDropMode(QAbstractItemView::InternalMove);
    m_slideGridView->setDefaultDropAction(Qt::MoveAction);

    // Create and set the custom delegate for grid thumbnails
    m_slideDelegate = new SlideGridDelegate(this);
    m_slideDelegate->setRedLetterColor(m_settingsManager->redLetterColor());
    m_slideGridView->setItemDelegate(m_slideDelegate);

    // Apply saved slide preview size
    applySlidePreviewWidth(m_settingsManager->slidePreviewWidth());

    connect(m_slideGridView, &QListView::clicked, this, &ControlWindow::onSlideClicked);
    connect(m_slideGridView, &QListView::doubleClicked, this, &ControlWindow::onSlideDoubleClicked);

    // Enable context menu for slide grid
    m_slideGridView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_slideGridView, &QListView::customContextMenuRequested, this, &ControlWindow::onSlideContextMenu);

    // Media drag-and-drop from the media drawer onto slides
    connect(m_slideGridView, &SlideGridView::mediaDropped, this, &ControlWindow::onMediaDroppedOnSlide);

    // Wrap grid view with a '+' button bar for slide groups
    QWidget* gridPanel = new QWidget(this);
    QVBoxLayout* gridPanelLayout = new QVBoxLayout(gridPanel);
    gridPanelLayout->setContentsMargins(0, 0, 0, 0);
    gridPanelLayout->setSpacing(0);

    // Grid toolbar — each button is only visible when it applies (see updateUI())
    QHBoxLayout* gridToolbar = new QHBoxLayout();
    gridToolbar->setContentsMargins(0, 0, 0, 2);
    m_addSlideToGroupBtn = new QPushButton(this);
    // An icon, because the button is too small for text with the style's padding
    m_addSlideToGroupBtn->setIcon(AppStyle::themedIcon(":/icons/add.svg"));
    m_addSlideToGroupBtn->setIconSize(QSize(14, 14));
    m_addSlideToGroupBtn->setToolTip(tr("Add slide to group"));
    m_addSlideToGroupBtn->setFixedSize(28, 24);
    m_addSlideToGroupBtn->setVisible(false);
    connect(m_addSlideToGroupBtn, &QPushButton::clicked, this, &ControlWindow::onAddSlideToGroup);
    gridToolbar->addWidget(m_addSlideToGroupBtn);
    m_backToLiveButton = new QPushButton(this);
    m_backToLiveButton->setObjectName("backToLiveButton");
    m_backToLiveButton->setToolTip(tr("Show the slides of the item that is on screen"));
    m_backToLiveButton->setVisible(false);
    connect(m_backToLiveButton, &QPushButton::clicked, this, &ControlWindow::backToLive);
    gridToolbar->addWidget(m_backToLiveButton);
    gridToolbar->addStretch();
    gridPanelLayout->addLayout(gridToolbar);

    gridPanelLayout->addWidget(m_slideGridView, 1);

    // No keyboard focus: the arrow keys change slides
    m_previewSizeSlider = new QSlider(Qt::Horizontal, this);
    m_previewSizeSlider->setObjectName("previewSizeSlider");
    m_previewSizeSlider->setFocusPolicy(Qt::NoFocus);
    m_previewSizeSlider->setRange(SettingsManager::MIN_PREVIEW_WIDTH, SettingsManager::MAX_PREVIEW_WIDTH);
    m_previewSizeSlider->setPageStep(80);
    m_previewSizeSlider->setValue(m_settingsManager->slidePreviewWidth());
    m_previewSizeSlider->setFixedWidth(140);
    m_previewSizeSlider->setToolTip(tr("Size of the slides in this list"));
    connect(m_previewSizeSlider, &QSlider::valueChanged, this, [this](int width) {
        applySlidePreviewWidth(width);
        if (!m_previewSizeSlider->isSliderDown())
            m_settingsManager->setSlidePreviewWidth(width);
    });
    connect(m_previewSizeSlider, &QSlider::sliderReleased, this, [this] {
        m_settingsManager->setSlidePreviewWidth(m_previewSizeSlider->value());
    });
    gridPanelLayout->addSpacing(8);
    gridPanelLayout->addWidget(m_previewSizeSlider, 0, Qt::AlignRight);

    m_playlistSplitter = new QSplitter(Qt::Horizontal, this);
    m_playlistSplitter->setObjectName("playlistSplitter");
    m_playlistSplitter->setHandleWidth(8);
    m_playlistSplitter->setChildrenCollapsible(false);
    m_playlistSplitter->addWidget(m_slideListView);
    m_playlistSplitter->addWidget(gridPanel);
    m_playlistSplitter->setStretchFactor(0, 0);   // a larger window is for the slides
    m_playlistSplitter->setStretchFactor(1, 1);
    const int playlistWidth = m_settingsManager->playlistWidth();
    m_playlistSplitter->setSizes({playlistWidth, qMax(1, width() - playlistWidth)});
    // Saved when the dragging has ended; each save writes the settings file
    auto* savePlaylistWidth = new QTimer(this);
    savePlaylistWidth->setSingleShot(true);
    savePlaylistWidth->setInterval(300);
    connect(savePlaylistWidth, &QTimer::timeout, this, [this] {
        m_settingsManager->setPlaylistWidth(m_playlistSplitter->sizes().first());
    });
    connect(m_playlistSplitter, &QSplitter::splitterMoved, savePlaylistWidth, qOverload<>(&QTimer::start));
    contentLayout->addWidget(m_playlistSplitter, 1);

    // Right panel: Live preview
    m_livePreviewPanel = new LivePreviewPanel(this);
    m_livePreviewPanel->setRedLetterColor(m_settingsManager->redLetterColor());
    contentLayout->addWidget(m_livePreviewPanel);

    // Wrap content in a widget for the splitter
    QWidget* contentWidget = new QWidget(this);
    contentWidget->setLayout(contentLayout);

    // Create media drawer (bottom panel — toggle bar always visible, content starts collapsed)
    m_mediaDrawer = new MediaDrawer(m_mediaLibrary, m_thumbnailGenerator, m_slideGroupLibrary, this);

    // Sync View menu and adjust splitter when drawer is toggled
    connect(m_mediaDrawer, &MediaDrawer::expandedChanged, this, [this](bool expanded) {
        m_toggleMediaDrawerAction->setChecked(expanded);

        QList<int> sizes = m_mainSplitter->sizes();
        if (sizes.size() != 2) return;

        int total = sizes[0] + sizes[1];

        if (expanded) {
            // Expand: give the drawer its remembered height
            int drawerHeight = qMin(m_drawerExpandedHeight, total * 2 / 3);
            sizes[0] = total - drawerHeight;
            sizes[1] = drawerHeight;
        } else {
            // Collapse: remember current drawer height, then shrink to toggle bar only
            if (sizes[1] > 30) {
                m_drawerExpandedHeight = sizes[1];
            }
            int barHeight = 22;
            sizes[0] = total - barHeight;
            sizes[1] = barHeight;
        }
        m_mainSplitter->setSizes(sizes);
    });

    // Slide group library signals
    connect(m_mediaDrawer, &MediaDrawer::slideGroupInsertRequested,
            this, &ControlWindow::onInsertSlideGroupFromLibrary);
    connect(m_mediaDrawer, &MediaDrawer::saveGroupToLibraryRequested,
            this, &ControlWindow::onSaveCurrentGroupToLibrary);

    // Vertical splitter: content on top, media drawer on bottom
    m_mainSplitter = new QSplitter(Qt::Vertical, this);
    m_mainSplitter->addWidget(contentWidget);
    m_mainSplitter->addWidget(m_mediaDrawer);
    m_mainSplitter->setStretchFactor(0, 1);  // Content stretches
    m_mainSplitter->setStretchFactor(1, 0);  // Drawer stays at set size

    mainLayout->addWidget(m_mainSplitter, 1);

    // Connect live preview double-click signals to toggle output/confidence displays
    connect(m_livePreviewPanel, &LivePreviewPanel::outputDoubleClicked, this, &ControlWindow::toggleOutputDisplay);
    connect(m_livePreviewPanel, &LivePreviewPanel::confidenceClicked, this, &ControlWindow::toggleConfidenceMonitor);

    // Connect NDI button
    connect(m_livePreviewPanel, &LivePreviewPanel::ndiClicked, this, &ControlWindow::toggleNdiOutput);

    // Connect blackout/whiteout buttons
    connect(m_livePreviewPanel, &LivePreviewPanel::blackoutClicked, this, &ControlWindow::blackScreen);
    connect(m_livePreviewPanel, &LivePreviewPanel::whiteoutClicked, this, &ControlWindow::whiteScreen);
    connect(m_livePreviewPanel, &LivePreviewPanel::clearTextClicked, this, &ControlWindow::clearText);
    connect(m_livePreviewPanel, &LivePreviewPanel::clearBgClicked, this, &ControlWindow::clearBackground);

    // Connect timer buttons
    connect(m_livePreviewPanel, &LivePreviewPanel::timerStartClicked, this, &ControlWindow::onStartTimer);
    connect(m_livePreviewPanel, &LivePreviewPanel::timerPauseClicked, this, &ControlWindow::onPauseTimer);
    connect(m_livePreviewPanel, &LivePreviewPanel::timerResetClicked, this, &ControlWindow::onResetTimer);

    // Display alert: an amber bar across the top of the window. A message box would
    // block the slide shortcuts in the middle of a service, and the status bar
    // is too easy to miss when the audience has just lost the picture.
    m_alertBar = new QToolBar(tr("Display Alert"), this);
    m_alertBar->setObjectName("displayAlert");
    m_alertBar->setMovable(false);
    m_alertBar->toggleViewAction()->setVisible(false);   // not a user-managed toolbar
    m_alertBar->setStyleSheet(QString("QToolBar { background: %1; border: none; padding: 4px; }"
                                      "QToolBar QLabel, QToolBar QToolButton { color: #1a1a1a;"
                                      " font-weight: bold; }")
                                  .arg(QColor("#f5b83d").name()));
    m_alertLabel = new QLabel(m_alertBar);
    m_alertLabel->setObjectName("displayAlertText");
    m_alertLabel->setWordWrap(true);
    m_alertLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_alertBar->addWidget(m_alertLabel);
    m_alertBar->addAction(tr("Dismiss"), this, [this] {
        m_displayAlerts.clear();
        m_alertBar->hide();
    });
    addToolBarBreak(Qt::TopToolBarArea);
    addToolBar(Qt::TopToolBarArea, m_alertBar);
    m_alertBar->hide();

    // Status bar
    m_statusLabel = new QLabel(this);
    statusBar()->addWidget(m_statusLabel);

    // Remote server status label (right side of status bar) - clickable for QR code
    m_remoteStatusLabel = new QLabel("", this);
    m_remoteStatusLabel->setOpenExternalLinks(false);
    m_remoteStatusLabel->setCursor(Qt::PointingHandCursor);
    m_remoteStatusLabel->setToolTip(tr("Click to show QR code for mobile remote control"));
    m_remoteStatusLabel->setStyleSheet("QLabel { color: palette(link); } QLabel:hover { text-decoration: underline; }");
    m_remoteStatusLabel->installEventFilter(this);
    statusBar()->addPermanentWidget(m_remoteStatusLabel);
}

void ControlWindow::showStartupScreen()
{
    m_hasPresentation = false;
    m_stackedWidget->setCurrentIndex(0);
    m_startupWidget->setRecentFiles(m_settingsManager->recentFiles());
    setWindowTitle(tr("Clarity"));
    updateMenuStates();
}

void ControlWindow::showEditingUI()
{
    m_hasPresentation = true;
    m_stackedWidget->setCurrentIndex(1);
    updateWindowTitle();
    updateMenuStates();

    // Launch the welcome tour the first time the editing UI is shown.
    // Mark it immediately to prevent duplicate tours if the user opens
    // multiple files before the tour completes.
    if (!m_settingsManager->hasCompletedMainTour()) {
        m_settingsManager->setHasCompletedMainTour(true);
        QTimer::singleShot(400, this, &ControlWindow::startMainTour);
    }
}

void ControlWindow::openFile(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::critical(this, tr("Error"), tr("Could not open file: %1").arg(file.errorString()));
        qCritical() << "Failed to open file:" << filePath << file.errorString();
        return;
    }

    QByteArray data = file.readAll();
    file.close();

    QJsonDocument doc = QJsonDocument::fromJson(data);

    if (doc.isNull() || !doc.isObject()) {
        QMessageBox::critical(this, tr("Error"), tr("Invalid presentation file format."));
        qCritical() << "Invalid JSON in file:" << filePath;
        return;
    }

    Presentation* loaded = loadPresentation(doc.object(), filePath);
    showLoadedPresentation(loaded, filePath);
    m_settingsManager->addRecentFile(filePath);

    qDebug() << "Loaded presentation from:" << filePath;
}

Presentation* ControlWindow::loadPresentation(QJsonObject json, const QString& filePath)
{
    const QString folder = filePath.isEmpty() ? QString() : QFileInfo(filePath).absolutePath();
    const QStringList missingVideos = SavedVideos::locate(json, folder, *m_mediaLibrary);
    m_videoFingerprints = json["videos"].toObject();

    Presentation* presentation =
        Presentation::fromJson(json, m_songLibrary, m_bibleDatabase, m_settingsManager);
    presentation->setSettingsManager(m_settingsManager);
    presentation->setThemeManager(m_themeManager);

    // Now, before anything is on screen, and not when its turn comes
    offerMissingSongs(presentation);
    reportMissingContent(presentation, missingVideos);
    return presentation;
}

void ControlWindow::offerMissingSongs(Presentation* presentation)
{
    if (m_songLibrary->storage().status() == JsonLibraryFile::Status::Unavailable)
        return;   // couldn't be saved

    QList<SongItem*> items;
    QStringList titles;
    for (int i = 0; i < presentation->itemCount(); ++i) {
        auto* item = qobject_cast<SongItem*>(presentation->itemAt(i));
        // Adding another version of a song they have would only confuse
        if (!item || !item->songExists() || item->isInLibrary()
            || m_songLibrary->findSameWork(item->song()) >= 0)
            continue;
        items << item;
        if (!titles.contains(item->displayName()))
            titles << item->displayName();
    }
    if (items.isEmpty()) return;

    QMessageBox box(QMessageBox::Question, tr("Add Songs to Your Library?"),
                    tr("These songs aren't in your song library:") + "\n\n" + titles.join('\n'),
                    QMessageBox::NoButton, this);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(tr("They are saved in this presentation and can be shown either way. "
                              "Songs in your library can also be edited, used in other "
                              "presentations, and are counted for CCLI reports."));
    QPushButton* add = box.addButton(tr("Add to Library"), QMessageBox::AcceptRole);
    box.setEscapeButton(box.addButton(tr("Not Now"), QMessageBox::RejectRole));
    box.setDefaultButton(add);
    box.exec();
    if (box.clickedButton() != add) return;

    for (SongItem* item : std::as_const(items)) {
        // A song can be in the service twice
        int id = m_songLibrary->findSaved(item->song());
        if (id < 0)
            id = m_songLibrary->addSong(item->song());
        item->setSongId(id);
    }
    if (!m_songLibrary->saveLibrary()) {
        QMessageBox::warning(this, tr("Error"),
                             tr("The songs couldn't be saved in your library. "
                                "They are still in this presentation."));
    }
}

void ControlWindow::reportMissingContent(Presentation* presentation, const QStringList& missingVideos)
{
    QStringList problems;
    if (!missingVideos.isEmpty()) {
        QStringList names;
        for (QString path : missingVideos)
            names << path.replace('\\', '/').section('/', -1);   // may be a path from Windows
        problems << tr("Background videos that aren't on this computer:") + '\n' + names.join('\n')
                        + "\n\n" + tr("Copy them into the folder of the presentation and open it "
                                      "again, or choose other backgrounds.");
    }

    QStringList passages;
    int unknownSongs = 0;
    for (int i = 0; i < presentation->itemCount(); ++i) {
        auto* song = qobject_cast<SongItem*>(presentation->itemAt(i));
        if (song && !song->songExists())
            ++unknownSongs;
        auto* item = qobject_cast<ScriptureItem*>(presentation->itemAt(i));
        if (item && item->isTranslationMissing())
            passages << QString("%1 (%2)").arg(item->reference(), item->translation());
    }
    if (unknownSongs > 0) {
        // Only files of older versions: newer ones contain their songs
        problems << (unknownSongs == 1 ? tr("1 song can't be found in your song library.")
                                       : tr("%1 songs can't be found in your song library.")
                                             .arg(unknownSongs))
                        + "\n\n"
                        + tr("Open and save the presentation on the computer where it was made, "
                             "with this version of Clarity. That adds the songs to the file.");
    }
    if (!passages.isEmpty()) {
        problems << tr("Scripture in a translation that isn't installed:") + '\n'
                        + passages.join('\n') + "\n\n"
                        + tr("Import the translation in the settings and open the presentation "
                             "again, or insert the passage in another translation.");
    }

    if (!problems.isEmpty())
        QMessageBox::warning(this, tr("Something Is Missing"), problems.join("\n\n"));
}

void ControlWindow::showLoadedPresentation(Presentation* presentation, const QString& filePath)
{
    // ItemListModel first: see restoreFromSnapshot() for why the order matters
    m_itemListModel->setPresentation(presentation);
    m_presentationModel->setPresentation(presentation);

    // A new presentation has slides, but none is live yet
    presentation->gotoSlide(presentation->currentSlideIndex());
    presentation->viewSlide(presentation->currentSlideIndex());

    m_undoManager->clear();
    m_currentFilePath = filePath;
    // The models report the swap as a modification; a fresh load isn't one
    markClean();
    showEditingUI();
    updateUI();
    showLive();
}

void ControlWindow::closePresentation()
{
    if (m_hasPresentation && !promptSaveIfDirty()) {
        return;
    }

    // Clear output displays
    onClearOutput();

    // Clear models by setting a null/empty presentation
    m_itemListModel->setPresentation(nullptr);
    m_presentationModel->setPresentation(nullptr);

    m_undoManager->clear();
    m_currentFilePath.clear();
    markClean();

    showStartupScreen();
}

void ControlWindow::updateMenuStates()
{
    bool hasPresentation = m_hasPresentation;
    m_saveAction->setEnabled(hasPresentation);
    m_saveAsAction->setEnabled(hasPresentation);
    m_closeAction->setEnabled(hasPresentation);
    m_editMenu->setEnabled(hasPresentation);
    m_viewMenu->setEnabled(hasPresentation);
    // Enable/disable individual insert actions; m_settingsAction is always enabled
    for (QAction* action : std::as_const(m_insertActions))
        action->setEnabled(hasPresentation);
    m_addSlideMenuButton->setEnabled(hasPresentation);
    updateGoLiveButton();
}

void ControlWindow::updateGoLiveButton()
{
    const bool starting = m_processManager->isStarting("output");
    m_goLiveButton->setText(starting ? tr("Starting...")
                            : m_outputVisible ? tr("● Live - Turn Off") : tr("Go Live"));
    m_goLiveButton->setToolTip(m_outputVisible
        ? tr("The congregation sees the output. Click to turn it off (O)")
        : tr("Show the output on the congregation's screen (O)"));
    // Without a presentation there is nothing to show, but it can be turned off
    m_goLiveButton->setEnabled(!starting && (m_hasPresentation || m_outputVisible));

    m_goLiveButton->setProperty("primary", !m_outputVisible);
    m_goLiveButton->setProperty("live", m_outputVisible);
    m_goLiveButton->style()->unpolish(m_goLiveButton);   // applies the stylesheet again
    m_goLiveButton->style()->polish(m_goLiveButton);
}

void ControlWindow::updateUI()
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!m_hasPresentation || !presentation) return;

    // Two different things: the lists select what the operator is looking at,
    // and only the markers show what is live.
    const int viewedItem = presentation->viewedItemIndex();
    const int viewedSlide = presentation->viewedSlideIndex();
    const bool hasLive = !presentation->currentSlideRemoved();
    const int liveSlide = hasLive ? presentation->currentSlideIndex() : -1;
    const int liveItem = hasLive ? m_itemListModel->itemIndexForSlide(liveSlide) : -1;

    m_updatingUI = true;
    m_slideListView->setCurrentIndex(m_itemListModel->index(viewedItem));
    if (!m_settingsManager->showAllSlidesInGrid() && viewedItem >= 0
        && m_slideFilterProxy->filterItemIndex() != viewedItem) {
        m_slideFilterProxy->setFilterItemIndex(viewedItem);
        // Invalidate delegate cache when filter changes
        m_slideDelegate->invalidateCache();
    }
    const QModelIndex inGrid =
        m_slideFilterProxy->mapFromSource(m_presentationModel->index(viewedSlide));
    if (inGrid.isValid())
        m_slideGridView->setCurrentIndex(inGrid);
    m_updatingUI = false;

    PresentationItem* item = presentation->itemAt(viewedItem);
    m_addSlideToGroupBtn->setVisible(item && item->type() == PresentationItem::SlideGroupItemType);

    PresentationItem* live = presentation->itemAt(liveItem);
    m_backToLiveButton->setVisible(live && live != item);
    if (live) {
        const QString name = m_backToLiveButton->fontMetrics().elidedText(
            live->displayName(), Qt::ElideRight, 250);
        m_backToLiveButton->setText(tr("← Back to live: %1").arg(name));
    }

    m_slideDelegate->setCurrentSlideIndex(liveSlide);
    m_playlistDelegate->setLiveItem(liveItem);
    m_slideGridView->viewport()->update();
    m_slideListView->viewport()->update();
}

void ControlWindow::goLive(int index)
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!m_hasPresentation || !presentation) return;

    // Keep showing the live slide in the grid, unless the operator is looking
    // at another item. Also not while a dialog is open: a clicker or the phone
    // can change slides then, and "insert after this item" must stay the item
    // that was selected when the dialog was opened.
    const int liveItem = m_itemListModel->itemIndexForSlide(presentation->currentSlideIndex());
    const bool follow = !QApplication::activeModalWidget()
        && (presentation->viewedSlideIndex() < 0 || presentation->viewedItemIndex() == liveItem);

    if (!presentation->gotoSlide(index)) return;
    if (follow)
        presentation->viewSlide(index);
    updateUI();
    showLive();
}

void ControlWindow::refreshLive()
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!m_hasPresentation || !presentation) return;
    m_refreshTimer->stop();
    updateUI();
    updateNextPreview();   // also while the screen is black

    if (presentation->currentSlideRemoved()) {
        // Don't show the slide that took its place: nobody has asked for it.
        // An ordinary blackout, so the operator knows how to end it.
        if (!m_isBlackout)
            toggleScreenOverride(m_isBlackout);
        updateRemoteServer();
        return;
    }

    // Compare the slide itself, without what it inherits. With cascading
    // backgrounds it can look different because an earlier slide was restyled,
    // and that is preparing, not a change of the live slide.
    const Slide source = presentation->currentSlide();
    if (source.toJson() != m_liveSource) {
        rememberLiveSlide();
        if (!m_isBlackout && appearance(liveSlide()) != m_lastAppearance)
            sendToOutputs(liveOutputMessage());
    }

    if (!m_isBlackout) {   // which also blanks the previews and the confidence monitor
        m_livePreviewPanel->setOutputSlide(liveSlide());
        // The next slide may have changed although the live one didn't
        sendToConfidence();
    }
    updateRemoteServer();

    // Preparing must not start the countdown again
    if (autoAdvanceDuration() != m_liveAutoAdvance)
        startAutoAdvanceForCurrentSlide();
}

void ControlWindow::rememberLiveSlide()
{
    Presentation* presentation = m_presentationModel->presentation();
    const int index = presentation->currentSlideIndex();
    m_liveSource = presentation->slideAt(index).toJson();
    m_liveSlide = presentation->resolvedSlideAt(index);
}

QJsonObject ControlWindow::appearance(const Slide& slide) const
{
    // Without what can't be seen. Sending a slide again just because its notes
    // changed would restart a background video.
    QJsonObject json = slide.toJson();
    for (const char* key : {"notes", "autoAdvanceDuration", "transitionType", "transitionDuration",
                            "groupLabel", "groupIndex", "hasExplicitBackground"})
        json.remove(QLatin1String(key));
    json["redLetterColor"] = m_settingsManager->redLetterColor();
    return json;
}

void ControlWindow::sendToOutputs(const QJsonObject& message)
{
    m_ipcServer->sendToClientType("output", message);
    m_ipcServer->sendToClientType("ndi", message);
    m_lastAppearance = appearance(liveSlide());
}

void ControlWindow::sendToConfidence()
{
    const QJsonObject message = confidenceMessageForCurrentSlide();
    if (message == m_lastConfidenceMessage) return;
    m_lastConfidenceMessage = message;
    m_ipcServer->sendToClientType("confidence", message);
}

void ControlWindow::showItem(int itemIndex)
{
    m_presentationModel->presentation()->viewItem(itemIndex);
    updateUI();
}

int ControlWindow::newItemIndex() const
{
    // After the item being viewed, which isn't necessarily the live one
    Presentation* presentation = m_presentationModel->presentation();
    const int viewed = presentation->viewedItemIndex();
    return viewed >= 0 ? viewed + 1 : presentation->itemCount();
}

int ControlWindow::textSizeForNewItem() const
{
    // The same as in what is being viewed, so that a presentation stays uniform
    Presentation* presentation = m_presentationModel->presentation();
    const int size = presentation->slideAt(presentation->viewedSlideIndex()).fontSize();
    PresentationItem* item = presentation->itemAt(presentation->viewedItemIndex());
    // ...unless that is only smaller because it is long
    const bool generated = item && item->type() != PresentationItem::CustomSlideItemType
        && item->type() != PresentationItem::SlideGroupItemType;
    if (generated && size == SlidePreviewRenderer::fittingFontSize(
                                 item->cachedSlides(), DEFAULT_FONT_SIZE, SMALLEST_FITTED_SIZE))
        return DEFAULT_FONT_SIZE;
    return size;
}

void ControlWindow::setNewItemStyle(PresentationItem* item, SlideStyle style, int standardSize)
{
    item->setItemStyle(style);
    if (style.fontSize != standardSize) return;   // the user's choice
    style.fontSize = SlidePreviewRenderer::fittingFontSize(item->cachedSlides(), standardSize,
                                                           qMin(SMALLEST_FITTED_SIZE, standardSize));
    if (style.fontSize != standardSize)
        item->setItemStyle(style);
}

void ControlWindow::backToLive()
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;
    presentation->viewSlide(presentation->currentSlideIndex());
    updateUI();
}

void ControlWindow::showLive()
{
    // Clear all screen override states when broadcasting a slide
    m_isBlackout = false;
    m_isWhiteout = false;
    m_isTextCleared = false;
    m_isBackgroundCleared = false;
    m_livePreviewPanel->setBlackoutActive(false);
    m_livePreviewPanel->setWhiteoutActive(false);
    m_livePreviewPanel->setClearTextActive(false);
    m_livePreviewPanel->setClearBgActive(false);

    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation || presentation->slideCount() == 0) {
        onClearOutput();   // e.g. to end a white screen when there is nothing else to show
        return;
    }
    presentation->gotoSlide(presentation->currentSlideIndex());   // chosen now, if it wasn't
    rememberLiveSlide();

    m_livePreviewPanel->setOutputSlide(liveSlide());
    updateNextPreview();
    sendToOutputs(outputMessage(liveSlide()));

    // Send the enhanced version (next slide, position, notes) to confidence monitors
    m_lastConfidenceMessage = {};   // a blackout may have blanked them since
    sendToConfidence();

    // Update remote control clients
    updateRemoteServer();

    // Start auto-advance timer for the new slide
    startAutoAdvanceForCurrentSlide();
}

int ControlWindow::readableSongId() const
{
    // Only what the congregation can read
    const bool hidden = m_isBlackout || m_isWhiteout || m_isTextCleared;
    Presentation* presentation = m_presentationModel->presentation();
    if (!hasAudienceOutput() || hidden || !presentation || presentation->currentSlideRemoved()) return 0;

    auto* songItem = qobject_cast<SongItem*>(presentation->currentItem());
    if (!songItem) return 0;
    // Shown from the presentation file: count it for the version of the song in
    // the library, so that the CCLI report is complete
    return songItem->isInLibrary() ? songItem->songId()
                                   : m_songLibrary->findSameWork(songItem->song());
}

void ControlWindow::trackSongUsage()
{
    if (!m_settingsManager->usageTrackingEnabled()) return;

    const int songId = readableSongId();
    if (songId <= 0) return;

    const QList<SongUsage> history = m_songLibrary->getSong(songId).usageHistory();
    const QDateTime lastUse = history.isEmpty() ? QDateTime() : history.last().dateTime;
    if (!m_songUsageTracker.update(songId, lastUse, QDateTime::currentDateTime())) return;

    // Get event name from presentation title or default setting
    const QString title = m_presentationModel->presentation()->title();
    m_songLibrary->recordUsage(songId, title.isEmpty() || title == "Untitled"
                                           ? m_settingsManager->defaultEventName() : title);
    if (!m_songLibrary->saveLibrary())
        qWarning() << "The use of song" << songId << "could not be saved";
}

void ControlWindow::updateNextPreview()
{
    Presentation* presentation = m_presentationModel->presentation();
    // The same slide that the Next command would show
    const int current = presentation->currentSlideIndex();
    const int next = presentation->currentSlideRemoved() ? current : current + 1;
    m_livePreviewPanel->setNextSlide(next < presentation->totalSlideCount()
        ? std::optional(presentation->resolvedSlideAt(next)) : std::nullopt);
}

QJsonObject ControlWindow::liveOutputMessage() const
{
    // Not a transition to a new slide, but a change to what is already up (or,
    // for a restarted display, what the audience has already seen): no fade
    QJsonObject message = outputMessage(liveSlide());
    message["transitionType"] = "cut";
    return message;
}

QJsonObject ControlWindow::outputMessage(const Slide& currentSlide) const
{
    const int currentIndex = m_presentationModel->presentation()->currentSlideIndex();

    QJsonObject outputMessage;
    outputMessage["type"] = "slideData";
    outputMessage["index"] = currentIndex;
    outputMessage["slide"] = currentSlide.toJson();

    // Include transition settings (per-slide override or global default)
    QString transitionType = currentSlide.transitionType();
    if (transitionType.isEmpty()) {
        transitionType = m_settingsManager->transitionType();
    }
    outputMessage["transitionType"] = transitionType;

    int transitionDuration = currentSlide.transitionDuration();
    if (transitionDuration < 0) {
        transitionDuration = m_settingsManager->transitionDuration();
    }
    outputMessage["transitionDuration"] = transitionDuration;

    // Include red letter color for scripture slides with red letter markup
    outputMessage["redLetterColor"] = m_settingsManager->redLetterColor();
    return outputMessage;
}

QJsonObject ControlWindow::confidenceMessageForCurrentSlide() const
{
    Presentation* presentation = m_presentationModel->presentation();
    const int currentIndex = presentation->currentSlideIndex();

    QJsonObject confidenceMessage;
    confidenceMessage["type"] = "confidenceData";
    confidenceMessage["currentIndex"] = currentIndex;
    confidenceMessage["totalSlides"] = presentation->slideCount();
    confidenceMessage["currentSlide"] = m_liveSlide.toJson();

    // Add next slide if available
    if (currentIndex < presentation->slideCount() - 1) {
        confidenceMessage["nextSlide"] = presentation->resolvedSlideAt(currentIndex + 1).toJson();
    }

    // Add item info for confidence monitor
    PresentationItem* currentItem = presentation->currentItem();
    if (currentItem) {
        QJsonObject itemInfo;
        itemInfo["itemType"] = currentItem->typeName();
        itemInfo["itemName"] = currentItem->displayName();
        itemInfo["slideInItem"] = presentation->currentSlideInItem();
        itemInfo["slidesInItem"] = presentation->slidesInCurrentItem();
        confidenceMessage["itemInfo"] = itemInfo;
    }
    return confidenceMessage;
}

void ControlWindow::sendCurrentStateTo(const QString& clientType)
{
    // For a display that has just connected, possibly after a crash. It must
    // show what the other displays show, which is not always the slide: the
    // operator may have blacked the screen out. Sending only to this display,
    // rather than calling showLive(), leaves that choice intact
    // and doesn't disturb displays that are already running.

    // Also without a presentation: after a crash of this app, the confidence
    // monitor still shows the countdown of back then
    if (clientType == "confidence")
        broadcastAutoAdvanceState();

    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation || presentation->slideCount() == 0)
        return;

    if (m_isBlackout) {
        m_ipcServer->sendToClientType(clientType, {{"type", "clearOutput"}});
        return;
    }
    if (clientType == "confidence") {
        // White screen and cleared text/background only apply to the audience
        m_ipcServer->sendToClientType(clientType, confidenceMessageForCurrentSlide());
        return;
    }
    m_ipcServer->sendToClientType(clientType, liveOutputMessage());

    // The countdown stopped if the output went away
    updateAutoAdvanceForAudience();
}

void ControlWindow::onPrevSlide()
{
    if (!m_hasPresentation) return;
    goLive(m_presentationModel->currentSlideIndex() - 1);
}

void ControlWindow::onNextSlide()
{
    if (!m_hasPresentation) return;
    // After the live slide was deleted, the next one has already moved up
    const int index = m_presentationModel->currentSlideIndex();
    goLive(m_presentationModel->presentation()->currentSlideRemoved() ? index : index + 1);
}

void ControlWindow::onClearOutput()
{
    // Stop auto-advance timer when output is cleared
    m_autoAdvanceTimer->stop();

    m_livePreviewPanel->clearOutput();

    // Send clear command to displays
    QJsonObject message;
    message["type"] = "clearOutput";
    m_ipcServer->sendToAll(message);
}

void ControlWindow::onSlideClicked(const QModelIndex& index)
{
    if (!index.isValid()) {
        return;
    }

    // Map from proxy index to source index
    QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(index);
    if (!sourceIndex.isValid()) {
        return;
    }

    m_presentationModel->presentation()->viewSlide(sourceIndex.row());
    goLive(sourceIndex.row());
}

void ControlWindow::onClientConnected(QLocalSocket* client)
{
    Q_UNUSED(client);
    // Note: Current slide is sent when client identifies itself in onMessageReceived
}

void ControlWindow::onClientDisconnected(QLocalSocket* client)
{
    Q_UNUSED(client);

    // A display closed while waiting for its screen won't appear any more
    const QSet<QString> waiting = m_displaysWithoutScreen;
    for (const QString& clientType : waiting) {
        if (!m_ipcServer->hasClientType(clientType)) {
            m_displaysWithoutScreen.remove(clientType);
            clearDisplayAlert(clientType);
        }
    }
    updatePreviewStates();
}

void ControlWindow::onMessageReceived(QLocalSocket* client, const QJsonObject& message)
{
    QString type = message["type"].toString();
    qDebug() << "ControlWindow: Received message type:" << type;

    // When a client identifies itself, send it the current slide
    if (type == "connect") {
        QString clientType = message["clientType"].toString();
        qDebug() << "ControlWindow: Client identified as:" << clientType;

        if (clientType == "output")
            m_outputVisible = true;
        else if (clientType == "confidence")
            m_confidenceVisible = true;
        else if (clientType == "ndi")
            m_ndiVisible = true;

        // Give the display a moment to finish loading before the first slide
        QTimer::singleShot(100, this, [this, clientType] { sendCurrentStateTo(clientType); });

        m_processManager->displayConnected(clientType);
        if (m_restartingDisplays.remove(clientType)) {
            showDisplayAlert(clientType,
                             tr("%1 stopped unexpectedly and was restarted.")
                                 .arg(displayName(clientType)), 15000);
        } else {
            clearDisplayAlert(clientType);   // e.g. "didn't start", if it was just slow
        }

        // Update preview borders to reflect new connection state
        updatePreviewStates();
    } else if (type == "screenStatus") {
        onScreenStatus(message);
    } else if (type == "openFile") {
        // From a second Clarity, which waits for this answer to exit. Open the
        // file afterwards: that can take as long as a question is on screen.
        m_ipcServer->sendToClient(client, {{"type", "openFileAccepted"}});
        const QString path = message["path"].toString();
        QTimer::singleShot(0, this, [this, path] { openFromOutside(path); });
    }
}

void ControlWindow::onSettings()
{
    countEsvVerses();
    SettingsDialog dialog(m_settingsManager, this);
    dialog.setBibleDatabase(m_bibleDatabase);
    dialog.setThemeManager(m_themeManager);
    dialog.setSongLibrary(m_songLibrary);
    dialog.setCanPurgeEsv(m_hasPresentation);
    connect(&dialog, &SettingsDialog::purgeEsvRequested, this, [this, &dialog] {
        onPurgeEsvCache();
        countEsvVerses();
        dialog.showEsvVerseCount();
    });

    // What the text of slides depends on
    const auto slideSettings = [this] {
        return QVariantList{m_settingsManager->showCcliOnTitleSlides(), m_settingsManager->ccliLicenseNumber(),
                            m_settingsManager->showCopyrightSlide(), m_settingsManager->redLettersEnabled(),
                            m_settingsManager->scriptureReferencePosition()};
    };
    const QVariantList before = slideSettings();
    dialog.exec();
    if (m_presentationModel->presentation() && slideSettings() != before)
        m_presentationModel->presentation()->applySettings();
    applyRedLetterColor();
    m_slideDelegate->invalidateCache();   // backgrounds can be different as well
    m_slideGridView->viewport()->update();

    // Some settings change how the live slide looks (themes, colors). Apply
    // them now, on purpose, and not at some later unrelated edit.
    m_liveSource = {};
    refreshLive();
}

bool ControlWindow::usesVideo(const QString& path) const
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!m_hasPresentation || !presentation) return false;
    SharedPictures pictures;
    const PictureJson::Sharing sharing(pictures);   // only the paths matter here
    return SavedVideos::isUsed(presentation->toJson(), path);
}

void ControlWindow::applyRedLetterColor()
{
    const QString color = m_settingsManager->redLetterColor();
    m_slideDelegate->setRedLetterColor(color);
    m_livePreviewPanel->setRedLetterColor(color);
}

void ControlWindow::updateWindowTitle()
{
    QString title = "Clarity";

    if (m_currentFilePath.isEmpty()) {
        title += " - Untitled";
    } else {
        QFileInfo fileInfo(m_currentFilePath);
        title += " - " + fileInfo.fileName();
    }

    if (m_isDirty) {
        title += "*";
    }

    setWindowTitle(title);
}

void ControlWindow::markDirty()
{
    if (!m_isDirty) {
        m_isDirty = true;
        updateWindowTitle();
    }

    // Started even if already dirty, so later edits get protected too. A
    // running timer is left alone: restarting it on every edit would mean
    // nothing is written until the user stops working.
    if (!m_autosaveTimer->isActive())
        m_autosaveTimer->start();

    autoSyncCurrentGroupToLibrary();
}

void ControlWindow::markClean()
{
    // Nothing unsaved is left, so there is nothing to recover. Unconditional:
    // m_isDirty says nothing about whether a timer or recovery file exists.
    m_autosaveTimer->stop();
    m_recoveryStore.clear();

    if (m_isDirty) {
        m_isDirty = false;
        updateWindowTitle();
    }
}

QString ControlWindow::displayName(const QString& clientType)
{
    if (clientType == "output")
        return tr("The output display");
    if (clientType == "confidence")
        return tr("The confidence monitor");
    return tr("The NDI output");
}

void ControlWindow::showDisplayAlert(const QString& clientType, const QString& text, int hideAfterMs)
{
    qWarning() << "Shown to the operator:" << text;
    m_displayAlerts[clientType] = text;
    m_alertLabel->setText(QStringList(m_displayAlerts.values()).join('\n'));
    m_alertBar->show();

    if (hideAfterMs > 0) {
        QTimer::singleShot(hideAfterMs, this, [this, clientType, text] {
            // Something newer may have replaced it in the meantime
            if (m_displayAlerts.value(clientType) == text)
                clearDisplayAlert(clientType);
        });
    }
}

void ControlWindow::clearDisplayAlert(const QString& clientType)
{
    m_displayAlerts.remove(clientType);
    m_alertLabel->setText(QStringList(m_displayAlerts.values()).join('\n'));
    m_alertBar->setVisible(!m_displayAlerts.isEmpty());
}

void ControlWindow::onDisplayLost(const QString& clientType)
{
    // This runs before updatePreviewStates() marks the display as gone, so
    // these still say what the audience was seeing until a moment ago.
    const bool wasVisible = clientType == "output" ? m_outputVisible
                          : clientType == "confidence" ? m_confidenceVisible
                          : m_ndiVisible;
    const bool wasWaiting = m_displaysWithoutScreen.remove(clientType);
    if (!wasVisible && !wasWaiting) {
        // Hidden on purpose. A new one would appear on screen uninvited, and
        // the shortcut that would have shown it again launches one anyway.
        return;
    }

    // Queued because this can be called from inside a send to the displays
    QTimer::singleShot(0, this, [this, clientType] {
        m_restartingDisplays.insert(clientType);
        showDisplayAlert(clientType, tr("%1 stopped unexpectedly. Restarting it...")
                                         .arg(displayName(clientType)));
        if (!m_processManager->restartAfterCrash(clientType,
                                                 m_displaysWithOwnScreen.contains(clientType))) {
            m_restartingDisplays.remove(clientType);
            showDisplayAlert(clientType,
                             tr("%1 keeps stopping, so it was not restarted. Try a different "
                                "slide, then launch it again.").arg(displayName(clientType)));
        }
    });
}

void ControlWindow::onDisplayLaunchFailed(const QString& clientType)
{
    m_restartingDisplays.remove(clientType);
    showDisplayAlert(clientType, tr("%1 didn't start. Try launching it again.")
                                     .arg(displayName(clientType)));
}

void ControlWindow::onScreenStatus(const QJsonObject& status)
{
    const QString clientType = status["clientType"].toString();
    const bool visible = status["visible"].toBool();

    // Remembered here because the display itself forgets when it crashes
    if (status["ownScreen"].toBool())
        m_displaysWithOwnScreen.insert(clientType);
    else
        m_displaysWithOwnScreen.remove(clientType);

    if (!status["available"].toBool()) {
        m_displaysWithoutScreen.insert(clientType);
        showDisplayAlert(clientType,
                         tr("%1 can't be shown because its screen isn't connected. It will appear "
                            "when the screen is back, or choose another one under Settings > Display.")
                             .arg(displayName(clientType)));
    } else if (m_displaysWithoutScreen.remove(clientType)) {
        clearDisplayAlert(clientType);
    }

    if (clientType == "confidence") {
        m_confidenceVisible = visible;
    } else if (clientType == "output" && m_outputVisible != visible) {
        m_outputVisible = visible;
        updateAutoAdvanceForAudience();
    }
    updatePreviewStates();
}

void ControlWindow::sendScreenSettings()
{
    // Displays get their screen when launched. This moves running ones too, so
    // a wrong screen can be fixed without closing the output.
    const int outputScreen = m_settingsManager->outputScreenIndex();
    m_ipcServer->sendToClientType("output", {{"type", "setScreen"}, {"screen", outputScreen}});
    m_ipcServer->sendToClientType("confidence",
        {{"type", "setScreen"},
         {"screen", m_settingsManager->confidenceScreenIndex()},
         {"avoid", outputScreen}});
}

void ControlWindow::updatePreviewStates()
{
    // If the client disconnected entirely, it's no longer visible
    const bool hadAudience = hasAudienceOutput();
    if (!m_ipcServer->hasClientType("output"))
        m_outputVisible = false;
    if (!m_ipcServer->hasClientType("confidence"))
        m_confidenceVisible = false;
    if (!m_ipcServer->hasClientType("ndi"))
        m_ndiVisible = false;

    m_livePreviewPanel->setOutputActive(m_outputVisible);
    updateGoLiveButton();
    m_livePreviewPanel->setConfidenceActive(m_confidenceVisible);
    m_livePreviewPanel->setNdiActive(m_ndiVisible);

    // Nothing is live if there is no output to show it
    m_slideDelegate->setLiveBadgeShown(hasAudienceOutput());
    m_playlistDelegate->setLiveBadgeShown(hasAudienceOutput());
    m_slideGridView->viewport()->update();
    m_slideListView->viewport()->update();

    if (hadAudience && !hasAudienceOutput())
        updateAutoAdvanceForAudience();
}

void ControlWindow::applySlidePreviewWidth(int width)
{
    m_slideDelegate->setThumbnailSize(QSize(width, width * 9 / 16));
    m_slideGridView->setGridSize(m_slideDelegate->cellSize());
    m_slideGridView->scrollTo(m_slideGridView->currentIndex());
    m_slideGridView->viewport()->update();
}

void ControlWindow::onPresentationModified()
{
    markDirty();
}

void ControlWindow::onSlideDoubleClicked(const QModelIndex& index)
{
    // Double-click to edit slide
    if (index.isValid()) {
        onEditSlide();
    }
}

void ControlWindow::onItemClicked(const QModelIndex& index)
{
    // Only shows the item's slides. Nothing goes live before a slide is clicked.
    Presentation* presentation = m_presentationModel->presentation();
    if (!index.isValid() || !presentation) return;

    // In the live item, select the live slide rather than the first one
    const int live = presentation->currentSlideIndex();
    if (!presentation->currentSlideRemoved()
        && m_itemListModel->itemIndexForSlide(live) == index.row())
        presentation->viewSlide(live);
    else
        presentation->viewItem(index.row());
    updateUI();
}

void ControlWindow::onItemDoubleClicked(const QModelIndex& index)
{
    // Double-click on item - for now, just look at it
    // In the future, could open an item editor
    onItemClicked(index);
}

void ControlWindow::saveUndoSnapshot(const QString& description)
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;
    m_undoManager->pushSnapshot(presentation->snapshot(), description);
}

void ControlWindow::restoreFromSnapshot(PresentationSnapshot snapshot)
{
    Presentation* restored = nullptr;
    {
        // Only for reading the snapshot. The displays need real pictures.
        const PictureJson::Sharing sharing(snapshot.pictures);
        restored = Presentation::fromJson(
            snapshot.json, m_songLibrary, m_bibleDatabase, m_settingsManager);
    }
    restored->setSettingsManager(m_settingsManager);
    restored->setThemeManager(m_themeManager);
    restored->followSlidesOf(*m_presentationModel->presentation());

    // ItemListModel must be set first: PresentationModel::setPresentation deletes
    // the old Presentation. If ItemListModel still holds the old (deleted)
    // pointer when something asks it for an item, that's a use-after-free.
    m_itemListModel->setPresentation(restored);
    m_presentationModel->setPresentation(restored);

    m_slideDelegate->invalidateCache();
    updateUI();
    markDirty();
}

void ControlWindow::onUndo()
{
    if (!m_undoManager->canUndo()) return;

    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;

    const PresentationSnapshot previous = m_undoManager->undo(presentation->snapshot());
    if (previous.json.isEmpty()) return;

    restoreFromSnapshot(previous);
}

void ControlWindow::onRedo()
{
    if (!m_undoManager->canRedo()) return;

    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;

    const PresentationSnapshot next = m_undoManager->redo(presentation->snapshot());
    if (next.json.isEmpty()) return;

    restoreFromSnapshot(next);
}

void ControlWindow::onAddSlide()
{
    // Create a new slide with default values
    Slide newSlide;
    newSlide.setFontSize(DEFAULT_FONT_SIZE);
    newSlide.setText("New Slide");
    newSlide.setBackgroundColor(QColor("#1e3a8a"));
    newSlide.setTextColor(QColor("#ffffff"));

    // Open editor dialog
    SlideEditorDialog dialog(m_settingsManager, m_mediaLibrary, m_thumbnailGenerator, this);
    dialog.setSlide(newSlide);

    if (dialog.exec() == QDialog::Accepted) {
        saveUndoSnapshot(tr("Add Slide"));
        Slide editedSlide = dialog.slide();
        const int itemIndex = newItemIndex();
        m_presentationModel->insertItem(itemIndex, new CustomSlideItem(editedSlide));
        showItem(itemIndex);
    }
}

void ControlWindow::addSlideWithTemplate(SlideTemplate tmpl)
{
    if (!m_hasPresentation) return;

    Presentation* presentation = m_presentationModel->presentation();
    SlidePosition currentPos = presentation->positionForFlatIndex(presentation->viewedSlideIndex());

    // Determine context: is the viewed slide inside a SlideGroupItem?
    SlideGroupItem* currentGroup = nullptr;
    if (currentPos.isValid()) {
        currentGroup = qobject_cast<SlideGroupItem*>(
            presentation->itemAt(currentPos.itemIndex));
    }

    // Build a new slide pre-configured with the requested template layout.
    // When inserting into a group, seed the background/text from the group's
    // custom style (if any) so the new slide inherits the group's look.
    Slide newSlide;
    newSlide.setFontSize(DEFAULT_FONT_SIZE);
    newSlide.setBackgroundColor(QColor("#1e3a8a"));
    newSlide.setTextColor(QColor("#ffffff"));
    if (currentGroup && currentGroup->hasCustomStyle())
        currentGroup->itemStyle().applyTo(newSlide);
    newSlide.setSlideTemplate(tmpl);
    if (tmpl != SlideTemplate::Blank)
        newSlide.setTextZones(Slide::newTemplateZones(tmpl));

    // Let the user fill in content before committing
    SlideEditorDialog dialog(m_settingsManager, m_mediaLibrary, m_thumbnailGenerator, this);
    dialog.setSlide(newSlide);
    if (currentGroup)
        dialog.setGroupAutoAdvance(currentGroup->defaultAutoAdvanceDuration());
    if (dialog.exec() != QDialog::Accepted) return;

    saveUndoSnapshot(tr("Add Slide"));
    Slide editedSlide = dialog.slide();

    if (currentGroup) {
        // ── Insert inside the slide group, after the current slide ────────────
        int insertAt = currentPos.slideInItem + 1;

        currentGroup->blockSignals(true);
        currentGroup->insertSlide(insertAt, editedSlide);
        currentGroup->invalidateSlideCache();
        currentGroup->blockSignals(false);
        m_presentationModel->notifyGroupItemChanged();

        presentation->viewSlide(presentation->flatIndexForPosition(currentPos.itemIndex, insertAt));
        updateUI();
    } else {
        // ── Insert as a new CustomSlideItem after the viewed playlist item ────
        const int itemIndex = newItemIndex();
        m_presentationModel->insertItem(itemIndex, new CustomSlideItem(editedSlide));
        showItem(itemIndex);
    }
}

void ControlWindow::onEditSlide()
{
    QModelIndex currentIndex = m_slideGridView->currentIndex();
    if (!currentIndex.isValid()) {
        QMessageBox::information(this, tr("No Slide Selected"), tr("Please select a slide to edit."));
        return;
    }

    // Map from proxy index to source index
    QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(currentIndex);
    int index = sourceIndex.isValid() ? sourceIndex.row() : currentIndex.row();
    if (explainAutomaticSlide(index)) return;
    Slide currentSlide = m_presentationModel->getSlide(index);

    // Open editor dialog
    SlideEditorDialog dialog(m_settingsManager, m_mediaLibrary, m_thumbnailGenerator, this);
    dialog.setSlide(currentSlide);
    dialog.setGroupAutoAdvance(groupAutoAdvance(index));

    if (dialog.exec() == QDialog::Accepted) {
        saveUndoSnapshot(tr("Edit Slide"));
        Slide editedSlide = dialog.slide();
        m_presentationModel->updateSlide(index, editedSlide);

    }
}

bool ControlWindow::explainAutomaticSlide(int flatIndex)
{
    // The copyright slide at the end belongs to no item in the presentation, so
    // there is nothing to store a change in. Say so instead of ignoring it.
    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation || presentation->positionForFlatIndex(flatIndex).isValid())
        return false;

    QMessageBox::information(this, tr("Copyright Slide"),
        tr("This slide is created automatically from the credits of your songs and "
           "scripture, so it can't be changed here. You can turn it off under "
           "Settings > Copyright."));
    return true;
}

QString ControlWindow::liveWarning(int flatIndex) const
{
    Presentation* presentation = m_presentationModel->presentation();
    if (m_isBlackout || presentation->currentSlideRemoved())
        return {};

    // Songs lose a whole section at a time, scripture passages everything
    const int live = presentation->currentSlideIndex();
    const SlidePosition position = presentation->positionForFlatIndex(flatIndex);
    const SlidePosition livePosition = presentation->positionForFlatIndex(live);
    bool affected = position.itemIndex == livePosition.itemIndex;
    PresentationItem* item = presentation->itemAt(position.itemIndex);
    if (auto* song = qobject_cast<SongItem*>(item)) {
        affected = affected && (song->sectionCount() <= 1
            || presentation->slideAt(live).groupIndex()
                   == presentation->slideAt(flatIndex).groupIndex());
    } else if (qobject_cast<SlideGroupItem*>(item)) {
        affected = live == flatIndex;
    }
    return affected ? tr("This is on screen now. The screen will go black.") + "\n\n" : QString();
}

QString ControlWindow::deleteQuestion(int flatIndex) const
{
    // Slides of songs and scripture can't all be deleted one by one, so say
    // exactly what will go. "Delete this slide?" used to remove the whole song.
    Presentation* presentation = m_presentationModel->presentation();
    const SlidePosition position = presentation->positionForFlatIndex(flatIndex);
    PresentationItem* item = presentation->itemAt(position.itemIndex);

    if (auto* song = qobject_cast<SongItem*>(item)) {
        const QString unchanged = tr("The song in your library will not change.");
        const int section = song->sectionOrderIndexForSlide(position.slideInItem);
        // The last section takes the song with it (see SongItem::removeSlide)
        if (song->sectionCount() > (section >= 0 ? 1 : 0)) {
            if (section < 0) {
                return tr("Remove the title slide of \"%1\" from this presentation?")
                           .arg(song->displayName()) + "\n\n" + unchanged;
            }
            int slideCount = 0;
            for (const Slide& slide : song->cachedSlides())
                slideCount += slide.groupIndex() == section ? 1 : 0;
            const QString label = song->sectionLabelAt(section);
            const QString question = slideCount > 1
                ? tr("Delete all %1 slides of \"%2\" from this presentation?")
                      .arg(slideCount).arg(label)
                : tr("Delete \"%1\" from this presentation?").arg(label);
            return question + "\n\n" + unchanged;
        }
        return tr("This is the last part of the song. Remove \"%1\" from this presentation?")
                   .arg(song->displayName()) + "\n\n" + unchanged;
    }

    if (item && item->type() != PresentationItem::CustomSlideItemType
        && item->type() != PresentationItem::SlideGroupItemType && item->slideCount() > 1) {
        return tr("Slides of a scripture passage can't be deleted separately. "
                  "Remove all %1 slides of \"%2\"?")
            .arg(item->slideCount()).arg(item->displayName());
    }
    return tr("Are you sure you want to delete this slide?");
}

void ControlWindow::onDeleteSlide()
{
    QModelIndex currentIndex = m_slideGridView->currentIndex();
    if (!currentIndex.isValid()) {
        QMessageBox::information(this, tr("No Slide Selected"), tr("Please select a slide to delete."));
        return;
    }

    // Map from proxy index to source index
    QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(currentIndex);
    int index = sourceIndex.isValid() ? sourceIndex.row() : currentIndex.row();

    if (explainAutomaticSlide(index)) return;

    // Confirm deletion
    QMessageBox::StandardButton reply = QMessageBox::question(
        this,
        tr("Delete Slide"),
        liveWarning(index) + deleteQuestion(index),
        QMessageBox::Yes | QMessageBox::No
    );

    if (reply == QMessageBox::Yes) {
        saveUndoSnapshot(tr("Delete Slide"));
        m_presentationModel->removeSlide(index);

        // refreshLive() blacks out the screen if this was the live slide
    }
}

void ControlWindow::onMoveSlideUp()
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;

    const int itemIndex = presentation->viewedItemIndex();
    if (itemIndex <= 0) {
        return; // Already at top or no item
    }

    // Move item up in the playlist
    saveUndoSnapshot(tr("Move Item Up"));
    presentation->moveItem(itemIndex, itemIndex - 1);

    m_slideDelegate->invalidateCache();
    updateUI();
}

void ControlWindow::onMoveSlideDown()
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;

    const int itemIndex = presentation->viewedItemIndex();
    if (itemIndex < 0 || itemIndex >= presentation->itemCount() - 1) {
        return; // Already at bottom or no item
    }

    // Move item down in the playlist
    saveUndoSnapshot(tr("Move Item Down"));
    presentation->moveItem(itemIndex, itemIndex + 1);

    m_slideDelegate->invalidateCache();
    updateUI();
}

void ControlWindow::onSlideContextMenu(const QPoint& pos)
{
    QModelIndex index = m_slideGridView->indexAt(pos);
    if (!index.isValid()) return;

    QMenu contextMenu(this);
    contextMenu.addAction(m_editSlideAction);
    contextMenu.addAction(m_deleteSlideAction);
    contextMenu.addSeparator();
    contextMenu.addMenu(m_themeMenu);
    contextMenu.addMenu(m_autoAdvanceMenu);

    // Section operations for song slides
    {
        int itemType = index.data(PresentationModel::ItemTypeRole).toInt();
        int groupIndex = index.data(PresentationModel::GroupIndexRole).toInt();

        if (itemType == PresentationItem::SongItemType && groupIndex >= 0) {
            QString groupLabel = index.data(PresentationModel::GroupLabelRole).toString();
            QString labelSuffix = groupLabel.isEmpty() ? "" : " \"" + groupLabel + "\"";

            contextMenu.addSeparator();
            contextMenu.addAction(m_editSongAction);

            QAction* dupSectionAction = contextMenu.addAction(tr("Duplicate Section%1").arg(labelSuffix));
            connect(dupSectionAction, &QAction::triggered, this, &ControlWindow::onDuplicateSection);

            QAction* delSectionAction = contextMenu.addAction(tr("Delete Section%1").arg(labelSuffix));
            connect(delSectionAction, &QAction::triggered, this, &ControlWindow::onDeleteSection);
        }

        if (itemType == PresentationItem::SlideGroupItemType) {
            contextMenu.addSeparator();

            QAction* addToGroupAction = contextMenu.addAction(tr("Add Slide to Group"));
            connect(addToGroupAction, &QAction::triggered, this, &ControlWindow::onAddSlideToGroup);

            QAction* dupSlideAction = contextMenu.addAction(tr("Duplicate Slide"));
            connect(dupSlideAction, &QAction::triggered, this, &ControlWindow::onDuplicateSlideInGroup);

            // Show "Update in Library" if this group came from the library
            int itemIdx = index.data(PresentationModel::ItemIndexRole).toInt();
            Presentation* pres = m_presentationModel->presentation();
            if (pres) {
                auto* grpItem = qobject_cast<SlideGroupItem*>(pres->itemAt(itemIdx));
                if (grpItem && grpItem->libraryGroupId() >= 0) {
                    QAction* updateLibAction = contextMenu.addAction(tr("Update in Library"));
                    connect(updateLibAction, &QAction::triggered, this, &ControlWindow::onUpdateLibraryGroup);
                }
            }
        }
    }

    // The commands act on the selected slide. Selecting it doesn't show it.
    m_slideGridView->setCurrentIndex(index);
    updateSongActions();

    contextMenu.exec(m_slideGridView->mapToGlobal(pos));
}

void ControlWindow::onPlaylistContextMenu(const QPoint& pos)
{
    const QModelIndex index = m_slideListView->indexAt(pos);
    if (!index.isValid()) return;
    onItemClicked(index);   // the commands act on the item being viewed

    QMenu menu(this);
    menu.setObjectName("playlistMenu");
    QAction* up = menu.addAction(tr("Move &Up") + "\tCtrl+Up", this, &ControlWindow::onMoveSlideUp);
    up->setEnabled(index.row() > 0);
    QAction* down = menu.addAction(tr("Move &Down") + "\tCtrl+Down", this, &ControlWindow::onMoveSlideDown);
    down->setEnabled(index.row() < m_itemListModel->rowCount() - 1);
    menu.addSeparator();
    updateSongActions();
    if (viewedSong())
        menu.addAction(m_editSongAction);
    menu.addAction(tr("Apply &Theme..."), this, &ControlWindow::onApplyThemeToGroup);
    menu.addAction(tr("&Auto-Advance..."), this, &ControlWindow::onSetGroupAutoAdvance);
    menu.addSeparator();
    menu.addAction(tr("&Remove from Presentation..."), this, &ControlWindow::onRemoveItem);
    menu.exec(m_slideListView->viewport()->mapToGlobal(pos));
}

void ControlWindow::onRemoveItem()
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!m_hasPresentation || !presentation) return;
    const int index = presentation->viewedItemIndex();
    PresentationItem* item = presentation->itemAt(index);
    if (!item) return;

    const bool live = !m_isBlackout && !presentation->currentSlideRemoved()
        && m_itemListModel->itemIndexForSlide(presentation->currentSlideIndex()) == index;
    QString question = tr("Remove \"%1\" from this presentation?").arg(item->displayName());
    if (live)
        question.prepend(tr("This is on screen now. The screen will go black.") + "\n\n");
    if (item->type() == PresentationItem::SongItemType)
        question += "\n\n" + tr("The song in your library will not change.");
    if (QMessageBox::question(this, tr("Remove Item"), question, QMessageBox::Yes | QMessageBox::No)
        != QMessageBox::Yes)
        return;

    saveUndoSnapshot(tr("Remove Item"));
    m_presentationModel->removeItem(index);
}

void ControlWindow::onDuplicateSection()
{
    QModelIndex proxyIndex = m_slideGridView->currentIndex();
    if (!proxyIndex.isValid()) return;

    // Map proxy index to source model
    QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(proxyIndex);
    if (!sourceIndex.isValid()) return;

    int itemIdx = sourceIndex.data(PresentationModel::ItemIndexRole).toInt();
    int slideInItem = sourceIndex.data(PresentationModel::SlideInItemRole).toInt();
    if (itemIdx < 0 || slideInItem < 0) return;

    PresentationItem* item = m_presentationModel->itemAt(itemIdx);
    SongItem* songItem = qobject_cast<SongItem*>(item);
    if (!songItem) return;

    int orderIndex = songItem->sectionOrderIndexForSlide(slideInItem);
    if (orderIndex < 0) return;

    saveUndoSnapshot(tr("Duplicate Section"));
    songItem->duplicateSongSection(orderIndex);
    m_slideDelegate->invalidateCache();
    markDirty();
}

void ControlWindow::onDeleteSection()
{
    QModelIndex proxyIndex = m_slideGridView->currentIndex();
    if (!proxyIndex.isValid()) return;

    QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(proxyIndex);
    if (!sourceIndex.isValid()) return;

    int itemIdx = sourceIndex.data(PresentationModel::ItemIndexRole).toInt();
    int slideInItem = sourceIndex.data(PresentationModel::SlideInItemRole).toInt();
    if (itemIdx < 0 || slideInItem < 0) return;

    PresentationItem* item = m_presentationModel->itemAt(itemIdx);
    SongItem* songItem = qobject_cast<SongItem*>(item);
    if (!songItem) return;

    int orderIndex = songItem->sectionOrderIndexForSlide(slideInItem);
    if (orderIndex < 0) return;

    QString sectionLabel = songItem->sectionLabelAt(orderIndex);
    QString msg = sectionLabel.isEmpty()
        ? tr("Delete this section?")
        : tr("Delete section \"%1\"?").arg(sectionLabel);

    if (QMessageBox::question(this, tr("Delete Section"), liveWarning(sourceIndex.row()) + msg,
                              QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
        return;
    }

    if (songItem->sectionCount() <= 1) {
        QMessageBox::information(this, tr("Cannot Delete"),
                                 tr("Cannot delete the only remaining section."));
        return;
    }
    saveUndoSnapshot(tr("Delete Section"));
    // The same as deleting any of its slides, which also takes care of the live one
    m_presentationModel->removeSlide(sourceIndex.row());

    m_slideDelegate->invalidateCache();
    markDirty();
}

void ControlWindow::onStartTimer()
{
    QJsonObject message;
    message["type"] = "timerStart";
    m_ipcServer->sendToClientType("confidence", message);
}

void ControlWindow::onPauseTimer()
{
    QJsonObject message;
    message["type"] = "timerPause";
    m_ipcServer->sendToClientType("confidence", message);
}

void ControlWindow::onResetTimer()
{
    QJsonObject message;
    message["type"] = "timerReset";
    m_ipcServer->sendToClientType("confidence", message);
}

void ControlWindow::onAutoAdvanceExpired()
{
    // Timer expired - advance to next slide
    onNextSlide();
}

void ControlWindow::toggleAutoAdvancePause()
{
    m_autoAdvanceTimer->togglePause();
}

void ControlWindow::toggleAutoAdvanceEnabled()
{
    m_autoAdvanceTimer->setEnabled(!m_autoAdvanceTimer->isEnabled());
}

void ControlWindow::onSetSlideAutoAdvance()
{
    QModelIndex proxyIndex = m_slideGridView->currentIndex();
    if (!proxyIndex.isValid()) return;

    QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(proxyIndex);
    if (!sourceIndex.isValid()) return;

    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;

    int flatIndex = sourceIndex.row();
    if (explainAutomaticSlide(flatIndex)) return;
    Slide slide = presentation->slideAt(flatIndex);
    const int groupTime = groupAutoAdvance(flatIndex);

    bool ok;
    int duration = QInputDialog::getInt(
        this,
        tr("Set Auto-Advance"),
        groupTime > 0 ? tr("Duration in seconds (0 = use the group's %1 seconds):").arg(groupTime)
                      : tr("Duration in seconds (0 = disabled):"),
        slide.autoAdvanceDuration(),
        0, 300, 1, &ok);

    if (!ok) return;

    saveUndoSnapshot(tr("Set Auto-Advance"));
    slide.setAutoAdvanceDuration(duration);
    presentation->updateSlide(flatIndex, slide);
    markDirty();
}

void ControlWindow::onSetGroupAutoAdvance()
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;

    const int viewedSlide = presentation->viewedSlideIndex();
    if (viewedSlide >= 0 && explainAutomaticSlide(viewedSlide)) return;

    PresentationItem* item = presentation->itemAt(presentation->viewedItemIndex());
    if (!item) {
        QMessageBox::information(this, tr("No Slide Selected"),
                                 tr("Please select a slide to identify the group."));
        return;
    }

    // While the dialog is open, a clicker or the phone can change slides, but
    // not the playlist, so the item stays valid
    bool ok;
    const int duration = QInputDialog::getInt(
        this,
        tr("Set Auto-Advance for Group"),
        tr("Seconds for each slide of \"%1\" (0 = disabled).\n"
           "Slides with a duration of their own keep it.").arg(item->displayName()),
        item->defaultAutoAdvanceDuration(),
        0, 300, 1, &ok);

    if (!ok || duration == item->defaultAutoAdvanceDuration()) return;

    saveUndoSnapshot(tr("Set Auto-Advance for Group"));
    item->setDefaultAutoAdvanceDuration(duration);
    markDirty();
}

int ControlWindow::groupAutoAdvance(int flatIndex) const
{
    Presentation* presentation = m_presentationModel->presentation();
    const SlidePosition position = presentation->positionForFlatIndex(flatIndex);
    PresentationItem* item = position.isValid() ? presentation->itemAt(position.itemIndex) : nullptr;
    return item ? item->defaultAutoAdvanceDuration() : 0;
}

int ControlWindow::autoAdvanceDuration() const
{
    // The slide's own duration or else that of its item; 0 means off
    Presentation* presentation = m_presentationModel->presentation();
    PresentationItem* item = presentation ? presentation->currentItem() : nullptr;
    return item ? item->effectiveAutoAdvanceDuration(presentation->currentSlideInItem()) : 0;
}

void ControlWindow::startAutoAdvanceForCurrentSlide()
{
    m_liveAutoAdvance = autoAdvanceDuration();

    // Don't start auto-advance if nobody can see the slide
    if (!hasAudienceOutput() || m_isBlackout || m_isWhiteout || m_isTextCleared || m_isBackgroundCleared
        || m_liveAutoAdvance <= 0) {
        m_autoAdvanceTimer->stop();
        return;
    }
    m_autoAdvanceTimer->startCountdown(m_liveAutoAdvance);
}

void ControlWindow::updateAutoAdvanceForAudience()
{
    // Don't advance through slides nobody can see. A countdown that others are
    // already watching goes on (or stays paused) when another display joins.
    if (!hasAudienceOutput())
        m_autoAdvanceTimer->stop();
    else if (!m_autoAdvanceTimer->isActive())
        startAutoAdvanceForCurrentSlide();
}

void ControlWindow::broadcastAutoAdvanceState()
{
    QJsonObject message;
    message["type"] = "autoAdvanceState";
    message["active"] = m_autoAdvanceTimer->isActive();
    message["paused"] = m_autoAdvanceTimer->isPaused();
    message["remainingSeconds"] = m_autoAdvanceTimer->remainingSeconds();
    message["totalDuration"] = m_autoAdvanceTimer->totalDuration();
    message["enabled"] = m_autoAdvanceTimer->isEnabled();
    m_ipcServer->sendToClientType("confidence", message);
}

bool ControlWindow::promptSaveIfDirty()
{
    if (!m_isDirty) {
        return true; // Nothing to save, proceed
    }

    QMessageBox::StandardButton reply = QMessageBox::question(
        this,
        tr("Unsaved Changes"),
        tr("Presentation has unsaved changes. Save before continuing?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel
    );

    if (reply == QMessageBox::Save) {
        savePresentation();
        return !m_isDirty; // If still dirty, save failed or was cancelled
    } else if (reply == QMessageBox::Discard) {
        return true;
    } else { // Cancel
        return false;
    }
}

void ControlWindow::closeEvent(QCloseEvent* event)
{
    if (m_hasPresentation && !promptSaveIfDirty()) {
        event->ignore();
        return;
    }
    // Reaching this point means the work was saved or knowingly discarded, so
    // it must not come back as "recovered" on the next launch
    markClean();
    m_processManager->quitAll();
    event->accept();
}

void ControlWindow::newPresentation()
{
    if (m_hasPresentation && !promptSaveIfDirty()) {
        return; // User cancelled
    }

    // Create a new blank presentation
    Presentation* newPres = new Presentation("Untitled");
    Slide firstSlide("New Slide", QColor("#1e3a8a"), QColor("#ffffff"));
    firstSlide.setFontSize(DEFAULT_FONT_SIZE);
    newPres->addSlide(firstSlide);

    newPres->setSettingsManager(m_settingsManager);
    newPres->setThemeManager(m_themeManager);
    showLoadedPresentation(newPres, QString());
}

void ControlWindow::openPresentation()
{
    if (m_hasPresentation && !promptSaveIfDirty()) {
        return; // User cancelled
    }

    QString filePath = QFileDialog::getOpenFileName(
        this,
        tr("Open Presentation"),
        QDir::homePath(),
        tr("Clarity Presentations (*.cly);;All Files (*.*)")
    );

    if (filePath.isEmpty()) {
        return; // User cancelled dialog
    }

    openFile(filePath);
}

void ControlWindow::savePresentation()
{
    if (m_currentFilePath.isEmpty()) {
        // No file path yet, delegate to Save As
        saveAsPresentation();
        return;
    }

    writePresentation(m_currentFilePath);
}

bool ControlWindow::writePresentation(const QString& filePath)
{
    // QSaveFile writes to a temp file and renames on commit, so a crash or
    // power loss mid-save can't destroy the existing presentation file.
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        QMessageBox::critical(this, tr("Error"), tr("Could not save file: %1").arg(file.errorString()));
        qCritical() << "Failed to open file for writing:" << filePath << file.errorString();
        return false;
    }

    QJsonObject json = m_presentationModel->presentationToJson();
    SavedVideos::addFingerprints(json, m_videoFingerprints);
    QJsonDocument doc(json);

    qint64 written = file.write(doc.toJson(QJsonDocument::Indented));

    if (written == -1 || !file.commit()) {
        QMessageBox::critical(this, tr("Error"), tr("Failed to write to file: %1").arg(file.errorString()));
        qCritical() << "Failed to write to file:" << filePath << file.errorString();
        return false;
    }

    m_currentFilePath = filePath;
    markClean();
    m_settingsManager->addRecentFile(filePath);
    qDebug() << "Saved presentation to:" << filePath;
    return true;
}

void ControlWindow::saveAsPresentation()
{
    QString filePath = QFileDialog::getSaveFileName(
        this,
        tr("Save Presentation As"),
        QDir::homePath(),
        tr("Clarity Presentations (*.cly);;All Files (*.*)")
    );

    if (filePath.isEmpty()) {
        return; // User cancelled dialog
    }

    // Ensure .cly extension
    if (!filePath.endsWith(".cly", Qt::CaseInsensitive)) {
        filePath += ".cly";

        // The file dialog only checked the name as typed. Without asking here,
        // typing "Easter" would silently replace an existing Easter.cly.
        if (QFileInfo(filePath).isFile()
            && QMessageBox::question(this, tr("Replace File?"),
                                     tr("%1 already exists. Do you want to replace it?")
                                         .arg(QDir::toNativeSeparators(filePath)),
                                     QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                != QMessageBox::Yes) {
            return;
        }
    }

    // Switches to the new file only if the write succeeds. Otherwise every
    // later Save would keep going to a location that doesn't work.
    writePresentation(filePath);
}

void ControlWindow::autosaveForRecovery()
{
    if (!m_isDirty || !m_hasPresentation)
        return;

    // Without looking at the videos, which may be on a slow drive
    QJsonObject json = m_presentationModel->presentationToJson();
    json["videos"] = m_videoFingerprints;
    if (!m_recoveryStore.save(json, m_currentFilePath)) {
        // No message box: this may happen in the middle of a service
        statusBar()->showMessage(
            tr("Crash recovery isn't working: your changes couldn't be backed up. "
               "Save your presentation regularly."), 15000);
    }
}

void ControlWindow::runStartupChecks()
{
    reportStorageProblems();
    offerCrashRecovery();
}

void ControlWindow::openFromOutside(const QString& filePath)
{
    // Windows may only flash the taskbar button instead, if the user is busy
    // in another program
    setWindowState((windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
    show();
    raise();
    activateWindow();
    if (filePath.isEmpty()) return;

    // If another file is already waiting, this one takes its place, and the
    // timer that is running will find it
    const bool alreadyWaiting = !m_fileToOpen.isEmpty();
    m_fileToOpen = filePath;
    if (alreadyWaiting) return;
    if (QApplication::activeModalWidget()) {
        statusBar()->showMessage(tr("%1 will be opened when you close the dialog.")
                                     .arg(QFileInfo(filePath).fileName()), 10000);
    }
    openWaitingFile();
}

void ControlWindow::openWaitingFile()
{
    // Not underneath a dialog: it may be about the presentation we'd replace.
    // Qt has no signal for "the last dialog closed", so look again regularly.
    if (QApplication::activeModalWidget()) {
        QTimer::singleShot(200, this, &ControlWindow::openWaitingFile);
        return;
    }
    // Taken out first: the questions below let other requests come in
    const QString filePath = std::exchange(m_fileToOpen, QString());

    // Loading it again would throw away unsaved changes
    if (m_hasPresentation && QFileInfo(filePath) == QFileInfo(m_currentFilePath)) return;

    if (m_hasPresentation && m_outputVisible) {
        QMessageBox box(QMessageBox::Question, tr("Open Presentation"),
                        tr("Open %1 now?").arg(QFileInfo(filePath).fileName()),
                        QMessageBox::NoButton, this);
        box.setInformativeText(tr("The output display is on. This replaces what it shows."));
        QPushButton* open = box.addButton(tr("Open"), QMessageBox::AcceptRole);
        QPushButton* cancel = box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(cancel);
        box.exec();
        if (box.clickedButton() != open) return;
    }
    if (m_hasPresentation && !promptSaveIfDirty()) return;
    openFile(filePath);
}

void ControlWindow::reportStorageProblems()
{
    const struct {
        QString name;
        const JsonLibraryFile& file;
    } libraries[] = {
        {tr("Song library"), m_songLibrary->storage()},
        {tr("Slide group library"), m_slideGroupLibrary->storage()},
        {tr("Custom themes"), m_themeManager->storage()},
        {tr("Media library"), m_mediaLibrary->storage()},
    };

    QStringList problems;
    for (const auto& library : libraries) {
        if (library.file.status() == JsonLibraryFile::Status::SetAside) {
            problems << tr("%1: the file was damaged, so Clarity started with an empty one. "
                           "The damaged file was kept and may be repairable:\n%2")
                            .arg(library.name,
                                 QDir::toNativeSeparators(library.file.preservedPath()));
        } else if (library.file.status() == JsonLibraryFile::Status::Unavailable) {
            problems << tr("%1: the file couldn't be read. To protect it, changes you make "
                           "to it now will NOT be saved. Close any program that may be using "
                           "the file, then restart Clarity:\n%2")
                            .arg(library.name, QDir::toNativeSeparators(library.file.path()));
        }
    }

    if (!m_unusableBiblePath.isEmpty()) {
        problems << tr("Bibles: your Bible database couldn't be opened, so Bibles you imported "
                       "are missing. If restarting doesn't help, move this file somewhere else "
                       "and import them again:\n%1")
                        .arg(QDir::toNativeSeparators(m_unusableBiblePath));
    }

    if (!problems.isEmpty())
        QMessageBox::warning(this, tr("Some Data Couldn't Be Loaded"), problems.join("\n\n"));
}

void ControlWindow::offerCrashRecovery()
{
    // Usually zero or one, but postponed copies can add up
    const QList<RecoveredPresentation> abandoned = m_recoveryStore.findAbandoned();
    for (const RecoveredPresentation& recovered : abandoned) {
        const QString name = recovered.originalPath.isEmpty()
            ? tr("Untitled")
            : QFileInfo(recovered.originalPath).fileName();

        QMessageBox box(QMessageBox::Question, tr("Restore Unsaved Work?"),
                        tr("Clarity closed unexpectedly while \"%1\" had unsaved changes.")
                            .arg(name),
                        QMessageBox::NoButton, this);
        box.setInformativeText(
            tr("Changes up to %1 can be restored. Your saved file isn't affected until you save.")
                .arg(QLocale().toString(recovered.savedAt, QLocale::ShortFormat)));
        QPushButton* restore = box.addButton(tr("Restore"), QMessageBox::AcceptRole);
        QPushButton* notNow = box.addButton(tr("Not Now"), QMessageBox::RejectRole);
        QPushButton* remove = box.addButton(tr("Delete"), QMessageBox::DestructiveRole);
        box.setDefaultButton(restore);
        box.setEscapeButton(notNow);   // closing the box must never delete work
        box.exec();

        if (box.clickedButton() == remove) {
            RecoveryStore::discard(recovered);
        } else if (box.clickedButton() == restore) {
            Presentation* presentation =
                loadPresentation(recovered.presentation, recovered.originalPath);
            showLoadedPresentation(presentation, recovered.originalPath);

            // Still unsaved. Take our own copy before deleting the old one, so
            // there is no moment at which another crash would lose the work.
            markDirty();
            if (m_recoveryStore.save(m_presentationModel->presentationToJson(),
                                     m_currentFilePath)) {
                RecoveryStore::discard(recovered);
            }
            return;   // One presentation at a time; the rest are offered next launch
        }
    }
}

void ControlWindow::initializeBibleDatabase()
{
    // The database in use is the user's own copy, in their data folder.
    //
    // WHY: Clarity used to write imported Bibles into the bible.db in the
    // program folder, which the installer replaced on every update, deleting
    // them. That folder may also be read-only, which made importing fail.
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const QString personalPath = dataDir + "/data/bible.db";

    // Everywhere else a database may be, most likely first
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString configDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + "/Clarity";
    const QStringList searchPaths = {
        appDir + "/data/bible.db",      // where the installer puts it
        appDir + "/bible.db",
        dataDir + "/bible.db",
        configDir + "/data/bible.db",
        configDir + "/bible.db",
    };

    // First run: start from the database used until now. That also carries over
    // Bibles an older version imported into the program folder.
    if (!QFile::exists(personalPath)) {
        for (const QString& path : searchPaths) {
            if (QFile::exists(path)) {
                // On failure we use the original below and try again next launch
                BibleDatabase::copyDatabaseFile(path, personalPath);
                break;
            }
        }
    }

    if (QFile::exists(personalPath)) {
        if (m_bibleDatabase->initialize(personalPath)) {
            qDebug() << "Bible database loaded from:" << personalPath;
            return;
        }
        // Keep the file, since it may hold imports, and tell the user in
        // runStartupChecks(). Scripture still works from the installed copy.
        m_unusableBiblePath = personalPath;
    }

    for (const QString& path : searchPaths) {
        if (QFile::exists(path)) {
            if (m_bibleDatabase->initialize(path)) {
                qDebug() << "Bible database loaded from:" << path;
                return;
            }
        }
    }

    qWarning() << "Bible database not found. Scripture lookup will be unavailable.";
    qWarning() << "Searched paths:";
    for (const QString& path : searchPaths) {
        qWarning() << "  -" << path;
    }
}

void ControlWindow::onInsertScripture()
{
    // Sync API keys from settings in case they were changed
    m_esvApiClient->setApiKey(m_settingsManager->esvApiKey());
    m_apiBibleClient->setApiKey(m_settingsManager->apiBibleApiKey());
    countEsvVerses();

    ScriptureInsertDialog dialog(m_bibleDatabase, m_esvApiClient, m_apiBibleClient,
                                  m_settingsManager, m_themeManager, this);

    // Set default style based on current presentation theme
    Presentation* presentation = m_presentationModel->presentation();
    if (presentation && presentation->slideCount() > 0) {
        Slide currentSlide = presentation->slideAt(presentation->viewedSlideIndex());
        dialog.setDefaultStyle(
            currentSlide.backgroundColor(),
            currentSlide.textColor(),
            currentSlide.fontFamily(),
            textSizeForNewItem()
        );
    }

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    // Calculate insertion position - after the item being viewed
    const int insertItemIndex = newItemIndex();

    switch (dialog.activeSource()) {
    case ScriptureInsertDialog::ScriptureSource::Local: {
        ScriptureDialog* page = dialog.localPage();
        QString reference = page->reference();
        if (reference.isEmpty()) return;

        saveUndoSnapshot(tr("Insert Scripture"));

        ScriptureItem* scriptureItem = new ScriptureItem(
            reference, page->translation(), m_bibleDatabase
        );
        scriptureItem->setSettingsManager(m_settingsManager);
        scriptureItem->setOneVersePerSlide(page->oneVersePerSlide());
        scriptureItem->setIncludeVerseReferences(page->includeVerseReferences());
        scriptureItem->setIncludeHeaderSlide(true);
        setNewItemStyle(scriptureItem, page->slideStyle());

        m_presentationModel->insertItem(insertItemIndex, scriptureItem);
        qDebug() << "Inserted scripture item:" << scriptureItem->displayName();
        break;
    }
    case ScriptureInsertDialog::ScriptureSource::Esv: {
        EsvScriptureDialog* page = dialog.esvPage();
        EsvPassage passage = page->passage();
        if (!passage.isValid()) return;

        saveUndoSnapshot(tr("Insert ESV Scripture"));

        EsvScriptureItem* esvItem = new EsvScriptureItem(passage);
        esvItem->setSettingsManager(m_settingsManager);
        esvItem->setOneVersePerSlide(page->oneVersePerSlide());
        esvItem->setIncludeVerseNumbers(page->includeVerseNumbers());
        esvItem->setIncludeVerseReferences(page->includeVerseReferences());
        esvItem->setIncludeHeaderSlide(true);
        setNewItemStyle(esvItem, page->slideStyle());

        m_presentationModel->insertItem(insertItemIndex, esvItem);
        qDebug() << "Inserted ESV scripture item:" << esvItem->displayName()
                 << "(" << passage.verseCount << "verses)";
        break;
    }
    case ScriptureInsertDialog::ScriptureSource::ApiBible: {
        ApiBibleScriptureDialog* page = dialog.apiBiblePage();
        ApiBiblePassage passage = page->passage();
        if (!passage.isValid()) return;

        saveUndoSnapshot(tr("Insert API.bible Scripture"));

        ApiBibleScriptureItem* item = new ApiBibleScriptureItem(passage);
        item->setSettingsManager(m_settingsManager);
        item->setOneVersePerSlide(page->oneVersePerSlide());
        item->setIncludeVerseNumbers(page->includeVerseNumbers());
        item->setIncludeVerseReferences(page->includeVerseReferences());
        item->setIncludeHeaderSlide(true);
        setNewItemStyle(item, page->slideStyle());

        m_presentationModel->insertItem(insertItemIndex, item);
        qDebug() << "Inserted API.bible scripture item:" << item->displayName()
                 << "(" << passage.verseCount << "verses)";
        break;
    }
    }

    showItem(insertItemIndex);
}

void ControlWindow::countEsvVerses()
{
    // Counted afresh each time: verses also come and go by deleting, undoing
    // and opening files
    int count = 0;
    if (Presentation* presentation = m_presentationModel->presentation()) {
        for (PresentationItem* item : presentation->items()) {
            if (auto* esvItem = qobject_cast<EsvScriptureItem*>(item))
                count += esvItem->verseCount();
        }
    }
    m_esvApiClient->setCachedVerseCount(count);
    m_settingsManager->setEsvCachedVerseCount(count);
}

void ControlWindow::onPurgeEsvCache()
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) {
        return;
    }

    // This is a button in the settings
    QWidget* dialogParent = QApplication::activeModalWidget();
    if (!dialogParent)
        dialogParent = this;

    // Count ESV items in the current presentation
    int esvItemCount = 0;
    int esvVerseCount = 0;
    for (int i = 0; i < presentation->itemCount(); ++i) {
        PresentationItem* item = presentation->items().at(i);
        if (item->type() == PresentationItem::EsvScriptureItemType) {
            EsvScriptureItem* esvItem = qobject_cast<EsvScriptureItem*>(item);
            if (esvItem && !esvItem->isPurged()) {
                esvItemCount++;
                esvVerseCount += esvItem->verseCount();
            }
        }
    }

    if (esvItemCount == 0) {
        QMessageBox::information(dialogParent, tr("No ESV Content"),
            tr("There are no ESV scripture items in the current presentation."));
        return;
    }

    int ret = QMessageBox::question(dialogParent, tr("Purge ESV Cache"),
        tr("This will remove the cached text from %1 ESV scripture item(s) "
           "(%2 verses) in the current presentation.\n\n"
           "The items will remain in the presentation but will show placeholder text. "
           "You can undo this until you close the presentation.\n\n"
           "Continue?")
            .arg(esvItemCount).arg(esvVerseCount),
        QMessageBox::Yes | QMessageBox::No);

    if (ret != QMessageBox::Yes) {
        return;
    }

    saveUndoSnapshot(tr("Purge ESV Cache"));

    // Purge all ESV items
    for (int i = 0; i < presentation->itemCount(); ++i) {
        PresentationItem* item = presentation->items().at(i);
        if (item->type() == PresentationItem::EsvScriptureItemType) {
            EsvScriptureItem* esvItem = qobject_cast<EsvScriptureItem*>(item);
            if (esvItem && !esvItem->isPurged()) {
                esvItem->purgeCache();
            }
        }
    }

    qDebug() << "Purged ESV cache: removed" << esvVerseCount << "cached verses from"
             << esvItemCount << "items";
}

void ControlWindow::onInsertSong()
{
    SongLibraryDialog dialog(m_songLibrary, this, SongLibraryDialog::Pick);

    // Set default style based on current presentation theme
    Presentation* presentation = m_presentationModel->presentation();
    if (presentation && presentation->slideCount() > 0) {
        Slide currentSlide = presentation->slideAt(presentation->viewedSlideIndex());
        dialog.setDefaultStyle(
            currentSlide.backgroundColor(),
            currentSlide.textColor(),
            currentSlide.fontFamily()
        );
    }
    const SongFormat format = m_settingsManager->songFormat();
    dialog.setFormat(format);

    if (dialog.exec() == QDialog::Accepted) {
        int songId = dialog.selectedSongId();
        if (songId <= 0) {
            return;
        }

        saveUndoSnapshot(tr("Insert Song"));

        // Mark the song as used
        m_songLibrary->markAsUsed(songId);
        m_songLibrary->saveLibrary();

        // Create a SongItem with the selected song
        SongItem* songItem = new SongItem(songId, m_songLibrary);
        songItem->setSettingsManager(m_settingsManager);
        songItem->setIncludeTitleSlide(dialog.includeTitleSlide());
        songItem->setIncludeSectionLabels(dialog.includeSectionLabels());
        songItem->setMaxLinesPerSlide(dialog.maxLinesPerSlide());

        // Apply custom style if set
        setNewItemStyle(songItem, dialog.slideStyle(), format.fontSize);

        // Calculate insertion position - after the item being viewed
        const int insertItemIndex = newItemIndex();

        // Insert the song item
        m_presentationModel->insertItem(insertItemIndex, songItem);

        showItem(insertItemIndex);

        qDebug() << "Inserted song item:" << songItem->displayName();
    }
}

SongItem* ControlWindow::viewedSong() const
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!m_hasPresentation || !presentation) return nullptr;
    return qobject_cast<SongItem*>(presentation->itemAt(presentation->viewedItemIndex()));
}

void ControlWindow::updateSongActions()
{
    const SongItem* song = viewedSong();
    m_editSongAction->setEnabled(song && song->isInLibrary());

    bool hasSongs = false;
    Presentation* presentation = m_presentationModel->presentation();
    for (int i = 0; m_hasPresentation && presentation && i < presentation->itemCount(); ++i)
        hasSongs |= qobject_cast<SongItem*>(presentation->itemAt(i)) != nullptr;
    m_songFormatAction->setEnabled(hasSongs);
}

void ControlWindow::onEditSong()
{
    const SongItem* item = viewedSong();
    if (!item || !item->isInLibrary()) return;

    // Open it at the verse being viewed
    Presentation* presentation = m_presentationModel->presentation();
    const int viewed = presentation->viewedSlideIndex();
    int slideInItem = 0;
    while (viewed - slideInItem > 0
           && m_itemListModel->itemIndexForSlide(viewed - slideInItem - 1) == presentation->viewedItemIndex())
        ++slideInItem;
    const int position = item->sectionOrderIndexForSlide(slideInItem);

    const int id = item->songId();   // the item may be gone when the dialog closes
    SongEditorDialog editor(this);
    editor.setWindowTitle(tr("Edit Song"));
    editor.setSong(m_songLibrary->getSong(id));
    if (position >= 0)
        editor.selectSection(item->sectionOrder().value(position));
    if (editor.exec() != QDialog::Accepted) return;

    m_songLibrary->updateSong(id, editor.song());   // the slides follow by themselves
    m_songLibrary->saveLibrary();
    m_slideDelegate->invalidateCache();
}

void ControlWindow::onApplySongFormat()
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!m_hasPresentation || !presentation) return;

    QList<SongItem*> songs;
    QStringList edited;
    for (int i = 0; i < presentation->itemCount(); ++i) {
        if (auto* song = qobject_cast<SongItem*>(presentation->itemAt(i))) {
            songs << song;
            if (song->hasSlideEdits())
                edited << song->displayName();
        }
    }
    if (songs.isEmpty()) return;

    if (!edited.isEmpty()) {
        // A split elsewhere leaves no slide for an edited text to belong to
        QMessageBox box(QMessageBox::Question, tr("Apply Song Format"),
                        tr("You changed single slides of these songs:\n\n%1\n\n"
                           "Applying the format can undo those changes.").arg(edited.join('\n')),
                        QMessageBox::NoButton, this);
        QPushButton* leave = box.addButton(tr("Leave These Songs"), QMessageBox::AcceptRole);
        QPushButton* all = box.addButton(tr("Change Them Too"), QMessageBox::DestructiveRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(leave);
        box.exec();
        if (box.clickedButton() == leave)
            songs.removeIf([](SongItem* song) { return song->hasSlideEdits(); });
        else if (box.clickedButton() != all)
            return;
        if (songs.isEmpty()) return;
    }

    saveUndoSnapshot(tr("Apply Song Format"));
    const SongFormat format = m_settingsManager->songFormat();
    for (SongItem* song : std::as_const(songs)) {
        song->setIncludeTitleSlide(format.titleSlide);
        song->setIncludeSectionLabels(format.sectionLabels);
        song->setMaxLinesPerSlide(format.maxLines);
        SlideStyle style = song->itemStyle();   // colors and background stay
        style.fontSize = format.fontSize;
        if (!format.fontFamily.isEmpty())
            style.fontFamily = format.fontFamily;
        setNewItemStyle(song, style, format.fontSize);
    }
    m_slideDelegate->invalidateCache();
    markDirty();
}

void ControlWindow::onInsertSlideGroup()
{
    bool ok;
    QString name = QInputDialog::getText(this, tr("Insert Slide Group"),
        tr("Group name:"), QLineEdit::Normal, tr("New Group"), &ok);
    if (!ok || name.isEmpty()) return;

    saveUndoSnapshot(tr("Insert Slide Group"));

    // Create a slide group with one blank slide
    Slide blankSlide;
    blankSlide.setFontSize(DEFAULT_FONT_SIZE);
    blankSlide.setText("");
    blankSlide.setBackgroundColor(QColor("#1e3a8a"));
    blankSlide.setTextColor(QColor("#ffffff"));

    SlideGroupItem* groupItem = new SlideGroupItem(name, {blankSlide});

    const int insertItemIndex = newItemIndex();

    m_presentationModel->insertItem(insertItemIndex, groupItem);

    showItem(insertItemIndex);

    qDebug() << "Inserted new slide group:" << name;
}

void ControlWindow::onImportSlideImages()
{
    QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Import Slide Images"),
        QDir::homePath(),
        tr("Images (*.png *.jpg *.jpeg *.bmp);;All Files (*)"));
    if (files.isEmpty()) return;

    // Sort by filename using natural ordering (Slide1, Slide2, ..., Slide10)
    QCollator collator;
    collator.setNumericMode(true);
    std::sort(files.begin(), files.end(), [&](const QString& a, const QString& b) {
        return collator.compare(QFileInfo(a).fileName(), QFileInfo(b).fileName()) < 0;
    });

    // Build slides from images
    QList<Slide> slides;
    for (const QString& filePath : files) {
        QFile file(filePath);
        if (!file.open(QIODevice::ReadOnly)) {
            qWarning() << "Failed to read image file:" << filePath;
            continue;
        }
        QByteArray imageData = file.readAll();

        Slide slide;
        slide.setFontSize(DEFAULT_FONT_SIZE);
        slide.setBackgroundType(Slide::Image);
        slide.setBackgroundImagePath(filePath);
        slide.setBackgroundImageData(imageData);
        slide.setHasExplicitBackground(true);
        slides.append(slide);
    }

    if (slides.isEmpty()) return;

    // Derive group name from the parent folder of the first file
    QString groupName = QFileInfo(files.first()).dir().dirName();
    if (groupName.isEmpty()) groupName = tr("Imported Slides");

    saveUndoSnapshot(tr("Import Slide Images"));

    SlideGroupItem* groupItem = new SlideGroupItem(groupName, slides);

    const int insertItemIndex = newItemIndex();

    m_presentationModel->insertItem(insertItemIndex, groupItem);

    showItem(insertItemIndex);

    qDebug() << "Imported" << slides.size() << "slide images as group:" << groupName;
}

void ControlWindow::onImportPowerPoint()
{
    QString pptxPath = QFileDialog::getOpenFileName(
        this, tr("Import PowerPoint"),
        QDir::homePath(),
        tr("PowerPoint (*.pptx);;All Files (*)"));
    if (pptxPath.isEmpty()) return;

    // Detect if PowerPoint is installed via COM probe
    {
        QProcess probe;
        probe.start("powershell.exe", {
            "-NoProfile", "-Command",
            "try { $p = New-Object -ComObject PowerPoint.Application; $p.Quit(); [System.Runtime.InteropServices.Marshal]::ReleaseComObject($p) | Out-Null; exit 0 } catch { exit 1 }"
        });
        probe.waitForFinished(10000);
        if (probe.exitCode() != 0) {
            QMessageBox::information(this, tr("PowerPoint Not Available"),
                tr("Microsoft PowerPoint was not detected on this computer.\n\n"
                   "To import a PowerPoint presentation:\n"
                   "1. Open the .pptx file in PowerPoint or LibreOffice Impress\n"
                   "2. Export/Save As → PNG (all slides)\n"
                   "3. Use Slide → Import Slide Images to import the exported PNGs\n\n"
                   "Keyboard shortcut: Ctrl+Shift+I"));
            return;
        }
    }

    // Create temp directory for exported PNGs
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        QMessageBox::warning(this, tr("Error"), tr("Failed to create temporary directory."));
        return;
    }
    QString outputDir = tempDir.path();

    // Build PowerShell script to export slides as PNGs
    // Notes:
    // - Open() with only ReadOnly param; WithWindow=false causes E_FAIL when app isn't visible
    // - SaveAs to a non-existing subdirectory so PowerPoint can create it (format 18 = ppSaveAsPNG)
    QString exportSubdir = outputDir + "/slides";
    QString script = QString(
        "try {"
        "  $ppt = New-Object -ComObject PowerPoint.Application;"
        "  $pres = $ppt.Presentations.Open('%1', [int32](-1));"
        "  $pres.SaveAs('%2', [int32]18);"
        "  $pres.Close();"
        "  $ppt.Quit();"
        "  [System.Runtime.InteropServices.Marshal]::ReleaseComObject($pres) | Out-Null;"
        "  [System.Runtime.InteropServices.Marshal]::ReleaseComObject($ppt) | Out-Null;"
        "  exit 0"
        "} catch {"
        "  Write-Error $_.Exception.Message;"
        "  exit 1"
        "}"
    ).arg(
        QString(pptxPath).replace("'", "''").replace("/", "\\"),
        QString(exportSubdir).replace("'", "''").replace("/", "\\")
    );

    QProcess* process = new QProcess(this);
    process->setProgram("powershell.exe");
    process->setArguments({"-NoProfile", "-Command", script});

    // Progress dialog (indeterminate)
    QProgressDialog progress(tr("Exporting slides from PowerPoint..."), tr("Cancel"), 0, 0, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);

    // Cancel button kills the process
    connect(&progress, &QProgressDialog::canceled, process, &QProcess::kill);

    // Event loop to wait for process completion
    QEventLoop loop;
    connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            &loop, &QEventLoop::quit);

    process->start();
    if (!process->waitForStarted(5000)) {
        QMessageBox::warning(this, tr("Error"), tr("Failed to start PowerShell."));
        delete process;
        return;
    }

    loop.exec();
    progress.close();

    int exitCode = process->exitCode();
    QProcess::ExitStatus exitStatus = process->exitStatus();
    QString stderrOutput = QString::fromUtf8(process->readAllStandardError());
    delete process;

    if (exitStatus == QProcess::CrashExit) {
        // User cancelled or process crashed
        qDebug() << "PowerPoint export was cancelled or crashed";
        return;
    }

    if (exitCode != 0) {
        QMessageBox::warning(this, tr("Export Failed"),
            tr("PowerPoint export failed:\n%1").arg(stderrOutput.trimmed()));
        return;
    }

    // PowerPoint's SaveAs with ppSaveAsPNG creates a subfolder named after the file
    // e.g., "My Presentation" folder inside outputDir containing Slide1.PNG, Slide2.PNG, ...
    // Find the PNG files in the output directory (may be in a subfolder)
    QStringList pngFiles;
    QDir outDir(outputDir);

    // Check for PNGs directly in outputDir
    pngFiles = outDir.entryList({"*.PNG", "*.png"}, QDir::Files);
    if (pngFiles.isEmpty()) {
        // Check subdirectories (PowerPoint creates a subfolder)
        QStringList subdirs = outDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& subdir : subdirs) {
            QDir sub(outDir.filePath(subdir));
            QStringList subPngs = sub.entryList({"*.PNG", "*.png"}, QDir::Files);
            if (!subPngs.isEmpty()) {
                outDir = sub;
                pngFiles = subPngs;
                break;
            }
        }
    }

    if (pngFiles.isEmpty()) {
        QMessageBox::warning(this, tr("No Slides Found"),
            tr("PowerPoint did not produce any slide images."));
        return;
    }

    // Sort naturally (Slide1.PNG, Slide2.PNG, ..., Slide10.PNG)
    QCollator collator;
    collator.setNumericMode(true);
    std::sort(pngFiles.begin(), pngFiles.end(), [&](const QString& a, const QString& b) {
        return collator.compare(a, b) < 0;
    });

    // Build slides from exported PNGs
    QList<Slide> slides;
    for (const QString& pngFile : pngFiles) {
        QString fullPath = outDir.absoluteFilePath(pngFile);
        QFile file(fullPath);
        if (!file.open(QIODevice::ReadOnly)) {
            qWarning() << "Failed to read exported PNG:" << fullPath;
            continue;
        }
        QByteArray imageData = file.readAll();

        Slide slide;
        slide.setFontSize(DEFAULT_FONT_SIZE);
        slide.setBackgroundType(Slide::Image);
        slide.setBackgroundImagePath(fullPath);
        slide.setBackgroundImageData(imageData);
        slide.setHasExplicitBackground(true);
        slides.append(slide);
    }

    if (slides.isEmpty()) {
        QMessageBox::warning(this, tr("No Slides Found"),
            tr("PowerPoint did not produce any slide images."));
        return;
    }

    // Group name from PPTX filename (without extension)
    QString groupName = QFileInfo(pptxPath).completeBaseName();

    saveUndoSnapshot(tr("Import PowerPoint"));

    SlideGroupItem* groupItem = new SlideGroupItem(groupName, slides);

    const int insertItemIndex = newItemIndex();

    m_presentationModel->insertItem(insertItemIndex, groupItem);

    showItem(insertItemIndex);

    qDebug() << "Imported" << slides.size() << "slides from PowerPoint:" << groupName;
}

void ControlWindow::onAddSlideToGroup()
{
    QModelIndex proxyIndex = m_slideGridView->currentIndex();
    if (!proxyIndex.isValid()) return;

    QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(proxyIndex);
    int flatIndex = sourceIndex.isValid() ? sourceIndex.row() : proxyIndex.row();

    Presentation* presentation = m_presentationModel->presentation();
    SlidePosition pos = presentation->positionForFlatIndex(flatIndex);
    if (!pos.isValid()) return;

    PresentationItem* item = presentation->itemAt(pos.itemIndex);
    auto* groupItem = qobject_cast<SlideGroupItem*>(item);
    if (!groupItem) return;

    saveUndoSnapshot(tr("Add Slide to Group"));

    // Create a default slide; apply the group's theme if one is set
    Slide newSlide;
    newSlide.setFontSize(DEFAULT_FONT_SIZE);
    if (groupItem->hasCustomStyle()) {
        groupItem->itemStyle().applyTo(newSlide);
    }

    // Insert after the current slide within the group
    int insertAt = pos.slideInItem + 1;

    // Block signals to prevent itemChanged() from triggering nested model notifications
    groupItem->blockSignals(true);
    groupItem->insertSlide(insertAt, newSlide);
    groupItem->invalidateSlideCache();
    groupItem->blockSignals(false);
    m_presentationModel->notifyGroupItemChanged();

    presentation->viewSlide(presentation->flatIndexForPosition(pos.itemIndex, insertAt));
    updateUI();
    markDirty();
}

void ControlWindow::onDuplicateSlideInGroup()
{
    QModelIndex proxyIndex = m_slideGridView->currentIndex();
    if (!proxyIndex.isValid()) return;

    QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(proxyIndex);
    int flatIndex = sourceIndex.isValid() ? sourceIndex.row() : proxyIndex.row();

    Presentation* presentation = m_presentationModel->presentation();
    SlidePosition pos = presentation->positionForFlatIndex(flatIndex);
    if (!pos.isValid()) return;

    PresentationItem* item = presentation->itemAt(pos.itemIndex);
    auto* groupItem = qobject_cast<SlideGroupItem*>(item);
    if (!groupItem) return;

    saveUndoSnapshot(tr("Duplicate Slide"));

    // Get the current slide and duplicate it after the current position
    Slide duplicated = groupItem->slideAt(pos.slideInItem);
    int insertAt = pos.slideInItem + 1;

    // Block signals to prevent itemChanged() from triggering nested model notifications
    groupItem->blockSignals(true);
    groupItem->insertSlide(insertAt, duplicated);
    groupItem->invalidateSlideCache();
    groupItem->blockSignals(false);
    m_presentationModel->notifyGroupItemChanged();

    presentation->viewSlide(presentation->flatIndexForPosition(pos.itemIndex, insertAt));
    updateUI();
    markDirty();
}

void ControlWindow::onUpdateLibraryGroup()
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;

    PresentationItem* item = presentation->itemAt(presentation->viewedItemIndex());
    auto* groupItem = qobject_cast<SlideGroupItem*>(item);
    if (!groupItem || groupItem->libraryGroupId() < 0) return;

    int libId = groupItem->libraryGroupId();
    LibrarySlideGroup libGroup = m_slideGroupLibrary->getGroup(libId);
    if (libGroup.id == 0) return;  // Not found

    libGroup.slides = groupItem->cachedSlides();
    libGroup.defaultAutoAdvanceDuration = groupItem->defaultAutoAdvanceDuration();
    libGroup.name = groupItem->name();
    libGroup.lastUsed = QDateTime::currentDateTime();
    m_slideGroupLibrary->updateGroup(libId, libGroup);
    m_slideGroupLibrary->saveLibrary();

    qDebug() << "Updated library group:" << libGroup.name << "(" << libGroup.slides.count() << "slides)";
}

void ControlWindow::autoSyncCurrentGroupToLibrary()
{
    if (!m_settingsManager->autoSyncLibraryGroups()) return;

    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;

    PresentationItem* item = presentation->itemAt(presentation->viewedItemIndex());
    auto* groupItem = qobject_cast<SlideGroupItem*>(item);
    if (!groupItem || groupItem->libraryGroupId() < 0) return;

    int libId = groupItem->libraryGroupId();
    LibrarySlideGroup libGroup = m_slideGroupLibrary->getGroup(libId);
    if (libGroup.id == 0) return;

    libGroup.slides = groupItem->cachedSlides();
    libGroup.defaultAutoAdvanceDuration = groupItem->defaultAutoAdvanceDuration();
    libGroup.name = groupItem->name();
    libGroup.lastUsed = QDateTime::currentDateTime();
    m_slideGroupLibrary->updateGroup(libId, libGroup);
    m_slideGroupLibrary->saveLibrary();
}

void ControlWindow::onInsertSlideGroupFromLibrary(int groupId)
{
    LibrarySlideGroup group = m_slideGroupLibrary->getGroup(groupId);
    if (group.slides.isEmpty()) {
        return;
    }

    saveUndoSnapshot(tr("Insert Slide Group"));

    // Deep copy: create a new SlideGroupItem from the library group's slides
    SlideGroupItem* groupItem = new SlideGroupItem(group.name, group.slides);
    groupItem->setLibraryGroupId(groupId);
    groupItem->setDefaultAutoAdvanceDuration(group.defaultAutoAdvanceDuration);

    const int insertItemIndex = newItemIndex();

    m_presentationModel->insertItem(insertItemIndex, groupItem);

    showItem(insertItemIndex);

    // Update lastUsed in library
    group.lastUsed = QDateTime::currentDateTime();
    m_slideGroupLibrary->updateGroup(groupId, group);
    m_slideGroupLibrary->saveLibrary();

    qDebug() << "Inserted slide group from library:" << group.name;
}

void ControlWindow::onSaveCurrentGroupToLibrary()
{
    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;

    PresentationItem* item = presentation->itemAt(presentation->viewedItemIndex());
    if (!item) return;

    QList<Slide> slides = item->cachedSlides();
    if (slides.isEmpty()) return;

    bool ok;
    QString name = QInputDialog::getText(this, tr("Save to Library"),
        tr("Group name:"), QLineEdit::Normal, item->displayName(), &ok);
    if (!ok || name.isEmpty()) return;

    LibrarySlideGroup group;
    group.name = name;
    group.slides = slides;
    group.defaultAutoAdvanceDuration = item->defaultAutoAdvanceDuration();
    group.dateAdded = QDateTime::currentDateTime();

    m_slideGroupLibrary->addGroup(group);
    m_slideGroupLibrary->saveLibrary();

    qDebug() << "Saved slide group to library:" << name << "with" << slides.count() << "slides";
}

void ControlWindow::onApplyTheme()
{
    ThemeSelectorDialog dialog(m_themeManager, m_settingsManager, this);

    if (dialog.exec() == QDialog::Accepted && dialog.hasSelection()) {
        saveUndoSnapshot(tr("Apply Theme"));
        Theme theme = dialog.selectedTheme();
        bool applyToAll = dialog.applyToAllSlides();

        if (applyToAll) {
            // Apply theme to all slides
            Presentation* presentation = m_presentationModel->presentation();
            if (!presentation) return;

            int slideCount = presentation->slideCount();

            for (int i = 0; i < slideCount; i++) {
                Slide slide = presentation->getSlide(i);
                theme.applyByUser(slide);
                slide.setHasExplicitBackground(true);   // the theme's, not an inherited one
                presentation->updateSlide(i, slide);
            }

            markDirty();

            qDebug() << "Applied theme" << theme.name() << "to all" << slideCount << "slides";
        } else {
            // Apply to current slide only
            QModelIndex currentIndex = m_slideGridView->currentIndex();
            if (currentIndex.isValid()) {
                // Map from proxy index to source index
                QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(currentIndex);
                int index = sourceIndex.isValid() ? sourceIndex.row() : currentIndex.row();
                Slide slide = m_presentationModel->getSlide(index);
                theme.applyByUser(slide);
                slide.setHasExplicitBackground(true);
                m_presentationModel->updateSlide(index, slide);

                qDebug() << "Applied theme" << theme.name() << "to slide" << index;
            }
        }
    }
}

void ControlWindow::onApplyThemeToSlide()
{
    QModelIndex currentIndex = m_slideGridView->currentIndex();
    if (!currentIndex.isValid()) {
        QMessageBox::information(this, tr("No Slide Selected"), tr("Please select a slide to apply a theme to."));
        return;
    }

    ThemeSelectorDialog dialog(m_themeManager, m_settingsManager, this);

    if (dialog.exec() == QDialog::Accepted && dialog.hasSelection()) {
        saveUndoSnapshot(tr("Apply Theme to Slide"));
        Theme theme = dialog.selectedTheme();

        // Map from proxy index to source index
        QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(currentIndex);
        int flatIndex = sourceIndex.isValid() ? sourceIndex.row() : currentIndex.row();

        // Get the item containing this slide
        Presentation* presentation = m_presentationModel->presentation();
        if (!presentation) return;

        SlidePosition pos = presentation->positionForFlatIndex(flatIndex);
        if (!pos.isValid()) return;

        PresentationItem* item = presentation->itemAt(pos.itemIndex);
        if (!item) return;

        if (qobject_cast<SongItem*>(item) || qobject_cast<ScriptureItem*>(item)) {
            // Use per-slide style override so only this slide changes
            SlideStyle style = theme.toSlideStyle();
            style.fontSize = theme.textSizeOver(presentation->slideAt(flatIndex).fontSize());
            item->setSlideStyleOverride(pos.slideInItem, style);

            QModelIndex idx = m_presentationModel->index(flatIndex, 0);
            emit m_presentationModel->dataChanged(idx, idx);

            qDebug() << "Applied theme" << theme.name() << "to slide" << pos.slideInItem
                     << "in item" << item->displayName();
        } else {
            // For CustomSlideItem and SlideGroupItem, we can update the individual slide
            Slide slide = m_presentationModel->getSlide(flatIndex);
            theme.applyByUser(slide);
            slide.setHasExplicitBackground(true);   // the theme's, not an inherited one
            m_presentationModel->updateSlide(flatIndex, slide);

            qDebug() << "Applied theme" << theme.name() << "to slide" << flatIndex;
        }


        markDirty();
    }
}

void ControlWindow::onApplyThemeToGroup()
{
    QModelIndex currentIndex = m_slideGridView->currentIndex();
    if (!currentIndex.isValid()) {
        QMessageBox::information(this, tr("No Slide Selected"), tr("Please select a slide to identify the group."));
        return;
    }

    ThemeSelectorDialog dialog(m_themeManager, m_settingsManager, this);

    if (dialog.exec() == QDialog::Accepted && dialog.hasSelection()) {
        saveUndoSnapshot(tr("Apply Theme to Group"));
        Theme theme = dialog.selectedTheme();

        // Map from proxy index to source index
        QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(currentIndex);
        int flatIndex = sourceIndex.isValid() ? sourceIndex.row() : currentIndex.row();

        // Get the item containing this slide
        Presentation* presentation = m_presentationModel->presentation();
        if (!presentation) return;

        SlidePosition pos = presentation->positionForFlatIndex(flatIndex);
        if (!pos.isValid()) return;

        PresentationItem* item = presentation->itemAt(pos.itemIndex);
        if (!item) return;

        // Apply theme to all slides in the group/item
        if (auto* groupItem = qobject_cast<SlideGroupItem*>(item)) {
            // For SlideGroupItem, update each slide individually
            QList<Slide> slides = groupItem->slides();
            for (int i = 0; i < slides.count(); ++i) {
                Slide slide = slides[i];
                theme.applyByUser(slide);
                slide.setHasExplicitBackground(true);
                groupItem->updateSlide(i, slide);
            }
            // Invalidate cache to reflect changes
            groupItem->invalidateSlideCache();
        } else {
            // For SongItem, ScriptureItem, and CustomSlideItem, use item-level styling
            SlideStyle style = theme.toSlideStyle();
            style.fontSize = theme.textSizeOver(presentation->slideAt(flatIndex).fontSize());
            item->setItemStyle(style);
        }

        // Emit dataChanged for all slides in this item
        int itemStart = presentation->flatIndexForPosition(pos.itemIndex, 0);
        int itemEnd = itemStart + item->slideCount() - 1;
        QModelIndex startIdx = m_presentationModel->index(itemStart, 0);
        QModelIndex endIdx = m_presentationModel->index(itemEnd, 0);
        emit m_presentationModel->dataChanged(startIdx, endIdx);


        markDirty();

        qDebug() << "Applied theme" << theme.name() << "to group" << item->displayName()
                 << "(" << item->slideCount() << "slides)";
    }
}

/// The text zones of a slide with the look of another slide. Zones are matched
/// by what they are for, such as "title" or "body".
static QList<TextZone> styledZones(const Slide& slide, const Slide& look)
{
    QList<TextZone> zones = slide.textZones();
    for (TextZone& zone : zones) {
        if (!look.hasTextZones()) {
            zone.textColor = look.textColor();
            zone.fontFamily = look.fontFamily();
        }
        for (TextZone styled : look.textZones()) {
            if (styled.id != zone.id) continue;
            styled.text = zone.text;
            styled.richText = zone.richText;
            // The position belongs to the template
            styled.x = zone.x;
            styled.y = zone.y;
            styled.width = zone.width;
            styled.height = zone.height;
            styled.verticalAlignment = zone.verticalAlignment;
            zone = styled;
            break;
        }
    }
    return zones;
}

void ControlWindow::onCloneFormatToGroup()
{
    QModelIndex currentIndex = m_slideGridView->currentIndex();
    if (!currentIndex.isValid()) {
        QMessageBox::information(this, tr("No Slide Selected"), tr("Please select a slide to clone formatting from."));
        return;
    }

    // Map from proxy index to source index
    QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(currentIndex);
    int flatIndex = sourceIndex.isValid() ? sourceIndex.row() : currentIndex.row();

    // Get the item containing this slide
    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;

    SlidePosition pos = presentation->positionForFlatIndex(flatIndex);
    if (!pos.isValid()) return;

    PresentationItem* item = presentation->itemAt(pos.itemIndex);
    if (!item) return;

    saveUndoSnapshot(tr("Clone Format"));

    // Get the source slide to clone formatting from
    // As it is seen: if it inherits its background, its own one was never shown
    const Slide sourceSlide = presentation->resolvedSlideAt(flatIndex);
    const SlideStyle style = SlideStyle::fromSlide(sourceSlide);

    // Apply formatting to all slides in the group/item
    if (auto* groupItem = qobject_cast<SlideGroupItem*>(item)) {
        // For SlideGroupItem, copy full formatting to each slide
        QList<Slide> slides = groupItem->slides();
        for (int i = 0; i < slides.count(); ++i) {
            Slide& slide = slides[i];
            style.applyTo(slide);
            slide.setHasExplicitBackground(true);
            slide.setTextZones(styledZones(slide, sourceSlide));
            groupItem->updateSlide(i, slide);
        }
        // Invalidate cache to reflect changes
        groupItem->invalidateSlideCache();
    } else {
        // For SongItem, ScriptureItem, and CustomSlideItem, use item-level styling
        item->setItemStyle(style);
    }

    // Emit dataChanged for all slides in this item
    int itemStart = presentation->flatIndexForPosition(pos.itemIndex, 0);
    int itemEnd = itemStart + item->slideCount() - 1;
    QModelIndex startIdx = m_presentationModel->index(itemStart, 0);
    QModelIndex endIdx = m_presentationModel->index(itemEnd, 0);
    emit m_presentationModel->dataChanged(startIdx, endIdx);


    markDirty();

    qDebug() << "Cloned formatting from slide" << flatIndex << "to group" << item->displayName()
             << "(" << item->slideCount() << "slides)";
}

void ControlWindow::onMediaDroppedOnSlide(const QModelIndex& proxyIndex, const QString& path,
                                           const QString& mediaType, bool applyToGroup)
{
    if (!proxyIndex.isValid()) return;

    // Map proxy → source flat index
    QModelIndex sourceIndex = m_slideFilterProxy->mapToSource(proxyIndex);
    int flatIndex = sourceIndex.isValid() ? sourceIndex.row() : proxyIndex.row();

    Presentation* presentation = m_presentationModel->presentation();
    if (!presentation) return;

    // Prepare the background data based on media type
    Slide::BackgroundType bgType;
    QByteArray imageData;
    if (mediaType == "video") {
        bgType = Slide::Video;
    } else {
        bgType = Slide::Image;
        // Read raw file bytes directly — avoids expensive decode→re-encode cycle
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            qWarning() << "Failed to read image file for drop:" << path;
            return;
        }
        imageData = file.readAll();
        if (imageData.isEmpty()) {
            qWarning() << "Image file is empty:" << path;
            return;
        }
    }

    saveUndoSnapshot(tr("Set Background"));

    // Helper lambda to apply the background to a single Slide object
    auto applyBackground = [&](Slide& slide) {
        slide.setBackgroundType(bgType);
        if (bgType == Slide::Image) {
            slide.setBackgroundImagePath(path);
            slide.setBackgroundImageData(imageData);
        } else {
            slide.setBackgroundVideoPath(path);
            slide.setVideoLoop(true);
        }
        slide.setHasExplicitBackground(true);   // not the one of the slide before
    };

    if (!applyToGroup) {
        // Single slide: apply background
        SlidePosition pos = presentation->positionForFlatIndex(flatIndex);
        if (!pos.isValid()) return;

        PresentationItem* item = presentation->itemAt(pos.itemIndex);
        if (!item) return;

        if (qobject_cast<SongItem*>(item) || qobject_cast<ScriptureItem*>(item)) {
            // For SongItem/ScriptureItem, use per-slide style override
            // (same pattern as onApplyThemeToSlide)
            Slide slide = m_presentationModel->getSlide(flatIndex);
            applyBackground(slide);
            item->setSlideStyleOverride(pos.slideInItem, SlideStyle::fromSlide(slide));
        } else {
            // For SlideGroupItem/CustomSlideItem, update the slide directly
            Slide slide = m_presentationModel->getSlide(flatIndex);
            applyBackground(slide);
            m_presentationModel->updateSlide(flatIndex, slide);
        }

        // Invalidate delegate cache for this slide
        m_slideDelegate->invalidateCacheFor(flatIndex);
        QModelIndex srcIdx = m_presentationModel->index(flatIndex, 0);
        emit m_presentationModel->dataChanged(srcIdx, srcIdx);

        qDebug() << "Applied" << mediaType << "background to slide" << flatIndex;
    } else {
        // Whole group: apply to every slide in the item
        SlidePosition pos = presentation->positionForFlatIndex(flatIndex);
        if (!pos.isValid()) return;

        PresentationItem* item = presentation->itemAt(pos.itemIndex);
        if (!item) return;

        if (auto* groupItem = qobject_cast<SlideGroupItem*>(item)) {
            // For SlideGroupItem, apply directly to each slide
            QList<Slide> slides = groupItem->slides();
            for (int i = 0; i < slides.count(); ++i) {
                Slide& slide = slides[i];
                applyBackground(slide);
                groupItem->updateSlide(i, slide);
            }
            groupItem->invalidateSlideCache();
        } else {
            // For SongItem/ScriptureItem, update the item style so regenerated slides get the background
            Slide slide = m_presentationModel->getSlide(flatIndex);
            applyBackground(slide);
            item->setItemStyle(SlideStyle::fromSlide(slide));
        }

        // Invalidate caches and emit dataChanged for all slides in the item
        int itemStart = presentation->flatIndexForPosition(pos.itemIndex, 0);
        int itemEnd = itemStart + item->slideCount() - 1;
        for (int i = itemStart; i <= itemEnd; ++i) {
            m_slideDelegate->invalidateCacheFor(i);
        }
        QModelIndex startIdx = m_presentationModel->index(itemStart, 0);
        QModelIndex endIdx = m_presentationModel->index(itemEnd, 0);
        emit m_presentationModel->dataChanged(startIdx, endIdx);

        qDebug() << "Applied" << mediaType << "background to group" << item->displayName()
                 << "(" << item->slideCount() << "slides)";
    }

    markDirty();
}

void ControlWindow::onManageThemes()
{
    // Open the theme selector dialog in management mode
    // User can create, edit, duplicate, and delete custom themes
    ThemeSelectorDialog dialog(m_themeManager, m_settingsManager, this);
    dialog.setWindowTitle(tr("Manage Themes"));
    dialog.exec();

    // Scripture can have a theme from the settings. If that one was edited,
    // apply it now and not at some later unrelated change.
    m_liveSource = {};
    refreshLive();
}

void ControlWindow::setupShortcuts()
{
    // Navigation shortcuts - arrows, page up/down, space
    // Right Arrow, Page Down, Space = Next slide
    new QShortcut(QKeySequence(Qt::Key_Right), this, SLOT(onNextSlide()));
    new QShortcut(QKeySequence(Qt::Key_PageDown), this, SLOT(onNextSlide()));
    new QShortcut(QKeySequence(Qt::Key_Space), this, SLOT(onNextSlide()));

    // Left Arrow, Page Up = Previous slide
    new QShortcut(QKeySequence(Qt::Key_Left), this, SLOT(onPrevSlide()));
    new QShortcut(QKeySequence(Qt::Key_PageUp), this, SLOT(onPrevSlide()));

    // Home = First slide, End = Last slide
    new QShortcut(QKeySequence(Qt::Key_Home), this, SLOT(gotoFirstSlide()));
    new QShortcut(QKeySequence(Qt::Key_End), this, SLOT(gotoLastSlide()));

    // G = Go to slide (prompt for number)
    new QShortcut(QKeySequence(Qt::Key_G), this, SLOT(promptGotoSlide()));

    // Display control shortcuts
    // B = Black screen (clear output)
    new QShortcut(QKeySequence(Qt::Key_B), this, SLOT(blackScreen()));

    // W = White screen
    new QShortcut(QKeySequence(Qt::Key_W), this, SLOT(whiteScreen()));

    // T = Clear text (keep background)
    new QShortcut(QKeySequence(Qt::Key_T), this, SLOT(clearText()));

    // R = Clear background (keep text)
    new QShortcut(QKeySequence(Qt::Key_R), this, SLOT(clearBackground()));

    // Escape = Clear output
    new QShortcut(QKeySequence(Qt::Key_Escape), this, SLOT(clearScreen()));

    // O = Toggle output display visibility
    new QShortcut(QKeySequence(Qt::Key_O), this, SLOT(toggleOutputDisplay()));

    // F = Toggle output fullscreen
    new QShortcut(QKeySequence(Qt::Key_F), this, SLOT(toggleOutputFullscreen()));

    // C = Toggle confidence monitor
    new QShortcut(QKeySequence(Qt::Key_C), this, SLOT(toggleConfidenceMonitor()));

    // N = Toggle NDI output
    new QShortcut(QKeySequence(Qt::Key_N), this, SLOT(toggleNdiOutput()));

    // P = Pause/Resume auto-advance timer
    new QShortcut(QKeySequence(Qt::Key_P), this, SLOT(toggleAutoAdvancePause()));

    // Slide management shortcuts
    // Ctrl+Up = Move slide up
    new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Up), this, SLOT(onMoveSlideUp()));

    // Ctrl+Down = Move slide down
    new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Down), this, SLOT(onMoveSlideDown()));

    // Number keys 1-9 for quick navigation to slides 1-9
    for (int i = 1; i <= 9; i++) {
        QShortcut* shortcut = new QShortcut(QKeySequence(Qt::Key_0 + i), this);
        connect(shortcut, &QShortcut::activated, this, [this, i]() {
            gotoSlide(i - 1);  // Convert to 0-indexed
        });
    }
}

void ControlWindow::gotoFirstSlide()
{
    goLive(0);
}

void ControlWindow::gotoLastSlide()
{
    goLive(m_presentationModel->rowCount() - 1);
}

void ControlWindow::gotoSlide(int index)
{
    goLive(index);
}

void ControlWindow::promptGotoSlide()
{
    if (!m_hasPresentation) return;
    int slideCount = m_presentationModel->rowCount();
    if (slideCount == 0) {
        return;
    }

    bool ok;
    int slideNumber = QInputDialog::getInt(
        this,
        tr("Go to Slide"),
        tr("Enter slide number (1-%1):").arg(slideCount),
        m_presentationModel->currentSlideIndex() + 1,  // Default to current slide (1-indexed)
        1,         // Minimum
        slideCount, // Maximum
        1,         // Step
        &ok
    );

    if (ok) {
        gotoSlide(slideNumber - 1);  // Convert to 0-indexed
    }
}

Slide ControlWindow::liveSlide() const
{
    if (m_isWhiteout) {
        return Slide(QString(), QColor("#ffffff"), QColor("#000000"));
    }

    Slide slide = m_liveSlide;

    if (m_isTextCleared) {
        // Text can be in any of three places: plain, rich (red-letter
        // scripture) and zones (template slides)
        slide.setText(QString());
        slide.setRichText(QString());
        slide.setTextZones({});
        // The box and band only exist to make the text readable
        slide.setTextContainerEnabled(false);
        slide.setTextBandEnabled(false);
    } else if (m_isBackgroundCleared) {
        // Pick the background that keeps the text readable:
        // light text → black, dark text → white.
        // Relative luminance formula (ITU-R BT.709)
        const QColor textColor = slide.textColor();
        const double luminance = 0.2126 * textColor.redF()
                               + 0.7152 * textColor.greenF()
                               + 0.0722 * textColor.blueF();
        slide.setBackgroundType(Slide::SolidColor);
        slide.setBackgroundColor(luminance > 0.5 ? QColor("#000000") : QColor("#ffffff"));
        // Legibility effects that depend on the original background
        slide.setOverlayEnabled(false);
        slide.setOverlayBlur(0);
        slide.setTextContainerEnabled(false);
        slide.setTextBandEnabled(false);
    }
    return slide;
}

void ControlWindow::toggleScreenOverride(bool& override)
{
    if (!m_hasPresentation) return;

    // Pressed again: restore the slide (this also resets the flags and buttons)
    if (override) {
        showLive();
        return;
    }

    // Clearing the text or background of nothing would show nothing
    const bool hasSlides = m_presentationModel->presentation()->slideCount() > 0;
    if (!hasSlides && (&override == &m_isTextCleared || &override == &m_isBackgroundCleared)) {
        m_livePreviewPanel->setClearTextActive(false);
        m_livePreviewPanel->setClearBgActive(false);
        return;
    }

    // Only one can be active at a time
    const bool wasBlackout = m_isBlackout;
    m_isBlackout = false;
    m_isWhiteout = false;
    m_isTextCleared = false;
    m_isBackgroundCleared = false;
    override = true;

    m_livePreviewPanel->setBlackoutActive(m_isBlackout);
    m_livePreviewPanel->setWhiteoutActive(m_isWhiteout);
    m_livePreviewPanel->setClearTextActive(m_isTextCleared);
    m_livePreviewPanel->setClearBgActive(m_isBackgroundCleared);

    if (m_isBlackout) {
        onClearOutput();
        return;
    }

    // Auto-advance would bring the slide back by itself
    m_autoAdvanceTimer->stop();

    sendToOutputs(liveOutputMessage());

    // A blackout also blanks the confidence monitor; the others don't
    if (wasBlackout && hasSlides) {
        m_lastConfidenceMessage = {};
        sendToConfidence();
    }

    m_livePreviewPanel->setOutputSlide(liveSlide());
}

void ControlWindow::blackScreen()
{
    toggleScreenOverride(m_isBlackout);
}

void ControlWindow::clearScreen()
{
    // Escape is pressed in a hurry, maybe twice, so it only ever turns the
    // screen black and never brings the slide back
    if (!m_hasPresentation)
        onClearOutput();
    else if (!m_isBlackout)
        blackScreen();
}

void ControlWindow::whiteScreen()
{
    toggleScreenOverride(m_isWhiteout);
}

void ControlWindow::clearText()
{
    toggleScreenOverride(m_isTextCleared);
}

void ControlWindow::clearBackground()
{
    toggleScreenOverride(m_isBackgroundCleared);
}

void ControlWindow::toggleOutputDisplay()
{
    // Toggle output display visibility
    // Send toggle visibility command to any connected output clients
    QJsonObject message;
    message["type"] = "toggleVisibility";

    // Check if we have any output clients connected
    // If the message isn't sent to anyone, launch the output display
    if (!m_ipcServer->sendToClientType("output", message)) {
        // No output clients connected, launch one
        m_processManager->launchOutput();
    } else {
        // Client received the toggle, flip our visibility tracking
        m_outputVisible = !m_outputVisible;
        updatePreviewStates();
        updateAutoAdvanceForAudience();
    }
}

void ControlWindow::toggleNdiOutput()
{
    // NDI has no window to toggle — if running, terminate it; if not, launch it
    if (m_ipcServer->hasClientType("ndi")) {
        // NDI client is connected — ask it to quit gracefully via ProcessManager
        m_processManager->quitByType("ndi");
        // State will update when client disconnects via updatePreviewStates()
    } else {
        // No NDI client connected — launch one
        m_processManager->launchNdi();
    }
}

void ControlWindow::toggleOutputFullscreen()
{
    // Send fullscreen toggle command to output display
    QJsonObject message;
    message["type"] = "toggleFullscreen";
    m_ipcServer->sendToClientType("output", message);
}

void ControlWindow::toggleConfidenceMonitor()
{
    // Toggle confidence monitor visibility
    // Send toggle visibility command to any connected confidence clients
    QJsonObject message;
    message["type"] = "toggleVisibility";

    // Check if we have any confidence clients connected
    // If the message isn't sent to anyone, launch the confidence monitor
    if (!m_ipcServer->sendToClientType("confidence", message)) {
        // No confidence clients connected, launch one
        m_processManager->launchConfidence();
    } else {
        // Client received the toggle, flip our visibility tracking
        m_confidenceVisible = !m_confidenceVisible;
        updatePreviewStates();
    }
}

void ControlWindow::toggleMediaDrawer()
{
    m_mediaDrawer->setExpanded(!m_mediaDrawer->isExpanded());
}

void ControlWindow::showKeyboardShortcuts()
{
    QString shortcuts = R"(
<h2>Keyboard Shortcuts</h2>

<h3>Navigation</h3>
<p>These change what is on screen, whatever you are looking at. Clicking a slide does too.
Clicking the playlist, right-clicking a slide, adding and editing don't.</p>
<table>
<tr><td><b>Right Arrow / Page Down / Space</b></td><td>Next slide</td></tr>
<tr><td><b>Left Arrow / Page Up</b></td><td>Previous slide</td></tr>
<tr><td><b>Home</b></td><td>First slide</td></tr>
<tr><td><b>End</b></td><td>Last slide</td></tr>
<tr><td><b>1-9</b></td><td>Go to slide 1-9</td></tr>
<tr><td><b>G</b></td><td>Go to slide (prompt for number)</td></tr>
</table>

<h3>Display Control</h3>
<table>
<tr><td><b>B</b></td><td>Toggle black screen</td></tr>
<tr><td><b>W</b></td><td>Toggle white screen</td></tr>
<tr><td><b>T</b></td><td>Clear text (keep background)</td></tr>
<tr><td><b>R</b></td><td>Clear background (keep text)</td></tr>
<tr><td><b>Escape</b></td><td>Black screen (pressing it again keeps it black)</td></tr>
<tr><td><b>O</b></td><td>Go live / turn the output off</td></tr>
<tr><td><b>F</b></td><td>Toggle output fullscreen</td></tr>
<tr><td><b>C</b></td><td>Toggle confidence monitor</td></tr>
<tr><td><b>N</b></td><td>Toggle NDI output</td></tr>
</table>

<h3>Slide Management</h3>
<table>
<tr><td><b>Ctrl+Shift+N</b></td><td>New slide</td></tr>
<tr><td><b>Ctrl+E</b></td><td>Edit selected slide</td></tr>
<tr><td><b>Delete</b></td><td>Delete selected slide</td></tr>
<tr><td><b>Ctrl+Up</b></td><td>Move the playlist item up</td></tr>
<tr><td><b>Ctrl+Down</b></td><td>Move the playlist item down</td></tr>
<tr><td><b>Ctrl+G</b></td><td>Add a slide group</td></tr>
</table>

<h3>File</h3>
<table>
<tr><td><b>Ctrl+N</b></td><td>New presentation</td></tr>
<tr><td><b>Ctrl+O</b></td><td>Open presentation</td></tr>
<tr><td><b>Ctrl+S</b></td><td>Save presentation</td></tr>
</table>

<h3>Auto-Advance</h3>
<table>
<tr><td><b>P</b></td><td>Pause/resume auto-advance timer</td></tr>
</table>

<h3>Content</h3>
<table>
<tr><td><b>Ctrl+B</b></td><td>Add scripture</td></tr>
<tr><td><b>Ctrl+L</b></td><td>Add a song (type part of the title, press Enter)</td></tr>
<tr><td><b>Ctrl+T</b></td><td>Apply theme</td></tr>
<tr><td><b>Ctrl+M</b></td><td>Toggle library drawer</td></tr>
</table>
)";

    QMessageBox msgBox(this);
    msgBox.setWindowTitle(tr("Keyboard Shortcuts"));
    msgBox.setTextFormat(Qt::RichText);
    msgBox.setText(shortcuts);
    msgBox.setIcon(QMessageBox::Information);
    msgBox.exec();
}

void ControlWindow::startMainTour()
{
    // Build the tour steps, spotlighting each major area of the editing UI
    QList<TourOverlay::Step> steps;

    steps.append({
        m_insertToolBar,
        tr("Insert Toolbar"),
        tr("Add songs, scripture and slides to your presentation here. The menu of Add Slide also has slide groups and the import from PowerPoint.")
    });

    steps.append({
        m_slideListView,
        tr("Playlist"),
        tr("Items you add — songs, scripture passages, and slide groups — appear in this list. Click an item to view its slides, drag it to change the order, or right-click it for more. Clicking doesn't change what is on screen, so you can look ahead and prepare at any time.")
    });

    steps.append({
        m_slideGridView,
        tr("Slide Grid"),
        tr("Individual slides for the selected item appear here as thumbnails. Click any slide to send it live to your output display instantly. To edit a slide without showing it, right-click it.")
    });

    steps.append({
        m_livePreviewPanel->outputPreviewWidget(),
        tr("Live Preview"),
        tr("On top is what your output screen shows. It has a red border while the congregation can see it. Below it is the slide that comes next.")
    });

    steps.append({
        m_goLiveButton,
        tr("Go Live"),
        tr("Click here to show the output on the congregation's screen, and again to turn it off. Whatever is red in Clarity is what they can see.")
    });

    steps.append({
        m_livePreviewPanel->screenControls(),
        tr("Screen Controls"),
        tr("Black instantly blanks the screen — handy between items. Click it again to bring the slide back. More has a white screen and can hide just the text or just the background.")
    });

    steps.append({
        m_insertToolBar->widgetForAction(m_settingsAction),
        tr("Settings"),
        tr("Click the gear icon to open Settings, where you can configure your output display, Bible translations, remote control, and more. Open Settings now to continue the tour there!")
    });

    auto* tour = new TourOverlay(this, steps);
    connect(tour, &TourOverlay::completed, this, [this]() {
        m_settingsManager->setHasCompletedMainTour(true);
    });
    connect(tour, &TourOverlay::skipped, this, [this]() {
        m_settingsManager->setHasCompletedMainTour(true);
    });
    tour->start();
}

void ControlWindow::showAbout()
{
    QString about = tr(
        "<h2>Clarity</h2>"
        "<p>Version %1</p>"
        "<p>Church presentation software — worship lyrics, scripture, "
        "and media display for small churches.</p>"
        "<hr>"
        "<p>Copyright &copy; 2026 Troy Dontigney</p>"
        "<p>Licensed under the "
        "<a href=\"https://www.gnu.org/licenses/gpl-3.0.en.html\">"
        "GNU General Public License v3.0</a></p>"
        "<hr>"
        "<p><small>Built with Qt %2</small></p>"
    ).arg(CLARITY_VERSION, QT_VERSION_STR);

    QMessageBox msgBox(this);
    msgBox.setWindowTitle(tr("About Clarity"));
    msgBox.setTextFormat(Qt::RichText);
    msgBox.setText(about);
    msgBox.setIcon(QMessageBox::Information);
    msgBox.exec();
}

void ControlWindow::onCheckForUpdates(bool silent)
{
    auto* checker = new UpdateChecker(this);

    connect(checker, &UpdateChecker::updateAvailable, this,
            [this, checker](const QString& ver, const QUrl& url) {
        checker->deleteLater();
        QMessageBox msgBox(this);
        msgBox.setWindowTitle(tr("Update Available"));
        msgBox.setTextFormat(Qt::RichText);
        msgBox.setText(tr("<b>Clarity %1 is available.</b><p>You have %2.</p>")
                           .arg(ver, CLARITY_VERSION));
        msgBox.setIcon(QMessageBox::Information);
        auto* openBtn = msgBox.addButton(tr("Open Download Page"), QMessageBox::AcceptRole);
        msgBox.addButton(tr("Later"), QMessageBox::RejectRole);
        msgBox.exec();
        if (msgBox.clickedButton() == openBtn)
            QDesktopServices::openUrl(url);
    });

    connect(checker, &UpdateChecker::upToDate, this, [this, checker, silent]() {
        checker->deleteLater();
        if (!silent)
            QMessageBox::information(this, tr("No Updates"), tr("Clarity is up to date."));
    });

    connect(checker, &UpdateChecker::checkFailed, this, [this, checker, silent](const QString& err) {
        checker->deleteLater();
        if (!silent)
            QMessageBox::warning(this, tr("Update Check Failed"),
                                 tr("Could not check for updates:\n%1").arg(err));
    });

    checker->check(m_settingsManager->includeBetaUpdates());
}

void ControlWindow::onRemoteNavigation(const QString& action)
{
    qDebug() << "Remote navigation requested:" << action;

    if (action == "next") {
        onNextSlide();
    } else if (action == "prev") {
        onPrevSlide();
    } else if (action == "first") {
        gotoFirstSlide();
    } else if (action == "last") {
        gotoLastSlide();
    } else if (action == "clear") {
        clearScreen();
    } else if (action == "black") {
        blackScreen();
    } else if (action == "white") {
        whiteScreen();
    } else if (action == "cleartext") {
        clearText();
    } else if (action == "clearbg") {
        clearBackground();
    } else if (action.startsWith("goto:")) {
        bool ok;
        int index = action.mid(5).toInt(&ok);
        if (ok) {
            gotoSlide(index);
        }
    }
}

void ControlWindow::startRemoteServer()
{
    if (m_remoteServer->start()) {
        m_remoteStatusLabel->setText(tr("Remote: %1").arg(m_remoteServer->serverUrl()));
    } else {
        // Most likely another program has the port
        m_remoteStatusLabel->setText(tr("Remote: port %1 can't be used. Choose another one in the settings.")
                                         .arg(m_remoteServer->port()));
    }
}

void ControlWindow::updateRemoteServer()
{
    if (!m_remoteServer->isRunning()) {
        return;
    }

    Presentation* pres = m_presentationModel->presentation();
    if (!pres) {
        return;
    }

    int currentIndex = pres->currentSlideIndex();
    int totalSlides = pres->slideCount();

    // Template slides, such as scripture with its reference, have zones of text
    const auto textOf = [](const Slide& slide) {
        if (slide.slideTemplate() == SlideTemplate::Blank)
            return slide.text();
        QStringList texts;
        for (const TextZone& zone : slide.textZones())
            texts << zone.text;
        texts.removeAll(QString());
        return texts.join('\n');
    };
    QString currentText;
    QString nextText;

    if (currentIndex >= 0 && currentIndex < totalSlides) {
        currentText = textOf(pres->getSlide(currentIndex));
    }

    if (currentIndex + 1 < totalSlides) {
        nextText = textOf(pres->getSlide(currentIndex + 1));
    }

    m_remoteServer->broadcastSlideUpdate(currentIndex, totalSlides, currentText, nextText);

    // Update connection status
    bool outputConnected = m_ipcServer->hasClientType("output");
    bool confidenceConnected = m_ipcServer->hasClientType("confidence");
    m_remoteServer->broadcastStatus(outputConnected, confidenceConnected);
}

bool ControlWindow::eventFilter(QObject* watched, QEvent* event)
{
    // Clickers send Page Up and Page Down. A dialog takes all keys, so without
    // this the clicker would be dead while someone edits a slide.
    if (event->type() == QEvent::KeyPress && m_hasPresentation && QApplication::activeModalWidget()) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->modifiers() == Qt::NoModifier
            && (key->key() == Qt::Key_PageDown || key->key() == Qt::Key_PageUp)) {
            key->key() == Qt::Key_PageDown ? onNextSlide() : onPrevSlide();
            return true;
        }
    }

    // Handle click on remote status label to show QR code
    if (watched == m_remoteStatusLabel && event->type() == QEvent::MouseButtonRelease) {
        QMouseEvent* mouseEvent = static_cast<QMouseEvent*>(event);
        if (mouseEvent->button() == Qt::LeftButton && m_remoteServer->isRunning()) {
            showQrCode();
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void ControlWindow::showQrCode()
{
    if (!m_remoteServer->isRunning()) {
        return;
    }

    // Create a dialog to show the QR code
    QDialog* dialog = new QDialog(this);
    dialog->setWindowTitle(tr("Remote Control QR Code"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    QVBoxLayout* layout = new QVBoxLayout(dialog);
    layout->setSpacing(16);
    layout->setContentsMargins(24, 24, 24, 24);

    // Title
    QLabel* titleLabel = new QLabel(tr("Scan to connect"), dialog);
    titleLabel->setAlignment(Qt::AlignCenter);
    QFont titleFont = titleLabel->font();
    titleFont.setPointSize(14);
    titleFont.setBold(true);
    titleLabel->setFont(titleFont);
    layout->addWidget(titleLabel);

    // QR Code image
    QImage qrImage = m_remoteServer->qrCode(6, 4);
    QLabel* qrLabel = new QLabel(dialog);
    qrLabel->setPixmap(QPixmap::fromImage(qrImage));
    qrLabel->setAlignment(Qt::AlignCenter);
    layout->addWidget(qrLabel);

    // URL text (selectable)
    QString url = m_remoteServer->serverUrl();
    QLabel* urlLabel = new QLabel(url, dialog);
    urlLabel->setAlignment(Qt::AlignCenter);
    urlLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    urlLabel->setCursor(Qt::IBeamCursor);
    QFont urlFont = urlLabel->font();
    urlFont.setPointSize(12);
    urlLabel->setFont(urlFont);
    layout->addWidget(urlLabel);

    // For people who type the address instead of scanning the code
    if (m_remoteServer->pinEnabled()) {
        QLabel* pinLabel = new QLabel(tr("PIN: %1").arg(m_settingsManager->remoteControlPin()), dialog);
        pinLabel->setAlignment(Qt::AlignCenter);
        pinLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        pinLabel->setFont(titleFont);
        layout->addWidget(pinLabel);
    }

    // Instructions
    QLabel* instructionsLabel = new QLabel(
        tr("Open this URL on your phone or tablet to control\n"
           "the presentation remotely from the same network."),
        dialog);
    instructionsLabel->setAlignment(Qt::AlignCenter);
    instructionsLabel->setStyleSheet(AppStyle::labelStyle(AppStyle::mutedTextColor()));
    layout->addWidget(instructionsLabel);

    // Close button
    QPushButton* closeButton = new QPushButton(tr("Close"), dialog);
    connect(closeButton, &QPushButton::clicked, dialog, &QDialog::accept);
    layout->addWidget(closeButton);

    dialog->setFixedSize(dialog->sizeHint());
    dialog->exec();
}

} // namespace Clarity
