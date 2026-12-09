# Bundled fonts

[README](../../README.md) · [Interface](../../docs/interface.md) ·
[Third-party notices](../../third_party/README.md)

These unmodified static TrueType fonts and their SIL Open Font License 1.1
notices are included in the Vita package. Checksums are recorded in
[SHA256SUMS](SHA256SUMS). The app does not download fonts at build time or startup.

| Family | Included faces | Upstream revision | License |
| --- | --- | --- | --- |
| Source Sans 3 | Regular, Semibold | [Adobe Source Sans](https://github.com/adobe-fonts/source-sans/tree/87b37a2daaed80fcb8e8ccb0085c4d72ddade12e/TTF) | [OFL](SourceSans3-LICENSE.md) |
| Literata | Regular, Bold, Italic, BoldItalic | [Google Fonts Literata](https://github.com/googlefonts/literata/tree/0c2761b727a1b3a7cffd313c37f0f5163dfc7a63/fonts/ttf) | [OFL](Literata-OFL.txt) |
| Atkinson Hyperlegible Next | Regular, Bold, Italic, BoldItalic | [Atkinson Hyperlegible Next](https://github.com/googlefonts/atkinson-hyperlegible-next/tree/7925f50f649b3813257faf2f4c0b381011f434f1/fonts/ttf) | [OFL](AtkinsonHyperlegibleNext-OFL.txt) |

Source Sans 3 supplies interface text and headings. Reader Settings selects
Literata, Atkinson Hyperlegible Next, the Vita system font, or any custom
`.ttf`/`.otf` family placed in `ux0:data/NovelReader/fonts/`. Saved reading-font
identifiers remain 0 = Literata, 1 = Atkinson, 2 = system, 3 = custom (persisted
by family name). Bold, Italic, and BoldItalic passages use dedicated font faces
when present, and fall back to FreeType vector outline synthesis
(`FT_GlyphSlot_Embolden` / `FT_GlyphSlot_Oblique`) for single-file custom fonts
and firmware faces. Publisher-embedded EPUB fonts are not loaded.

[The font renderer](../../src/vita_fonts.cpp) checks glyph coverage through
FreeType. A missing glyph first tries the other bundled faces, then an optional
user font (`fallback.ttf` or `fallback.otf`), then the Vita firmware's native
PVF OpenType fonts (`sa0:data/font/pvf/{cn0,jpn0,kr0,ltn0}.pvf`, opened lazily
on demand), and finally the firmware PGF fonts as a backup. The system reading
face uses firmware PVF fonts directly (falling back to PGF if unavailable).
Unavailable bundled fonts show a startup notice. Firmware PGF glyphs outside the
BMP use a visible replacement; a supplied TrueType/OpenType face can cover
supplementary characters.

Measurement reads horizontal metrics directly via `FT_Get_Advance` without
loading or hinting glyph outlines, backed by O(1) BMP lookup tables so large CJK
books do not thrash metric or route caches. Bundled, custom, and firmware PVF
text draw through a shared multi-page FreeType GPU glyph atlas (up to six
512 × 512 `U8_R111` pages, 1.5 MiB VRAM max) without reloading font files.
Different text lines reuse the same glyphs; complete-line textures are reserved
for Home headings, which also apply kerning. Firmware PGF backup glyphs share up
to four 512 × 512 atlas pages, and each language font opens only when needed.
Evicted atlases are released after the GPU finishes the frame. Actual
rasterization and readability need device validation;
[font tests](../../tests/vita_font_tests.cpp) and
[firmware tests](../../tests/firmware_font_tests.cpp) check metrics, routing,
language selection, and cache lifetimes through stubs.

## Language coverage and custom fallback

UTF-8 books and BOM-marked UTF-16 TXT files normalize to the same UTF-8 byte
positions, including Latin accents, Cyrillic, Greek, CJK, and supplementary
characters. Display depends on available font coverage. The reader does not
perform Arabic joining, bidirectional layout, Indic shaping, or script-specific
hyphenation and punctuation rules. Menus and the Flite voice remain English.

For additional coverage, copy a static Unicode TrueType or OpenType font you are
licensed to use to `ux0:data/NovelReader/fonts/fallback.ttf` (or `fallback.otf`),
then restart the app. It is used automatically for characters absent from the
chosen and bundled families (taking priority over firmware fonts); no settings
migration is needed. A font adds glyphs, not complex-script shaping.
The file is optional and is not downloaded or distributed by the app.
