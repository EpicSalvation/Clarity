# Automated tests (Qt Test, run through CTest).
find_package(Qt6 REQUIRED COMPONENTS Test)

# Song, slide group, theme and media libraries.
add_executable(LibrarySafetyTest LibrarySafetyTest.cpp TestSupport.h)
target_link_libraries(LibrarySafetyTest PRIVATE ClarityCore Qt6::Test)
add_test(NAME LibrarySafety COMMAND LibrarySafetyTest)

# The control app's sources, compiled once for all tests that drive the real
# control window (paths are listed relative to the repository root).
list(TRANSFORM CLARITY_CONTROL_SOURCES PREPEND "${CMAKE_SOURCE_DIR}/")
add_library(ClarityControlForTests STATIC ${CLARITY_CONTROL_SOURCES})
target_link_libraries(ClarityControlForTests PUBLIC
    ClarityCore Qt6::Widgets Qt6::Network Qt6::Multimedia Qt6::Svg Qt6::Test)

add_executable(ControlWindowDataSafetyTest ControlWindowDataSafetyTest.cpp TestSupport.h)
target_link_libraries(ControlWindowDataSafetyTest PRIVATE ClarityControlForTests)
target_compile_definitions(ControlWindowDataSafetyTest PRIVATE
    CLARITY_STOCK_BIBLE="${CMAKE_SOURCE_DIR}/data/bible.db")
