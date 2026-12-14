# NovelReader for PS Vita

[![Platform: PS Vita](https://img.shields.io/badge/platform-PS%20Vita-003791)](https://vitasdk.org/)
[![Version: 1.0.0](https://img.shields.io/badge/version-1.0.0-6d28d9)](CHANGELOG.md)
[![License: MIT](https://img.shields.io/badge/license-MIT-2ea043)](LICENSE)

NovelReader is a native, open-source PS Vita homebrew app for reading **Unicode TXT** books, **DRM-free EPUBs**, and **downloaded web novels**—built for comfortable offline reading with modern typography, illustrations, highlights, dictionary lookups, and offline text-to-speech.

[Installation](#installation) · [Highlights](#highlights) · [Quick Start](#quick-start) · [Essential Controls](#essential-controls) · [Building](#building-from-source) · [Documentation](#documentation)

---

## Highlights

- **Local & Online Reading**: Read `.epub` (with inline PNG/JPEG illustrations, zoom/pan, TOC & footnotes) and `.txt` (with automatic English/CJK chapter detection), or browse and download chapters from built-in and custom user `.lua` online sources with batch new-chapter checks and unread badges.
- **Five Reading Layouts & Hands-Free Comfort**: Switch between **Single Page**, **Two-Column 3D Open Book**, locked **Portrait (90° CCW / CW)**, and **Follow Orientation**, plus smooth **Auto-Scroll**, software **Night Dimmer**, **Blue-Light Filter**, and a **`Triangle` Quick-HUD**.
- **Typography & Themes**: True Bold/Italic faces (**Literata**, **Atkinson Hyperlegible Next**, Vita firmware fonts, or your own `.ttf`/`.otf` fonts), justification, indentation, **6 App UI Themes** (including True OLED Black), and **5 Page Themes**.
- **Highlights, Notes & Hybrid Dictionary**: Long-press (or press `Select`) for 4-color passage highlights, UTF-8 notes, and instant word definitions via offline **StarDict** dictionaries or optional online lookup with local caching.
- **Offline & Multilingual Read Aloud (TTS)**: Built-in English narration with synchronized sentence highlighting, a floating **TTS Mini-Player**, sleep timer, support for external English & multilingual `.flitevox` voices, and a toggle to completely disable TTS.
- **Effortless Library & Transfers**: Customizable Grid/List views, custom Shelves/Tags, multi-partition import (`ux0:`, `uma0:`, `imc0:`, `grw0:`), `books/` auto-scan, a built-in **Wi-Fi Upload** web interface, and in-app GitHub Releases VPK downloads.

See [CHANGELOG.md](CHANGELOG.md) for the full version history.

---

## Installation

1. Download `NovelReader.vpk` from [Releases](https://github.com/basitalitech/NovelReader/releases) (or [build from source](#building-from-source)).
2. Transfer the VPK to your PS Vita via [VitaShell](https://github.com/TheOfficialFloW/VitaShell) (USB or FTP) and install it.
3. Launch **NovelReader** from LiveArea.

To update later, open **About → Check for Updates** to download the latest stable VPK straight to `ux0:data/NovelReader/updates/` for installation in VitaShell.

---

## Quick Start

- **Add local books**: Open **Library → Add Book → Wi-Fi upload** (`http://<vita-ip>:8080`) to drag and drop `.epub`/`.txt` files from any browser, copy books into `ux0:data/NovelReader/books/` for automatic detection, or browse storage via **Import books**.
- **Read online novels**: Open **Library → Add Book → Online novels** to browse sources, add favorites, and download chapters for offline reading.
- **Customize**: Open **Settings** (or `Start → Reader Settings`)—changes save and apply immediately across **Reading**, **Display**, **Library**, and **System**.
- **Built-in guide**: Open **Welcome to NovelReader** in Library for an in-app walkthrough (you can hide or re-show it anytime via its Options menu or **Settings → Library → Welcome guide**).

---

## Essential Controls

| Context | Controls |
| --- | --- |
| **Main navigation** | D-pad / sticks move focus · `Cross` confirms · `Circle` goes back · `L`/`R` switches sidebar tabs |
| **Library** | `Cross` opens details · `Square` searches · `Triangle` sorts, filters & changes layout · `Start` opens Options |
| **Reader** | `Left`/`Right` turns pages · `Up`/`Down` scrolls by line · `L`/`R` switches chapters · `Cross` opens Chapters · `Square` bookmarks · `Triangle` opens Quick-HUD · `Select` runs your chosen shortcut (Word selection / Dictionary / Bookmark) · `Start` opens Reading controls |
| **Touch** | Edge taps & horizontal drags turn pages · center tap toggles immersive mode · long-press selects words/sentences · optional rear touchpad page turns in Settings |

*Note: Confirm/Cancel automatically matches your Vita's system setting (Western `Cross` or Asian `Circle`) and can be overridden in Settings.* For full mappings, see [docs/controls.md](docs/controls.md).

---

## Building from Source

Requires **CMake 3.16+**, a C++14 toolchain, and [VitaSDK](https://vitasdk.org/) (all core C/C++ third-party libraries are vendored—no downloads during build).

```sh
export VITASDK=/usr/local/vitasdk
export PATH="$VITASDK/bin:$PATH"

cmake -S . -B build/vita -DCMAKE_BUILD_TYPE=Release -DNOVELREADER_PROFILE=OFF
cmake --build build/vita -j$(nproc)
```

This produces `build/vita/NovelReader.vpk` (Title ID `NVRD00001`, version `01.00`). For host unit tests, SDK library lists, profiling, and IntelliSense setup, see [docs/building.md](docs/building.md).

---

## Documentation

- [Controls](docs/controls.md) — full button, stick, front/rear touch, Portrait, and modal mappings.
- [Interface & Preferences](docs/interface.md) — screens, themes, and all 31 settings.
- [Library, Formats & Online Novels](docs/library-and-online.md) — imports, Wi-Fi upload, shelves, format limits, custom `.lua` sources, and saved data paths.
- [Offline Narration (TTS)](docs/text-to-speech.md) — built-in voice, external `.flitevox` voices, and implementation details.
- [Building & Development](docs/building.md) — VitaSDK requirements, 18 host test suites, and source layout.
- [Performance & Validation](docs/performance.md) — resource bounds, profiling, and hardware QA.
- [Fonts & Language Coverage](assets/fonts/README.md) · [Third-Party Notices](third_party/README.md) · [Changelog](CHANGELOG.md).

---

## License & Credits

NovelReader is open-source software released under the [MIT License](LICENSE) — free to use, fork, and modify with attribution.

Developed by **basitalitech** using VitaSDK, vita2d, FreeType, Inter, Literata, Atkinson Hyperlegible Next, TinyXML-2, minizip/zlib, Lua, curl, Mbed TLS, Flite, and Mozilla's CA bundle. Full upstream licenses are in [third_party/README.md](third_party/README.md) and packaged under `app0:/licenses/` and `app0:/fonts/`.
