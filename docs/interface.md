# Interface reference

[README](../README.md) · [Controls](controls.md) · [Library and online novels](library-and-online.md)

This describes the implemented native interface. The
[frontend](../src/main.cpp), [shared geometry](../include/ui.hpp), and
[visual primitives](../src/vita_ui.cpp) are the rendering and interaction sources
of truth.

## Shared layout

NovelReader renders at **960 × 544**. Home, Library, Bookmarks, Settings, and About
share a five-destination sidebar with an active accent bar and an `L`/`R` switch
hint. Subscreens use a top application bar with contextual breadcrumbs; Reader
can hide its bars for immersive reading. A right-aligned status strip displays
the Vita's local clock (12h/24h), battery percentage and charging state (hidden
when unavailable, such as on PSTV), and Wi-Fi state once online networking is
active.
The interface uses a **Modern Flat 2.0** design language with six selectable App UI Themes (**Midnight Violet**,
**True OLED Black**, **Slate Indigo**, **Warm Sepia Dark**, **Graphite**, and **Forest Sage**), tonal flat cards with 1px hairlines, pill-shaped buttons, crisp solid focus rings, floating bottom-center toasts, and
filled Vita controller hints.

D-pad/stick focus stays within screen content or the active modal. L/R and touch
select sidebar destinations. Footer hints provide physical shortcuts and touch
targets without joining D-pad focus. Disabled controls are skipped. Popups isolate
input and restore the underlying screen when dismissed.

Startup displays a flat themed splash with the logo, version pill, and a progress bar with task labels.
It loads collection metadata and prepares the sidebar screens before showing Home.
Preloading uses saved cover thumbnails. Missing thumbnails and further bookmark
excerpts continue loading when their screens become visible.

## Screens

| Screen | Current behavior |
| --- | --- |
| Home | Pure flat editorial dashboard with four crisp cards: Continue Reading hero card, 2×2 Reading Stats card, Recently Read shelf (up to 3 additional books), and Quick Bookmark resume card |
| Library | Filter/shelf/sort pill chips, flat minimal editorial covers for coverless books, frameless customizable cover grid (3, 4, or 5 columns with optional cover-only mode) or detailed List view; pill Add Book button opens Import books/Online novels/Wi-Fi upload; Search, Filter/View, and Options shortcuts are in the footer |
| Book details | Frameless cover, title, inline format pill & author, recessed description panel, flat metadata sidebar (progress, last-read time, chapters, format/offline count, shelf pills), and pill reading/chapters actions |
| Online details | Shared details layout, scrollable description, offline count, library membership pill, and pill reading/chapter/download/refresh actions |
| Chapters | Frameless cover with progress bar, five flat rows with active accent bar and status pills (`Reading`, `Done`, offline/lock icons), numeric Jump, and an EPUB Sections view for nested table-of-contents entries |
| Illustrations and viewer | Four-entry illustration lists; separate fit/zoom/pan viewer, plus inspection of images directly from Reader |
| Bookmarks | Segmented **Bookmarks** / **Highlights & Notes** hub showing three flat cards per page with miniature cover thumbnails, accent or highlight-color stripes, note previews, chapter pills, and jump-to-passage actions |
| Settings | Twenty-four preferences organized into a flat segmented 4-tab bar (**Reading**, **Display**, **Library**, **System** — switch with `Triangle`/`Square` or touch) that auto-apply immediately, with flat toggles, 6 UI theme swatches, 4 highlight color swatches, flat sliders, and contextual right-pane live previews (Typography + layout mode, mini Library layout, Vita hardware), plus Back and Reset |
| About | Open centered logo, version pill, author credit, and a single row of pill Check for Updates, Credits, and pageable License actions |

Missing covers use a title-card fallback. Missing fonts fall back to the Vita
system font and produce a startup notice. The packaged
[fonts and fallback behavior](../assets/fonts/README.md) are documented separately.

## Reader preferences

| Preference | Choices |
| --- | --- |
| App theme | Midnight Violet, True OLED Black, Slate Indigo, Warm Sepia Dark, Graphite, Forest Sage (live chrome preview) |
| Typeface | Literata, Atkinson Hyperlegible Next, Vita system font, or custom `.ttf`/`.otf` families in `ux0:data/NovelReader/fonts/` |
| Reading layout | Single page (Landscape), Two-column 3D book spread (with spine gutter and progress-weighted page stacks), Portrait 90° CCW (D-pad bottom), Portrait 90° CW (D-pad top) |
| Auto-scroll speed | 1–10 (smooth 60 fps sub-pixel vertical scroll in Single/Portrait; timed auto-spread-turn in Two-Column Book) |
| Auto-scroll next ch. | Off, On (advance automatically to next local/cached chapter at chapter end) |
| Highlight color | Yellow, Green, Blue, Pink (4-color inline highlights with optional 256-char UTF-8 text notes stored in companion `.ann` files) |
| Font size | 22, 24, 26, 28, and 30 px |
| Line spacing | Three levels |
| Page theme | Night, Paper, Sepia, OLED, OLED Night |
| Page effect | Page Curl, Slide and Fade, None |
| Margins | Narrow, normal, and wide |
| Status bar | Standard (top bar + Reader chrome), Always (also subtle pill in immersive mode), Off |
| Confirm button | Auto (matches Vita system assignment), Cross, Circle |
| Rear touch | Off, Page turns, Reversed |
| Night dimmer | Off, 15%, 30%, 45%, 60%, 75% (software darkness overlay) |
| Blue-light filter | Off, Warm, Amber, Deep (warm amber screen tint) |
| Text alignment | Left, Justified |
| Paragraph indent | Off, Small, Medium (first-line indentation; skips headings, lists, and pre-indented text) |
| Paragraph spacing | Tight, Normal, Relaxed |
| Auto-scan books | Off, On (auto-discover books placed in `ux0:data/NovelReader/books/`) |
| Library view | Grid, List |
| Library grid size | 3 columns, 4 columns, 5 columns |
| Cover titles | Show, Hide (title and progress below artwork in Grid view) |

**Find in book** searches local and downloaded text without contacting a source.
Results include a passage preview and retain the first 256 matches. Latin ASCII
letters match regardless of case. Other characters match as typed. EPUB links
can jump to sections and footnotes within readable spine documents.

New settings default to Literata and Page Curl, with reading bars shown.
Existing saved preferences are retained. Apply commits the preview; Cancel
restores the last committed settings; Reset previews reading defaults until Apply.
Settings opened from Reader returns to reading after Apply. Settings opened from
the sidebar stays open after Apply.

Page Curl folds the full screen from the bottom-right for forward turns and the
bottom-left for backward turns. Horizontal drags preview a turn and settle forward
or back on release; vertical drags scroll to a line. The center tap toggles reading
bars while preserving the text/image anchor. Menus overlay the page without
reflowing it. See [controls](controls.md) for all button and touch mappings.

## Validation boundary

[Frontend tests](../tests/frontend_tests.cpp),
[UI tests](../tests/vita_ui_tests.cpp), and
[font tests](../tests/vita_font_tests.cpp) exercise native dispatch, layout rules,
geometry, and font routing through stubs. They do not establish on-device visual
quality. Review actual font rasterization, clipped long titles, themes, focus,
image rendering, and page effects on a Vita; see
[hardware validation](performance.md#hardware-validation).
