# UI Refresh Step 1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task.

**Goal:** An obvious Go Live button, one meaning for red, true thumbnails, no developer leftovers.

**Architecture:** Changes stay in the existing widgets. `SlidePreviewRenderer` lays text out in 1080p coordinates and lets the painter scale it. `ProcessManager` reports which displays are starting.

**Tech Stack:** C++17, Qt 6.10 Widgets, Qt Test.

**Spec:** `docs/superpowers/specs/2027-01-01-ui-refresh-design.md`

## Global Constraints

- Every shortcut keeps its meaning. New controls use `Qt::NoFocus`.
- Live red is `LIVE_COLOR` (`#dc2626`).
- No platform-specific code.

## Review Focus

- Space or an arrow right after clicking the button or slider: still changes the slide (Task 2, 3).
- Clicking Go Live again while it starts: one display only, button disabled (Task 2).
- The output crashes, is closed or never starts: the button is usable again (Task 2).
- Closing the presentation while live: the output can still be turned off (Task 2).
- A stored size of an older version, or nonsense: kept, or the default (Task 3).

### Task 1: True thumbnails
Files: `SlidePreviewRenderer`, `LivePreviewWidget`, new `tests/SlidePreviewTest.cpp`
- Produces: `RenderOptions::devicePixelRatio` (qreal, 1.0); `showSlideNumber` is removed.
- [ ] Test: a long line covers the same share of the picture at 160x90 and 1280x720, for plain text, rich text and text zones
- [ ] Test: `devicePixelRatio` 2 gives a pixmap of twice the pixels and the same logical size
- [ ] Implement; text width is 80% of the slide as in `OutputDisplayContent.qml`

### Task 2: Go Live button, colours, leftovers
Files: `ProcessManager`, `ControlWindow`, `LivePreviewPanel`, both preview widgets, `SlideGridDelegate`, styles, `PrepareTest`
- Produces: `ProcessManager::isStarting(const QString&)`, signal `startingChanged()`; button `goLiveButton`
- [ ] Tests: follows the output's state; one click hides the output; no red in the grid without an audience; closed presentation
- [ ] Implement

### Task 3: Captions and size slider
Files: `SettingsManager`, `SettingsDialog`, `ControlWindow`, `SlideGridDelegate`, `SettingsDialogTest`, `PrepareTest`
- Produces: `int SettingsManager::slidePreviewWidth()`, `setSlidePreviewWidth(int)`, signal `slidePreviewWidthChanged(int)`; slider `previewSizeSlider`
- [ ] Tests: old "small", "medium", "large" are 160, 320, 640; nonsense is 280; the slider changes the grid and is remembered
- [ ] Implement

### Task 4: Verify
- [ ] Full test run, screenshots in both themes, tour and shortcut texts, DEVLOG
