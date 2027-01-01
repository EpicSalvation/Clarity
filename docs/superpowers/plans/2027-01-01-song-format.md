# Song Format Implementation Plan

**Goal:** Songs look the same on every screen and follow one format, with breaks of their own where needed.

**Spec:** `docs/superpowers/specs/2027-01-01-song-format-design.md`

- [x] **Scaling**: `OutputDisplayContent.qml` puts everything in front of the background in an item laid out for 1080p and scales it. Test: same picture at 720p, 1080p and 4K, for plain text, template slides and effects.
- [x] **Breaks**: `SongSection::breaks` (optional line numbers), `split()`, `textWithBreaks()`, `setTextWithBreaks()`; JSON `slideBreaks`. `SongItem` splits evenly unless the file is older. Tests: splitting, reading damaged values, old files, library to presentation and back.
- [x] **Settings**: `SongFormat`, `SettingsManager::songFormat()`, page Songs. Tests: presets, saving, damaged values.
- [x] **Using it**: Add Song options, `onApplySongFormat()`, `onEditSong()`. Tests: new songs, undo, hand-edited songs, live slide.
- [x] **Song editor**: checkbox, Insert Slide Break, number of slides.
- [x] Docs, full suite, screenshots.
