#pragma once

#include "reader.hpp"
#include "vita_images.hpp"
#include "vita_fonts.hpp"
#include "controls.hpp"
#include "online.hpp"
#include "wifi_server.hpp"
#include "ui.hpp"
#include "vita_ui.hpp"
#include "vita_hints.hpp"
#include "speech.hpp"
#include "sound.hpp"
#include "dictionary.hpp"
#include "performance.hpp"
#include "page_curl.hpp"

#ifdef NOVELREADER_FRONTEND_TESTS
#include "vita_frontend_stubs.hpp"
#else
#include <psp2/ctrl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/touch.h>
#include <psp2/ime_dialog.h>
#include <psp2/apputil.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/system_param.h>
#include <psp2/motion.h>
#endif
#include <vita2d.h>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <cmath>
#include <ctime>
#include <cctype>
#include <memory>
#include <map>
#include <string>
#include <vector>
#include <tuple>
#include <unordered_set>
#include <unordered_map>
#include <cstdio>
#include <cerrno>
#include "file_browser.hpp"
#include "book_search.hpp"
#include "file_io.hpp"
#include "library_assets.hpp"
#include "reader_loader.hpp"
#include "thumbnail_store.hpp"


#ifdef NOVELREADER_FRONTEND_TESTS
struct FrontendTest;
#endif

namespace novelreader
{
    extern const std::string root;
    extern const std::string books_directory;
    extern const std::string progress_directory;
    extern const std::string thumbnails_directory;
    extern const std::string settings_path;
    extern const std::string library_path;
    extern const std::string stats_path;
    extern const std::string shelves_path;
    extern const std::string ignored_path;
    extern const std::string updates_directory;
    extern const std::string user_sources_directory;
    extern const std::string voices_directory;
    extern const std::string dicts_directory;

    struct Palette
    {
        unsigned background, panel, text, muted, accent;
    };
    constexpr unsigned rgb(unsigned r, unsigned g, unsigned b)
    {
        return r | (g << 8) | (b << 16) | 0xff000000u;
    }
    extern const Palette palettes[5];
    extern const Palette menu_palette;

    constexpr std::size_t list_page = reader::ui::page_size;

    enum class Screen
    {
        Home,
        Library,
        Book,
        Reader,
        Settings,
        Contents,
        Illustrations,
        Image,
        Sources,
        Catalog,
        Novel,
        OnlineChapters,
        Bookmarks,
        About,
        WifiUpload
    };
    enum class Command
    {
        Button,
        More,
        Sort,
        Jump,
        Immersive,
        Resume,
        Retry,
        Appearance,
        Details,
        DownloadAll,
        DownloadRange,
        ClearOnlineCache,
        ConfirmClearOnlineCache,
        SortTitle,
        SortRecent,
        SortProgress,
        FilterAll,
        FilterReading,
        FilterFinished,
        Exit,
        Home,
        Library,
        Bookmarks,
        Import,
        JumpToBookmark,
        DeleteBookmark,
        Credits,
        License,
        Search,
        BookBookmark,
        RemoveBook,
        ConfirmRemoveBook,
        Online,
        ClearSearch,
        PreviousPage,
        NextPage,
        ApplySettings,
        CancelSettings,
        ResetSettings,
        Illustrations,
        AddBook,
        Speech,
        SpeechToggle,
        SpeechStop,
        SpeechSlower,
        SpeechFaster,
        SpeechAutoAdvance,
        SpeechTimerMenu,
        SpeechTimer,
        SaveBookmark,
        Dismiss,
        CloseMenu,
        ReadOnline,
        OnlineContents,
        LocalContents,
        ConfirmDeleteBookmark,
        CheckUpdates,
        FeedbackPrevious,
        FeedbackNext,
        BookmarkActions,
        LocateBook,
        ToggleSections,
        PageLinks,
        FollowLink,
        ReturnFromLink,
        FindInBook,
        BookSearchKeyboard,
        SearchResults,
        OpenSearchMatch,
        PreviousMatch,
        NextMatch,
        QuickHud,
        ResumeBook,
        ResumeBookmark,
        WifiUpload,
        ImportRecursive,
        ScanBooksFolder,
        ShelvesMenu,
        SelectShelf,
        NewShelf,
        ManageShelves,
        RenameShelf,
        DeleteShelf,
        ConfirmDeleteShelf,
        BookShelves,
        ToggleBookShelf,
        DownloadUpdate,
        LibraryLayoutMenu,
        LibraryViewGrid,
        LibraryViewList,
        LibraryGridLarge,
        LibraryGridNormal,
        LibraryGridCompact,
        LibraryToggleTitles,
        SettingsNextTab,
        ReadingLayoutMenu,
        SetReadingLayout,
        AutoScrollMenu,
        AutoScrollToggle,
        AutoScrollStop,
        AutoScrollSlower,
        AutoScrollFaster,
        AutoScrollAutoAdvance,
        HighlightsMenu,
        StartHighlightSelection,
        ViewBookHighlights,
        HighlightEditNote,
        HighlightClearNote,
        HighlightCycleColor,
        HighlightDelete,
        ConfirmDeleteHighlight,
        DeleteGlobalHighlight,
        ConfirmDeleteGlobalHighlight,
        ClearGlobalHighlightNote,
        JumpToHighlight,
        CheckNewChapters,
        ReloadSources,
        ViewSourceIssues,
        SpeechPrevSentence,
        SpeechNextSentence,
        SpeechVoiceMenu,
        SpeechSelectVoice,
        SpeechPitchDown,
        SpeechPitchUp,
        SpeechReadFromSelection,
        DictionaryLookup,
        DictionaryDefineWord,
        DictionarySearchWord,
        DictionaryPronounce,
        HideWelcomeGuide
    };
    enum class KeyboardPurpose
    {
        OnlineSearch,
        LibrarySearch,
        BookSearch,
        ChapterJump,
        NewShelf,
        RenameShelf,
        HighlightNote,
        DictionarySearch
    };
    struct Action
    {
        std::string label;
        unsigned button;
        Command command;
        bool enabled;
        std::size_t index;
        Action(std::string name, unsigned key = 0, Command action = Command::Button, bool available = true, std::size_t target = 0)
            : label(std::move(name)), button(key), command(action), enabled(available), index(target) {}
    };
    struct TextureDeleter
    {
        void operator()(vita2d_texture *texture) const { vita2d_free_texture(texture); }
    };
    struct InlineTexture
    {
        std::size_t illustration;
        std::unique_ptr<vita2d_texture, TextureDeleter> texture;
        std::string error;
    };
    struct CoverTexture
    {
        std::string key;
        std::unique_ptr<vita2d_texture, TextureDeleter> texture;
    };
    struct BookmarkPreview
    {
        std::string key, quote;
    };

