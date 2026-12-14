# Changelog

All notable changes to NovelReader for PS Vita are documented here.

## v1.0.0 — Milestone Release

- **Hide/Show Welcome Guide**: Hide the built-in `Welcome to NovelReader` guide directly from its **Book Details → Options (`Start`) → Hide welcome guide** menu, or toggle it anytime in **Settings → Library → Welcome guide** (persisted in `NRS4`).
- **Selection, Highlights & 3D Book polish**: Fixed highlight and note deletion from both the Reader selection bar and the Bookmarks & Highlights hub, refined the long-press Unified Word ↔ Sentence selection bar, upgraded the 3D open-book page turn animation, and made the Reader `Select` button configurable (**Word selection**, **Dictionary**, or **Go to bookmark**).
- **Settings & Attribution polish**: Updated the Settings `Start` menu to match instant auto-apply (`Next category`, `Reset all settings`, `Back`), updated Confirm button help text, added the project **MIT License**, refreshed **About → Credits & License**, updated the bundled `welcome.txt` guide, and synchronized all documentation.

## v0.9.9 — TTS Overhaul & Hybrid Dictionary

- **TTS active sentence highlighting & floating Mini-Player**: Real-time sentence highlighting synchronized with audio playback across Single-Page, Two-Column 3D Book, and Portrait modes, plus an on-screen mini-player (Previous/Next sentence, Pause/Resume, live WPM speed, sleep timer badge, Stop) and live `Up`/`Down` WPM control.
- **External `.flitevox` voices & complete TTS disable toggle**: Load custom English or multilingual CMU Wilderness `.flitevox` voices from `ux0:data/NovelReader/voices/` (`cmu_grapheme_lang`/`lex` frontends), pitch control (`-2..+2`), smart punctuation/abbreviation phrasing, natural pauses, and **Settings → System → Read aloud (TTS)** toggle to disable TTS menus and free voice memory.
- **Hybrid Word Dictionary**: Offline StarDict dictionaries (`.ifo`/`.idx`/`.dict`/`.dict.dz`) in `ux0:data/NovelReader/dicts/` with optional online Free Dictionary API fallback, persistent local cache (`NRDC1`), phonetics, part-of-speech badges, examples, and one-press TTS word pronunciation.

## v0.9.8 — Online Novels & App Sounds

- **Batch "Check for New Chapters" & unread badges**: Refresh all online Library favorites sequentially in the background with keep-awake, per-novel fault isolation, `Circle` cancellation, `+N` new-chapter badges, and unread count pills.
- **External user `.lua` sources**: Add or override sandboxed Lua source adapters in `ux0:data/NovelReader/sources/` with hot-reload (`Square`) and in-app validation diagnostics (**Options → Source errors**).
- **Procedural App Sounds**: Non-blocking 48 kHz procedural UI audio cues on `SceAudioOut` (auto-silenced during active TTS) with **Settings → System → Sound effects** toggle.

## v0.9.7 — Reading Experience & Layout Modes

- **Portrait & Follow-Orientation reading**: Locked 90° CCW/CW vertical reading and automatic **Follow orientation** mode with remapped controls, touch, and rear touchpad zones.
- **Two-Column 3D open book**: Realistic open-book spread with spine gutter, progress-weighted page stacks, and animated book page flip.
- **Auto-Scroll**: Smooth 60 fps sub-pixel scrolling in Single/Portrait modes and timed spread turns in Two-Column mode, with keep-awake, live speed (`1–10`), and optional next-chapter advance.
- **Highlights & Notes**: 4-color passage highlights with UTF-8 text notes (`.ann` companion files) and a segmented **Bookmarks / Highlights & Notes** hub.

## v0.9.6 — App-Wide UI Overhaul

- **Modern Flat 2.0 UI & 6 App UI Themes**: **Midnight Violet**, **True OLED Black**, **Slate Indigo**, **Warm Sepia Dark**, **Graphite**, and **Forest Sage** with live chrome preview.
- **Categorized 4-tab Settings with instant auto-apply**: Organized into **Reading**, **Display**, **Library**, and **System** with live contextual right-pane previews.
- **Procedural covers & floating toasts**: Editorial book-jacket covers for coverless books, filter/shelf/sort pill chips, branded sidebar, subscreen breadcrumbs, and non-overlapping floating toasts.

## v0.9.5 — Library View Customization

- **Adjustable Library grid & List view**: 3-, 4-, or 5-column cover grids, optional cover-only mode (hide titles below artwork), and a detailed single-column List view.

## v0.9.4 — Library, Storage & Transfer

- **Local Wi-Fi book uploader**: Built-in LAN HTTP server (`http://<vita-ip>:8080`) for drag-and-drop `.epub`/`.txt` uploads from any browser with optional shelf assignment.
- **Multi-partition import & auto-scan**: Browse `ux0:`, `uma0:`, `imc0:`, and `grw0:`, recursively import book folders, and auto-scan `ux0:data/NovelReader/books/` (with `ignored.txt` support).
- **Custom shelves / tags & in-app VPK download**: Up to 32 custom shelves (`shelves.txt`) and one-click GitHub Releases VPK download to `ux0:data/NovelReader/updates/`.

## v0.9.3 — Home Dashboard & Async Loading

- **2×2 Home hub**: Continue Reading hero card, Reading Stats (`stats.txt`), Recently Read shelf, and Quick Bookmark resume card.
- **Async book/chapter loading & off-thread reflow**: Dedicated background loader with CPU-only FreeType measurement, `Circle` cancellation, and anti-flicker spinner.

## v0.9.2 — Typography & E-Reader Core

- **True Bold/Italic & custom fonts**: Bundled Literata & Atkinson Hyperlegible Next Regular/Bold/Italic/BoldItalic faces (plus FreeType outline synthesis fallback) and custom `.ttf`/`.otf` families in `ux0:data/NovelReader/fonts/`.
- **Paragraph typography & TXT auto-chapters**: Text justification, first-line indent, paragraph spacing, and automatic chapter detection for English and CJK `.txt` novels.

## v0.9.1 — Reading Comfort & Quick Controls

- **Keep-awake & suspend handling**: Prevents auto-suspend during TTS narration and downloads; flushes progress and pauses narration on sleep.
- **Night dimmer, blue-light filter & `Triangle` Quick-HUD**: Software dimmer (`15%–75%`), warm amber tint (`Warm`/`Amber`/`Deep`), progress scrubber, and CJK-aware reading time left.

## v0.9.0 — PS Vita Hardware & System Polish

- **System status strip, confirm button & rear touch**: 12h/24h clock, battery %, Wi-Fi state, automatic/overridable Cross/Circle confirm button, and opt-in rear touchpad page turns with accidental-touch guards.
