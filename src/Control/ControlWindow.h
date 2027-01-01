// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/Slide.h"
#include "Core/ItemListModel.h"
#include "Core/SlideFilterProxyModel.h"
#include "Core/IpcServer.h"
#include "Core/SettingsManager.h"
#include "Core/BibleDatabase.h"
#include "Core/SongLibrary.h"
#include "Core/SongUsageTracker.h"
#include <QSet>
#include "Core/ThemeManager.h"
#include "Core/MediaLibrary.h"
#include "Core/VideoThumbnailGenerator.h"
#include "Core/SlideGroupLibrary.h"
#include "Core/RemoteServer.h"
#include "Core/AutoAdvanceTimer.h"
#include "Core/UndoManager.h"
#include "Core/EsvApiClient.h"
#include "Core/ApiBibleClient.h"
#include "Core/UpdateChecker.h"
#include "Core/RecoveryStore.h"
#include "ProcessManager.h"
#include "PlaylistDelegate.h"
#include "SlideGridDelegate.h"
#include "SlideGridView.h"
#include "LivePreviewPanel.h"
#include "MediaDrawer.h"
#include "StartupWidget.h"
#include <QMainWindow>
#include <QListView>
#include <QSplitter>
#include <QStackedWidget>
#include <QPushButton>
#include <QSlider>
#include <QLabel>
#include <QShortcut>
#include <QToolBar>
#include <QToolButton>
#include <QMap>
#include <QTimer>

namespace Clarity {

class SongItem;

/**
 * @brief Main control window for Clarity
 *
 * Provides UI for:
 * - Slide list display
 * - Navigation (prev/next)
 * - Process management (launching output/confidence displays)
 */
class ControlWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit ControlWindow(QWidget* parent = nullptr);
    ~ControlWindow();

public slots:
    /**
     * @brief Report library problems and offer to restore work lost in a crash
     *
     * Call once, after the window is shown. Kept out of the constructor
     * because it opens message boxes, which need a window to belong to.
     */
    void runStartupChecks();

    /**
     * @brief Come to the front and open a presentation that was double-clicked
     *
     * Asks first if that would replace what is on screen, and waits while a
     * dialog is open.
     * @param filePath Empty to only come to the front
     */
    void openFromOutside(const QString& filePath);

protected:
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    // File operations
    void newPresentation();
    void openPresentation();
    void savePresentation();
    void saveAsPresentation();
    void autosaveForRecovery();

    // Navigation and control
    void onPrevSlide();
    void onNextSlide();
    void onClearOutput();
    void onSlideClicked(const QModelIndex& index);
    void onSlideDoubleClicked(const QModelIndex& index);
    void onItemClicked(const QModelIndex& index);
    void onItemDoubleClicked(const QModelIndex& index);
    void onSettings();
    void onPresentationModified();

    // Slide editing
    void onAddSlide();
    void onEditSlide();
    void onEditSong();
    void onApplySongFormat();
    void onDeleteSlide();
    void onPlaylistContextMenu(const QPoint& pos);
    void onRemoveItem();   ///< The whole item being viewed
    void onMoveSlideUp();
    void onMoveSlideDown();
    void onSlideContextMenu(const QPoint& pos);

    // Section operations (songs)
    void onDuplicateSection();
    void onDeleteSection();

    // Content insertion
    void onInsertScripture();
    void onPurgeEsvCache();
    /// Updates the number of ESV verses in the presentation, for the limit of 500
    void countEsvVerses();
    void onInsertSong();
    void onInsertSlideGroup();
    void onInsertSlideGroupFromLibrary(int groupId);
    void onImportPowerPoint();
    void onImportSlideImages();
    void onSaveCurrentGroupToLibrary();
    void onAddSlideToGroup();
    void onDuplicateSlideInGroup();
    void onUpdateLibraryGroup();

    // Navigation shortcuts
    void gotoFirstSlide();
    void gotoLastSlide();
    void gotoSlide(int index);
    void promptGotoSlide();
    void backToLive();