    class App
    {
#ifdef NOVELREADER_FRONTEND_TESTS
        friend struct ::FrontendTest;
#endif
    public:
        explicit App(vita2d_pgf *font, reader::speech::Player::AudioFactory audio = reader::speech::platform_audio,
                     reader::online::Fetch transport = {}, std::uint64_t launched_at = 0,
                     reader::sound::Engine::SinkFactory sound_sink = reader::sound::platform_sink);
        ~App();

        void draw();
        void draw_loading();
        void draw_startup(float fraction, const std::string &status) const;
        void prepare_startup_views();
        bool needs_redraw();
        void step_frame();
        void draw_frame(vita2d_texture *target = nullptr);

        void present();

        bool circle_confirm() const;
        unsigned display_button(unsigned logical) const;
        const char *confirm_label() const { return circle_confirm() ? "Circle" : "Cross"; }
        bool rear_touch_enabled() const { return settings_.rear_touch != static_cast<int>(reader::RearTouchMode::Off); }
        bool rear_touch_reversed() const { return settings_.rear_touch == static_cast<int>(reader::RearTouchMode::Reversed); }
        int portrait_orientation() const
        {
            if (screen_ != Screen::Reader)
                return 0;
            const auto l = reading_layout();
            if (l == reader::ReadingLayout::PortraitCCW)
                return 1;
            if (l == reader::ReadingLayout::PortraitCW)
                return 2;
            if (l == reader::ReadingLayout::FollowOrientation)
                return motion_portrait_orient_; // 0 = Landscape, 1 = CCW, 2 = CW
            return 0;
        }
        bool reader_surface_active() const;
        bool keep_awake_active() const;
        void tick_power(std::uint64_t now);
        void handle_power_event(unsigned flags);
        bool consume_power_resumed();
        bool physical_input(unsigned raw_pressed);

        bool input(unsigned pressed, bool physical = true);

        Screen screen() const { return screen_; }
        std::uint64_t input_context() const;
        unsigned repeatable_buttons() const;
        std::size_t visible_illustration() const;
        bool image_controls() const;
        bool reserve_image_sticks() const;
        unsigned navigation_sticks(unsigned left, unsigned right) const;
        bool can_pan_image() const { return reserve_image_sticks() && image_controls(); }
        bool inspecting_image() const { return inspecting_; }
        reader::ui::Rect image_area() const;
        void end_inspection();
        void image_sticks(float x, float y, float zoom_axis, float seconds);
        void pan_image(float dx, float dy);
        void transform_image(const reader::controls::Gesture &gesture);

        bool can_drag_library() const;
        bool gesture(const reader::controls::Gesture &gesture);

    private:
        bool input_library(unsigned pressed);

        bool input_reader(unsigned pressed);

        bool input_contents(unsigned pressed);

        bool input_image(unsigned pressed);

