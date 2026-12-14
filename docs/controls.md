# Controls

[README](../README.md) · [Interface](interface.md) · [Library and online novels](library-and-online.md)

Button names use the Vita's labels. By default (**Confirm button: Auto**),
NovelReader follows your Vita's system confirm assignment (`Cross` on Western
consoles, `Circle` on Japanese/Asian consoles), and updates all on-screen button
hints to match. You can override this to **Cross** or **Circle** in Settings
(changes apply immediately). In this guide, **Cross** refers to
Confirm and **Circle** refers to Back/Cancel. **Start** opens Options, or Reading
controls in the reader. Home and About have no Options menu.

## Navigation and menus

- D-pad and either stick move focus within content. On Home, Library, Bookmarks,
  Settings, and About, **L/R** switches sidebar destinations once per press.
- Sidebar destinations and visible footer hints accept touch. They are outside
  D-pad focus; use their labeled button shortcuts or tap them.
- In popups, **Up/Down** selects enabled rows and **Cross** confirms. **Circle**
  returns to a parent submenu or closes the popup; **Start** closes the entire stack.
  Tap a row to activate it, the submenu arrow to go back, or outside to dismiss.
- Dialogs and the system keyboard own input while open. Error dialogs offer
  Dismiss and Retry when available; multi-page messages use Left/Right or their
  Previous/Next buttons. Background actions are blocked.

## Screen mappings

| Screen | Controls |
| --- | --- |
| Home | Cross resumes the recent available book, or opens Library if none exists |
| Library | In Grid view, Left/Right moves across row boundaries and Up/Down moves one row. In List view, Up/Down moves one book and Left/Right jumps by page. Cross opens details or Add Book. Square searches titles, Triangle opens Sort, Filter & View, Start opens Options (including View and layout), and Circle clears an active search before returning Home |
| Import browser | Cross opens a folder or toggles a book; Square imports the selection; Start → Import folder (recursive) imports a subfolder tree; Triangle refreshes; Circle goes to parent, storage list (`ux0:`, `uma0:`, `imc0:`, `grw0:`), then Library |
| Wi-Fi upload | Displays the local `http://<vita-ip>:8080` upload address and live transfer progress; Circle stops the server and returns to Library |
| Local book details | Cross opens the selected action. Square manages Shelves / Tags. Locate file appears when an imported TXT or EPUB is missing. For the built-in Welcome guide, Start → Hide welcome guide hides it from Library. Circle returns to Library |
| Bookmarks | Triangle/Square or tap switches between **Bookmarks** and **Highlights & Notes**; Cross opens the saved passage or highlight; Start opens Options (Remove bookmark, or Delete note / Delete highlight with confirmation); Circle returns to the caller |
| Reader | Left/Right turns pages (or spreads in Two-Column Book mode); Up/Down steps by line (or adjusts Auto-scroll speed when Auto-scroll is active); Cross opens Chapters; Square toggles a bookmark at the current position; Triangle opens the Quick-HUD; Select triggers your configured shortcut in **Settings → System → Select button** (**Word selection** default, **Dictionary**, or **Go to bookmark**); Start opens Reading controls (including Highlights & Dictionary, Bookmarks, Auto-scroll, and Reading layout); Circle saves and returns to Library or online chapters |
| Reader Quick-HUD | Up/Down selects Scrubber, Night dimmer, Blue-light filter, or Quick actions (TTS, Reading bar, Auto-scroll, Highlight, Settings); Left/Right scrubs pages or adjusts sliders; L/R jumps chapters (or 10% in TXT); Cross confirms or activates; Select undoes a scrub jump; Circle or Triangle closes |
| Passage Selection | Entered via long-press (`Hold`) on text, Quick-HUD → Highlight, or Start → Highlights & Dictionary → Highlight passage. Start (or tapping the `Word \| Sentence` toggle) switches between Word and Sentence modes; Left/Right steps by word/CJK cluster (or moves the active handle in Sentence mode); Up/Down steps by line; L/R selects the Start/End handle (and enters Sentence mode from Word mode); Square (or tapping a color swatch) picks highlight color; Select looks up the word in the dictionary; Triangle saves and opens the Vita keyboard for a note; Cross saves/updates immediately; Circle cancels. Selecting an existing highlight also exposes a **Delete** button on the bar |
| Portrait Mode (90° CCW / CW) | D-pad, analog sticks, front touch taps/drags, and rear touchpad zones automatically remap to match your vertical handheld orientation while keeping L/R chapter navigation consistent |
| Reader shoulders | L/R changes chapters in EPUB, online, and multi-chapter TXT books; for single-chapter TXT, turns pages |
| Chapters | Up/Down selects across pages; Left/Right browses five entries; Cross opens; Square switches between Chapters and EPUB Sections when available; Triangle jumps by chapter number; Circle returns |
| Illustrations | Up/Down selects; Left/Right browses four entries; Cross views; Circle returns to Chapters |
| Image viewer | Cross zooms in; Square zooms out; Triangle fits; D-pad pans; L/R selects the previous/next illustration; Circle returns to the opening screen |
| Settings | Up/Down selects a row; Left/Right adjusts (auto-applies immediately); Cross toggles On/Off switches; Triangle/Square switches category tabs (Reading, Display, Library, System); Start opens Options (Next category, Reset all settings, Back); Circle returns (reflowing Reader if needed); Select resets defaults |
| Online sources | Up/Down selects; Cross opens the catalog; Circle returns to Library |
| Online catalog | Directions select/page; Cross opens details; Square searches; Triangle loads next page or reloads; Select returns to the initial catalog; Circle returns to Sources |
| Online details | Cross activates the focused reading/chapter/download/refresh action; Up/Down scrolls a focused description; Square adds to Library; Select starts/resumes reading; Triangle refreshes chapters; Circle returns |
| Online chapters | Directions select/page; Cross reads; Square downloads the selected chapter; Select downloads all public chapters; Triangle refreshes; Circle returns to details |
| Online request | Circle cancels; download cleanup after removal has no Cancel action |
| About | Directions select Check for Updates, Credits, or License; Cross activates; Circle returns Home |

