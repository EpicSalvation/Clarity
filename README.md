# Clarity

A "ProPresenter lite" presentation application for small churches, focusing on reliability, performance, and simplicity.

## Current Status: Phase 4 - Advanced Features

Clarity now includes comprehensive presentation features suitable for worship services, with a focus on ease of use and reliability.

### Features

#### Slide Backgrounds
- **Solid colors** with color picker
- **Gradients** with customizable start/end colors and angle
- **Images** with automatic scaling and centering
- **Videos** with loop control (muted for background use)

#### Text & Legibility
- Customizable font family, size, and color
- **Drop shadows** for text visibility on busy backgrounds
- **Background overlay** - semi-transparent layer over background
- **Text container** - box behind text with padding and rounded corners
- **Text band** - full-width horizontal strip behind text

#### Media Library
- Centralized storage for images and videos
- Automatic import when selecting backgrounds
- **Video thumbnails** generated via FFmpeg
- Clean grid-based browser with previews
- **Drag-and-drop** media onto slides to set backgrounds
  - Left-drag applies to a single slide
  - Right-drag applies to all slides in a group/item

#### Presentation Controls
- Grid and list view modes for slides
- Drag-and-drop slide reordering
- **Keyboard shortcuts** for efficient control:
  - Arrow keys, Page Up/Down, Space for navigation
  - Home/End for first/last slide
  - B for blackout, W for whiteout
  - T to clear text (keep background), R to clear background (keep text)
  - F1 for shortcuts reference
- **Slide transitions** with per-slide overrides
- Output preview in control window

#### Remote Control
- **Mobile web interface** for controlling presentations from phone/tablet
- **QR code** for easy connection (click URL in status bar)
- **PIN protection**, on by default with a random PIN; scanning the QR code enters it automatically
- Real-time slide preview and navigation controls

#### Multi-Language Support
- **Language selection** in Settings (General page)
- Supported languages: English, Spanish, German, French
- System language auto-detection option
- Mobile remote control page also translated

#### Song Library
- **Song management** with title, author, copyright, CCLI number
- **Sample songs** (public domain hymns) in a new library, to try things out
- **Multiple import formats**: OpenLyrics XML, SongSelect TXT, SongSelect USR
- **Batch import** with duplicate detection by CCLI number
- **Drag & drop** import support
- **Search** by title, author, lyrics, or CCLI number; Enter adds the first match
- **Song library window** (View menu) to import, create, edit and delete songs
- **One format for all songs** (Settings > Songs): text size, lines per slide, font, with presets
- **Slide breaks of its own** for a song that doesn't make sense when split at the usual number of lines, kept in the library
- **Same look on every screen**: slides are scaled to 720p, Full HD, 4K and anything between
- **Usage tracking** for CCLI reporting: a song counts once per service, after its lyrics were on the output or livestream for 10 seconds
- **CCLI Report generator** with date range filtering and CSV/text export
- **SongSelect search** opens browser search on Google or SongSelect directly

#### Copyright & CCLI
- **Dedicated Copyright settings page** for all licensing options
- **CCLI license number** display on song title slides
- **Auto-generated copyright slide** at end of presentation
- **CCLI Usage Report** accessible directly from settings

#### Scripture Support
- **Unified scripture dialog** — single tabbed interface for all scripture sources (Ctrl+B)
- **Built-in Bible database** with multiple translations
- **ESV API** integration for English Standard Version text
- **API.bible** integration with 2500+ Bible versions across 1600+ languages
- **Quick verse lookup** by book, chapter, verse
- **Import additional translations** (OSIS, USFM, USX, USFX, Zefania, TSV)
- **Red Letter Edition** - words of Jesus in red (local Bibles and supported API.bible versions)
- **One verse per slide** option

#### NDI Output
- **NDI streaming** for routing output to video switchers, capture software, and NDI monitors
- Offscreen rendering via `QQuickRenderControl` — no extra display needed
- Configurable resolution (`--width`, `--height`), frame rate (`--fps`), and source name (`--ndi-name`)
- Dynamic DLL loading — builds without the NDI SDK; only the runtime is needed
- Toggle on/off from control window or with **N** keyboard shortcut

#### Cascading Backgrounds
- **Cascading backgrounds** — set a background on one slide and it persists for all subsequent slides until another explicit background is encountered
- **Scripture theme override** — optionally apply a chosen theme's background to all scripture slides
- **"Use own background" toggle** in the slide editor to control whether a slide inherits or defines its own background
- Enabled by default; can be toggled in Settings > General > Backgrounds

#### Import
- **Import PowerPoint** (Ctrl+Shift+P) — exports slides as images via PowerShell COM automation (Windows)
- **Import Slide Images** (Ctrl+Shift+I) — import PNG/JPG/BMP files as slide backgrounds