        enum class WidgetKind
        {
            Action,
            Sidebar,
            Item,
            Setting,
            Menu,
            Close,
            Dismiss,
            Description
        };
        struct Widget
        {
            reader::ui::FocusTarget target;
            Action action;
            WidgetKind kind;
            int index;
        };
        int focus_key() const;
        bool feedback_active() const { return !message_.empty() && message_ != notice_ && !online_busy_; }
        std::size_t page_count() const;
        std::size_t page_limit() const;
        std::size_t page_selection() const;
        bool paged_screen() const;
        static constexpr int library_viewport = reader::ui::grid_bottom - reader::ui::grid_top;
        static constexpr std::size_t cover_cache_limit = 24;
        reader::ui::LibraryLayout current_library_layout() const;
        void apply_library_layout_change();
        int max_library_scroll() const;
        void ensure_library_visible(bool animate = false);
        std::size_t library_first() const;
        std::size_t library_end() const;
        void finish_library_drag();
        void drag_library(const reader::controls::Gesture &gesture);
        void move_library_row(bool forward);
        void focus_library_book(std::size_t index);
        void set_item(std::size_t index, bool animate = false);
        void turn_collection_page(bool next);
        std::vector<Widget> widgets() const;
        void normalize_focus();
        void set_focus(int id);
        void ensure_setting_visible();
        void select_settings_tab(int tab);
        void sync_ui_theme() const;
        int typeface_index() const;
        int typeface_count() const;
        void sync_custom_font();
        void adjust_setting(int row, int delta);
        void set_font_step(int step);
        void commit_settings_live(bool layout_affecting = false);
        void cancel_settings();
        void finish_settings(bool apply);
        bool activate(const Widget &control);
        bool focus_input(unsigned pressed);
        void draw_focus() const;

        bool has_sidebar() const;
        void begin_import();
        void finish_import(std::string restore);
        bool apply_settings();
        void navigate(int destination);
        void clear_reading();
        void clear_reader_navigation();
        struct BookmarkRow
        {
            std::size_t entry, index;
        };
        const std::vector<BookmarkRow> &bookmarks() const;
        void open_bookmark(BookmarkRow row);
        void delete_bookmark();
        std::string bookmark_key(const reader::LibraryItem &item, const reader::BookmarkPosition &mark) const;
        static std::string bookmark_quote(const reader::Book &book, std::size_t offset, const std::string &fallback);
        static std::string load_bookmark_preview(const std::string &path, const reader::BookmarkPosition &mark, const std::string &fallback);
        void warm_bookmark_previews();
        void remember_bookmark(const reader::LibraryItem &item);
        void sync_bookmark_previews();
        void schedule_library_assets();
        void defer_thumbnail(const reader::LibraryItem &item);
        void warm_cached_cover(const reader::LibraryItem &item);
        void sync_covers();
        LibraryAssets::Task cover_task(const std::string &path, const std::string &cover_path, LibraryAsset::Kind kind) const;
        void queue_library_asset(LibraryAsset asset, LibraryAssets::Load load);
        void queue_library_assets(std::vector<LibraryAssets::Task> tasks);
        void apply_library_asset(LibraryAsset asset);
#ifdef NOVELREADER_PROFILE
        void record_view_timing();
#endif
        static std::uint32_t cover_seed(const reader::LibraryItem &item);
        void draw_cover(const reader::LibraryItem &item, int x, int y, int width, int height, bool selected = false) const;
        void draw_cover_unread_badge(const reader::LibraryItem &item, int x, int y, int width, int height) const;
        void play_sound(reader::sound::Effect effect);
        bool has_online_library_books() const;
        void start_batch_check_chapters();
        void reload_user_sources(bool show_toast = true);
        void show_source_issues();
        void clear_online_new_chapters(const std::string &manifest);
        std::string breadcrumb_text() const;
        void draw_background() const;
        void draw_sidebar() const;
        void query_system_params();
        void refresh_status(std::uint64_t now);
        std::string format_clock() const;
        void draw_status_strip() const;
        void draw_chrome() const;
        void draw_home() const;
        void draw_bookmarks() const;
        void draw_about() const;
        bool is_online_screen() const;
        std::size_t online_size() const;
        reader::ui::ReadingArea reading_area() const { return reader::ui::reading_area(immersive_, effective_layout()); }
        void notify(const std::string &value);
        reader::ui::Popup menu_layout() const
        {
            return {static_cast<int>(menu_.size()), static_cast<int>(menu_selected_), 344, canvas_width(), canvas_height()};
        }
        void close_menu();
        void back_menu();
        void show_add_book();
        void show_sort();
        void show_library_layout();
        void show_shelves_menu();
        void show_manage_shelves();
        void show_book_shelves(const std::string &book_id);
        void show_speech();
        void show_speech_voices();
        void refresh_speech_voices();
        std::string resolved_speech_voice_path() const;
        int speech_voice_index() const;
        void skip_speech_sentence(bool forward);
        void start_narration_at(std::size_t offset);
        void draw_tts_mini_player() const;
        bool gesture_tts_mini_player(const reader::controls::Gesture &gesture);
        void tick_speech();

        void enter_word_lookup(std::size_t initial_offset);
        void cancel_word_lookup();
        bool input_word_lookup(unsigned pressed);
        bool gesture_word_lookup(const reader::controls::Gesture &gesture);
        void draw_word_lookup_bar() const;
        void lookup_word(const std::string &raw_word, std::size_t anchor_begin = 0, std::size_t anchor_end = 0);
        void close_dictionary();
        bool input_dictionary(unsigned pressed);
        bool gesture_dictionary(const reader::controls::Gesture &gesture);
        void draw_dictionary_card() const;
        void show_more();
        void start_wifi_upload();
        void stop_wifi_upload(bool return_to_library = true);
        void tick_wifi_upload();
        void draw_wifi_upload() const;
        void scan_books_folder(bool notify_user = true);
        void begin_recursive_import();
        std::string recursive_import_target() const;
        void clear_ignored(const std::string &identity);
        bool perform(const Action &action);
        void toggle_immersive();