On the normal reading page, **Triangle** opens the **Quick-HUD** (in both standard
and immersive modes), and tapping the reader progress strip opens it directly on the
page scrubber. Bookmarks has no Square-delete shortcut, and Library has no
Select-online shortcut.

## Analog sticks

On text pages, either stick turns pages horizontally and moves by line vertically.
When an illustration is visible in Reader, the sticks are reserved for image
controls: **right stick up** enters inspection, **right stick up/down** zooms,
and **left stick** pans. Right stick down to fit, Triangle, Circle, or a tap can
leave inspection. D-pad and shoulder buttons retain their reader actions.

In the separate image viewer, the **left stick pans** and the **right stick
up/down zooms**. D-pad still pans in fixed steps. Zoom ranges from fit to 4×.

Directional repeat starts after 350 ms, then repeats every 140 ms. Confirm,
cancel, and sidebar switching do not repeat. After a screen or modal transition,
release buttons and return sticks to center before using them again. Opposing
shoulders together have no shortcut.

## Front touchscreen

| Area | Gesture |
| --- | --- |
| Sidebar, footer, buttons, lists | Tap an enabled target to activate its labeled action |
| Library | Tap a cover or list row for details. Drag vertically to scroll |
| Paged lists and Bookmarks | Tap an entry; swipe to browse pages |
| Reader body | Tap left/right zones to turn pages; tap an existing highlight to inspect/edit its note, color, or delete; tap center to show/hide reading bars (or pause/resume Auto-scroll when active); tap progress strip to open Quick-HUD |
| Reader Quick-HUD | Drag or tap the Progress or Night dimmer sliders; tap left/right on Blue-light filter; tap TTS, Reading bar, Auto-scroll, Highlight, or Settings pills; tap outside to close |
| Reader body | Drag horizontally to preview a page turn, then release to complete or settle back; drag vertically to scroll and settle onto a line |
| Reader body | Hold and release on text to open the Unified Word ↔ Sentence Selection bar for dictionary lookup, highlighting, notes, or deleting an existing highlight |
| Reader illustration | Tap to inspect; drag/pinch to pan/zoom; tap to return |
| Image viewer | Drag to pan; pinch to zoom; tap the image to toggle fit/2× |
| Settings | Tap category tabs (Reading, Display, Library, System), toggle switches, selectors/sliders, or swipe horizontally on a row (changes auto-apply); tap footer Back, Category, or Reset |

Tap release must remain on the original target. Swiping does not activate the row
under the finger. Physical button/stick input takes priority over touch.

## Rear touchpad (optional)

Rear touch is **Off** by default (the back touch panel is not sampled). Enable
**Page turns** or **Reversed** in Settings to tap the left or right rear touchpad
zones while reading text pages.

To prevent accidental turns while gripping the Vita, rear touch enforces:

- **Active zones only**: Ignores the outer 10% grip edges, top 10%, bottom 20% palm
  area, and center 30% dead zone. Panel bounds are calibrated via `SCE_TOUCH_PORT_BACK`
  for both PCH-1000 and PCH-2000 hardware.
- **Single-finger deliberate taps**: Multi-touch grips, micro-glitches (< 40 ms),
  resting fingers (> 350 ms), and drifting touches (> 36 px) are ignored.
- **Input priority & bounce cooldown**: Physical buttons, analog sticks, front touch,
  illustration inspection, popups, and screen transitions suppress rear touch with a
  250 ms cooldown; valid turns enforce a 300 ms bounce cooldown.

## Verification

[Input tests](../tests/controls_tests.cpp) and
[frontend tests](../tests/frontend_tests.cpp) cover dispatch, focus, modal ownership,
return state, repeat/held input, and touch boundaries. SDK input, keyboard, and
rendering calls are mocked in the frontend harness. Touch calibration, gesture
feel, IME behavior, and rendering still require checks on Vita hardware; see the
[validation checklist](performance.md#hardware-validation).
