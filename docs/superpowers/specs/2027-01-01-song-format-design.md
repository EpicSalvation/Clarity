# Song Format - Design

**Why:** Churches have different screens and rooms. There was no way to set the format of song slides once, and text had a fixed number of pixels, so the same slide looked different on each resolution.

## Decisions
1. **The output scales to its screen.** Sizes are for 1080p; on other screens everything in front of the background is scaled, with the same line breaks as the preview.
2. **Settings > Songs**: presets Large (96, 2 lines), Standard (72, 4 lines), Compact (56, 6 lines) or custom; font, section labels, title slide; a preview. Presets are about room and readability, not resolutions, because of 1.
3. **New songs use it.** Options in Add Song start from it. Long sections are split evenly (6 lines: 3 + 3). Text that doesn't fit still gets smaller.
4. **Edit > Apply Song Format to All Songs**, with undo. Asks about songs with slides edited by hand.
5. **Breaks of its own for a section**, set in the song editor and kept in the library with the song. They replace the standard number of lines for that section, also if that means no break at all. Edit Song is also in the menus of the main window, because that is where a bad break is noticed.

## Approaches considered
- Presets per resolution: a service made for one screen would still be wrong on another, and previews too. Rejected for scaling.
- Breaks as `---` in the lyrics: older versions of Clarity would show it to the congregation. They are stored as line numbers (`slideBreaks`); `---` exists only in the editor.
- Breaks per presentation: would have to be set again each time.

## Constraints
- Saved presentations keep their slides. Songs added before this are split as they were (no `splitEvenly` in the file).
- On Full HD without Windows scaling nothing changes on the output.

## Not included
Format settings for scripture.