        bool in_library() const;
        std::string removal_filename() const;
        void resume_recent();
        void resume_book(std::size_t entry_index, bool with_bookmark = false,
                         reader::BookmarkPosition target_bookmark = {});
        void resume_online();
        void jump_to_chapter();
        std::vector<Action> menu_toolbar() const;
        std::vector<Action> toolbar() const;

        void start_online(reader::online::Request request);
        void browse_online(const std::string &url = "", const std::string &query = "");
        void refresh_online_novel();
        void begin_online_read(std::size_t chapter);
        void download_online(bool all, std::size_t count = 0);
        void search_online();
        void exit_library_search();
        void apply_library_search(const std::string &query);
        void search_library();
        void show_find(std::size_t first = 0, bool results = false);
        void book_search_keyboard();
        void open_keyboard(KeyboardPurpose purpose, const char16_t *title, const std::string &initial_utf8 = {});
        void begin_book_search(const std::string &query);
        void tick_book_search();
        void open_search_match(std::size_t index);
        void open_online_reader(std::size_t chapter);
        void refresh_online_summary();
        void tick_online();
        bool input_online(unsigned pressed);
        void refresh_online_library_item(const std::string &path);
        std::vector<reader::Line> description_lines() const;
        reader::ui::Rect details_description(const std::string &title, bool online) const;
        std::size_t description_visible() const { return std::max(1, (details_description(online_novel_.title, true).height - 20) / 26); }
        void panel(int x, int y, int width, int height, bool selected = false, bool enabled = true, bool pressed = false, bool primary = false) const;
        int button_hint_width(unsigned button) const;
        void draw_logo(int x, int y, int size, unsigned tint) const;
        void button_hint(int x, int y, const Action &action) const;
        void button(const reader::ui::Rect &box, const Action &action, bool focused = false, bool primary = false) const;
        void draw_pager(std::size_t selected, std::size_t count) const;
        void list_row(int y, const std::string &title, const std::string &subtitle, bool selected, bool reading = false) const;
        void draw_online() const;
        reader::ui::Rect toolbar_rect(const std::vector<Action> &actions, int index) const;
        void draw_toolbar() const;
        reader::visual::ControllerButton controller_key(unsigned button) const;
        reader::ui::Rect footer_hint_rect(const reader::ui::Rect &box, const Action &action) const;
        reader::ui::Rect footer_touch_rect(const reader::ui::Rect &box, const Action &action) const;
        void draw_footer_action(const reader::ui::Rect &box, const Action &action) const;
        void draw_menu() const;
        static bool menu_opens_submenu(Command command);
        bool menu_option_active(Command command) const;
        std::vector<reader::Line> feedback_rows() const;
        std::size_t feedback_pages() const;
        reader::ui::Rect feedback_page_action(int index) const;
        reader::ui::Rect feedback_box() const { return {224, 128, 512, 288}; }
        reader::ui::Rect feedback_action(bool retry) const;
        void draw_feedback() const;

        std::size_t visible_end_single(std::size_t start) const { return reader::layout_page_end(lines_, start, reading_area().height); }
        std::size_t visible_end() const;
        float animation_remaining(std::uint64_t until, std::uint64_t duration) const;
        float scroll_displacement() const;
        struct ReadingWindow
        {
            std::size_t first, end;
            int y;
        };
        ReadingWindow reading_window() const;
        void step_reading(bool forward, std::size_t amount = 1);

        void cancel_reader_drag();
        void reader_drag(const reader::controls::Gesture &gesture);

        void sync_inline_images();

        void draw_inline_image(const reader::LayoutBlock &block, int y, int shift = 0, int col_left = -1, int col_width = -1) const;

        // Portrait, Two-Column Book, Auto-Scroll, and Passage Highlights/Notes helpers
        reader::ReadingLayout reading_layout() const
        {
            return static_cast<reader::ReadingLayout>(std::max(0, std::min(reader::reading_layout_count - 1, settings_.reading_layout)));
        }
        reader::ReadingLayout effective_layout() const
        {
            const auto l = reading_layout();
            if (l == reader::ReadingLayout::FollowOrientation)
                return motion_portrait_orient_ == 1 ? reader::ReadingLayout::PortraitCCW
                     : motion_portrait_orient_ == 2 ? reader::ReadingLayout::PortraitCW
                                                    : reader::ReadingLayout::SinglePage;
            return l;
        }
        bool is_portrait() const { return reader::is_portrait_layout(effective_layout()); }
        bool is_two_column() const { return effective_layout() == reader::ReadingLayout::TwoColumnBook; }
        int canvas_width() const { return (screen_ == Screen::Reader && is_portrait()) ? 544 : 960; }
        int canvas_height() const { return (screen_ == Screen::Reader && is_portrait()) ? 960 : 544; }
        void set_reading_layout(int layout);
        void tick_orientation(std::uint64_t now);
        void stop_motion_sampling();
        bool bottom_status_bar_visible() const;
        void draw_portrait_present(vita2d_texture *top_tex, vita2d_texture *bot_tex) const;
        void draw_book_page_turn(float remaining) const;
        void show_reading_layout_menu();

