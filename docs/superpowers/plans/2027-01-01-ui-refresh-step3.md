# UI Refresh, Step 3 Implementation Plan

**Goal:** Dialogs that show what is needed for the task, and nothing else.

**Spec:** `docs/superpowers/specs/2027-01-01-ui-refresh-design.md`

## Task 1: Adding a song
- `SongLibraryDialog` has two modes. `Pick`: search field, list, lyrics. The first match is selected, the arrow keys move in the list, Enter adds it. Options are behind a button.
- `Manage`: filter, details, import, new, edit, delete, CCLI report. Opened from the first one or View > Song Library.
- Tests: type, arrow, Enter; options hidden but working; a song created in Manage is selected afterwards; Enter never closes Manage.

## Task 2: No sideways scrolling
- `VerticalScrollArea`: its minimum width is what its content needs. Settings, themes, theme editor, slide editor.
- Test: every scroll area of these dialogs, on every page.

## Task 3: Slide editor
- Effects show their settings only when they are on. No empty space below the background color. Icons for alignment and lists.
- The shadow was drawn beside the text, because the style's padding moved only the text.

## Task 4: One look
- Group boxes without a frame, spacing of 4, 8, 16 or 24, the accent color from `AppStyle`.

## Task 5: Full suite, screenshots in both themes, README, DEVLOG, pull request
