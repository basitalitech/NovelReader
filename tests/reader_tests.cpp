#include "reader.hpp"
#include "ui.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unistd.h>

namespace
{
      void check(bool condition, const char *message)
      {
            if (!condition)
                  throw std::runtime_error(message);
      }

      void write(const std::string &path, const std::string &text)
      {
            std::ofstream file(path, std::ios::binary);
            file.write(text.data(), static_cast<std::streamsize>(text.size()));
            if (!file)
                  throw std::runtime_error("Could not write test fixture");
      }

      int columns(const std::string &text)
      {
            int width = 0;
            for (unsigned char ch : text)
                  if ((ch & 0xc0) != 0x80)
                        ++width;
            return width;
      }
}

int main()
{
      char pattern[] = "./novelreader-tests-XXXXXX";
      const auto *created = mkdtemp(pattern);
      if (!created)
      {
            std::perror("Create test directory");
            return 1;
      }
      const std::string directory(created);
      const auto fixture = directory + "/book.txt";
      const auto state = reader::progress_path(directory, "book.txt");
      const auto settings_path = directory + "/settings.txt";
      int result = 0;
      try
      {
            check(reader::is_text_book("Novel.TXT"), "Uppercase TXT extension rejected");
            check(!reader::is_text_book("Novel.epub"), "Unsupported book listed");
            check(!reader::is_text_book(".hidden.txt"), "Hidden book listed");
            for (const auto *name : {"", "folder/", "folder/.hidden.TXT", "folder\\.hidden.txt", "Novel.txt.bak"})
                  check(!reader::is_text_book(name), "Invalid TXT filename listed");
            for (const auto *name : {"", "folder/", "folder/.hidden.EPUB", "folder\\.hidden.epub", "Novel.epub.bak"})
                  check(!reader::is_epub_book(name), "Invalid EPUB filename listed");
            check(reader::is_text_book("folder\\Novel.TXT") && reader::is_epub_book("folder/Novel.EpUb"),
                  "Book extension matching changed across path separators or letter case");
            check(reader::title_from_filename("folder/My_Novel.txt") == "My Novel", "Wrong title");

            reader::Book book;
            std::string error;
            write(fixture, "\xef\xbb\xbf"
                           "Chapter 1\r\n\r\nCaf\xc3\xa9\tstory\rEnd");
            check(reader::load_book(fixture, book, error), "Valid UTF-8 book rejected");
            check(book.text == "Chapter 1\n\nCaf\xc3\xa9    story\nEnd", "BOM or line endings not normalized");

            // Both byte orders, non-Latin scripts, CRLF, and a surrogate pair.
            const unsigned units[] = {'A', '\r', '\n', 0x4e2d, 0x65e5, 0xd55c, 0x0416, 0x03a9, 0x1f600};
            const std::string multilingual = "A\n中日한ЖΩ😀";
            for (bool little : {false, true})
            {
                  std::string encoded = little ? "\xff\xfe" : "\xfe\xff";
                  const auto append = [&](unsigned unit)
                  {
                        encoded += static_cast<char>(little ? unit & 255 : unit >> 8);
                        encoded += static_cast<char>(little ? unit >> 8 : unit & 255);
                  };
                  for (auto code : units)
                  {
                        if (code > 0xffff)
                        {
                              code -= 0x10000;
                              append(0xd800 | (code >> 10));
                              append(0xdc00 | (code & 0x3ff));
                        }
                        else
                              append(code);
                  }
                  write(fixture, encoded);
                  check(reader::load_book(fixture, book, error) && book.text == multilingual, "UTF-16 multilingual decoding failed");
                  write(fixture, multilingual);
                  reader::Book utf8;
                  check(reader::load_book(fixture, utf8, error) && utf8.text == book.text, "Encoding changed normalized progress offsets");
            }
            for (const auto &invalid : {std::string("\xff\xfe\x00", 3), std::string("\xff\xfe\x00\xd8", 4),
                                        std::string("\xff\xfe\x00\xdc", 4), std::string("\xfe\xff\xd8\x00\x00\x41", 6)})
            {
                  write(fixture, invalid);
                  check(!reader::load_book(fixture, book, error), "Malformed UTF-16 accepted");
            }

            write(fixture, "\xc0\xaf");
            check(!reader::load_book(fixture, book, error), "Overlong UTF-8 accepted");
            write(fixture, "\xed\xa0\x80");
            check(!reader::load_book(fixture, book, error), "UTF-8 surrogate accepted");
            write(fixture, "\xf4\x90\x80\x80");
            check(!reader::load_book(fixture, book, error), "Out-of-range code point accepted");
            write(fixture, "\xe2\x82");
            check(!reader::load_book(fixture, book, error), "Truncated UTF-8 accepted");
            write(fixture, std::string("A\0B", 3));
            check(!reader::load_book(fixture, book, error), "Binary book accepted");
            write(fixture, " \r\n\t");
            check(!reader::load_book(fixture, book, error), "Empty book accepted");
            write(fixture, std::string(reader::max_book_bytes + 1, 'a'));
            check(!reader::load_book(fixture, book, error), "Oversized book accepted");

            auto lines = reader::wrap_text("alpha beta\n\nabcdefghij", 6, columns);
            check(lines.size() == 5 && lines[0].text == "alpha" && lines[1].text == "beta" &&
                      lines[2].text.empty() && lines[3].text == "abcdef" && lines[4].text == "ghij",
                  "Word wrapping, paragraph spacing, or long-word splitting failed");
            lines = reader::wrap_text("\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e", 1, columns);
            check(lines.size() == 3 && lines[0].text.size() == 3 && lines[2].offset == 6,
                  "UTF-8 characters split during wrapping");
            lines = reader::wrap_text(u8"e\u0301🙂‍↔️x", 1, columns);
            check(lines.size() == 3 && lines[0].text == u8"e\u0301" && lines[1].text == u8"🙂‍↔️",
                  "Forced wrapping split a combining or joined emoji sequence");
            lines = reader::wrap_text(u8"あいう、え「お」", 3, columns);
            check(lines.size() == 3 && lines.front().text == u8"あい" && lines.back().text == u8"「お」",
                  "Japanese punctuation did not stay with its adjacent text");
            lines = reader::wrap_text("ab", 0, [](const std::string &)
                                      { return 100; });
            check(lines.size() == 2, "Layout did not advance with oversized glyphs");

            // Operation counts catch the slow prefix-per-character algorithm
            // without depending on desktop speed or a mocked Vita clock.
            std::string large;
            for (int i = 0; i < 6000; ++i)
                  large += "A multilingual story with words and sentences. ";
            std::size_t measured_bytes = 0, calls = 0;
            const auto large_lines = reader::wrap_text(large, 72, [&](const std::string &value)
                                                       {
                  measured_bytes += value.size();
                  ++calls;
                  return columns(value); });
            check(measured_bytes < large.size() * 12 && calls < large.size() / 4,
                  "Large text wrapping regressed to measuring every character prefix");
            for (const auto &line : large_lines)
                  check(columns(line.text) <= 72 && large.compare(line.offset, line.text.size(), line.text) == 0,
                        "Fast wrapping changed source anchors or overflowed the line");
            const auto unbroken = reader::wrap_text(std::string(150000, 'x'), 72, columns);
            check(unbroken.size() == 2084 && unbroken.back().offset == 149976, "Long paragraph or unbroken word wrapping failed");

            const std::string story = "One evening the rain stopped and a new chapter began.";
            const auto narrow = reader::wrap_text(story, 10, columns);
            const auto wide = reader::wrap_text(story, 20, columns);
            const auto anchor = narrow[3].offset;
            const auto restored = reader::line_at_offset(wide, anchor);
            check(wide[restored].offset <= anchor &&
                      (restored + 1 == wide.size() || wide[restored + 1].offset > anchor),
                  "Reading position lost when text reflows");
            check(reader::line_at_offset(wide, story.size() + 100) == wide.size() - 1,
                  "Out-of-range progress not clamped");
            bool limited = false;
            try
            {
                  reader::wrap_text(std::string(100001, '\n'), 10, columns);
            }
            catch (const std::length_error &)
            {
                  limited = true;
            }
            check(limited, "Unbounded line allocation");

            check(reader::load_progress(state).offset == 0, "Missing progress has no default");
            check(reader::save_progress(state, {anchor, true, 7}), "Progress save failed");
            auto progress = reader::load_progress(state);
            check(progress.offset == anchor && progress.has_bookmark && progress.bookmark == 7,
                  "Progress or bookmark failed round trip");
            check(progress.add_bookmark({2, 31, "chapter-2"}) && progress.add_bookmark({3, 44, "chapter-3"}) &&
                      reader::save_progress(state, progress),
                  "Multiple bookmark save failed");
            progress = reader::load_progress(state);
            check(progress.bookmark_count() == 3 && progress.bookmark_at(2).offset == 7 &&
                      progress.bookmark_at(1) == reader::BookmarkPosition{2, 31, "chapter-2"},
                  "Saved bookmarks did not round-trip");
            progress.remove_bookmark(0);
            check(progress.bookmark_count() == 2 && progress.bookmark_at(0).offset == 31, "Removing the newest bookmark discarded the previous one");
            check(reader::save_progress(state, {4, true, 8}), "Replacing an existing save failed");
            check(reader::load_progress(state).offset == 4, "Save replacement was not persisted");
            write(state, "NRP1\n-1 1 5\n");
            check(reader::load_progress(state).offset == 0, "Corrupt progress not reset");
            check(reader::progress_path(directory, "a/b.txt") != reader::progress_path(directory, "b.txt"),
                  "Book identities collide");
            check(!reader::save_progress(directory + "/missing/save", {}), "Failed write reported success");
            check(!reader::save_progress(directory, {}) && access((directory + ".tmp").c_str(), F_OK) != 0,
                  "Failed progress replacement left a temporary file");
            check(!reader::save_settings(directory, {}) && access((directory + ".tmp").c_str(), F_OK) != 0,
                  "Failed settings replacement left a temporary file");
            check(!reader::save_library(directory, {"book.txt"}) && access((directory + ".tmp").c_str(), F_OK) != 0,
                  "Failed library replacement left a temporary file");

            check(reader::save_settings(settings_path, {2, 0, 1}), "Settings save failed");
            auto settings = reader::load_settings(settings_path);
            check(settings.speech_rate == 175, "Old settings lost the default speech speed");
            check(settings.page_effect == static_cast<int>(reader::PageEffect::PageCurl), "Default page effect changed");
            for (int effect = 0; effect < 3; ++effect)
            {
                  settings.page_effect = effect;
                  check(reader::save_settings(settings_path, settings) && reader::load_settings(settings_path).page_effect == effect,
                        "Page effect did not survive restart");
            }
            settings.speech_rate = 225;
            check(reader::save_settings(settings_path, settings) && reader::load_settings(settings_path).speech_rate == 225,
                  "Speech speed failed round trip");
            check(settings.font == 2 && settings.spacing == 0 && settings.theme == 1, "Settings failed round trip");
            auto appearance = settings;
            appearance.font = 1;
            appearance.font_half_step = 1;
            appearance.margin = 2;
            appearance.speech_auto_advance = true;
            check(reader::save_settings(settings_path, appearance), "Could not save extended settings");
            appearance = reader::load_settings(settings_path);
            check(appearance.font == 1 && appearance.font_half_step == 1 && appearance.margin == 2 && appearance.speech_auto_advance,
                  "Extended settings did not round-trip");
            for (int theme = 0; theme < reader::page_theme_count; ++theme)
            {
                  auto themed = settings;
                  themed.theme = theme;
                  check(reader::save_settings(settings_path, themed) && reader::load_settings(settings_path).theme == theme,
                        "Reading theme did not survive restart");
            }
            settings.immersive = 0;
            check(reader::save_settings(settings_path, settings) && reader::load_settings(settings_path).immersive == 0,
                  "Reading controls preference did not survive restart");
            settings.immersive = 1;
            check(reader::save_settings(settings_path, settings) && reader::load_settings(settings_path).immersive == 1,
                  "Immersive preference did not survive restart");
            settings.reading_font = 1;
            check(reader::save_settings(settings_path, settings) && reader::load_settings(settings_path).reading_font == 1,
                  "Sans reading font did not survive restart");
            settings.reading_font = 2;
            check(reader::save_settings(settings_path, settings) && reader::load_settings(settings_path).reading_font == 2,
                  "System reading font did not survive restart");
            write(settings_path, "NRS2\n2 1 0 2 1\n");
            settings = reader::load_settings(settings_path);
            check(settings.reading_font == 0 && settings.font == 2 && settings.library_sort == 2 && settings.library_filter == 1,
                  "Legacy preferences did not migrate to Literata");
            write(settings_path, "NRS3\n1 1 0 0 0 99\n");
            check(reader::load_settings(settings_path).reading_font == reader::reading_font_custom, "Reading font not bounded");
            check(reader::load_settings(settings_path).immersive == 1, "Legacy settings lost the immersive default");
            write(settings_path, "NRS4\n1 1 0 0 0 0 -99\n");
            check(reader::load_settings(settings_path).immersive == 0, "Negative reading-view preference was not bounded");
            write(settings_path, "NRS4\n1 1 0 0 0 0 99\n");
            check(reader::load_settings(settings_path).immersive == 1, "Reading-view preference was not bounded");
            write(settings_path, "NRS4\n1 1 0 0 0 0\n");
            check(reader::load_settings(settings_path).immersive == 0, "New defaults should show reading controls");
            check(reader::load_settings(settings_path).page_effect == 0, "Legacy view settings lost default Page Curl");
            write(settings_path, "NRS4\n1 1 0 0 0 0 0 225\n");
            check(reader::load_settings(settings_path).page_effect == 0 && reader::load_settings(settings_path).speech_rate == 225,
                  "Legacy narration settings were changed by effect migration");
            write(settings_path, "NRS4\n1 1 0 0 0 0 0 225 -99\n");
            check(reader::load_settings(settings_path).page_effect == 0, "Negative page effect not bounded");
            write(settings_path, "NRS4\n1 1 0 0 0 0 0 225 99\n");
            check(reader::load_settings(settings_path).page_effect == 2, "Page effect not bounded");
            write(settings_path, "NRS3\n2 1 0 2 1\n");
            check(reader::load_settings(settings_path).font == 1, "Truncated font settings have no defaults");
            write(settings_path, "NRS1\n99 -3 123\n");
            settings = reader::load_settings(settings_path);
            check(settings.font == 2 && settings.spacing == 0 && settings.theme == reader::page_theme_count - 1, "Settings not bounded");
            write(settings_path, "broken");
            check(reader::load_settings(settings_path).font == 1, "Corrupt settings have no defaults");
            // v0.9.0 settings compatibility: older NRS4 saves default to Standard / Auto / Off.
            write(settings_path, "NRS4\n1 2 3 0 1 1 0 200 1 1 2 1\n");
            settings = reader::load_settings(settings_path);
            check(settings.status_bar == static_cast<int>(reader::StatusBarMode::Standard) &&
                      settings.confirm_button == static_cast<int>(reader::ConfirmButtonMode::Auto) &&
                      settings.rear_touch == static_cast<int>(reader::RearTouchMode::Off),
                  "Legacy NRS4 settings did not default new hardware preferences");
            settings.status_bar = static_cast<int>(reader::StatusBarMode::Always);
            settings.confirm_button = static_cast<int>(reader::ConfirmButtonMode::Circle);
            settings.rear_touch = static_cast<int>(reader::RearTouchMode::Reversed);
            check(reader::save_settings(settings_path, settings), "Could not save v0.9.0 settings");
            auto reloaded = reader::load_settings(settings_path);
            check(reloaded.status_bar == 1 && reloaded.confirm_button == 2 && reloaded.rear_touch == 2,
                  "v0.9.0 settings did not round-trip");
            write(settings_path, "NRS4\n1 1 0 0 0 0 0 175 0 0 1 0 9 -4 7\n");
            reloaded = reader::load_settings(settings_path);
            check(reloaded.status_bar == 2 && reloaded.confirm_button == 0 && reloaded.rear_touch == 2 &&
                      reloaded.night_dimmer == 0 && reloaded.blue_light_warmth == 0,
                  "v0.9.0 settings were not bounded or did not default dimmer/warmth");
            // v0.9.1 settings round-trip and clamping for night dimmer and blue-light warmth.
            settings.night_dimmer = 4;
            settings.blue_light_warmth = 3;
            check(reader::save_settings(settings_path, settings), "Could not save v0.9.1 settings");
            reloaded = reader::load_settings(settings_path);
            check(reloaded.night_dimmer == 4 && reloaded.blue_light_warmth == 3,
                  "v0.9.1 dimmer/warmth settings did not round-trip");
            write(settings_path, "NRS4\n1 1 0 0 0 0 0 175 0 0 1 0 0 0 0 99 -5\n");
            reloaded = reader::load_settings(settings_path);
            check(reloaded.night_dimmer == reader::night_dimmer_max && reloaded.blue_light_warmth == 0 &&
                      reloaded.text_align == 0 && reloaded.paragraph_indent == 0 &&
                      reloaded.paragraph_spacing == 1 && reloaded.custom_font.empty(),
                  "v0.9.1 dimmer/warmth settings were not clamped or did not default v0.9.2 typography");

            // v0.9.2 settings round-trip and clamping for typography & custom font.
            settings.reading_font = reader::reading_font_custom;
            settings.text_align = 1;
            settings.paragraph_indent = 2;
            settings.paragraph_spacing = 0;
            settings.custom_font = "Bookerly Serif";
            check(reader::save_settings(settings_path, settings), "Could not save v0.9.2 settings");
            reloaded = reader::load_settings(settings_path);
            check(reloaded.reading_font == reader::reading_font_custom && reloaded.text_align == 1 &&
                      reloaded.paragraph_indent == 2 && reloaded.paragraph_spacing == 0 &&
                      reloaded.custom_font == "Bookerly Serif" &&
                      reloaded.auto_scan_books && reloaded.library_shelf.empty(),
                  "v0.9.2 typography settings did not round-trip");

            // v0.9.4 settings round-trip for auto_scan_books and library_shelf, plus legacy v0.9.3 default.
            write(settings_path, "NRS4\n1 1 0 0 0 0 0 175 0 0 1 0 0 0 0 0 0 0 0 1 \"\"\n");
            reloaded = reader::load_settings(settings_path);
            check(reloaded.auto_scan_books && reloaded.library_shelf.empty(),
                  "Legacy v0.9.3 settings did not default auto_scan_books=true and empty shelf");
            settings.auto_scan_books = false;
            settings.library_shelf = "Sci-Fi";
            check(reader::save_settings(settings_path, settings), "Could not save v0.9.4 settings");
            reloaded = reader::load_settings(settings_path);
            check(!reloaded.auto_scan_books && reloaded.library_shelf == "Sci-Fi",
                  "v0.9.4 auto_scan_books / library_shelf settings did not round-trip");

            // v0.9.5 library view customization: legacy v0.9.4 defaults, round-trip, and bounds clamping.
            write(settings_path, "NRS4\n1 1 0 0 0 0 0 175 0 0 1 0 0 0 0 0 0 0 0 1 \"\" 1 \"Sci-Fi\"\n");
            reloaded = reader::load_settings(settings_path);
            check(reloaded.library_view == 0 && reloaded.library_grid_size == 1 && reloaded.library_show_titles &&
                      reloaded.library_shelf == "Sci-Fi",
                  "Legacy v0.9.4 settings did not default v0.9.5 library view preferences");
            settings.library_view = static_cast<int>(reader::LibraryViewMode::List);
            settings.library_grid_size = static_cast<int>(reader::LibraryGridSize::Compact);
            settings.library_show_titles = false;
            check(reader::save_settings(settings_path, settings), "Could not save v0.9.5 settings");
            reloaded = reader::load_settings(settings_path);
            check(reloaded.library_view == static_cast<int>(reader::LibraryViewMode::List) &&
                      reloaded.library_grid_size == static_cast<int>(reader::LibraryGridSize::Compact) &&
                      !reloaded.library_show_titles,
                  "v0.9.5 library view settings did not round-trip");
            write(settings_path, "NRS4\n1 1 0 0 0 0 0 175 0 0 1 0 0 0 0 0 0 0 0 1 \"\" 1 \"\" 99 -5 0\n");
            reloaded = reader::load_settings(settings_path);
            check(reloaded.library_view == 1 && reloaded.library_grid_size == 0 && !reloaded.library_show_titles,
                  "v0.9.5 out-of-range library view values were not clamped");

            // TXT auto-chapter detection: English, CJK, Korean, front matter, TOC filtering, prose guard.
            {
                const std::string novel =
                    "Title Page\nBy an Author\nPublished in 2026.\n\n"
                    "Prologue\n\n"
                    "Before the journey began, the lanterns flickered over the quiet harbor.\n\n"
                    "Chapter 1: The Departure\n\n"
                    "Chapter 2 was not yet written in the ledger, so she walked onward.\n"
                    "Prologue was never her favorite part of any chronicle.\n\n"
                    "Chapter 2 - Crossing\n\n"
                    "The wind rose steadily across the ridge as twilight settled.\n\n"
                    "Part II: Return\n\n"
                    "Years passed before the bells rang again across the valley.\n\n"
                    "Epilogue\n\n"
                    "At last the book closed on a peaceful morning.\n";
                const auto chapters = reader::detect_txt_chapters(novel, "story.txt");
                check(chapters.size() == 6 && chapters[0].title == "Opening" &&
                          chapters[1].title == "Prologue" &&
                          chapters[2].title == "Chapter 1: The Departure" &&
                          chapters[3].title == "Chapter 2 - Crossing" &&
                          chapters[4].title == "Part II: Return" &&
                          chapters[5].title == "Epilogue",
                      "English TXT auto-chapter detection missed headings or matched prose false positives");

                // Legacy TXT progress migration from {chapter: 0, offset: global_offset}.
                reader::Publication pub;
                pub.path = "story.txt";
                pub.chapters = chapters;
                reader::Progress legacy{};
                legacy.chapter = 0;
                legacy.offset = chapters[3].begin + 25;
                legacy.has_bookmark = true;
                legacy.bookmark_chapter = 0;
                legacy.bookmark = chapters[4].begin + 10;
                check(reader::migrate_txt_progress(pub, legacy), "Legacy TXT progress did not migrate");
                check(legacy.chapter == 3 && legacy.offset == 25 &&
                          legacy.bookmark_chapter == 4 && legacy.bookmark == 10,
                      "Legacy TXT progress/bookmark migrated to wrong chapter or offset");
                check(!reader::migrate_txt_progress(pub, legacy), "Already-migrated TXT progress should not migrate twice");

                // CJK headings + TOC cluster rejection.
                const std::string cjk_novel =
                    "\xe7\xac\xac""1\xe7\xab\xa0 \xe5\xa7\x8b\xe3\x81\xbe\xe3\x82\x8a\n"
                    "\xe7\xac\xac""2\xe7\xab\xa0 \xe6\x97\x85\xe7\xab\x8b\xe3\x81\xa1\n\n"
                    "\xe7\xac\xac""1\xe7\xab\xa0 \xe5\xa7\x8b\xe3\x81\xbe\xe3\x82\x8a\n\n"
                    "\xe9\x9d\x99\xe3\x81\x8b\xe3\x81\xaa\xe5\xa4\x9c\xe3\x81\xab\xe6\x98\x9f\xe3\x81\x8c\xe8\xbc\x9d\xe3\x81\x84\xe3\x81\x9f\xe3\x80\x82\xe7\x89\xa9\xe8\xaa\x9e\xe3\x81\x8c\xe5\xa7\x8b\xe3\x81\xbe\xe3\x82\x8b\xe3\x80\x82\n\n"
                    "\xe7\xac\xac""2\xe7\xab\xa0 \xe6\x97\x85\xe7\xab\x8b\xe3\x81\xa1\n\n"
                    "\xe6\x9c\x9d\xe9\x9c\xa7\xe3\x81\xae\xe4\xb8\xad\xe3\x82\x92\xe6\xad\xa9\xe3\x81\x8d\xe5\x87\xba\xe3\x81\x97\xe3\x81\x9f\xe3\x80\x82\xe6\x96\xb0\xe3\x81\x97\xe3\x81\x84\xe9\x81\x93\xe3\x81\x8c\xe7\xb6\x9a\xe3\x81\x8f\xe3\x80\x82\n";
                const auto cjk_chapters = reader::detect_txt_chapters(cjk_novel, "cjk.txt");
                check(cjk_chapters.size() == 3 && cjk_chapters[0].title == "Opening" &&
                          cjk_chapters[1].title.find("\xe7\xac\xac""1\xe7\xab\xa0") == 0 &&
                          cjk_chapters[2].title.find("\xe7\xac\xac""2\xe7\xab\xa0") == 0,
                      "CJK TXT auto-chapter detection did not skip TOC cluster or detect chapters");

                // Simplified Chinese: fullwidth-space indentation, 节/话/两 numerals, fullwidth-space TOC guard.
                const std::string zh_novel =
                    "\xe3\x80\x80\xe3\x80\x80\xe7\xac\xac\xe4\xb8\x80\xe8\x8a\x82 \xe5\xbc\x80\xe7\xab\xaf\n"
                    "\xe3\x80\x80\xe3\x80\x80\xe3\x80\x80\xe3\x80\x80\xe3\x80\x80\xe3\x80\x80\n"
                    "\xe3\x80\x80\xe3\x80\x80\xe7\xac\xac\xe4\xb8\xa4\xe8\xaf\x9d \xe9\xa3\x8e\xe8\xb5\xb7\n\n"
                    "\xe3\x80\x80\xe3\x80\x80\xe7\xac\xac\xe4\xb8\x80\xe8\x8a\x82 \xe5\xbc\x80\xe7\xab\xaf\n\n"
                    "\xe3\x80\x80\xe3\x80\x80\xe5\xa4\x9c\xe8\x89\xb2\xe6\xb7\xb1\xe6\xb2\x89\xef\xbc\x8c\xe5\xb1\xb1\xe9\xa3\x8e\xe5\x90\xb9\xe8\xbf\x87\xe5\x8f\xa4\xe5\xaf\xba\xe7\x9a\x84\xe9\xa3\x9e\xe6\xaa\x90\xe3\x80\x82\n\n"
                    "\xe3\x80\x80\xe3\x80\x80\xe7\xac\xac\xe4\xb8\xa4\xe8\xaf\x9d \xe9\xa3\x8e\xe8\xb5\xb7\n\n"
                    "\xe3\x80\x80\xe3\x80\x80\xe5\xa4\xa9\xe8\xbe\xb9\xe6\xb3\x9b\xe8\xb5\xb7\xe9\xb1\xbc\xe8\x82\x9a\xe7\x99\xbd\xef\xbc\x8c\xe6\x96\xb0\xe7\x9a\x84\xe6\x97\x85\xe7\xa8\x8b\xe5\xb0\xb1\xe6\xad\xa4\xe5\xb1\x95\xe5\xbc\x80\xe3\x80\x82\n";
                const auto zh_chapters = reader::detect_txt_chapters(zh_novel, "zh.txt");
                check(zh_chapters.size() == 3 && zh_chapters[0].title == "Opening" &&
                          zh_chapters[1].title == "\xe7\xac\xac\xe4\xb8\x80\xe8\x8a\x82 \xe5\xbc\x80\xe7\xab\xaf" &&
                          zh_chapters[2].title == "\xe7\xac\xac\xe4\xb8\xa4\xe8\xaf\x9d \xe9\xa3\x8e\xe8\xb5\xb7" &&
                          zh_chapters.front().begin == 0 && zh_chapters.back().end == zh_novel.size(),
                      "Simplified Chinese fullwidth-indented headings or TOC whitespace guard failed");

                // > max_chapters with front matter must never truncate trailing chapters/pages.
                std::string huge_chapters_book = "\xe5\x89\x8d\xe8\xa8\x80\xef\xbc\x9a\xe8\xbf\x99\xe6\x98\xaf\xe4\xb8\x80\xe9\x83\xa8\xe8\xb6\x85\xe9\x95\xbf\xe7\xaf\x87\xe4\xb8\xad\xe6\x96\x87\xe5\xb0\x8f\xe8\xaf\xb4\xe3\x80\x82\n\n";
                for (std::size_t i = 1; i <= reader::max_chapters + 25; ++i)
                {
                    huge_chapters_book += "\xe7\xac\xac" + std::to_string(i) + "\xe7\xab\xa0\n"
                                          "\xe8\xbf\x99\xe6\x98\xaf\xe7\xac\xac" + std::to_string(i) + "\xe7\xab\xa0\xe7\x9a\x84\xe6\xad\xa3\xe6\x96\x87\xe5\x86\x85\xe5\xae\xb9\xe3\x80\x82\n\n";
                }
                const auto capped = reader::detect_txt_chapters(huge_chapters_book, "long_zh.txt");
                check(capped.size() == reader::max_chapters && capped.front().begin == 0 &&
                          capped.back().end == huge_chapters_book.size(),
                      "TXT auto-chapters truncated pages beyond max_chapters");
                for (std::size_t i = 1; i < capped.size(); ++i)
                    check(capped[i].begin == capped[i - 1].end && capped[i].end > capped[i].begin,
                          "TXT auto-chapters are not contiguous");

                // Oversized Chinese TXT without chapter headings splits safely on UTF-8 boundaries so all pages lay out.
                std::string unsplit_zh;
                const std::string zh_para = "\xe9\x95\xbf\xe7\xaf\x87\xe6\xad\xa3\xe6\x96\x87\xe6\xb5\x8b\xe8\xaf\x95\xe5\x86\x85\xe5\xae\xb9\xef\xbc\x8c\xe7\xa1\xae\xe4\xbf\x9d\xe6\x89\x80\xe6\x9c\x89\xe9\xa1\xb5\xe9\x9d\xa2\xe9\x83\xbd\xe5\x8f\xaf\xe4\xbb\xa5\xe6\xad\xa3\xe5\xb8\xb8\xe9\x98\x85\xe8\xaf\xbb\xe3\x80\x82\n";
                unsplit_zh.reserve(650 * 1024);
                while (unsplit_zh.size() < 600 * 1024)
                    unsplit_zh += zh_para;
                const auto chunks = reader::detect_txt_chapters(unsplit_zh, "unsplit_zh.txt");
                check(chunks.size() >= 2 && chunks.front().begin == 0 && chunks.back().end == unsplit_zh.size(),
                      "Oversized Chinese TXT without headings was not split into readable chunks");
                for (std::size_t i = 0; i < chunks.size(); ++i)
                {
                    if (i > 0)
                        check(chunks[i].begin == chunks[i - 1].end, "Oversized TXT chunks are not contiguous");
                    check(reader::valid_utf8(unsplit_zh.substr(chunks[i].begin, chunks[i].end - chunks[i].begin)),
                          "Oversized TXT chunk split inside a UTF-8 codepoint");
                }
            }

            // Reading time estimation: English, CJK, and formatting edge cases.
            {
                std::string english;
                for (int i = 0; i < 460; ++i)
                    english += "word ";
                std::vector<reader::LayoutBlock> blocks = {
                    {0, "p0", 20}, {english.size() / 2, "p1", 20}};
                std::vector<std::size_t> pages = {0, 1};
                const auto units = reader::page_reading_units(english, blocks, pages);
                check(units.size() == 3 && units[0] == 0 && units[2] == 460, "English reading unit count wrong");
                const auto est0 = reader::reading_estimate(units, 0, false, 230);
                check(est0.minutes_left == 2 && !est0.less_than_minute, "Expected 2 min left for 460 words at 230 WPM");
                check(reader::format_reading_time(est0, true) == "2m left" &&
                          reader::format_reading_time(est0, false) == "~2 min left",
                      "Minute formatting mismatch");
                const auto est_end = reader::reading_estimate(units, 1, true, 230);
                check(est_end.remaining_units == 0 && reader::format_reading_time(est_end, true).empty() &&
                          reader::format_reading_time(est_end, false) == "End",
                      "Final page estimate should be zero");

                // Short text (< 1 min)
                std::string short_text = "hello world again";
                std::vector<reader::LayoutBlock> short_blocks = {{0, short_text, 20}};
                std::vector<std::size_t> short_pages = {0};
                const auto short_units = reader::page_reading_units(short_text, short_blocks, short_pages);
                const auto est_short = reader::reading_estimate(short_units, 0, false, 230);
                check(est_short.less_than_minute && reader::format_reading_time(est_short, true) == "<1m left",
                      "Sub-minute formatting mismatch");

                // CJK text: 920 Japanese characters ~= 460 word units ~= 2 minutes at 230 WPM.
                std::string cjk;
                for (int i = 0; i < 920; ++i)
                    cjk += "語";
                std::vector<reader::LayoutBlock> cjk_blocks = {{0, "c0", 20}};
                std::vector<std::size_t> cjk_pages = {0};
                const auto cjk_units = reader::page_reading_units(cjk, cjk_blocks, cjk_pages);
                check(cjk_units.back() == 460, "CJK unit counting should weight 2 chars per word unit");
                const auto est_cjk = reader::reading_estimate(cjk_units, 0, false, 230);
                check(est_cjk.minutes_left == 2, "CJK ETA mismatch");

                // Long text (>= 1h)
                reader::ReadingEstimate long_est{20000, 19550, 85, false};
                check(reader::format_reading_time(long_est, true) == "1h 25m left" &&
                          reader::format_reading_time(long_est, false) == "~1h 25m left",
                      "Hour+minute formatting mismatch");
            }

            // v0.9.3: ReadingStats persistence, day rollover, duration formatting, and cooperative layout cancel.
            {
                const std::string stats_file = directory + "/stats.txt";
                reader::ReadingStats st{};
                st.total_seconds = 5100; // 1h 25m
                st.today_seconds = 1440; // 24m
                st.today_ymd = 20261210;
                st.pages_turned = 312;
                check(reader::save_stats(stats_file, st), "Could not persist ReadingStats");
                auto loaded_st = reader::load_stats(stats_file);
                check(loaded_st.total_seconds == 5100 && loaded_st.today_seconds == 1440 &&
                          loaded_st.today_ymd == 20261210 && loaded_st.pages_turned == 312,
                      "ReadingStats did not round-trip");
                check(!reader::roll_stats_day(loaded_st, 20261210) && loaded_st.today_seconds == 1440,
                      "Same-day roll_stats_day unexpectedly reset today_seconds");
                check(reader::roll_stats_day(loaded_st, 20261211) && loaded_st.today_seconds == 0 &&
                          loaded_st.today_ymd == 20261211 && loaded_st.total_seconds == 5100,
                      "New-day roll_stats_day did not reset today_seconds while preserving total");
                write(stats_file, "BADMAGIC\n1 2 3 4\n");
                auto bad_st = reader::load_stats(stats_file);
                check(bad_st.total_seconds == 0 && bad_st.pages_turned == 0, "Corrupt stats file was accepted");
                std::remove(stats_file.c_str());

                check(reader::format_duration(0) == "0m", "format_duration(0) mismatch");
                check(reader::format_duration(45) == "< 1m", "format_duration(45) mismatch");
                check(reader::format_duration(1440) == "24m", "format_duration(24m) mismatch");
                check(reader::format_duration(3600) == "1h", "format_duration(1h) mismatch");
                check(reader::format_duration(5100) == "1h 25m", "format_duration(1h 25m) mismatch");

                // Cooperative layout cancellation via atomic flag.
                reader::Book big_book;
                big_book.title = "Cancelable";
                for (int i = 0; i < 200; ++i)
                    big_book.text += "Line number " + std::to_string(i) + " of a long cancelable chapter.\n";
                std::atomic<bool> cancel_flag{true};
                bool caught_cancel = false;
                try
                {
                    reader::layout_book(big_book, 400, 300, 24,
                                        [](const std::string &s) { return static_cast<int>(s.size() * 10); },
                                        nullptr, {}, &cancel_flag);
                }
                catch (const reader::LayoutCanceled &)
                {
                    caught_cancel = true;
                }
                check(caught_cancel, "layout_book did not honor cooperative cancellation flag");

                // Home screen data helpers: recent_books, home_stats, latest_bookmark.
                std::vector<reader::LibraryItem> items(5);
                items[0].filename = "@welcome";
                items[0].guide = true;
                items[0].progress.last_read = 50;
                items[0].progress.percent = 10;
                items[1].filename = "a.txt";
                items[1].chapters = 10;
                items[1].progress.last_read = 300;
                items[1].progress.chapter = 3;
                items[1].progress.percent = 35;
                items[1].progress.add_bookmark({3, 120, {}});
                items[2].filename = "b.txt";
                items[2].chapters = 5;
                items[2].progress.last_read = 200;
                items[2].progress.chapter = 4;
                items[2].progress.percent = 100;
                items[3].filename = "c.txt";
                items[3].chapters = 8;
                items[3].progress.last_read = 400;
                items[3].progress.chapter = 1;
                items[3].progress.percent = 15;
                items[4].filename = "d.txt";
                items[4].chapters = 4;
                const auto recents = reader::ui::recent_books(items, 4);
                check(recents.size() == 4 && recents[0] == 3 && recents[1] == 1 && recents[2] == 2 && recents[3] == 0,
                      "recent_books did not order started books descending by last_read");
                const auto hs = reader::ui::home_stats(items);
                check(hs.books_total == 4 && hs.books_reading == 2 && hs.books_finished == 1 &&
                          hs.bookmarks_total == 1 && hs.chapters_completed == 9,
                      "home_stats aggregation mismatch");
                const auto qb = reader::ui::latest_bookmark(items);
                check(qb.valid && qb.entry == 1 && qb.index == 0,
                      "latest_bookmark did not select most recently read bookmarked entry");
            }
            {
                  // v0.9.6: UiTheme persistence & backward compatibility with v0.9.5 NRS4 files.
                  {
                        std::ofstream legacy_v095(settings_path);
                        legacy_v095 << "NRS4\n1 1 0 0 0 0 0 175 0 0 1 0 0 0 0 0 0 0 0 1 \"\" 1 \"\" 1 2 0\n";
                  }
                  const auto loaded_v095 = reader::load_settings(settings_path);
                  check(loaded_v095.library_view == 1 && loaded_v095.library_grid_size == 2 && !loaded_v095.library_show_titles &&
                            loaded_v095.ui_theme == static_cast<int>(reader::UiTheme::MidnightViolet),
                        "Legacy v0.9.5 NRS4 should default ui_theme to MidnightViolet");

                  for (int theme = 0; theme < reader::ui_theme_count; ++theme)
                  {
                        reader::Settings s;
                        s.ui_theme = theme;
                        check(reader::save_settings(settings_path, s), "Failed saving ui_theme setting");
                        const auto reloaded = reader::load_settings(settings_path);
                        check(reloaded.ui_theme == theme, "ui_theme did not round-trip");
                  }
                  {
                        reader::Settings clamped;
                        clamped.ui_theme = 99;
                        check(reader::save_settings(settings_path, clamped), "Failed saving out-of-range ui_theme");
                        const auto reloaded = reader::load_settings(settings_path);
                        check(reloaded.ui_theme == reader::ui_theme_count - 1, "Out-of-range ui_theme did not clamp");
                  }

                  // v0.9.7: ReadingLayout, Auto-scroll, Highlight color NRS4 persistence & legacy fallback.
                  {
                        write(settings_path, "NRS4\n1 1 0 0 0 0 0 175 0 0 1 0 0 0 0 0 0 0 0 1 \"\" 1 \"\" 0 1 1 0 0\n");
                        const auto legacy = reader::load_settings(settings_path);
                        check(legacy.reading_layout == static_cast<int>(reader::ReadingLayout::SinglePage) &&
                                  legacy.auto_scroll_speed == 4 && legacy.auto_scroll_auto_advance &&
                                  legacy.highlight_default_color == static_cast<int>(reader::HighlightColor::Yellow),
                              "Legacy v0.9.6 NRS4 did not default v0.9.7 settings");
                        reader::Settings s;
                        s.reading_layout = static_cast<int>(reader::ReadingLayout::PortraitCW);
                        s.auto_scroll_speed = 9;
                        s.auto_scroll_auto_advance = false;
                        s.highlight_default_color = static_cast<int>(reader::HighlightColor::Blue);
                        check(reader::save_settings(settings_path, s), "Failed saving v0.9.7 settings");
                        const auto reloaded = reader::load_settings(settings_path);
                        check(reloaded.reading_layout == s.reading_layout &&
                                  reloaded.auto_scroll_speed == 9 &&
                                  !reloaded.auto_scroll_auto_advance &&
                                  reloaded.highlight_default_color == s.highlight_default_color,
                              "v0.9.7 settings did not round-trip");
                  }

                  // v0.9.7: Companion AnnotationStore (NRA1) persistence & UTF-8/CJK boundary helpers.
                  {
                        const std::string ann_file = reader::annotations_path(directory, "sample.epub");
                        reader::AnnotationStore store;
                        reader::Annotation a1;
                        a1.chapter = 2;
                        a1.chapter_id = "ch-003.xhtml";
                        a1.begin = 12;
                        a1.end = 48;
                        a1.color = static_cast<int>(reader::HighlightColor::Green);
                        a1.quote = "Every story begins with \"one\" page.";
                        a1.note = "Remember this foreshadowing!";
                        a1.created_at = 1700000123;
                        const auto id1 = store.add(a1);
                        check(id1 == 1, "AnnotationStore did not assign id 1");

                        reader::Annotation a2;
                        a2.chapter = 0;
                        a2.begin = 0;
                        a2.end = 15;
                        a2.color = static_cast<int>(reader::HighlightColor::Pink);
                        a2.quote = "静かな夜だった。";
                        a2.note = "好きな一文";
                        a2.created_at = 1700000456;
                        const auto id2 = store.add(a2);
                        check(id2 == 2 && store.items.size() == 2, "Second annotation failed");

                        check(reader::save_annotations(ann_file, store), "save_annotations failed");
                        auto loaded = reader::load_annotations(ann_file);
                        check(loaded.items.size() == 2 && loaded.next_id == 3, "load_annotations count/next_id mismatch");
                        check(loaded.find(id1) && loaded.find(id1)->note == a1.note && loaded.find(id1)->quote == a1.quote,
                              "Annotation 1 round-trip failed");
                        check(loaded.find(id2) && loaded.find(id2)->quote == a2.quote && loaded.find(id2)->note == a2.note,
                              "CJK annotation round-trip failed");

                        reader::Publication pub;
                        pub.online = true;
                        pub.chapters = {{"Ch 1", "ch-001.xhtml", 0, 0, false},
                                        {"Ch 2", "ch-002.xhtml", 0, 0, false},
                                        {"Ch 3", "ch-002b.xhtml", 0, 0, false},
                                        {"Ch 4", "ch-003.xhtml", 0, 0, false}};
                        reader::restore_annotations(pub, loaded);
                        check(loaded.find(id1)->chapter == 3, "restore_annotations did not remap online chapter_id");

                        check(loaded.remove(id1) && !loaded.find(id1) && loaded.items.size() == 1, "Annotation remove failed");
                        write(ann_file, "CORRUPT\n99 99\n");
                        check(reader::load_annotations(ann_file).items.empty(), "Corrupt .ann file was not rejected");
                        std::remove(ann_file.c_str());

                        const std::string en = "First sentence here. Second sentence follows! Third.";
                        const auto sb = reader::sentence_bounds_at(en, 24);
                        check(en.substr(sb.first, sb.second - sb.first) == "Second sentence follows!",
                              "English sentence_bounds_at mismatch");
                        const auto w_fwd = reader::step_word_boundary(en, 0, true);
                        check(w_fwd == 5, "step_word_boundary forward failed");
                        const auto w_back = reader::step_word_boundary(en, 14, false);
                        check(w_back == 6, "step_word_boundary backward failed");

                        const std::string ja = "最初の文です。次の文はこちら！";
                        const auto jb = reader::sentence_bounds_at(ja, 0);
                        check(ja.substr(jb.first, jb.second - jb.first) == "最初の文です。",
                              "CJK sentence_bounds_at mismatch");
                        check(reader::step_word_boundary(ja, 0, true) == 3, "CJK step_word_boundary forward failed");

                        // v0.9.8: NRS4 ui_sounds persistence & backward compatibility
                        reader::Settings s_sound;
                        s_sound.ui_sounds = false;
                        check(reader::save_settings(settings_path, s_sound), "save_settings with ui_sounds=false failed");
                        check(!reader::load_settings(settings_path).ui_sounds, "ui_sounds=false did not round-trip");
                        s_sound.ui_sounds = true;
                        check(reader::save_settings(settings_path, s_sound), "save_settings with ui_sounds=true failed");
                        check(reader::load_settings(settings_path).ui_sounds, "ui_sounds=true did not round-trip");
                        // Legacy v0.9.7 NRS4 without ui_sounds defaults to true
                        write(settings_path, "NRS4\n1 1 0 0 0 0 0 175 0 0 1 0 0 0 0 0 0 0 0 1 \"\" 1 \"\" 0 1 1 0 0 0 4 1 0\n");
                        const auto legacy = reader::load_settings(settings_path);
                        check(legacy.ui_sounds && legacy.tts_enabled && legacy.speech_voice.empty() &&
                                  legacy.speech_pitch == 0 && legacy.dictionary_online && legacy.show_welcome_guide,
                              "Legacy NRS4 should default v0.9.8/v0.9.9/v1.0.0 fields cleanly");

                        // v0.9.9/v1.0.0: NRS4 TTS, Dictionary, Select button & Welcome guide fields round-trip
                        reader::Settings s99;
                        s99.tts_enabled = false;
                        s99.speech_voice = "cmu_us_rms.flitevox";
                        s99.speech_pitch = -2;
                        s99.dictionary_online = false;
                        s99.select_action = static_cast<int>(reader::SelectAction::DictionaryLookup);
                        s99.show_welcome_guide = false;
                        check(reader::save_settings(settings_path, s99), "save_settings v1.0.0 failed");
                        const auto loaded99 = reader::load_settings(settings_path);
                        check(!loaded99.tts_enabled && loaded99.speech_voice == "cmu_us_rms.flitevox" &&
                                  loaded99.speech_pitch == -2 && !loaded99.dictionary_online &&
                                  loaded99.select_action == static_cast<int>(reader::SelectAction::DictionaryLookup) &&
                                  !loaded99.show_welcome_guide,
                              "v1.0.0 settings did not round-trip");
                        s99.show_welcome_guide = true;
                        check(reader::save_settings(settings_path, s99), "save_settings show_welcome_guide=true failed");
                        check(reader::load_settings(settings_path).show_welcome_guide, "show_welcome_guide=true did not round-trip");
                  }
            }
            std::cout << "Reader tests passed\n";
      }
      catch (const std::exception &error)
      {
            std::cerr << error.what() << '\n';
            result = 1;
      }
      std::remove(fixture.c_str());
      std::remove(state.c_str());
      std::remove(settings_path.c_str());
      rmdir(directory.c_str());
      return result;
}