#### Additional Features
- **Themes** for consistent slide styling (15 built-in themes with gradients)
- **Global undo/redo** for all presentation edits
- **Presenter notes** for each slide
- **Confidence monitor** support
- **Slide auto-advance** with per-slide and group-level timers (Edit menu, or right-click a slide)
- Save/load presentations (.cly format)
- **Crash recovery** - unsaved work is backed up within seconds and offered again after a crash
- **Sleep prevention** - Windows and macOS keep the computer and projector on while the output is showing
- **Display recovery** - a display that crashes is restarted with whatever the audience should be seeing
- **Damaged library protection** - a library file that can't be read is kept, never overwritten

## Architecture

```
┌─────────────────┐         IPC          ┌──────────────────┐
│  Control App    │◄────────────────────►│ Output Display   │
│  (Qt Widgets)   │   QLocalSocket       │  (Qt Quick/QML)  │
│  IPC Server     │                      │  IPC Client      │
└─────────────────┘                      └──────────────────┘
        │
        │ Launches
        ├──────────────────────►┌──────────────────┐
        │                      │ Confidence Mon.  │
        │                      │  (Qt Quick/QML)  │
        │                      │  IPC Client      │
        │                      └──────────────────┘
        │
        └──────────────────────►┌──────────────────┐
                               │ NDI Output       │
                               │  (Offscreen QML) │
                               │  IPC Client      │
                               └──────────────────┘
```

## Building

### Prerequisites

- Qt 6.10 or later
- CMake 3.16 or later
- C++17 compatible compiler that your Qt version supports (on Windows: MSVC 2022)
- **FFmpeg** (optional, for video thumbnails)

**Required Qt modules:**
- Qt6::Core, Gui, Widgets, Quick, Network, Sql, Svg, OpenGL and LinguistTools
- Qt6::Multimedia and Qt6::WebSockets (separate options in the Qt installer)
- Qt6::Test (only for the automated tests)

**Optional runtime dependencies:**
- **NDI Tools** (for NDI output) — install from https://ndi.video/tools/

### Build Instructions

```bash
# Create build directory
mkdir build
cd build

# Configure with CMake
cmake ..

# Build
cmake --build .

# Run
./Clarity              # Control mode (default)
./Clarity --output     # Output display mode
./Clarity --confidence # Confidence monitor mode
./Clarity --ndi        # NDI streaming mode (requires NDI runtime)
```

### Windows

```powershell
# Using Qt from official installer
mkdir build
cd build
cmake -DCMAKE_PREFIX_PATH="C:/Qt/6.10.1/msvc2022_64" ..
cmake --build . --config Release

# Run
.\Release\Clarity.exe
```

### Running the Tests

The tests are built with the app (pass `-DCLARITY_BUILD_TESTS=OFF` to skip them).
They use their own storage folders and never touch your real songs or settings.

```bash
ctest --test-dir build --output-on-failure -j8
```

`-j8` runs up to eight test programs at once, which takes under a minute instead of
four and a half. Only Windows makes use of it; elsewhere most run one after the other.

On Windows, add `-C Release` and make sure Qt's `bin` folder is on your `PATH`.

GitHub runs them on Windows for every pull request (`.github/workflows/windows-tests.yml`).

### FFmpeg Setup (for video thumbnails)

Video thumbnails require FFmpeg to be installed:

1. Download from https://www.gyan.dev/ffmpeg/builds/ (essentials build)
2. Extract and either:
   - Add the `bin` folder to your system PATH, or
   - Place `ffmpeg.exe` in the same folder as `Clarity.exe`

Without FFmpeg, video backgrounds will show placeholder thumbnails but still play correctly.

## Usage

1. **Start the control app**: Run `./Clarity` (or double-click the executable)

2. **Create slides**: Click "Add Slide" to create new slides
   - Set background type (color, gradient, image, or video)
   - Enter text content
   - Adjust text legibility settings as needed

3. **Show it on the projector**: Click **Go Live** at the top right (or press `O`). Click it again to turn the output off
   - Opens fullscreen on a screen other than yours; choose a specific one under Settings > Display
   - If that screen is unplugged, the output hides and comes back when the screen does
   - Automatically connects via IPC

4. **Present**: Click a slide or use the keyboard to put it on screen
   - Everything else is preparation and leaves the screen alone: clicking the playlist, adding, moving, undo, and editing other slides
   - Right-click a slide to edit it without showing it
   - The slide on screen is marked LIVE; "Back to live" returns to it
   - Changes to the live slide itself show at once
   - Press F1 for keyboard shortcuts reference

5. **Save/Load**: Use File menu to save and load presentations (.cly files)
   - A saved presentation contains its songs, scripture and images, so it can be opened on another computer
   - Double-click a `.cly` file to open it (set up by the Windows installer). If Clarity is already running, it opens there
   - Videos are too large for that: keep them in the same folder as the presentation and copy both

## When Something Goes Wrong

Clarity writes log files. Open them with **Help > Open Log Folder**, and send the
ones of that day if you ask somebody for help.