        void start_auto_scroll();
        void toggle_auto_scroll_pause();
        void stop_auto_scroll(bool save_pos = true);
        void adjust_auto_scroll_speed(int delta);
        void tick_auto_scroll(std::uint64_t now);
        void draw_auto_scroll_bar() const;
        void show_auto_scroll_menu();

        struct GlobalHighlightRow
        {
            std::size_t entry;
            reader::Annotation annotation;
        };
        void load_book_annotations();
        bool save_book_annotations();
        const std::vector<GlobalHighlightRow> &global_highlights() const;
        void delete_global_highlight();
        void clear_global_highlight_note();
        void enter_passage_selection(std::size_t initial_offset, bool word_first = true);
        void toggle_selection_unit();
        int selection_screen_y(std::size_t offset) const;
        bool dock_overlay_at_top(std::size_t offset) const;
        int overlay_bar_y(std::size_t anchor_offset, int bar_h = 60) const;
        void cancel_passage_selection();
        bool input_passage_selection(unsigned pressed);
        bool gesture_passage_selection(const reader::controls::Gesture &gesture);
        void commit_passage_selection(bool open_note_ime);
        struct SelectionBarLayout
        {
            reader::ui::Rect box{};
            reader::ui::Rect unit_word{};
            reader::ui::Rect unit_sentence{};
            reader::ui::Rect handle_toggle{};
            reader::ui::Rect swatches[reader::highlight_color_count]{};
            int action_count = 0;
            reader::ui::Rect actions[5]{};
            int action_ids[5]{}; // 0: Define, 1: Note, 2: Highlight, 3: Delete, 4: Cancel
            std::uint64_t overlap_id = 0;
        };
        SelectionBarLayout passage_selection_bar_layout() const;
        void draw_passage_selection_bar() const;
        std::uint64_t overlapping_annotation_id() const;
        int line_x_at_byte(const reader::LayoutBlock &line, int left_x, int max_width, std::size_t byte_in_line) const;
        std::size_t line_byte_at_x(const reader::LayoutBlock &line, int left_x, int max_width, int x) const;
        std::uint64_t annotation_at_point(int x, int y) const;
        std::size_t offset_at_point(int x, int y) const;
        void show_highlights_menu();
        void show_book_highlights(std::size_t first = 0);
        void show_highlight_popup(std::uint64_t id);
        void draw_line_in_column(const reader::LayoutBlock &line, int col_left, int col_width, int y, int shift = 0) const;

        void save_library_preferences(bool force = false);
        void release_image();
        std::string selected_filename() const;
        void refresh_library(const std::string &keep);
        void sync_welcome_guide();
        void ensure_library_order(const std::string &keep);
        void restore_library_selection(const std::string &keep);

        void update_cover();
        static bool load_cover_bytes(const std::string &path, const std::string &cover_path, std::string &bytes, std::string &error);

        float fit_scale(float width, float height) const;
        void clamp_pan();

        void show_illustration(std::size_t index, Screen return_to);
        Palette palette() const
        {
            if (screen_ == Screen::Reader && !interface_layer_)
                return palettes[settings_.theme];
            const auto &t = reader::visual::active_theme();
            return {t.bg_top, t.surface, t.text, t.muted, t.accent};
        }
        unsigned reading_pixels() const { return 22 + settings_.font * 4 + settings_.font_half_step * 2; }
        int reading_left() const
        {
            if (is_portrait())
                return 20 + settings_.margin * 12;
            if (is_two_column())
                return reader::ui::book_spread_geometry(immersive_, settings_.margin).left_text.x;
            return 32 + settings_.margin * 16;
        }
        int reading_width() const
        {
            if (is_portrait())
                return 544 - 2 * reading_left();
            if (is_two_column())
                return reader::ui::book_spread_geometry(immersive_, settings_.margin).left_text.width;
            return 960 - 2 * reading_left();
        }
        reader::FontRole reading_font() const;
        reader::LayoutOptions layout_options() const;
        int line_height() const { return static_cast<int>(std::lround(reading_pixels() * (1.2f + settings_.spacing * 0.3f))); }

        std::string fit(std::string text, float scale, int width, reader::FontRole role) const;
        std::vector<reader::Line> ui_wrap(const std::string &value, int width, unsigned pixels, reader::FontRole role, bool title = false) const;

        void text(int x, int y, unsigned color, float scale, const std::string &value, int width = 864,
                  reader::FontRole role = reader::FontRole::Interface) const;

        void heading(const std::string &title, const std::string &subtitle) const;

        void browse_folder(const std::string &folder, const std::string &restore = {});

        void import_selection();
        bool can_locate(const reader::LibraryItem &item) const;
        void locate_book(const reader::LibraryItem &replacement);
        void tick_browser();

        bool add_to_library(const std::string &filename);

        void scan(const std::string &restore = {}, bool force_refresh = false, bool startup = false);
        void invalidate_book_assets(const reader::LibraryItem &item);
        static void load_library_item(reader::LibraryItem &item);

