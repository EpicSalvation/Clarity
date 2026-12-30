# Automated tests (Qt Test, run through CTest).
find_package(Qt6 REQUIRED COMPONENTS Test)

# Song, slide group, theme and media libraries.
add_executable(LibrarySafetyTest LibrarySafetyTest.cpp TestSupport.h)
target_link_libraries(LibrarySafetyTest PRIVATE ClarityCore Qt6::Test)
add_test(NAME LibrarySafety COMMAND LibrarySafetyTest)
set_tests_properties(LibrarySafety PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Drives the real control window, so it compiles the control app's sources
# (listed relative to the repository root).
list(TRANSFORM CLARITY_CONTROL_SOURCES PREPEND "${CMAKE_SOURCE_DIR}/")
add_executable(ControlWindowDataSafetyTest
    ControlWindowDataSafetyTest.cpp
    TestSupport.h
    ${CLARITY_CONTROL_SOURCES}
)
target_link_libraries(ControlWindowDataSafetyTest PRIVATE
    ClarityCore Qt6::Widgets Qt6::Network Qt6::Multimedia Qt6::Svg Qt6::Test)
target_compile_definitions(ControlWindowDataSafetyTest PRIVATE
    CLARITY_STOCK_BIBLE="${CMAKE_SOURCE_DIR}/data/bible.db")
add_test(NAME ControlWindowDataSafety COMMAND ControlWindowDataSafetyTest)

# Both use the same redirected storage folders, so they must not overlap.
set_tests_properties(LibrarySafety ControlWindowDataSafety PROPERTIES
    RUN_SERIAL TRUE TIMEOUT 180)
