// Exercise the native screen registry, input dispatch and return state. Only
// platform drawing, keyboard and directory calls are mocked; reader/layout,
// settings, library and online service logic are the normal host implementations.
#ifndef NOVELREADER_FRONTEND_TESTS
#define NOVELREADER_FRONTEND_TESTS
#endif
#include "app/app_state.hpp"
#include <fstream>
#include <iostream>
#include <chrono>
#include <thread>
#include <unistd.h>

using namespace novelreader;

namespace reader
{
    struct FontDraw
    {
        FontRole role;
        unsigned pixels, color;
        int x, y;
        std::string text;
        bool offscreen;
        FontStyle style = FontStyle::Regular;
    };
    bool capture_font_draws = false;
    std::vector<FontDraw> font_draws;
    std::vector<CustomFontFamily> mock_custom_fonts;
    struct VitaFonts::Impl
    {
        std::string active_custom;
    };
    VitaFonts::VitaFonts(vita2d_pgf *, std::string) : impl_(new Impl) {}
    VitaFonts::~VitaFonts() = default;
    void VitaFonts::finish_frame() const {}
    int VitaFonts::width(FontRole role, unsigned pixels, const std::string &text, FontStyle) const { return text.size() * pixels / (role == FontRole::Sans ? 3 : 2); }
    LineMeasure VitaFonts::line_measure(FontRole role, unsigned pixels, FontStyle style) const
    {
        return [this, role, pixels, style](const std::string &source, std::size_t begin, std::size_t end, bool)
        { return width(role, pixels, source.substr(begin, end - begin), style); };
    }
    void VitaFonts::draw(FontRole role, unsigned pixels, int x, int y, unsigned color, const std::string &text, FontStyle style) const
    {
        if (capture_font_draws)
            font_draws.push_back({role, pixels, color, x, y, text, test_offscreen_drawing(), style});
    }
    bool VitaFonts::complete() const { return true; }
    int VitaFonts::title_width(unsigned pixels, const std::string &text) const { return width(FontRole::Heading, pixels, text); }
    void VitaFonts::draw_title(unsigned pixels, int x, int y, unsigned color, const std::string &text) const { draw(FontRole::Heading, pixels, x, y, color, text); }
    const std::vector<CustomFontFamily> &VitaFonts::custom_fonts() const { return mock_custom_fonts; }
    bool VitaFonts::select_custom_font(const std::string &name)
    {
        for (const auto &f : mock_custom_fonts)
            if (f.name == name)
            {
                impl_->active_custom = name;
                return true;
            }
        impl_->active_custom.clear();
        return false;
    }
    std::string VitaFonts::active_custom_font() const { return impl_->active_custom; }
    FontMeasureSpec VitaFonts::measure_spec(FontRole role, unsigned pixels, FontStyle style) const
    {
        FontMeasureSpec spec;
        spec.role = role;
        spec.style = style;
        spec.pixels = pixels;
        if (role == FontRole::Custom)
            for (const auto &f : mock_custom_fonts)
                if (f.name == impl_->active_custom)
                    spec.custom_family = f;
        return spec;
    }
    struct FontMeasurer::Impl {};
    FontMeasurer::FontMeasurer() : impl_(new Impl) {}
    FontMeasurer::FontMeasurer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
    FontMeasurer::~FontMeasurer() = default;
    LineMeasure FontMeasurer::line_measure(const FontMeasureSpec &spec)
    {
        const FontRole role = spec.role;
        const unsigned pixels = spec.pixels;
        return [role, pixels](const std::string &, std::size_t begin, std::size_t end, bool)
        { return static_cast<int>((end - begin) * pixels / (role == FontRole::Sans ? 3 : 2)); };
    }
    std::unique_ptr<FontMeasurer> VitaFonts::create_measurer() const
    {
        return std::unique_ptr<FontMeasurer>(new FontMeasurer());
    }
}
vita2d_texture *decode_texture(const std::string &, std::string &) { return nullptr; }
vita2d_texture *decode_thumbnail(const std::string &, unsigned, unsigned, std::string &) { return nullptr; }
ThumbnailPixels decode_thumbnail_pixels(const std::string &bytes, unsigned, unsigned, std::string &error)
{
    reader::ImageInfo info;
    return reader::inspect_image(bytes, info, error) ? ThumbnailPixels{1, 1, {12, 34, 56, 255}} : ThumbnailPixels{};
}
vita2d_texture *upload_thumbnail(const ThumbnailPixels &pixels)
{
    static vita2d_texture texture{};
    return pixels.rgba.empty() ? nullptr : &texture;
}