        void open_local_contents();
        void open();
        void open_with_bookmark(const reader::BookmarkPosition &mark, bool has_mark = true);

        bool move_to_position(std::size_t chapter, std::size_t offset);

        bool open_document_target(const reader::DocumentTarget &target);

        std::vector<std::size_t> page_links() const;

        void show_page_links(std::size_t first);

        void start_narration();

        bool change_chapter(std::size_t index, std::size_t offset, bool at_end = false, const std::string &fragment = {}, bool allow_fetch = true,
                            const reader::perf::ReaderLoad *book_load = nullptr);
        void start_chapter_load(std::size_t index, std::size_t offset, bool at_end = false, const std::string &fragment = {},
                                bool allow_fetch = true, ReaderTask *overrides = nullptr);
        void start_reader_task(ReaderTask task);
        void tick_reader_load();
        void commit_reader_result(ReaderResult &result);
        void cancel_reader_load();
        void draw_reader_spinner() const;

        std::uint32_t local_ymd() const;
        void tick_reading_stats(std::uint64_t now);
        void flush_stats();

        void reflow(std::size_t offset);
        void start_reflow(std::size_t offset, bool settings_apply = false, bool toggle_immersive = false);

        bool save();

        void draw_library() const;
        void draw_book() const;
        void draw_book_details(const reader::LibraryItem &item, bool online) const;
        void capture_reader_frame();
        void capture_turn_page(bool dragging = false);
        void start_page_turn(bool forward);
        std::uint64_t turn_duration() const;
        float page_turn_remaining() const;
        void draw_page_curl(float remaining) const;
        void draw_reader() const;

        static reader::FontStyle font_style_for(unsigned style);

        void draw_styled_line(const reader::LayoutBlock &line, const std::vector<reader::StyleSpan> &styles,
                              int left_x, int max_width, int y, int shift,
                              unsigned text_color, unsigned heading_color) const;

        void draw_line(const reader::LayoutBlock &line, int y, int shift = 0) const;

        void draw_contents() const;
        void draw_chapters(bool online) const;
        void draw_illustrations() const;
        void draw_image() const;
        void draw_settings() const;
        void draw_settings_library_preview(const reader::ui::Rect &box) const;
        void draw_settings_system_preview(const reader::ui::Rect &box) const;

        std::size_t current_page_index() const;
        reader::ReadingEstimate current_reading_estimate() const;
        void open_quick_hud(int initial_row = 0);
        void flush_quick_hud_settings();
        void close_quick_hud(bool commit = true);
        void scrub_to_page(std::size_t target_page);
        void activate_quick_hud_action(int index);
        bool input_quick_hud(unsigned pressed);
        bool gesture_quick_hud(const reader::controls::Gesture &gesture);
        void draw_quick_hud() const;
        void draw_night_overlay() const;

