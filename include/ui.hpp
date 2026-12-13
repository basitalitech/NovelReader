#pragma once
#include "reader.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>

// Shared display geometry and navigation rules, independent of Vita APIs.
namespace reader
{
    namespace ui
    {
        struct Rect
        {
            int x, y, width, height;
            bool contains(int px, int py) const { return px >= x && px < x + width && py >= y && py < y + height; }
        };
        struct ReadingArea
        {
            int top, height;
        };
        inline ReadingArea reading_area(bool immersive, ReadingLayout layout = ReadingLayout::SinglePage)
        {
            if (is_portrait_layout(layout))
                return immersive ? ReadingArea{28, 900} : ReadingArea{72, 748};
            if (layout == ReadingLayout::TwoColumnBook)
                return immersive ? ReadingArea{34, 466} : ReadingArea{72, 336};
            return immersive ? ReadingArea{24, 476} : ReadingArea{76, 340};
        }
        struct BookSpreadGeometry
        {
            Rect book;
            Rect left_page;
            Rect right_page;
            Rect left_text;
            Rect right_text;
            int spine_x;
        };
        inline BookSpreadGeometry book_spread_geometry(bool immersive, int margin)
        {
            const auto area = reading_area(immersive, ReadingLayout::TwoColumnBook);
            const int m = std::max(0, std::min(2, margin));
            const int book_x = 24, book_w = 912;
            const int book_top = immersive ? 14 : 52;
            const int book_bottom = immersive ? 530 : 418;
            const int book_h = book_bottom - book_top;
            const int spine_x = 480;
            const int outer_pad = 22 + m * 8;
            const int inner_pad = 26 + m * 6;
            const int col_w = (spine_x - inner_pad) - (book_x + outer_pad);
            BookSpreadGeometry g;
            g.book = {book_x, book_top, book_w, book_h};
            g.left_page = {book_x + 8, book_top + 6, spine_x - (book_x + 8), book_h - 12};
            g.right_page = {spine_x, book_top + 6, (book_x + book_w - 8) - spine_x, book_h - 12};
            g.left_text = {book_x + outer_pad, area.top, col_w, area.height};
            g.right_text = {spine_x + inner_pad, area.top, col_w, area.height};
            g.spine_x = spine_x;
            return g;
        }
        constexpr int page_size = 4;
        constexpr int library_top = 144, library_pitch = 80, library_row_height = 76;
        constexpr int list_left = 24, list_right = 936;
        constexpr int toolbar_top = 480, toolbar_height = 64;
        constexpr int image_top = 132, image_height = 332, image_center_y = image_top + image_height / 2;
        constexpr int sidebar_width = 196;
        constexpr int sidebar_count = 5;
        inline Rect home_continue() { return {220, 86, 472, 198}; }
        inline Rect home_stats_card() { return {708, 86, 228, 198}; }
        constexpr int home_shelf_max = 3;
        inline Rect home_shelf_item(int index) { return {220 + index * 160, 322, 152, 156}; }
        inline Rect home_bookmark_card() { return {708, 322, 228, 156}; }
        constexpr int grid_columns = 4, grid_page_size = 4, contents_page_size = 5;
        inline Rect sidebar_item(int index) { return {8, 74 + index * 58, 180, 50}; }
        inline Rect library_action(int index)
        {
            return index == 0 ? Rect{764, 42, 172, 44} : Rect{0, 0, 0, 0};
        }
        inline Rect status_strip() { return {748, 8, 196, 28}; }
        inline Rect reader_progress_strip(bool portrait = false)
        {
            return portrait ? Rect{20, 834, 504, 62} : Rect{32, 418, 896, 62};
        }
        struct TtsMiniPlayer
        {
            static constexpr int button_count = 5; // 0: Prev, 1: Play/Pause, 2: Next, 3: Speed, 4: Stop
            static Rect box(bool portrait, bool immersive, bool bottom_status)
            {
                if (portrait)
                {
                    const int w = 468, h = 44;
                    const int y = immersive ? (bottom_status ? 868 : 904) : 776;
                    return {(544 - w) / 2, y, w, h};
                }
                const int w = 436, h = 42;
                const int y = immersive ? (bottom_status ? 462 : 490) : 368;
                return {(960 - w) / 2, y, w, h};
            }
            static Rect button(int index, bool portrait, bool immersive, bool bottom_status)
            {
                const auto b = box(portrait, immersive, bottom_status);
                const int bh = b.height - 8;
                const int by = b.y + 4;
                if (index == 0) return {b.x + 8, by, 48, bh};
                if (index == 1) return {b.x + 62, by, 54, bh};
                if (index == 2) return {b.x + 122, by, 48, bh};
                if (index == 3) return {b.x + 178, by, b.width - 238, bh};
                if (index == 4) return {b.x + b.width - 54, by, 46, bh};
                return {0, 0, 0, 0};
            }
        };
        struct DictionaryCard
        {
            static constexpr int action_count = 3; // 0: Pronounce, 1: Search word, 2: Close
            static Rect box(bool portrait, bool dock_top = false)
            {
                if (portrait)
                    return dock_top ? Rect{20, 16, 504, 420} : Rect{20, 524, 504, 420};
                return dock_top ? Rect{40, 12, 880, 248} : Rect{40, 284, 880, 248};
            }
            static Rect body(bool portrait, bool dock_top = false)
            {
                const auto b = box(portrait, dock_top);
                return {b.x + 18, b.y + 56, b.width - 36, b.height - 108};
            }
            static Rect action(int index, bool portrait, bool dock_top = false)
            {
                if (index < 0 || index >= action_count)
                    return {0, 0, 0, 0};
                const auto b = box(portrait, dock_top);
                const int gap = 10;
                const int total_w = b.width - 36;
                const int w = (total_w - gap * (action_count - 1)) / action_count;
                return {b.x + 18 + index * (w + gap), b.y + b.height - 44, w, 34};
            }
        };
        struct QuickHud
        {
            static constexpr int row_count = 4;    // 0: Scrubber, 1: Dimmer, 2: Warmth, 3: Actions
            static constexpr int action_count = 5; // 0: TTS, 1: Immersive, 2: Auto-scroll, 3: Highlight, 4: Settings
            static Rect box(bool portrait = false)
            {
                return portrait ? Rect{20, 588, 504, 308} : Rect{48, 248, 864, 236};
            }
            static Rect row(int index, bool portrait = false)
            {
                if (portrait)
                    return {32, 634 + index * 46, 480, index == 3 ? 98 : 42};
                return {64, 294 + index * 44, 832, 40};
            }
            static Rect scrub_track(bool portrait = false)
            {
                return portrait ? Rect{132, 644, 286, 22} : Rect{204, 304, 560, 22};
            }
            static Rect dimmer_track(bool portrait = false)
            {
                return portrait ? Rect{176, 690, 244, 22} : Rect{268, 348, 496, 22};
            }
            static Rect warmth_selector(bool portrait = false)
            {
                return portrait ? Rect{212, 730, 292, 34} : Rect{584, 386, 296, 34};
            }
            static Rect action_pill(int index, bool portrait = false)
            {
                if (portrait)
                {
                    if (index < 3)
                        return {36 + index * 160, 778, 152, 40};
                    return {36 + (index - 3) * 240, 826, 232, 40};
                }
                return {66 + index * 166, 430, 158, 38};
            }
        };
        // One geometry source for popup drawing, focus and touch. Eleven compact rows
        // fit even the Reader's complete action list without covering the whole screen.
        struct Popup
        {
            static constexpr int capacity = 11, pitch = 36;
            Rect box;
            int first, visible;
            Popup(int count, int selected = 0, int width = 344, int canvas_w = 960, int canvas_h = 544)
                : box{canvas_w - 24 - std::min(width, canvas_w - 48),
                      (canvas_h - 60) - (44 + std::min(count, int(capacity)) * pitch),
                      std::min(width, canvas_w - 48),
                      44 + std::min(count, int(capacity)) * pitch},
                  first(std::max(0, selected - capacity + 1)), visible(std::min(count, int(capacity))) {}
            Rect row(int index) const { return {box.x + 10, box.y + 36 + (index - first) * pitch, box.width - 20, pitch - 2}; }
            Rect back() const { return {box.x + 8, box.y + 2, 32, 32}; }
        };
        constexpr int grid_top = 104, grid_bottom = 482, grid_height = 300, grid_cover_height = 208, grid_pitch = 316;
        inline Rect grid_book(int index, int scroll = 0)
        {
            return {220 + index % grid_columns * 183, grid_top + index / grid_columns * grid_pitch - scroll, 167, grid_height};
        }
        struct LibraryLayout
        {
            bool list = false;
            int columns = grid_columns;
            int item_width = 167;
            int item_height = grid_height;
            int cover_height = grid_cover_height;
            int step_x = 183;
            int pitch_y = grid_pitch;
            bool show_titles = true;
            int title_pixels = 22;
            int title_offset_y = 232;
            int title_line_pitch = 24;
            int meta_offset_y = 288;
            float meta_scale = 0.80f;