    // Display control shortcuts
    void blackScreen();
    void clearScreen();
    void whiteScreen();
    void clearText();
    void clearBackground();
    void toggleOutputDisplay();
    void toggleOutputFullscreen();
    void toggleConfidenceMonitor();
    void toggleNdiOutput();

    // View
    void toggleMediaDrawer();

    // Help
    void showKeyboardShortcuts();
    void showAbout();
    void startMainTour();
    void onCheckForUpdates(bool silent = false);

    // Media drag-and-drop
    void onMediaDroppedOnSlide(const QModelIndex& proxyIndex, const QString& path,
                               const QString& mediaType, bool applyToGroup);

    // Theme operations
    void onApplyTheme();
    void onApplyThemeToSlide();
    void onApplyThemeToGroup();
    void onCloneFormatToGroup();
    void onManageThemes();

    // Timer controls
    void onStartTimer();
    void onPauseTimer();
    void onResetTimer();

    // Auto-advance
    void onAutoAdvanceExpired();
    void toggleAutoAdvancePause();
    void toggleAutoAdvanceEnabled();
    void onSetSlideAutoAdvance();
    void onSetGroupAutoAdvance();

    // Remote control
    void onRemoteNavigation(const QString& action);
    void updateRemoteServer();
    void startRemoteServer();
    void showQrCode();

    // Undo/redo
    void onUndo();
    void onRedo();
    void saveUndoSnapshot(const QString& description);

    // IPC handlers
    void onClientConnected(QLocalSocket* client);
    void onClientDisconnected(QLocalSocket* client);
    void onMessageReceived(QLocalSocket* client, const QJsonObject& message);

    // Display failures
    void onDisplayLost(const QString& clientType);
    void onDisplayLaunchFailed(const QString& clientType);
    void sendScreenSettings();

private:
    void setupUI();
    void setupShortcuts();
    void addSlideWithTemplate(SlideTemplate tmpl); ///< Open editor pre-loaded with template, then insert
    void initializeBibleDatabase();
    void updateUI();

    // What is on screen. The first two are the only ways to change it.
    void goLive(int index);                ///< Show this slide, because the operator asked for it
    void refreshLive();                    ///< After any change: update the displays if it concerns the live slide
    void showLive();                       ///< Send the current slide everywhere and end any blackout
    void rememberLiveSlide();
    void sendToOutputs(const QJsonObject& message);
    void sendToConfidence();               ///< Only if something changed
    QJsonObject appearance(const Slide& slide) const;   ///< What can be seen of it, for comparison
    int autoAdvanceDuration() const;       ///< Of the live slide, in seconds

    // What the operator is looking at
    void showItem(int itemIndex);          ///< In the grid, not on screen
    int newItemIndex() const;              ///< Where to insert
    int textSizeForNewItem() const;
    /// With smaller text if it wouldn't fit on the slides otherwise
    /// Uses smaller text if the slides don't fit, unless the user chose the size
    static void setNewItemStyle(PresentationItem* item, SlideStyle style, int standardSize = DEFAULT_FONT_SIZE);
    SongItem* viewedSong() const;   ///< nullptr if it is something else
    void updateSongActions();
    static constexpr int SMALLEST_FITTED_SIZE = 48;   ///< The only size in older versions