        struct LibraryView
        {
            std::string filename, query;
            reader::LibraryFilter filter;
            bool search_active;
        };
        std::map<int, LibraryView> library_views_;
        std::map<int, int> focus_memory_;
        bool focus_result_ = true, settings_sidebar_return_ = false;
        int settings_nav_return_ = 0, bookmarks_nav_return_ = 0;
        std::size_t import_selected_ = 0, source_selected_ = 0, catalog_selected_ = 0;
        reader::LibraryFilter import_filter_ = reader::LibraryFilter::All;
        std::string import_query_;
        reader::VitaFonts fonts_;
        mutable std::map<std::tuple<int, unsigned, reader::FontRole, std::string>, std::string> fit_cache_;
        mutable std::map<std::tuple<int, unsigned, reader::FontRole, bool, std::string>, std::vector<reader::Line>> wrap_cache_;
        std::unique_ptr<vita2d_texture, TextureDeleter> logo_;
        std::vector<CoverTexture> covers_;
        reader::LibraryItem online_detail_item_;
        std::vector<BookmarkPreview> bookmark_previews_;
        mutable std::vector<BookmarkRow> bookmark_indices_;
        mutable bool bookmarks_dirty_ = true;
        bool library_order_dirty_ = true, ordered_importing_ = false;
        reader::LibrarySort ordered_sort_ = reader::LibrarySort::Title;
        reader::LibraryFilter ordered_filter_ = reader::LibraryFilter::All;
        std::string ordered_query_;
        std::string ordered_shelf_;
        int nav_selected_ = 0, nav_active_ = 0, about_selected_ = 0;
        bool sidebar_focus_ = true, pending_bookmark_ = false;
        reader::BookmarkPosition pending_bookmark_position_;
        std::size_t bookmark_selected_ = 0;
        KeyboardPurpose ime_purpose_ = KeyboardPurpose::OnlineSearch;
        reader::BookSearch book_search_;
        std::size_t search_selected_ = 0;
        bool library_search_active_ = false, add_book_menu_ = false;
        int library_scroll_ = 0, library_scroll_drawn_ = 0, library_scroll_from_ = 0, library_drag_origin_ = 0;
        std::uint64_t library_scroll_started_ = 0;
        mutable std::uint64_t list_marquee_started_ = 0;
        mutable std::string list_marquee_key_;
        bool library_scrolling_down_ = true, library_dragging_ = false;
        std::string library_query_;
        Screen settings_return_ = Screen::Home, bookmarks_return_ = Screen::Home;
        bool interface_layer_ = false;
        bool redraw_ = true;
        static constexpr std::uint64_t page_turn_duration = 180000;
        static constexpr std::uint64_t scroll_duration = 160000, bars_duration = 240000;
        std::uint64_t scroll_until_ = 0, bars_until_ = 0, page_turn_span_ = page_turn_duration;
        float scroll_from_ = 0, page_turn_from_ = 1, page_turn_to_ = 0, curl_touch_y_ = 0.5f;
        int drag_axis_ = 0;
        std::size_t drag_origin_top_ = 0;
        float drag_progress_ = 0, drag_scroll_ = 0;
        bool reuse_turn_capture_ = false;
        bool page_drag_settle_ = false;
        std::uint64_t page_turn_until_ = 0;
        bool page_turn_forward_ = true;
        std::unique_ptr<vita2d_texture, TextureDeleter> turn_page_;
        std::unique_ptr<vita2d_texture, TextureDeleter> turn_page_in_;
        std::unique_ptr<vita2d_texture, TextureDeleter> portrait_top_;
        std::unique_ptr<vita2d_texture, TextureDeleter> portrait_bottom_;
        int turn_page_w_ = 0, turn_page_h_ = 0;
        bool turn_page_in_dirty_ = false;
        mutable int draw_y_offset_ = 0;
        bool motion_sampling_ = false;
        int motion_portrait_orient_ = 0;
        std::uint64_t motion_next_poll_ = 0;
        bool auto_scroll_active_ = false, auto_scroll_paused_ = false;
        float auto_scroll_offset_px_ = 0.0f;
        std::uint64_t auto_scroll_last_us_ = 0, auto_scroll_save_us_ = 0;
        std::uint64_t auto_scroll_turn_accum_us_ = 0, auto_scroll_pill_until_ = 0;
        reader::AnnotationStore annotations_;
        bool selecting_passage_ = false, selection_adjust_start_ = false, selection_word_mode_ = true;
        std::size_t selection_begin_ = 0, selection_end_ = 0, selection_tap_offset_ = 0;
        int selection_color_ = 0;
        std::uint64_t active_annotation_id_ = 0, pending_delete_annotation_id_ = 0;
        bool word_lookup_mode_ = false;
        std::size_t word_lookup_begin_ = 0, word_lookup_end_ = 0;
        bool dict_open_ = false, dict_lookup_pending_ = false, dict_dock_top_ = false;
        std::size_t dict_anchor_begin_ = 0, dict_anchor_end_ = 0;
        std::string dict_query_, dict_error_;
        reader::dictionary::Entry dict_entry_;
        std::size_t dict_scroll_ = 0;
        reader::dictionary::Store dictionary_{dicts_directory};
        int bookmarks_tab_ = 0;
        std::size_t highlight_selected_ = 0;
        mutable std::vector<GlobalHighlightRow> global_highlights_;
        mutable bool highlights_dirty_ = true;
        std::string pressed_action_;
        std::uint64_t pressed_until_ = 0;
        std::size_t description_row_ = 0;
        bool immersive_ = true, library_initialized_ = false;
        std::vector<Action> menu_;
        struct MenuParent
        {
            std::vector<Action> actions;
            std::string title;
            std::size_t selected;
            bool add_book;
        };
        std::vector<MenuParent> menu_parents_;
        std::string menu_title_, notice_;
        std::size_t menu_selected_ = 0;
        std::uint64_t notice_until_ = 0;
        bool retry_available_ = false, retry_in_place_ = false, retry_bookmark_ = false, online_started_ = false;
        reader::online::Request retry_request_;
        std::vector<bool> offline_chapters_;
        std::size_t offline_count_ = 0, online_saved_chapter_ = 0, download_completed_ = 0, download_total_ = 0;
        reader::speech::Player speech_{reader::speech::platform_audio};
        reader::sound::Engine sound_{reader::sound::platform_sink};
        std::uint64_t last_focus_sound_ = 0;
        std::vector<reader::online::SourceIssue> source_issues_;
        reader::speech::State speech_seen_ = reader::speech::State::Idle;
        std::size_t speech_offset_ = 0;
        std::size_t speech_active_begin_ = 0, speech_active_end_ = 0;
        std::uint64_t speech_deadline_ = 0;
        std::vector<reader::speech::VoiceInfo> speech_voices_;
        reader::online::Service online_{"app0:", books_directory + "/Online"};
        reader::wifi::Server wifi_server_;
        reader::wifi::Status wifi_status_;
        std::vector<reader::wifi::UploadedBook> wifi_uploads_;
        bool update_download_ready_ = false;
        std::string pending_update_tag_, pending_update_url_, pending_update_path_;
        std::uint64_t pending_update_size_ = 0;
        reader::ShelfStore shelves_;
        std::string active_shelf_, renaming_shelf_, pending_delete_shelf_, shelf_book_target_;
        bool new_shelf_for_book_ = false;
        std::vector<std::string> ignored_books_;
        reader::online::Result online_catalog_;
        reader::online::Novel online_novel_;
        std::string online_source_, online_manifest_, online_browse_url_, online_query_;
        std::size_t online_selected_ = 0, pending_offset_ = 0;
        bool online_busy_ = false, removal_busy_ = false, online_read_in_place_ = false, pending_end_ = false, ime_active_ = false, online_from_library_ = false;
        SceWChar16 ime_input_[257]{}, ime_initial_[257]{};
        reader::Settings settings_;
        reader::Settings previous_settings_;
        reader::Book book_;
        reader::Publication publication_;
        reader::Progress progress_;
        std::vector<reader::LibraryItem> entries_;
        std::vector<reader::LibraryItem> collection_entries_;
        bool collection_suspended_ = false, collection_dirty_ = false;
        bool library_preferences_pending_ = false;
        reader::Progress persisted_progress_;
        std::string persisted_filename_;
        std::vector<std::string> library_books_;
        bool importing_ = false, library_writable_ = true;
        std::vector<std::size_t> order_;
        reader::LibrarySort sort_ = reader::LibrarySort::Title;
        reader::LibraryFilter filter_ = reader::LibraryFilter::All;
        vita2d_texture *image_ = nullptr;
        std::string cover_key_;
        float zoom_ = 1, pan_x_ = 0, pan_y_ = 0;
        bool inspecting_ = false;
        std::uint64_t inspection_hint_until_ = 0;
        std::size_t illustration_selected_ = 0;
        std::vector<reader::LayoutBlock> lines_;
        std::vector<std::size_t> pages_;
        std::vector<std::size_t> page_units_;
        std::vector<InlineTexture> inline_images_;
        std::string active_filename_, message_;
        mutable std::string feedback_message_;
        mutable std::size_t feedback_page_ = 0;
        std::string current_folder_;
        std::string last_import_folder_;
        std::string relink_filename_;
        FileBrowser browser_{books_directory, library_path};
        std::map<std::string, reader::LibraryItem> import_marks_;
        bool browser_loading_ = false, browser_import_busy_ = false;
        std::size_t browser_progress_ = 0;
        std::size_t browser_first_ = 0;
        std::string browser_error_;
        std::size_t folder_revision_ = 0;
        std::size_t selected_ = 0, top_ = 0;
        std::size_t chapter_ = 0, contents_selected_ = 0;
        bool contents_sections_ = false;
        std::vector<std::pair<std::size_t, std::size_t>> link_returns_;
        bool contents_from_details_ = false;
        struct StatusSnapshot
        {
            bool has_time = false, charging = false;
            std::uint16_t hour = 0, minute = 0;
            int battery_percent = -1;
            int wifi_state = -1;
        };
        int setting_tab_ = 0, setting_row_ = 0, setting_first_ = 0;
        bool settings_reflow_pending_ = false;
        static constexpr std::uint64_t focus_anim_duration = 110000;
        mutable float focus_x_ = 0, focus_y_ = 0, focus_w_ = 0, focus_h_ = 0;
        mutable float focus_from_x_ = 0, focus_from_y_ = 0, focus_from_w_ = 0, focus_from_h_ = 0;
        mutable float focus_to_x_ = 0, focus_to_y_ = 0, focus_to_w_ = 0, focus_to_h_ = 0;
        mutable std::uint64_t focus_anim_until_ = 0;
        mutable int focus_anim_key_ = -1;
        mutable int focus_anim_id_ = -1;
        bool system_circle_confirm_ = false, system_time_24h_ = true;
        StatusSnapshot status_;
        bool status_polled_ = false;
        std::uint64_t status_next_poll_ = 0;
        std::uint64_t keep_awake_next_tick_ = 0;
        bool power_resumed_ = false;
        bool quick_hud_open_ = false;
        int quick_hud_row_ = 0, quick_hud_action_ = 0, quick_hud_drag_row_ = -1;
        bool quick_hud_settings_dirty_ = false, quick_hud_scrubbed_ = false;
        std::size_t quick_hud_origin_chapter_ = 0, quick_hud_origin_top_ = 0;
        Screen screen_ = Screen::Home;
        std::uint64_t input_started_ = 0;
        std::uint64_t library_assets_revision_ = 0;
        LibraryAssets library_assets_;
        ReaderLoader reader_loader_;
        bool reader_busy_ = false, reader_cancel_requested_ = false;
        std::uint64_t reader_load_started_ = 0;
        ReaderTaskKind reader_task_kind_ = ReaderTaskKind::OpenBook;
        static constexpr std::uint64_t spinner_grace_us = 60000;
        reader::ReadingStats stats_;
        bool stats_dirty_ = false;
        std::uint64_t reading_session_tick_ = 0;
        std::uint64_t reading_last_activity_ = 0;
        std::uint64_t reading_accum_us_ = 0;
        std::map<std::string, std::string> thumbnail_generation_;
#ifdef NOVELREADER_PROFILE
        std::uint64_t startup_started_ = 0, library_started_ = 0;
        bool library_first_presented_ = false;
#endif
        reader::perf::ReaderLoad pending_reader_load_;
        Screen image_return_ = Screen::Illustrations;
    };
} // namespace novelreader