namespace
{
    void check(bool value, const char *message)
    {
        if (!value)
            throw std::runtime_error(message);
    }
}
struct FrontendTest
{
        static void large_text_settings()
        {
            const auto filename = books_directory + "/large-unicode.txt";
            {
                std::ofstream output(filename, std::ios::binary);
                for (int i = 0; i < 4000; ++i)
                    output << "A story in English, français, Ελληνικά, Русский, 日本語, 中文, 한국어.\n";
            }
            vita2d_pgf font;
            App app(&font);
            const auto original_settings = app.settings_;
            std::string error;
            check(reader::open_publication(filename, app.publication_, error) && app.change_chapter(0, 0),
                  "Large multilingual TXT did not open");
            check(app.book_.text.size() > 100000 && app.lines_.size() > 200, "Large TXT regression fixture is too small");
            app.top_ = 200;
            const auto anchor = app.lines_[app.top_].offset;
            app.previous_settings_ = app.settings_;
            auto *blocks = app.lines_.data();
            app.settings_.theme = (app.settings_.theme + 1) % reader::page_theme_count;
            check(app.apply_settings() && app.lines_.data() == blocks && app.lines_[app.top_].offset == anchor,
                  "Theme-only change rewrapped the book or changed the anchor");
            app.previous_settings_ = app.settings_;
            app.settings_.page_effect = (app.settings_.page_effect + 1) % 3;
            check(app.apply_settings() && app.lines_.data() == blocks, "Page-effect change rewrapped the book");
            for (int family = 0; family < 3; ++family)
            {
                const auto current_anchor = app.lines_[app.top_].offset;
                app.previous_settings_ = app.settings_;
                app.settings_.reading_font = family;
                check(app.apply_settings(), "Large TXT font switch failed");
                const auto at = reader::block_at_offset(app.lines_, current_anchor);
                check(app.top_ == at && app.lines_[at].offset <= current_anchor &&
                          (at + 1 == app.lines_.size() || app.lines_[at + 1].offset > current_anchor),
                      "Font switch lost the source-byte reading position");
            }
            std::remove(filename.c_str());
            check(reader::save_settings(settings_path, original_settings), "Settings fixture restore failed");
        }
        static void settle_reader_load(App &app)
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (app.reader_busy_)
            {
                app.tick_reader_load();
                check(std::chrono::steady_clock::now() < deadline, "Async reader load timed out");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        static void wait_browser(App &app)
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (app.browser_loading_ || app.browser_import_busy_)
            {
                app.tick_browser();
                check(std::chrono::steady_clock::now() < deadline, "Filesystem worker timed out");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        static void settle_visible_assets(App &app)
        {
            app.draw();
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (app.library_assets_.busy())
            {
                if (app.needs_redraw())
                    app.draw();
                check(std::chrono::steady_clock::now() < deadline, "Visible library assets did not finish loading");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        static void thumbnail_cache()
        {
            const auto source = books_directory + "/thumbnail-source.epub";
            const std::string member = "Images/cover.jpg";
            const auto cache = reader::thumbnails::cache_path(thumbnails_directory, source);
            std::ofstream(source) << "Archive revision one";
            const auto revision = reader::thumbnails::source_revision(source, member);
            const ThumbnailPixels pixels{1, 2, {1, 2, 3, 255, 10, 20, 30, 255}};
            check(reader::thumbnails::save(cache, revision, pixels), "Cannot persist a cover thumbnail");
            vita2d_pgf font;
            App app(&font);
            auto task = app.cover_task(source, member, LibraryAsset::Kind::Cover);
            task.load(task.asset); // Original file is deliberately not a valid EPUB.
            check(task.asset.pixels.rgba == pixels.rgba, "A fresh app did not load the saved thumbnail before opening the source");
            std::ofstream(source, std::ios::app) << " plus a replacement cover";
            check(reader::thumbnails::load(cache, reader::thumbnails::source_revision(source, member)).rgba.empty(),
                  "Thumbnail survived an original-file revision");
            std::ofstream(cache) << "NRTH1 " << revision << " 144 200\nbad compressed pixels";
            check(reader::thumbnails::load(cache, revision).rgba.empty(), "Corrupt thumbnail was accepted");
            std::remove(cache.c_str());
            std::remove(source.c_str());
        }
        static void reading_storage_and_search()
        {
            mkdir("ux0:", 0777);
            const std::string original = "ux0:/missing-reader-book.txt";
            const std::string renamed = "ux0:/renamed-reader-book.txt";
            const auto original_save = reader::progress_path(progress_directory, original);
            const auto renamed_save = reader::progress_path(progress_directory, renamed);
            std::remove(original.c_str());
            std::remove(renamed_save.c_str());
            {
                std::ofstream book(renamed);
                for (int i = 0; i < 30; ++i)
                    book << "Reading line " << i << ".\n";
                book << "A rare phrase to find in the book.\n";
            }
            reader::Progress saved;
            reader::Settings relink_settings{};
            relink_settings.auto_scan_books = false;
            check(saved.add_bookmark({0, 0, {}}) && reader::save_progress(original_save, saved) &&
                      reader::save_library(library_path, {original}) && reader::save_settings(settings_path, relink_settings),
                  "Relink fixture failed");
            vita2d_pgf font;
            App app(&font);
            app.navigate(1);
            app.refresh_library(original);
            app.perform({"Book details", 0, Command::Details});
            app.input(SCE_CTRL_CROSS);
            check(app.importing_ && app.relink_filename_ == original, "Locate file did not open the native browser");
            app.browse_folder("ux0:/");
            wait_browser(app);
            app.refresh_library(renamed);
            check(app.selected_filename() == renamed, "Relink fixture was hidden in the importer");
            app.set_focus(1000 + app.selected_);
            app.input(SCE_CTRL_CROSS);
            check(!app.importing_ && app.library_books_ == std::vector<std::string>{renamed} &&
                      reader::load_progress(renamed_save).has_bookmark,
                  "Relinking lost membership or the saved bookmark");
            app.open();
            settle_reader_load(app);
            check(app.screen_ == Screen::Reader && app.progress_.has_bookmark, "Cannot open and resume relinked book");
            app.top_ = 2;
            const auto temporary = renamed_save + ".tmp";
            check(mkdir(temporary.c_str(), 0777) == 0, "Could not block bookmark write");
            const auto blocker = temporary + "/blocker";
            std::ofstream(blocker) << "Prevent removing the temporary directory";
            app.perform({"Bookmark", SCE_CTRL_SQUARE, Command::SaveBookmark});
            const bool save_failed = app.message_.find("Could not save progress") != std::string::npos &&
                                     app.progress_.bookmark_count() == 1 && app.progress_.bookmark == 0 &&
                                     reader::load_progress(renamed_save).bookmark_count() == 1;
            std::remove(blocker.c_str());
            rmdir(temporary.c_str());
            check(save_failed, "Failed write falsely confirmed or changed the bookmark");
            app.perform({"Bookmark", SCE_CTRL_SQUARE, Command::SaveBookmark});
            check(reader::load_progress(renamed_save).bookmark_count() == 2, "Bookmark retry lost one of the marks");
            app.perform({"Bookmark", SCE_CTRL_SQUARE, Command::SaveBookmark});
            check(reader::load_progress(renamed_save).bookmark_count() == 1, "Square did not remove the mark at the current position");

            app.begin_book_search("RARE PHRASE");
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (app.book_search_.pending())
            {
                check(std::chrono::steady_clock::now() < deadline, "Offline book search did not complete");
                app.input(0);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            check(app.book_search_.matches.size() == 1 && app.menu_[0].label.find("rare phrase") != std::string::npos,
                  "Offline search did not show a passage preview");
            app.input(SCE_CTRL_CROSS);
            check(app.lines_[app.top_].text.find("rare phrase") != std::string::npos, "Search result did not jump to the passage");
        }

        static void browser_regressions()
        {
            mkdir("uma0:", 0777);
            mkdir("app0:", 0777);
            mkdir("ur0:", 0777);
            mkdir("ux0:", 0777);
            mkdir("ux0:/First", 0777);
            mkdir("ux0:/Second", 0777);
            mkdir("ux0:/First/Folder", 0777);
            mkdir("ux0:/First/.hidden", 0777);
            const auto write = [](const std::string &path, const std::string &content = "A source book.\n")
            {
                std::ofstream out(path);
                out << content;
                check(bool(out), "Browser fixture write failed");
            };
            write("ux0:/First/Book.TXT");
            write("ux0:/First/Folder/Book.TXT");
            write("ux0:/Second/Book.TXT");
            write("ux0:/First/.secret.txt");
            write("ux0:/First/unsupported.pdf");
            write("ux0:/First/broken.epub", "bad archive");
            write("ux0:/First/vanishing.txt");
            reader::online::Novel novel{"novgo", "External cached novel", "Author", "https://novgo.net/external.html", "", {{"One", "https://novgo.net/external/1", false}}};
            check(reader::online::save_novel("ux0:/Second/Saved.nvr", novel), "External online fixture");
            for (int i = 0; i < 140; ++i)
                write("ux0:/First/Folder/Row " + std::to_string(i) + ".txt");
            symlink("Book.TXT", "ux0:/First/linked.txt");
            check(reader::save_library(library_path, {}), "Reset browser collection");
            {
                reader::Settings s{};
                s.auto_scan_books = false;
                check(reader::save_settings(settings_path, s), "Disable auto-scan for legacy browser fixture");
            }
            vita2d_pgf font;
            App app(&font);
            app.message_.clear();
            app.navigate(1);
            app.begin_import();
            wait_browser(app);
            verify_footer_fit(app);
            const auto choose = [&](const std::string &identity)
            {
                app.refresh_library(identity);
                check(app.selected_filename() == identity, "Browser selection missing");
                app.set_focus(1000 + app.selected_);
                app.input(SCE_CTRL_CROSS);
                wait_browser(app);
            };
            check(app.entries_.size() == 2 &&
                      std::any_of(app.entries_.begin(), app.entries_.end(), [](const reader::LibraryItem &i) { return i.path == "ux0:/"; }) &&
                      std::any_of(app.entries_.begin(), app.entries_.end(), [](const reader::LibraryItem &i) { return i.path == "uma0:/"; }),
                  "Mounted user partitions ux0:/ and uma0:/ should be listed as navigable storage");
            app.browse_folder("os0:/");
            wait_browser(app);
            check(app.order_.empty() && !app.browser_error_.empty(), "System partition os0:/ should not be navigable");
            app.browse_folder("");
            wait_browser(app);
            choose("ux0:/");
            choose("ux0:/First");
            for (const auto &item : app.entries_)
                check(item.title != ".hidden" && item.title != ".secret.txt" && item.title != "unsupported.pdf" && item.title != "linked.txt",
                      "Hidden, unsupported, or symbolic entries leaked into browser");
            choose("ux0:/First/Book.TXT");
            check(app.import_marks_.size() == 1, "Cross did not mark file");
            choose("ux0:/First/Book.TXT");
            check(app.import_marks_.empty(), "Cross did not toggle selection");
            choose("ux0:/First/Book.TXT");
            choose("ux0:/First/Folder");
            check(app.entries_.size() == 141, "Large folder listing dropped entries");
            app.set_item(139);
            app.set_focus(1139);
            app.input(SCE_CTRL_DOWN);
            check(app.selected_ == 140, "D-pad did not scroll to final row");
            app.gesture({reader::controls::GestureKind::Swipe, 300, 200, 0, 120, 1, 300, 200});
            check(app.selected_ < 140, "Touch swipe did not scroll directory");
            choose("ux0:/First/Folder/Book.TXT");
            app.input(SCE_CTRL_CIRCLE);
            wait_browser(app);
            check(app.current_folder_ == "ux0:/First" && app.selected_filename() == "ux0:/First/Folder", "Parent did not restore folder focus");
            choose("ux0:/First/broken.epub");
            choose("ux0:/First/vanishing.txt");
            std::remove("ux0:/First/vanishing.txt");
            app.input(SCE_CTRL_CIRCLE);
            wait_browser(app);
            choose("ux0:/Second");
            choose("ux0:/Second/Book.TXT");
            choose("ux0:/Second/Saved.nvr");
            // The same touch action as the footer imports across both storage devices.
            const auto actions = app.toolbar();
            bool imported = false;
            for (std::size_t i = 0; i < actions.size(); ++i)
                if (actions[i].button == SCE_CTRL_SQUARE)
                {
                    const auto box = app.footer_touch_rect(app.toolbar_rect(actions, i), actions[i]);
                    app.gesture({reader::controls::GestureKind::Tap, float(box.x + box.width / 2), 520});
                    imported = true;
                    break;
                }
            check(imported, "Touch import control missing");
            wait_browser(app);
            check(app.library_books_.size() == 4 && app.import_marks_.size() == 2, "Batch did not isolate unreadable/missing books");
            check(app.browser_error_.find("2 unavailable") != std::string::npos, "Batch failures not reported");
            choose("ux0:/Second/Book.TXT");
            app.input(SCE_CTRL_SQUARE);
            wait_browser(app);
            check(app.library_books_.size() == 4 && app.browser_error_.find("1 already") != std::string::npos, "Duplicate import added another identity");
            std::ifstream original("ux0:/First/Book.TXT");
            std::string content;
            std::getline(original, content);
            check(content == "A source book.", "Import changed source file");
            app.browse_folder("ux0:/Second/unavailable");
            wait_browser(app);
            check(app.order_.empty() && !app.browser_error_.empty(), "Inaccessible folder not handled");
            {
                std::lock_guard<std::mutex> lock(test_directory_mutex());
                test_denied_directory() = "ux0:/Second/Denied";
            }
            app.browse_folder("ux0:/Second/Denied");
            wait_browser(app);
            check(app.order_.empty() && !app.browser_error_.empty(), "Permission error not handled");
            {
                std::lock_guard<std::mutex> lock(test_directory_mutex());
                test_denied_directory().clear();
            }
            app.input(SCE_CTRL_CIRCLE);
            wait_browser(app);
            app.browse_folder("ux0:/First/Folder");
            app.browse_folder("ux0:/Second");
            wait_browser(app);
            check(app.current_folder_ == "ux0:/Second" && app.entries_.size() == 2, "Canceled listing replaced newer navigation");
            // Explicit refresh invalidates only metadata for listed imported books.
            app.scan({}, true);
            wait_browser(app);
            check(std::any_of(app.collection_entries_.begin(), app.collection_entries_.end(), [](const reader::LibraryItem &i)
                              { return i.filename == "ux0:/Second/Saved.nvr" && i.title == "External cached novel"; }),
                  "Refresh lost external online metadata");
            app.navigate(1);
            check(!app.collection_suspended_ && app.entries_.size() == 5, "Library not refreshed after successful batch");
            app.begin_import();
            wait_browser(app);
            check(app.current_folder_ == "ux0:/Second", "Session forgot last visited directory");
            app.navigate(1);
            app.refresh_library("ux0:/First/Book.TXT");
            app.open();
            settle_reader_load(app);
            check(app.screen_ == Screen::Reader, "External TXT cannot be read after import");
            app.input(SCE_CTRL_CIRCLE);
            std::vector<std::string> persisted;
            check(reader::load_library(library_path, persisted) && persisted.size() == 4, "External batch did not persist");
            // Failed atomic replacement keeps the original index and the selections.
            app.begin_import();
            wait_browser(app);
            choose("ux0:/Second/Book.TXT");
            std::remove((library_path + ".tmp").c_str());
            mkdir((library_path + ".tmp").c_str(), 0777);
            app.browse_folder("ux0:/First/Folder");
            wait_browser(app);
            choose("ux0:/First/Folder/Row 0.txt");
            app.input(SCE_CTRL_SQUARE);
            wait_browser(app);
            check(app.library_books_.size() == 4 && app.import_marks_.size() == 2 && !app.browser_error_.empty(), "Failed save changed collection or cleared selection");
            check(reader::load_library(library_path, persisted) && persisted.size() == 4, "Failed replacement damaged index");
            rmdir((library_path + ".tmp").c_str());
            app.input(SCE_CTRL_SQUARE);
            wait_browser(app);
            check(app.library_books_.size() == 5 && app.import_marks_.empty(), "Atomic import retry failed");
            app.browse_folder("ux0:/First/Folder");
            wait_browser(app);
            app.input(SCE_CTRL_CIRCLE);
            wait_browser(app);
            app.input(SCE_CTRL_CIRCLE);
            wait_browser(app);
            app.input(SCE_CTRL_CIRCLE);
            wait_browser(app);
            app.input(SCE_CTRL_CIRCLE);
            check(!app.importing_, "Circle could not leave the storage list");
            app.begin_import();
            wait_browser(app);
            check(app.current_folder_ == "ux0:/First/Folder", "Backing out forgot the last visited folder");
            app.browse_folder("ux0:/First/Folder");
            app.navigate(1);
            check(!app.collection_suspended_, "Cancel during listing lost Library");
        }
        static void choose_menu(App &app, Command command)
        {
            for (std::size_t i = 0; i < app.menu_.size(); ++i)
                if (app.menu_[i].command == command)
                {
                    app.set_focus(2000 + i);
                    app.input(SCE_CTRL_CROSS);
                    return;
                }
            throw std::runtime_error("Missing menu action");
        }
        static void reader_settings(App &app)
        {
            app.input(SCE_CTRL_START);
            choose_menu(app, Command::Appearance);
            check(app.screen_ == Screen::Settings, "Reader Settings menu action failed");
        }
        static void sidebar_settings_apply()
        {
            vita2d_pgf font;
            App app(&font);
            for (const int origin : {0, 1, 2, 4})
            {
                app.message_.clear();
                app.navigate(origin);
                app.navigate(3);
                app.adjust_setting(3, app.settings_.theme == 4 ? -1 : 1);
                const auto committed = app.settings_.theme;
                check(app.screen_ == Screen::Settings && app.nav_active_ == 3 &&
                          reader::load_settings(settings_path).theme == committed,
                      "Sidebar Settings change did not auto-apply immediately");
                app.navigate(origin);
                check(app.settings_.theme == committed && reader::load_settings(settings_path).theme == committed,
                      "Leaving Settings undid the auto-applied settings");
            }
        }
        static void verify_footer_fit(App &app)
        {
            const auto actions = app.toolbar();
            int previous_right = 0;
            for (std::size_t i = 0; i < actions.size(); ++i)
            {
                const auto box = app.toolbar_rect(actions, i);
                const auto hit = app.footer_hint_rect(box, actions[i]);
                const auto icon = reader::visual::controller_icon_width(app.controller_key(actions[i].button));
                const auto needed = icon + (icon ? 10 : 0) + app.fonts_.width(reader::FontRole::Interface, 22, actions[i].label);
                check(hit.width >= needed && hit.x >= previous_right && hit.x + needed <= 960,
                      "Footer clips an action or overlaps its neighbor");
                previous_right = hit.x + needed;
            }
        }
        static void illustration_controls()
        {
            vita2d_pgf font;
            App app(&font);
            app.navigate(1);
            app.filter_ = reader::LibraryFilter::All;
            app.library_query_.clear();
            app.refresh_library("@welcome");
            app.open();
            settle_reader_load(app);
            app.message_.clear();
            check(app.screen_ == Screen::Reader, "Illustration fixture did not open");
            app.top_ = 0;
            app.book_.illustrations = {{0, "Small", "missing.png", 0, 100, 160}, {1, "Large", "missing2.png", 0, 200, 320}};
            app.lines_[0].illustration = 0;
            app.lines_[0].image_width = 50;
            app.lines_[0].image_height = 80;
            app.lines_[1].illustration = 1;
            app.lines_[1].image_width = 100;
            app.lines_[1].image_height = 160;
            check(app.visible_illustration() == 1 && app.can_pan_image(), "Reader did not target the largest visible image");
            check(!app.navigation_sticks(reader::controls::Right, reader::controls::Down), "Illustration sticks leaked into text navigation");
            const auto anchor = app.top_, offset = app.progress_.offset;
            app.image_sticks(1, 1, 0, 0.05f);
            check(!app.inspecting_ && app.top_ == anchor, "Pan alone entered inspection or moved the reader");
            app.image_sticks(0, 0, 1, 0.05f);
            check(!app.inspecting_ && app.screen_ == Screen::Reader && app.top_ == anchor && !app.image_,
                  "Failed image decoding changed reader state");
            app.message_.clear();
            // Supply a GPU texture at the decoder boundary; controls and navigation
            // below execute the actual frontend, layout and persistence paths.
            static vita2d_texture texture;
            const auto inspect = [&]
            {
                app.image_ = &texture;
                app.inspecting_ = true;
                app.illustration_selected_ = 1;
                app.zoom_ = 1;
                app.pan_x_ = app.pan_y_ = 0;
            };
            inspect();
            app.image_sticks(0, 0, 1, 1);
            check(app.zoom_ == 2 && app.top_ == anchor && app.progress_.offset == offset,
                  "Zoom changed the reading anchor");
            app.image_sticks(1, 1, 0, 10);
            check(app.pan_x_ == 0 && app.pan_y_ < 0 && app.pan_y_ >= -272,
                  "Analog pan escaped image bounds or moved a smaller axis off center");
            app.image_sticks(0, 0, 1, 10);
            check(app.zoom_ == 4, "Analog zoom exceeded its upper bound");
            app.image_sticks(1, 1, 0, 10);
            check(app.pan_x_ == -200 && app.pan_y_ == -816, "Zoomed pan did not clamp to the image edges");
            app.show_more();
            const auto zoom = app.zoom_;
            app.image_sticks(1, 1, -1, 1);
            check(app.zoom_ == zoom && !app.reserve_image_sticks(), "Image sticks leaked through a menu or blocked menu navigation");
            app.input(SCE_CTRL_CIRCLE);
            app.input(SCE_CTRL_TRIANGLE);
            check(!app.inspecting_ && !app.image_ && app.top_ == anchor && app.menu_.empty(),
                  "Triangle did not return to the inline image");
            inspect();
            app.zoom_ = 2;
            app.image_sticks(0, 0, -1, 2);
            check(!app.inspecting_ && app.zoom_ == 1, "Zooming out to fit did not restore the reading page");
            inspect();
            app.zoom_ = 2;
            app.input(SCE_CTRL_CIRCLE);
            check(!app.inspecting_ && app.screen_ == Screen::Reader, "Inspection Back exited the book");
            inspect();
            app.zoom_ = 2;
            const auto end = app.visible_end();
            app.input(SCE_CTRL_RIGHT);
            check(!app.inspecting_ && !app.image_ && app.top_ == end, "Page turn did not continue from a zoomed illustration");
            check(app.visible_illustration() == reader::no_illustration && !app.can_pan_image(),
                  "Text-only page retained illustration controls");
            check(!app.reserve_image_sticks() && app.navigation_sticks(reader::controls::Right, 0) == SCE_CTRL_RIGHT &&
                      app.navigation_sticks(0, reader::controls::Up) == SCE_CTRL_UP,
                  "Text-only page does not release both sticks");
            app.top_ = 0;
            inspect();
            app.input(SCE_CTRL_RTRIGGER);
            check(!app.inspecting_ && app.top_ == app.pages_[1], "TXT trigger did not continue reading");
            app.top_ = 0;
            inspect();
            app.publication_.epub = true;
            app.input(SCE_CTRL_RTRIGGER);
            check(!app.inspecting_ && app.top_ == 0, "EPUB trigger changed into a page turn");
        }
        static void control_regressions()
        {
            std::vector<std::string> names;
            for (int i = 0; i < 8; ++i)
            {
                const auto name = "input-" + std::to_string(i) + ".txt";
                names.push_back(name);
                std::ofstream text(books_directory + '/' + name);
                for (int line = 0; line < 100; ++line)
                    text << "A long reading fixture follows the path across the mountains.\n\n";
                reader::Progress saved;
                saved.has_bookmark = true;
                check(reader::save_progress(reader::progress_path(progress_directory, name), saved), "Input bookmark fixture");
            }
            reader::Settings input_settings{};
            input_settings.auto_scan_books = false;
            check(reader::save_library(library_path, names) && reader::save_settings(settings_path, input_settings), "Input library fixture");
            vita2d_pgf font;
            App app(&font);
            app.message_.clear();
            const auto tap = [&](int x, int y, int start_x = -1, int start_y = -1)
            {
                return app.gesture({reader::controls::GestureKind::Tap, float(x), float(y), 0, 0, 1, float(start_x), float(start_y)});
            };
            const auto footer = [&](unsigned key)
            {
                app.normalize_focus();
                const auto actions = app.toolbar();
                for (std::size_t i = 0; i < actions.size(); ++i)
                    if (actions[i].button == key)
                    {
                        const auto slot = app.menu_.empty() ? app.toolbar_rect(actions, i) : reader::ui::toolbar_button(i, actions.size());
                        const auto hit = app.footer_touch_rect(slot, actions[i]);
                        tap(hit.x + hit.width / 2, 520);
                        return;
                    }
                throw std::runtime_error("Missing footer action in input test");
            };
            // Touch-only entry, filtering, search and import; the same actions are
            // subsequently used by controller focus and shortcuts.
            tap(60, 168);
            check(app.screen_ == Screen::Library, "Touch-only Library entry failed");
            app.input(SCE_CTRL_TRIANGLE);
            check(app.menu_title_ == "Sort and filter books", "Triangle filter shortcut changed");
            const auto title = app.menu_title_;
            app.input(SCE_CTRL_START | SCE_CTRL_SQUARE);
            check(app.menu_.empty() && !app.ime_active_, "START did not close the popup or leaked Square");
            footer(SCE_CTRL_TRIANGLE);
            check(app.menu_title_ == title, "Touch Filter does not share filter state");
            footer(SCE_CTRL_CIRCLE);
            app.input(SCE_CTRL_SQUARE);
            check(app.ime_active_ && app.ime_purpose_ == KeyboardPurpose::LibrarySearch, "Square duplicates filters instead of searching");
            test_ime_status() = SCE_COMMON_DIALOG_STATUS_FINISHED;
            test_ime_button() = 0;
            app.input(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE);
            test_ime_status() = 0;
            check(app.screen_ == Screen::Library && !app.ime_active_, "Keyboard close leaked a button into Library");
            app.apply_library_search("input-0");
            footer(SCE_CTRL_CIRCLE);
            check(!app.library_search_active_ && app.library_query_.empty() && app.screen_ == Screen::Library,
                  "Touch Back did not preserve Circle's search-exit behavior");
            tap(800, 48);
            const auto import_row = app.menu_layout().row(0);
            tap(import_row.x + 60, import_row.y + 17);
            check(app.importing_, "Touch-only import entry failed");
            app.input(SCE_CTRL_TRIANGLE);
            check(app.menu_.empty(), "Import refresh opened generic Options");
            const auto import_context = app.input_context();
            footer(SCE_CTRL_CIRCLE);
            check(!app.importing_ && app.input_context() != import_context, "Import cancel did not change input context");

            // Hit targets exclude gutters, clipped cards, and tap drift crossing an
            // element boundary. Footer hit targets follow the visible hint text.
            const auto selected = app.selected_;
            tap(395, 220);
            tap(740, 520); // Cover gutter / between footer hints.
            check(app.screen_ == Screen::Library && app.menu_.empty() && app.selected_ == selected, "Empty space activated a control");
            footer(SCE_CTRL_SQUARE);
            check(app.ime_active_, "Touch footer Search did not open the keyboard");
            test_ime_status() = SCE_COMMON_DIALOG_STATUS_FINISHED;
            test_ime_button() = 0;
            app.input(0);
            test_ime_status() = 0;
            reader::controls::Touch touch;
            touch.sample({{1, 300, 320}}, 1000, false);
            touch.sample({{1, 300, 200}}, 101000, false);
            app.gesture(touch.sample({}, 201000, false));
            check(app.screen_ == Screen::Library && app.selected_ == 4, "Library scrolling opened a book or lost focus");
            app.gesture(touch.sample({}, 202000, false));
            check(app.selected_ == 4, "A released scroll repeated");
            test_process_time() += 200000;
            app.needs_redraw();
            tap(300, 300);
            check(app.screen_ == Screen::Book && app.selected_ == 4, "Touch opened wrong scrolled card");
            app.normalize_focus();
            check(app.widgets().size() == 2 && app.toolbar()[0].label == "Select" && app.toolbar()[0].enabled,
                  "Book details retained Bookmark or lost the Select hint");
            app.show_more();
            check(app.menu_.size() == 3 &&
                      app.menu_[0].command == Command::BookShelves &&
                      app.menu_[1].command == Command::RemoveBook &&
                      app.menu_[2].button == SCE_CTRL_CIRCLE,
                  "Book details Options retained reading, bookmark, full title or exit actions");
            app.input(SCE_CTRL_CIRCLE);
            reader::font_draws.clear();
            reader::capture_font_draws = true;
            app.draw_frame();
            reader::capture_font_draws = false;
            int formats = 0;
            for (const auto &draw : reader::font_draws)
                if (draw.text == "TXT")
                {
                    ++formats;
                    check(draw.x == 730, "Duplicate format badge remains below the author");
                }
            check(formats == 1, "Local details do not show the format exactly once");
            const auto local_read_time = app.entries_[app.order_[app.selected_]].progress.last_read;
            const auto local_chapters = reader::ui::details_secondary(false);
            tap(local_chapters.x + 50, local_chapters.y + 28);
            settle_reader_load(app);
            check(app.screen_ == Screen::Contents && app.lines_.empty() && app.progress_.last_read == local_read_time,
                  "Local Chapters started reading instead of opening the chapter list");
            app.input(SCE_CTRL_SQUARE);
            check(app.screen_ == Screen::Contents && app.lines_.empty(), "Removed Chapters Square shortcut still opens illustrations");
            app.input(SCE_CTRL_START);
            choose_menu(app, Command::Illustrations);
            settle_reader_load(app);
            check(app.screen_ == Screen::Illustrations && !app.lines_.empty(), "Chapters menu failed to load the current chapter's illustrations");
            app.input(SCE_CTRL_CIRCLE);
            app.input(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Book, "Local Chapters Back did not return to details");
            app.set_focus(200);
            tap(300, 420);
            settle_reader_load(app);
            check(app.screen_ == Screen::Reader, "Touch-only Read failed");
            app.message_.clear();
            const auto original_top = app.top_;
            app.progress_.has_bookmark = false;
            app.input(SCE_CTRL_SQUARE);
            check(app.progress_.has_bookmark && app.progress_.bookmark == app.lines_[app.top_].offset &&
                      reader::load_progress(reader::progress_path(progress_directory, app.active_filename_)).has_bookmark,
                  "Square did not save the current reading position as a bookmark");
            check(app.toolbar().size() == 5 && app.toolbar()[2].label == "Bookmark" && app.toolbar()[2].button == SCE_CTRL_SQUARE &&
                      app.toolbar()[3].label == "Quick" && app.toolbar()[3].button == SCE_CTRL_TRIANGLE,
                  "Reader footer does not expose the Square bookmark and Triangle Quick-HUD shortcuts");
            reader::controls::Stick text_left, text_right;
            app.input(app.navigation_sticks(text_left.direction(255, 128), 0));
            check(app.top_ > original_top, "Left joystick does not turn text pages");
            app.input(app.navigation_sticks(0, text_right.direction(0, 128)));
            check(app.top_ == original_top, "Right joystick does not turn back through text");
            app.input(app.navigation_sticks(text_left.direction(128, 255), 0));
            check(app.top_ > original_top, "Left joystick does not move down through text");
            app.input(app.navigation_sticks(0, text_right.direction(128, 0)));
            check(app.top_ == original_top, "Right joystick does not move up through text");
            tap(322, 220, 319, 220);
            check(app.menu_.empty() && app.top_ == original_top, "Reading tap crossed action zones");
            app.settings_.page_effect = static_cast<int>(reader::PageEffect::SlideAndFade);
            const auto next_page = app.visible_end();
            app.input(SCE_CTRL_RIGHT | SCE_CTRL_DOWN);
            check(app.top_ == next_page, "One diagonal D-pad sample ran two reading actions");
            check(app.page_turn_until_ && app.page_turn_forward_, "Forward page turn has no effect");
            reader::font_draws.clear();
            reader::capture_font_draws = true;
            app.draw();
            reader::capture_font_draws = false;
            bool shifted = false;
            for (const auto &draw : reader::font_draws)
                if (draw.role == app.reading_font() && draw.x == 112)
                    shifted = true;
            check(shifted && app.needs_redraw(), "Page effect does not animate the reading content");
            test_process_time() += App::page_turn_duration / 2;
            check(app.page_turn_remaining() > 0 && app.page_turn_remaining() < 1, "Page effect does not advance with time");
            test_process_time() += App::page_turn_duration;
            app.needs_redraw();
            app.draw();
            check(!app.page_turn_until_ && !app.needs_redraw(), "Completed page effect prevents idle rendering");
            app.input(SCE_CTRL_LEFT);
            check(app.page_turn_until_ && !app.page_turn_forward_, "Backward page effect has wrong direction");
            app.input(SCE_CTRL_LEFT);
            check(!app.page_turn_until_, "Blocked first-page turn animated");
            app.settings_.page_effect = static_cast<int>(reader::PageEffect::PageCurl);
            app.input(SCE_CTRL_RIGHT);
            check(app.turn_page_ && app.page_turn_forward_ && app.turn_duration() == 650000,
                  "Page Curl did not capture the outgoing page");
            test_process_time() += app.turn_duration() / 2;
            test_texture_parts() = 0;
            test_textured_batches() = 0;
            test_fullscreen_clips() = 0;
            app.draw();
            check(test_texture_parts() > 0 && app.needs_redraw(), "Page Curl did not draw the folded outgoing page");
            check(test_fullscreen_clips() > 0 && test_textured_batches() == 2,
                  "Curl is clipped to the text area or submits unbounded texture draws");
            app.draw_page_curl(0.5f);
            check(test_pool_bytes() < 32768, "Curl exceeds its bounded frame-pool budget");
            test_pool_failure() = true;
            test_textured_batches() = 0;
            app.draw_page_curl(0.5f);
            test_pool_failure() = false;
            check(!test_textured_batches(), "Curl retries mesh draws after frame-pool exhaustion");
            app.input(SCE_CTRL_LEFT);
            check(!app.page_turn_forward_ && app.top_ == original_top, "Reverse curl lost the previous page");
            test_process_time() += app.turn_duration() / 2;
            test_texture_parts() = 0;
            app.draw();
            check(test_texture_parts() > 0, "Reverse curl did not render");
            test_process_time() += app.turn_duration();
            app.needs_redraw();
            app.draw();
            check(!app.needs_redraw(), "Page Curl does not return to idle");
            app.settings_.page_effect = static_cast<int>(reader::PageEffect::None);
            test_texture_parts() = 0;
            app.input(SCE_CTRL_RIGHT);
            app.draw();
            check(app.top_ == next_page && !app.page_turn_until_ && !app.needs_redraw() && !test_texture_parts() &&
                      app.progress_.offset == app.lines_[app.top_].offset,
                  "None still animates or loses reading progress");
            app.input(SCE_CTRL_LEFT);
            app.settings_.page_effect = static_cast<int>(reader::PageEffect::PageCurl);
            app.turn_page_.reset();
            test_render_target_failure() = true;
            app.input(SCE_CTRL_RIGHT);
            app.draw();
            check(!app.turn_page_ && app.page_turn_until_, "Curl allocation failure did not fall back to a slide");
            test_render_target_failure() = false;
            app.input(SCE_CTRL_LEFT);
            app.settings_.page_effect = static_cast<int>(reader::PageEffect::SlideAndFade);
            app.input(SCE_CTRL_LEFT);
            // The same live touch samples used on Vita preview a page without
            // changing progress, then either settle back or commit on release.
            for (int effect = 0; effect < 3; ++effect)
            {
                app.settings_.page_effect = effect;
                reader::controls::Touch drag;
                drag.sample({{1, 750, 220}}, 1000, false, true);
                app.gesture(drag.sample({{1, 690, 220}}, 101000, false, true));
                check(app.drag_axis_ == 1 && app.top_ == original_top && app.drag_progress_ > 0,
                      "Live horizontal drag moved reading progress before release");
                const auto first_progress = app.drag_progress_;
                app.gesture(drag.sample({{1, 710, 260}}, 151000, false, true));
                check(app.drag_progress_ < first_progress && app.curl_touch_y_ > 0,
                      "Page effect does not follow finger reversal or height");
                app.gesture(drag.sample({}, 201000, false, true));
                check(!app.drag_axis_ && app.top_ == original_top, "Short drag turned a page");
                test_process_time() += 700000;
                app.needs_redraw();
                app.draw();
                check(!app.needs_redraw(), "Canceled drag does not settle to idle");
                drag.sample({{1, 750, 220}}, 301000, false, true);
                app.gesture(drag.sample({{1, 450, 220}}, 401000, false, true));
                app.gesture(drag.sample({}, 2001000, false, true));
                check(app.top_ == next_page && app.progress_.offset == app.lines_[app.top_].offset,
                      "A slow live page drag did not commit once on release");
                app.input(SCE_CTRL_LEFT);
            }
            app.settings_.page_effect = 1;
            app.input(SCE_CTRL_LEFT);
            reader::controls::Touch vertical;
            vertical.sample({{1, 500, 300}}, 1000, false, true);
            app.gesture(vertical.sample({{1, 500, 230}}, 101000, false, true));
            check(app.drag_axis_ == 2 && app.top_ > original_top && app.drag_scroll_ <= 0,
                  "Vertical text does not follow the finger");
            app.gesture(vertical.sample({}, 201000, false, true));
            check(!app.drag_axis_ && app.scroll_until_ && app.progress_.offset == app.lines_[app.top_].offset,
                  "Vertical drag did not settle and save its anchor");
            test_process_time() += App::scroll_duration;
            app.needs_redraw();
            app.draw();
            check(!app.needs_redraw(), "Settled text scroll does not return to idle");
            check(app.reading_window().first == app.top_ && app.reading_window().end == app.visible_end(),
                  "Settled scrolling clips a block that belongs to the next page");
            app.input(SCE_CTRL_LEFT);
            app.input(SCE_CTRL_DOWN);
            const float scroll_start = app.scroll_displacement();
            check(scroll_start > 0, "D-pad line scroll has no vertical transition");
            test_process_time() += App::scroll_duration / 2;
            check(app.scroll_displacement() > 0 && app.scroll_displacement() < scroll_start, "Text scroll does not ease between lines");
            app.input(SCE_CTRL_UP);
            check(app.top_ == original_top && app.scroll_displacement() < 0, "Reversed text scroll jumps instead of easing");
            test_process_time() += App::scroll_duration;
            app.needs_redraw();
            vertical.sample({{1, 500, 300}}, 301000, false, true);
            app.gesture(vertical.sample({{1, 500, 230}}, 401000, false, true));
            app.gesture(vertical.sample({{1, 500, 230}, {2, 600, 250}}, 501000, false, true));
            check(!app.drag_axis_ && app.top_ == original_top, "Multitouch did not cancel a live reader drag");
            app.gesture({reader::controls::GestureKind::Swipe, 700, 200, -80, 70, 1, 780, 130});
            check(app.top_ == original_top, "Diagonal reading gesture accidentally turned a page");
            app.gesture({reader::controls::GestureKind::Swipe, 500, 220, -250, 0, 1, 750, 220});
            check(app.top_ > original_top, "Reading swipe did not turn a page");
            const auto page_top = app.top_;
            app.input(SCE_CTRL_CROSS);
            check(app.screen_ == Screen::Contents, "Reader Cross is not Contents");
            app.input(SCE_CTRL_CIRCLE);
            check(app.top_ == page_top, "Contents Back lost reading position");
            verify_footer_fit(app);
            footer(SCE_CTRL_START);
            check(app.menu_title_ == "Reading controls", "Touch-only Reading controls failed");
            check(app.menu_[1].label == "Chapters" && app.menu_[4].command == Command::BookmarkActions,
                  "Reading controls did not group bookmarks or rename Chapters");
            reader::font_draws.clear();
            reader::capture_font_draws = true;
            app.draw_frame();
            reader::capture_font_draws = false;
            bool select_hint = false, close_hint = false;
            for (const auto &draw : reader::font_draws)
            {
                select_hint = select_hint || (draw.text == "Select" && draw.y == 527);
                close_hint = close_hint || (draw.text == "Close" && draw.y == 527);
            }
            check(select_hint && close_hint, "Popup does not show Select and Close in the bottom bar");
            footer(SCE_CTRL_CROSS);
            check(app.menu_title_ == "Read aloud (TTS)", "Bottom-bar Select did not activate the popup selection");
            footer(SCE_CTRL_CIRCLE);
            check(app.menu_title_ == "Reading controls", "Bottom-bar Close did not return from submenu");
            check(app.widgets().size() == app.menu_.size(), "Reader popup hides actions behind pages");
            // Save bookmark through the menu, then through a long press. Neither
            // action should accidentally open Reader Settings.
            const auto bookmark_row = app.menu_layout().row(4);
            tap(bookmark_row.x + 60, bookmark_row.y + 17);
            check(app.menu_title_ == "Bookmarks" && app.menu_parents_.size() == 1 && app.menu_.size() == 3,
                  "Bookmarks did not open one submenu");
            footer(SCE_CTRL_CIRCLE);
            check(app.menu_title_ == "Reading controls" && app.menu_selected_ == 4,
                  "Bookmarks Back did not restore its parent selection");
            footer(SCE_CTRL_CROSS);
            const auto save_row = app.menu_layout().row(0);
            tap(save_row.x + 60, save_row.y + 17);
            check(app.menu_.empty() && app.screen_ == Screen::Reader && app.progress_.has_bookmark,
                  "Menu bookmark action did not share the bookmark operation");
            app.gesture({reader::controls::GestureKind::Hold, 500, 220, 0, 0, 1, 500, 220});
            check(app.screen_ == Screen::Reader && app.selecting_passage_, "Hold did not enter passage selection");
            app.input(SCE_CTRL_CIRCLE);
            check(!app.selecting_passage_, "Circle did not cancel passage selection");
            app.input(SCE_CTRL_TRIANGLE);
            app.input(SCE_CTRL_SQUARE);
            check(app.screen_ == Screen::Reader && app.menu_.empty(), "Removed Reader shortcuts still open screens");
            app.input(SCE_CTRL_START);
            choose_menu(app, Command::BookmarkActions);
            choose_menu(app, Command::Bookmarks);
            check(app.screen_ == Screen::Bookmarks, "Reader Bookmarks menu action failed");
            app.gesture({reader::controls::GestureKind::Swipe, 300, 180, 0, -120, 1, 300, 300});
            check(app.bookmark_selected_ >= 3, "Bookmarks cannot be browsed by touch");
            footer(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Reader && app.nav_active_ == 1 && app.top_ == page_top, "Bookmarks Back restored wrong context");
            app.progress_.has_bookmark = false;
            footer(SCE_CTRL_SQUARE);
            check(app.progress_.has_bookmark && app.progress_.bookmark == app.lines_[app.top_].offset,
                  "Touch Bookmark does not share the Square shortcut action");
            reader_settings(app);
            app.set_focus(1000);
            app.input(SCE_CTRL_RIGHT);
            app.input(SCE_CTRL_CIRCLE | SCE_CTRL_CROSS);
            settle_reader_load(app);
            check(app.screen_ == Screen::Reader && app.settings_.reading_font == 1, "Simultaneous cancel/confirm did not return to Reader");
            reader_settings(app);
            tap(424, reader::ui::settings_row(0).y + 42);
            check(app.settings_.reading_font == 0 && reader::load_settings(settings_path).reading_font == 0,
                  "Touch-only Settings change did not auto-apply");
            tap(590, reader::ui::settings_row(0).y + 42);
            check(app.settings_.reading_font == 1 && reader::load_settings(settings_path).reading_font == 1,
                  "Touch-only Settings change did not auto-apply Atkinson");
            footer(SCE_CTRL_CIRCLE);
            settle_reader_load(app);
            check(app.screen_ == Screen::Reader && app.settings_.reading_font == 1, "Settings Back did not return to Reader");
            reader_settings(app);
            check(app.screen_ == Screen::Settings, "Settings still has duplicate Apply buttons");
            verify_footer_fit(app);
            // Direct controls choose their displayed value, including repeated taps.
            const auto size_track = reader::ui::settings_slider(1);
            tap(size_track.x + size_track.width - 1, size_track.y + 16);
            check(app.settings_.font == 2 && app.setting_row_ == 1, "Font slider did not select its last step");
            tap(size_track.x, size_track.y + 16);
            check(app.settings_.font == 0, "Font slider did not select its first step");
            const auto spacing_track = reader::ui::settings_slider(2);
            tap(spacing_track.x + spacing_track.width / 2, spacing_track.y + 16);
            check(app.settings_.spacing == 1, "Spacing slider did not select its middle step");
            // Reading tab has 7 items (5 visible): Typeface, Font size, Line spacing, Margins, Text alignment, Indent, Spacing.
            check(app.widgets().size() == 5, "Reading tab should show 5 visible rows");
            reader::font_draws.clear();
            reader::capture_font_draws = true;
            app.draw_frame();
            reader::capture_font_draws = false;
            bool typeface_above = false;
            for (const auto &draw : reader::font_draws)
                if (draw.text == "Typeface")
                    typeface_above = draw.y < reader::ui::settings_row(0).y + 58;
            check(typeface_above && reader::ui::settings_row(1).y - reader::ui::settings_row(0).y == reader::ui::settings_pitch,
                  "Typeface label is not above its selector in the shared settings panel");
            const auto size_row = reader::ui::settings_row(1);
            tap(300, size_row.y + 14);
            check(app.settings_.font == 0 && app.setting_row_ == 1, "Tapping a setting label changed its value");
            for (int immersive = 0; immersive < 2; ++immersive)
            {
                app.settings_.immersive = immersive;
                reader::font_draws.clear();
                reader::capture_font_draws = true;
                app.draw_frame();
                reader::capture_font_draws = false;
                bool preview_controls = false;
                for (const auto &draw : reader::font_draws)
                    preview_controls = preview_controls || draw.text == "Chapter 1";
                check(!preview_controls, "Reading preview still shows reading-view controls");
                for (const auto &draw : reader::font_draws)
                    check(draw.text.find("Touch sliders or arrows") == std::string::npos, "Settings retains the removed instruction");
            }
            // Test Margins (slot 3 in Reading tab) and scrolling through Reading tab.
            app.set_focus(1002);
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 5, "Margins cannot be reached from Line spacing in Reading tab");
            app.input(SCE_CTRL_RIGHT);
            check(app.settings_.margin == 2, "Right did not widen the reading margins");
            const auto margin_row = reader::ui::settings_row(3);
            tap(424, margin_row.y + 42);
            check(app.settings_.margin == 1 && app.setting_row_ == 5, "Touch cannot change Margins in Reading tab");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 11, "Reading tab did not move to Text alignment");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 12 && app.setting_first_ == 1, "Reading tab did not scroll down to Paragraph indent");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 13 && app.setting_first_ == 2, "Reading tab did not scroll down to Paragraph spacing");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 20 && app.setting_first_ == 3, "Reading tab did not scroll down to Reading layout");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 21 && app.setting_first_ == 4, "Reading tab did not scroll down to Auto-scroll speed");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 22 && app.setting_first_ == 5, "Reading tab did not scroll down to Auto-scroll next ch");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 22 && app.setting_first_ == 5, "Focus moved below Auto-scroll next ch");

            // Switch to Display tab via Triangle: App theme (18), Page theme (3), Page effect (4), Night dimmer (9), Blue-light filter (10).
            app.input(SCE_CTRL_TRIANGLE);
            check(app.setting_tab_ == 1 && app.setting_row_ == 18 && app.widgets().size() == 5,
                  "Triangle did not switch Settings to Display tab");
            const auto theme_row = reader::ui::settings_row(1);
            tap(424, theme_row.y + 42);
            tap(424, theme_row.y + 42);
            check(app.settings_.theme == 0 && app.setting_row_ == 3, "Theme arrows cannot select Night");
            tap(604, theme_row.y + 42);
            check(app.settings_.theme == 1, "Theme arrows cannot select Paper");
            tap(604, theme_row.y + 42);
            check(app.settings_.theme == 2, "Theme arrows cannot select Sepia");
            tap(604, theme_row.y + 42);
            check(app.settings_.theme == 3, "Theme arrows cannot select OLED");
            tap(604, theme_row.y + 42);
            tap(604, theme_row.y + 42);
            check(app.settings_.theme == 4 && palettes[3].background == rgb(0, 0, 0) && palettes[4].background == rgb(0, 0, 0) &&
                      palettes[4].text != palettes[3].text,
                  "OLED themes lack distinct text colors on pure black");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 4, "Page effect cannot be reached from Page theme");
            app.input(SCE_CTRL_LEFT);
            check(app.settings_.page_effect == 0, "Page effect cannot select Page Curl");
            app.input(SCE_CTRL_RIGHT);
            check(app.settings_.page_effect == 1, "Page effect cannot select Slide and Fade");
            const auto effect_row = reader::ui::settings_row(2);
            tap(590, effect_row.y + 42);
            check(app.settings_.page_effect == 2, "Touch cannot select None");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 9, "Display tab did not move to Night dimmer");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 10, "Display tab did not move to Blue-light filter");

            // Switch to Library tab via Triangle, then System tab via Triangle.
            app.input(SCE_CTRL_TRIANGLE);
            check(app.setting_tab_ == 2 && app.setting_row_ == 15 && app.widgets().size() == 5,
                  "Triangle did not switch Settings to Library tab");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 16, "Library tab did not move to Library grid size");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 17, "Library tab did not move to Cover titles");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 14, "Library tab did not move to Auto-scan books");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 30, "Library tab did not move to Welcome guide");
            app.input(SCE_CTRL_TRIANGLE);
            check(app.setting_tab_ == 3 && app.setting_row_ == 6 && app.widgets().size() == 5,
                  "Triangle did not switch Settings to System tab");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 19, "System tab did not move to Status position");
            app.input(SCE_CTRL_RIGHT);
            check(app.settings_.status_bar_position == static_cast<int>(reader::StatusBarPosition::TopLeft) &&
                      reader::load_settings(settings_path).status_bar_position == static_cast<int>(reader::StatusBarPosition::TopLeft),
                  "Status position did not auto-apply");
            app.input(SCE_CTRL_LEFT);
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 7, "System tab did not move to Confirm button");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 8, "System tab did not move to Rear touch");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 24, "System tab did not move to Sound effects");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 25, "System tab did not move to Read aloud (TTS)");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 26, "System tab did not move to TTS voice");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 27, "System tab did not move to TTS pitch");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 28, "System tab did not move to Online dictionary");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 29, "System tab did not move to Select button");
            app.input(SCE_CTRL_DOWN);
            check(app.setting_row_ == 29, "Focus moved below Select button");
            footer(SCE_CTRL_SELECT);
            check(app.settings_.reading_font == 0 && app.settings_.page_effect == 0 &&
                      reader::load_settings(settings_path).reading_font == 0,
                  "Touch Settings reset did not auto-apply defaults");
            footer(SCE_CTRL_CIRCLE);
            settle_reader_load(app);
            check(app.screen_ == Screen::Reader && app.settings_.reading_font == 0 && app.settings_.page_effect == 0,
                  "Settings Back did not preserve auto-applied reset");
            reader_settings(app);
            app.select_settings_tab(1);
            app.set_focus(1004);
            app.input(SCE_CTRL_LEFT);
            check(app.settings_.page_effect == 0 && reader::load_settings(settings_path).page_effect == 0,
                  "Auto-apply did not persist Page Curl");
            app.input(SCE_CTRL_RIGHT);
            check(app.settings_.page_effect == 1 && reader::load_settings(settings_path).page_effect == 1,
                  "Auto-apply did not persist Slide and Fade");
            footer(SCE_CTRL_CIRCLE);
            settle_reader_load(app);

            // Modal isolation also covers START, sidebars, gestures and shortcuts.
            app.message_ = "Modal failure";
            const auto modal_context = app.input_context();
            const auto modal_top = app.top_;
            for (const auto key : {SCE_CTRL_START, SCE_CTRL_TRIANGLE, SCE_CTRL_SQUARE, SCE_CTRL_SELECT, SCE_CTRL_RTRIGGER})
                app.input(key);
            tap(60, 170);
            app.gesture({reader::controls::GestureKind::Swipe, 500, 220, -250, 0, 1, 750, 220});
            check(app.input_context() == modal_context && app.top_ == modal_top, "Error modal leaked input to Reader");
            footer(SCE_CTRL_CIRCLE);
            check(app.message_.empty(), "Touch-only error dismissal failed");
            if (!app.immersive_)
            {
                app.toggle_immersive();
                settle_reader_load(app);
            }
            const auto hidden_anchor = app.lines_[app.top_].offset;
            tap(480, 490);
            settle_reader_load(app);
            check(!app.immersive_ && app.menu_.empty() && app.lines_[app.top_].offset == hidden_anchor,
                  "Center tap did not show reading bars at the same anchor");
            check(app.bars_until_ && app.turn_page_, "Reading bars have no visibility transition");
            app.draw();
            check(app.needs_redraw(), "Bar crossfade stops after one frame");
            test_process_time() += App::bars_duration;
            app.needs_redraw();
            app.draw();
            check(!app.bars_until_, "Bar crossfade did not finish");
            const auto visible_anchor = app.lines_[app.top_].offset;
            tap(480, 220);
            settle_reader_load(app);
            check(app.immersive_ && app.menu_.empty() && app.lines_[app.top_].offset == visible_anchor &&
                      reader::load_settings(settings_path).immersive == 1,
                  "Center tap did not hide and persist reading bars");
            reader::font_draws.clear();
            reader::capture_font_draws = true;
            app.draw_frame();
            reader::capture_font_draws = false;
            for (const auto &draw : reader::font_draws)
                check(draw.role != reader::FontRole::Interface || draw.text.find("Chapter ") != 0,
                      "Hidden reading bars still draw chapter information");
            tap(480, 220);
            settle_reader_load(app);
            check(!app.immersive_ && app.menu_.empty(), "Repeated center tap opened options");

            // Exercise held state through the actual screen dispatcher, including
            // a press which opens a dialog while a navigation key is still down.
            reader::controls::Repeat buttons;
            std::uint64_t now = 1000;
            const auto poll = [&](unsigned held)
            {
                const auto context = app.input_context();
                app.input(buttons.sample(held, app.repeatable_buttons(), now));
                if (context != app.input_context())
                    buttons.cancel_until_release(held);
                now += 400000;
            };
            poll(SCE_CTRL_START | SCE_CTRL_DOWN);
            const auto first_tile = app.menu_selected_;
            poll(SCE_CTRL_START | SCE_CTRL_DOWN);
            check(app.menu_selected_ == first_tile, "Held navigation leaked into a new modal");
            poll(0);
            poll(SCE_CTRL_CIRCLE);
            poll(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Reader && app.menu_.empty(), "Held modal Back exited Reader");
            poll(0);
            poll(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Library, "Fresh Back was delayed after release");
            app.navigate(0);
            reader::controls::Repeat sidebar;
            check(sidebar.sample(SCE_CTRL_RTRIGGER, app.repeatable_buttons(), 1000) == SCE_CTRL_RTRIGGER &&
                      sidebar.sample(SCE_CTRL_RTRIGGER, app.repeatable_buttons(), 900000) == 0,
                  "Held sidebar trigger cycles destinations");

            // Contextual Triangle shortcuts must reach their implementation.
            app.publication_.chapters.push_back({"Chapter 1", ""});
            app.screen_ = Screen::Contents;
            app.input(SCE_CTRL_TRIANGLE);
            check(app.ime_active_ && app.menu_.empty(), "Contents Triangle was intercepted by Options");
            app.ime_active_ = false;
            app.screen_ = Screen::Image;
            app.zoom_ = 3;
            app.pan_x_ = 30;
            app.pan_y_ = 20;
            app.input(SCE_CTRL_TRIANGLE);
            check(app.zoom_ == 1 && app.pan_x_ == 0 && app.pan_y_ == 0, "Viewer Triangle does not fit image");
            app.zoom_ = 2;
            app.gesture({reader::controls::GestureKind::Transform, 400, 200, 10, 10, 1.25f, 400, 500});
            check(app.zoom_ == 2, "Viewer transformed a gesture starting in the footer");
            app.image_return_ = Screen::Reader;
            footer(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Reader, "Viewer touch Back lost its origin");
            app.image_return_ = Screen::Illustrations;
            app.screen_ = Screen::Image;
            footer(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Illustrations, "Viewer touch Back skipped the illustration list");
            app.input(SCE_CTRL_CIRCLE);
            app.input(SCE_CTRL_CIRCLE);
            footer(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Library, "Touch Reader Back failed");
            const auto about_nav = reader::ui::sidebar_item(4);
            tap(about_nav.x + about_nav.width / 2, about_nav.y + about_nav.height / 2);
            check(app.screen_ == Screen::About, "Touch-only About entry failed");
            const auto credits = reader::ui::about_action(1);
            tap(credits.x + credits.width / 2, credits.y + credits.height / 2);
            check(app.feedback_active(), "Touch-only credits failed");
            footer(SCE_CTRL_CIRCLE);
            const auto home_nav = reader::ui::sidebar_item(0);
            tap(home_nav.x + home_nav.width / 2, home_nav.y + home_nav.height / 2);
            check(app.screen_ == Screen::Home, "Touch-only Home return failed");
            app.navigate(1);
            app.input(SCE_CTRL_SELECT);
            check(app.screen_ == Screen::Library, "Removed Library Select shortcut is still active");
            app.perform({"Browse Online", 0, Command::Online});
            check(app.screen_ == Screen::Sources, "Browse Online action failed");
            footer(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Library, "Touch-only Sources Back failed");
            // An unknown source fails before HTTP. Inspect the actual dispatched
            // request without contacting a catalog or changing the service API.
            for (const auto screen : {Screen::Catalog, Screen::Novel, Screen::OnlineChapters})
            {
                App online(&font);
                online.message_.clear();
                online.screen_ = screen;
                online.online_source_ = "input-test-no-source";
                online.online_catalog_.next = "https://invalid.invalid/next";
                online.input(SCE_CTRL_TRIANGLE);
                check(online.menu_.empty(), "Online Triangle was intercepted by generic Options");
                check(online.retry_request_.action == (screen == Screen::Catalog ? reader::online::Action::Browse : reader::online::Action::Chapters),
                      "Online Triangle dispatched the wrong request");
                if (screen == Screen::Catalog)
                    check(online.retry_request_.url == online.online_catalog_.next, "Catalog Triangle lost next page");
            }
        }
        static void cache_regressions()
        {
            std::vector<std::string> names;
            for (int i = 0; i < 30; ++i)
            {
                const auto name = "cache-" + std::to_string(i) + ".txt";
                names.push_back(name);
                std::ofstream book(books_directory + '/' + name);
                book << "Original bookmarked passage.\n\nAnother page.\n";
                reader::Progress saved;
                saved.has_bookmark = true;
                check(reader::save_progress(reader::progress_path(progress_directory, name), saved), "Cache progress fixture");
            }
            check(reader::save_library(library_path, names), "Cache library fixture");
            reader::Settings cache_settings{};
            cache_settings.auto_scan_books = false;
            check(reader::save_settings(settings_path, cache_settings), "Cache settings fixture");
            vita2d_pgf font;
            App app(&font);
            app.message_.clear();
            check(app.bookmark_previews_.size() == 3 && app.covers_.empty() && !app.library_assets_.busy(),
                  "Startup did not prepare only the first bookmark page and saved thumbnails");
            check(app.focus_memory_.empty() && app.library_views_.empty(), "Startup changed navigation history");
#ifdef NOVELREADER_PROFILE
            reader::perf::reset();
#endif
            std::atomic<bool> release_cover{false};
            auto &first_item = app.entries_[app.order_.front()];
            first_item.cover_path = "pending.png";
            app.queue_library_asset({LibraryAsset::Kind::Cover, first_item.path, app.library_assets_revision_},
                                    [&](LibraryAsset &)
                                    {
                                        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                                        while (!release_cover && std::chrono::steady_clock::now() < deadline)
                                            std::this_thread::sleep_for(std::chrono::milliseconds(1));
                                    });
            app.navigate(1);
            app.draw();
            const bool grid_presented_while_busy = app.screen_ == Screen::Library && app.library_assets_.busy();
#ifdef NOVELREADER_PROFILE
            const bool art_still_pending = reader::perf::samples()[static_cast<unsigned>(reader::perf::Event::FirstLibrary)].calls == 1 &&
                                           reader::perf::samples()[static_cast<unsigned>(reader::perf::Event::FirstLibraryCovers)].calls == 0;
#endif
            app.invalidate_book_assets(first_item);
            first_item.cover_path.clear();
            release_cover = true;
            settle_visible_assets(app);
            check(grid_presented_while_busy && app.covers_.empty(), "An in-flight thumbnail blocked Library or survived invalidation");
#ifdef NOVELREADER_PROFILE
            check(art_still_pending, "The first grid and settled artwork timings were not separated");
#endif
            app.navigate(2);
            settle_visible_assets(app);
            check(app.bookmark_previews_.size() == 3, "Visible bookmark previews were not cached");
#ifdef NOVELREADER_PROFILE
            check(reader::perf::samples()[static_cast<unsigned>(reader::perf::Event::BookmarkPreview)].calls == 1,
                  "First Bookmarks visit should reload only the passage explicitly invalidated by the test");
            for (const auto event : {reader::perf::Event::FirstLibrary, reader::perf::Event::FirstLibraryCovers})
                check(reader::perf::samples()[static_cast<unsigned>(event)].calls == 1, "First Library visit did not record a presentation");
#endif
            const auto first_preview = app.bookmark_previews_.front().quote;
#ifdef NOVELREADER_PROFILE
            reader::perf::reset();
#endif
            for (int i = 0; i < 10; ++i)
            {
                app.navigate(0);
                app.draw();
                app.navigate(1);
                app.draw();
                app.navigate(2);
                app.draw();
            }
            check(app.bookmark_previews_.front().quote == first_preview, "Warm navigation lost preview contents");
#ifdef NOVELREADER_PROFILE
            for (const auto event : {reader::perf::Event::Scan, reader::perf::Event::Metadata, reader::perf::Event::Chapter,
                                     reader::perf::Event::SettingsWrite, reader::perf::Event::LibraryOrder})
                check(reader::perf::samples()[static_cast<unsigned>(event)].calls == 0, "Warm navigation repeated I/O or sorting");
#endif
            for (std::size_t page = 0; page < 10; ++page)
            {
                app.bookmark_selected_ = page * 3;
                settle_visible_assets(app);
            }
            check(app.bookmark_previews_.size() == 24, "Bookmark preview cache is not bounded");
            app.bookmark_selected_ = 0;
            const auto bookmark_count = app.bookmarks().size();
            app.input(SCE_CTRL_SQUARE);
            check(app.bookmarks().size() == bookmark_count, "Square still deletes bookmarks");
            app.bookmarks_tab_ = 0; // Square toggled to Highlights & Notes tab; return to Bookmarks tab
            app.show_more();
            check(app.menu_.size() == 2 && app.menu_[0].label == "Open" && app.menu_[1].label == "Remove", "Bookmarks Options contains unrelated actions");
            app.input(SCE_CTRL_DOWN);
            app.input(SCE_CTRL_CROSS);
            app.normalize_focus();
            check(app.menu_selected_ == 1 && app.menu_parents_.size() == 1 && app.bookmarks().size() == bookmark_count, "Bookmark removal skipped confirmation");
            app.input(SCE_CTRL_CIRCLE);
            check(app.menu_.size() == 2 && app.menu_[1].command == Command::DeleteBookmark, "Cancel did not return to Bookmark Options");
            app.input(SCE_CTRL_CROSS);
            app.set_focus(2000);
            app.input(SCE_CTRL_CROSS);
            check(app.bookmarks().size() == 29 && !reader::load_progress(reader::progress_path(progress_directory, names[0])).has_bookmark,
                  "Bookmark deletion did not invalidate membership/persist");
            app.message_.clear();
            app.navigate(1);
            for (int run = 0; run < 6; ++run)
            {
                const auto name = names[run % 3];
                app.refresh_library(name);
                app.open();
                settle_reader_load(app);
                check(app.screen_ == Screen::Reader, "Repeated book open failed");
                check(app.needs_redraw(), "Loading draw consumed the completed reader redraw");
                app.message_.clear();
                app.perform({"Save bookmark", 0, Command::SaveBookmark});
                app.input(SCE_CTRL_CIRCLE);
                check(app.screen_ == Screen::Library && app.book_.text.empty() && app.lines_.empty() && app.publication_.chapters.empty(),
                      "Reader exit retained book buffers or changed destination");
                check(app.selected_filename() == name, "Reader exit lost selected book");
            }
            app.message_.clear();
            app.begin_import();
            check(app.collection_suspended_ && app.collection_entries_.size() == 31, "Import discarded the cached collection");
            app.input(SCE_CTRL_CIRCLE);
            check(!app.collection_suspended_ && app.entries_.size() == 31, "Import cancel did not restore cached collection");
            app.message_.clear();
            app.begin_import();
            app.perform({"Online", 0, Command::Online});
            app.input(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Library && !app.collection_suspended_ && app.entries_.size() == 31,
                  "Online shortcut from import did not restore collection");
            // Refreshing storage roots leaves unrelated cached book resources intact.
            {
                std::ofstream changed(books_directory + '/' + names[1]);
                changed << "Replacement passage for the same book.\n";
            }
            app.begin_import();
            app.scan({}, true);
            app.input(SCE_CTRL_CIRCLE);
            app.message_.clear();
            app.navigate(2);
            app.bookmark_selected_ = 0;
            settle_visible_assets(app);
            bool replacement = false;
            for (const auto &preview : app.bookmark_previews_)
                replacement = replacement || preview.quote.find("Replacement passage") != std::string::npos;
            check(!replacement, "Storage refresh unnecessarily rebuilt unrelated bookmark resources");
            app.navigate(1);
            app.refresh_library(names[1]);
            app.perform({"Remove", 0, Command::ConfirmRemoveBook});
            app.message_.clear();
            check(app.entries_.size() == 30 && app.bookmarks().size() == 29, "Removal left stale collection/bookmark membership");
            check(app.add_to_library(names[1]), "Could not reimport removed book");
            app.navigate(1);
            check(app.entries_.size() == 31 && app.bookmarks().size() == 29 &&
                      !reader::load_progress(reader::progress_path(progress_directory, names[1])).has_bookmark,
                  "Reimport restored deleted progress");
            for (auto &item : app.entries_)
                if (!item.guide)
                    item.cover_path = "missing.png";
            for (std::size_t i = 0; i < app.order_.size(); i += 4)
            {
                app.selected_ = i;
                app.ensure_library_visible();
                settle_visible_assets(app);
            }
            check(app.covers_.size() == App::cover_cache_limit, "Cover cache is not bounded");
            const auto count = app.covers_.size();
            app.navigate(2);
            app.sync_covers();
            check(app.covers_.size() == count, "Leaving Library discarded its covers");
            app.update_cover();
            check(app.cover_key_.empty(), "Bookmarks decoded an invisible full-size cover");
            app.screen_ = Screen::Library;
            app.importing_ = true;
            app.update_cover();
            check(app.cover_key_.empty(), "Import rows decoded an invisible full-size cover");
            app.importing_ = false;
            app.navigate(0);
            app.update_cover();
            check(app.cover_key_.empty(), "Home decoded an invisible full-size cover");
            app.message_.clear();
            app.notice_until_ = 0;
            app.pressed_until_ = 0;
            settle_visible_assets(app);
            if (app.needs_redraw())
                app.draw();
            test_process_time() += 200000;
            if (app.needs_redraw())
                app.draw();
            const auto swaps_before_idle = test_swap_count();
            for (int i = 0; i < 120; ++i)
            {
                app.input(0);
                check(!app.needs_redraw(), "Idle polling invalidates an unchanged screen");
                app.step_frame();
            }
            check(test_swap_count() == swaps_before_idle + 120 && !app.needs_redraw(),
                  "Idle frames must still present buffers for kernel overlay hooks");
            app.input(SCE_CTRL_RTRIGGER);
            check(app.needs_redraw(), "Navigation failed to request redraw");
            app.draw();
            app.notify("Temporary notice");
            check(app.needs_redraw(), "Notice failed to request redraw");
            app.draw();
            test_process_time() += 2800001;
            check(app.needs_redraw() && app.message_.empty(), "Notice expiry failed to request redraw");
            app.draw();
            app.perform({"Feedback"});
            app.draw();
            test_process_time() += 160001;
            check(app.needs_redraw(), "Pressed feedback expiry failed to request redraw");
            app.draw();
            app.ime_active_ = true;
            check(app.needs_redraw(), "System keyboard updates were suspended");
            app.ime_active_ = false;
            test_process_time() = 1000000;

            reader::online::Novel novel{"novgo", "Cached online novel", "Author", "https://novgo.net/cache-test.html", "Description", {}};
            for (int i = 0; i < 1024; ++i)
                novel.chapters.push_back({"Chapter " + std::to_string(i), "https://novgo.net/cache-test/" + std::to_string(i) + ".html", false});
            const std::string basename = reader::online::stable_id(novel.url) + ".nvr";
            const std::string identity = "Online/novgo/" + basename, manifest = books_directory + '/' + identity;
            mkdir((books_directory + "/Online").c_str(), 0777);
            mkdir((books_directory + "/Online/novgo").c_str(), 0777);
            check(reader::online::save_novel(manifest, novel), "Online cache fixture");
            mkdir((books_directory + "/Online/novgo/.chapters").c_str(), 0777);
            mkdir((books_directory + "/Online/novgo/.chapters/" + basename).c_str(), 0777);
            check(reader::online::atomic_write(reader::online::chapter_path(manifest, novel.chapters[0].url), "An offline chapter.\n"), "Offline chapter fixture");
            reader::Progress progress;
            progress.has_bookmark = true;
            check(reader::save_progress(reader::progress_path(progress_directory, identity), progress), "Online progress fixture");
            check(reader::save_library(library_path, {identity}), "Online library fixture");
            App online(&font);
            online.message_.clear();
            online.navigate(1);
            online.refresh_library(identity);
            online.sync_covers();
            std::string png("\x89PNG\r\n\x1a\n", 8);
            png.resize(33);
            png[11] = 13;
            png.replace(12, 4, "IHDR");
            png[19] = 1;
            png[23] = 1;
            check(reader::online::atomic_write(reader::online::cover_path(manifest), png), "Online artwork fixture");
            online.refresh_online_library_item(manifest);
            const auto &artwork_item = online.entries_[online.order_[online.selected_]];
            std::string artwork_bytes, artwork_error;
            check(artwork_item.cover_path == reader::online::cover_path(manifest) &&
                      App::load_cover_bytes(artwork_item.path, artwork_item.cover_path, artwork_bytes, artwork_error) && artwork_bytes == png,
                  "Library artwork was sent to the EPUB loader or lost from metadata");
            for (const auto &cached : online.covers_)
                check(cached.key != manifest, "Cover refresh retained a missing-artwork cache entry");
            settle_visible_assets(online);
            const auto thumbnail = reader::thumbnails::cache_path(thumbnails_directory, manifest);
            const auto artwork_revision = reader::thumbnails::source_revision(artwork_item.cover_path, artwork_item.cover_path);
            check(reader::thumbnails::load(thumbnail, artwork_revision).rgba.size() == 4,
                  "An updated online favorite did not persist its cover thumbnail");
            {
#ifdef NOVELREADER_PROFILE
                const auto before = reader::perf::samples()[static_cast<unsigned>(reader::perf::Event::CoverDecode)].calls;
#endif
                App reopened(&font);
                check(std::any_of(reopened.covers_.begin(), reopened.covers_.end(), [&](const CoverTexture &cover)
                                  { return cover.key == manifest && bool(cover.texture); }),
                      "Startup did not warm the persisted Library cover");
#ifdef NOVELREADER_PROFILE
                check(reader::perf::samples()[static_cast<unsigned>(reader::perf::Event::CoverDecode)].calls == before,
                      "Startup decoded an original cover instead of loading its thumbnail");
#endif
            }
            online.open();
            check(online.screen_ == Screen::Novel && online.offline_count_ == 1, "Online summary fixture");
            online.normalize_focus();
            check(focus(online) == 200, "Online details do not focus the reading CTA");
            check(online.toolbar()[0].label == "Select" && online.toolbar()[0].enabled &&
                      online.toolbar()[2].label == "Add to Library" && !online.toolbar()[2].enabled,
                  "Details footer labels or saved-book dimming changed");
            const auto enlarged = reader::ui::details_cover();
            check(enlarged.width > 198 && enlarged.y == 72 && enlarged.y + enlarged.height == 452,
                  "Shared details artwork does not align with the progress card");
            online.show_more();
            for (const auto &action : online.menu_)
                check(action.button != SCE_CTRL_SELECT && action.command != Command::Exit,
                      "Online details Options retained reading or exit actions");
            online.input(SCE_CTRL_CIRCLE);
            check(online.widgets().size() == 5, "Unified online details lost description or actions");
            const auto chapters = reader::ui::details_secondary(true);
            online.gesture({reader::controls::GestureKind::Tap, float(chapters.x + 50), float(chapters.y + 28)});
            check(online.screen_ == Screen::OnlineChapters, "Unified details Chapters CTA failed");
            check(online.page_limit() == 5 && online.widgets().size() == 5, "Online chapter layout does not expose five rows");
            online.set_focus(1004);
            online.input(SCE_CTRL_DOWN);
            check(online.online_selected_ == 5 && focus(online) == 1005 && online.widgets().front().target.box.x == 288,
                  "Chapter navigation did not cross into the next page beside the cover");
            online.draw_frame();
            online.input(SCE_CTRL_LEFT);
            check(online.online_selected_ == 0, "Chapter page-back did not restore the first page");
            online.input(SCE_CTRL_CIRCLE);
            check(online.screen_ == Screen::Novel, "Chapters Back lost online details");
            online.online_novel_.description = std::string(1000, 'a');
            online.set_focus(1000);
            online.input(SCE_CTRL_DOWN);
            check(online.toolbar()[0].label == "Select" && !online.toolbar()[0].enabled, "Select is not dimmed on the summary");
            online.set_focus(201);
            check(online.toolbar()[0].label == "Select" && online.toolbar()[0].enabled, "Select label changes with focused actions");
            online.set_focus(1000);
            check(online.description_row_ == 1, "Unified description does not scroll");
            online.input(SCE_CTRL_CROSS);
            check(online.screen_ == Screen::Novel, "Description activation unexpectedly navigated away");
            reader::font_draws.clear();
            reader::capture_font_draws = true;
            online.draw_frame();
            reader::capture_font_draws = false;
            bool artwork_title = false, reading_cta = false, offline_stat = false;
            for (const auto &draw : reader::font_draws)
            {
                artwork_title = artwork_title || (draw.text == novel.title && draw.x == 288 && draw.y == 90);
                reading_cta = reading_cta || draw.text == "Start Reading";
                offline_stat = offline_stat || draw.text == "Available offline";
            }
            check(artwork_title && reading_cta && offline_stat, "Online details do not share the downloaded layout");
            online.set_focus(200);
            online.input(SCE_CTRL_CROSS);
            for (int i = 0; i < 500 && online.online_busy_; ++i)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                online.input(0);
            }
            settle_reader_load(online);
            check(online.screen_ == Screen::Reader && !online.online_busy_, "Unified online Read CTA cannot open an offline chapter");
