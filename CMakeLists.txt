cmake_minimum_required(VERSION 3.16)

# ---- Version: single source of truth ----
# The full version string is authored in exactly one place: the VERSION file at
# the repository root. The app binary (via Version.h.in), the installer (via
# installer/clarity.iss) and the website (via tools/sync_version.ps1) all derive
# from it. Never hardcode a version anywhere else — see "Releasing" in README.md.
set(CLARITY_VERSION_FILE "${CMAKE_CURRENT_LIST_DIR}/VERSION")
if(NOT EXISTS "${CLARITY_VERSION_FILE}")
    message(FATAL_ERROR "Missing version file: ${CLARITY_VERSION_FILE}")
endif()
file(READ "${CLARITY_VERSION_FILE}" CLARITY_VERSION_FULL)
string(STRIP "${CLARITY_VERSION_FULL}" CLARITY_VERSION_FULL)
if(NOT CLARITY_VERSION_FULL MATCHES "^([0-9]+\\.[0-9]+\\.[0-9]+)(.*)$")
    message(FATAL_ERROR
        "VERSION must start with MAJOR.MINOR.PATCH, got '${CLARITY_VERSION_FULL}'")
endif()
# Capture the match groups before project() runs — it clobbers CMAKE_MATCH_*.
set(CLARITY_VERSION_BASE "${CMAKE_MATCH_1}")
set(CLARITY_VERSION_SUFFIX "${CMAKE_MATCH_2}")

project(Clarity VERSION ${CLARITY_VERSION_BASE} LANGUAGES CXX)
message(STATUS "Clarity version: ${CLARITY_VERSION_FULL}")

# Re-run CMake (and so regenerate Version.h) when the version changes.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CLARITY_VERSION_FILE}")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Find Qt6 packages. 6.10 is needed for QSortFilterProxyModel::endFilterChange().
find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Widgets Quick Network Sql Multimedia WebSockets LinguistTools OpenGL Svg)

# Generate Version.h from template — single source of truth for version info.
# The template lives in src/Core/Version.h.in; the generated header goes into
# the build tree so it never pollutes the source directory.
configure_file(
    ${CMAKE_SOURCE_DIR}/src/Core/Version.h.in
    ${CMAKE_BINARY_DIR}/generated/Core/Version.h
    @ONLY
)

# Core library (shared between all modes)
add_library(ClarityCore STATIC
    src/Core/Slide.h
    src/Core/Slide.cpp
    src/Core/PictureJson.h
    src/Core/PictureJson.cpp
    src/Core/Presentation.h
    src/Core/Presentation.cpp
    src/Core/PresentationItem.h
    src/Core/PresentationItem.cpp
    src/Core/CustomSlideItem.h
    src/Core/CustomSlideItem.cpp
    src/Core/SlideGroupItem.h
    src/Core/SlideGroupItem.cpp
    src/Core/SongItem.h
    src/Core/SongItem.cpp
    src/Core/ScriptureItem.h
    src/Core/ScriptureItem.cpp
    src/Core/PresentationModel.h
    src/Core/PresentationModel.cpp
    src/Core/ItemListModel.h
    src/Core/ItemListModel.cpp
    src/Core/SlideFilterProxyModel.h
    src/Core/SlideFilterProxyModel.cpp
    src/Core/IpcServer.h
    src/Core/IpcServer.cpp
    src/Core/IpcClient.h
    src/Core/IpcClient.cpp
    src/Core/SettingsManager.h
    src/Core/SettingsManager.cpp
    src/Core/UpdateChecker.h
    src/Core/UpdateChecker.cpp
    src/Core/BibleDatabase.h
    src/Core/BibleDatabase.cpp
    src/Core/JsonLibraryFile.h
    src/Core/JsonLibraryFile.cpp
    src/Core/RecoveryStore.h
    src/Core/RecoveryStore.cpp
    src/Core/DisplayWindow.h
    src/Core/DisplayWindow.cpp
    src/Core/SleepBlocker.h
    src/Core/SleepBlocker.cpp
    src/Core/Song.h
    src/Core/Song.cpp
    src/Core/SongUsageTracker.h
    src/Core/SongUsageTracker.cpp
    src/Core/SongLibrary.h
    src/Core/SongLibrary.cpp
    src/Core/Theme.h
    src/Core/Theme.cpp
    src/Core/ThemeManager.h
    src/Core/ThemeManager.cpp
    src/Core/WheelEventFilter.h
    src/Core/WheelEventFilter.cpp
    src/Core/SlidePreviewRenderer.h
    src/Core/SlidePreviewRenderer.cpp
    src/Core/LogFile.h
    src/Core/LogFile.cpp
    src/Core/MediaLibrary.h
    src/Core/MediaLibrary.cpp
    src/Core/SavedVideos.h
    src/Core/SavedVideos.cpp
    src/Core/VideoThumbnailGenerator.h
    src/Core/VideoThumbnailGenerator.cpp
    src/Core/RemoteServer.h
    src/Core/RemoteServer.cpp
    src/Core/QrCode.h
    src/Core/QrCode.cpp
    src/Core/BibleImporter.h
    src/Core/BibleImporter.cpp
    src/Core/AutoAdvanceTimer.h
    src/Core/AutoAdvanceTimer.cpp
    src/Core/SlideGroupLibrary.h
    src/Core/SlideGroupLibrary.cpp
    src/Core/SlideBookmark.h
    src/Core/SlideBookmark.cpp
    src/Core/UndoManager.h
    src/Core/UndoManager.cpp
    src/Core/VerseReferences.h
    src/Core/VerseReferences.cpp
    src/Core/EsvApiClient.h
    src/Core/EsvApiClient.cpp
    src/Core/EsvScriptureItem.h
    src/Core/EsvScriptureItem.cpp
    src/Core/ApiBibleClient.h
    src/Core/ApiBibleClient.cpp
    src/Core/ApiBibleScriptureItem.h
    src/Core/ApiBibleScriptureItem.cpp
)

