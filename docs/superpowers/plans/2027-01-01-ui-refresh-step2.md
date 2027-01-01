# UI Refresh, Step 2 Implementation Plan

**Goal:** Larger text by default, and a main window whose commands can be found without training.

**Spec:** `docs/superpowers/specs/2027-01-01-ui-refresh-design.md`

## Constraints
- Saved presentations look the same as before.
- Every keyboard shortcut keeps its meaning. New controls never get the keyboard focus.
- Red only for what the congregation sees.

## Task 1: Text size 72 for new slides
- `DEFAULT_FONT_SIZE = 72` in `Slide.h`, used only where something new is created. Constructors and `fontSizeFromJson()` stay at 48: a saved song without a style of its own takes its size from there.
- Layouts for new slides: `Slide::newTemplateZones()`, the old sizes x 1.5. `createTemplateZones()` stays as it is, because saved scripture is generated from it.
- The output doesn't shrink long text. New songs and passages therefore start at 72 and go down to what fits, at the least 48 (`SlidePreviewRenderer::fittingFontSize()`).
- Built-in themes keep the size of the slide they are applied to. Their own 48 would undo the new default; raising it would change saved scripture that uses a theme from the settings.
- Tests: new slides; files without a size; saved song without a style; long and short passages; themes.

## Task 2: Toolbar and menus
- Toolbar: Song, Scripture, Slide (with a menu). Menus: File, Edit, View, Help.
- Edit contains Theme and Auto-Advance as submenus; the right-click menu of a slide shares them.
- Removing ESV text moves into the settings (`SettingsDialog::purgeEsvRequested`).
- Test: every command has the shortcut it had, exactly once, and works only with a presentation.

## Task 3: Playlist
- In a horizontal splitter, width saved in `SettingsManager::playlistWidth()`.
- `PlaylistDelegate`: type icon, shortened name, badge beside the name.
- Right-click: move, theme, auto-advance, remove (`onRemoveItem`). The four buttons below go.
- Tests: width kept; long names stay inside; removing the whole item, with a warning if it is live.

## Task 4: Right panel
- On screen, Black and More (white, clear text, clear background), Next, Stage and NDI.
- Timer buttons only while the confidence monitor shows.
- The More button says what is active, so a hidden menu can't hide why the screen is white.
- Tests: next slide; active override named on the button; timer visibility.

## Task 5: Tour, shortcut list, README, CLAUDE.md, DEVLOG, full suite, screenshots in both themes