#ifdef NOVELREADER_PROFILE
            reader::perf::reset();
#endif
            online.input(SCE_CTRL_CIRCLE);
            check(online.screen_ == Screen::OnlineChapters && online.online_saved_chapter_ == 0 && online.offline_count_ == 1,
                  "Online exit lost destination/progress/availability");
#ifdef NOVELREADER_PROFILE
            check(reader::perf::samples()[static_cast<unsigned>(reader::perf::Event::Metadata)].calls == 0 &&
                      reader::perf::samples()[static_cast<unsigned>(reader::perf::Event::OfflineProbe)].calls == 0,
                  "Online exit reopened the manifest or probed every chapter");
#endif
            std::swap(novel.chapters[0], novel.chapters[1]);
            check(reader::online::save_novel(manifest, novel), "Cannot reorder online fixture");
            online.refresh_online_library_item(manifest);
            check(online.entries_[0].progress.bookmark_chapter == 1 && online.bookmark_previews_.empty(),
                  "Online refresh retained stale bookmark identity/quote");
            check(online.add_to_library(names[0]), "Cannot add unrelated book for removal regression");
            online.message_.clear();
            online.refresh_library(names[0]);
            check(online.selected_filename() == names[0], "Removal regression did not select an unrelated library book");
            const auto remove_option = [&]()
            {
                for (std::size_t i = 0; i < online.menu_.size(); ++i)
                    if (online.menu_[i].command == Command::RemoveBook)
                        return static_cast<int>(i);
                return -1;
            };
            online.screen_ = Screen::OnlineChapters;
            online.show_more();
            check(remove_option() >= 0, "Saved online chapter list has no Remove option");
            online.close_menu();
            online.screen_ = Screen::Novel;
            online.show_more();
            const auto remove = remove_option();
            check(remove >= 0, "Saved online details have no Remove option");
            online.set_focus(2000 + remove);
            online.input(SCE_CTRL_CROSS);
            online.normalize_focus();
            check(online.menu_selected_ == 1, "Online removal does not default to Keep");
            online.input(SCE_CTRL_CROSS);
            check(online.in_library(), "Cancel removed an online favorite");
            const auto chapter_file = reader::online::chapter_path(manifest, novel.chapters[0].url);
            const auto download_folder = chapter_file.substr(0, chapter_file.find_last_of('/'));
            check(reader::online::atomic_write(download_folder + "/orphan.txt", "Old chapter") &&
                      reader::online::atomic_write(download_folder + "/interrupted.txt.tmp", "Partial chapter"),
                  "Cannot create cleanup regression files");
            online.show_more();
            online.set_focus(2000 + remove_option());
            online.input(SCE_CTRL_CROSS);
            online.set_focus(2000);
            online.input(SCE_CTRL_CROSS);
            for (int i = 0; i < 2000 && online.online_busy_; ++i)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                online.input(0);
            }
            check(!online.online_busy_ && !online.retry_available_, "Downloaded book cleanup did not complete");
            check(online.screen_ == Screen::Library && !online.in_library() && online.library_books_ == std::vector<std::string>{names[0]},
                  "Online removal removed the selected background book or retained the favorite");
            std::vector<std::string> persisted;
            check(reader::load_library(library_path, persisted) && persisted == online.library_books_, "Online removal was not persisted");
            reader::online::Novel kept;
            check(!reader::online::load_novel(manifest, kept, artwork_error) && !reader::online::cached(manifest, novel.chapters[1].url) &&
                      !reader::online::load_cover(manifest, artwork_bytes, artwork_error) &&
                      reader::load_progress(reader::progress_path(progress_directory, identity)).last_read == 0,
                  "Removing an online favorite retained downloads, artwork, or progress");
            SceIoStat deleted_folder{};
            check(sceIoGetstat(download_folder.c_str(), &deleted_folder) < 0, "Cleanup retained orphaned or partial chapter files");
            online.message_.clear();
            online.screen_ = Screen::Novel;
            online.show_more();
            check(remove_option() == -1, "Unsaved online novel still offers removal");
            online.close_menu();
        }