# It installs a Bible next to itself, where other tests would find it
set_target_properties(ControlWindowDataSafetyTest PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/datasafety")
add_test(NAME ControlWindowDataSafety COMMAND ControlWindowDataSafetyTest)

# Display processes crashing, closing, failing to start.
add_executable(DisplayFailureTest DisplayFailureTest.cpp TestSupport.h)
target_link_libraries(DisplayFailureTest PRIVATE ClarityControlForTests)
add_test(NAME DisplayFailure COMMAND DisplayFailureTest)

# Blackout, whiteout, clear text and clear background, down to the pixels.
add_executable(ScreenOverrideTest ScreenOverrideTest.cpp TestSupport.h
    ${CMAKE_SOURCE_DIR}/src/Output/OutputDisplay.h
    ${CMAKE_SOURCE_DIR}/src/Output/OutputDisplay.cpp
    ${CMAKE_SOURCE_DIR}/resources/Resources.qrc)
target_link_libraries(ScreenOverrideTest PRIVATE ClarityControlForTests Qt6::Quick)
add_test(NAME ScreenOverride COMMAND ScreenOverrideTest)

# Editing and deleting slides generated from songs and scripture.
add_executable(SlideEditTest SlideEditTest.cpp TestSupport.h)
target_link_libraries(SlideEditTest PRIVATE ClarityControlForTests)
add_test(NAME SlideEdit COMMAND SlideEditTest)

# Preparing slides while others are on screen.
add_executable(PrepareTest PrepareTest.cpp TestSupport.h)
target_link_libraries(PrepareTest PRIVATE ClarityControlForTests)
target_compile_definitions(PrepareTest PRIVATE
    CLARITY_STOCK_BIBLE="${CMAKE_SOURCE_DIR}/data/bible.db")
add_test(NAME Prepare COMMAND PrepareTest)

# Opening saved services later and on other computers.
add_executable(SavedServiceTest SavedServiceTest.cpp TestSupport.h)
target_link_libraries(SavedServiceTest PRIVATE ClarityControlForTests)
target_compile_definitions(SavedServiceTest PRIVATE
    CLARITY_STOCK_BIBLE="${CMAKE_SOURCE_DIR}/data/bible.db")
add_test(NAME SavedService COMMAND SavedServiceTest)

# What counts as a use in the CCLI report.
add_executable(SongUsageTest SongUsageTest.cpp TestSupport.h)
target_link_libraries(SongUsageTest PRIVATE ClarityControlForTests)
add_test(NAME SongUsage COMMAND SongUsageTest)

# The log files.
add_executable(LogFileTest LogFileTest.cpp TestSupport.h)
target_link_libraries(LogFileTest PRIVATE ClarityCore Qt6::Test)
add_test(NAME LogFile COMMAND LogFileTest)

# Undo with many pictures.
add_executable(UndoTest UndoTest.cpp TestSupport.h)
target_link_libraries(UndoTest PRIVATE ClarityControlForTests)
add_test(NAME Undo COMMAND UndoTest)

# Double-clicking a presentation, sample songs, updates.
add_executable(FirstUseTest FirstUseTest.cpp TestSupport.h)
target_link_libraries(FirstUseTest PRIVATE ClarityControlForTests)
target_compile_definitions(FirstUseTest PRIVATE
    CLARITY_SAMPLES="${CMAKE_SOURCE_DIR}/samples/songs.json")
# It installs sample songs next to itself, where other tests would find them
set_target_properties(FirstUseTest PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/firstuse")
add_test(NAME FirstUse COMMAND FirstUseTest)

# Who may use the phone remote.
add_executable(RemoteSecurityTest RemoteSecurityTest.cpp TestSupport.h)
target_link_libraries(RemoteSecurityTest PRIVATE ClarityControlForTests Qt6::WebSockets)
add_test(NAME RemoteSecurity COMMAND RemoteSecurityTest)

# The format of songs and their slide breaks, and slides on other resolutions.
add_executable(SongFormatTest SongFormatTest.cpp TestSupport.h
    ${CMAKE_SOURCE_DIR}/src/Output/OutputDisplay.h
    ${CMAKE_SOURCE_DIR}/src/Output/OutputDisplay.cpp
    ${CMAKE_SOURCE_DIR}/resources/Resources.qrc)
target_link_libraries(SongFormatTest PRIVATE ClarityControlForTests Qt6::Quick)
add_test(NAME SongFormat COMMAND SongFormatTest)

# Songs from other programs.
add_executable(SongImportTest SongImportTest.cpp TestSupport.h)
target_link_libraries(SongImportTest PRIVATE ClarityCore Qt6::Test)
add_test(NAME SongImport COMMAND SongImportTest)

# Bible references, keyword search and choosing verses.
add_executable(BibleReferenceTest BibleReferenceTest.cpp TestSupport.h)
target_link_libraries(BibleReferenceTest PRIVATE ClarityControlForTests)
target_compile_definitions(BibleReferenceTest PRIVATE
    CLARITY_STOCK_BIBLE="${CMAKE_SOURCE_DIR}/data/bible.db")
add_test(NAME BibleReference COMMAND BibleReferenceTest)

# Translations in the formats they are published in.
add_executable(BibleImporterTest BibleImporterTest.cpp TestSupport.h)
target_link_libraries(BibleImporterTest PRIVATE ClarityCore Qt6::Test)
target_compile_definitions(BibleImporterTest PRIVATE
    CLARITY_STOCK_BIBLE="${CMAKE_SOURCE_DIR}/data/bible.db")
add_test(NAME BibleImporter COMMAND BibleImporterTest)

# Thumbnails look like the slide on the output.
add_executable(SlidePreviewTest SlidePreviewTest.cpp TestSupport.h)
target_link_libraries(SlidePreviewTest PRIVATE ClarityControlForTests)
add_test(NAME SlidePreview COMMAND SlidePreviewTest)
set_tests_properties(SlidePreview PROPERTIES
    TIMEOUT 180 ENVIRONMENT "MALLOC_PERTURB_=165;QT_QPA_PLATFORM=offscreen")

# Toolbar, menus, playlist and right panel, and the text size of new slides.
add_executable(MainWindowTest MainWindowTest.cpp TestSupport.h)
target_link_libraries(MainWindowTest PRIVATE ClarityControlForTests)
add_test(NAME MainWindow COMMAND MainWindowTest)
set_tests_properties(MainWindow PROPERTIES
    TIMEOUT 180 ENVIRONMENT "MALLOC_PERTURB_=165;QT_QPA_PLATFORM=offscreen")

# The report of song uses and its exports.
add_executable(CcliReportTest CcliReportTest.cpp TestSupport.h)
target_link_libraries(CcliReportTest PRIVATE ClarityControlForTests)
add_test(NAME CcliReport COMMAND CcliReportTest)

# Slides saved and opened again.
add_executable(SlideJsonTest SlideJsonTest.cpp TestSupport.h)
target_link_libraries(SlideJsonTest PRIVATE ClarityCore Qt6::Test)
add_test(NAME SlideJson COMMAND SlideJsonTest)

# Messages between the control app and the displays.
add_executable(IpcTest IpcTest.cpp TestSupport.h
    ${CMAKE_SOURCE_DIR}/src/Output/OutputDisplay.h
    ${CMAKE_SOURCE_DIR}/src/Output/OutputDisplay.cpp
    ${CMAKE_SOURCE_DIR}/src/Confidence/ConfidenceDisplay.h
    ${CMAKE_SOURCE_DIR}/src/Confidence/ConfidenceDisplay.cpp)
target_link_libraries(IpcTest PRIVATE ClarityCore Qt6::Test)
add_test(NAME Ipc COMMAND IpcTest)

# Slides that advance by themselves.
add_executable(AutoAdvanceTest AutoAdvanceTest.cpp TestSupport.h)
target_link_libraries(AutoAdvanceTest PRIVATE ClarityControlForTests)
add_test(NAME AutoAdvance COMMAND AutoAdvanceTest)

# Scripture from the ESV API and API.Bible, with a local server in their place.
add_executable(OnlineBibleTest OnlineBibleTest.cpp TestSupport.h)
target_link_libraries(OnlineBibleTest PRIVATE ClarityControlForTests)
add_test(NAME OnlineBible COMMAND OnlineBibleTest)

# The media library and the themes.
add_executable(MediaThemeTest MediaThemeTest.cpp TestSupport.h)
target_link_libraries(MediaThemeTest PRIVATE ClarityControlForTests)
target_compile_definitions(MediaThemeTest PRIVATE
    CLARITY_STOCK_BIBLE="${CMAKE_SOURCE_DIR}/data/bible.db")
add_test(NAME MediaTheme COMMAND MediaThemeTest)

# Dragging slides, playlist items, pictures and song files.
add_executable(DragTest DragTest.cpp TestSupport.h)
target_link_libraries(DragTest PRIVATE ClarityControlForTests)
target_compile_definitions(DragTest PRIVATE
    CLARITY_STOCK_BIBLE="${CMAKE_SOURCE_DIR}/data/bible.db")
add_test(NAME Drag COMMAND DragTest)

# The saved settings, and the dialogs for settings, songs and slides.
add_executable(SettingsDialogTest SettingsDialogTest.cpp TestSupport.h
    ${CMAKE_SOURCE_DIR}/src/Confidence/ConfidenceDisplay.h
    ${CMAKE_SOURCE_DIR}/src/Confidence/ConfidenceDisplay.cpp)
target_link_libraries(SettingsDialogTest PRIVATE ClarityControlForTests)
target_compile_definitions(SettingsDialogTest PRIVATE
    CLARITY_STOCK_BIBLE="${CMAKE_SOURCE_DIR}/data/bible.db")
add_test(NAME SettingsDialog COMMAND SettingsDialogTest)

# The server of the phone remote, its web page and the QR code. It stores
# nothing, and uses a port of its own.
find_package(Qt6 REQUIRED COMPONENTS Qml)
add_executable(RemoteServerTest RemoteServerTest.cpp)
target_link_libraries(RemoteServerTest PRIVATE ClarityCore Qt6::Qml Qt6::Test)
add_test(NAME RemoteServer COMMAND RemoteServerTest)

# These only write to folders of their own, so they may overlap. A damaged
# file must not make an import run forever.
set_tests_properties(SongImport BibleReference BibleImporter RemoteServer PROPERTIES
    TIMEOUT 60 ENVIRONMENT "MALLOC_PERTURB_=165;QT_QPA_PLATFORM=offscreen")

# Screens being unplugged and plugged back in. Needs Qt's internal QtGui headers
# to simulate that; since Qt 6.9 they have a CMake package of their own.
find_package(Qt6 QUIET OPTIONAL_COMPONENTS GuiPrivate)
if(TARGET Qt6::GuiPrivate)
    add_executable(DisplayWindowTest DisplayWindowTest.cpp)
    target_link_libraries(DisplayWindowTest PRIVATE ClarityCore Qt6::GuiPrivate Qt6::Test)
    add_test(NAME DisplayWindow COMMAND DisplayWindowTest)
else()
    message(WARNING "Qt's private QtGui headers not found: skipping DisplayWindowTest")
endif()

# The tests that take longest. COST makes CTest start them first, so that none of
# them is left running alone at the end. A hanging test must not block the rest.
set_tests_properties(AutoAdvance Prepare ScreenOverride ControlWindowDataSafety DisplayFailure
    PROPERTIES COST 40)
set_tests_properties(LibrarySafety ControlWindowDataSafety DisplayFailure
    ScreenOverride SlideEdit Prepare SavedService FirstUse SongUsage Undo LogFile RemoteSecurity CcliReport SlideJson Ipc AutoAdvance OnlineBible MediaTheme Drag SettingsDialog SongFormat PROPERTIES
    TIMEOUT 180
    # On Linux, fill freed memory with garbage. Using a deleted object then
    # crashes every time instead of occasionally; other platforms ignore this.
    ENVIRONMENT "MALLOC_PERTURB_=165;QT_QPA_PLATFORM=offscreen")

# On Windows, each test program has its own storage (see TestSupport.h), so they
# may overlap: ctest -j8. Elsewhere the library files of all programs are in the
# same folder, whatever the program is called.
if(NOT WIN32)
    set_tests_properties(LibrarySafety ControlWindowDataSafety DisplayFailure
        ScreenOverride SlideEdit Prepare SavedService FirstUse SongUsage Undo LogFile RemoteSecurity CcliReport SlideJson Ipc AutoAdvance OnlineBible MediaTheme Drag SettingsDialog SongFormat
        PROPERTIES RUN_SERIAL TRUE)
endif()

# On Windows, Qt sends the output of a test to the debugger unless it runs in a
# console. CTest doesn't count as one, so a failure would show no reason.
get_property(CLARITY_TESTS DIRECTORY PROPERTY TESTS)
set_property(TEST ${CLARITY_TESTS} APPEND PROPERTY
    ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