    void sendCurrentStateTo(const QString& clientType);
    void updateNextPreview();
    bool explainAutomaticSlide(int flatIndex);   ///< True (and tells the user) if it can't be changed
    QString liveWarning(int flatIndex) const;    ///< Empty unless deleting this removes the live slide
    QString deleteQuestion(int flatIndex) const; ///< Names exactly what deleting this slide removes
    Slide liveSlide() const;               ///< What the audience should see now, unless blacked out
    QJsonObject liveOutputMessage() const; ///< liveSlide(), to be shown without a transition
    QJsonObject outputMessage(const Slide& currentSlide) const;
    QJsonObject confidenceMessageForCurrentSlide() const;
    /// Turn a screen override on or off; @p override is its m_is... flag below
    void toggleScreenOverride(bool& override);
    void onScreenStatus(const QJsonObject& status);
    void showDisplayAlert(const QString& clientType, const QString& text, int hideAfterMs = 0);
    void clearDisplayAlert(const QString& clientType);
    static QString displayName(const QString& clientType);
    void updateWindowTitle();
    bool promptSaveIfDirty();
    bool writePresentation(const QString& filePath);  ///< Save to filePath and make it the current file
    /// Every .cly goes through here. Finds its videos and asks about missing songs.
    Presentation* loadPresentation(QJsonObject json, const QString& filePath);
    void applyRedLetterColor();
    bool usesVideo(const QString& path) const;
    void offerMissingSongs(Presentation* presentation);
    void reportMissingContent(Presentation* presentation, const QStringList& missingVideos);
    void showLoadedPresentation(Presentation* presentation, const QString& filePath);
    void reportStorageProblems();
    void offerCrashRecovery();
    void markDirty();
    void markClean();
    void updatePreviewStates();
    void updateGoLiveButton();
    void applySlidePreviewWidth(int width);
    void startAutoAdvanceForCurrentSlide();
    int groupAutoAdvance(int flatIndex) const;   ///< Of the item the slide is in; 0 if none
    void updateAutoAdvanceForAudience();   ///< After a display appeared or went away
    void broadcastAutoAdvanceState();
    void autoSyncCurrentGroupToLibrary();
    void restoreFromSnapshot(PresentationSnapshot snapshot);
    void showStartupScreen();
    void showEditingUI();
    void openFile(const QString& filePath);
    void openWaitingFile();   ///< Second half of openFromOutside()
    void closePresentation();
    void updateMenuStates();

    // UI components
    QToolBar* m_insertToolBar;               ///< Quick-access toolbar for common inserts
    QList<QAction*> m_insertActions;         ///< Insert actions that toggle with presentation state
    QAction* m_settingsAction;              ///< Settings toolbar action (always enabled)
    QStackedWidget* m_stackedWidget;         ///< Switches between startup and editing pages
    StartupWidget* m_startupWidget;          ///< Welcome/startup screen (page 0)
    QWidget* m_editingWidget;                ///< Editing UI container (page 1)
    QListView* m_slideListView;              ///< Left panel list view (playlist)
    SlideGridView* m_slideGridView;           ///< Center grid view for slide thumbnails
    PlaylistDelegate* m_playlistDelegate;    ///< Marks the live item
    SlideGridDelegate* m_slideDelegate;      ///< Custom delegate for grid rendering
    LivePreviewPanel* m_livePreviewPanel;    ///< Right panel live preview
    MediaDrawer* m_mediaDrawer;              ///< Bottom media library drawer
    QPushButton* m_addSlideToGroupBtn;       ///< '+' button for adding slides to a group
    QPushButton* m_goLiveButton;             ///< Turns the output on and off
    QSlider* m_previewSizeSlider;            ///< Size of the thumbnails in the grid
    QPushButton* m_backToLiveButton;         ///< Shown while looking at another item
    QSplitter* m_mainSplitter;               ///< Vertical splitter for content + drawer
    QAction* m_toggleMediaDrawerAction;      ///< View menu toggle action
    QToolButton* m_addSlideMenuButton = nullptr;
    QSplitter* m_playlistSplitter = nullptr; ///< Between the playlist and the slides
    QLabel* m_statusLabel;

    // Menu/action pointers for state management
    QAction* m_saveAction;
    QAction* m_saveAsAction;
    QAction* m_closeAction;
    QMenu* m_editMenu;
    QMenu* m_viewMenu;
    QMenu* m_themeMenu = nullptr;         ///< In the Edit menu and for right-clicked slides
    QMenu* m_autoAdvanceMenu = nullptr;   ///< The same
    QAction* m_editSlideAction = nullptr;
    QAction* m_editSongAction = nullptr;
    QAction* m_songFormatAction = nullptr;
    QAction* m_deleteSlideAction = nullptr;