            Rect item_rect(int index, int scroll = 0) const
            {
                return {220 + (index % columns) * step_x,
                        grid_top + (index / columns) * pitch_y - scroll,
                        item_width, item_height};
            }
            int content_height(std::size_t count) const
            {
                if (!count)
                    return 0;
                const auto rows = (count + static_cast<std::size_t>(columns) - 1) / static_cast<std::size_t>(columns);
                return static_cast<int>(rows - 1) * pitch_y + item_height;
            }
            int max_scroll(std::size_t count, int viewport = grid_bottom - grid_top) const
            {
                return std::max(0, content_height(count) - viewport);
            }
            std::size_t first_visible(int scroll) const
            {
                const int clamped = std::max(0, scroll);
                const int row = (clamped + pitch_y - item_height) / pitch_y;
                return static_cast<std::size_t>(std::max(0, row)) * static_cast<std::size_t>(columns);
            }
            std::size_t end_visible(std::size_t count, int scroll, int viewport = grid_bottom - grid_top) const
            {
                const int clamped = std::max(0, scroll);
                const int rows = (clamped + viewport + pitch_y - 1) / pitch_y;
                return std::min(count, static_cast<std::size_t>(std::max(0, rows)) * static_cast<std::size_t>(columns));
            }
        };
        inline LibraryLayout library_layout(LibraryViewMode view, LibraryGridSize grid_size, bool show_titles)
        {
            LibraryLayout layout;
            if (view == LibraryViewMode::List)
            {
                layout.list = true;
                layout.columns = 1;
                layout.item_width = 716;
                layout.item_height = 84;
                layout.cover_height = 70;
                layout.step_x = 716;
                layout.pitch_y = 96;
                layout.show_titles = true;
                return layout;
            }
            layout.show_titles = show_titles;
            if (grid_size == LibraryGridSize::Large)
            {
                layout.columns = 3;
                layout.item_width = 228;
                layout.step_x = 244;
                if (show_titles)
                {
                    layout.cover_height = 264;
                    layout.item_height = 364;
                    layout.pitch_y = 380;
                    layout.title_pixels = 22;
                    layout.title_offset_y = 288;
                    layout.title_line_pitch = 24;
                    layout.meta_offset_y = 342;
                    layout.meta_scale = 0.80f;
                }
                else
                {
                    layout.cover_height = 300;
                    layout.item_height = 300;
                    layout.pitch_y = 316;
                }
            }
            else if (grid_size == LibraryGridSize::Compact)
            {
                layout.columns = 5;
                layout.item_width = 136;
                layout.step_x = 145;
                if (show_titles)
                {
                    layout.cover_height = 176;
                    layout.item_height = 250;
                    layout.pitch_y = 262;
                    layout.title_pixels = 18;
                    layout.title_offset_y = 196;
                    layout.title_line_pitch = 20;
                    layout.meta_offset_y = 238;
                    layout.meta_scale = 0.68f;
                }
                else
                {
                    layout.cover_height = 180;
                    layout.item_height = 180;
                    layout.pitch_y = 192;
                }
            }
            else
            {
                layout.columns = 4;
                layout.item_width = 167;
                layout.step_x = 183;
                if (show_titles)
                {
                    layout.cover_height = grid_cover_height;
                    layout.item_height = grid_height;
                    layout.pitch_y = grid_pitch;
                    layout.title_pixels = 22;
                    layout.title_offset_y = 232;
                    layout.title_line_pitch = 24;
                    layout.meta_offset_y = 288;
                    layout.meta_scale = 0.80f;
                }
                else
                {
                    layout.cover_height = 224;
                    layout.item_height = 224;
                    layout.pitch_y = 238;
                }
            }
            return layout;
        }
        inline int library_hit(const LibraryLayout &layout, int x, int y, int count, int scroll = 0)
        {
            if (y < grid_top || y >= grid_bottom || count <= 0)
                return -1;
            const auto first = layout.first_visible(scroll);
            const auto end = layout.end_visible(static_cast<std::size_t>(count), scroll);
            for (auto i = first; i < end; ++i)
            {
                auto box = layout.item_rect(static_cast<int>(i), scroll);
                const int bottom = std::min(box.y + box.height, grid_bottom);
                box.y = std::max(box.y, grid_top);
                box.height = bottom - box.y;
                if (box.height > 0 && box.contains(x, y))
                    return static_cast<int>(i);
            }
            return -1;
        }
        inline int marquee_offset(int overflow, std::uint64_t elapsed_us)
        {
            if (overflow <= 0)
                return 0;
            constexpr std::uint64_t pause_us = 1000000;
            constexpr std::uint64_t px_per_sec = 48;
            const std::uint64_t scroll_us = std::max<std::uint64_t>(1, static_cast<std::uint64_t>(overflow) * 1000000 / px_per_sec);
            const std::uint64_t cycle = pause_us + scroll_us + pause_us;
            const std::uint64_t t = elapsed_us % cycle;
            if (t <= pause_us)
                return 0;
            if (t >= pause_us + scroll_us)
                return overflow;
            return static_cast<int>((t - pause_us) * static_cast<std::uint64_t>(overflow) / scroll_us);
        }
        enum class SettingsTab
        {
            Reading = 0,
            Display = 1,
            Library = 2,
            System = 3
        };
        constexpr int settings_tab_count = 4;
        constexpr int settings_count = 29; // 0..24 + 25 TTS enabled + 26 TTS voice + 27 TTS pitch + 28 Online dictionary
        constexpr int settings_visible = 5;
        constexpr int settings_pitch = 62;
        inline Rect settings_tab_rect(int tab) { return {224 + tab * 100, 65, 96, 30}; }
        inline std::vector<int> settings_tab_items(SettingsTab tab)
        {
            switch (tab)
            {
            case SettingsTab::Reading:
                return {0, 1, 2, 5, 11, 12, 13, 20, 21, 22};
            case SettingsTab::Display:
                return {18, 3, 4, 9, 10, 23};
            case SettingsTab::Library:
                return {15, 16, 17, 14};
            case SettingsTab::System:
                return {6, 19, 7, 8, 24, 25, 26, 27, 28};
            }
            return {0, 1, 2, 5, 11, 12, 13, 20, 21, 22};
        }
        inline int settings_tab_of(int setting_id)
        {
            for (int t = 0; t < settings_tab_count; ++t)
            {
                const auto items = settings_tab_items(static_cast<SettingsTab>(t));
                for (int id : items)
                    if (id == setting_id)
                        return t;
            }
            return 0;
        }
        inline int settings_slot_in_tab(int setting_id)
        {
            const auto items = settings_tab_items(static_cast<SettingsTab>(settings_tab_of(setting_id)));
            for (std::size_t i = 0; i < items.size(); ++i)
                if (items[i] == setting_id)
                    return static_cast<int>(i);
            return 0;
        }
        inline Rect settings_row(int slot, int first = 0) { return {224, 112 + (slot - first) * settings_pitch, 400, settings_pitch - 4}; }
        inline Rect settings_slider(int slot, int first = 0) { return {238, settings_row(slot, first).y + 30, 276, 26}; }
        inline Rect settings_toggle(int slot, int first = 0) { return {568, settings_row(slot, first).y + 17, 44, 24}; }
        inline Rect settings_preview_box() { return {644, 106, 292, 324}; }
        inline Rect toast_rect(int text_width)
        {
            const int w = std::max(220, std::min(640, text_width + 64));
            return {480 - w / 2, 444, w, 38};
        }
        inline Rect bookmarks_tab_rect(int tab) { return {224 + tab * 176, 56, 170, 30}; }
        inline Rect bookmark_row(int index) { return {220, 100 + index * 104, 716, 94}; }
        inline Rect about_action(int index)
        {
            return index == 0 ? Rect{254, 386, 256, 48}
                 : index == 1 ? Rect{526, 386, 180, 48}
                              : Rect{722, 386, 180, 48};
        }
        inline Rect contents_row(int index) { return {288, 136 + index * 64, 648, 56}; }
        inline Rect details_cover() { return {24, 72, 240, 380}; }
        inline Rect details_primary(bool online) { return {288, online ? 352 : 396, 248, 56}; }
        inline Rect details_secondary(bool online) { return {552, online ? 352 : 396, 148, 56}; }
        inline Rect details_utility(int index) { return {288 + index * 212, 416, 200, 56}; }
        inline int grid_hit(int x, int y, int count)
        {
            for (int i = 0; i < count && i < grid_page_size; ++i)
                if (grid_book(i).contains(x, y))
                    return i;
            return -1;
        }
        inline Rect toolbar_button(int index, int count)
        {
            if (count <= 0 || index < 0 || index >= count)
                return {0, 0, 0, 0};
            const int left = 24 + 912 * index / count, right = 24 + 912 * (index + 1) / count;
            return {left + 4, toolbar_top + 4, right - left - 8, 56};
        }
        // Cluster primary actions on the left; reserve the far right for Options.
        inline Rect action_toolbar_button(int index, int count)
        {
            if (count < 2 || index < 0 || index >= count)
                return {0, 0, 0, 0};
            if (index == count - 1)
                return {776, toolbar_top + 4, 156, 56};
            const int pitch = (752 / (count - 1) < 160) ? 752 / (count - 1) : 160;
            return {28 + index * pitch, toolbar_top + 4, pitch - 8, 56};
        }
        enum class Direction
        {
            Left,
            Right,
            Up,
            Down
        };
        struct FocusTarget
        {
            int id;
            Rect box;
            bool enabled = true;
        };
        // Build a deterministic directional graph from the same rectangles used for
        // drawing and touch. Prefer controls in the same row/column; never wrap.
        inline int focus_neighbor(const std::vector<FocusTarget> &targets, int id, Direction direction)
        {
            const FocusTarget *current = nullptr;
            for (const auto &target : targets)
                if (target.id == id && target.enabled)
                    current = &target;
            if (!current)
            {
                for (const auto &target : targets)
                    if (target.enabled)
                        return target.id;
                return -1;
            }
            const bool horizontal = direction == Direction::Left || direction == Direction::Right;
            const int sign = direction == Direction::Left || direction == Direction::Up ? -1 : 1;
            const auto &a = current->box;
            bool has_content = false;
            for (const auto &target : targets)
                if (target.enabled && target.box.y < toolbar_top &&
                    target.box.x + target.box.width > sidebar_width)
                    has_content = true;
            long best = std::numeric_limits<long>::max();
            int result = id;
            for (const auto &target : targets)
            {
                if (!target.enabled || target.id == id)
                    continue;
                const auto &b = target.box;
                const bool a_sidebar = a.y < toolbar_top && a.x + a.width <= sidebar_width;
                const bool b_sidebar = b.y < toolbar_top && b.x + b.width <= sidebar_width;
                // Up/Down stays in its region. Crossing the sidebar boundary requires
                // Left/Right; otherwise sparse content can pull focus diagonally away.
                if (!horizontal && a_sidebar != b_sidebar && b.y < toolbar_top && (a_sidebar || has_content))
                    continue;
                const int dx = (2 * b.x + b.width) - (2 * a.x + a.width), dy = (2 * b.y + b.height) - (2 * a.y + a.height);
                const int along = sign * (horizontal ? dx : dy), across = horizontal ? std::abs(dy) : std::abs(dx);
                if (along <= 0)
                    continue;
                const bool overlap = horizontal ? a.y < b.y + b.height && b.y < a.y + a.height : a.x < b.x + b.width && b.x < a.x + a.width;
                if (horizontal && !overlap)
                    continue;
                const long score = (overlap ? 0 : 1000000L) + along * 10L + across;
                if (score < best)
                {
                    best = score;
                    result = target.id;
                }
            }
            return result;
        }
        inline std::array<int, 4> focus_neighbors(const std::vector<FocusTarget> &targets, int id)
        {
            return {{focus_neighbor(targets, id, Direction::Left), focus_neighbor(targets, id, Direction::Right),
                     focus_neighbor(targets, id, Direction::Up), focus_neighbor(targets, id, Direction::Down)}};
        }
        inline std::size_t page_first(std::size_t selected) { return selected / page_size * page_size; }
        inline int feedback_height(std::size_t lines, bool busy, bool retry)
        {
            const int height = static_cast<int>(lines > 5 ? 5 : lines) * 28 + (busy ? 70 : 24);
            return retry && height < 88 ? 88 : height;
        }
        inline std::size_t recent_book(const std::vector<LibraryItem> &items)
        {
            auto found = items.size();
            for (std::size_t i = 0; i < items.size(); ++i)
                if (!items[i].directory && items[i].error.empty() && reading_started(items[i].progress) &&
                    (found == items.size() || items[i].progress.last_read > items[found].progress.last_read))
                    found = i;
            return found;
        }
        inline std::vector<std::size_t> recent_books(const std::vector<LibraryItem> &items, std::size_t limit = 4)
        {
            std::vector<std::size_t> indices;
            for (std::size_t i = 0; i < items.size(); ++i)
                if (!items[i].directory && items[i].error.empty() && reading_started(items[i].progress))
                    indices.push_back(i);
            std::stable_sort(indices.begin(), indices.end(), [&](std::size_t a, std::size_t b)
                             { return items[a].progress.last_read > items[b].progress.last_read; });
            if (indices.size() > limit)
                indices.resize(limit);
            return indices;
        }
        struct HomeStats
        {
            std::size_t books_total = 0;
            std::size_t books_reading = 0;
            std::size_t books_finished = 0;
            std::size_t bookmarks_total = 0;
            std::size_t chapters_completed = 0;
        };
        inline HomeStats home_stats(const std::vector<LibraryItem> &items)
        {
            HomeStats result;
            for (const auto &item : items)
            {
                if (item.directory)
                    continue;
                result.bookmarks_total += item.progress.bookmark_count();
                if (item.guide)
                    continue;
                ++result.books_total;
                if (item.progress.percent == 100)
                {
                    ++result.books_finished;
                    result.chapters_completed += item.chapters;
                }
                else if (reading_started(item.progress))
                {
                    ++result.books_reading;
                    result.chapters_completed += item.progress.chapter;
                }
            }
            return result;
        }
        struct QuickBookmark
        {
            std::size_t entry = 0, index = 0;
            bool valid = false;
        };
        inline QuickBookmark latest_bookmark(const std::vector<LibraryItem> &items)
        {
            QuickBookmark best;
            bool best_ok = false;
            std::uint64_t best_read = 0;
            for (std::size_t i = 0; i < items.size(); ++i)
            {
                if (items[i].directory || items[i].progress.bookmark_count() == 0)
                    continue;
                const bool ok = items[i].error.empty();
                const auto read = items[i].progress.last_read;
                if (!best.valid || (ok && !best_ok) || (ok == best_ok && read > best_read))
                {
                    best = {i, 0, true};
                    best_ok = ok;
                    best_read = read;
                }
            }
            return best;
        }
        inline bool chapter_number(const std::string &input, std::size_t count, std::size_t &index)
        {
            std::size_t number = 0;
            if (input.empty() || !count)
                return false;
            for (const auto c : input)
            {
                if (c < '0' || c > '9' || number > count / 10)
                    return false;
                number = number * 10 + static_cast<unsigned>(c - '0');
                if (number > count)
                    return false;
            }
            if (!number)
                return false;
            index = number - 1;
            return true;
        }
    }
}