target_link_libraries(ClarityCore
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        Qt6::Sql
        Qt6::Multimedia
        Qt6::WebSockets
)

# Apple's power management API, used by SleepBlocker
if(APPLE)
    target_link_libraries(ClarityCore PRIVATE "-framework IOKit" "-framework CoreFoundation")
endif()

target_include_directories(ClarityCore
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}/generated
)

# Control app sources, listed once because both the app and the data-safety
# tests (tests/) compile them. They stay direct sources of the Clarity target,
# rather than a library, so qt_add_translations() keeps finding their strings.
set(CLARITY_CONTROL_SOURCES
    src/Control/ControlWindow.h
    src/Control/ControlWindow.cpp
    src/Control/ProcessManager.h
    src/Control/ProcessManager.cpp
    src/Control/SettingsDialog.h
    src/Control/SettingsDialog.cpp
    src/Control/SlideEditorDialog.h
    src/Control/SlideEditorDialog.cpp
    src/Control/SlideCanvasWidget.h
    src/Control/SlideCanvasWidget.cpp
    src/Control/GradientEditorWidget.h
    src/Control/GradientEditorWidget.cpp
    src/Control/ScriptureDialog.h
    src/Control/ScriptureDialog.cpp
    src/Control/EsvScriptureDialog.h
    src/Control/EsvScriptureDialog.cpp
    src/Control/ApiBibleScriptureDialog.h
    src/Control/ApiBibleScriptureDialog.cpp
    src/Control/ScriptureInsertDialog.h
    src/Control/ScriptureInsertDialog.cpp
    src/Control/SongLibraryDialog.h
    src/Control/SongLibraryDialog.cpp
    src/Control/SongEditorDialog.h
    src/Control/SongEditorDialog.cpp
    src/Control/ThemeEditorDialog.h
    src/Control/ThemeEditorDialog.cpp
    src/Control/ThemeSelectorDialog.h
    src/Control/ThemeSelectorDialog.cpp
    src/Control/PlaylistDelegate.h
    src/Control/PlaylistDelegate.cpp
    src/Control/SingleInstance.h
    src/Control/SingleInstance.cpp
    src/Control/SlideGridDelegate.h
    src/Control/SlideGridDelegate.cpp
    src/Control/SlideGridView.h
    src/Control/SlideGridView.cpp
    src/Control/LivePreviewWidget.h
    src/Control/LivePreviewWidget.cpp
    src/Control/LivePreviewPanel.h
    src/Control/LivePreviewPanel.cpp
    src/Control/ConfidencePreviewWidget.h
    src/Control/ConfidencePreviewWidget.cpp
    src/Control/MediaLibraryDialog.h
    src/Control/MediaLibraryDialog.cpp
    src/Control/MediaDrawer.h
    src/Control/MediaDrawer.cpp
    src/Control/StartupWidget.h
    src/Control/StartupWidget.cpp
    src/Control/BibleImportDialog.h
    src/Control/BibleImportDialog.cpp
    src/Control/BatchImportDialog.h
    src/Control/BatchImportDialog.cpp
    src/Control/CCLIReportDialog.h
    src/Control/CCLIReportDialog.cpp
    src/Control/SongSelectSearchDialog.h
    src/Control/SongSelectSearchDialog.cpp
    src/Control/AppStyle.h
    src/Control/AppStyle.cpp
    src/Control/TourOverlay.h
    src/Control/TourOverlay.cpp
)