    // Data
    PresentationModel* m_presentationModel;
    ItemListModel* m_itemListModel;
    SlideFilterProxyModel* m_slideFilterProxy;  ///< Filters slides by current item
    IpcServer* m_ipcServer;
    ProcessManager* m_processManager;
    SettingsManager* m_settingsManager;
    BibleDatabase* m_bibleDatabase;
    SongLibrary* m_songLibrary;
    SlideGroupLibrary* m_slideGroupLibrary;
    ThemeManager* m_themeManager;
    MediaLibrary* m_mediaLibrary;
    QString m_fileToOpen;   ///< See openFromOutside(); waiting for a dialog to close
    QJsonObject m_videoFingerprints;   ///< Of the opened file, for videos missing here
    VideoThumbnailGenerator* m_thumbnailGenerator;
    RemoteServer* m_remoteServer;
    AutoAdvanceTimer* m_autoAdvanceTimer;
    UndoManager* m_undoManager;
    EsvApiClient* m_esvApiClient;
    ApiBibleClient* m_apiBibleClient;
    QAction* m_undoAction;
    QAction* m_redoAction;
    QLabel* m_remoteStatusLabel;

    // File management
    QString m_currentFilePath;
    bool m_isDirty;
    bool m_hasPresentation = false;

    // Crash recovery
    RecoveryStore m_recoveryStore;       ///< On-disk copy of unsaved work
    QTimer* m_autosaveTimer;             ///< Runs only while there is unsaved work
    QString m_unusableBiblePath;         ///< Personal bible.db that couldn't be opened, if any

    // The live slide as the audience sees it. Not looked up again each time:
    // the presentation may be ahead of the screen (see refreshLive()).
    Slide m_liveSlide;                    ///< Including an inherited background
    QJsonObject m_liveSource;             ///< The slide itself when it was last shown
    QJsonObject m_lastAppearance;         ///< Last sent to the output
    QJsonObject m_lastConfidenceMessage;
    int m_liveAutoAdvance = 0;            ///< Duration the countdown was started with
    QTimer* m_refreshTimer = nullptr;     ///< Runs refreshLive() once after a change
    bool m_updatingUI = false;            ///< updateUI() is moving the selection, not the operator

    // Display state tracking for toggle shortcuts
    bool m_isBlackout = false;
    bool m_isWhiteout = false;
    bool m_isTextCleared = false;
    bool m_isBackgroundCleared = false;
    // Display visibility tracking for preview borders
    bool m_outputVisible = false;       ///< Whether output display is visible (not just connected)
    bool m_confidenceVisible = false;   ///< Whether confidence monitor is visible (not just connected)
    bool m_ndiVisible = false;          ///< Whether NDI output is running

    // Display failures
    QToolBar* m_alertBar = nullptr;            ///< Red bar across the top, hidden while all is well
    QLabel* m_alertLabel = nullptr;
    QMap<QString, QString> m_displayAlerts;    ///< Current alert per display type
    QSet<QString> m_restartingDisplays;        ///< Relaunched after a crash, not back yet
    QSet<QString> m_displaysWithOwnScreen;     ///< Have used a screen other than the operator's
    QSet<QString> m_displaysWithoutScreen;     ///< Running, but their screen isn't connected

    // Media drawer state
    int m_drawerExpandedHeight = 200;  ///< Remembered drawer height when expanded

    /// Whether the congregation or a livestream gets the output. The confidence
    /// monitor doesn't count: it is for the people on stage.
    bool hasAudienceOutput() const { return m_outputVisible || m_ndiVisible; }

    // Song uses for the CCLI report
    int readableSongId() const;   ///< In the library; 0 or less if the congregation sees no song
    void trackSongUsage();        ///< Runs every second
    SongUsageTracker m_songUsageTracker;

    bool m_updateCheckInitiated = false;
};

} // namespace Clarity
