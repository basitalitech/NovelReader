# Library and online novels

[README](../README.md) · [Controls](controls.md) · [Interface](interface.md)

## Importing local books

Open **Library → Add Book → Import books**, browse mounted user storage (`ux0:`, `uma0:`, `imc0:`, `grw0:`), toggle supported files
with Cross or a tap, then press **Square / Import selected**. Selections persist while browsing
folders. The last directory is remembered for the session. Circle moves to the
parent folder, then the storage list, then Library. To import an entire folder tree,
highlight or open a subfolder and choose **Options → Import folder (recursive)**.

Mounted user partitions (`ux0:`, `uma0:`, `imc0:`, `grw0:`) are exposed by the importer while
system partitions are excluded. Listing is limited to 20,000 entries per folder, and
recursive import traverses up to 16 levels deep (2,000 folders max). Dot-prefixed entries and unsupported files are
excluded. TXT, EPUB, and saved `.nvr` indexes can be imported; importing an index
does not copy or relocate its chapter cache.

Import records file references and leaves originals in place. With **Settings → Auto-scan books** enabled
(default), `.txt` and `.epub` files placed in `ux0:data/NovelReader/books/` (excluding `Online/`) are
automatically added on launch, or on demand via **Library → Options → Scan books folder**. Removing a
local book inside `books/` records it in `ux0:data/NovelReader/ignored.txt` so it is not re-added automatically
unless you re-import or re-upload it. Same-named
books in different folders have separate identities. If you move or rename an
imported TXT or EPUB, open its library details, choose **Locate file**, and select
the moved book. This transfers its reading position, bookmarks, and shelf tags. The replacement
must have the same format and be outside the current library.

## Local Wi-Fi book uploader

Open **Library → Add Book → Wi-Fi upload** to start NovelReader's built-in HTTP server on your local Wi-Fi
network (`http://<vita-ip>:8080`, falling back to `8081`–`8085` if occupied). Open that address in any
desktop or mobile browser on the same Wi-Fi to drag and drop `.epub` or `.txt` files (up to 32 MiB each)
and optionally pick a custom shelf. Uploaded books are validated, saved non-destructively to
`ux0:data/NovelReader/books/`, and added to your Library automatically. The Vita stays awake while the
uploader screen is open; press **Circle** to stop the server and return to Library.

## Custom shelves and tags

Create up to 32 custom shelves from **Library → Triangle → Shelves** or **Library → Options → Shelves / Tags**.
Assign a book to one or more shelves from **Book details → Square (Shelves)** or **Options → Shelves / Tags**.
Shelves compose with sorting, reading status filters, and title search, and persist in `ux0:data/NovelReader/shelves.txt`.

Metadata is retained across screen visits. **Triangle / Refresh folder** in the
import browser rereads that directory and refreshes metadata for imported books
there. Restart reloads library metadata. Missing or unreadable members remain
visible with an error.

## Reading status and bookmarks

Library supports title search, Title/Recently read/Reading progress sorting,
and All books/Reading/Finished filters. Preferences persist across launches.
Reading includes started books; Finished means the final page was displayed.
Going back to earlier pages changes the status. EPUB percentages weight chapters
equally; TXT progress uses normalized text offsets. The bundled guide appears
last under All books and is excluded from Reading/Finished.

Each book has one reading position and up to 128 bookmarks. Existing single
bookmarks carry over. The reader's `Select` shortcut is configurable in
**Settings → System → Select button** (**Word selection** default, **Dictionary**,
or **Go to bookmark**).
Layout changes reflow around the reading anchor. The Bookmarks screen shows a passage when its chapter is
locally available and uses the normal download/retry flow for missing online
chapters.

## Online sources and downloads

The packaged Lua adapters support **Novgo**, **Asura Novels**, and **Beast Novels**.
Asura's adapter covers novels, not comics. Enter through **Library → Add Book →
Online novels**, or Library's **Start → Add a new book → Online novels** submenu.

1. Browse or search a catalog with Square.
2. Open a novel for its description, reading action, chapters, and download actions.
3. Press **Square / Add to Library** to save a favorite. Browsing and downloading
   do not automatically add one.
4. Read a chapter, download the selected chapter with Square in the chapter list,
   or use Select / Download all for public chapters.

Under **Options → Download chapter range**, choose 5, 10, or 25 chapters starting
at the selected chapter or your saved chapter on the novel screen. Locked
chapters are skipped. **Clear downloaded chapters** removes chapter files and
keeps the favorite, artwork, reading position, and bookmarks.

Reading fetches a missing chapter before opening it. Successfully cached chapters
work offline. Requests run on one background worker. Downloads are sequential;
errors and cancellation retain completed chapters. Retry skips valid cached text,
but restarts an interrupted individual chapter. Cancellation during connection
setup can wait for the network timeout.

Cover artwork is optional and cached separately. Failed artwork downloads leave
the novel readable. Refresh chapters can obtain covers for older favorites.
Online chapter text is plain UTF-8 with paragraph breaks; remote inline images,
account login, paid chapters, and browser-verification bypasses are not supported.
Locked chapters are skipped by Download all.

Sources can change their HTML/API, restrict search, or become unavailable. Errors
offer Retry when appropriate. HTTPS uses certificate and hostname verification
with the packaged CA bundle; check Wi-Fi and the Vita's date/time when diagnosing
connection failures. Limits include 4 MiB per response, 2 MiB per chapter text,
20,000 chapter entries, and 400 chapter-list pages per novel.

## Batch "Check for New Chapters" & Unread Badges