#ifdef NOVELREADER_PROFILE
        static void benchmark()
        {
            // Real files, progress and layout; Vita font/GPU/input APIs are mocked.
            std::vector<std::string> names;
            const std::string paragraph = "A quiet adventure follows a winding path beyond the mountains.\n\n";
            for (int i = 0; i < 512; ++i)
            {
                const auto name = "perf-" + std::to_string(i) + ".txt";
                names.push_back(name);
                std::ofstream book(books_directory + '/' + name);
                if (i < 3)
                    for (int j = 0; j < 32768; ++j)
                        book << paragraph;
                else
                    book << paragraph;
                reader::Progress progress;
                progress.has_bookmark = i < 3;
                progress.bookmark = 100;
                check(reader::save_progress(reader::progress_path(progress_directory, name), progress), "Benchmark progress fixture");
            }
            check(reader::save_library(library_path, names), "Benchmark collection fixture");
            check(reader::save_settings(settings_path, {}), "Benchmark settings fixture");
            vita2d_pgf font;
            App app(&font);
            app.message_.clear();
            reader::perf::reset();
            for (int i = 0; i < 12; ++i)
            {
                app.navigate(1);
                app.draw();
                app.navigate(0);
                app.draw();
                app.navigate(2);
                app.draw();
                app.navigate(1);
                app.draw();
            }
            std::cout << "Warm navigation (512 TXT, three 2 MiB bookmarks, 12 cycles)\n";
            reader::perf::dump(stdout);
            reader::perf::reset();
            app.refresh_library("perf-511.txt");
            app.open();
            settle_reader_load(app);
            app.message_.clear();
            for (int i = 0; i < 12; ++i)
            {
                app.input(SCE_CTRL_CIRCLE);
                app.draw();
                if (i + 1 < 12)
                {
                    app.open();
                    settle_reader_load(app);
                    app.message_.clear();
                }
            }
            std::cout << "Reader open/exit (12 cycles, small TXT)\n";
            reader::perf::dump(stdout);
        }
