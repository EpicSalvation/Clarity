# UI Refresh

Status: approved

## Why

Clarity should be sleek, modern and dead simple. A volunteer who has never seen
it should be able to run a Sunday service without training. (The goal is our
reading; the user approved it with the design.)

## Goals

- Putting the output on screen is one obvious button.
- Red means "the congregation sees this" and nothing else. Off is grey.
- Thumbnails look like the real slide: same line breaks, sharp, nothing covered.
- Common actions are labelled and close; rare ones are out of the way.

## Non-goals

- A second, simplified window for the service. One window for everybody.
- New presentation features. Every keyboard shortcut keeps its meaning.

It has failed if somebody who knows today's version can't run a service with it.

## Approaches

| | Trade-off |
|---|---|
| **A. Improve the existing window in three steps (chosen)** | The old look remains in places until step 3 |
| B. Rebuild the control window in Qt Quick | More freedom, but replaces tested code |
| C. New colours and icons only | Fast, but leaves it as hard to use |

## Step 1: Go Live, colours, thumbnails, leftovers

- **Go Live button** at the right of the toolbar. "Go Live" when the output is
  off, "Starting..." while it launches, "Live - Turn Off" in red when it shows.
  `O` and double-clicking the preview still work. It never takes the keyboard
  focus: Space must always mean "next slide".
- **Colours**: output and NDI are red when on, the confidence monitor green, all
  grey when off. The live slide has a red border only if somebody can see it,
  otherwise a grey one. Warnings are amber. No song section is red.
- **Thumbnails**: laid out as on a 1080p output and scaled down, at the
  resolution of the screen. Number and section label are below the picture. A
  slider under the grid sets the size (160 to 640, 280 if never chosen). It
  replaces the setting; a size chosen there earlier is kept.
- **Leftovers**: no "IPC Server" texts unless it failed, which says what to do.
  The Debug menu exists in debug builds only.

## Step 2: toolbar, menus, playlist, right panel

- Labelled buttons: Song, Scripture, Slide (layouts, groups and imports in its menu).
- Menus: File, Edit, View, Help. Themes in one place. Purging the ESV cache in Settings.
- Playlist: resizable, long names shortened, type icons, drag to reorder, commands on right-click.
- Right panel: on screen now and next. White, clear text and clear background
  under "More". Stage timer and NDI appear only when used.

## Step 3: dialogs and slide editor

- Song: pick one, press Enter. Options tucked away; managing the library is separate.
- No sideways scrolling. Fewer frames, one spacing scale, one accent colour.

Steps 2 and 3 get their own plan.

## Left to the builder

Exact sizes, spacing and shades.