- The control app and each display have a file of their own, named after the time they were started
- A file that doesn't end with "Ended normally" is from a crash
- They contain file paths (often with your user name) and song titles, but not the text of slides, passwords or API keys
- Files older than 30 days are deleted, and all together take at most about 50 MB

## Project Structure

```
clarity/
├── CMakeLists.txt
├── CLAUDE.md              # Development guidelines
├── DEVLOG.md              # Development history
├── README.md
├── src/
│   ├── Main.cpp           # Entry point with mode routing
│   ├── Core/              # Shared business logic
│   │   ├── Slide.*
│   │   ├── Presentation.*
│   │   ├── MediaLibrary.*
│   │   ├── VideoThumbnailGenerator.*
│   │   ├── IpcServer.*
│   │   └── IpcClient.*
│   ├── Control/           # Control application (Qt Widgets)
│   │   ├── ControlWindow.*
│   │   ├── SlideEditorDialog.*
│   │   ├── ScriptureInsertDialog.*
│   │   ├── MediaLibraryDialog.*
│   │   └── ProcessManager.*
│   ├── Output/            # Output display (Qt Quick)
│   │   ├── OutputDisplay.*
│   │   └── qml/
│   │       ├── OutputDisplay.qml
│   │       └── OutputDisplayContent.qml
│   ├── Ndi/               # NDI streaming output
│   │   ├── NdiMain.*
│   │   ├── NdiSender.*
│   │   └── NdiTypes.h
│   └── Confidence/        # Confidence monitor
│       ├── ConfidenceMain.*
│       └── qml/ConfidenceMonitor.qml
├── tests/                 # Automated tests (Qt Test)
└── resources/
    └── Resources.qrc
```

## Development

See [CLAUDE.md](CLAUDE.md) for detailed development guidelines, coding conventions, and architecture decisions.

See [DEVLOG.md](DEVLOG.md) for development history and technical decisions.

## Releasing

The version is authored in **exactly one place**: the [`VERSION`](VERSION) file at the
repository root. Everything else derives from it, so there is no second copy to
forget:

| Consumer | How it gets the version |
| --- | --- |
| App binary (About dialog, update checker) | `CMakeLists.txt` reads `VERSION`, generates `Version.h` from `src/Core/Version.h.in` |
| Installer filename and metadata | `installer/package.bat` reads `VERSION` and passes `/DMyAppVersion` to Inno Setup |
| Website download links and version labels | `tools/sync_version.ps1` stamps `site/*.html` |

To cut a release:

```powershell
# 1. Bump the one file (no leading "v")
#    e.g. 0.1.3-beta.1.3
notepad VERSION

# 2. Stamp the website from it
pwsh tools/sync_version.ps1

# 3. Confirm nothing is left stale (this is also enforced in CI)
pwsh tools/sync_version.ps1 -Check

# 4. Rebuild, then package. The installer filename follows VERSION.
cmake --build build --config Release
cd installer && package.bat ..\build

# 5. Commit, tag as v<VERSION>, and attach
#    installer\output\ClaritySetup-<VERSION>.exe to the GitHub release.
```

The git tag must be `v` + the contents of `VERSION`, and the release asset must
be named `ClaritySetup-<VERSION>.exe`, because that is the URL the website
links to. The `Version sync` workflow fails the build if a version string
anywhere has drifted.

> The copy of the site served at <https://thestarvingmartian.com/Clarity/> is
> uploaded by hand and is **not** deployed from this repository. After changing
> anything under `site/`, upload the changed files to the host or the live page
> will keep serving the old version.

## Roadmap

### Phase 4 (In Progress)
- [x] Presentation structure refactor (playlist model)
- [x] Transition refinements
- [x] Slide auto-advance timer
- [x] Scripture lookup & Bible translation importer
- [x] Red Letter Edition
- [x] SongSelect integration & CCLI reporting
- [x] Background blur effects
- [x] Global undo/redo
- [x] Multi-stop & radial gradients, updated themes
- [x] NDI streaming output
- [x] Cascading backgrounds & scripture theme override
- [x] ESV API & API.bible scripture integration
- [x] Unified tabbed scripture dialog
- [x] API.bible red letter support
- [x] Copyright compliance (CCLI title slides, auto-generated copyright slide)
- [x] Dedicated Copyright settings page with CCLI report access
- [x] Import PowerPoint & Import Slide Images
- [ ] Audio playback support
- [ ] Video playback controls (start/end times)

See [PHASE4_PLAN.md](PHASE4_PLAN.md) for detailed planning.

## License

This project is licensed under the [GNU General Public License v3.0](https://www.gnu.org/licenses/gpl-3.0.en.html). See the [LICENSE](LICENSE) file for details.

This application uses the [Qt framework](https://www.qt.io/), which is licensed under the LGPL v3.0. Qt libraries are dynamically linked. See the [NOTICE](NOTICE) file for full attribution.

## Contributing

This is currently a personal project. Contribution guidelines will be established in a future release.
