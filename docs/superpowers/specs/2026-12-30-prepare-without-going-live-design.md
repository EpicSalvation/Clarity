# Prepare Without Going Live

Status: waiting for approval

## Why

Mid-service, the operator adds a song, fixes a typo or looks ahead. Today
"selected" and "on screen" are the same slide, so the congregation sees all of
it. After this change, the screen changes only when the operator means it to.

## Goals

- Only a deliberate action puts a different slide on screen.
- It is always obvious which slide is live.
- Running a service works as before: click a slide, press Space.

## Non-goals

- Editing a slide without the change showing, if that slide is live.
- Two presentations open at once.
- A separate "next up" preview screen.

It has failed if a volunteer who knows today's version can't run a service with
it, or if the operator has to remember which mode Clarity is in.

## Approaches

| | Trade-off |
|---|---|
| **A. Clicking a slide goes live, nothing else does (chosen)** | A stray click on a slide still shows it |
| B. Click selects, double-click goes live | Slower mid-song; everyone relearns the most common action |
| C. A "Prepare" switch that freezes the screen | People forget switches |

The user chose A: it fixes the accidents and keeps the way people work.

## What changes the screen

| Action | Effect |
|---|---|
| Click a slide; Space, arrows, Page Up/Down, Home, End, 1-9, G; phone remote; auto-advance | Goes live, ends a blackout |
| Click a playlist item | Shows its slides in the grid. In "show all slides" mode, scrolls to them |
| Right-click a slide | Selects it and opens the menu |
| Add or insert anything | Goes after the item being viewed, and is shown in the grid |
| Reorder, delete, or restyle other slides; undo and redo | Screen stays the same |
| Edit or restyle the live slide | Screen updates at once, without a fade. During a blackout it stays black, and the change shows afterwards |
| Double-click a slide | Goes live with the first click, then opens the editor, as today. Ctrl+E or right-click edits without going live |
| New, open, close a file | As today |

Next and Previous always move from the live slide, whatever is being viewed.

## What the operator sees

    Playlist           Slides of "Song B" (viewing)        Output
    +-------------+    +-------------------------------+   +---------+
    | Welcome     |    | [<- Back to live: Song A]     |   |  Song A |
    | Song A LIVE |    |  +-----+  +-----+  +-----+    |   | verse 2 |
    |>Song B      |    |  |title|  | v1  |  | ch  |    |   +---------+
    | Sermon      |    |  +-----+  +-----+  +-----+    |
    +-------------+    +-------------------------------+

- The live slide and its playlist item have a red LIVE marker. It is separate
  from the selection highlight.
- "Back to live" only appears while something else is being viewed.
- The grid follows the live slide from song to song, unless the operator is
  looking at another item. Then it stays where it is.

## Details (my calls)

- **Deleting the live slide**: the question says that it is on screen. After
  deleting, the screen goes black and the Blackout button lights up. Next, or
  turning blackout off, shows the slide that took its place. Undo that removes
  the live slide does the same.
- **Escape and "Clear" on the phone** count as blackout. Today the screen is
  cleared but no button shows it. Pressing Escape again does not end it.
- **Blackout, White Screen, Clear Text and Clear Background** end only by going
  live with a slide or pressing the button again. Editing doesn't end them.
- **Clickers**: Page Up/Down change the live slide even while an editing window
  is open. In those windows the two keys no longer scroll text.
- **Auto-advance** counts down for the live slide. Preparing doesn't restart it.
- **Confidence monitor, preview and phone** update when the *next* slide changes,
  even though the live one doesn't.
- **CCLI usage** is only recorded for songs that go live, not for browsing. This
  fixes part of the over-counting. The other causes are a separate task.

## How it is built

- `Presentation::currentSlideIndex()` keeps meaning the live slide. The grid and
  playlist selection becomes the viewed one. Commands (edit, delete, move,
  insert) act on the viewed slide or item.
- The live slide is followed by identity, not number: which item, and which slide
  in it. This covers inserting, moving and undo (items keep their ID in
  snapshots), and song changes made in the library. It replaces the index
  arithmetic in `insertItem()`, which can pick the wrong slide.
- `ControlWindow` gets two functions in place of about 30 calls to
  `broadcastCurrentSlide()`:
  - `goLive(index)`: the only way to put a different slide on screen.
  - `refreshLive()`: after any edit. Sends the live slide to the displays only if
    it looks different from what was last sent, and never ends a blackout.
- The IPC protocol and the .cly format don't change.

## Testing

Real control window and real output rendering, comparing pixels, as in
`ScreenOverrideTest`:

- Each action in the table that must not change the screen: run it with a slide
  live, and again during a blackout. The output must receive no new slide.
- The live slide stays live through insert, move, delete, undo, redo and a library
  change before, after and inside its own item.
- Next continues from the live slide while another item is being viewed.
- Deleting the live slide, editing it, and clicker keys with the editor open.

## Risks

- A person used to "click the song, and its title appears" now has to click the
  title slide, or press Space at the end of the previous song. Put this first in
  the release notes, and in the guided tour and the F1 help.