#endif
        static int focus(App &app)
        {
            app.normalize_focus();
            return app.focus_memory_[app.focus_key()];
        }
        static void verify_graph(App &app)
        {
            const auto controls = app.widgets();
            std::vector<reader::ui::FocusTarget> targets;
            for (const auto &control : controls)
            {
                const auto &b = control.target.box;
                check(control.kind != App::WidgetKind::Sidebar, "Sidebar entered the focus registry");
                check(b.y < reader::ui::toolbar_top, "Footer entered the focus registry");
                check(b.height >= (control.kind == App::WidgetKind::Menu ? 34 : 44), "Native widget is below the minimum target size");
                check(b.width >= 56, "Native widget is too narrow");
                check(b.x >= 0 && b.x + b.width <= 960 && b.y >= 20 && b.y + b.height <= 544, "Native widget is off screen");
                for (const auto &target : targets)
                {
                    check(target.id != control.target.id, "Duplicate control identity");
                    const auto &a = target.box;
                    check(!(a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height),
                          "Native interactive controls overlap");
                }
                targets.push_back(control.target);
            }
            for (const auto &start : targets)
            {
                if (!start.enabled)
                    continue;
                std::vector<int> reached{start.id};
                for (std::size_t i = 0; i < reached.size(); ++i)
                    for (const int next : reader::ui::focus_neighbors(targets, reached[i]))
                        if (std::find(reached.begin(), reached.end(), next) == reached.end())
                            reached.push_back(next);
                for (const auto &target : targets)
                    if (target.enabled)
                        if (std::find(reached.begin(), reached.end(), target.id) == reached.end())
                            throw std::runtime_error("Unreachable control " + std::to_string(target.id) + " from " + std::to_string(start.id) +
                                                     " on screen " + std::to_string(static_cast<int>(app.screen_)) + " / " + app.menu_title_);
            }
            app.draw();
        }
        static void hardware_and_system_polish()
        {
            vita2d_pgf pgf{};
            // 1. System Enter Button = Circle (Auto mode) + 12h clock + battery status strip.
            test_system_enter_button() = SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE;
            test_system_time_format() = SCE_SYSTEM_PARAM_TIME_FORMAT_12HR;
            test_local_time() = {2026, 12, 9, 14, 5, 0, 0};
            test_battery_percent() = 72;
            test_battery_charging() = true;
            {
                App app(&pgf);
                app.message_.clear();
                check(app.circle_confirm(), "Auto confirm mode did not follow system Circle assignment");
                check(app.controller_key(SCE_CTRL_CROSS) == reader::visual::ControllerButton::Circle &&
                          app.controller_key(SCE_CTRL_CIRCLE) == reader::visual::ControllerButton::Cross,
                      "Button hints did not reflect Circle confirm");
                // Physical Circle confirms on Home (opens Library when no recent book, or Reader).
                const auto before = app.screen_;
                app.physical_input(SCE_CTRL_CIRCLE);
                settle_reader_load(app);
                check(app.screen_ != before, "Physical Circle did not confirm in Auto Circle mode");
                // Status strip renders 12h clock ("2:05 PM") and battery ("72%").
                reader::font_draws.clear();
                reader::capture_font_draws = true;
                app.draw_frame();
                reader::capture_font_draws = false;
                bool saw_clock = false, saw_battery = false;
                for (const auto &draw : reader::font_draws)
                {
                    saw_clock = saw_clock || draw.text == "2:05 PM";
                    saw_battery = saw_battery || draw.text == "72%";
                }
                check(saw_clock && saw_battery, "Status strip did not render 12h clock and battery percent");
                // PSTV / unavailable battery (< 0) omits battery percentage cleanly.
                test_battery_percent() = -1;
                test_process_time() += 1500000;
                app.needs_redraw();
                reader::font_draws.clear();
                reader::capture_font_draws = true;
                app.draw_frame();
                reader::capture_font_draws = false;
                saw_battery = false;
                for (const auto &draw : reader::font_draws)
                    saw_battery = saw_battery || (draw.role == reader::FontRole::Interface && draw.text.find('%') != std::string::npos);
                check(!saw_battery, "PSTV unavailable battery still rendered a percentage");
                // Override Confirm button to Cross in Settings (System tab): auto-applies immediately!
                app.navigate(3);
                app.select_settings_tab(3);
                app.input(SCE_CTRL_DOWN);
                check(app.setting_row_ == 19, "Settings System tab did not move to Status position");
                app.input(SCE_CTRL_DOWN);
                check(app.setting_row_ == 7, "Settings System tab did not move to Confirm button");
                app.input(SCE_CTRL_RIGHT); // Auto (0) -> Cross (1)
                check(app.settings_.confirm_button == static_cast<int>(reader::ConfirmButtonMode::Cross),
                      "Could not select Cross override");
                check(!app.circle_confirm(), "Cross override did not auto-apply immediately");
                // Test Status bar modes in immersive Reader: Standard hides, Always shows, Off hides everywhere.
                app.message_.clear();
                test_battery_percent() = 64;
                test_process_time() += 1500000;
                app.needs_redraw();
                app.navigate(1);
                app.filter_ = reader::LibraryFilter::All;
                app.library_query_.clear();
                app.refresh_library("@welcome");
                app.open();
                settle_reader_load(app);
                check(app.screen_ == Screen::Reader, "Could not open reader for status bar check");
                app.immersive_ = true;
                app.settings_.status_bar = static_cast<int>(reader::StatusBarMode::Standard);
                reader::font_draws.clear();
                reader::capture_font_draws = true;
                app.draw_frame();
                reader::capture_font_draws = false;
                saw_clock = false;
                for (const auto &draw : reader::font_draws)
                    saw_clock = saw_clock || draw.text == "2:05 PM";
                check(!saw_clock, "Standard status bar should hide in immersive Reader");
                app.settings_.status_bar = static_cast<int>(reader::StatusBarMode::Always);
                reader::font_draws.clear();
                reader::capture_font_draws = true;
                app.draw_frame();
                reader::capture_font_draws = false;
                saw_clock = false;
                for (const auto &draw : reader::font_draws)
                    saw_clock = saw_clock || draw.text == "2:05 PM";
                check(saw_clock, "Always status bar did not render in immersive Reader");
                app.immersive_ = false;
                app.settings_.status_bar = static_cast<int>(reader::StatusBarMode::Off);
                reader::font_draws.clear();
                reader::capture_font_draws = true;
                app.draw_frame();
                reader::capture_font_draws = false;
                saw_clock = false;
                for (const auto &draw : reader::font_draws)
                    saw_clock = saw_clock || draw.text == "2:05 PM";
                check(!saw_clock, "Off status bar still rendered");
                // Restore default settings on disk for subsequent runs.
                app.settings_ = reader::Settings{};
                reader::save_settings(settings_path, app.settings_);
            }
            test_system_enter_button() = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
            test_system_time_format() = SCE_SYSTEM_PARAM_TIME_FORMAT_24HR;
            test_battery_percent() = 85;
            test_battery_charging() = false;
        }
        static void reading_comfort_and_quick_hud()
        {
            vita2d_pgf pgf{};
            // Slow audio sink that stays Speaking until paused/canceled.
            class SteadySink final : public reader::speech::Audio
            {
                std::atomic<bool> canceled_{false};
                std::atomic<bool> paused_{false};
                std::atomic<std::size_t> offset_{0};

            public:
                bool open(int rate) override { return rate == 16000; }
                bool write(const short *, std::size_t) override
                {
                    for (int i = 0; i < 40 && !canceled_.load(); ++i)
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    return !canceled_.load();
                }
                void close() override {}
                void pause(bool p) override { paused_.store(p); }
                void cancel() override { canceled_.store(true); }
                void begin_segment(std::size_t off) override { offset_.store(off); }
                std::size_t playback_offset() const override { return offset_.load(); }
            };

            const std::string comfort_book = "comfort_fixture.txt";
            {
                std::ofstream fixture(books_directory + '/' + comfort_book);
                for (int i = 0; i < 180; ++i)
                    fixture << "The lantern glowed softly across the quiet valley as the traveler turned another page of the chronicle.\n\n";
            }
            check(reader::save_library(library_path, {comfort_book}), "Cannot save comfort fixture library");
            check(reader::save_progress(reader::progress_path(progress_directory, comfort_book), {}), "Cannot reset comfort progress");
            reader::Settings comfort_settings{};
            comfort_settings.auto_scan_books = false;
            check(reader::save_settings(settings_path, comfort_settings), "Cannot reset settings for comfort test");

            test_power_tick_count() = 0;
            test_last_power_tick_type() = -1;
            {
                App app(&pgf, []
                        { return std::unique_ptr<reader::speech::Audio>(new SteadySink()); });
                app.message_.clear();
                app.navigate(1);
                app.filter_ = reader::LibraryFilter::All;
                app.library_query_.clear();
                app.refresh_library(comfort_book);
                app.open();
                settle_reader_load(app);
                check(app.screen_ == Screen::Reader && app.pages_.size() >= 4, "Comfort fixture did not open with multiple pages");
                check(!app.page_units_.empty() && app.page_units_.back() > 1000, "Reading units were not computed on chapter load");

                // 1. Reader footer displays compact reading time left.
                app.immersive_ = false;
                reader::font_draws.clear();
                reader::capture_font_draws = true;
                app.draw_frame();
                reader::capture_font_draws = false;
                bool saw_eta = false;
                for (const auto &draw : reader::font_draws)
                    saw_eta = saw_eta || draw.text.find("m left") != std::string::npos;
                check(saw_eta, "Reader footer did not display estimated reading time left");

                // 2. Keep-awake: idle does NOT tick; online download DOES tick at 1 Hz.
                const auto ticks_idle = test_power_tick_count();
                test_process_time() += 2000000;
                app.needs_redraw();
                check(test_power_tick_count() == ticks_idle, "Keep-awake ticked while idle");

                app.online_busy_ = true;
                app.retry_request_.action = reader::online::Action::Download;
                app.needs_redraw();
                check(test_power_tick_count() == ticks_idle + 1 &&
                          test_last_power_tick_type() == SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND,
                      "Keep-awake did not fire DISABLE_AUTO_SUSPEND during download");
                // Throttled within 1 second.
                test_process_time() += 500000;
                app.needs_redraw();
                check(test_power_tick_count() == ticks_idle + 1, "Keep-awake was not throttled to 1 Hz");
                test_process_time() += 600000;
                app.needs_redraw();
                check(test_power_tick_count() == ticks_idle + 2, "Keep-awake did not tick again after 1 second");
                app.online_busy_ = false;
                app.needs_redraw();

                // 3. Triangle Quick-HUD: open, rear-touch suppressed, scrubber + Undo jump + dimmer/warmth + pills.
                app.input(SCE_CTRL_TRIANGLE);
                check(app.quick_hud_open_, "Triangle did not open Quick-HUD in Reader");
                check(!app.reader_surface_active(), "Rear touch surface should be suppressed while Quick-HUD is open");
                const auto origin_top = app.top_;
                app.input(SCE_CTRL_RIGHT); // Scrub to page 2
                app.input(SCE_CTRL_RIGHT); // Scrub to page 3
                check(app.top_ > origin_top && app.quick_hud_scrubbed_, "Quick-HUD scrubber did not advance page");
                // Undo jump via Select restores origin.
                app.input(SCE_CTRL_SELECT);
                check(app.top_ == origin_top && !app.quick_hud_scrubbed_, "Select did not undo Quick-HUD scrub");
                // Touch drag on scrubber track jumps live.
                const auto track = reader::ui::QuickHud::scrub_track();
                reader::controls::Gesture drag{reader::controls::GestureKind::Drag,
                                               static_cast<float>(track.x + track.width / 2),
                                               static_cast<float>(track.y + 8), 20, 0, 1,
                                               static_cast<float>(track.x + 10),
                                               static_cast<float>(track.y + 8)};
                app.gesture(drag);
                app.gesture({reader::controls::GestureKind::Release, drag.x, drag.y, 0, 0, 1, drag.start_x, drag.start_y});
                check(app.top_ > origin_top && app.quick_hud_scrubbed_, "Touch drag on Quick-HUD scrubber did not update page");
                const auto scrubbed_top = app.top_;

                // Row 1: Night dimmer, Row 2: Blue-light warmth.
                app.input(SCE_CTRL_DOWN);
                app.input(SCE_CTRL_RIGHT);
                app.input(SCE_CTRL_RIGHT); // dimmer = 2 (30%)
                app.input(SCE_CTRL_DOWN);
                app.input(SCE_CTRL_RIGHT); // warmth = 1 (Warm)
                check(app.settings_.night_dimmer == 2 && app.settings_.blue_light_warmth == 1,
                      "Quick-HUD did not adjust dimmer and warmth");

                // Night overlay renders on screen frames, NEVER on offscreen render targets.
                test_drawn_rects().clear();
                test_capture_rects() = true;
                app.draw_frame();
                test_capture_rects() = false;
                bool saw_warmth = false, saw_dimmer = false;
                for (const auto &r : test_drawn_rects())
                {
                    if (r.x == 0 && r.y == 0 && r.w == 960 && r.h == 544)
                    {
                        if ((r.color & 0x00ffffffu) == 0x001e8cffu && (r.color >> 24) == 0x1cu)
                            saw_warmth = true;
                        if ((r.color & 0x00ffffffu) == 0x00000000u && (r.color >> 24) > 0)
                            saw_dimmer = true;
                    }
                }
                check(saw_warmth && saw_dimmer, "Night dimmer and warmth overlay did not draw on screen frame");

                vita2d_texture offscreen{};
                test_drawn_rects().clear();
                test_capture_rects() = true;
                app.draw_frame(&offscreen);
                test_capture_rects() = false;
                bool saw_offscreen_overlay = false;
                for (const auto &r : test_drawn_rects())
                    if (r.x == 0 && r.y == 0 && r.w == 960 && r.h == 544 &&
                        (((r.color & 0x00ffffffu) == 0x001e8cffu) || (r.color & 0x00ffffffu) == 0x00000000u))
                        saw_offscreen_overlay = true;
                check(!saw_offscreen_overlay, "Night overlay must not draw onto offscreen render targets");

                // Row 3: Action pills (TTS toggle, Immersive toggle, Reader Settings).
                app.input(SCE_CTRL_DOWN);
                app.input(SCE_CTRL_RIGHT); // Pill 1: Immersive toggle
                app.input(SCE_CTRL_CROSS);
                settle_reader_load(app);
                check(app.immersive_, "Quick-HUD immersive pill did not toggle immersive mode");
                app.input(SCE_CTRL_LEFT); // Pill 0: Start TTS
                app.input(SCE_CTRL_CROSS);
                const auto tts_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                while (app.speech_.status().state != reader::speech::State::Speaking &&
                       std::chrono::steady_clock::now() < tts_deadline)
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                check(app.speech_.status().state == reader::speech::State::Speaking, "Quick-HUD TTS pill did not start narration");

                // Active TTS triggers keep-awake!
                const auto ticks_before_tts = test_power_tick_count();
                test_process_time() += 2000000;
                app.needs_redraw();
                check(test_power_tick_count() > ticks_before_tts, "Keep-awake did not fire during active TTS");

                // 4. Suspend/Resume power callback: pauses TTS, saves progress, refreshes status on resume.
                app.handle_power_event(SCE_POWER_CB_APP_SUSPEND);
                check(app.speech_.status().state == reader::speech::State::Paused, "Suspend callback did not pause active TTS");
                const auto saved_on_suspend = reader::load_progress(reader::progress_path(progress_directory, comfort_book));
                check(saved_on_suspend.offset == app.lines_[app.top_].offset && saved_on_suspend.offset > 0,
                      "Suspend callback did not persist reading progress");
                test_battery_percent() = 41;
                app.handle_power_event(SCE_POWER_CB_APP_RESUME);
                check(app.consume_power_resumed() && !app.consume_power_resumed(), "Resume flag not set/consumed cleanly");
                check(app.status_.battery_percent == 41, "Resume callback did not refresh status strip");
                app.speech_.stop();

                // Tap outside Quick-HUD closes it without turning a page and persists settings.
                const auto before_outside_tap = app.top_;
                app.gesture({reader::controls::GestureKind::Tap, 100, 120, 0, 0, 1, 100, 120});
                check(!app.quick_hud_open_ && app.top_ == before_outside_tap,
                      "Outside tap did not close Quick-HUD without turning page");
                const auto persisted = reader::load_settings(settings_path);
                check(persisted.night_dimmer == 2 && persisted.blue_light_warmth == 1,
                      "Quick-HUD close did not persist dimmer/warmth settings");

                // Reopen Quick-HUD in immersive mode, jump to Settings via pill 2, adjust & Cancel reverts preview.
                app.input(SCE_CTRL_TRIANGLE);
                check(app.quick_hud_open_, "Triangle did not open Quick-HUD in immersive mode");
                app.input(SCE_CTRL_DOWN);
                app.input(SCE_CTRL_DOWN);
                app.input(SCE_CTRL_DOWN);
                app.input(SCE_CTRL_RIGHT);
                app.input(SCE_CTRL_RIGHT);
                app.input(SCE_CTRL_RIGHT);
                app.input(SCE_CTRL_RIGHT); // Pill 4: Reader Settings
                app.input(SCE_CTRL_CROSS);
                check(app.screen_ == Screen::Settings && !app.quick_hud_open_, "Quick-HUD Settings pill did not open Settings");
                app.select_settings_tab(1);
                for (int i = 0; i < 4; ++i)
                    app.input(SCE_CTRL_DOWN);
                check(app.setting_row_ == 10, "Settings Display tab did not move to Blue-light filter row");
                app.input(SCE_CTRL_RIGHT); // warmth 1 -> 2 (auto-applied)
                check(app.settings_.blue_light_warmth == 2 && reader::load_settings(settings_path).blue_light_warmth == 2,
                      "Could not auto-apply Blue-light filter in Settings");
                app.input(SCE_CTRL_CIRCLE); // Back returns to Reader keeping auto-applied setting
                check(app.screen_ == Screen::Reader && app.settings_.blue_light_warmth == 2,
                      "Back in Settings did not return to Reader with auto-applied Blue-light filter");
                check(app.top_ == scrubbed_top, "Reader position was not preserved across Settings round-trip");

                // Restore clean defaults.
                app.settings_ = reader::Settings{};
                reader::save_settings(settings_path, app.settings_);
            }
            test_battery_percent() = 85;
            test_power_tick_count() = 0;
        }
        static void typography_and_txt_chapters()
        {
            vita2d_pgf pgf{};
            reader::mock_custom_fonts = {{"Bookerly", "Bookerly-Regular.ttf", "Bookerly-Bold.ttf", "Bookerly-Italic.ttf", ""}};
            const std::string chapters_txt = "auto_chapters.txt";
            const std::string full_text =
                "Prologue\n\n"
                "Long ago the travelers crossed the silent northern plains carrying only a lantern and a worn notebook.\n\n"
                "Chapter 1: First Dawn\n\n"
                "The morning mist cleared slowly over the valley as the first bells echoed across the rooftops of the town.\n\n"
                "Chapter 2: The Crossing\n\n"
                "By noon they reached the stone bridge where the river split into two rushing channels toward the coast.\n";
            {
                std::ofstream out(books_directory + '/' + chapters_txt);
                out << full_text;
            }
            check(reader::save_library(library_path, {chapters_txt}), "Cannot save auto_chapters library");
            // Seed a legacy single-chapter NRP1 save pointing inside Chapter 2.
            const std::size_t ch2_global = full_text.find("stone bridge");
            {
                std::ofstream legacy(reader::progress_path(progress_directory, chapters_txt));
                legacy << "NRP1\n" << ch2_global << " 0 0\n";
            }
            reader::Settings typo_settings{};
            typo_settings.auto_scan_books = false;
            check(reader::save_settings(settings_path, typo_settings), "Cannot reset settings for typography test");

            {
                App app(&pgf);
                app.message_.clear();
                app.navigate(1);
                app.filter_ = reader::LibraryFilter::All;
                app.library_query_.clear();
                app.refresh_library(chapters_txt);
                app.open();
                settle_reader_load(app);
                check(app.screen_ == Screen::Reader, "Multi-chapter TXT did not open in Reader");
                check(app.publication_.chapters.size() == 3, "TXT auto-chapter detection did not produce 3 chapters");
                check(app.chapter_ == 2, "Legacy TXT global offset did not migrate to Chapter 2");
                check(!app.book_.styles.empty() && (app.book_.styles[0].style & reader::Heading) && (app.book_.styles[0].style & reader::Strong),
                      "Detected TXT chapter heading was not styled as Heading|Strong");

                // L/R shoulders navigate chapters in multi-chapter TXT.
                app.input(SCE_CTRL_LTRIGGER);
                settle_reader_load(app);
                check(app.chapter_ == 1, "L shoulder did not go to previous TXT chapter");
                app.input(SCE_CTRL_RTRIGGER);
                settle_reader_load(app);
                check(app.chapter_ == 2, "R shoulder did not go to next TXT chapter");

                // True Bold/Italic rendering emits FontStyle (no underline rect or double-draw).
                app.book_.styles.push_back({app.book_.text.find("stone"), app.book_.text.find("stone") + 5, reader::Emphasis});
                reader::font_draws.clear();
                reader::capture_font_draws = true;
                app.draw_frame();
                reader::capture_font_draws = false;
                bool saw_bold = false, saw_italic = false;
                for (const auto &d : reader::font_draws)
                {
                    saw_bold = saw_bold || d.style == reader::FontStyle::Bold;
                    saw_italic = saw_italic || d.style == reader::FontStyle::Italic;
                }
                check(saw_bold && saw_italic, "Reader did not pass true Bold and Italic FontStyle to VitaFonts::draw");

                // Select custom font + Justified + Small indent + Tight paragraph spacing via Settings.
                app.perform({"Reader Settings", 0, Command::Appearance});
                check(app.screen_ == Screen::Settings, "Could not open Settings from Reader");
                app.set_focus(1000);
                app.input(SCE_CTRL_RIGHT); // Atkinson
                app.input(SCE_CTRL_RIGHT); // System
                app.input(SCE_CTRL_RIGHT); // Bookerly (custom)
                check(app.settings_.reading_font == reader::reading_font_custom && app.settings_.custom_font == "Bookerly",
                      "Could not select custom font in Settings Typeface row");
                for (int i = 0; i < 4; ++i)
                    app.input(SCE_CTRL_DOWN);
                check(app.setting_row_ == 11, "Did not reach Text alignment row");
                app.input(SCE_CTRL_RIGHT); // Justified
                app.input(SCE_CTRL_DOWN);
                app.input(SCE_CTRL_RIGHT); // Small indent
                app.input(SCE_CTRL_DOWN);
                app.input(SCE_CTRL_LEFT); // Tight paragraph spacing
                app.input(SCE_CTRL_CIRCLE); // Back returns to Reader and triggers reflow
                settle_reader_load(app);
                check(app.screen_ == Screen::Reader, "Settings Apply did not return to Reader");
                check(app.reading_font() == reader::FontRole::Custom && app.fonts_.active_custom_font() == "Bookerly",
                      "Custom font was not activated after Apply");
                const auto saved = reader::load_settings(settings_path);
                check(saved.reading_font == reader::reading_font_custom && saved.custom_font == "Bookerly" &&
                          saved.text_align == 1 && saved.paragraph_indent == 1 && saved.paragraph_spacing == 0,
                      "Typography and custom font settings did not persist");
                // Verify indented paragraph block exists after reflow.
                bool has_indented_block = false;
                for (const auto &b : app.lines_)
                    if (b.indent > 0)
                        has_indented_block = true;
                check(has_indented_block, "First-line paragraph indent did not apply to Reader blocks");

                // Restore defaults.
                app.settings_ = reader::Settings{};
                reader::save_settings(settings_path, app.settings_);
            }
            reader::mock_custom_fonts.clear();
            std::remove((books_directory + '/' + chapters_txt).c_str());
        }
        static void run()
        {
            mkdir(thumbnails_directory.c_str(), 0777);
            reader::Settings init_settings{};
            init_settings.auto_scan_books = false;
            check(reader::save_settings(settings_path, init_settings), "Cannot initialize fixture preferences");
            check(reader::save_library(library_path, {}), "Cannot reset fixture library");
            check(reader::save_progress(reader::progress_path(progress_directory, "@welcome"), {}), "Cannot reset guide history");
            reader::font_draws.clear();
            reader::capture_font_draws = true;
            std::atomic<unsigned> update_requests{0};
            vita2d_pgf pgf;
            App app(&pgf, reader::speech::platform_audio, [&](const std::string &url)
                    {
            check(url==reader::online::latest_release_url,"Update check used the wrong repository");
            ++update_requests;
            return std::string("{\"tag_name\":\"v9.0.0\",\"draft\":false,\"prerelease\":false}"); });
            reader::capture_font_draws = false;
            int startup_titles = 0, startup_subtitles = 0, startup_statuses = 0, prepared_views = 0;
            for (const auto &draw : reader::font_draws)
            {
                if (draw.offscreen)
                {
                    ++prepared_views;
                    continue;
                }
                if (draw.text == "NovelReader" && draw.y == 278)
                    ++startup_titles;
                if (draw.text == "by basitalitech" && draw.y == 344)
                    ++startup_subtitles;
                if (draw.y == 412 && !draw.text.empty())
                    ++startup_statuses;
                check(draw.text != "Options", "Startup must not show the Home footer");
            }
            check(startup_titles == 9 && startup_subtitles == 9 && startup_statuses == 9,
                  "Startup stages must show branding and a task below the progress bar");
            check(prepared_views > 0 && !test_offscreen_presents(), "Startup preloaded a screen to the main display");
            check(app.screen_ == Screen::Home && app.needs_redraw(), "Startup did not hand off to Home");
            app.message_.clear();
            app.sidebar_focus_ = false;
            app.focus_memory_.clear();
            check(app.toolbar().size() == 1 && app.toolbar()[0].button == SCE_CTRL_CROSS, "Home retains the Options hint");
            app.input(SCE_CTRL_START);
            check(app.menu_.empty(), "Home START still opens Options");
            verify_graph(app);
            for (const auto key : {SCE_CTRL_LEFT, SCE_CTRL_RIGHT, SCE_CTRL_UP, SCE_CTRL_DOWN})
                for (int i = 0; i < 8; ++i)
                    app.input(key);
            check(app.screen_ == Screen::Home && app.nav_active_ == 0 && focus(app) == 1000, "D-pad left Home content");
            reader::controls::Gesture tap;
            tap.kind = reader::controls::GestureKind::Tap;
            tap.x = 60;
            tap.y = 170;
            app.gesture(tap);
            check(app.screen_ == Screen::Library, "Touch cannot activate the sidebar");
            tap.x = 230;
            tap.y = 520;
            app.gesture(tap);
            check(app.screen_ == Screen::Home, "Touch cannot activate footer Back");
            app.input(SCE_CTRL_RTRIGGER);
            check(app.screen_ == Screen::Library && app.nav_active_ == 1 && !app.sidebar_focus_, "R did not switch sidebar destination into content");
            app.input(SCE_CTRL_LTRIGGER);
            check(app.screen_ == Screen::Home && app.nav_active_ == 0 && focus(app) == 1000, "L did not return to Home content");
            const Screen destinations[] = {Screen::Home, Screen::Library, Screen::Bookmarks, Screen::Settings, Screen::About};
            for (int i = 1; i <= reader::ui::sidebar_count; ++i)
            {
                app.input(SCE_CTRL_RTRIGGER);
                check(app.screen_ == destinations[i % reader::ui::sidebar_count] && app.nav_active_ == i % reader::ui::sidebar_count,
                      "R sidebar cycle contains a removed or incorrect destination");
            }
            for (int i = reader::ui::sidebar_count - 1; i >= 0; --i)
            {
                app.input(SCE_CTRL_LTRIGGER);
                check(app.screen_ == destinations[i] && app.nav_active_ == i,
                      "L sidebar cycle contains a removed or incorrect destination");
            }
            app.navigate(4);
            app.normalize_focus();
            verify_graph(app);
            check(app.toolbar().size() == 1 && app.toolbar()[0].button == SCE_CTRL_CROSS, "About retains Back or Options in its normal footer");
            app.input(SCE_CTRL_START);
            check(app.menu_.empty(), "About START still opens Options");
            const auto about_controls = app.widgets();
            check(about_controls.size() == 3 && about_controls[0].target.enabled &&
                      about_controls[0].action.command == Command::CheckUpdates,
                  "About update button is unavailable");
            check(focus(app) == 1000, "About update button cannot receive focus");
            const auto update = reader::ui::about_action(0);
            app.gesture({reader::controls::GestureKind::Tap, float(update.x + update.width / 2), float(update.y + update.height / 2)});
            check(app.online_busy_, "Update button did not start a background check");
            for (unsigned i = 0; i < 1000 && app.online_busy_; ++i)
            {
                app.tick_online();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            check(!app.online_busy_ && update_requests == 1 && app.screen_ == Screen::About &&
                      app.message_.find("Update available: v9.0.0") != std::string::npos,
                  "Update result did not return to About");
            app.input(SCE_CTRL_CIRCLE);
            app.input(SCE_CTRL_RIGHT);
            check(focus(app) == 1001, "About Credits cannot be reached");
            app.input(SCE_CTRL_RIGHT);
            check(focus(app) == 1002, "About License cannot be reached");
            app.input(SCE_CTRL_CROSS);
            check(!app.message_.empty(), "About License no longer opens");
            check(app.feedback_pages() > 1 && app.message_.find("Apache License 2.0") != std::string::npos &&
                      app.message_.find("MIT License") != std::string::npos &&
                      app.message_.find("flite-ACKNOWLEDGEMENTS.txt") != std::string::npos,
                  "License notices are incomplete");
            const auto page_count = app.feedback_pages();
            app.input(SCE_CTRL_RIGHT);
            check(app.feedback_page_ == 1, "License text cannot advance with the D-pad");
            const auto previous = app.feedback_page_action(0);
            app.gesture({reader::controls::GestureKind::Tap, float(previous.x + 40), float(previous.y + 28)});
            check(app.feedback_page_ == 0, "License text cannot return with touch");
            for (std::size_t page = 1; page < page_count + 2; ++page)
                app.input(SCE_CTRL_RIGHT);
            check(app.feedback_page_ == page_count - 1, "License paging escaped the final page");
            app.input(SCE_CTRL_CIRCLE);
            app.input(SCE_CTRL_LEFT);
            check(focus(app) == 1001, "About Credits cannot be reached");
            app.input(SCE_CTRL_CROSS);
            check(!app.message_.empty(), "About Credits no longer opens");
            check(app.feedback_page_ == 0 && app.feedback_pages() > 1 &&
                      app.message_.find("basitalitech") != std::string::npos &&
                      app.message_.find("CMU SLT") != std::string::npos &&
                      app.message_.find("StarDict") != std::string::npos,
                  "Credits did not reset pagination or include current attribution");
            app.input(SCE_CTRL_CIRCLE);
            app.navigate(0);
            app.focus_memory_[app.focus_key()] = 304;
            check(focus(app) == 1000, "Stale footer focus was not restored to content");
            app.focus_memory_[app.focus_key()] = 100;
            check(focus(app) == 1000, "Stale sidebar focus was not restored to content");
            for (const auto &control : app.widgets())
                check(control.action.command != Command::Import, "Home still has Add Book");
            app.set_focus(1000);
            app.input(SCE_CTRL_CROSS);
            check(app.screen_ == Screen::Library, "First-launch Home does not open Library");
            app.message_.clear();
            app.set_focus(200);
            app.input(SCE_CTRL_RIGHT);
            check(focus(app) == 200, "Removed Search target is still focusable");
            app.input(SCE_CTRL_SQUARE);
            check(app.ime_active_ && app.ime_purpose_ == KeyboardPurpose::LibrarySearch, "Square Search cannot be activated");
            app.ime_active_ = false;
            app.input(SCE_CTRL_DOWN);
            check(focus(app) >= 1000, "Search cannot enter the book row");
            app.input(SCE_CTRL_DOWN);
            check(focus(app) >= 1000, "Down moved focus out of the book row");
            app.set_focus(200);
            app.input(SCE_CTRL_CROSS);
            check(app.add_book_menu_ && app.menu_.size() == 3, "Add Book does not show three import choices");
            const auto selection = app.selected_;
            verify_graph(app);
            app.input(SCE_CTRL_DOWN);
            check(app.menu_selected_ == 1, "Add Book cannot navigate down");
            app.input(SCE_CTRL_CIRCLE);
            check(app.menu_.empty() && app.selected_ == selection && focus(app) == 200, "Popup cancel changed Library state");
            app.input(SCE_CTRL_CROSS);
            app.input(SCE_CTRL_CROSS);
            check(app.importing_, "Import from Device does not open import");
            verify_graph(app);
            app.input(SCE_CTRL_CIRCLE);
            check(!app.importing_ && app.screen_ == Screen::Library && focus(app) == 200, "Import cancel loses Library focus");
            app.input(SCE_CTRL_CROSS);
            app.input(SCE_CTRL_DOWN);
            app.input(SCE_CTRL_CROSS);
            check(app.screen_ == Screen::Sources && app.menu_.empty(), "Browse Online does not open sources");
            app.input(SCE_CTRL_CIRCLE);
            app.message_.clear();
            app.set_focus(200);
            app.input(SCE_CTRL_CROSS);
            const auto add_row = app.menu_layout().row(0);
            tap.x = add_row.x + 60;
            tap.y = add_row.y + 17;
            app.gesture(tap);
            check(app.importing_, "Touch cannot import through Add Book popup");
            app.input(SCE_CTRL_CIRCLE);
            const auto old_filter = app.filter_;
            const auto old_sort = app.sort_;
            app.input(SCE_CTRL_TRIANGLE);
            verify_graph(app);
            check(app.menu_title_ == "Sort and filter books", "Triangle does not open Sort/Filter");
            app.input(SCE_CTRL_DOWN);
            app.input(SCE_CTRL_CIRCLE);
            check(app.filter_ == old_filter && app.sort_ == old_sort, "Cancel applied unconfirmed Sort/Filter");
            app.input(SCE_CTRL_TRIANGLE);
            app.set_focus(2004);
            app.input(SCE_CTRL_CROSS);
            check(app.filter_ == reader::LibraryFilter::Reading && app.menu_.empty(), "Cross did not apply Library filter");
            app.input(SCE_CTRL_TRIANGLE);
            app.set_focus(2003);
            app.input(SCE_CTRL_CROSS);
            app.message_.clear();
            app.library_query_ = "no matching book";
            app.refresh_library("");
            verify_graph(app);
            app.set_focus(204);
            app.input(SCE_CTRL_CROSS);
            check(app.library_query_.empty() && !app.order_.empty(), "Empty search cannot be cleared with D-pad");

            app.entries_.clear();
            for (int i = 0; i < 9; ++i)
            {
                reader::LibraryItem item;
                item.title = "Book " + std::to_string(i);
                item.filename = "book" + std::to_string(i) + ".txt";
                item.path = "fixture-book.txt";
                app.entries_.push_back(item);
            }
            app.selected_ = 0;
            app.refresh_library("");
            reader::capture_font_draws = true;
            reader::font_draws.clear();
            app.draw();
            reader::capture_font_draws = false;
            bool saw_count = false, saw_pages = false, saw_filter_hint = false;
            for (const auto &draw : reader::font_draws)
            {
                saw_count = saw_count || draw.text.find("9 books") != std::string::npos;
                saw_pages = saw_pages || draw.text.find("Page ") != std::string::npos;
                saw_filter_hint = saw_filter_hint || (draw.y > 496 && draw.text == "Filter");
            }
            check(saw_count && !saw_pages && saw_filter_hint, "Library header contains pagination or misses count/hints");
            check(reader::ui::library_action(0).x + reader::ui::library_action(0).width == 936,
                  "Add Book is not aligned to the right header edge");
            const auto enter_query = [&](const std::u16string &query)
            {
                app.input(SCE_CTRL_SQUARE);
                check(app.ime_active_, "Reopened search has no keyboard");
                std::copy(query.begin(), query.end(), app.ime_input_);
                app.ime_input_[query.size()] = 0;
                test_ime_status() = SCE_COMMON_DIALOG_STATUS_FINISHED;
                test_ime_button() = SCE_IME_DIALOG_BUTTON_ENTER;
                app.input(0);
                test_ime_status() = 0;
                check(app.library_search_active_ && !app.ime_active_, "IME submission did not activate search");
            };
            app.sort_ = reader::LibrarySort::Recent;
            app.entries_[0].progress.percent = 30;
            app.entries_[1].progress.percent = 40;
            app.entries_[0].progress.last_read = 1;
            app.entries_[1].progress.last_read = 2;
            app.filter_ = reader::LibraryFilter::Reading;
            app.refresh_library("");
            enter_query(u"Book");
            check(app.order_.size() == 2, "Search discarded the active filter");
            app.input(SCE_CTRL_RIGHT);
            app.input(SCE_CTRL_CIRCLE);
            check(!app.library_search_active_ && app.library_query_.empty() && app.order_.size() == 2 && focus(app) == 200,
                  "Circle did not exit navigated results in one press");
            check(app.sort_ == reader::LibrarySort::Recent && app.filter_ == reader::LibraryFilter::Reading,
                  "Search cancellation reset filter or sorting");
            app.filter_ = reader::LibraryFilter::All;
            app.refresh_library("");
            for (const auto query : {u"missing", u"Boo", u""})
            {
                enter_query(query);
                verify_graph(app);
                app.input(SCE_CTRL_CIRCLE);
                check(!app.library_search_active_ && app.library_query_.empty() && app.order_.size() == 9 && focus(app) == 200,
                      "Zero, partial or empty search did not clear in one press");
            }
            app.input(SCE_CTRL_SQUARE);
            app.input(SCE_CTRL_CIRCLE);
            check(app.ime_active_, "App intercepted keyboard cancellation");
            test_ime_status() = SCE_COMMON_DIALOG_STATUS_FINISHED;
            test_ime_button() = 0;
            app.input(SCE_CTRL_CIRCLE);
            test_ime_status() = 0;
            check(app.screen_ == Screen::Library && !app.library_search_active_, "Keyboard cancel leaked into Library Back");
            enter_query(u"Book 5");
            app.input(SCE_CTRL_CROSS);
            check(app.screen_ == Screen::Book && app.selected_filename() == "book5.txt", "Search result opened the wrong book");
            app.input(SCE_CTRL_CIRCLE);
            app.input(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Library && app.order_.size() == 9, "Back from searched book cannot exit search");
            const auto search_actions = app.toolbar();
            const auto search_hit = app.footer_touch_rect(app.toolbar_rect(search_actions, 2), search_actions[2]);
            tap.x = search_hit.x + search_hit.width / 2;
            tap.y = 520;
            app.gesture(tap);
            check(app.ime_active_, "Touch cannot open footer Search");
            test_ime_status() = SCE_COMMON_DIALOG_STATUS_FINISHED;
            test_ime_button() = 0;
            app.input(0);
            test_ime_status() = 0;
            enter_query(u"Book 5");
            reader::capture_font_draws = true;
            reader::font_draws.clear();
            app.draw();
            reader::capture_font_draws = false;
            for (const auto &draw : reader::font_draws)
                check(draw.text.find("Page 1 of 1") == std::string::npos, "Single result displays single-page indicator");
            check(app.toolbar()[1].label == "Clear search", "Search footer did not update");
            app.set_focus(200);
            app.input(SCE_CTRL_CROSS);
            app.input(SCE_CTRL_CIRCLE);
            check(app.library_search_active_ && app.order_.size() == 1, "Popup cancel changed search results");
            app.input(SCE_CTRL_CIRCLE);
            check(app.toolbar().size() == 5 && app.toolbar()[1].label == "Back" && app.toolbar()[2].button == SCE_CTRL_SQUARE && app.toolbar()[3].button == SCE_CTRL_TRIANGLE,
                  "Search exit did not restore normal Library hints");
            app.sort_ = reader::LibrarySort::Title;
            app.selected_ = 0;
            app.refresh_library("");
            verify_graph(app);
            const auto check_book_focus = [&]
            {
                static std::vector<reader::ui::Rect> card_meshes;
                card_meshes.clear();
                draw_array_observer() = [](const vita2d_color_vertex *vertices, std::size_t count)
                {
                    if (count != 432 && count != 216)
                        return; // Focus ring meshes only (exclude elevated card surfaces).
                    float left = vertices[0].x, right = left, top = vertices[0].y, bottom = top;
                    for (std::size_t i = 1; i < count; ++i)
                    {
                        left = std::min(left, vertices[i].x);
                        right = std::max(right, vertices[i].x);
                        top = std::min(top, vertices[i].y);
                        bottom = std::max(bottom, vertices[i].y);
                    }
                    if (bottom - top > reader::ui::grid_cover_height)
                        card_meshes.push_back({static_cast<int>(std::lround(left)), static_cast<int>(std::lround(top)),
                                               static_cast<int>(std::lround(right - left)), static_cast<int>(std::lround(bottom - top))});
                };
                app.draw_library();
                app.draw_focus();
                draw_array_observer() = nullptr;
                const auto box = reader::ui::grid_book(app.selected_, app.library_scroll_drawn_);
                check(card_meshes.size() == 1, "Library submitted focus ring for more than one card");
                const auto &focus = card_meshes.front();
                const int cx = focus.x + focus.width / 2, cy = focus.y + focus.height / 2;
                check(std::abs(cx - (box.x + box.width / 2)) <= 2 && std::abs(cy - (box.y + box.height / 2)) <= 2 &&
                          focus.width >= box.width && focus.height >= box.height,
                      "Library focus did not follow the selected card's bounds");
            };
            app.set_focus(1003);
            app.pressed_action_ = "Open";
            app.pressed_until_ = test_process_time() + 160000;
            check_book_focus();
            app.pressed_until_ = 0;
            app.input(SCE_CTRL_RIGHT);
            check(app.selected_ == 4 && app.library_scroll_ > 0 && app.library_scroll_drawn_ == 0,
                  "Right did not animate onto the next grid row");
            test_process_time() += 50000;
            app.needs_redraw();
            check(app.library_scroll_drawn_ > 0 && app.library_scroll_drawn_ < app.library_scroll_, "Grid scroll jumped to its destination");
            check_book_focus();
            app.input(app.navigation_sticks(reader::controls::Left, 0));
            check(app.selected_ == 3, "Stick Left did not cross to the previous row");
            app.input(SCE_CTRL_DOWN);
            check(app.selected_ == 7 && app.library_scroll_ > 0, "Down did not scroll to the next grid row");
            check(app.library_first() == 0, "Scrolling discarded the partially visible previous row");
            verify_graph(app);
            app.input(SCE_CTRL_DOWN);
            check(app.selected_ == 8, "Partial final grid row is not reachable");
            verify_graph(app);
            app.input(SCE_CTRL_DOWN);
            check(app.selected_ == 8, "Down went beyond the final grid row");
            app.input(SCE_CTRL_UP);
            check(app.selected_ == 4, "Up did not preserve the grid column");
            app.input(SCE_CTRL_UP);
            check(app.selected_ == 0 && app.library_scroll_ == 0, "Up did not restore the grid top");
            test_process_time() += 200000;
            app.needs_redraw();
            const int cover_height_scroll = reader::ui::grid_top + reader::ui::grid_pitch + reader::ui::grid_cover_height - reader::ui::grid_bottom;
            app.gesture({reader::controls::GestureKind::Drag, 300, 380 - cover_height_scroll, 0, -cover_height_scroll, 1, 300, 380});
            check(app.library_scroll_drawn_ == cover_height_scroll, "Drag did not align clipped card targets with their covers");
            check_book_focus();
            app.gesture({reader::controls::GestureKind::Drag, 300, 210, 0, -170, 1, 300, 380});
            check(app.library_scroll_drawn_ == 170 && app.library_dragging_, "Library grid did not follow the finger");
            app.input(0);
            app.draw();
            check(app.library_scroll_drawn_ == 170 && app.library_dragging_, "An idle controller poll interrupted the drag");
            app.gesture({reader::controls::GestureKind::Release, 300, 210, 0, -170, 1, 300, 380});
            app.input(0);
            app.draw();
            check(app.library_scroll_drawn_ == 170 && app.selected_ == 4, "Library snapped back after touch release");
            app.set_focus(1000);
            tap.kind = reader::controls::GestureKind::Swipe;
            tap.x = 300;
            tap.y = 220;
            tap.dx = 0;
            tap.dy = -100;
            app.gesture(tap);
            check(app.selected_ == 4 && app.library_scroll_ > 0, "Vertical swipe did not scroll Library");
            tap.dy = -100;
            app.gesture(tap);
            check(app.selected_ == 8, "Swipe cannot reach the final grid row");
            test_process_time() += 200000;
            app.needs_redraw();
            check(app.library_scroll_drawn_ == app.library_scroll_, "Grid scroll did not settle at its target");
            tap.kind = reader::controls::GestureKind::Tap;
            tap.x = 300;
            tap.y = 300;
            app.gesture(tap);
            check(app.screen_ == Screen::Book && app.selected_ == 8, "Touch opened the wrong scrolled book");
            app.input(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Library && app.selected_ == 8 && app.library_scroll_ > 0, "Book return lost grid scroll");
            app.set_focus(1008);
            app.input(SCE_CTRL_CROSS);
            check(app.screen_ == Screen::Book, "Book cannot open details from the partial page");
            verify_graph(app);
            app.set_focus(200);
            app.input(SCE_CTRL_LEFT);
            check(focus(app) == 200, "Details Read focus escaped its boundary");
            app.input(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Library && app.selected_ == 8 && focus(app) == 1008, "Details return lost page or focus");
            app.perform({"Settings", 0, Command::Appearance});
            app.normalize_focus();
            app.set_focus(1000);
            app.input(SCE_CTRL_LEFT);
            check(app.settings_.reading_font == 0 && focus(app) == 1000, "Typeface boundary unexpectedly moves focus");
            app.input(SCE_CTRL_RIGHT);
            check(app.settings_.reading_font == 1 && reader::load_settings(settings_path).reading_font == 1,
                  "Typeface row did not auto-apply Atkinson");
            app.input(SCE_CTRL_UP);
            check(focus(app) == 1000, "Up entered the sidebar from Settings");
            verify_graph(app);
            app.input(SCE_CTRL_CIRCLE);
            check(app.screen_ == Screen::Library && app.settings_.reading_font == 1,
                  "Circle did not return to Library with auto-applied typeface");
            app.show_more();
            verify_graph(app);
            app.input(SCE_CTRL_CIRCLE);
            check(app.menu_.empty() && focus(app) == 1008, "Closing Options lost invoking focus");
            const auto popup_selected = app.selected_;
            const auto popup_scroll = app.library_scroll_;
            app.show_more();
            app.input(SCE_CTRL_DOWN);
            app.input(SCE_CTRL_DOWN);
            check(app.menu_selected_ == 2, "Popup Down is not vertical");
            app.input(SCE_CTRL_UP);
            check(app.menu_selected_ == 1, "Popup Up skipped an enabled action");
            app.set_focus(2002);
            app.input(SCE_CTRL_CROSS);
            check(app.menu_title_ == "Sort and filter books" && app.menu_parents_.size() == 1, "Sort submenu lost its parent");
            check(app.menu_option_active(Command::SortTitle) == (app.sort_ == reader::LibrarySort::Title) &&
                      app.menu_option_active(Command::FilterAll) == (app.filter_ == reader::LibraryFilter::All),
                  "Active choices are not marked");
            const auto back = app.menu_layout().back();
            tap.x = back.x + 16;
            tap.y = back.y + 16;
            app.gesture(tap);
            check(app.menu_title_ == "Options" && app.menu_selected_ == 2, "Submenu arrow did not restore parent selection");
            check(app.menu_.size() == 9 && app.menu_[0].command == Command::Details && app.menu_[1].command == Command::Search &&
                      app.menu_[2].command == Command::Sort && app.menu_[3].command == Command::ShelvesMenu &&
                      app.menu_[4].command == Command::LibraryLayoutMenu && app.menu_[5].command == Command::AddBook &&
                      app.menu_[6].command == Command::CheckNewChapters && app.menu_[7].command == Command::ScanBooksFolder &&
                      app.menu_[8].command == Command::Exit,
                  "Library Options order changed");
            app.set_focus(2005);
            app.input(SCE_CTRL_CROSS);
            check(app.menu_title_ == "Add a new book" && app.menu_parents_.size() == 1 && app.menu_.size() == 3 &&
                      app.menu_[0].command == Command::Import && app.menu_[1].command == Command::Online &&
                      app.menu_[2].command == Command::WifiUpload,
                  "Library Add a new book did not open the import/online/wifi submenu");
            app.input(SCE_CTRL_CIRCLE);
            check(app.menu_title_ == "Options" && app.menu_selected_ == 5, "Add book Back did not restore Library Options");
            tap.x = 300;
            tap.y = 200;
            app.gesture(tap);
            check(app.menu_.empty() && app.screen_ == Screen::Library && app.selected_ == popup_selected && app.library_scroll_ == popup_scroll,
                  "Outside dismissal activated a book or lost Library state");
            app.show_more();
            app.gesture({reader::controls::GestureKind::Swipe, 300, 180, 0, -120, 1, 300, 300});
            app.input(SCE_CTRL_TRIANGLE | SCE_CTRL_SQUARE);
            check(app.menu_title_ == "Options" && !app.ime_active_, "Popup leaked shortcuts or a swipe");
            app.input(SCE_CTRL_START);
            check(app.menu_.empty(), "START toggle failed");
            app.screen_ = Screen::Book;
            app.perform({"Remove", 0, Command::RemoveBook});
            app.normalize_focus();
            check(focus(app) == 2001, "Remove confirmation does not default to Keep book");
            app.input(SCE_CTRL_CROSS);
            check(app.menu_.empty(), "Keep book does not close confirmation");

            {
                std::ofstream fixture("fixture-book.txt");
                fixture << "A story\n\n";
                for (int i = 0; i < 80; ++i)
                    fixture << "The first page of a quiet adventure follows a winding path beyond the mountains.\n\n";
            }
            app.message_.clear();
            app.perform({"Chapters", 0, Command::LocalContents});
            settle_reader_load(app);
            check(app.screen_ == Screen::Contents && app.lines_.empty(), "Local chapter list loaded an unselected chapter");
            app.input(SCE_CTRL_CROSS);
            settle_reader_load(app);
            check(app.screen_ == Screen::Reader && !app.lines_.empty(), "Selecting a local chapter did not open the reader");
            const auto active = reader::ui::recent_book(app.entries_);
            check(active < app.entries_.size(), "Opening a book did not populate Continue Reading");
            const auto same_second = static_cast<std::uint64_t>(std::time(nullptr)) + 60;
            for (auto &item : app.entries_)
                item.progress.last_read = same_second;
            app.progress_.last_read = same_second;
            app.entries_[active].chapters = 99;
            app.publication_.title = "A much longer book title that should wrap into two lines on the Home widget";
            app.save();
            check(reader::ui::recent_book(app.entries_) == active, "Tied or backward-clock timestamps left Home on an older book");
            check(app.entries_[active].chapters == app.publication_.chapters.size(), "Continue Reading retained stale chapter metadata");
            const auto saved = reader::load_progress(reader::progress_path(progress_directory, app.active_filename_));
            check(saved.last_read == app.progress_.last_read && saved.last_read > same_second, "Newest reading order did not persist");
            reader::font_draws.clear();
            reader::capture_font_draws = true;
            app.draw_home();
            reader::capture_font_draws = false;
            int title_lines = 0;
            unsigned chapter_color = 0, percent_color = 0;
            const auto hero_box = reader::ui::home_continue();
            for (const auto &draw : reader::font_draws)
            {
                if (!hero_box.contains(draw.x, draw.y))
                    continue;
                if (draw.role == reader::FontRole::Heading && draw.pixels == 24)
                    ++title_lines;
                if (draw.text.find("Chapter ") == 0)
                {
                    chapter_color = draw.color;
                    check(draw.pixels == 20, "Chapter text size changed unexpectedly");
                }
                if (draw.text.find('%') != std::string::npos)
                {
                    percent_color = draw.color;
                    check(draw.pixels == 18, "Percentage pill size changed unexpectedly");
                }
            }
            check(title_lines == 2, "Home title did not wrap at the reduced font size");
            check(chapter_color && percent_color, "Chapter and percentage text must render inside Home Continue card");
            app.input(SCE_CTRL_CROSS);
            check(app.screen_ == Screen::Contents && app.menu_.empty(), "Reader Cross does not open Contents");
            app.input(SCE_CTRL_CIRCLE);
            app.input(SCE_CTRL_START);
            check(!app.menu_.empty(), "Reader START does not open Reading controls");
            verify_graph(app);
            app.input(SCE_CTRL_CIRCLE);
            check(app.menu_.empty(), "Reader panel cannot close");
            app.perform({"Read aloud (TTS)", 0, Command::Speech});
            check(app.menu_title_ == "Read aloud (TTS)" && app.menu_[0].label == "Start here", "Narration controls unavailable");
            verify_graph(app);
            const auto old_rate = app.settings_.speech_rate;
            check(app.menu_[4].label == "Slower (" + std::to_string(old_rate - 25) + " wpm)" &&
                      app.menu_[5].label == "Faster (" + std::to_string(old_rate + 25) + " wpm)",
                  "Speech controls do not show their target speeds");
            app.perform({"Faster", 0, Command::SpeechFaster});
            check(app.settings_.speech_rate == old_rate + 25 && reader::load_settings(settings_path).speech_rate == old_rate + 25,
                  "Narration speed did not persist");
            app.perform({"Slower", 0, Command::SpeechSlower});
            app.settings_.speech_rate = 100;
            app.show_speech();
            check(!app.menu_[4].enabled && app.menu_[5].label == "Faster (125 wpm)", "Minimum speech speed actions are wrong");
            app.settings_.speech_rate = 350;
            app.show_speech();
            check(!app.menu_[5].enabled && app.menu_[4].label == "Slower (325 wpm)", "Maximum speech speed actions are wrong");
            app.settings_.speech_rate = old_rate;
            app.close_menu();
            {
                std::size_t narrated_samples = 0;
                class NarrationSink final : public reader::speech::Audio
                {
                    std::size_t &count_;

                public:
                    explicit NarrationSink(std::size_t &count) : count_(count) {}
                    bool open(int rate) override { return rate == 16000; }
                    bool write(const short *, std::size_t count) override
                    {
                        count_ += count;
                        return true;
                    }
                    void close() override {}
                };
                App narrated(&pgf, [&]
                             { return std::unique_ptr<reader::speech::Audio>(new NarrationSink(narrated_samples)); });
                narrated.screen_ = Screen::Reader;
                narrated.message_.clear();
                narrated.book_.text = "A quiet adventure. The rain has stopped.";
                narrated.publication_.title = "Narration completion";
                narrated.publication_.chapters.push_back({"Chapter 1", ""});
                narrated.reflow(0);
                for (int run = 0; run < 6; ++run)
                {
                    narrated.show_speech();
                    narrated.input(SCE_CTRL_CROSS);
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
                    while (narrated.speech_.status().state != reader::speech::State::Finished &&
                           narrated.speech_.status().state != reader::speech::State::Error)
                    {
                        check(std::chrono::steady_clock::now() < deadline, "Reader narration completion timed out");
                        narrated.draw();
                        std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    }
                    narrated.draw();
                    check(narrated.speech_.status().state == reader::speech::State::Finished,
                          "Reader narration failed at completion");
                    check(narrated.screen_ == Screen::Reader && narrated.menu_title_ == "Read aloud (TTS)" &&
                              narrated.menu_[0].label == "Start here",
                          "Narration EOF did not leave a usable reader/menu");
                    narrated.input(SCE_CTRL_CIRCLE);
                }
                check(narrated_samples > 1000, "Reader completion test did not generate real SLT audio");
            }
            for (int i = 0; i < 10; ++i)
                app.input(SCE_CTRL_DOWN);
            const auto offset = app.lines_[app.top_].offset;
            check(offset > 0, "Reading-anchor fixture never left the first line");
            check(app.entries_[active].progress.offset == offset, "Reading movement did not update Home's cached progress");
            app.perform({"Settings", 0, Command::Appearance});
            app.set_focus(1000);
            app.input(SCE_CTRL_LEFT);
            app.input(SCE_CTRL_CIRCLE);
            settle_reader_load(app);
            check(app.screen_ == Screen::Reader && app.lines_[app.top_].offset <= offset &&
                      (app.top_ + 1 == app.lines_.size() || app.lines_[app.top_ + 1].offset > offset),
                  "Reader font change lost reading anchor");
            app.message_ = "An operation failed";
            app.retry_available_ = true;
            verify_graph(app);
            const auto controls = app.widgets();
            check(controls.size() == 2, "Error modal exposes background controls");
            const auto dialog = app.feedback_box();
            check(dialog.width * 9 == dialog.height * 16 && dialog.x + dialog.width / 2 == 480 && dialog.y + dialog.height / 2 == 272, "Feedback popup is not 16:9 and centered");
            for (const auto &control : controls)
                check(control.target.box.y == dialog.y + dialog.height - 72, "Dialog actions are not along the bottom");
            app.set_focus(4001);
            app.input(SCE_CTRL_CROSS);
            check(app.message_.empty(), "Dismiss cannot be selected with D-pad");
            app.online_busy_ = true;
            app.message_ = "Loading artwork...";
            check(app.widgets().size() == 1 && app.widgets()[0].action.label == "Cancel", "Loading popup has no cancel CTA");
            const auto cancel = app.feedback_action(false);
            app.gesture({reader::controls::GestureKind::Tap, float(cancel.x + cancel.width / 2), float(cancel.y + 28)});
            check(app.message_ == "Canceling...", "Loading Cancel touch does not cancel the worker");
            app.online_busy_ = false;
            app.message_.clear();

            app.screen_ = Screen::Contents;
            verify_graph(app);
            app.screen_ = Screen::Illustrations;
            verify_graph(app);
            app.screen_ = Screen::Bookmarks;
            verify_graph(app);
            app.screen_ = Screen::About;
            verify_graph(app);
            app.screen_ = Screen::Sources;
            verify_graph(app);
            app.screen_ = Screen::Catalog;
            verify_graph(app);
            app.screen_ = Screen::OnlineChapters;
            verify_graph(app);
            app.screen_ = Screen::Novel;
            verify_graph(app);
            app.book_.illustrations.push_back({0, "Test image", "test.png", 0, 100, 160});
            app.screen_ = Screen::Image;
            app.show_more();
            verify_graph(app);

            // Use the real library index, TXT path and progress files rather than
            // synthetic in-memory entries. Home must survive a scan and restart.
            const std::string txt = "continue_story.TXT";
            {
                std::ofstream fixture(books_directory + '/' + txt);
                fixture << "A TXT reading fixture\n\n";
                for (int i = 0; i < 100; ++i)
                    fixture << "The reader returns to this story after closing and reopening the application.\n\n";
            }
            check(reader::save_library(library_path, {txt}), "Cannot prepare TXT library index");
            check(reader::save_progress(reader::progress_path(progress_directory, txt), {}), "Cannot reset TXT history");
            std::size_t txt_offset = 0;
            {
                App fresh(&pgf);
                fresh.message_.clear();
                fresh.input(SCE_CTRL_RTRIGGER);
                fresh.set_focus(1000);
                fresh.input(SCE_CTRL_CROSS);
                check(fresh.screen_ == Screen::Book, "Imported TXT did not open details");
                fresh.set_focus(200);
                fresh.input(SCE_CTRL_CROSS);
                settle_reader_load(fresh);
                check(fresh.screen_ == Screen::Reader, "Imported TXT did not open for reading");
                fresh.message_.clear();
                for (int i = 0; i < 10; ++i)
                    fresh.input(SCE_CTRL_DOWN);
                txt_offset = fresh.progress_.offset;
                check(txt_offset > 0, "TXT progress never advanced");
                fresh.input(SCE_CTRL_CIRCLE);
                fresh.input(SCE_CTRL_LTRIGGER);
                check(fresh.screen_ == Screen::Home, "TXT test did not return Home");
                const auto recent = reader::ui::recent_book(fresh.entries_);
                check(recent < fresh.entries_.size() && fresh.entries_[recent].filename == txt &&
                          fresh.entries_[recent].progress.offset == txt_offset,
                      "TXT did not update Continue Reading");
            }
            {
                App restarted(&pgf);
                restarted.message_.clear();
                const auto recent = reader::ui::recent_book(restarted.entries_);
                check(recent < restarted.entries_.size() && restarted.entries_[recent].filename == txt,
                      "TXT disappeared from Continue Reading after restart");
                restarted.input(SCE_CTRL_CROSS);
                settle_reader_load(restarted);
                check(restarted.screen_ == Screen::Reader && restarted.progress_.offset == txt_offset,
                      "Continue Reading did not resume TXT at the saved position");
            }
            {
                // Old TXT saves have positions but no last-read timestamp.
                std::ofstream legacy(reader::progress_path(progress_directory, txt));
                legacy << "NRP1\n"
                       << txt_offset << " 0 0\n";
                legacy.close();
                App migrated(&pgf);
                migrated.message_.clear();
                const auto recent = reader::ui::recent_book(migrated.entries_);
                check(recent < migrated.entries_.size() && migrated.entries_[recent].filename == txt,
                      "Legacy TXT history is ignored without a timestamp");
                migrated.input(SCE_CTRL_CROSS);
                settle_reader_load(migrated);
                check(migrated.screen_ == Screen::Reader && migrated.progress_.offset == txt_offset,
                      "Legacy TXT did not resume through the Home widget");
            }
            {
                App guide(&pgf);
                guide.message_.clear();
                guide.navigate(1);
                guide.filter_ = reader::LibraryFilter::All;
                guide.library_query_.clear();
                guide.refresh_library("@welcome");
                guide.open();
                settle_reader_load(guide);
                check(guide.screen_ == Screen::Reader, "Welcome TXT fixture did not open");
                guide.input(SCE_CTRL_CIRCLE);
                guide.navigate(0);
                const auto recent = reader::ui::recent_book(guide.entries_);
                check(recent < guide.entries_.size() && guide.entries_[recent].guide, "Read welcome TXT was excluded from Home");
                guide.input(SCE_CTRL_CROSS);
                settle_reader_load(guide);
                check(guide.screen_ == Screen::Reader && guide.active_filename_ == "@welcome",
                      "Continue Reading cannot reopen the welcome TXT");
            }
            control_regressions();
            cache_regressions();
            thumbnail_cache();
            illustration_controls();
            sidebar_settings_apply();
            browser_regressions();
            reading_storage_and_search();
            large_text_settings();
            hardware_and_system_polish();
            reading_comfort_and_quick_hud();
            typography_and_txt_chapters();
            ui_and_async_polish();
        }
        static void ui_and_async_polish()
        {
            vita2d_pgf pgf;
            const std::string books[4] = {"home_one.txt", "home_two.txt", "home_three.txt", "home_four.txt"};
            for (int i = 0; i < 4; ++i)
            {
                std::ofstream out(books_directory + "/" + books[i]);
                out << "Chapter 1\n\n";
                for (int p = 0; p < 40; ++p)
                    out << "Book " << i << " paragraph " << p << " with enough words to fill multiple lines cleanly.\n\n";
                out << "Chapter 2\n\n";
                for (int p = 0; p < 40; ++p)
                    out << "Book " << i << " chapter two passage " << p << " for quick bookmark resume verification.\n\n";
            }
            check(reader::save_library(library_path, {books[0], books[1], books[2], books[3]}),
                  "Could not save Home polish library");
            reader::Progress p0{}, p1{}, p2{}, p3{};
            p0.last_read = 4000; p0.percent = 60; p0.chapter = 1; p0.offset = 10;
            p1.last_read = 3000; p1.percent = 40; p1.chapter = 0; p1.offset = 20;
            p1.add_bookmark({1, 25, {}});
            p2.last_read = 2000; p2.percent = 100; p2.chapter = 1; p2.offset = 50;
            p3.last_read = 1000; p3.percent = 15; p3.chapter = 0; p3.offset = 5;
            check(reader::save_progress(reader::progress_path(progress_directory, books[0]), p0) &&
                      reader::save_progress(reader::progress_path(progress_directory, books[1]), p1) &&
                      reader::save_progress(reader::progress_path(progress_directory, books[2]), p2) &&
                      reader::save_progress(reader::progress_path(progress_directory, books[3]), p3),
                  "Could not seed Home polish progress");
            reader::ReadingStats seed_stats{};
            seed_stats.total_seconds = 3900;
            seed_stats.today_seconds = 600;
            seed_stats.today_ymd = 20261210;
            seed_stats.pages_turned = 42;
            check(reader::save_stats(stats_path, seed_stats), "Could not seed stats.txt");
            {
                reader::Settings home_settings{};
                home_settings.auto_scan_books = false;
                check(reader::save_settings(settings_path, home_settings), "Could not save Home polish settings");
            }

            {
                App app(&pgf);
                app.message_.clear();
                check(app.screen_ == Screen::Home, "Did not start on Home");
                verify_graph(app);
                // Home exposes Continue (1000), 3 Recently Read shelf items (1010..1012), and Quick Bookmark (1020).
                const auto w = app.widgets();
                check(w.size() == 5, "Populated Home should expose 5 focusable widgets (hero + 3 shelf + quick bookmark)");
                check(app.toolbar().size() == 1 && app.toolbar()[0].label == "Continue",
                      "Hero focus should label footer Continue");
                app.set_focus(1010);
                check(app.toolbar().size() == 1 && app.toolbar()[0].label == "Resume",
                      "Shelf focus should label footer Resume");
                app.set_focus(1020);
                check(app.toolbar().size() == 1 && app.toolbar()[0].label == "Open Bookmark",
                      "Quick Bookmark focus should label footer Open Bookmark");

                // Render Home and confirm Reading Stats & Quick Bookmark text draw cleanly.
                reader::font_draws.clear();
                reader::capture_font_draws = true;
                app.draw_home();
                reader::capture_font_draws = false;
                bool saw_stats = false, saw_shelf = false, saw_qmark = false;
                for (const auto &d : reader::font_draws)
                {
                    if (d.text == "Reading Stats")
                        saw_stats = true;
                    if (d.text == "Recently Read")
                        saw_shelf = true;
                    if (d.text == "Quick Bookmark" || d.text == "Last Bookmark")
                        saw_qmark = true;
                }
                check(saw_stats && saw_shelf && saw_qmark, "Richer Home dashboard sections did not render");

                // Activating Quick Bookmark jumps directly to book 1, chapter 1, offset 25!
                app.set_focus(1020);
                app.input(SCE_CTRL_CROSS);
                settle_reader_load(app);
                check(app.screen_ == Screen::Reader && app.active_filename_ == books[1] && app.chapter_ == 1,
                      "Quick Bookmark did not open the bookmarked book and chapter");

                // Active reading time tracking: accumulates within idle window, ignores >120s idle and >5s jumps.
                const auto base_total = app.stats_.total_seconds;
                const auto base_pages = app.stats_.pages_turned;
                app.reading_last_activity_ = test_process_time();
                app.reading_session_tick_ = test_process_time();
                test_process_time() += 2000000; // +2s active
                app.tick_reading_stats(test_process_time());
                check(app.stats_.total_seconds == base_total + 2, "Active reading time did not accumulate");
                test_process_time() += 10000000; // +10s suspend jump (>5s ignored)
                app.tick_reading_stats(test_process_time());
                check(app.stats_.total_seconds == base_total + 2, "Clock/suspend jump inflated reading time");
                test_process_time() += 130000000; // +130s idle (>120s ignored)
                app.reading_session_tick_ = test_process_time() - 2000000;
                app.tick_reading_stats(test_process_time());
                check(app.stats_.total_seconds == base_total + 2, "Idle period inflated reading time");

                // Page turn increments pages_turned.
                app.input(SCE_CTRL_RIGHT);
                check(app.stats_.pages_turned == base_pages + 1, "Page turn did not increment pages_turned");

                // Return Home and activate a Recently Read shelf card (books[2] or books[0]).
                app.input(SCE_CTRL_CIRCLE);
                app.navigate(0);
                app.set_focus(1011);
                app.input(SCE_CTRL_CROSS);
                settle_reader_load(app);
                check(app.screen_ == Screen::Reader, "Recently Read shelf card did not open Reader");

                // Async spinner grace window & Circle cancellation test.
                app.reader_busy_ = true;
                app.reader_cancel_requested_ = false;
                app.reader_load_started_ = test_process_time();
                check(app.needs_redraw(), "needs_redraw must stay true while reader_busy_");
                check(!app.reader_surface_active(), "reader_surface_active must be false while reader_busy_");
                // Before 60ms grace threshold: spinner overlay should not flash.
                test_drawn_rects().clear();
                test_capture_rects() = true;
                app.draw_reader_spinner();
                test_capture_rects() = false;
                check(test_drawn_rects().empty(), "Spinner drew before 60ms anti-flicker grace window");
                // After 60ms: spinner overlay draws and Circle requests cancellation.
                test_process_time() += 100000;
                test_drawn_rects().clear();
                test_capture_rects() = true;
                app.draw_reader_spinner();
                test_capture_rects() = false;
                check(!test_drawn_rects().empty(), "Spinner did not draw after 60ms grace window");
                app.input(SCE_CTRL_CIRCLE);
                check(app.reader_cancel_requested_, "Circle did not request cancellation during reader_busy_");
                app.reader_busy_ = false;
                app.reader_cancel_requested_ = false;

                // Commit of a canceled Settings reflow restores previous settings cleanly.
                app.perform({"Reader Settings", 0, Command::Appearance});
                const int old_font = app.previous_settings_.reading_font;
                app.settings_.reading_font = (old_font + 1) % 3;
                ReaderResult canceled_reflow;
                canceled_reflow.canceled = true;
                canceled_reflow.task.kind = ReaderTaskKind::Reflow;
                canceled_reflow.task.settings_apply = true;
                app.commit_reader_result(canceled_reflow);
                check(app.settings_.reading_font == old_font && app.screen_ == Screen::Settings,
                      "Canceled Settings reflow did not restore previous settings");
            }

            // Cleanup fixture files.
            for (int i = 0; i < 4; ++i)
            {
                std::remove((books_directory + "/" + books[i]).c_str());
                std::remove(reader::progress_path(progress_directory, books[i]).c_str());
            }
            std::remove(stats_path.c_str());

            // v0.9.4: Auto-scan, recursive import, custom shelves, Wi-Fi upload screen, and VPK update prompt.
            {
                std::remove(shelves_path.c_str());
                std::remove(ignored_path.c_str());
                mkdir((books_directory + "/AutoSub").c_str(), 0777);
                const std::string auto_book = "AutoSub/discovered.txt";
                {
                    std::ofstream out(books_directory + "/" + auto_book);
                    out << "Auto-discovered story text.\n";
                }
                reader::Settings s{};
                s.auto_scan_books = true;
                check(reader::save_settings(settings_path, s), "Save auto-scan enabled settings");
                check(reader::save_library(library_path, {}), "Reset library for v0.9.4 tests");

                // 1. Startup auto-scan discovers books in ux0:data/NovelReader/books/
                {
                    vita2d_pgf font;
                    App app(&font);
                    check(std::find(app.library_books_.begin(), app.library_books_.end(), auto_book) != app.library_books_.end(),
                          "Startup auto-scan did not discover book in books/");
                    // Remove book -> recorded in ignored.txt
                    app.navigate(1);
                    app.refresh_library(auto_book);
                    app.perform({"Confirm remove", 0, Command::ConfirmRemoveBook});
                    check(std::find(app.library_books_.begin(), app.library_books_.end(), auto_book) == app.library_books_.end(),
                          "Book was not removed");
                    check(std::find(app.ignored_books_.begin(), app.ignored_books_.end(), auto_book) != app.ignored_books_.end(),
                          "Removed local book was not added to ignored list");
                }
                // 2. Relaunch does not resurrect ignored book
                {
                    vita2d_pgf font;
                    App app(&font);
                    check(std::find(app.library_books_.begin(), app.library_books_.end(), auto_book) == app.library_books_.end(),
                          "Auto-scan resurrected removed book");
                }

                // 3. Recursive folder import from uma0:/
                mkdir("uma0:/RecTest", 0777);
                mkdir("uma0:/RecTest/Nested", 0777);
                {
                    std::ofstream a("uma0:/RecTest/One.txt");
                    a << "Book one.\n";
                    std::ofstream b("uma0:/RecTest/Nested/Two.txt");
                    b << "Book two.\n";
                }
                {
                    vita2d_pgf font;
                    App app(&font);
                    app.navigate(1);
                    app.begin_import();
                    wait_browser(app);
                    app.browse_folder("uma0:/RecTest");
                    wait_browser(app);
                    check(app.recursive_import_target() == "uma0:/RecTest/Nested", "Highlighted subfolder recursive target mismatch");
                    app.set_item(1); // Highlight One.txt -> targets current folder uma0:/RecTest
                    check(app.recursive_import_target() == "uma0:/RecTest", "Current folder recursive target mismatch");
                    app.begin_recursive_import();
                    for (int i = 0; i < 400 && app.browser_import_busy_; ++i)
                    {
                        app.tick_browser();
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    }
                    check(!app.browser_import_busy_, "Recursive import timed out");
                    check(std::find(app.library_books_.begin(), app.library_books_.end(), "uma0:/RecTest/One.txt") != app.library_books_.end() &&
                              std::find(app.library_books_.begin(), app.library_books_.end(), "uma0:/RecTest/Nested/Two.txt") != app.library_books_.end(),
                          "Recursive import missed nested books");
                    app.finish_import("");

                    // 4. Custom shelves: create, assign, filter, rename, delete
                    check(reader::add_shelf(app.shelves_, "Favorites") && reader::save_shelves(shelves_path, app.shelves_),
                          "Add shelf failed");
                    app.shelf_book_target_ = "uma0:/RecTest/One.txt";
                    app.perform({"Favorites", 0, Command::ToggleBookShelf, true, 0});
                    check(reader::book_in_shelf(app.shelves_, "uma0:/RecTest/One.txt", "Favorites"),
                          "ToggleBookShelf did not assign book");
                    app.close_menu();
                    app.perform({"Favorites", 0, Command::SelectShelf, true, 1});
                    check(app.active_shelf_ == "Favorites" && app.order_.size() == 1 &&
                              app.entries_[app.order_[0]].filename == "uma0:/RecTest/One.txt",
                          "Shelf filter did not narrow library");
                    app.perform({"All shelves", 0, Command::SelectShelf, true, 0});
                    check(app.active_shelf_.empty() && app.order_.size() >= 2, "Clearing shelf filter failed");

                    // 5. Wi-Fi upload screen start & stop
                    app.perform({"Wi-Fi upload", 0, Command::WifiUpload});
                    check(app.screen_ == Screen::WifiUpload && app.wifi_server_.running() && app.keep_awake_active(),
                          "Wi-Fi uploader screen did not start server or keep-awake");
                    app.draw_frame();
                    app.input(SCE_CTRL_CIRCLE);
                    check(app.screen_ == Screen::Library && !app.wifi_server_.running(),
                          "Circle did not stop Wi-Fi server and return to Library");
                }

                // 6. CheckUpdates with VPK asset exposes Download VPK action
                {
                    const std::string asset_url = "https://github.com/basitalitech/NovelReader/releases/download/v9.9.9/NovelReader.vpk";
                    const std::string release_json =
                        "{\"tag_name\":\"v9.9.9\",\"draft\":false,\"prerelease\":false,\"assets\":["
                        "{\"name\":\"NovelReader.vpk\",\"browser_download_url\":\"" + asset_url + "\",\"size\":1024}]}";
                    vita2d_pgf font;
                    App app(&font, reader::speech::platform_audio,
                            [&](const std::string &) { return release_json; });
                    app.navigate(4);
                    app.perform({"Check for Updates", 0, Command::CheckUpdates});
                    for (int i = 0; i < 400 && app.online_busy_; ++i)
                    {
                        app.tick_online();
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    }
                    check(!app.online_busy_ && app.update_download_ready_ && app.pending_update_url_ == asset_url,
                          "CheckUpdates did not enable Download VPK prompt");
                    const auto w = app.widgets();
                    check(std::any_of(w.begin(), w.end(), [](const App::Widget &ctrl)
                                      { return ctrl.action.command == Command::DownloadUpdate; }),
                          "Feedback modal missing Download VPK widget");
                    app.perform({"Dismiss", 0, Command::Dismiss});
                    check(!app.update_download_ready_, "Dismiss did not clear update_download_ready_");
                }

                std::remove((books_directory + "/" + auto_book).c_str());
                rmdir((books_directory + "/AutoSub").c_str());
                std::remove("uma0:/RecTest/Nested/Two.txt");
                rmdir("uma0:/RecTest/Nested");
                std::remove("uma0:/RecTest/One.txt");
                rmdir("uma0:/RecTest");
                std::remove(shelves_path.c_str());
                std::remove(ignored_path.c_str());
            }

            // v0.9.5 Library View Customization tests: 3/4/5-col grid sizes, cover-only titles toggle, List view, and Settings rows 15-17.
            {
                reader::Settings view_settings;
                view_settings.auto_scan_books = false;
                reader::save_settings(settings_path, view_settings);
                vita2d_pgf font;
                App app(&font);
                app.navigate(1);
                app.entries_.clear();
                for (int i = 0; i < 16; ++i)
                {
                    reader::LibraryItem item;
                    item.filename = "view_book_" + std::to_string(i) + ".txt";
                    item.title = "View Book " + std::to_string(i);
                    item.author = "Author " + std::to_string(i);
                    item.path = books_directory + "/" + item.filename;
                    item.chapters = 5;
                    item.progress.percent = (i * 7) % 101;
                    item.progress.last_read = i ? static_cast<std::uint64_t>(1700000000 + i * 100) : 0;
                    app.entries_.push_back(std::move(item));
                }
                app.sort_ = reader::LibrarySort::Title;
                app.filter_ = reader::LibraryFilter::All;
                app.active_shelf_.clear();
                app.refresh_library("");

                // 1. Open View and layout from Library -> Options (Start) and verify submenu + active states
                app.show_more();
                check(std::any_of(app.menu_.begin(), app.menu_.end(), [](const Action &a)
                                  { return a.command == Command::LibraryLayoutMenu; }),
                      "Library Options missing View and layout");
                app.show_sort();
                check(std::any_of(app.menu_.begin(), app.menu_.end(), [](const Action &a)
                                  { return a.command == Command::LibraryLayoutMenu; }),
                      "Library Sort/Filter missing View and layout");
                app.perform({"View and layout", 0, Command::LibraryLayoutMenu});
                check(app.menu_.size() == 6 && app.menu_option_active(Command::LibraryViewGrid) &&
                          app.menu_option_active(Command::LibraryGridNormal) &&
                          app.menu_option_active(Command::LibraryToggleTitles),
                      "View and layout popup defaults mismatch");

                // 2. Switch to Large (3 columns) and verify Up/Down row stride == 3
                app.perform({"Grid size: Large (3 cols)", 0, Command::LibraryGridLarge});
                app.close_menu();
                check(app.current_library_layout().columns == 3, "Large grid did not switch to 3 columns");
                app.set_focus(1000);
                app.input(SCE_CTRL_DOWN);
                check(app.selected_ == 3, "Large 3-col grid Down did not advance by 3");
                app.input(SCE_CTRL_UP);
                check(app.selected_ == 0, "Large 3-col grid Up did not return to 0");
                app.input(SCE_CTRL_UP);
                check(focus(app) == 200, "Up from top row of 3-col grid did not reach Add Book");
                app.draw_library();

                // 3. Switch to Compact (5 columns) + hide titles below covers
                app.perform({"Grid size: Compact (5 cols)", 0, Command::LibraryGridCompact});
                app.perform({"Show titles below covers", 0, Command::LibraryToggleTitles});
                check(app.current_library_layout().columns == 5 && !app.current_library_layout().show_titles,
                      "Compact cover-only settings did not apply");
                app.set_focus(1000);
                app.input(SCE_CTRL_DOWN);
                check(app.selected_ == 5, "Compact 5-col grid Down did not advance by 5");
                app.draw_library();

                // 4. Switch to List view: verify selected item stays visible, disabled grid options in popup, Up/Down by 1, Left/Right page jump, touch drag & tap
                app.perform({"View: List", 0, Command::LibraryViewList});
                check(app.current_library_layout().list && app.current_library_layout().columns == 1 &&
                          app.selected_ == 5 && app.selected_ >= app.library_first() && app.selected_ < app.library_end(),
                      "List view did not activate or keep selected book visible");
                app.show_library_layout();
                check(!app.menu_[2].enabled && !app.menu_[3].enabled && !app.menu_[4].enabled && !app.menu_[5].enabled,
                      "Grid options should be disabled in View and layout popup while in List view");
                app.close_menu();
                app.focus_library_book(0);
                app.ensure_library_visible(false);
                app.input(SCE_CTRL_DOWN);
                check(app.selected_ == 1, "List view Down did not advance by 1");
                app.input(SCE_CTRL_RIGHT);
                check(app.selected_ == 5, "List view Right did not jump forward by list_page");
                app.input(SCE_CTRL_LEFT);
                check(app.selected_ == 1, "List view Left did not jump backward by list_page");
                app.input(SCE_CTRL_UP);
                check(app.selected_ == 0, "List view Up did not return to 0");
                app.input(SCE_CTRL_UP);
                check(focus(app) == 200, "List view Up from row 0 did not reach Add Book");
                app.draw_library();
                verify_graph(app);

                // Tap row 1 in List view opens Book details
                const auto row1 = app.current_library_layout().item_rect(1, app.library_scroll_drawn_);
                app.gesture({reader::controls::GestureKind::Tap, static_cast<float>(row1.x + 120),
                             static_cast<float>(row1.y + 40), 0, 0, 1,
                             static_cast<float>(row1.x + 120), static_cast<float>(row1.y + 40)});
                check(app.screen_ == Screen::Book && app.selected_ == 1, "Tap in List view did not open Book details");
                app.input(SCE_CTRL_CIRCLE);
                check(app.screen_ == Screen::Library && app.current_library_layout().list, "Returning from Book details lost List view");

                // 5. Verify persistence to disk
                const auto persisted = reader::load_settings(settings_path);
                check(persisted.library_view == static_cast<int>(reader::LibraryViewMode::List) &&
                          persisted.library_grid_size == static_cast<int>(reader::LibraryGridSize::Compact) &&
                          !persisted.library_show_titles,
                      "Library layout changes did not persist to settings.txt");

                // 6. Verify Settings rows 15-17 auto-apply immediately and Reset restores defaults
                app.navigate(3);
                app.setting_row_ = 15;
                app.ensure_setting_visible();
                app.draw_settings();
                app.adjust_setting(15, -1); // List -> Grid
                app.adjust_setting(16, -2); // Compact -> Large
                app.adjust_setting(17, 1);  // Hide -> Show
                check(app.settings_.library_view == 0 && app.settings_.library_grid_size == 0 && app.settings_.library_show_titles,
                      "Settings rows 15-17 did not adjust library view preferences");
                const auto auto_saved = reader::load_settings(settings_path);
                check(auto_saved.library_view == 0 && auto_saved.library_grid_size == 0 && auto_saved.library_show_titles,
                      "Settings rows 15-17 did not auto-apply to disk");
                app.perform({"Reset", 0, Command::ResetSettings});
                check(app.settings_.library_view == 0 && app.settings_.library_grid_size == 1 && app.settings_.library_show_titles,
                      "ResetSettings did not restore default library view preferences");
                const auto after_reset = reader::load_settings(settings_path);
                check(after_reset.library_view == 0 && after_reset.library_grid_size == 1 && after_reset.library_show_titles,
                      "ResetSettings did not auto-persist defaults");

                // 7. v0.9.6: App UI Themes auto-apply, touch tab switching, toggle switch, floating toast & focus animation.
                app.message_.clear();
                app.navigate(3);
                // Tap Display tab directly
                const auto display_tab = reader::ui::settings_tab_rect(1);
                reader::controls::Gesture tab_tap;
                tab_tap.kind = reader::controls::GestureKind::Tap;
                tab_tap.x = tab_tap.start_x = static_cast<float>(display_tab.x + display_tab.width / 2);
                tab_tap.y = tab_tap.start_y = static_cast<float>(display_tab.y + display_tab.height / 2);
                app.gesture(tab_tap);
                check(app.setting_tab_ == 1 && app.setting_row_ == 18, "Tapping Display tab did not select App theme");
                app.input(SCE_CTRL_RIGHT); // MidnightViolet -> TrueOled (auto-applied)
                check(app.settings_.ui_theme == static_cast<int>(reader::UiTheme::TrueOled) &&
                          reader::visual::current_theme_id() == reader::UiTheme::TrueOled &&
                          reader::load_settings(settings_path).ui_theme == static_cast<int>(reader::UiTheme::TrueOled),
                      "App theme did not auto-apply and persist immediately");
                app.adjust_setting(18, 1); // SlateIndigo (auto-applied)
                check(reader::load_settings(settings_path).ui_theme == static_cast<int>(reader::UiTheme::SlateIndigo),
                      "Auto-applied App UI theme did not persist");
                // Toggle switch tap on Library tab (Cover titles) auto-applies
                app.select_settings_tab(2);
                const auto toggle_box = reader::ui::settings_toggle(2, 0);
                reader::controls::Gesture sw_tap;
                sw_tap.kind = reader::controls::GestureKind::Tap;
                sw_tap.x = sw_tap.start_x = static_cast<float>(toggle_box.x + toggle_box.width / 2);
                sw_tap.y = sw_tap.start_y = static_cast<float>(toggle_box.y + toggle_box.height / 2);
                app.gesture(sw_tap);
                check(!app.settings_.library_show_titles && !reader::load_settings(settings_path).library_show_titles,
                      "Tapping Cover titles toggle switch did not flip and auto-apply");
                // Render all 4 Settings tabs (including Library & System contextual previews) and all 4 themes
                for (int tab = 0; tab < reader::ui::settings_tab_count; ++tab)
                {
                    app.select_settings_tab(tab);
                    app.draw_frame();
                }
                for (int ti = 0; ti < reader::ui_theme_count; ++ti)
                {
                    reader::visual::set_active_theme(static_cast<reader::UiTheme>(ti));
                    for (int dest = 0; dest < reader::ui::sidebar_count; ++dest)
                    {
                        app.navigate(dest);
                        app.draw_frame();
                    }
                }
                // Floating toast renders below y=430 and clears cleanly after timeout; animations settle to idle.
                app.navigate(0);
                app.notify("Bookmark saved.");
                reader::font_draws.clear();
                reader::capture_font_draws = true;
                app.draw_frame();
                reader::capture_font_draws = false;
                bool saw_floating_toast = false;
                for (const auto &d : reader::font_draws)
                    if (d.text == "Bookmark saved." && d.y >= 444 && d.y < reader::visual::hint_bar_top)
                        saw_floating_toast = true;
                check(saw_floating_toast, "Floating toast did not render in bottom safe area");
                test_process_time() += 4000000;
                app.needs_redraw();
                app.redraw_ = false;
                check(app.message_.empty() && !app.needs_redraw(), "Toast and animations did not settle to idle");
                reader::visual::set_active_theme(reader::UiTheme::MidnightViolet);
            }

            // v0.9.7: Portrait 90° mode, Two-Column 3D Book spread, Auto-Scroll, and Passage Highlights & Notes.
            {
                const std::string v097_book = "v097-reading.txt";
                std::remove(reader::progress_path(progress_directory, v097_book).c_str());
                std::remove(reader::annotations_path(progress_directory, v097_book).c_str());
                {
                    std::ofstream out(books_directory + "/" + v097_book);
                    for (int p = 0; p < 60; ++p)
                        out << "Sentence one of paragraph " << p << " explores the quiet library. "
                            << "Sentence two continues across the bright open page with crisp typography!\n\n";
                }
                App app(&pgf);
                app.navigate(1);
                app.scan(v097_book);
                app.open();
                settle_reader_load(app);
                check(app.screen_ == Screen::Reader && !app.lines_.empty(), "v0.9.7 test book did not open");

                // 1. Two-Column 3D Book mode: reflows to column width, turns 2 columns per press, renders cleanly.
                app.set_reading_layout(static_cast<int>(reader::ReadingLayout::TwoColumnBook));
                settle_reader_load(app);
                check(app.is_two_column() && app.reading_width() < 420, "Two-column mode did not narrow column width");
                const auto left_end_col = app.visible_end_single(app.top_);
                const auto spread_end = app.visible_end();
                check(spread_end > left_end_col, "Two-column visible_end did not span two columns");
                app.draw_frame();
                app.input(SCE_CTRL_RIGHT);
                check(app.top_ == spread_end, "Two-column Right did not advance by a full 2-column spread");
                // Exercise the exclusive 3D open-book spine-hinged page flip across both halves (0..0.5 and 0.5..1.0).
                check(app.page_turn_until_ > 0, "Two-column Right did not start 3D book page turn");
                test_textured_batches() = 0;
                app.draw_frame(); // Captures incoming spread + draws first half of 3D book flip
                check(test_textured_batches() >= 2, "3D open-book flip did not draw stationary + turning leaf meshes");
                test_process_time() += 320000; // Advance into second half (p > 0.5)
                test_textured_batches() = 0;
                app.draw_frame();
                check(test_textured_batches() >= 2, "3D open-book flip second half did not draw incoming reverse leaf");
                test_process_time() += 400000;
                app.needs_redraw();
                const auto spread_offset = app.lines_[app.top_].offset;
                app.input(SCE_CTRL_LEFT);
                check(app.top_ == 0, "Two-column Left did not return by a full 2-column spread");
                app.input(SCE_CTRL_RIGHT);

                // Timed auto-spread-turn in Two-Column mode.
                app.start_auto_scroll();
                check(app.auto_scroll_active_ && app.keep_awake_active(), "Auto-scroll did not activate keep-awake");
                const auto before_turn_top = app.top_;
                for (int step = 0; step < 400 && app.top_ == before_turn_top; ++step)
                {
                    test_process_time() += 50000;
                    app.needs_redraw();
                }
                check(app.top_ > before_turn_top, "Two-column timed auto-spread-turn did not advance spread");
                app.stop_auto_scroll(true);

                // 2. Portrait 90° CCW mode: 2-pass offscreen render, rotated quad blit, physical night overlay once, remapped D-pad.
                app.set_reading_layout(static_cast<int>(reader::ReadingLayout::PortraitCCW));
                settle_reader_load(app);
                check(app.is_portrait() && app.canvas_width() == 544 && app.canvas_height() == 960,
                      "PortraitCCW did not switch canvas to 544x960");
                app.settings_.night_dimmer = 2;
                test_textured_batches() = 0;
                test_drawn_rects().clear();
                test_capture_rects() = true;
                app.draw_frame();
                test_capture_rects() = false;
                check(test_textured_batches() >= 2, "Portrait 2-tile mode did not present both top and bottom rotated quads");
                int night_rects = 0;
                for (const auto &r : test_drawn_rects())
                    if (r.x == 0 && r.y == 0 && r.w == 960 && r.h == 544 && (r.color & 0x00ffffffu) == 0 && (r.color >> 24) > 0)
                        ++night_rects;
                check(night_rects == 1, "Portrait mode must apply night dimmer exactly once on physical display pass");

                // Locked PortraitCCW does NOT rotate when the Vita tilts CW.
                test_motion_state() = {{0.85f, 0.f, 0.f}, {1.f, 0.f, 0.f}};
                test_process_time() += 300000;
                app.needs_redraw();
                check(!test_motion_sampling() && app.portrait_orientation() == 1,
                      "Locked PortraitCCW unexpectedly rotated via motion sensor");

                // Follow orientation mode follows Vita CCW / CW / Landscape orientation dynamically.
                app.set_reading_layout(static_cast<int>(reader::ReadingLayout::FollowOrientation));
                settle_reader_load(app);
                test_motion_state() = {{0.85f, 0.f, 0.f}, {1.f, 0.f, 0.f}};
                test_process_time() += 300000;
                app.needs_redraw();
                settle_reader_load(app);
                check(test_motion_sampling() && app.portrait_orientation() == 2 && app.is_portrait(),
                      "Follow orientation did not switch to PortraitCW");
                test_motion_state() = {{-0.85f, 0.f, 0.f}, {-1.f, 0.f, 0.f}};
                test_process_time() += 300000;
                app.needs_redraw();
                check(app.portrait_orientation() == 1 && app.is_portrait(),
                      "Follow orientation did not switch to PortraitCCW");
                test_motion_state() = {{0.f, -0.95f, 0.f}, {0.f, -1.f, 0.f}};
                test_process_time() += 300000;
                app.needs_redraw();
                settle_reader_load(app);
                check(app.portrait_orientation() == 0 && !app.is_portrait(),
                      "Follow orientation did not return to Landscape");
                app.set_reading_layout(static_cast<int>(reader::ReadingLayout::PortraitCCW));
                settle_reader_load(app);
                // In PortraitCCW, physical Down maps to logical Right (next page).
                const auto p_before = app.top_;
                app.physical_input(SCE_CTRL_DOWN);
                const auto p_after = app.top_;
                check(p_after > p_before, "PortraitCCW physical Down did not advance page");
                app.physical_input(SCE_CTRL_UP);
                check(app.top_ < p_after, "PortraitCCW physical Up did not return to previous page");

                // 3. Smooth sub-pixel Auto-Scroll in Portrait mode + suspend pause.
                app.start_auto_scroll();
                const auto scroll_start_top = app.top_;
                for (int step = 0; step < 60; ++step)
                {
                    test_process_time() += 50000;
                    app.needs_redraw();
                }
                check(app.top_ > scroll_start_top, "Smooth auto-scroll did not advance lines");
                app.handle_power_event(SCE_POWER_CB_APP_SUSPEND);
                check(app.auto_scroll_paused_, "Power suspend did not pause auto-scroll");
                app.stop_auto_scroll(true);

                // Return to SinglePage and verify exact byte offset preserved.
                const auto portrait_offset = app.lines_[app.top_].offset;
                app.set_reading_layout(static_cast<int>(reader::ReadingLayout::SinglePage));
                settle_reader_load(app);
                check(!app.is_portrait() && app.lines_[app.top_].offset <= portrait_offset &&
                          app.lines_[app.top_].offset + app.lines_[app.top_].text.size() + 64 >= portrait_offset,
                      "Returning from Portrait to SinglePage lost reading position");

                // 4. Passage Highlights & Text Notes: Hold -> expand -> color -> Triangle (IME note) -> persist -> Bookmarks hub.
                // Also verify fullscreen bottom status bar clearance.
                app.immersive_ = true;
                app.settings_.status_bar = static_cast<int>(reader::StatusBarMode::Always);
                app.settings_.status_bar_position = static_cast<int>(reader::StatusBarPosition::BottomSplit);
                check(app.bottom_status_bar_visible(), "Bottom status bar visibility helper did not detect fullscreen BottomSplit");
                app.gesture({reader::controls::GestureKind::Hold, 300, 120, 0, 0, 1, 300, 120});
                check(app.selecting_passage_ && app.selection_end_ > app.selection_begin_, "Hold did not start passage selection");
                app.draw_frame(); // Exercises selection bar lifted above bottom status bar
                const auto init_end = app.selection_end_;
                app.input(SCE_CTRL_RIGHT);
                check(app.selection_end_ >= init_end, "Right did not expand passage selection");
                app.input(SCE_CTRL_SQUARE);
                check(app.selection_color_ == 1, "Square did not cycle highlight color");
                app.input(SCE_CTRL_TRIANGLE);
                check(!app.selecting_passage_ && app.annotations_.items.size() == 1 && app.ime_active_,
                      "Triangle did not save highlight and open IME note keyboard");
                // Deliver mocked IME note text.
                const std::string note_str = "Great opening line!";
                for (std::size_t i = 0; i < note_str.size(); ++i)
                    app.ime_input_[i] = static_cast<SceWChar16>(note_str[i]);
                app.ime_input_[note_str.size()] = 0;
                test_ime_button() = SCE_IME_DIALOG_BUTTON_ENTER;
                test_ime_status() = SCE_COMMON_DIALOG_STATUS_FINISHED;
                app.tick_online();
                check(!app.ime_active_ && app.annotations_.items[0].note == note_str,
                      "IME note was not saved on highlight");
                const auto persisted = reader::load_annotations(reader::annotations_path(progress_directory, v097_book));
                check(persisted.items.size() == 1 && persisted.items[0].note == note_str && persisted.items[0].color == 1,
                      "Highlight & note did not persist to .ann file");
                app.draw_frame();

                // Verify Bookmarks -> Highlights & Notes tab lists the highlight and jumps back.
                app.navigate(2);
                app.input(SCE_CTRL_TRIANGLE);
                check(app.bookmarks_tab_ == 1 && app.global_highlights().size() >= 1,
                      "Bookmarks Highlights & Notes tab did not list saved highlight");
                app.draw_frame();
                app.input(SCE_CTRL_CROSS);
                settle_reader_load(app);
                check(app.screen_ == Screen::Reader, "Selecting highlight in Bookmarks hub did not open Reader");

                (void)spread_offset;
                std::remove((books_directory + "/" + v097_book).c_str());
                std::remove(reader::progress_path(progress_directory, v097_book).c_str());
                std::remove(reader::annotations_path(progress_directory, v097_book).c_str());
            }
            // v0.9.8: External .lua sources, batch Check for New Chapters, unread badges, and App Sounds
            {
                struct SoundSpy
                {
                    std::atomic<int> writes{0};
                };
                struct SpySink final : reader::sound::Sink
                {
                    SoundSpy &spy;
                    explicit SpySink(SoundSpy &s) : spy(s) {}
                    bool open(int, std::size_t) override { return true; }
                    bool write(const short *, std::size_t) override
                    {
                        ++spy.writes;
                        return true;
                    }
                    void close() override {}
                };
                SoundSpy spy;

                // Prepare an external .lua source in ux0:data/NovelReader/sources/
                mkdir(user_sources_directory.c_str(), 0777);
                const std::string ext_script = user_sources_directory + "/fe_custom.lua";
                const std::string bad_script = user_sources_directory + "/fe_broken.lua";
                reader::online::atomic_write(ext_script,
                    "return {\n"
                    "  name = 'FE Custom',\n"
                    "  home = 'https://fe.example.org',\n"
                    "  run = function(op, url, query)\n"
                    "    if op == 'chapters' then\n"
                    "      local html = get(url)\n"
                    "      return { title = 'FE Serial', author = 'Auth', items = common.links(html, 'https://fe.example.org', '^https://fe%.example%.org/c/%d+$', true) }\n"
                    "    end\n"
                    "    return { text = 'Chapter body.' }\n"
                    "  end\n"
                    "}\n");
                reader::online::atomic_write(bad_script, "return { name = 'Bad' }");

                // Pre-create a saved online novel in Library with 1 chapter and 100% progress (Finished)
                mkdir((books_directory + "/Online").c_str(), 0777);
                mkdir((books_directory + "/Online/fe_custom").c_str(), 0777);
                reader::online::load_user_sources("app0:", user_sources_directory);
                reader::online::Novel serial{"fe_custom", "FE Serial", "Auth", "https://fe.example.org/s/1", "Desc",
                                             {{"Ch 1", "https://fe.example.org/c/1", false}}};
                const std::string manifest = reader::online::novel_path(books_directory + "/Online", serial);
                check(reader::online::save_novel(manifest, serial), "Save FE online serial manifest");
                const std::string serial_id = reader::library_identity(manifest, books_directory);
                reader::Progress finished_prog;
                finished_prog.chapter = 0;
                finished_prog.percent = 100;
                finished_prog.chapter_id = reader::online::chapter_path(manifest, serial.chapters[0].url);
                reader::save_progress(reader::progress_path(progress_directory, serial_id), finished_prog);

                App app(nullptr, reader::speech::platform_audio,
                        [&](const std::string &url) -> std::string
                        {
                            if (url == serial.url)
                                return "<a href='/c/1'>Ch 1</a><a href='/c/2'>Ch 2</a><a href='/c/3'>Ch 3</a>";
                            return "<p>Body</p>";
                        },
                        0, [&spy]() { return std::unique_ptr<reader::sound::Sink>(new SpySink(spy)); });

                check(app.add_to_library(serial_id), "Add online serial to library");
                app.scan(serial_id, true);
                check(app.has_online_library_books(), "has_online_library_books should be true");
                check(!app.source_issues_.empty(), "Broken custom .lua should be reported in source_issues_");

                // Trigger Batch Check for New Chapters
                app.start_batch_check_chapters();
                check(app.online_busy_ && app.keep_awake_active(), "BatchCheckChapters should keep Vita awake");
                for (int i = 0; i < 400 && app.online_busy_; ++i)
                {
                    app.tick_online();
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                check(!app.online_busy_, "BatchCheckChapters did not finish");
                check(app.message_.find("2 new chapters") != std::string::npos, "BatchCheckChapters summary missing new chapter count");
                bool found_badge = false;
                for (const auto &item : app.entries_)
                    if (item.path == manifest)
                    {
                        check(item.new_chapters == 2 && item.unread_chapters == 2 && item.progress.percent < 100,
                              "Updated online novel did not update new_chapters/unread_chapters/percent");
                        found_badge = true;
                    }
                check(found_badge, "Updated online novel missing from entries_");
                app.draw_frame();

                // Opening the novel clears its +2 new_chapters highlight
                app.clear_online_new_chapters(manifest);
                for (const auto &item : app.entries_)
                    if (item.path == manifest)
                        check(item.new_chapters == 0 && item.unread_chapters == 2,
                              "clear_online_new_chapters should clear new_chapters while keeping unread_chapters");

                // Verify Sources screen reload & issues dialog
                app.perform({"Online", 0, Command::Online});
                check(app.screen_ == Screen::Sources, "Online command did not open Sources screen");
                app.draw_frame();
                app.perform({"View issues", 0, Command::ViewSourceIssues});
                check(app.message_.find("fe_broken.lua") != std::string::npos, "Source issues dialog missing filename");
                app.message_.clear();

                // Verify Settings -> System -> Sound effects toggle & SpySink
                app.navigate(3); // Settings
                app.select_settings_tab(static_cast<int>(reader::ui::SettingsTab::System));
                app.setting_row_ = 24;
                app.draw_frame();
                const int before_sound = spy.writes.load();
                app.play_sound(reader::sound::Effect::Confirm);
                for (int i = 0; i < 60 && spy.writes.load() == before_sound; ++i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                check(spy.writes.load() > before_sound, "App sound did not fire when ui_sounds is enabled");

                app.adjust_setting(24, -1); // Turn off
                check(!app.settings_.ui_sounds && !app.sound_.enabled(), "Sound effects toggle did not disable engine");
                const int after_disable = spy.writes.load();
                app.play_sound(reader::sound::Effect::PageTurn);
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
                check(spy.writes.load() == after_disable, "App sound fired while ui_sounds was disabled");

                // Cleanup v0.9.8 test artifacts
                std::remove(ext_script.c_str());
                std::remove(bad_script.c_str());
                std::string rm_err;
                reader::online::remove_downloads(manifest, rm_err);
                std::remove(reader::progress_path(progress_directory, serial_id).c_str());
                reader::online::reset_user_sources();
            }

            // ---- v0.9.9: TTS Disable Toggle, Mini-Player, Word Lookup & Hybrid Dictionary ----
            {
                bool fetched_dict_api = false;
                auto dict_transport = [&](const std::string &url) -> std::string
                {
                    if (url.find("api.dictionaryapi.dev/api/v2/entries/en/novel") != std::string::npos)
                    {
                        fetched_dict_api = true;
                        return "[{\"word\":\"novel\",\"phonetic\":\"/\\u02c8n\\u0252v.\\u0259l/\","
                               "\"meanings\":[{\"partOfSpeech\":\"noun\",\"definitions\":["
                               "{\"definition\":\"A fictitious prose narrative of book length.\"}]}]}]";
                    }
                    return {};
                };
                vita2d_pgf font{};
                App v99(&font, reader::speech::platform_audio, dict_transport);
                // Open a readable local book into Reader
                v99.navigate(1);
                v99.filter_ = reader::LibraryFilter::All;
                v99.active_shelf_.clear();
                v99.library_query_.clear();
                v99.refresh_library("");
                for (std::size_t i = 0; i < v99.order_.size(); ++i)
                {
                    const auto &e = v99.entries_[v99.order_[i]];
                    if (!e.directory && !e.online && e.error.empty())
                    {
                        v99.selected_ = i;
                        break;
                    }
                }
                v99.open();
                settle_reader_load(v99);
                check(v99.screen_ == Screen::Reader && !v99.lines_.empty(), "v0.9.9 test could not open Reader");

                // 1. Disabling TTS hides "Read aloud (TTS)" from Reading controls
                v99.settings_.tts_enabled = false;
                v99.show_more();
                bool has_tts_item = false;
                bool has_dict_item = false;
                for (const auto &a : v99.menu_)
                {
                    if (a.command == Command::Speech)
                        has_tts_item = true;
                    if (a.command == Command::DictionaryLookup)
                        has_dict_item = true;
                }
                check(!has_tts_item, "TTS menu item must be hidden when tts_enabled is false");
                check(has_dict_item, "Dictionary lookup item missing from Reading controls");
                v99.close_menu();
                v99.settings_.tts_enabled = true;

                // 2. Unified Word <-> Sentence selection + Auto-flip top/bottom + Hybrid Dictionary
                v99.enter_passage_selection(0, true);
                check(v99.selecting_passage_ && v99.selection_word_mode_, "Unified selection should start in word mode");
                const std::size_t word_len = v99.selection_end_ - v99.selection_begin_;
                v99.toggle_selection_unit();
                check(!v99.selection_word_mode_ && (v99.selection_end_ - v99.selection_begin_) >= word_len,
                      "Toggle to sentence mode should expand selection");
                v99.toggle_selection_unit();
                check(v99.selection_word_mode_, "Toggle back to word mode failed");
                // Selecting a line near the bottom of the visible page must auto-flip overlay to top
                const auto vis_end = v99.visible_end();
                if (vis_end > v99.top_ + 4)
                {
                    const std::size_t lower_off = v99.lines_[vis_end - 1].offset;
                    check(v99.dock_overlay_at_top(lower_off), "Lower-half selection must dock overlay at top");
                    check(!v99.dock_overlay_at_top(v99.lines_[v99.top_].offset), "Upper-half selection must dock overlay at bottom");
                }
                v99.cancel_passage_selection();

                v99.enter_word_lookup(0);
                check(v99.word_lookup_mode_ && v99.word_lookup_end_ > v99.word_lookup_begin_, "Word lookup mode did not highlight a word");
                v99.input(SCE_CTRL_RIGHT);
                v99.cancel_word_lookup();
                check(!v99.word_lookup_mode_, "Word lookup mode did not cancel");

                v99.lookup_word("Novel");
                check(v99.dict_open_, "Dictionary card did not open");
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
                while (v99.dict_lookup_pending_ && std::chrono::steady_clock::now() < deadline)
                {
                    v99.tick_online();
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                check(!v99.dict_lookup_pending_ && fetched_dict_api, "Online dictionary lookup did not complete");
                check(v99.dict_entry_.word == "novel" && !v99.dict_entry_.senses.empty(), "Dictionary entry not populated");
                v99.draw();
                v99.close_dictionary();
                check(!v99.dict_open_, "Dictionary card did not close");

                // Second lookup must hit local disk cache immediately without network
                fetched_dict_api = false;
                v99.lookup_word("novel");
                check(v99.dict_open_ && !v99.dict_lookup_pending_ && !fetched_dict_api && v99.dict_entry_.from_cache,
                      "Second dictionary lookup did not hit offline cache");
                v99.close_dictionary();
                std::remove((dicts_directory + "/cache.txt").c_str());

                // 3. Refined Unified Word <-> Sentence selection bar & deleting highlighted words/notes
                {
                    v99.annotations_ = {};
                    v99.save_book_annotations();
                    v99.enter_passage_selection(0, true);
                    const auto lay_word = v99.passage_selection_bar_layout();
                    check(lay_word.overlap_id == 0 && lay_word.action_count == 4,
                          "New selection bar should show 4 actions without Delete");
                    // Tap color swatch #2 (Blue) directly
                    const auto &sw2 = lay_word.swatches[2];
                    v99.gesture({reader::controls::GestureKind::Tap,
                                 static_cast<float>(sw2.x + sw2.width / 2),
                                 static_cast<float>(sw2.y + sw2.height / 2), 0, 0, 1,
                                 static_cast<float>(sw2.x + sw2.width / 2),
                                 static_cast<float>(sw2.y + sw2.height / 2)});
                    check(v99.selection_color_ == 2, "Tapping inline color swatch did not select Blue");
                    // Tap Sentence segment on top toggle
                    v99.gesture({reader::controls::GestureKind::Tap,
                                 static_cast<float>(lay_word.unit_sentence.x + lay_word.unit_sentence.width / 2),
                                 static_cast<float>(lay_word.unit_sentence.y + lay_word.unit_sentence.height / 2), 0, 0, 1,
                                 static_cast<float>(lay_word.unit_sentence.x + lay_word.unit_sentence.width / 2),
                                 static_cast<float>(lay_word.unit_sentence.y + lay_word.unit_sentence.height / 2)});
                    check(!v99.selection_word_mode_, "Tapping Sentence segment did not switch to sentence mode");
                    const auto lay_sent = v99.passage_selection_bar_layout();
                    check(lay_sent.handle_toggle.width > 0 && !v99.selection_adjust_start_,
                          "Sentence mode should expose active handle toggle starting on End");
                    v99.gesture({reader::controls::GestureKind::Tap,
                                 static_cast<float>(lay_sent.handle_toggle.x + lay_sent.handle_toggle.width / 2),
                                 static_cast<float>(lay_sent.handle_toggle.y + lay_sent.handle_toggle.height / 2), 0, 0, 1,
                                 static_cast<float>(lay_sent.handle_toggle.x + lay_sent.handle_toggle.width / 2),
                                 static_cast<float>(lay_sent.handle_toggle.y + lay_sent.handle_toggle.height / 2)});
                    check(v99.selection_adjust_start_, "Tapping handle toggle did not switch to Start handle");
                    // Start button toggles back to Word mode
                    v99.input(SCE_CTRL_START);
                    check(v99.selection_word_mode_, "Start button did not toggle back to Word mode");
                    v99.draw_frame();
                    // Save a single-word highlight with a note
                    v99.input(SCE_CTRL_CROSS);
                    check(!v99.selecting_passage_ && v99.annotations_.items.size() == 1,
                          "Cross did not save highlighted word");
                    v99.annotations_.items[0].note = "Important term";
                    v99.save_book_annotations();

                    // Pixel-accurate tap hit-testing on the highlighted word must open the highlight popup
                    const auto &ann = v99.annotations_.items[0];
                    const auto win = v99.reading_window();
                    const int word_x0 = v99.line_x_at_byte(v99.lines_[win.first], v99.reading_left(), v99.reading_width(),
                                                           ann.begin - v99.lines_[win.first].offset);
                    const int word_x1 = v99.line_x_at_byte(v99.lines_[win.first], v99.reading_left(), v99.reading_width(),
                                                           ann.end - v99.lines_[win.first].offset);
                    const int tap_x = (word_x0 + word_x1) / 2;
                    const int tap_y = win.y + v99.lines_[win.first].height / 2;
                    check(v99.annotation_at_point(tap_x, tap_y) == ann.id,
                          "Pixel-accurate annotation_at_point did not hit highlighted word");
                    // Tapping empty space far to the right of a short word must not falsely hit it
                    check(v99.annotation_at_point(v99.reading_left() + v99.reading_width() - 8, tap_y) != ann.id,
                          "annotation_at_point falsely matched far-right empty space");
                    v99.gesture({reader::controls::GestureKind::Tap,
                                 static_cast<float>(tap_x), static_cast<float>(tap_y), 0, 0, 1,
                                 static_cast<float>(tap_x), static_cast<float>(tap_y)});
                    check(!v99.menu_.empty() && v99.active_annotation_id_ == ann.id,
                          "Tapping highlighted word did not open highlight popup");
                    // Popup should expose Delete note when a note is present
                    bool has_delete_note = false;
                    for (const auto &a : v99.menu_)
                        if (a.command == Command::HighlightClearNote)
                            has_delete_note = true;
                    check(has_delete_note, "Highlight popup missing Delete note action");
                    v99.close_menu();
                    v99.perform({"Delete note", 0, Command::HighlightClearNote});
                    check(v99.annotations_.items.size() == 1 && v99.annotations_.items[0].note.empty(),
                          "HighlightClearNote did not clear note while keeping highlight");

                    // Long-pressing an existing highlighted word exposes Delete directly on the selection bar
                    v99.enter_passage_selection(ann.begin, true);
                    const auto lay_overlap = v99.passage_selection_bar_layout();
                    check(lay_overlap.overlap_id == ann.id && lay_overlap.action_count == 5 && lay_overlap.action_ids[3] == 3,
                          "Overlapping selection bar did not expose Delete action");
                    v99.draw_frame();
                    const auto &del_btn = lay_overlap.actions[3];
                    v99.gesture({reader::controls::GestureKind::Tap,
                                 static_cast<float>(del_btn.x + del_btn.width / 2),
                                 static_cast<float>(del_btn.y + del_btn.height / 2), 0, 0, 1,
                                 static_cast<float>(del_btn.x + del_btn.width / 2),
                                 static_cast<float>(del_btn.y + del_btn.height / 2)});
                    check(!v99.selecting_passage_ && v99.annotations_.items.empty(),
                          "Delete button on selection bar did not delete highlighted word");

                    // Bookmarks -> Highlights & Notes tab must delete notes and highlights
                    v99.enter_passage_selection(0, true);
                    v99.input(SCE_CTRL_CROSS);
                    check(v99.annotations_.items.size() == 1, "Could not recreate highlight for Bookmarks hub test");
                    v99.annotations_.items[0].note = "Hub note";
                    v99.save_book_annotations();
                    v99.navigate(2);
                    v99.bookmarks_tab_ = 1;
                    v99.highlight_selected_ = 0;
                    check(!v99.global_highlights().empty(), "Bookmarks Highlights & Notes tab did not list highlight");
                    v99.show_more();
                    bool hub_has_del_note = false, hub_has_del_hl = false;
                    for (const auto &a : v99.menu_)
                    {
                        if (a.command == Command::ClearGlobalHighlightNote)
                            hub_has_del_note = true;
                        if (a.command == Command::DeleteGlobalHighlight)
                            hub_has_del_hl = true;
                    }
                    check(hub_has_del_note && hub_has_del_hl,
                          "Bookmarks Highlights & Notes Options missing Delete note / Delete highlight");
                    v99.close_menu();
                    v99.perform({"Delete note", 0, Command::ClearGlobalHighlightNote});
                    check(!v99.global_highlights().empty() && v99.global_highlights()[0].annotation.note.empty(),
                          "ClearGlobalHighlightNote did not clear note in Bookmarks hub");
                    v99.perform({"Delete highlight", 0, Command::DeleteGlobalHighlight});
                    check(v99.menu_.size() == 2 && v99.menu_[0].command == Command::ConfirmDeleteGlobalHighlight,
                          "DeleteGlobalHighlight did not prompt for confirmation");
                    v99.close_menu();
                    v99.perform({"Yes, delete", 0, Command::ConfirmDeleteGlobalHighlight});
                    check(v99.global_highlights().empty() && v99.annotations_.items.empty(),
                          "ConfirmDeleteGlobalHighlight did not delete highlight and sync active book");

                    // 4. Configurable Reader Select button (Word selection / Dictionary / Go to bookmark)
                    v99.resume_recent();
                    settle_reader_load(v99);
                    check(v99.screen_ == Screen::Reader, "resume_recent did not return to Reader");
                    v99.settings_.select_action = static_cast<int>(reader::SelectAction::WordSelection);
                    v99.input(SCE_CTRL_SELECT);
                    check(v99.selecting_passage_ && v99.selection_word_mode_,
                          "Select button (WordSelection) did not open unified word selection");
                    v99.cancel_passage_selection();

                    v99.settings_.select_action = static_cast<int>(reader::SelectAction::DictionaryLookup);
                    v99.input(SCE_CTRL_SELECT);
                    check(v99.word_lookup_mode_, "Select button (DictionaryLookup) did not open word lookup");
                    v99.cancel_word_lookup();

                    v99.settings_.select_action = static_cast<int>(reader::SelectAction::JumpToBookmark);
                    v99.progress_.has_bookmark = true;
                    v99.progress_.bookmark_chapter = v99.chapter_;
                    v99.progress_.bookmark = 0;
                    v99.input(SCE_CTRL_SELECT);
                    check(!v99.selecting_passage_ && !v99.word_lookup_mode_ && v99.top_ == 0,
                          "Select button (JumpToBookmark) did not jump to bookmark");

                    // 5. v1.0.0: Hide/Show Welcome Guide & Settings Options menu polish
                    v99.input(SCE_CTRL_CIRCLE); // Back to Library
                    v99.navigate(1);
                    v99.filter_ = reader::LibraryFilter::All;
                    v99.library_query_.clear();
                    v99.active_shelf_.clear();
                    v99.settings_.show_welcome_guide = true;
                    v99.sync_welcome_guide();
                    const auto has_guide = [&]()
                    {
                        return std::any_of(v99.entries_.begin(), v99.entries_.end(),
                                           [](const reader::LibraryItem &item) { return item.guide; });
                    };
                    check(has_guide(), "Welcome guide should be present when show_welcome_guide=true");
                    v99.refresh_library("@welcome");
                    check(v99.selected_filename() == "@welcome", "Could not focus @welcome in Library");
                    v99.perform({"Details", 0, Command::Details});
                    check(v99.screen_ == Screen::Book, "Could not open Welcome guide Book Details");
                    v99.show_more();
                    bool has_hide_guide = false;
                    for (const auto &a : v99.menu_)
                        if (a.command == Command::HideWelcomeGuide)
                            has_hide_guide = true;
                    check(has_hide_guide, "Welcome guide Book Details Options missing Hide welcome guide");
                    v99.close_menu();
                    v99.perform({"Hide welcome guide", 0, Command::HideWelcomeGuide});
                    check(v99.screen_ == Screen::Library && !v99.settings_.show_welcome_guide && !has_guide(),
                          "HideWelcomeGuide did not hide @welcome and return to Library");

                    // Re-enable via Settings -> Library -> Welcome guide (row 30) and check Settings Start menu
                    v99.navigate(3); // Settings
                    check(v99.screen_ == Screen::Settings, "Could not open Settings");
                    v99.show_more();
                    bool has_legacy_apply = false, has_next_cat = false, has_reset_all = false;
                    for (const auto &a : v99.menu_)
                    {
                        if (a.label == "Apply changes" || a.label == "Cancel changes")
                            has_legacy_apply = true;
                        if (a.command == Command::SettingsNextTab)
                            has_next_cat = true;
                        if (a.command == Command::ResetSettings)
                            has_reset_all = true;
                    }
                    check(!has_legacy_apply && has_next_cat && has_reset_all,
                          "Settings Options menu should expose Next category / Reset all settings / Back without legacy Apply/Cancel");
                    v99.close_menu();
                    v99.select_settings_tab(static_cast<int>(reader::ui::SettingsTab::Library));
                    v99.adjust_setting(30, 1);
                    check(v99.settings_.show_welcome_guide && has_guide(),
                          "Settings -> Library -> Welcome guide did not re-show @welcome");
                }
            }
        }
};
int main(int argc, char **argv)
{
    try
    {
#ifdef NOVELREADER_PROFILE
        if (argc > 1 && std::string(argv[1]) == "--benchmark")
        {
            FrontendTest::benchmark();
            return 0;
        }
#else
        (void)argc;
        (void)argv;
#endif
        FrontendTest::run();
        std::cout << "Native frontend navigation tests passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}