- Open **Library → Options (`Start`) → Check for new chapters** (or press **Triangle** on the **Online novels** screen) to refresh every online novel in your Library sequentially in the background while keeping the Vita awake.
- One failing or unavailable source does not stop the batch; completed updates are saved atomically and summarized at the end, and **Circle** cancels cleanly while keeping already-checked updates.
- Online novel covers display an **accent `+N` badge** when new chapters have been discovered (cleared once you open the novel) and a **subtle unread chapter count pill** (`N`) while unread chapters remain beyond your current chapter. If a previously finished novel gains new chapters, its progress recalculates automatically.

## External User `.lua` Sources

Place custom Lua source adapters in `ux0:data/NovelReader/sources/<id>.lua` (lowercase ASCII `[a-z0-9_-]`, max 32 chars, max 128 KiB). Dropping a script with the same filename as a built-in source (for example `novgo.lua`) overrides the built-in adapter without rebuilding the VPK. Press **Square** (**Reload**) on **Online novels** to hot-reload scripts, and open **Options (`Start`) → Source errors** if any custom script fails validation.

Each external `.lua` file must return a table `{ name, home, hosts, run }`:

```lua
return {
  name = "My Novel Site",
  home = "https://example.com",
  hosts = { "https://api.example.com" }, -- optional extra HTTPS prefixes (up to 8)
  run = function(op, url, query)
    if op == "browse" then
      local html = get(url ~= "" and url or home .. "/latest")
      return { items = common.links(html, home, "^https://example%.com/novel/[^/]+$", false), next = common.next(html, home) }
    elseif op == "chapters" then
      local html = get(url)
      return {
        title = common.text(html, "h1"),
        cover = common.cover(html, home),
        items = common.links(html, home, "^https://example%.com/novel/[^/]+/ch%-%d+$", true)
      }
    end
    local body = common.first(get(url), "div", "class", "chapter-content")
    assert(body and #body.text > 0, "Chapter text unavailable.")
    return { text = body.text }
  end
}
```

External scripts run in the same sandbox as built-in adapters (no `io`/`os`/`package`/`debug`/`load`, 24 MiB memory cap, 30M instruction cap, max 2 HTTPS requests per call, restricted strictly to declared `home` and `hosts`). If you later remove an external `.lua` file, previously downloaded chapters remain readable offline.

## Supported formats and limits

| Format | Support and limits |
| --- | --- |
| Unicode TXT | UTF-8 (optional BOM), UTF-16 LE/BE (BOM required); case-insensitive `.txt` extension; Unix, Windows, and classic Mac line endings; 8 MiB input and normalized UTF-8 limit; automatic English & CJK chapter detection |
| DRM-free EPUB | Case-insensitive `.epub` extension; stored/deflated ZIP entries; up to 512 MiB per archive and 4,096 spine chapters; 2 MiB per chapter document and resulting text; headings, emphasis, paragraphs, footnotes, and inline PNG/JPEG illustrations |
| Downloaded web novels | App-generated `.nvr` index plus its chapter cache; up to 20,000 chapter entries per novel |
| Illustrations and covers | PNG and JPEG; image bytes and dimensions are bounded before decoding |

PDF, encrypted EPUB chapter content, publisher-embedded EPUB fonts, full CSS layout, and complex-script/RTL shaping are not supported. See [language coverage and custom fallback fonts](../assets/fonts/README.md).

## Saved data and removal

| Location | Contents |
| --- | --- |
| `ux0:data/NovelReader/library.txt` | Imported membership and online favorites |
| `ux0:data/NovelReader/shelves.txt` | Custom shelves / tags and book assignments |
| `ux0:data/NovelReader/ignored.txt` | Books removed from Library that should be skipped by `books/` auto-scan |
| `ux0:data/NovelReader/stats.txt` | Active reading time (today/total) and pages-turned statistics |
| `ux0:data/NovelReader/fonts/` | Optional custom `.ttf`/`.otf` reading fonts and `fallback.ttf`/`fallback.otf` |
| `ux0:data/NovelReader/voices/` | Optional external English or multilingual `.flitevox` TTS voices |
| `ux0:data/NovelReader/dicts/` | Optional offline StarDict dictionaries (`.ifo`/`.idx`/`.dict`/`.dict.dz`) and local lookup `cache.txt` |
| `ux0:data/NovelReader/sources/` | Optional external user `.lua` online source adapters |
| `ux0:data/NovelReader/updates/` | Verified release `.vpk` packages downloaded from GitHub Releases |
| `ux0:data/NovelReader/settings.txt` | Reader, display, library, and system preferences (`NRS4`) |
| `ux0:data/NovelReader/progress/` | Per-book reading position, bookmarks, and companion `.ann` highlights/notes |
| `ux0:data/NovelReader/thumbnails/` | Reusable Library and Home cover thumbnails. Missing or stale thumbnails rebuild from the originals |
| `ux0:data/NovelReader/books/Online/` | Online indexes, cached covers, and hidden chapter directories |

Local books can live elsewhere on `ux0:`; the library index refers to those paths.
Online `.nvr` indexes, their `.cover` files, and hidden `.chapters` directories
must stay together. Back up the app data directory **and** externally located
books, preserving hidden directories and paths. Stable cached chapter paths let
online progress follow chapter reordering; a removed bookmarked chapter disables
that bookmark.

**Options → Remove from library** asks for confirmation. For a local book it
removes membership, saved progress, and its bookmark, leaving the original file.
For an online favorite it also deletes the downloaded index, artwork, and chapters.
The bundled guide cannot be deleted, but can be hidden or re-shown anytime via its
**Book Details → Options (`Start`) → Hide welcome guide** menu or **Settings → Library → Welcome guide**.
A damaged library index is reported and is not silently overwritten by an add operation.
