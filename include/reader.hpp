#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace reader
{

    constexpr std::size_t max_book_bytes = 8 * 1024 * 1024;
    constexpr std::size_t max_chapters = 4096;
    constexpr std::size_t max_chapter_bytes = 2 * 1024 * 1024;
    constexpr std::size_t max_image_bytes = 8 * 1024 * 1024;

    enum TextStyle : unsigned
    {
        Plain = 0,
        Emphasis = 1,
        Strong = 2,
        Heading = 4
    };
    struct StyleSpan
    {
        std::size_t begin, end;
        unsigned style;
    };
    struct Illustration
    {
        std::size_t offset;
        std::string label, path;
        std::size_t end = 0;            // End of the compatibility marker in normalized text.
        unsigned width = 0, height = 0; // Probed once per chapter; zero means unavailable.
        std::string error = {};
    };
    struct DocumentTarget
    {
        std::string path, fragment;
    };
    struct InternalLink
    {
        std::size_t begin, end;
        DocumentTarget target;
    };
    struct ContentsEntry
    {
        std::string title;
        DocumentTarget target;
        unsigned depth;
    };

    struct Book
    {
        std::string title;
        std::string text; // Normalized UTF-8; positions always refer to these bytes.
        std::vector<StyleSpan> styles;
        std::vector<Illustration> illustrations;
        std::map<std::string, std::size_t> anchors = {};
        std::vector<InternalLink> links = {};
    };

    struct Chapter
    {
        std::string title, path;
        std::size_t begin = 0, end = 0; // Non-zero end denotes a byte slice of Publication::txt_content.
        bool heading_first_line = false;
    };
    struct EpubDirectory;
    struct Publication
    {
        std::string title, author, path;
        bool epub = false;
        std::vector<Chapter> chapters; // OPF spine order (or detected TXT chapters); chapter contents load on demand.
        std::string cover_path;
        bool online = false;
        std::size_t new_chapters = 0;
        std::vector<ContentsEntry> contents = {};
        std::shared_ptr<const EpubDirectory> epub_directory;
        std::shared_ptr<const std::string> txt_content;
    };

    struct Line
    {
        std::size_t offset;
        std::string text;
        int indent = 0;
        bool justify = false;
        bool paragraph_end = false;
    };

    constexpr std::size_t no_illustration = static_cast<std::size_t>(-1);
    struct LayoutBlock
    {
        std::size_t offset;
        std::string text;
        int height;
        std::size_t illustration = no_illustration;
        int image_width = 0, image_height = 0;
        bool standalone = false;
        int indent = 0;
        bool justify = false;
    };
    struct LayoutOptions
    {
        bool justify = false;
        int first_line_indent = 0;  // Horizontal pixels for first line of eligible paragraphs.
        int paragraph_spacing = 1;  // 0 = Tight, 1 = Normal, 2 = Relaxed.
    };
    struct ChapterLayout
    {
        std::vector<LayoutBlock> blocks;
        std::vector<std::size_t> pages;
    };

    enum class PageEffect
    {
        PageCurl = 0,
        SlideAndFade = 1,
        None = 2
    };
    enum class StatusBarMode
    {
        Standard = 0, // Top bar + Reader chrome; hidden in immersive mode.
        Always = 1,   // Also shown as a subtle pill in immersive mode.
        Off = 2       // Hidden everywhere.
    };
    enum class StatusBarPosition
    {
        TopRight = 0,
        TopLeft = 1,
        BottomLeft = 2,
        BottomRight = 3,
        BottomSplit = 4 // Bottom-left battery/Wi-Fi, bottom-center chapter %, bottom-right clock.
    };
    constexpr int status_bar_position_count = 5;
    enum class ConfirmButtonMode
    {
        Auto = 0,   // Follow SCE_SYSTEM_PARAM_ID_ENTER_BUTTON.
        Cross = 1,  // Force Cross = Confirm, Circle = Cancel.
        Circle = 2  // Force Circle = Confirm, Cross = Cancel.
    };
    enum class RearTouchMode
    {
        Off = 0,       // Disabled by default; back touch port inactive.
        PageTurns = 1, // Right zone = next page, left zone = previous page.
        Reversed = 2   // Left zone = next page, right zone = previous page.
    };
    enum class LibraryViewMode
    {
        Grid = 0,
        List = 1
    };
    enum class LibraryGridSize
    {
        Large = 0,   // 3 columns
        Normal = 1,  // 4 columns (default)
        Compact = 2  // 5 columns
    };
    enum class UiTheme
    {
        MidnightViolet = 0, // Signature flat dark violet (default)
        TrueOled = 1,       // Pure #000000 OLED black with crisp hairlines
        SlateIndigo = 2,    // Cool midnight slate-navy with sky-blue accent
        WarmSepia = 3,      // Cozy dark espresso-umber with warm amber accent
        Graphite = 4,       // Classic neutral dark grey with cool silver-blue accent
        ForestSage = 5      // Calm deep pine-charcoal with soft sage-mint accent
    };
    constexpr int ui_theme_count = 6;
    constexpr int page_theme_count = 5;
    constexpr int night_dimmer_max = 5;      // 0 = Off, 1..5 = 15%..75% darkness.
    constexpr int blue_light_warmth_max = 3; // 0 = Off, 1 = Warm, 2 = Amber, 3 = Deep.
    constexpr int reading_font_custom = 3;   // 0 = Literata, 1 = Atkinson, 2 = Vita system, 3 = Custom.
    constexpr int default_reading_wpm = 230;

    enum class ReadingLayout
    {
        SinglePage = 0,       // Classic landscape single-column (960x544, default)
        TwoColumnBook = 1,    // Landscape two-column open-book spread with 3D book background
        PortraitCCW = 2,      // Locked 90° CCW vertical reading (D-pad at bottom)
        PortraitCW = 3,       // Locked 90° CW vertical reading (D-pad at top)
        FollowOrientation = 4 // Auto-follows Vita physical orientation (Landscape / Portrait CCW / Portrait CW)
    };
    constexpr int reading_layout_count = 5;
    inline bool is_portrait_layout(ReadingLayout layout)
    {
        return layout == ReadingLayout::PortraitCCW || layout == ReadingLayout::PortraitCW;
    }

    enum class HighlightColor
    {
        Yellow = 0,
        Green = 1,
        Blue = 2,
        Pink = 3
    };
    constexpr int highlight_color_count = 4;

    enum class SelectAction
    {
        WordSelection = 0,
        DictionaryLookup = 1,
        JumpToBookmark = 2
    };
    constexpr int select_action_count = 3;
    constexpr int auto_scroll_speed_min = 1;
    constexpr int auto_scroll_speed_max = 10;
    constexpr int speech_pitch_min = -2;
    constexpr int speech_pitch_max = 2;

    struct Settings
    {
        int font = 1;    // Small, medium, large.
        int spacing = 1; // Compact, normal, relaxed.
        int theme = 0;   // Night, paper, sepia, OLED, OLED night.
        int library_sort = 0;
        int library_filter = 0;
        int reading_font = 0;  // Literata, Atkinson Hyperlegible Next, Vita system, Custom.
        int immersive = 0;     // Show the reading chrome by default; immersive remains optional.
        int speech_rate = 175; // Offline narration, words per minute (100–350).
        int page_effect = static_cast<int>(PageEffect::PageCurl);
        int font_half_step = 0; // Adds two pixels between the legacy 22/26/30 px sizes.
        int margin = 1;         // Narrow, normal, wide.
        bool speech_auto_advance = false;
        int status_bar = static_cast<int>(StatusBarMode::Standard);
        int confirm_button = static_cast<int>(ConfirmButtonMode::Auto);
        int rear_touch = static_cast<int>(RearTouchMode::Off);
        int night_dimmer = 0;
        int blue_light_warmth = 0;
        int text_align = 0;        // 0 = Left, 1 = Justified.
        int paragraph_indent = 0;  // 0 = Off, 1 = Small, 2 = Medium.
        int paragraph_spacing = 1; // 0 = Tight, 1 = Normal, 2 = Relaxed.
        std::string custom_font = {};
        bool auto_scan_books = true;
        std::string library_shelf = {};
        int library_view = static_cast<int>(LibraryViewMode::Grid);
        int library_grid_size = static_cast<int>(LibraryGridSize::Normal);
        bool library_show_titles = true;
        int ui_theme = static_cast<int>(UiTheme::MidnightViolet);
        int status_bar_position = static_cast<int>(StatusBarPosition::TopRight);
        int reading_layout = static_cast<int>(ReadingLayout::SinglePage);
        int auto_scroll_speed = 4;
        bool auto_scroll_auto_advance = true;
        int highlight_default_color = static_cast<int>(HighlightColor::Yellow);
        bool ui_sounds = true;
        bool tts_enabled = true;
        std::string speech_voice = {}; // Empty = built-in SLT; otherwise .flitevox filename.
        int speech_pitch = 0;          // -2..+2 pitch offset.
        bool dictionary_online = true; // Allow online Free Dictionary API fallback.
        int select_action = static_cast<int>(SelectAction::WordSelection);
        bool show_welcome_guide = true; // Show built-in welcome.txt guide in Library.
    };

    struct BookmarkPosition
    {
        std::size_t chapter = 0, offset = 0;
        std::string chapter_id;

        bool operator==(const BookmarkPosition &other) const
        {
            return chapter == other.chapter && offset == other.offset && chapter_id == other.chapter_id;
        }
    };
    constexpr std::size_t max_bookmarks = 128;

    struct Progress
    {
        std::size_t offset = 0;
        bool has_bookmark = false;
        std::size_t bookmark = 0;
        std::size_t chapter = 0;
        std::size_t bookmark_chapter = 0;
        int percent = -1;                              // Unknown for legacy saves; EPUB estimate weights chapters equally.
        std::uint64_t last_read = 0;                   // Unix time, updated by the frontend on reading actions.
        std::string chapter_id = {}, bookmark_id = {}; // Stable paths for downloaded chapters.
        std::vector<BookmarkPosition> other_bookmarks = {};

        std::size_t bookmark_count() const { return has_bookmark ? 1 + other_bookmarks.size() : 0; }
        BookmarkPosition bookmark_at(std::size_t index) const;
        bool add_bookmark(const BookmarkPosition &position);
        void remove_bookmark(std::size_t index);
    };

    enum class LibrarySort
    {
        Title,
        Recent,
        Progress
    };
    enum class LibraryFilter
    {
        All,
        Reading,
        Finished
    };
    struct LibraryItem
    {
        std::string filename, title, path, author, cover_path, error; // filename is the library-relative save identity.
        std::size_t chapters = 1;
        Progress progress;
        bool guide = false;
        bool directory = false;
        bool missing = false;
        bool online = false;
        std::size_t new_chapters = 0;
        std::size_t unread_chapters = 0;
    };
    constexpr std::size_t max_shelves = 32;
    constexpr std::size_t max_shelf_name_bytes = 32;
    struct ShelfStore
    {
        std::vector<std::string> shelves;
        std::map<std::string, std::vector<std::string>> assignments;
    };
    bool allowed_storage_root(const std::string &path);
    bool is_storage_root_path(const std::string &path);
    bool valid_library_component(const std::string &name);
    bool load_library(const std::string &path, std::vector<std::string> &books);
    bool save_library(const std::string &path, const std::vector<std::string> &books);
    bool load_ignored_books(const std::string &path, std::vector<std::string> &books);
    bool save_ignored_books(const std::string &path, const std::vector<std::string> &books);
    std::string normalize_shelf_name(const std::string &name);
    bool valid_shelf_name(const std::string &name);
    bool load_shelves(const std::string &path, ShelfStore &store);
    bool save_shelves(const std::string &path, const ShelfStore &store);
    bool add_shelf(ShelfStore &store, const std::string &name);
    bool rename_shelf(ShelfStore &store, const std::string &old_name, const std::string &new_name);
    bool delete_shelf(ShelfStore &store, const std::string &name);
    bool toggle_book_shelf(ShelfStore &store, const std::string &book_id, const std::string &shelf);
    bool book_in_shelf(const ShelfStore &store, const std::string &book_id, const std::string &shelf);
    std::vector<std::string> book_shelves(const ShelfStore &store, const std::string &book_id);
    void remove_book_shelves(ShelfStore &store, const std::string &book_id);
    void rename_book_shelves(ShelfStore &store, const std::string &old_id, const std::string &new_id);
    std::string child_library_folder(const std::string &folder, const std::string &name);
    std::string parent_library_folder(const std::string &folder);
    std::vector<std::size_t> library_order(const std::vector<LibraryItem> &items, LibrarySort sort, LibraryFilter filter,
                                           const ShelfStore *shelves = nullptr, const std::string &active_shelf = {});
    bool reading_started(const Progress &progress);
    int reading_percent(std::size_t chapter, std::size_t chapters, std::size_t offset,
                        std::size_t text_size, bool final_page);
    struct ReadingEstimate
    {
        std::size_t total_units = 0;
        std::size_t remaining_units = 0;
        int minutes_left = 0;
        bool less_than_minute = false;
    };
    // Cumulative reading-unit counts at the start of each page in `pages` (size = pages.size() + 1).
    std::vector<std::size_t> page_reading_units(const std::string &text,
                                                const std::vector<LayoutBlock> &blocks,
                                                const std::vector<std::size_t> &pages);
    ReadingEstimate reading_estimate(const std::vector<std::size_t> &page_units,
                                     std::size_t page_index,
                                     bool final_page,
                                     int words_per_minute = default_reading_wpm);
    std::string format_reading_time(const ReadingEstimate &estimate, bool compact = true);

    enum class ImageFormat
    {
        Png,
        Jpeg
    };
    struct ImageInfo
    {
        ImageFormat format = ImageFormat::Png;
        unsigned width = 0, height = 0;
    };
    // Validates headers/dimensions before decoding; the image decoder still validates the full stream.
    bool inspect_image(const std::string &bytes, ImageInfo &image, std::string &error);
    bool load_epub_image(const std::string &archive_path, const std::string &image_path,
                         std::string &bytes, std::string &error);
    bool load_epub_image(const Publication &publication, const std::string &image_path,
                         std::string &bytes, std::string &error);

    using Measure = std::function<int(const std::string &)>;
    // Measures [begin, end) within a line. first is true for its first width probe.
    using LineMeasure = std::function<int(const std::string &, std::size_t begin, std::size_t end, bool first)>;

    struct LayoutCanceled
    {
    };

    namespace perf { struct LayoutWork; }
    ChapterLayout layout_book(const Book &book, int width, int page_height, int line_height, const Measure &measure,
                              perf::LayoutWork *work = nullptr, const LayoutOptions &options = {},
                              const std::atomic<bool> *cancel = nullptr);
    ChapterLayout layout_book(const Book &book, int width, int page_height, int line_height, const LineMeasure &measure,
                              perf::LayoutWork *work = nullptr, const LayoutOptions &options = {},
                              const std::atomic<bool> *cancel = nullptr);
    std::size_t layout_page_end(const std::vector<LayoutBlock> &blocks, std::size_t start, int page_height);
    std::size_t block_at_offset(const std::vector<LayoutBlock> &blocks, std::size_t offset);
    std::size_t previous_page_start(const std::vector<std::size_t> &pages, std::size_t start);

    bool is_text_book(const std::string &name);
    bool is_epub_book(const std::string &name);
    bool is_online_book(const std::string &name);
    bool is_supported_book(const std::string &name);
    // Absolute Vita paths are retained for external imports; legacy local IDs stay relative.
    bool valid_device_path(const std::string &path);
    std::string library_identity(const std::string &path, const std::string &books_directory);
    std::string library_book_path(const std::string &identity, const std::string &books_directory);
    bool valid_utf8(const std::string &text);
    bool open_publication(const std::string &path, Publication &publication, std::string &error);
    bool load_chapter(const Publication &publication, std::size_t index, Book &chapter, std::string &error,
                      bool probe_illustrations = false);
    std::vector<Chapter> detect_txt_chapters(const std::string &text, const std::string &path);
    bool migrate_txt_progress(const Publication &publication, Progress &progress);
    std::string title_from_filename(const std::string &name);
    bool load_book(const std::string &path, Book &book, std::string &error);
    std::vector<Line> wrap_text(const std::string &text, int width, const Measure &measure,
                                const LayoutOptions &options = {}, const std::vector<StyleSpan> *styles = nullptr,
                                std::size_t base_offset = 0, const std::atomic<bool> *cancel = nullptr);
    std::vector<Line> wrap_text(const std::string &text, int width, const LineMeasure &measure,
                                const LayoutOptions &options = {}, const std::vector<StyleSpan> *styles = nullptr,
                                std::size_t base_offset = 0, const std::atomic<bool> *cancel = nullptr);
    std::size_t line_at_offset(const std::vector<Line> &lines, std::size_t offset);
    std::string progress_path(const std::string &directory, const std::string &filename);
    Progress load_progress(const std::string &path);
    bool save_progress(const std::string &path, const Progress &progress);
    Settings load_settings(const std::string &path);
    bool save_settings(const std::string &path, const Settings &settings);

    constexpr std::size_t max_annotations = 256;
    constexpr std::size_t max_annotation_quote_bytes = 160;
    constexpr std::size_t max_annotation_note_bytes = 512;

    struct Annotation
    {
        std::uint64_t id = 0;
        std::size_t chapter = 0;
        std::string chapter_id;
        std::size_t begin = 0;
        std::size_t end = 0;
        int color = static_cast<int>(HighlightColor::Yellow);
        std::string quote;
        std::string note;
        std::uint64_t created_at = 0;
    };

    struct AnnotationStore
    {
        std::uint64_t next_id = 1;
        std::vector<Annotation> items;

        std::uint64_t add(Annotation entry);
        Annotation *find(std::uint64_t id);
        const Annotation *find(std::uint64_t id) const;
        bool remove(std::uint64_t id);
    };

    std::string annotations_path(const std::string &directory, const std::string &filename);
    AnnotationStore load_annotations(const std::string &path);
    bool save_annotations(const std::string &path, const AnnotationStore &store);
    void restore_annotations(const Publication &publication, AnnotationStore &store);
    std::string extract_excerpt(const std::string &text, std::size_t begin, std::size_t end,
                                std::size_t max_bytes = max_annotation_quote_bytes);
    std::pair<std::size_t, std::size_t> sentence_bounds_at(const std::string &text, std::size_t offset);
    std::size_t step_word_boundary(const std::string &text, std::size_t offset, bool forward);

    struct ReadingStats
    {
        std::uint64_t total_seconds = 0;
        std::uint64_t today_seconds = 0;
        std::uint32_t today_ymd = 0; // Local YYYYMMDD
        std::uint64_t pages_turned = 0;
    };
    ReadingStats load_stats(const std::string &path);
    bool save_stats(const std::string &path, const ReadingStats &stats);
    bool roll_stats_day(ReadingStats &stats, std::uint32_t current_ymd);
    std::string format_duration(std::uint64_t seconds);

} // namespace reader
