# Prepare Without Going Live Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Only a deliberate action puts a different slide on screen.

**Architecture:** `Presentation` keeps two bookmarks, the live slide and the viewed one. Each follows its slide through any change of the presentation. `ControlWindow` has one function that goes live, and one that runs after every change and updates the displays only if the live slide itself changed.

**Tech Stack:** C++17, Qt 6 Widgets, Qt Test

**Spec:** `docs/superpowers/specs/2026-12-30-prepare-without-going-live-design.md`

## Global Constraints

- The IPC protocol and the .cly format don't change.
- Comments say why. No silent failures. New texts use `tr()`.
- Commands (edit, delete, move, insert, theme) act on the viewed slide or item.

## Review Focus

- Identical slides next to each other (repeated chorus, imported images without text): deleting the live one must still black out the screen.
- Cascading backgrounds: changing an earlier slide must not change the live slide's inherited background on screen.
- Editing only the notes or timing of a live video slide must not restart the video.
- A clicker or the phone changes slides while an insert dialog is open: the new item still goes after the item that was viewed.
- Undo of a scripture reorder, which replaces the item with a slide group: the live slide stays live.

---

### Task 1: Bookmarks

**Files:** Create `src/Core/SlideBookmark.h/.cpp`. Modify `src/Core/Presentation.h/.cpp`, `src/Core/PresentationModel.h/.cpp`, `CMakeLists.txt`. Test `tests/PrepareTest.cpp`.

**Produces:**
- `int followSlide(const QList<Slide>& before, const QList<Slide>& after, int index)`: new index, or -1 if the slide is gone and nothing took its place. Common start and end first, then equal content in between, then equal length.
- `Presentation::currentSlideRemoved() const -> bool`; cleared by `gotoSlide`, `nextSlide`, `prevSlide`. While true, `currentSlideIndex()` is the slide that took its place, and `nextSlide()` goes to that one.
- `Presentation::viewedSlideIndex() / viewedItemIndex() -> int` (-1 if none), `viewSlide(int)`, `viewItem(int)`.
- `Presentation::followSlidesOf(const Presentation& previous)`: takes over both bookmarks, matching items by UUID. For undo and redo.
- `Presentation::replaceItem(int index, PresentationItem* item)`: keeps the UUID.

- [ ] Tests: live slide keeps its text through insert, move, delete, undo, redo, section changes and library changes before, after and inside its item; deleting it sets `currentSlideRemoved()`; Next then shows the slide that took its place.
- [ ] Run, see them fail. Implement. Run, see them pass. Commit.

### Task 2: Going live

**Files:** Modify `src/Control/ControlWindow.h/.cpp`. Test `tests/PrepareTest.cpp`, with a real `IpcClient` as the output.

**Produces:**
- `goLive(int index)`: shows the slide, ends any screen override, records CCLI usage, starts auto-advance. The view follows if the live item was being viewed and no dialog is open.
- `refreshLive()`: called once, queued, after any change (`presentationModified`). Remembers the live slide as last shown (`m_liveSlide`, `m_liveSource`). Sends to the output only if the slide's own content changed; to the confidence monitor only if its message changed. Blacks out if the live slide was removed.
- `showItem(int itemIndex)`: for new items; `selectedSlide() -> int`.

- [ ] Data-driven test: every action in the spec's table that must not change the screen, run once with a slide live and once blacked out: the output receives nothing.
- [ ] Tests for the Review Focus lines, for editing the live slide, for Next while another item is viewed, and for CCLI usage.
- [ ] Red, implement, green. Commit.

### Task 3: What the operator sees

**Files:** Create `src/Control/PlaylistDelegate.h/.cpp`. Modify `SlideGridDelegate`, `ControlWindow`, `CMakeLists.txt`.

- Red "LIVE" badge on the live slide and its playlist item; the blue selection border is drawn separately.
- Button `backToLiveButton` above the grid, visible only while another item is viewed.

- [ ] Tests: button visibility and effect; badge pixels in both lists. Red, implement, green. Look at a screenshot. Commit.

### Task 4: Escape and clickers

- `clearScreen()` for Escape and the phone's "clear": blackout on, never off.
- Application event filter: Page Up/Down change the live slide while a modal dialog is open.

- [ ] Tests for both. Red, implement, green. Commit.

### Task 5: Documents

- [ ] F1 help, guided tour, README, `site/features.html` if it describes the old behavior, CLAUDE.md, DEVLOG. Whole suite. Real app check. Commit, push.