# Main executable
add_executable(Clarity
    src/Main.cpp

    # Control app files
    src/Control/ControlMain.h
    src/Control/ControlMain.cpp
    ${CLARITY_CONTROL_SOURCES}

    # Output display files
    src/Output/OutputMain.h
    src/Output/OutputMain.cpp
    src/Output/OutputDisplay.h
    src/Output/OutputDisplay.cpp

    # Confidence monitor files
    src/Confidence/ConfidenceMain.h
    src/Confidence/ConfidenceMain.cpp
    src/Confidence/ConfidenceDisplay.h
    src/Confidence/ConfidenceDisplay.cpp

    # NDI streaming output files
    src/Ndi/NdiTypes.h
    src/Ndi/NdiSender.h
    src/Ndi/NdiSender.cpp
    src/Ndi/NdiMain.h
    src/Ndi/NdiMain.cpp

    # Resources
    resources/Resources.qrc
)

target_link_libraries(Clarity
    PRIVATE
        ClarityCore
        Qt6::Gui
        Qt6::Widgets
        Qt6::Quick
        Qt6::Network
        Qt6::Multimedia
        Qt6::OpenGL
        Qt6::Svg
)

# NDI streaming support (enabled by default, no SDK install required to build)
option(CLARITY_NDI_ENABLED "Enable NDI streaming output mode" ON)
if(CLARITY_NDI_ENABLED)
    target_compile_definitions(Clarity PRIVATE CLARITY_NDI_ENABLED)
endif()

# Platform-specific settings
if(WIN32)
    set_target_properties(Clarity PROPERTIES
        WIN32_EXECUTABLE TRUE
    )
    # Add Windows resource file for application icon
    target_sources(Clarity PRIVATE resources/app.rc)
endif()

# Translation files
set(TS_FILES
    translations/clarity_es.ts
    translations/clarity_de.ts
    translations/clarity_fr.ts
)

# Create translations directory if it doesn't exist
file(MAKE_DIRECTORY ${CMAKE_SOURCE_DIR}/translations)

# Generate .qm files from .ts files and embed them as resources
qt_add_translations(Clarity
    TS_FILES ${TS_FILES}
    QM_FILES_OUTPUT_VARIABLE QM_FILES
    LUPDATE_OPTIONS -no-obsolete
    INCLUDE_DIRECTORIES ${CMAKE_SOURCE_DIR}/src
)

# Also copy .qm files to build directory for debugging/development
set(TRANSLATIONS_DEST_DIR "$<TARGET_FILE_DIR:Clarity>/translations")
add_custom_command(TARGET Clarity POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${TRANSLATIONS_DEST_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${QM_FILES} "${TRANSLATIONS_DEST_DIR}"
    COMMENT "Copying translation files to build directory"
)

# Copy Bible database to build directory
set(BIBLE_DB_SOURCE "${CMAKE_SOURCE_DIR}/data/bible.db")
set(DATA_DEST_DIR "$<TARGET_FILE_DIR:Clarity>/data")

add_custom_command(TARGET Clarity POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${DATA_DEST_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${BIBLE_DB_SOURCE}"
        "${DATA_DEST_DIR}/bible.db"
    COMMENT "Copying Bible database to build directory"
)

# Copy sample songs library to build directory
set(SONGS_SOURCE "${CMAKE_SOURCE_DIR}/samples/songs.json")
set(CONFIG_DEST_DIR "$<TARGET_FILE_DIR:Clarity>/config/Clarity")

add_custom_command(TARGET Clarity POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CONFIG_DEST_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SONGS_SOURCE}"
        "${CONFIG_DEST_DIR}/songs.json"
    COMMENT "Copying sample songs library to build directory"
)

# Install target
install(TARGETS Clarity
    RUNTIME DESTINATION bin
)

# Install Bible database
install(FILES "${BIBLE_DB_SOURCE}"
    DESTINATION bin/data
)

# Install sample songs
install(FILES "${SONGS_SOURCE}"
    DESTINATION bin/config/Clarity
)

# Automated tests. Run with: ctest --test-dir build --output-on-failure
option(CLARITY_BUILD_TESTS "Build the automated tests" ON)
if(CLARITY_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
