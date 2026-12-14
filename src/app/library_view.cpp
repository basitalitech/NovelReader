#include "app/app_state.hpp"

namespace novelreader
{
    bool App::input_library(unsigned pressed)
    {
        if (!pressed)
            return true; // Idle controller polls must leave the touch viewport alone.
        if (pressed & SCE_CTRL_CIRCLE)
        {
            if (!importing_ && library_search_active_)
            {
                exit_library_search();
            }
            else if (importing_ && !current_folder_.empty())
            {
                const auto child = current_folder_;
                std::string parent;
                if (child.back() != '/')
                {
                    const auto slash = child.find_last_of('/'), colon = child.find(':');
                    parent = child.substr(0, slash == colon + 1 ? colon + 2 : slash);
                }
                browse_folder(parent, child);
            }
            else if (importing_)
            {
                finish_import(relink_filename_);
            }
            else
            {
                navigate(0);
                sidebar_focus_ = true;
            }
            return true;
        }
        if (!importing_)
        {
            const auto layout = current_library_layout();
            const auto columns = static_cast<std::size_t>(layout.columns);
            if (layout.list)
            {
                if ((pressed & SCE_CTRL_UP) && selected_ > 0)
                    --selected_;
                if ((pressed & SCE_CTRL_DOWN) && selected_ + 1 < order_.size())
                    ++selected_;
                if ((pressed & SCE_CTRL_LEFT) && !order_.empty())
                    selected_ = selected_ > list_page ? selected_ - list_page : 0;
                if ((pressed & SCE_CTRL_RIGHT) && !order_.empty())
                    selected_ = std::min(selected_ + list_page, order_.size() - 1);
            }
            else
            {
                if ((pressed & SCE_CTRL_UP) && selected_ >= columns)
                    selected_ -= columns;
                if ((pressed & SCE_CTRL_DOWN) && (selected_ / columns + 1) * columns < order_.size())
                    selected_ = std::min(selected_ + columns, order_.size() - 1);
                if (pressed & SCE_CTRL_LEFT)
                {
                    if (selected_ > 0)
                        --selected_;
                }
                if ((pressed & SCE_CTRL_RIGHT) && selected_ + 1 < order_.size())
                    ++selected_;
            }
        }
        else
        {
            if ((pressed & SCE_CTRL_UP) && selected_ > 0)
                --selected_;
            if ((pressed & SCE_CTRL_DOWN) && selected_ + 1 < order_.size())
                ++selected_;
            if ((pressed & SCE_CTRL_LEFT) && !order_.empty())
                selected_ = selected_ > list_page ? selected_ - list_page : 0;
            if ((pressed & SCE_CTRL_RIGHT) && !order_.empty())
                selected_ = std::min(selected_ + list_page, order_.size() - 1);
        }
        if (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT | SCE_CTRL_UP | SCE_CTRL_DOWN))
            ensure_library_visible(true);
        if (pressed & SCE_CTRL_SQUARE)
        {
            if (importing_)
                import_selection();
            else
                perform({"Search", 0, Command::Search});
            return true;
        }
        if (pressed & SCE_CTRL_TRIANGLE)
        {
            if (!importing_)
            {
                importing_ = true;
                browse_folder("");
            }
            else
                scan({}, true);
        }
        update_cover();
        if ((pressed & SCE_CTRL_CROSS) && !order_.empty())
        {
            if (importing_)
                open();
            else
                perform({"Details", 0, Command::Details});
        }
        return true;
    }
    reader::ui::LibraryLayout App::current_library_layout() const
    {
        return reader::ui::library_layout(
            static_cast<reader::LibraryViewMode>(std::max(0, std::min(1, settings_.library_view))),
            static_cast<reader::LibraryGridSize>(std::max(0, std::min(2, settings_.library_grid_size))),
            settings_.library_show_titles);
    }
    void App::apply_library_layout_change()
    {
        library_dragging_ = false;
        library_scroll_started_ = 0;
        library_assets_.discard_queued_covers();
        ensure_library_visible(false);
        save_library_preferences(true);
        ++folder_revision_;
        redraw_ = true;
    }
    int App::max_library_scroll() const
    {
        return current_library_layout().max_scroll(order_.size(), library_viewport);
    }
    void App::ensure_library_visible(bool animate)
    {
        if (importing_)
        {
            if (selected_ < browser_first_)
                browser_first_ = selected_;
            if (selected_ >= browser_first_ + list_page)
                browser_first_ = selected_ - list_page + 1;
            return;
        }
        if (order_.empty())
        {
            library_scroll_ = library_scroll_drawn_ = 0;
            library_scroll_started_ = 0;
            return;
        }
        const auto layout = current_library_layout();
        const int top = static_cast<int>(selected_ / static_cast<std::size_t>(layout.columns)) * layout.pitch_y;
        const int minimum = top + layout.item_height - library_viewport;
        const int next = std::max(0, std::min(max_library_scroll(), std::max(minimum, std::min(top, library_scroll_))));
        if (animate && next == library_scroll_)
            return;
        if (next != library_scroll_)
        {
            library_scrolling_down_ = next > library_scroll_;
            if (screen_ == Screen::Library)
                library_assets_.discard_queued_covers();
        }
        library_scroll_ = next;
        library_scroll_from_ = library_scroll_drawn_;
        library_scroll_started_ = animate && library_scroll_drawn_ != next ? std::max<std::uint64_t>(1, sceKernelGetProcessTimeWide()) : 0;
        if (!library_scroll_started_)
            library_scroll_drawn_ = next;
    }
    std::size_t App::library_first() const
    {
        return current_library_layout().first_visible(library_scroll_drawn_);
    }
    std::size_t App::library_end() const
    {
        return current_library_layout().end_visible(order_.size(), library_scroll_drawn_, library_viewport);
    }
    void App::finish_library_drag()
    {
        if (!library_dragging_)
            return;
        library_dragging_ = false;
        if (order_.empty() || screen_ != Screen::Library || importing_)
            return;
        const auto layout = current_library_layout();
        const auto columns = static_cast<std::size_t>(layout.columns);
        const auto row = static_cast<std::size_t>((library_scroll_drawn_ + library_viewport / 2) / layout.pitch_y);
        selected_ = std::min(row * columns + selected_ % columns, order_.size() - 1);
        focus_memory_[focus_key()] = 1000 + selected_;
        redraw_ = true;
    }
    void App::drag_library(const reader::controls::Gesture &gesture)
    {
        if (gesture.kind == reader::controls::GestureKind::Release)
        {
            finish_library_drag();
            return;
        }
        if (!library_dragging_)
        {
            if (!reader::ui::Rect{220, reader::ui::grid_top, 716, library_viewport}.contains(gesture.start_x, gesture.start_y) ||
                std::abs(gesture.dy) <= std::abs(gesture.dx) || !max_library_scroll())
                return;
            library_dragging_ = true;
            library_scroll_started_ = 0;
            library_drag_origin_ = library_scroll_drawn_;
        }
        const auto layout = current_library_layout();
        const auto position = std::max(0, std::min(max_library_scroll(), library_drag_origin_ - static_cast<int>(std::lround(gesture.dy))));
        if (position != library_scroll_drawn_)
        {
            library_scrolling_down_ = position > library_scroll_drawn_;
            if (position / layout.pitch_y != library_scroll_drawn_ / layout.pitch_y)
                library_assets_.discard_queued_covers();
        }
        library_scroll_drawn_ = library_scroll_ = position;
        redraw_ = true;
    }
    void App::move_library_row(bool forward)
    {
        if (order_.empty())
            return;
        const auto columns = static_cast<std::size_t>(current_library_layout().columns);
        auto next = selected_;
        if (forward && (selected_ / columns + 1) * columns < order_.size())
            next = std::min(selected_ + columns, order_.size() - 1);
        if (!forward && selected_ >= columns)
            next = selected_ - columns;
        focus_library_book(next);
    }
    void App::focus_library_book(std::size_t index)
    {
        if (selected_ != index)
            play_sound(reader::sound::Effect::Focus);
        set_item(index, true);
        focus_memory_[focus_key()] = 1000 + selected_;
    }
    void App::set_item(std::size_t index, bool animate)
    {
        if (screen_ == Screen::Library)
        {
            if (selected_ == index && !importing_)
                return;
            selected_ = index;
            ensure_library_visible(animate);
            update_cover();
        }
        else if (screen_ == Screen::Contents)
            contents_selected_ = index;
        else if (screen_ == Screen::Illustrations)
            illustration_selected_ = index;
        else if (screen_ == Screen::Bookmarks)
        {
            if (bookmarks_tab_ == 1)
                highlight_selected_ = index;
            else
                bookmark_selected_ = index;
        }
        else
            online_selected_ = index;
    }
    void App::turn_collection_page(bool next)
    {
        if (screen_ == Screen::Library && !importing_)
        {
            move_library_row(next);
            return;
        }
        const auto count = page_count(), limit = page_limit(), selected = page_selection();
        if (!count)
            return;
        const auto first = selected / limit * limit, column = selected % limit;
        if (next && first + limit < count)
            set_item(std::min(first + limit + column, count - 1));
        else if (!next && first >= limit)
            set_item(first - limit + column);
        // Keep focus on the selected book when paging from a shoulder shortcut.
        auto &id = focus_memory_[focus_key()];
        if (id >= 1000)
            id = 1000 + static_cast<int>(page_selection());
    }
    void App::sync_ui_theme() const
    {
        const int clamped = std::max(0, std::min(reader::ui_theme_count - 1, settings_.ui_theme));
        reader::visual::set_active_theme(static_cast<reader::UiTheme>(clamped));
    }
    void App::select_settings_tab(int tab)
    {
        setting_tab_ = std::max(0, std::min(reader::ui::settings_tab_count - 1, tab));
        const auto items = reader::ui::settings_tab_items(static_cast<reader::ui::SettingsTab>(setting_tab_));
        setting_row_ = items.empty() ? 0 : items.front();
        setting_first_ = 0;
        focus_memory_[focus_key()] = 1000 + setting_row_;
        redraw_ = true;
    }
    void App::ensure_setting_visible()
    {
        setting_row_ = std::max(0, std::min(reader::ui::settings_count - 1, setting_row_));
        setting_tab_ = reader::ui::settings_tab_of(setting_row_);
        const auto items = reader::ui::settings_tab_items(static_cast<reader::ui::SettingsTab>(setting_tab_));
        const int slot = reader::ui::settings_slot_in_tab(setting_row_);
        const int max_first = std::max(0, static_cast<int>(items.size()) - reader::ui::settings_visible);
        if (slot < setting_first_)
            setting_first_ = slot;
        else if (slot >= setting_first_ + reader::ui::settings_visible)
            setting_first_ = slot - reader::ui::settings_visible + 1;
        setting_first_ = std::max(0, std::min(max_first, setting_first_));
    }
    int App::typeface_index() const
    {
        if (settings_.reading_font == reader::reading_font_custom)
        {
            const auto &custom = fonts_.custom_fonts();
            for (std::size_t i = 0; i < custom.size(); ++i)
                if (custom[i].name == settings_.custom_font)
                    return 3 + static_cast<int>(i);
            return 0;
        }
        return std::max(0, std::min(2, settings_.reading_font));
    }
    int App::typeface_count() const
    {
        return 3 + static_cast<int>(fonts_.custom_fonts().size());
    }
    void App::sync_custom_font()
    {
        if (settings_.reading_font == reader::reading_font_custom)
        {
            if (!fonts_.select_custom_font(settings_.custom_font))
            {
                settings_.reading_font = 0;
                settings_.custom_font.clear();
            }
        }
    }
    void App::commit_settings_live(bool layout_affecting)
    {
        immersive_ = settings_.immersive != 0;
        sync_custom_font();
        sync_ui_theme();
        reader::save_settings(settings_path, settings_);
        previous_settings_ = settings_;
        if (layout_affecting && !lines_.empty())
            settings_reflow_pending_ = true;
        redraw_ = true;
    }
    void App::adjust_setting(int row, int delta)
    {
        if (row < 0 || row >= reader::ui::settings_count)
            return;
        if (row == 0)
        {
            const int next = std::max(0, std::min(typeface_count() - 1, typeface_index() + delta));
            if (next < 3)
            {
                settings_.reading_font = next;
                settings_.custom_font.clear();
            }
            else
            {
                settings_.reading_font = reader::reading_font_custom;
                settings_.custom_font = fonts_.custom_fonts()[static_cast<std::size_t>(next - 3)].name;
            }
            commit_settings_live(true);
            return;
        }
        if (row == 1)
        {
            set_font_step(settings_.font * 2 + settings_.font_half_step + delta);
            commit_settings_live(true);
            return;
        }
        if (row == 14)
        {
            settings_.auto_scan_books = delta > 0 ? true : delta < 0 ? false : settings_.auto_scan_books;
            commit_settings_live(false);
            return;
        }
        if (row == 15)
        {
            settings_.library_view = std::max(0, std::min(1, settings_.library_view + delta));
            commit_settings_live(false);
            return;
        }
        if (row == 16)
        {
            settings_.library_grid_size = std::max(0, std::min(2, settings_.library_grid_size + delta));
            commit_settings_live(false);
            return;
        }
        if (row == 17)
        {
            settings_.library_show_titles = delta > 0 ? true : delta < 0 ? false : settings_.library_show_titles;
            commit_settings_live(false);
            return;
        }
        if (row == 18)
        {
            settings_.ui_theme = std::max(0, std::min(reader::ui_theme_count - 1, settings_.ui_theme + delta));
            commit_settings_live(false);
            return;
        }
        if (row == 19)
        {
            settings_.status_bar_position = std::max(0, std::min(reader::status_bar_position_count - 1, settings_.status_bar_position + delta));
            commit_settings_live(false);
            return;
        }
        if (row == 20)
        {
            settings_.reading_layout = std::max(0, std::min(reader::reading_layout_count - 1, settings_.reading_layout + delta));
            commit_settings_live(true);
            return;
        }
        if (row == 21)
        {
            settings_.auto_scroll_speed = std::max(reader::auto_scroll_speed_min,
                                                   std::min(reader::auto_scroll_speed_max, settings_.auto_scroll_speed + delta));
            commit_settings_live(false);
            return;
        }
        if (row == 22)
        {
            settings_.auto_scroll_auto_advance = delta > 0 ? true : delta < 0 ? false : settings_.auto_scroll_auto_advance;
            commit_settings_live(false);
            return;
        }
        if (row == 23)
        {
            settings_.highlight_default_color = std::max(0, std::min(reader::highlight_color_count - 1, settings_.highlight_default_color + delta));
            commit_settings_live(false);
            return;
        }
        if (row == 24)
        {
            const bool next = delta > 0 ? true : delta < 0 ? false : settings_.ui_sounds;
            settings_.ui_sounds = next;
            sound_.set_enabled(settings_.ui_sounds);
            if (settings_.ui_sounds)
                play_sound(reader::sound::Effect::Confirm);
            commit_settings_live(false);
            return;
        }
        if (row == 25)
        {
            const bool next = delta > 0 ? true : delta < 0 ? false : settings_.tts_enabled;
            settings_.tts_enabled = next;
            if (!settings_.tts_enabled)
            {
                speech_.stop();
                speech_deadline_ = 0;
                speech_seen_ = reader::speech::State::Idle;
                speech_active_begin_ = speech_active_end_ = 0;
                reader::speech::Player::release_external_voice();
            }
            commit_settings_live(false);
            return;
        }
        if (row == 26)
        {
            if (speech_voices_.empty())
                refresh_speech_voices();
            const int count = static_cast<int>(speech_voices_.size());
            if (count > 0)
            {
                const int next = std::max(0, std::min(count - 1, speech_voice_index() + delta));
                settings_.speech_voice = speech_voices_[static_cast<std::size_t>(next)].id;
                commit_settings_live(false);
            }
            return;
        }
        if (row == 27)
        {
            settings_.speech_pitch = std::max(reader::speech_pitch_min,
                                              std::min(reader::speech_pitch_max, settings_.speech_pitch + delta));
            speech_.pitch(settings_.speech_pitch);
            commit_settings_live(false);
            return;
        }
        if (row == 28)
        {
            settings_.dictionary_online = delta > 0 ? true : delta < 0 ? false : settings_.dictionary_online;
            commit_settings_live(false);
            return;
        }
        if (row == 29)
        {
            settings_.select_action = std::max(0, std::min(reader::select_action_count - 1, settings_.select_action + delta));
            commit_settings_live(false);
            return;
        }
        if (row == 30)
        {
            settings_.show_welcome_guide = delta > 0 ? true : delta < 0 ? false : settings_.show_welcome_guide;
            commit_settings_live(false);
            sync_welcome_guide();
            return;
        }
        int *value = row == 2 ? &settings_.spacing
                     : row == 3 ? &settings_.theme
                     : row == 4 ? &settings_.page_effect
                     : row == 5 ? &settings_.margin
                     : row == 6 ? &settings_.status_bar
                     : row == 7 ? &settings_.confirm_button
                     : row == 8 ? &settings_.rear_touch
                     : row == 9 ? &settings_.night_dimmer
                     : row == 10 ? &settings_.blue_light_warmth
                     : row == 11 ? &settings_.text_align
                     : row == 12 ? &settings_.paragraph_indent
                                 : &settings_.paragraph_spacing;
        const int max_value = row == 3 ? reader::page_theme_count - 1 : row == 9 ? reader::night_dimmer_max
                                                                    : row == 10  ? reader::blue_light_warmth_max
                                                                    : row == 11  ? 1
                                                                                 : 2;
        *value = std::max(0, std::min(max_value, *value + delta));
        const bool layout_affecting = row == 2 || row == 5 || row == 11 || row == 12 || row == 13;
        commit_settings_live(layout_affecting);
    }
    void App::set_font_step(int step)
    {
        step = std::max(0, std::min(4, step));
        settings_.font = step / 2;
        settings_.font_half_step = step % 2;
    }
    void App::cancel_settings()
    {
        settings_ = previous_settings_;
        immersive_ = settings_.immersive != 0;
        sound_.set_enabled(settings_.ui_sounds);
        sync_custom_font();
        sync_ui_theme();
    }
    void App::finish_settings(bool apply)
    {
        (void)apply;
        if (settings_reflow_pending_ && !lines_.empty())
        {
            settings_reflow_pending_ = false;
            immersive_ = settings_.immersive != 0;
            sound_.set_enabled(settings_.ui_sounds);
            sync_custom_font();
            start_reflow(lines_[top_].offset, true, false);
            return;
        }
        settings_reflow_pending_ = false;
        sound_.set_enabled(settings_.ui_sounds);
        sync_custom_font();
        sync_ui_theme();
        screen_ = settings_return_;
        nav_active_ = nav_selected_ = settings_nav_return_;
        sidebar_focus_ = settings_sidebar_return_;
    }
    void App::begin_import()
    {
        if (screen_ == Screen::Settings)
            cancel_settings();
        import_selected_ = selected_;
        import_filter_ = filter_;
        import_query_ = library_query_;
        save();
        clear_reading();
        release_image();
        screen_ = Screen::Library;
        importing_ = true;
        sidebar_focus_ = false;
        import_marks_.clear();
        browse_folder(last_import_folder_);
    }
    void App::finish_import(std::string restore)
    {
        browser_.cancel();
        browser_loading_ = false;
        importing_ = false;
        relink_filename_.clear();
        filter_ = import_filter_;
        library_query_ = import_query_;
        scan(restore);
        if (restore.empty())
            selected_ = order_.empty() ? 0 : std::min(import_selected_, order_.size() - 1);
        focus_memory_[static_cast<int>(Screen::Library)] = 200;
        update_cover();
    }
    bool App::apply_settings()
    {
        bool applied = true;
        immersive_ = settings_.immersive != 0;
        sync_custom_font();
        if (!lines_.empty())
        {
            const auto offset = lines_[top_].offset;
            try
            {
                if (settings_.reading_font != previous_settings_.reading_font ||
                    settings_.custom_font != previous_settings_.custom_font ||
                    settings_.font != previous_settings_.font || settings_.font_half_step != previous_settings_.font_half_step ||
                    settings_.margin != previous_settings_.margin || settings_.spacing != previous_settings_.spacing ||
                    settings_.immersive != previous_settings_.immersive ||
                    settings_.text_align != previous_settings_.text_align ||
                    settings_.paragraph_indent != previous_settings_.paragraph_indent ||
                    settings_.paragraph_spacing != previous_settings_.paragraph_spacing)
                    reflow(offset);
            }
            catch (const std::exception &)
            {
                settings_ = previous_settings_;
                immersive_ = settings_.immersive != 0;
                message_ = "Layout too large. Previous settings restored.";
                applied = false;
            }
            save();
        }
        if (settings_.page_effect != static_cast<int>(reader::PageEffect::PageCurl))
        {
            vita2d_wait_rendering_done();
            turn_page_.reset();
        }
        if (!reader::save_settings(settings_path, settings_))
        {
            message_ = "Could not save settings. Check storage.";
            applied = false;
        }
        if (settings_.library_view != previous_settings_.library_view ||
            settings_.library_grid_size != previous_settings_.library_grid_size ||
            settings_.library_show_titles != previous_settings_.library_show_titles)
            ensure_library_visible(false);
        return applied;
    }
    const std::vector<App::BookmarkRow> &App::bookmarks() const
    {
        if (bookmarks_dirty_)
        {
            bookmark_indices_.clear();
            for (std::size_t i = 0; i < entries_.size(); ++i)
                if (!entries_[i].directory)
                    for (std::size_t mark = 0; mark < entries_[i].progress.bookmark_count(); ++mark)
                        bookmark_indices_.push_back({i, mark});
            bookmarks_dirty_ = false;
        }
        return bookmark_indices_;
    }
    void App::open_bookmark(BookmarkRow row)
    {
        const auto filename = entries_[row.entry].filename;
        const auto mark = entries_[row.entry].progress.bookmark_at(row.index);
        library_query_.clear();
        library_search_active_ = false;
        filter_ = reader::LibraryFilter::All;
        refresh_library(filename);
        update_cover();
        if (!active_filename_.empty())
            save();
        open_with_bookmark(mark);
    }
    void App::delete_bookmark()
    {
        const auto &marks = bookmarks();
        if (bookmark_selected_ >= marks.size())
            return;
        const auto row = marks[bookmark_selected_];
        auto &item = entries_[row.entry];
        auto saved = item.progress;
        saved.remove_bookmark(row.index);
        if (!reader::save_progress(reader::progress_path(progress_directory, item.filename), saved))
        {
            message_ = "Could not remove bookmark. Check storage.";
            return;
        }
        item.progress = saved;
        bookmarks_dirty_ = true;
        if (active_filename_ == item.filename)
            progress_ = saved;
        if (bookmark_selected_ && bookmark_selected_ + 1 == marks.size())
            --bookmark_selected_;
        notify("Bookmark removed.");
    }
    std::string App::bookmark_key(const reader::LibraryItem &item, const reader::BookmarkPosition &mark) const
    {
        return item.path + ":" + std::to_string(mark.chapter) + ":" + std::to_string(mark.offset);
    }
    std::string App::bookmark_quote(const reader::Book &book, std::size_t offset, const std::string &fallback)
    {
        auto at = std::min(offset, book.text.size());
        while (at < book.text.size() && (static_cast<unsigned char>(book.text[at]) & 0xc0) == 0x80)
            ++at;
        auto end = std::min(at + 240, book.text.size());
        while (end < book.text.size() && end > at && (static_cast<unsigned char>(book.text[end]) & 0xc0) == 0x80)
            --end;
        auto quote = book.text.substr(at, end - at);
        for (auto &c : quote)
            if (c == '\n' || c == '\r' || c == '\t')
                c = ' ';
        return quote.empty() ? fallback : "“" + quote + "”";
    }
    std::string App::load_bookmark_preview(const std::string &path, const reader::BookmarkPosition &mark, const std::string &fallback)
    {
        const reader::perf::Scope timing(reader::perf::Event::BookmarkPreview);
        reader::Publication publication;
        reader::Book book;
        std::string error;
        if (reader::open_publication(path, publication, error))
        {
            reader::Progress tmp{};
            tmp.chapter = mark.chapter;
            tmp.offset = mark.offset;
            reader::migrate_txt_progress(publication, tmp);
            if (tmp.chapter < publication.chapters.size() &&
                reader::load_chapter(publication, tmp.chapter, book, error))
                return bookmark_quote(book, tmp.offset, fallback);
        }
        return fallback;
    }
    void App::warm_bookmark_previews()
    {
        const auto &marks = bookmarks();
        for (std::size_t i = 0; i < std::min<std::size_t>(3, marks.size()); ++i)
        {
            const auto &item = entries_[marks[i].entry];
            const auto mark = item.progress.bookmark_at(marks[i].index);
            try
            {
                bookmark_previews_.push_back({bookmark_key(item, mark), load_bookmark_preview(item.path, mark, item.title)});
            }
            catch (const std::exception &)
            { /* Missing previews can still load on demand. */
            }
        }
    }
    void App::remember_bookmark(const reader::LibraryItem &item)
    {
        if (!progress_.has_bookmark || progress_.bookmark_chapter != chapter_)
            return;
        const auto key = bookmark_key(item, progress_.bookmark_at(0));
        for (auto &preview : bookmark_previews_)
            if (preview.key == key)
            {
                preview.quote = bookmark_quote(book_, progress_.bookmark, item.title);
                return;
            }
        if (bookmark_previews_.size() >= 24)
            bookmark_previews_.erase(bookmark_previews_.begin());
        bookmark_previews_.push_back({key, bookmark_quote(book_, progress_.bookmark, item.title)});
    }
    void App::sync_bookmark_previews()
    {
        if ((screen_ != Screen::Bookmarks && screen_ != Screen::Home) || library_assets_.busy())
            return;
        const auto queue_if_missing = [&](const reader::LibraryItem &item, const reader::BookmarkPosition &mark) -> bool
        {
            const auto key = bookmark_key(item, mark);
            const auto found = std::find_if(bookmark_previews_.begin(), bookmark_previews_.end(), [&](const BookmarkPreview &preview)
                                            { return preview.key == key; });
            if (found != bookmark_previews_.end())
            {
                std::rotate(found, found + 1, bookmark_previews_.end());
                return false;
            }
            queue_library_asset({LibraryAsset::Kind::Bookmark, key, library_assets_revision_, item.title},
                                [path = item.path, mark](LibraryAsset &asset)
                                {
                                    asset.quote = load_bookmark_preview(path, mark, asset.quote);
                                });
            return true;
        };
        if (screen_ == Screen::Home)
        {
            const auto qb = reader::ui::latest_bookmark(entries_);
            if (qb.valid)
            {
                const auto &item = entries_[qb.entry];
                queue_if_missing(item, item.progress.bookmark_at(qb.index));
            }
            return;
        }
        const auto &marks = bookmarks();
        const auto first = bookmark_selected_ / 3 * 3;
        for (auto i = first; i < marks.size() && i < first + 3; ++i)
        {
            const auto &item = entries_[marks[i].entry];
            const auto mark = item.progress.bookmark_at(marks[i].index);
            if (queue_if_missing(item, mark))
                return;
        }
    }
    void App::schedule_library_assets()
    {
        if (library_assets_.busy())
            return;
        sync_covers();
        sync_bookmark_previews();
        if (!library_assets_.busy() && !thumbnail_generation_.empty())
        {
            const auto next = thumbnail_generation_.begin();
            const auto task = next->second.empty()
                                  ? LibraryAssets::Task{{LibraryAsset::Kind::CacheOnly, next->first, library_assets_revision_}, [](LibraryAsset &asset)
                                                        { std::remove(reader::thumbnails::cache_path(thumbnails_directory, asset.key).c_str()); }}
                                  : cover_task(next->first, next->second, LibraryAsset::Kind::CacheOnly);
            thumbnail_generation_.erase(next);
            queue_library_assets({task});
        }
    }
    void App::defer_thumbnail(const reader::LibraryItem &item)
    {
        if (!item.cover_path.empty())
            thumbnail_generation_[item.path] = item.cover_path;
    }
    void App::warm_cached_cover(const reader::LibraryItem &item)
    {
        if (item.cover_path.empty() || std::any_of(covers_.begin(), covers_.end(), [&](const CoverTexture &cover)
                                                   { return cover.key == item.path; }))
            return;
        try
        {
            const auto &source = reader::is_online_book(item.path) ? item.cover_path : item.path;
            const auto cache = reader::thumbnails::cache_path(thumbnails_directory, item.path);
            const auto revision = reader::thumbnails::source_revision(source, item.cover_path);
            auto pixels = reader::thumbnails::load(cache, revision);
            if (auto *texture = upload_thumbnail(pixels))
                covers_.push_back({item.path, std::unique_ptr<vita2d_texture, TextureDeleter>(texture)});
        }
        catch (const std::exception &)
        { /* A cold or damaged thumbnail is rebuilt after the screen opens. */
        }
    }
    void App::sync_covers()
    {
        if (library_assets_.busy() || (screen_ != Screen::Home && (screen_ != Screen::Library || importing_)))
            return;
        std::vector<LibraryAssets::Task> tasks;
        const auto add = [&](const reader::LibraryItem &entry)
        {
            if (entry.cover_path.empty() || tasks.size() >= LibraryAssets::batch_size)
                return;
            const auto found = std::find_if(covers_.begin(), covers_.end(), [&](const CoverTexture &cover)
                                            { return cover.key == entry.path; });
            if (found != covers_.end())
            {
                std::rotate(found, found + 1, covers_.end());
                return;
            }
            thumbnail_generation_.erase(entry.path);
            tasks.push_back(cover_task(entry.path, entry.cover_path, LibraryAsset::Kind::Cover));
        };
        if (screen_ == Screen::Home)
        {
            const auto recents = reader::ui::recent_books(entries_, 1 + reader::ui::home_shelf_max);
            for (const auto idx : recents)
                add(entries_[idx]);
        }
        else
        {
            const auto layout = current_library_layout();
            const auto first = library_first(), end = library_end();
            for (auto i = first; i < end; ++i)
                add(entries_[order_[i]]);
            // Warm adjacent rows without evicting currently visible covers.
            const auto lookahead = layout.list ? std::size_t(3) : static_cast<std::size_t>(layout.columns);
            if (end >= first && (end - first) + lookahead <= cover_cache_limit)
            {
                const auto ahead = library_scrolling_down_ ? end : first - std::min(lookahead, first);
                const auto limit = library_scrolling_down_ ? std::min(ahead + lookahead, order_.size()) : first;
                for (auto i = ahead; i < limit; ++i)
                    add(entries_[order_[i]]);
            }
        }
        queue_library_assets(std::move(tasks));
    }
    LibraryAssets::Task App::cover_task(const std::string &path, const std::string &cover_path, LibraryAsset::Kind kind) const
    {
        return {{kind, path, library_assets_revision_}, [path, cover_path, kind](LibraryAsset &asset)
                {
                    const auto stamp_source = reader::is_online_book(path) ? cover_path : path;
                    const auto cache = reader::thumbnails::cache_path(thumbnails_directory, path);
                    const auto revision = reader::thumbnails::source_revision(stamp_source, cover_path);
                    auto pixels = reader::thumbnails::load(cache, revision);
                    if (pixels.rgba.empty())
                    {
                        const reader::perf::Scope timing(reader::perf::Event::CoverDecode);
                        std::string bytes, error;
                        if (!load_cover_bytes(path, cover_path, bytes, error))
                            return;
                        pixels = decode_thumbnail_pixels(bytes, reader::thumbnails::width, reader::thumbnails::height, error);
                        if (!pixels.rgba.empty() && !revision.empty() &&
                            revision == reader::thumbnails::source_revision(stamp_source, cover_path))
                            reader::thumbnails::save(cache, revision, pixels);
                    }
                    if (kind == LibraryAsset::Kind::Cover)
                        asset.pixels = std::move(pixels);
                }};
    }
    void App::queue_library_asset(LibraryAsset asset, LibraryAssets::Load load)
    {
        queue_library_assets({{std::move(asset), std::move(load)}});
    }
    void App::queue_library_assets(std::vector<LibraryAssets::Task> tasks)
    {
        if (tasks.empty())
            return;
        try
        {
            library_assets_.start(tasks);
        }
        catch (const std::exception &)
        {
            for (auto &task : tasks)
                if (task.asset.kind != LibraryAsset::Kind::CacheOnly)
                    apply_library_asset(std::move(task.asset));
            redraw_ = true;
        }
    }
    void App::apply_library_asset(LibraryAsset asset)
    {
        if (asset.kind == LibraryAsset::Kind::Cover)
        {
            // Up to 24 RGBA thumbnails of at most 144x200: <= 3.0 MiB plus padding.
            CoverTexture cover{std::move(asset.key), {}};
            cover.texture.reset(upload_thumbnail(asset.pixels));
            if (covers_.size() >= cover_cache_limit)
                covers_.erase(covers_.begin());
            covers_.push_back(std::move(cover));
            return;
        }
        if (std::any_of(bookmark_previews_.begin(), bookmark_previews_.end(), [&](const BookmarkPreview &preview)
                        { return preview.key == asset.key; }))
            return;
        if (bookmark_previews_.size() >= 24)
            bookmark_previews_.erase(bookmark_previews_.begin());
        bookmark_previews_.push_back({std::move(asset.key), std::move(asset.quote)});
    }
    std::uint32_t App::cover_seed(const reader::LibraryItem &item)
    {
        std::uint32_t h = 2166136261u;
        const auto mix_str = [&](const std::string &s)
        {
            for (unsigned char c : s)
            {
                h ^= c;
                h *= 16777619u;
            }
        };
        mix_str(item.title);
        mix_str(item.author);
        return h;
    }
    void App::draw_cover(const reader::LibraryItem &item, int x, int y, int width, int height, bool selected) const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        const bool grid = screen_ == Screen::Library && !importing_;
        if (grid && (y + height <= reader::ui::grid_top || y >= reader::ui::grid_bottom))
            return;
        cover_frame(x, y, width, height, 6, selected);
        vita2d_texture *texture = nullptr;
        for (const auto &cover : covers_)
            if (cover.key == item.path)
            {
                texture = cover.texture.get();
                break;
            }
        if ((screen_ == Screen::Book || screen_ == Screen::Novel || screen_ == Screen::Contents || screen_ == Screen::OnlineChapters) && image_)
            texture = image_;
        vita2d_enable_clipping();
        const int clip_top = grid ? std::max(y + 2, reader::ui::grid_top) : y + 2;
        const int clip_bottom = grid ? std::min(y + height - 2, reader::ui::grid_bottom) : y + height - 2;
        if (clip_bottom > clip_top)
        {
            vita2d_set_clip_rectangle(x + 2, clip_top, x + width - 2, clip_bottom);
            if (texture)
            {
                const float scale = std::max(float(width - 4) / vita2d_texture_get_width(texture), float(height - 4) / vita2d_texture_get_height(texture));
                vita2d_draw_texture_scale(texture, x + width / 2 - vita2d_texture_get_width(texture) * scale / 2,
                                          y + height / 2 - vita2d_texture_get_height(texture) * scale / 2, scale, scale);
            }
            else
            {
                procedural_cover_bg(x + 2, y + 2, width - 4, height - 4, cover_seed(item));
                if (width < 72)
                {
                    icon(Icon::Book, x + width / 2 + 2, y + height / 2, t.text, 0.95f);
                }
                else
                {
                    const int spine = std::max(5, std::min(10, width / 14));
                    const int text_left = x + 6 + spine;
                    const int text_w = std::max(24, width - 14 - spine);
                    const int pixels = width > 170 ? 22 : width > 120 ? 19 : 16, pitch = pixels + 3;
                    const auto rows = ui_wrap(item.title, text_w, pixels, reader::FontRole::Heading);
                    const auto count = std::min<std::size_t>(rows.size(), 3);
                    int ty = y + (height - (static_cast<int>(count) - 1) * pitch) / 2 + pixels / 3 - (height >= 120 ? 6 : 0);
                    for (std::size_t i = 0; i < count; ++i)
                    {
                        const auto w = fonts_.width(reader::FontRole::Heading, pixels, rows[i].text);
                        fonts_.draw(reader::FontRole::Heading, pixels, text_left + (text_w - w) / 2, ty, color(248, 246, 252), rows[i].text);
                        ty += pitch;
                    }
                    if (grid && height >= 120)
                    {
                        const std::string tag = item.guide ? "GUIDE"
                                                           : reader::is_online_book(item.filename) ? "ONLINE"
                                                           : reader::is_epub_book(item.filename)   ? "EPUB"
                                                                                                   : "TXT";
                        const int tw = fonts_.width(reader::FontRole::Interface, 15, tag);
                        fonts_.draw(reader::FontRole::Interface, 15, text_left + (text_w - tw) / 2, y + height - 10,
                                    color(218, 212, 232), tag);
                    }
                }
            }
        }
        if (grid)
            vita2d_set_clip_rectangle(220, reader::ui::grid_top, 936, reader::ui::grid_bottom);
        else
            vita2d_disable_clipping();
        draw_cover_unread_badge(item, x, y, width, height);
    }
    void App::draw_cover_unread_badge(const reader::LibraryItem &item, int x, int y, int width, int height) const
    {
        if (!item.online || width < 60 || height < 80)
            return;
        const bool has_new = item.new_chapters > 0;
        const std::size_t count = has_new ? item.new_chapters : item.unread_chapters;
        if (count == 0)
            return;
        using namespace reader::visual;
        const auto &t = active_theme();
        std::string label;
        if (has_new)
            label = count > 99 ? "+99+" : ("+" + std::to_string(count));
        else
            label = count > 99 ? "99+" : std::to_string(count);
        const unsigned px = width < 85 ? 14 : 16;
        const int bh = width < 85 ? 18 : 22;
        const int tw = fonts_.width(reader::FontRole::Heading, px, label);
        const int bw = std::max(bh, tw + (width < 85 ? 10 : 12));
        const int bx = x + width - bw - 5;
        const int by = y + 5;
        const unsigned bg = has_new ? t.accent : 0xd812101cu;
        const unsigned border = has_new ? 0xcc0a0812u : t.border_bright;
        const unsigned fg = has_new ? color(255, 255, 255) : t.text;
        pill(bx, by, bw, bh, bg, border);
        fonts_.draw(reader::FontRole::Heading, px, bx + (bw - tw) / 2, by + bh - (width < 85 ? 4 : 5), fg, label);
    }
    const std::vector<App::GlobalHighlightRow> &App::global_highlights() const
    {
        if (!highlights_dirty_)
            return global_highlights_;
        global_highlights_.clear();
        for (std::size_t i = 0; i < entries_.size(); ++i)
        {
            const auto &item = entries_[i];
            if (item.directory)
                continue;
            const auto store = reader::load_annotations(reader::annotations_path(progress_directory, item.filename));
            for (const auto &ann : store.items)
                global_highlights_.push_back({i, ann});
        }
        std::sort(global_highlights_.begin(), global_highlights_.end(),
                  [](const GlobalHighlightRow &a, const GlobalHighlightRow &b)
                  {
                      if (a.annotation.created_at != b.annotation.created_at)
                          return a.annotation.created_at > b.annotation.created_at;
                      return a.annotation.id > b.annotation.id;
                  });
        highlights_dirty_ = false;
        return global_highlights_;
    }
    void App::delete_global_highlight()
    {
        const auto &hls = global_highlights();
        if (highlight_selected_ >= hls.size())
            return;
        const auto row = hls[highlight_selected_];
        if (row.entry >= entries_.size())
            return;
        const auto &item = entries_[row.entry];
        const auto path = reader::annotations_path(progress_directory, item.filename);
        auto store = (item.filename == active_filename_) ? annotations_ : reader::load_annotations(path);
        if (!store.remove(row.annotation.id) || !reader::save_annotations(path, store))
        {
            message_ = "Could not delete highlight. Check storage.";
            return;
        }
        if (item.filename == active_filename_)
        {
            annotations_ = std::move(store);
            if (active_annotation_id_ == row.annotation.id)
                active_annotation_id_ = 0;
            if (pending_delete_annotation_id_ == row.annotation.id)
                pending_delete_annotation_id_ = 0;
        }
        highlights_dirty_ = true;
        if (highlight_selected_ && highlight_selected_ + 1 == hls.size())
            --highlight_selected_;
        notify("Highlight deleted.");
    }
    void App::clear_global_highlight_note()
    {
        const auto &hls = global_highlights();
        if (highlight_selected_ >= hls.size())
            return;
        const auto row = hls[highlight_selected_];
        if (row.entry >= entries_.size())
            return;
        const auto &item = entries_[row.entry];
        const auto path = reader::annotations_path(progress_directory, item.filename);
        auto store = (item.filename == active_filename_) ? annotations_ : reader::load_annotations(path);
        auto *ann = store.find(row.annotation.id);
        if (!ann)
            return;
        ann->note.clear();
        if (!reader::save_annotations(path, store))
        {
            message_ = "Could not update note. Check storage.";
            return;
        }
        if (item.filename == active_filename_)
            annotations_ = std::move(store);
        highlights_dirty_ = true;
        notify("Note deleted.");
    }
    void App::draw_bookmarks() const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        this->text(220, 44, t.text, 1.20f, bookmarks_tab_ == 1 ? "Highlights & Notes" : "Bookmarks", 480, reader::FontRole::Heading);

        // Segmented tab bar: Bookmarks | Highlights & Notes
        card(220, 53, 354, 36, CardStyle::Recessed, false, 8);
        const char *tab_labels[2] = {"Bookmarks", "Highlights & Notes"};
        for (int tab = 0; tab < 2; ++tab)
        {
            const auto tb = reader::ui::bookmarks_tab_rect(tab);
            const bool active = tab == bookmarks_tab_;
            if (active)
            {
                rounded(tb.x, tb.y, tb.width, tb.height, t.surface_raised, 6);
                rounded(tb.x + 12, tb.y + tb.height - 3, tb.width - 24, 2, t.accent, 1);
            }
            const int tw = fonts_.width(active ? reader::FontRole::Heading : reader::FontRole::Interface, 18, tab_labels[tab]);
            fonts_.draw(active ? reader::FontRole::Heading : reader::FontRole::Interface, 18,
                        tb.x + (tb.width - tw) / 2, tb.y + 21, active ? t.text : t.muted, tab_labels[tab]);
        }

        if (bookmarks_tab_ == 1)
        {
            const auto &hls = global_highlights();
            const std::string count_str = std::to_string(hls.size()) + (hls.size() == 1 ? " highlight" : " highlights");
            const int cw = fonts_.width(reader::FontRole::Interface, 18, count_str) + 20;
            pill(936 - cw, 59, cw, 24, t.surface, t.border);
            fonts_.draw(reader::FontRole::Interface, 18, 936 - cw + 10, 76, t.muted, count_str);
            const auto first = highlight_selected_ / 3 * 3;
            for (auto i = first; i < hls.size() && i < first + 3; ++i)
            {
                const auto &row_data = hls[i];
                const auto &item = entries_[row_data.entry];
                const auto &ann = row_data.annotation;
                const auto row = reader::ui::bookmark_row(static_cast<int>(i - first));
                const int y = row.y;
                const bool sel = !sidebar_focus_ && i == highlight_selected_;
                card(row.x, y, row.width, row.height, sel ? CardStyle::Elevated : CardStyle::Standard, sel, 8);
                draw_cover(item, row.x + 12, y + 11, 48, 72);
                const unsigned hl_col = highlight_accent_color(static_cast<reader::HighlightColor>(ann.color));
                rounded(row.x + 72, y + 13, 4, 68, hl_col, 2);
                const std::string line1 = ann.quote.empty() ? item.title : ("\"" + ann.quote + "\"");
                this->text(row.x + 86, y + 31, t.text, 0.84f, line1, row.width - 104, reader::FontRole::Interface);
                if (!ann.note.empty())
                    this->text(row.x + 86, y + 55, hl_col, 0.78f, "Note: " + ann.note, row.width - 104, reader::FontRole::Heading);
                else
                    this->text(row.x + 86, y + 55, t.muted, 0.78f, item.title, row.width - 104);
                const std::string ch_badge = "Ch. " + std::to_string(ann.chapter + 1);
                const int bw = fonts_.width(reader::FontRole::Heading, 17, ch_badge) + 16;
                pill(row.x + 86, y + 66, bw, 22, t.accent_soft, hl_col);
                fonts_.draw(reader::FontRole::Heading, 17, row.x + 94, y + 83, t.text, ch_badge);
                this->text(row.x + 86 + bw + 10, y + 83, t.muted, 0.76f, item.title, 440);
            }
            if (hls.empty())
            {
                card(278, 152, 600, 248, CardStyle::Recessed, false, 8);
                const int center_x = 578;
                const auto centered = [&](int y, unsigned pixels, unsigned col, const std::string &value,
                                          reader::FontRole role = reader::FontRole::Interface)
                {
                    const auto line = fit(value, pixels / 26.f, 540, role);
                    fonts_.draw(role, pixels, center_x - fonts_.width(role, pixels, line) / 2, y, col, line);
                };
                icon(Icon::BookmarkFilled, center_x, 224, t.accent, 2.1f);
                centered(290, 26, t.text, "Highlight favorite passages & add notes.", reader::FontRole::Heading);
                centered(326, 20, t.muted, "Long-press a line or open Quick-HUD → Highlight while reading.");
            }
            return;
        }

        const auto &marks = bookmarks();
        const std::string count_str = std::to_string(marks.size()) + (marks.size() == 1 ? " saved passage" : " saved passages");
        const int cw = fonts_.width(reader::FontRole::Interface, 18, count_str) + 20;
        pill(936 - cw, 59, cw, 24, t.surface, t.border);
        fonts_.draw(reader::FontRole::Interface, 18, 936 - cw + 10, 76, t.muted, count_str);
        const auto first = bookmark_selected_ / 3 * 3;
        for (auto i = first; i < marks.size() && i < first + 3; ++i)
        {
            const auto &item = entries_[marks[i].entry];
            const auto mark = item.progress.bookmark_at(marks[i].index);
            const auto row = reader::ui::bookmark_row(static_cast<int>(i - first));
            const int y = row.y;
            const bool sel = !sidebar_focus_ && i == bookmark_selected_;
            card(row.x, y, row.width, row.height, sel ? CardStyle::Elevated : CardStyle::Standard, sel, 8);
            draw_cover(item, row.x + 12, y + 11, 48, 72);
            rounded(row.x + 72, y + 13, 3, 68, t.accent, 1);
            std::string quote = item.title;
            const auto key = bookmark_key(item, mark);
            for (const auto &preview : bookmark_previews_)
                if (preview.key == key)
                {
                    quote = preview.quote;
                    break;
                }
            this->text(row.x + 86, y + 32, t.text, 0.86f, quote, row.width - 104, reader::FontRole::Interface);
            this->text(row.x + 86, y + 57, t.muted, 0.78f, item.title, row.width - 104);
            const std::string ch_badge = "Ch. " + std::to_string(mark.chapter + 1);
            const int bw = fonts_.width(reader::FontRole::Heading, 17, ch_badge) + 16;
            pill(row.x + 86, y + 66, bw, 22, t.accent_soft, t.accent);
            fonts_.draw(reader::FontRole::Heading, 17, row.x + 94, y + 83, t.text, ch_badge);
            this->text(row.x + 86 + bw + 10, y + 83, item.error.empty() ? t.accent : t.warning, 0.78f,
                       item.error.empty() ? "Jump to passage  ›" : "Book unavailable", 400);
        }
        if (marks.empty())
        {
            card(278, 152, 600, 248, CardStyle::Recessed, false, 8);
            const int center_x = 578;
            const auto centered = [&](int y, unsigned pixels, unsigned col, const std::string &value,
                                      reader::FontRole role = reader::FontRole::Interface)
            {
                const auto line = fit(value, pixels / 26.f, 540, role);
                fonts_.draw(role, pixels, center_x - fonts_.width(role, pixels, line) / 2, y, col, line);
            };
            icon(Icon::Bookmark, center_x, 224, t.accent, 2.1f);
            centered(290, 26, t.text, "Keep a favorite passage.", reader::FontRole::Heading);
            centered(326, 21, t.muted, "Press Square while reading to bookmark your current spot.");
        }
    }
    void App::save_library_preferences(bool force)
    {
        if (!force && !library_preferences_pending_ &&
            settings_.library_sort == static_cast<int>(sort_) &&
            settings_.library_filter == static_cast<int>(filter_) &&
            settings_.library_shelf == active_shelf_)
            return;
        settings_.library_sort = static_cast<int>(sort_);
        settings_.library_filter = static_cast<int>(filter_);
        settings_.library_shelf = active_shelf_;
        library_preferences_pending_ = !reader::save_settings(settings_path, settings_);
        if (library_preferences_pending_)
            message_ = "Could not save library preferences.";
    }
    std::string App::selected_filename() const
    {
        return order_.empty() ? "" : entries_[order_[selected_]].filename;
    }
    void App::refresh_library(const std::string &keep)
    {
        const reader::perf::Scope timing(reader::perf::Event::LibraryOrder);
        bookmarks_dirty_ = true;
        order_ = reader::library_order(entries_, sort_, importing_ ? reader::LibraryFilter::All : filter_,
                                       importing_ ? nullptr : &shelves_, importing_ ? std::string{} : active_shelf_);
        if (!importing_ && !library_query_.empty())
        {
            auto query = library_query_;
            const auto lower = [](unsigned char c)
            { return static_cast<char>(std::tolower(c)); };
            std::transform(query.begin(), query.end(), query.begin(), lower);
            order_.erase(std::remove_if(order_.begin(), order_.end(), [&](std::size_t i)
                                        {
            auto title=entries_[i].title; std::transform(title.begin(),title.end(),title.begin(),lower);
            return title.find(query)==std::string::npos; }),
                         order_.end());
        }
        ordered_sort_ = sort_;
        ordered_filter_ = filter_;
        ordered_query_ = library_query_;
        ordered_shelf_ = active_shelf_;
        ordered_importing_ = importing_;
        library_order_dirty_ = false;
        restore_library_selection(keep);
        release_image();
    }
    void App::ensure_library_order(const std::string &keep)
    {
        if (library_order_dirty_ || ordered_sort_ != sort_ || ordered_filter_ != filter_ ||
            ordered_query_ != library_query_ || ordered_shelf_ != active_shelf_ || ordered_importing_ != importing_)
            refresh_library(keep);
        else
            restore_library_selection(keep);
    }
    void App::restore_library_selection(const std::string &keep)
    {
        selected_ = order_.empty() ? 0 : std::min(selected_, order_.size() - 1);
        for (std::size_t i = 0; i < order_.size(); ++i)
            if (entries_[order_[i]].filename == keep)
            {
                selected_ = i;
                break;
            }
        ensure_library_visible();
    }
    void App::update_cover()
    {
        // Details and chapter lists share one full-size cover texture. Import,
        // Home and Reader never decode it on focus/activation.
        if (screen_ != Screen::Book && screen_ != Screen::Novel && screen_ != Screen::OnlineChapters && screen_ != Screen::Contents)
        {
            release_image();
            return;
        }
        if (screen_ == Screen::Book && order_.empty())
        {
            release_image();
            return;
        }
        const reader::LibraryItem *item = nullptr;
        if (screen_ == Screen::Novel || screen_ == Screen::OnlineChapters)
            item = &online_detail_item_;
        else if (screen_ == Screen::Contents)
        {
            for (const auto &candidate : entries_)
                if (candidate.filename == active_filename_)
                {
                    item = &candidate;
                    break;
                }
            if (!item && publication_.online)
                item = &online_detail_item_;
        }
        else
            item = &entries_[order_[selected_]];
        if (!item)
        {
            release_image();
            return;
        }
        const auto &entry = *item;
        const auto key = entry.path + ":" + entry.cover_path;
        if (cover_key_ == key)
            return;
        release_image();
        cover_key_ = key;
        if (entry.cover_path.empty())
            return;
        const reader::perf::Scope timing(reader::perf::Event::CoverDecode);
        try
        {
            std::string bytes, error;
            if (load_cover_bytes(entry.path, entry.cover_path, bytes, error))
                image_ = decode_texture(bytes, error);
        }
        catch (const std::exception &)
        {
            // Optional artwork failures leave the details placeholder visible.
        }
    }
    bool App::load_cover_bytes(const std::string &path, const std::string &cover_path, std::string &bytes, std::string &error)
    {
        return reader::is_online_book(path) ? reader::online::load_cover(path, bytes, error) : reader::load_epub_image(path, cover_path, bytes, error);
    }
    void App::browse_folder(const std::string &folder, const std::string &restore)
    {
        release_image();
        order_.clear();
        selected_ = 0;
        browser_first_ = 0;
        current_folder_ = folder;
        if (restore.empty() && !folder.empty() && reader::allowed_storage_root(folder))
            last_import_folder_ = folder;
        ++folder_revision_;
        scan(restore);
    }
    void App::import_selection()
    {
        if (browser_loading_ || browser_import_busy_ || import_marks_.empty())
            return;
        if (!library_writable_)
        {
            browser_error_ = "Library index is unreadable. Restore it before importing.";
            return;
        }
        std::vector<reader::LibraryItem> items;
        for (const auto &marked : import_marks_)
            items.push_back(marked.second);
        browser_error_.clear();
        browser_import_busy_ = true;
        browser_.import(std::move(items), library_books_, load_library_item);
    }
    bool App::can_locate(const reader::LibraryItem &item) const
    {
        return item.missing && !reader::is_online_book(item.filename);
    }
    void App::locate_book(const reader::LibraryItem &replacement)
    {
        auto books = library_books_;
        const auto old = std::find(books.begin(), books.end(), relink_filename_);
        const auto identity = replacement.filename;
        if (!library_writable_ || old == books.end())
        {
            browser_error_ = "Could not update Library. Check the library index.";
            return;
        }
        if (reader::is_text_book(*old) != reader::is_text_book(identity) || reader::is_online_book(identity) ||
            std::find(books.begin(), books.end(), identity) != books.end())
        {
            browser_error_ = "Choose a file of the same format that is outside your Library.";
            return;
        }
        reader::Publication publication;
        reader::Book text;
        if (!reader::open_publication(replacement.path, publication, browser_error_) ||
            (!publication.epub && !reader::load_book(replacement.path, text, browser_error_)))
            return;
        const auto old_save = reader::progress_path(progress_directory, *old);
        const auto new_save = reader::progress_path(progress_directory, identity);
        SceIoStat state{};
        const bool has_progress = sceIoGetstat(old_save.c_str(), &state) >= 0;
        const bool target_has_progress = sceIoGetstat(new_save.c_str(), &state) >= 0;
        bool copied = false;
        try
        {
            constexpr std::size_t max_progress_bytes = 256 * 1024;
            const auto bytes = has_progress ? reader::online::read_file(old_save, max_progress_bytes) : std::string{};
            // An interrupted transfer can leave the same save at both paths. That copy is safe to reuse.
            if (new_save == old_save || (target_has_progress &&
                                         (!has_progress || bytes != reader::online::read_file(new_save, max_progress_bytes))))
            {
                browser_error_ = "This file already has different reading progress.";
                return;
            }
            if (has_progress && !target_has_progress)
            {
                if (!reader::detail::atomic_write(new_save, bytes))
                    throw std::runtime_error("Could not copy reading progress.");
                copied = true;
            }
        }
        catch (const std::exception &)
        {
            browser_error_ = "Could not transfer reading progress. Check storage.";
            return;
        }
        *old = identity;
        if (!reader::save_library(library_path, books))
        {
            if (copied)
                std::remove(new_save.c_str());
            browser_error_ = "Could not update Library. Check storage.";
            return;
        }
        const std::string old_id = relink_filename_;
        library_books_ = std::move(books);
        reader::rename_book_shelves(shelves_, old_id, identity);
        reader::save_shelves(shelves_path, shelves_);
        clear_ignored(identity);
        if (has_progress)
            std::remove(old_save.c_str());
        finish_import(identity);
        if (library_search_active_ && selected_filename() != identity)
        {
            exit_library_search();
            refresh_library(identity);
            update_cover();
        }
        notify("Book located. Your reading position and bookmarks are available.");
    }
    void App::tick_browser()
    {
        auto result = browser_.poll();
        if (!result)
        {
            if (browser_import_busy_)
            {
                const auto done = browser_.completed.load();
                if (done != browser_progress_)
                {
                    browser_progress_ = done;
                    redraw_ = true;
                }
            }
            return;
        }
        if (!importing_)
            return;
        redraw_ = true;
        ++folder_revision_;
        if (!result->importing)
        {
            browser_loading_ = false;
            browser_error_ = result->error;
            if (result->refresh)
            {
                std::unordered_map<std::string, reader::LibraryItem *> cached;
                for (auto &item : collection_entries_)
                    cached.emplace(item.filename, &item);
                for (const auto &item : result->items)
                {
                    const auto found = cached.find(item.filename);
                    if (!item.directory && found != cached.end())
                    {
                        invalidate_book_assets(*found->second);
                        *found->second = item;
                    }
                }
            }
            entries_ = std::move(result->items);
            order_ = std::move(result->order);
            ordered_sort_ = sort_;
            ordered_filter_ = filter_;
            ordered_query_ = library_query_;
            ordered_importing_ = true;
            library_order_dirty_ = false;
            restore_library_selection(result->restore);
            focus_memory_.erase(focus_key());
            return;
        }
        browser_import_busy_ = false;
        if (!result->saved)
        {
            browser_error_ = result->error;
            return;
        }
        const auto added = result->items.size();
        library_books_ = std::move(result->books);
        for (auto &item : result->items)
        {
            clear_ignored(item.filename);
            defer_thumbnail(item);
            collection_entries_.push_back(std::move(item));
        }
        const std::unordered_set<std::string> known(library_books_.begin(), library_books_.end());
        for (auto it = import_marks_.begin(); it != import_marks_.end();)
        {
            if (known.count(it->first))
                it = import_marks_.erase(it);
            else
                ++it;
        }
        if (added)
        {
            bookmarks_dirty_ = true;
            collection_dirty_ = true;
        }
        browser_error_ = std::to_string(added) + " imported, " + std::to_string(result->skipped) + " already in Library";
        if (result->failed)
            browser_error_ += ", " + std::to_string(result->failed) + " unavailable (selected for retry)";
        browser_error_ += ". Keep browsing or Back to finish.";
    }
    bool App::add_to_library(const std::string &filename)
    {
        if (!library_writable_)
        {
            message_ = "Library index is unreadable. Restore library.txt before adding books.";
            return false;
        }
        if (std::find(library_books_.begin(), library_books_.end(), filename) != library_books_.end())
        {
            notify("Already in your library.");
            return true;
        }
        auto updated = library_books_;
        updated.push_back(filename);
        if (!reader::save_library(library_path, updated))
        {
            message_ = "Could not save library. Check free storage.";
            return false;
        }
        library_books_ = std::move(updated);
        collection_dirty_ = true;
        if (!importing_)
            scan();
        for (const auto &item : entries_)
            if (item.filename == filename)
            {
                defer_thumbnail(item);
                break;
            }
        notify("Added to library.");
        return true;
    }
    void App::scan(const std::string &restore, bool force_refresh, bool startup)
    {
        const reader::perf::Scope timing(reader::perf::Event::Scan);
        const auto keep = restore.empty() ? selected_filename() : restore;
        release_image();
        order_.clear();
        bookmarks_dirty_ = true;
        library_order_dirty_ = true;
        message_.clear();
        if (importing_)
        {
            // The browser owns a temporary list. Keep the collection and its
            // progress alive so canceling import needs no metadata reload.
            if (!collection_suspended_)
            {
                collection_entries_ = std::move(entries_);
                collection_suspended_ = true;
            }
            entries_.clear();
            browser_error_.clear();
            browser_loading_ = true;
            browser_.list(current_folder_, keep, force_refresh ? library_books_ : std::vector<std::string>{}, load_library_item);
        }
        else
        {
            if (collection_suspended_)
            {
                entries_ = std::move(collection_entries_);
                collection_suspended_ = false;
            }
            const std::unordered_set<std::string> membership(library_books_.begin(), library_books_.end());
            entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const reader::LibraryItem &item)
                                          {
            if(item.guide || membership.count(item.filename))return false;
            invalidate_book_assets(item);return true; }),
                           entries_.end());
            std::unordered_set<std::string> known;
            for (const auto &item : entries_)
                known.insert(item.filename);
            std::size_t loaded = 0;
            auto last_progress = sceKernelGetProcessTimeWide();
            for (const auto &filename : library_books_)
            {
                if (known.count(filename))
                    continue;
                reader::LibraryItem item;
                item.filename = filename;
                item.path = reader::library_book_path(filename, books_directory);
                item.title = reader::title_from_filename(filename.substr(filename.find_last_of('/') + 1));
                SceIoStat state{};
                item.missing = sceIoGetstat(item.path.c_str(), &state) < 0 || !SCE_S_ISREG(state.st_mode);
                if (item.missing)
                    item.error = reader::is_online_book(filename) ? "File missing. Restore it to its imported location."
                                                                  : "File missing. Locate it to keep your reading progress.";
                load_library_item(item);
                entries_.push_back(std::move(item));
                ++loaded;
                if (startup)
                {
                    const auto now = sceKernelGetProcessTimeWide();
                    // Keep large libraries responsive without adding a frame per book.
                    if (now - last_progress >= 100000)
                    {
                        draw_startup(0.25f + 0.4f * loaded / library_books_.size(),
                                     "Reading book metadata (" + std::to_string(loaded) + "/" + std::to_string(library_books_.size()) + ")");
                        last_progress = now;
                    }
                }
            }
            if (!library_writable_)
                message_ = "Library index is unreadable. Restore library.txt from backup.";
        }
        // Bundled guide is shown when enabled in Settings -> Library -> Welcome guide.
        if (!importing_)
        {
            if (settings_.show_welcome_guide)
            {
                if (std::none_of(entries_.begin(), entries_.end(), [](const reader::LibraryItem &item)
                                 { return item.guide; }))
                {
                    reader::LibraryItem guide;
                    guide.filename = "@welcome";
                    guide.title = "Welcome to NovelReader";
                    guide.path = "app0:/welcome.txt";
                    guide.guide = true;
                    load_library_item(guide);
                    entries_.push_back(std::move(guide));
                }
            }
            else
            {
                entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [](const reader::LibraryItem &item)
                                              { return item.guide; }),
                               entries_.end());
            }
        }
        if (!importing_)
            collection_dirty_ = false;
        refresh_library(keep);
        if (!library_initialized_ && !importing_)
        {
            const auto recent = reader::ui::recent_book(entries_);
            if (recent < entries_.size())
                restore_library_selection(entries_[recent].filename);
            library_initialized_ = true;
        }
        update_cover();
    }
    void App::sync_welcome_guide()
    {
        if (importing_)
            return;
        const auto keep = selected_filename();
        bool changed = false;
        if (settings_.show_welcome_guide)
        {
            if (std::none_of(entries_.begin(), entries_.end(), [](const reader::LibraryItem &item)
                             { return item.guide; }))
            {
                reader::LibraryItem guide;
                guide.filename = "@welcome";
                guide.title = "Welcome to NovelReader";
                guide.path = "app0:/welcome.txt";
                guide.guide = true;
                load_library_item(guide);
                entries_.push_back(std::move(guide));
                changed = true;
            }
        }
        else
        {
            const auto before = entries_.size();
            entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [](const reader::LibraryItem &item)
                                          { return item.guide; }),
                           entries_.end());
            changed = entries_.size() != before;
        }
        if (changed)
        {
            bookmarks_dirty_ = true;
            highlights_dirty_ = true;
            ++folder_revision_;
            refresh_library(keep);
            update_cover();
        }
    }
    void App::invalidate_book_assets(const reader::LibraryItem &item)
    {
        ++library_assets_revision_;
        thumbnail_generation_.erase(item.path);
        covers_.erase(std::remove_if(covers_.begin(), covers_.end(), [&](const CoverTexture &cover)
                                     { return cover.key == item.path; }),
                      covers_.end());
        const auto prefix = item.path + ":";
        bookmark_previews_.erase(std::remove_if(bookmark_previews_.begin(), bookmark_previews_.end(), [&](const BookmarkPreview &preview)
                                                { return preview.key.compare(0, prefix.size(), prefix) == 0; }),
                                 bookmark_previews_.end());
    }
    void App::load_library_item(reader::LibraryItem &item)
    {
        item.progress = reader::load_progress(reader::progress_path(progress_directory, item.filename));
        item.online = false;
        item.new_chapters = 0;
        item.unread_chapters = 0;
        if (item.error.empty() && (reader::is_epub_book(item.filename) || reader::is_online_book(item.filename)))
        {
            reader::Publication metadata;
            if (reader::open_publication(item.path, metadata, item.error))
            {
                if (metadata.online)
                    reader::online::restore_progress(metadata, item.progress);
                item.title = metadata.title;
                item.author = metadata.author;
                item.cover_path = metadata.cover_path;
                item.chapters = metadata.chapters.size();
                item.online = metadata.online;
                item.new_chapters = metadata.new_chapters;
                if (item.online && item.chapters > 0)
                {
                    if (item.progress.percent == 100 && item.progress.chapter + 1 < item.chapters)
                        item.progress.percent = static_cast<int>(((item.progress.chapter + 1) * 100) / item.chapters);
                    if (item.progress.percent == 100 && item.progress.chapter + 1 >= item.chapters)
                        item.unread_chapters = 0;
                    else if (!reader::reading_started(item.progress))
                        item.unread_chapters = item.chapters;
                    else
                        item.unread_chapters = item.chapters > item.progress.chapter + 1 ? item.chapters - item.progress.chapter - 1 : 0;
                }
            }
        }
    }
    void App::draw_library() const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        if (importing_)
        {
            const bool locating = !relink_filename_.empty();
            heading(locating ? "Locate file" : "Import books", current_folder_.empty() ? "Storage devices" : current_folder_);
            const auto first = browser_first_;
            for (auto i = first; i < order_.size() && i < first + list_page; ++i)
            {
                const auto &item = entries_[order_[i]];
                const bool marked = import_marks_.count(item.filename) > 0;
                const bool imported = std::find(library_books_.begin(), library_books_.end(), item.filename) != library_books_.end();
                const auto folder_subtitle = [&]() -> std::string
                {
                    if (!item.directory)
                        return imported ? "Already in Library"
                               : marked ? "Selected for import"
                               : locating ? std::string(confirm_label()) + " to locate"
                                          : std::string("Book  ·  ") + confirm_label() + " to select";
                    if (item.path == "ux0:/")
                        return "Main storage (Memory Card / SD2Vita)";
                    if (item.path == "uma0:/")
                        return "USB / Secondary storage";
                    if (item.path == "imc0:/")
                        return "Internal memory";
                    if (item.path == "grw0:/")
                        return "Game card storage";
                    return "Folder";
                };
                const int ry = reader::ui::library_top + static_cast<int>(i - first) * reader::ui::library_pitch;
                const bool sel = i == selected_;
                card(reader::ui::list_left, ry, reader::ui::list_right - reader::ui::list_left,
                     reader::ui::library_row_height, sel ? CardStyle::Elevated : CardStyle::Standard, sel, 10);
                if (item.directory)
                {
                    icon(Icon::Folder, 52, ry + 38, t.accent, 1.1f);
                }
                else if (locating)
                {
                    icon(Icon::Book, 52, ry + 38, t.accent, 1.05f);
                }
                else
                {
                    rounded(40, ry + 26, 24, 24, marked ? t.accent : t.border, 5);
                    rounded(42, ry + 28, 20, 20, marked ? mix(t.accent_soft, t.accent, 0.55f) : t.surface, 4);
                    if (marked)
                        icon(Icon::Check, 52, ry + 38, color(255, 255, 255), 0.92f);
                }
                const std::string display_name = item.directory ? item.title + "/" : item.path.substr(item.path.find_last_of('/') + 1);
                text(78, ry + 31, t.text, 0.98f, display_name, 730, sel ? reader::FontRole::Heading : reader::FontRole::Interface);
                text(78, ry + 59, imported ? t.success : marked ? t.accent : t.muted, 0.80f, folder_subtitle(), 730);
                if (item.directory && reader::is_storage_root_path(item.path))
                {
                    const std::string tag = item.title;
                    const int bw = fonts_.width(reader::FontRole::Heading, 17, tag) + 18;
                    pill(reader::ui::list_right - 16 - bw, ry + 26, bw, 24, mix(t.surface, t.accent_soft, 0.55f), t.accent);
                    fonts_.draw(reader::FontRole::Heading, 17, reader::ui::list_right - 16 - bw + 9, ry + 43, t.text, tag);
                }
                else if (!item.directory && imported)
                {
                    pill(reader::ui::list_right - 104, ry + 26, 88, 24, mix(t.surface, t.success, 0.2f), t.success);
                    fonts_.draw(reader::FontRole::Heading, 17, reader::ui::list_right - 95, ry + 43, t.success, "In Library");
                }
            }
            if (order_.empty())
            {
                card(160, 206, 640, 140, CardStyle::Recessed, false, 12);
                text(200, 282, t.muted, 0.92f, browser_loading_ ? "Loading folder..." : "No visible supported books or folders.", 560);
            }
            const auto status = browser_import_busy_
                                    ? (browser_.scanning.load()
                                           ? std::string("Scanning subfolders...")
                                           : "Importing " + std::to_string(browser_.completed.load()) + " / " + std::to_string(browser_.total.load()))
                                    : browser_error_.empty()
                                          ? (locating ? "Select the moved or renamed book." : std::to_string(import_marks_.size()) + " selected  ·  " + confirm_label() + ": open/select, Square: import")
                                          : browser_error_;
            text(24, 477, browser_error_.empty() ? t.muted : t.warning, 0.7f, status, 912);
            const std::string counter = std::to_string(order_.empty() ? 0 : selected_ + 1) + " / " + std::to_string(order_.size());
            const int cw = fonts_.width(reader::FontRole::Interface, 18, counter) + 18;
            pill(reader::ui::list_right - cw, 82, cw, 26, mix(t.surface, t.surface_raised, 0.6f), t.border);
            fonts_.draw(reader::FontRole::Interface, 18, reader::ui::list_right - cw + 9, 101, t.muted, counter);
            if (order_.size() > list_page)
            {
                const float height = std::max(12.f, 316.f * list_page / order_.size());
                const float y = 144 + (316 - height) * first / (order_.size() - list_page);
                rounded(946, 144, 4, 316, t.border, 2);
                rounded(946, static_cast<int>(y), 4, static_cast<int>(height), t.accent, 2);
            }
            return;
        }
        const char *filters[] = {"All books", "Reading", "Finished"};
        text(220, 44, t.text, 1.23f, "Library", 200, reader::FontRole::Heading);
        const std::string total_badge = std::to_string(entries_.size()) + (entries_.size() == 1 ? " book" : " books");
        const int tbw = fonts_.width(reader::FontRole::Heading, 18, total_badge) + 18;
        pill(336, 24, tbw, 25, t.surface, t.border);
        fonts_.draw(reader::FontRole::Heading, 18, 345, 42, t.muted, total_badge);
        // Filter / Shelf / Search pill chips row (y = 60..84)
        int chip_x = 220;
        const int chip_limit = 752;
        const auto draw_chip = [&](const std::string &label, bool accented)
        {
            const int max_w = chip_limit - chip_x;
            if (max_w < 54)
                return;
            const std::string clipped = fit(label, 0.74f, max_w - 20, reader::FontRole::Interface);
            const int cw = std::min(max_w, fonts_.width(reader::FontRole::Interface, 19, clipped) + 20);
            pill(chip_x, 59, cw, 26, accented ? t.accent_soft : t.surface,
                 accented ? t.accent : t.border, accented);
            fonts_.draw(reader::FontRole::Interface, 19, chip_x + 10, 78, accented ? t.text : t.muted, clipped);
            chip_x += cw + 8;
        };
        draw_chip(filters[static_cast<int>(filter_)], filter_ != reader::LibraryFilter::All);
        if (!active_shelf_.empty())
            draw_chip("Shelf: " + active_shelf_, true);
        if (library_search_active_)
            draw_chip("Search: " + library_query_, true);
        const char *sort_names[] = {"A-Z", "Recent", "Progress"};
        draw_chip(std::string("Sort: ") + sort_names[static_cast<int>(sort_)], false);
        divider(220, 94, 716, false, t.border);

        const auto layout = current_library_layout();
        const auto add = reader::ui::library_action(0);
        const auto focus = focus_memory_.find(focus_key());
        const bool add_focused = focus != focus_memory_.end() && focus->second == 200 && menu_.empty() && !feedback_active();
        reader::visual::button(add.x, add.y, add.width, add.height,
                               add_focused ? ButtonState::Focused : ButtonState::Normal, ButtonStyle::Primary);
        const int add_cy = add.y + add.height / 2;
        icon(Icon::Plus, add.x + 24, add_cy, t.text, 0.95f);
        text(add.x + 40, add_cy + 8, t.text, 0.88f, "Add Book", add.width - 52, reader::FontRole::Heading);
        const int focused_book = can_drag_library() && focus != focus_memory_.end() ? focus->second - 1000 : -1;
        vita2d_enable_clipping();
        vita2d_set_clip_rectangle(220, reader::ui::grid_top, 936, reader::ui::grid_bottom);
        for (auto i = library_first(); i < library_end(); ++i)
        {
            const auto box = layout.item_rect(static_cast<int>(i), library_scroll_drawn_);
            const auto &item = entries_[order_[i]];
            const bool is_focused = static_cast<int>(i) == focused_book;
            if (layout.list)
            {
                card(box.x, box.y, box.width, box.height, is_focused ? CardStyle::Elevated : CardStyle::Standard, false, 8);
                draw_cover(item, box.x + 10, box.y + 7, 48, layout.cover_height);
                const int title_max_w = 464;
                const unsigned title_px = 24;
                const int full_title_w = fonts_.width(reader::FontRole::Heading, title_px, item.title);
                if (is_focused && full_title_w > title_max_w)
                {
                    const auto now = sceKernelGetProcessTimeWide();
                    if (list_marquee_key_ != item.filename)
                    {
                        list_marquee_key_ = item.filename;
                        list_marquee_started_ = now;
                    }
                    const int dx = reader::ui::marquee_offset(full_title_w - title_max_w, now >= list_marquee_started_ ? now - list_marquee_started_ : 0);
                    const int clip_top = std::max(box.y, reader::ui::grid_top);
                    const int clip_bottom = std::min(box.y + box.height, reader::ui::grid_bottom);
                    if (clip_bottom > clip_top)
                    {
                        vita2d_set_clip_rectangle(box.x + 72, clip_top, box.x + 72 + title_max_w, clip_bottom);
                        fonts_.draw(reader::FontRole::Heading, title_px, box.x + 72 - dx, box.y + 28, t.text, item.title);
                        vita2d_set_clip_rectangle(220, reader::ui::grid_top, 936, reader::ui::grid_bottom);
                    }
                }
                else
                {
                    if (is_focused)
                        list_marquee_key_.clear();
                    text(box.x + 72, box.y + 28, t.text, 0.92f, item.title, title_max_w, reader::FontRole::Heading);
                }
                const std::string fmt = reader::is_online_book(item.filename) ? "ONLINE" : reader::is_epub_book(item.filename) ? "EPUB"
                                                                                                                                : "TXT";
                const int fw = fonts_.width(reader::FontRole::Heading, 16, fmt) + 12;
                pill(box.x + 72, box.y + 36, fw, 20, t.accent_soft, t.border);
                fonts_.draw(reader::FontRole::Heading, 16, box.x + 78, box.y + 52, t.accent, fmt);
                int meta_x = box.x + 72 + fw + 8;
                if (item.online && (item.new_chapters > 0 || item.unread_chapters > 0))
                {
                    const bool has_new = item.new_chapters > 0;
                    const std::string btxt = has_new
                                                 ? ("+" + std::to_string(item.new_chapters) + " new")
                                                 : (std::to_string(item.unread_chapters) + " unread");
                    const int bw = fonts_.width(reader::FontRole::Heading, 15, btxt) + 12;
                    pill(meta_x, box.y + 36, bw, 20, has_new ? t.accent : t.surface_raised, has_new ? t.accent : t.border);
                    fonts_.draw(reader::FontRole::Heading, 15, meta_x + 6, box.y + 51, has_new ? color(255, 255, 255) : t.muted, btxt);
                    meta_x += bw + 8;
                }
                std::string line2 = item.author.empty() ? (item.guide ? "Built-in guide" : "Local book") : item.author;
                if (item.chapters > 1 || reader::is_epub_book(item.filename) || reader::is_online_book(item.filename))
                    line2 += "  ·  " + std::to_string(item.chapters) + " ch";
                text(meta_x, box.y + 52, t.muted, 0.78f, line2, std::max(40, box.x + 536 - meta_x));
                std::string line3;
                unsigned line3_color = t.muted;
                if (!item.error.empty())
                {
                    line3 = item.error;
                    line3_color = t.warning;
                }
                else
                {
                    const auto tags = reader::book_shelves(shelves_, item.filename);
                    if (!tags.empty())
                    {
                        line3 = "Shelves: ";
                        for (std::size_t tg = 0; tg < tags.size(); ++tg)
                        {
                            if (tg)
                                line3 += ", ";
                            line3 += tags[tg];
                        }
                    }
                    else if (item.progress.last_read)
                    {
                        const auto stamp = static_cast<std::time_t>(item.progress.last_read);
                        const auto *date = std::localtime(&stamp);
                        char buffer[32]{};
                        if (date && std::strftime(buffer, sizeof(buffer), "%b %d", date))
                            line3 = std::string("Last read ") + buffer;
                    }
                    else
                        line3 = "Not yet opened";
                }
                text(box.x + 72, box.y + 72, line3_color, 0.65f, line3, 464);
                const std::string status = item.progress.percent == 100
                                               ? "Finished"
                                               : item.progress.percent >= 0
                                                     ? std::to_string(item.progress.percent) + "% read"
                                                     : "Not started";
                text(box.x + 556, box.y + 31, item.progress.percent == 100 ? t.success : t.text, 0.74f, status, 144, reader::FontRole::Heading);
                progress(box.x + 556, box.y + 43, 144, std::max(0, item.progress.percent) / 100.f, 5);
                std::string badge;
                if (const auto marks = item.progress.bookmark_count())
                    badge = std::to_string(marks) + (marks == 1 ? " bookmark" : " bookmarks");
                else if (item.chapters > 1 && reader::reading_started(item.progress))
                    badge = "Ch. " + std::to_string(item.progress.chapter + 1) + " / " + std::to_string(item.chapters);
                if (!badge.empty())
                    text(box.x + 556, box.y + 71, t.muted, 0.64f, badge, 144);
            }
            else
            {
                // Frameless Flat 2.0 cover grid — no double-framed outer card.
                if (is_focused && layout.show_titles)
                    rounded(box.x, box.y, box.width, box.height, t.surface, 8);
                draw_cover(item, box.x, box.y, box.width, layout.cover_height, is_focused);
                if (layout.show_titles)
                {
                    const auto title = ui_wrap(item.title, box.width - 12, layout.title_pixels, reader::FontRole::Heading);
                    for (std::size_t line = 0; line < std::min<std::size_t>(title.size(), 2); ++line)
                    {
                        const auto label = title[line].text + (line == 1 && title.size() > 2 ? "..." : "");
                        text(box.x + 6, box.y + layout.title_offset_y + static_cast<int>(line) * layout.title_line_pitch,
                             t.text, static_cast<float>(layout.title_pixels) / 26.f, label, box.width - 12, reader::FontRole::Heading);
                    }
                    const bool done = item.progress.percent == 100;
                    text(box.x + 6, box.y + layout.meta_offset_y, done ? t.success : t.muted, layout.meta_scale,
                         done ? "Finished" : item.progress.percent >= 0 ? std::to_string(item.progress.percent) + "% read" : "Not started", box.width - 12);
                }
                else if (item.progress.percent > 0)
                {
                    vita2d_draw_rectangle(box.x + 2, box.y + box.height - 10, box.width - 4, 8, 0xd40c0a14u);
                    progress(box.x + 5, box.y + box.height - 8, box.width - 10, item.progress.percent / 100.f, 4);
                }
            }
            if (is_focused)
                focus_ring(static_cast<float>(box.x + 2), static_cast<float>(box.y + 2),
                           static_cast<float>(box.width - 4), static_cast<float>(box.height - 4), 7.f);
        }
        vita2d_disable_clipping();
        const int content_height = layout.content_height(order_.size());
        const int viewport = reader::ui::grid_bottom - reader::ui::grid_top;
        if (content_height > viewport)
        {
            const int thumb = std::max(24, viewport * viewport / content_height);
            const int offset = library_scroll_drawn_ * (viewport - thumb) / (content_height - viewport);
            rounded(946, reader::ui::grid_top, 4, viewport, t.border, 2);
            rounded(946, reader::ui::grid_top + offset, 4, thumb, t.accent, 2);
        }
        if (order_.empty())
        {
            card(268, 176, 620, 232, CardStyle::Recessed, false, 8);
            icon(Icon::Library, 578, 224, t.accent, 2.0f);
            const std::string heading_msg = library_query_.empty() && filter_ == reader::LibraryFilter::All && active_shelf_.empty()
                                                ? "A new story starts here."
                                                : "No matching books.";
            const int hw = fonts_.width(reader::FontRole::Heading, 26, heading_msg);
            fonts_.draw(reader::FontRole::Heading, 26, 578 - hw / 2, 276, t.text, heading_msg);
            const std::string sub_msg = "Add a book from storage, Wi-Fi upload, or online novels.";
            const int sw = fonts_.width(reader::FontRole::Interface, 20, sub_msg);
            fonts_.draw(reader::FontRole::Interface, 20, 578 - sw / 2, 308, t.muted, sub_msg);
            if (!library_query_.empty() || filter_ != reader::LibraryFilter::All || !active_shelf_.empty())
                button({410, 328, 336, 48}, {library_search_active_ ? "Clear search" : "Show all books", 0, Command::ClearSearch}, false, true);
        }
    }
    void App::draw_book() const
    {
        if (order_.empty())
            return;
        draw_book_details(entries_[order_[selected_]], false);
    }
    void App::draw_book_details(const reader::LibraryItem &item, bool online) const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        const auto cover = reader::ui::details_cover();
        draw_cover(item, cover.x, cover.y, cover.width, cover.height);
        const auto title = ui_wrap(item.title, 408, 30, reader::FontRole::Heading);
        int y = 90;
        for (std::size_t i = 0; i < std::min<std::size_t>(title.size(), 3); ++i)
        {
            text(288, y, t.text, 1.15f, title[i].text, 408, reader::FontRole::Heading);
            y += 34;
        }
        const auto type = online ? "Online" : reader::is_epub_book(item.filename) ? "EPUB"
                                                                                  : "TXT";
        text(288, y + 2, t.muted, 0.82f, item.author.empty() ? (online ? "Online novel" : "Local book") : item.author, 408);

        const auto area = details_description(item.title, online);
        if (area.height >= 40)
            card(area.x - 8, area.y - 2, area.width + 16, area.height + 12, CardStyle::Recessed, false, 8);
        const auto description = item.error.empty() ? "Your place is saved automatically. Settle in and enjoy your next chapter." : item.error;
        const auto rows = online ? description_lines() : ui_wrap(description, area.width, 22, reader::FontRole::Interface);
        const auto first = online ? std::min(description_row_, rows.size()) : 0;
        const auto visible = online ? description_visible() : static_cast<std::size_t>(area.height / 26);
        for (std::size_t i = first; i < rows.size() && i < first + visible; ++i)
            text(area.x, area.y + 22 + static_cast<int>(i - first) * 26, item.error.empty() ? t.text : t.warning, 22.f / 26, rows[i].text, area.width);
        if (online && rows.size() > visible)
            text(area.x, area.y + area.height + 2, t.muted, 0.68f, "Up/Down: scroll description", area.width);

        const auto read_label = (online ? online_started_ : reader::reading_started(item.progress)) ? "Continue Reading" : "Start Reading";
        button(reader::ui::details_primary(online), !online && can_locate(item) ? Action{"Locate file", 0, Command::LocateBook}
                                                                                : Action{read_label, 0, online ? Command::ReadOnline : Command::Button, item.error.empty()},
               false, true);
        if (online)
        {
            button(reader::ui::details_secondary(true), {"Chapters", 0, Command::OnlineContents, item.error.empty()});
            button(reader::ui::details_utility(0), {"Download all", 0, Command::DownloadAll});
            button(reader::ui::details_utility(1), {"Refresh chapters", SCE_CTRL_TRIANGLE});
        }
        else
            button(reader::ui::details_secondary(false), {"Chapters", 0, Command::LocalContents, item.error.empty()});

        // Right-side Flat 2.0 metadata sidebar
        card(710, 72, 226, 380, CardStyle::Standard, false, 8);
        text(728, 105, t.muted, 0.78f, "Progress", 110);
        const std::string pct_s = std::to_string(std::max(0, item.progress.percent)) + "%";
        const int pw = fonts_.width(reader::FontRole::Heading, 22, pct_s);
        fonts_.draw(reader::FontRole::Heading, 22, 918 - pw, 105, item.progress.percent == 100 ? t.success : t.accent, pct_s);
        progress(728, 120, 190, std::max(0, item.progress.percent) / 100.f, 5);
        divider(728, 146, 190, false, t.border);
        text(728, 174, t.muted, 0.76f, "Last Read", 188);
        std::string last = "Not started";
        if (item.progress.last_read)
        {
            const auto stamp = static_cast<std::time_t>(item.progress.last_read);
            const auto *date = std::localtime(&stamp);
            char buffer[48]{};
            if (date)
            {
                std::strftime(buffer, sizeof(buffer), "%b %d, %I:%M %p", date);
                last = buffer;
            }
        }
        text(728, 200, t.text, 0.80f, last, 188);
        text(728, 240, t.muted, 0.76f, "Chapters", 188);
        text(728, 268, t.text, 0.92f, std::to_string(item.chapters), 188, reader::FontRole::Heading);
        text(730, 308, t.muted, 0.76f, online ? "Available offline" : "Format", 188);
        text(730, 336, t.accent, 0.88f, online ? std::to_string(offline_count_) : type, 188, reader::FontRole::Heading);
        divider(728, 356, 190, false, t.border);
        if (online)
        {
            const std::string lib_str = in_library() ? "In Library" : "Not Saved";
            const int lw = fonts_.width(reader::FontRole::Heading, 17, lib_str) + 18;
            pill(728, 376, lw, 25, in_library() ? mix(t.surface, t.success, 0.22f) : t.surface_raised, in_library() ? t.success : t.border);
            fonts_.draw(reader::FontRole::Heading, 17, 737, 394, in_library() ? t.success : t.muted, lib_str);
        }
        else
        {
            const auto tags = reader::book_shelves(shelves_, item.filename);
            if (!tags.empty())
            {
                text(728, 380, t.muted, 0.64f, "Shelves", 188);
                int tx = 728, ty = 390;
                for (std::size_t i = 0; i < std::min<std::size_t>(2, tags.size()); ++i)
                {
                    const std::string tag = fit(tags[i], 0.62f, 168, reader::FontRole::Interface);
                    const int tw = fonts_.width(reader::FontRole::Interface, 16, tag) + 16;
                    if (tx + tw > 920 && i > 0)
                    {
                        tx = 728;
                        ty += 26;
                    }
                    pill(tx, ty, tw, 22, t.accent_soft, t.accent);
                    fonts_.draw(reader::FontRole::Interface, 16, tx + 8, ty + 16, t.text, tag);
                    tx += tw + 6;
                }
            }
            text(24, 476, t.muted, 0.64f, item.filename, 880);
        }
    }
    void App::draw_settings_library_preview(const reader::ui::Rect &box) const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        text(box.x + 2, box.y - 10, t.muted, 0.74f, "Library layout preview", box.width);
        card(box.x, box.y, box.width, box.height, CardStyle::Recessed, false, 12);
        const bool is_list = settings_.library_view == static_cast<int>(reader::LibraryViewMode::List);
        const int pad = 14;
        const int inner_x = box.x + pad, inner_y = box.y + pad;
        const int inner_w = box.width - 2 * pad, inner_h = box.height - 2 * pad;
        if (is_list)
        {
            for (int r = 0; r < 4; ++r)
            {
                const int ry = inner_y + r * 72;
                if (ry + 62 > inner_y + inner_h)
                    break;
                card(inner_x, ry, inner_w, 62, CardStyle::Standard, r == 0, 8);
                procedural_cover_bg(inner_x + 8, ry + 7, 34, 48, static_cast<std::uint32_t>(r * 19 + 3));
                rounded(inner_x + 52, ry + 14, 120 - (r % 2) * 24, 9, t.text, 4);
                rounded(inner_x + 52, ry + 30, 88, 6, t.muted, 3);
                progress(inner_x + 52, ry + 45, inner_w - 64, (r == 0 ? 0.68f : r == 1 ? 1.0f : r == 2 ? 0.25f : 0.0f), 4);
            }
        }
        else
        {
            const int cols = settings_.library_grid_size == static_cast<int>(reader::LibraryGridSize::Large) ? 3
                             : settings_.library_grid_size == static_cast<int>(reader::LibraryGridSize::Compact) ? 5
                                                                                                                  : 4;
            const bool titles = settings_.library_show_titles;
            const int gap = 8;
            const int cell_w = (inner_w - gap * (cols - 1)) / cols;
            const int cover_h = std::min(108, static_cast<int>(cell_w * 1.38f));
            const int cell_h = cover_h + (titles ? 28 : 0);
            const int rows = std::max(1, std::min(3, (inner_h + gap) / (cell_h + gap)));
            for (int r = 0; r < rows; ++r)
            {
                for (int c = 0; c < cols; ++c)
                {
                    const int cx = inner_x + c * (cell_w + gap);
                    const int cy = inner_y + r * (cell_h + gap);
                    if (cy + cell_h > inner_y + inner_h)
                        break;
                    cover_frame(cx, cy, cell_w, cover_h, 5, r == 0 && c == 0);
                    procedural_cover_bg(cx + 1, cy + 1, cell_w - 2, cover_h - 2, static_cast<std::uint32_t>((r * cols + c) * 7 + 1));
                    if (titles)
                    {
                        rounded(cx + 2, cy + cover_h + 6, std::max(10, cell_w - 6), 6, t.text, 3);
                        rounded(cx + 2, cy + cover_h + 16, std::max(8, cell_w * 2 / 3), 5, t.muted, 2);
                    }
                    else
                    {
                        progress(cx + 4, cy + cover_h - 7, std::max(8, cell_w - 8), ((r * cols + c) % 3 + 1) * 0.28f, 3);
                    }
                }
            }
        }
        const std::string caption = is_list ? "List view · Detailed rows"
                                            : (settings_.library_grid_size == 0 ? "3 cols" : settings_.library_grid_size == 2 ? "5 cols" : "4 cols") +
                                                  std::string(settings_.library_show_titles ? " · Titles on" : " · Covers only");
        const int cw = fonts_.width(reader::FontRole::Interface, 17, caption);
        fonts_.draw(reader::FontRole::Interface, 17, box.x + (box.width - cw) / 2, box.y + box.height - 10, t.muted, caption);
    }
    void App::draw_settings_system_preview(const reader::ui::Rect &box) const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        text(box.x + 2, box.y - 10, t.muted, 0.74f,
             std::string("Vita hardware · Sounds ") + (settings_.ui_sounds ? "On" : "Off"), box.width);
        card(box.x, box.y, box.width, box.height, CardStyle::Recessed, false, 12);
        const int px = box.x + 16, pw = box.width - 32;
        // 1. Mini status bar preview
        text(px, box.y + 30, t.muted, 0.68f, "Status strip", pw);
        card(px, box.y + 38, pw, 36, CardStyle::Standard, false, 8);
        if (settings_.status_bar == static_cast<int>(reader::StatusBarMode::Off))
        {
            text(px + 12, box.y + 62, t.muted, 0.70f, "Hidden on all screens", pw - 24);
        }
        else if (settings_.status_bar_position == static_cast<int>(reader::StatusBarPosition::BottomSplit))
        {
            battery_icon(px + 10, box.y + 56, 84, false, t.muted);
            const std::string pct = "42%";
            const int pct_w = fonts_.width(reader::FontRole::Heading, 16, pct);
            fonts_.draw(reader::FontRole::Heading, 16, px + (pw - pct_w) / 2, box.y + 62, t.accent, pct);
            fonts_.draw(reader::FontRole::Interface, 16, px + pw - 48, box.y + 62, t.text, "12:30");
        }
        else
        {
            const char *pos_short[] = {"Top-R", "Top-L", "Bot-L", "Bot-R", "Split"};
            const int pos_idx = std::max(0, std::min(reader::status_bar_position_count - 1, settings_.status_bar_position));
            text(px + 12, box.y + 62, t.accent, 0.68f, pos_short[pos_idx], 80, reader::FontRole::Heading);
            wifi_icon(px + pw - 96, box.y + 56, true, t.muted);
            battery_icon(px + pw - 70, box.y + 56, 84, false, t.muted);
            fonts_.draw(reader::FontRole::Interface, 16, px + pw - 42, box.y + 62, t.text, "12:30");
        }
        // 2. Confirm / Cancel assignment preview
        text(px, box.y + 102, t.muted, 0.68f, "Confirm / Cancel buttons", pw);
        card(px, box.y + 110, pw, 52, CardStyle::Standard, false, 8);
        const bool swap_o = settings_.confirm_button == static_cast<int>(reader::ConfirmButtonMode::Circle) ||
                            (settings_.confirm_button == static_cast<int>(reader::ConfirmButtonMode::Auto) && system_circle_confirm_);
        controller_icon_scaled(swap_o ? ControllerButton::Circle : ControllerButton::Cross, px + 14, box.y + 136, 0.85f, t.text);
        text(px + 46, box.y + 142, t.text, 0.72f, "Confirm", 82);
        controller_icon_scaled(swap_o ? ControllerButton::Cross : ControllerButton::Circle, px + 136, box.y + 136, 0.85f, t.muted);
        text(px + 168, box.y + 142, t.muted, 0.72f, "Cancel", 82);
        // 3. Rear touchpad zone preview
        text(px, box.y + 190, t.muted, 0.68f, "Rear touchpad zones", pw);
        card(px, box.y + 198, pw, 108, CardStyle::Standard, false, 14);
        const int rx = px + 18, ry = box.y + 214, rw = pw - 36, rh = 76;
        rounded(rx, ry, rw, rh, mix(t.bg_top, t.surface, 0.6f), 10);
        const bool rear_on = settings_.rear_touch != static_cast<int>(reader::RearTouchMode::Off);
        const bool rear_rev = settings_.rear_touch == static_cast<int>(reader::RearTouchMode::Reversed);
        if (rear_on)
        {
            const int zw = rw * 32 / 100;
            rounded(rx + 6, ry + 8, zw, rh - 16, mix(t.surface, t.accent_soft, 0.75f), 6);
            rounded(rx + rw - 6 - zw, ry + 8, zw, rh - 16, mix(t.surface, t.accent_soft, 0.75f), 6);
            const std::string l_lbl = rear_rev ? "Next" : "Prev";
            const std::string r_lbl = rear_rev ? "Prev" : "Next";
            const int lw = fonts_.width(reader::FontRole::Heading, 16, l_lbl);
            const int rtw = fonts_.width(reader::FontRole::Heading, 16, r_lbl);
            fonts_.draw(reader::FontRole::Heading, 16, rx + 6 + (zw - lw) / 2, ry + rh / 2 + 6, t.text, l_lbl);
            fonts_.draw(reader::FontRole::Heading, 16, rx + rw - 6 - zw + (zw - rtw) / 2, ry + rh / 2 + 6, t.text, r_lbl);
        }
        else
        {
            const std::string off_msg = "Rear touch disabled";
            const int ow = fonts_.width(reader::FontRole::Interface, 17, off_msg);
            fonts_.draw(reader::FontRole::Interface, 17, rx + (rw - ow) / 2, ry + rh / 2 + 6, t.muted, off_msg);
        }
    }
    void App::draw_settings() const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        text(220, 44, t.text, 1.20f, "Settings", 400, reader::FontRole::Heading);

        // Flat segmented 4-category tab bar inside a recessed tray
        card(220, 62, 408, 36, CardStyle::Recessed, false, 8);
        const char *tab_names[reader::ui::settings_tab_count] = {"Reading", "Display", "Library", "System"};
        for (int tab = 0; tab < reader::ui::settings_tab_count; ++tab)
        {
            const auto tb = reader::ui::settings_tab_rect(tab);
            const bool active = tab == setting_tab_;
            if (active)
            {
                rounded(tb.x, tb.y, tb.width, tb.height, t.surface_raised, 6);
                rounded(tb.x + 12, tb.y + tb.height - 3, tb.width - 24, 2, t.accent, 1);
            }
            const int tw = fonts_.width(active ? reader::FontRole::Heading : reader::FontRole::Interface, 20, tab_names[tab]);
            fonts_.draw(active ? reader::FontRole::Heading : reader::FontRole::Interface, 20,
                        tb.x + (tb.width - tw) / 2, tb.y + 22, active ? t.text : t.muted, tab_names[tab]);
        }

        const char *names[] = {"Literata", "Atkinson", "Vita system"};
        const char *spacing[] = {"1.2", "1.5", "1.8"};
        const char *themes[] = {"Night", "Paper", "Sepia", "OLED", "OLED Night"};
        const char *ui_themes[] = {"Midnight", "True OLED", "Slate Indigo", "Warm Sepia", "Graphite", "Forest Sage"};
        const char *effects[] = {"Page Curl", "Slide and Fade", "None"};
        const char *margins[] = {"Narrow", "Normal", "Wide"};
        const char *status_bars[] = {"Standard", "Always", "Off"};
        const char *status_positions[] = {"Top right", "Top left", "Bottom left", "Bottom right", "Bottom split"};
        const char *confirms[] = {"Auto", "Cross", "Circle"};
        const char *rear_touches[] = {"Off", "Page turns", "Reversed"};
        const char *dimmer_labels[] = {"Off", "15%", "30%", "45%", "60%", "75%"};
        const char *warmth_labels[] = {"Off", "Warm", "Amber", "Deep"};
        const char *align_labels[] = {"Left", "Justified"};
        const char *indent_labels[] = {"Off", "Small", "Medium"};
        const char *para_space_labels[] = {"Tight", "Normal", "Relaxed"};
        const char *auto_scan_labels[] = {"Off", "On"};
        const char *lib_view_labels[] = {"Grid", "List"};
        const char *lib_grid_labels[] = {"3 columns", "4 columns", "5 columns"};
        const char *lib_titles_labels[] = {"Off", "On"};
        const char *layout_labels[] = {"Single page", "2-Col 3D book", "Portrait CCW", "Portrait CW", "Follow orient."};
        const char *hl_color_labels[] = {"Yellow", "Green", "Blue", "Pink"};
        const char *pitch_labels[] = {"Very low", "Low", "Normal", "High", "Very high"};
        const char *select_action_labels[] = {"Word selection", "Dictionary", "Go to bookmark"};
        const char *labels[] = {"Typeface", "Font size", "Line spacing", "Page theme", "Page effect", "Margins",
                                "Status bar", "Confirm button", "Rear touch", "Night dimmer", "Blue-light filter",
                                "Text alignment", "Paragraph indent", "Paragraph spacing", "Auto-scan books",
                                "Library view", "Library grid size", "Cover titles", "App theme", "Status position",
                                "Reading layout", "Auto-scroll speed", "Auto-scroll next ch.", "Highlight color",
                                "Sound effects", "Read aloud (TTS)", "TTS voice", "TTS pitch", "Online dictionary",
                                "Select button", "Welcome guide"};
        const char *help[] = {"Choose a built-in or custom .ttf/.otf typeface.", "Adjust the reading text size.",
                              "Adjust the space between lines.", "Choose a page color for comfortable reading.",
                              "Change the page-turn animation.", "Adjust the space on either side of the page.",
                              "Show clock, battery, chapter progress, and Wi-Fi status.",
                              "Match Vita system confirm button or override (applies immediately).",
                              "Tap left or right rear touchpad zones to turn pages.",
                              "Software screen dimmer for comfortable low-light reading.",
                              "Apply a warm amber tint to reduce blue light at night.",
                              "Align text to the left edge or justify both margins.",
                              "Indent the first line of each paragraph.",
                              "Adjust vertical spacing between paragraphs.",
                              "Automatically add new books placed in ux0:data/NovelReader/books/.",
                              "Display your Library as a cover grid or a detailed list.",
                              "Choose 3, 4, or 5 columns per row in Library grid view.",
                              "Show or hide book titles and progress below cover artwork.",
                              "Switch the app-wide interface color theme (preview updates live).",
                              "Place the Reader status bar in any corner or split across bottom.",
                              "Choose Single page, 2-Column 3D book, locked Portrait CCW/CW, or Follow orientation.",
                              "Adjust hands-free auto-scroll speed (1 = slow, 10 = fast).",
                              "Automatically advance to the next chapter when auto-scroll reaches the end.",
                              "Default highlighter color for new passage highlights.",
                              "Play subtle sound cues for navigation, page turns, and actions.",
                              "Enable or completely disable offline Read aloud (TTS) narration.",
                              "Select built-in SLT or a .flitevox voice in ux0:data/NovelReader/voices/.",
                              "Adjust narration voice pitch (applies to the next spoken sentence).",
                              "Look up definitions online when a word is not in local StarDict or cache.",
                              "Choose what the Select button does while reading.",
                              "Show or hide the built-in Welcome to NovelReader guide in Library."};
        const int tf_idx = typeface_index();
        const std::string typeface_name = tf_idx < 3 ? std::string(names[tf_idx])
                                                     : fonts_.custom_fonts()[static_cast<std::size_t>(tf_idx - 3)].name;
        const int v_idx = speech_voice_index();
        const std::string voice_name = (!speech_voices_.empty() && v_idx >= 0 && v_idx < static_cast<int>(speech_voices_.size()))
                                           ? speech_voices_[static_cast<std::size_t>(v_idx)].name
                                           : std::string("SLT (Built-in)");
        const int pitch_idx = std::max(0, std::min(4, settings_.speech_pitch - reader::speech_pitch_min));
        const std::string values[] = {typeface_name, std::to_string(reading_pixels()) + " px", spacing[settings_.spacing],
                                      themes[settings_.theme], effects[settings_.page_effect], margins[settings_.margin],
                                      status_bars[settings_.status_bar], confirms[settings_.confirm_button], rear_touches[settings_.rear_touch],
                                      dimmer_labels[std::max(0, std::min(reader::night_dimmer_max, settings_.night_dimmer))],
                                      warmth_labels[std::max(0, std::min(reader::blue_light_warmth_max, settings_.blue_light_warmth))],
                                      align_labels[std::max(0, std::min(1, settings_.text_align))],
                                      indent_labels[std::max(0, std::min(2, settings_.paragraph_indent))],
                                      para_space_labels[std::max(0, std::min(2, settings_.paragraph_spacing))],
                                      auto_scan_labels[settings_.auto_scan_books ? 1 : 0],
                                      lib_view_labels[std::max(0, std::min(1, settings_.library_view))],
                                      lib_grid_labels[std::max(0, std::min(2, settings_.library_grid_size))],
                                      lib_titles_labels[settings_.library_show_titles ? 1 : 0],
                                      ui_themes[std::max(0, std::min(reader::ui_theme_count - 1, settings_.ui_theme))],
                                      status_positions[std::max(0, std::min(reader::status_bar_position_count - 1, settings_.status_bar_position))],
                                      layout_labels[std::max(0, std::min(reader::reading_layout_count - 1, settings_.reading_layout))],
                                      std::to_string(std::max(reader::auto_scroll_speed_min, std::min(reader::auto_scroll_speed_max, settings_.auto_scroll_speed))) + " / 10",
                                      auto_scan_labels[settings_.auto_scroll_auto_advance ? 1 : 0],
                                      hl_color_labels[std::max(0, std::min(reader::highlight_color_count - 1, settings_.highlight_default_color))],
                                      auto_scan_labels[settings_.ui_sounds ? 1 : 0],
                                      auto_scan_labels[settings_.tts_enabled ? 1 : 0],
                                      voice_name,
                                      pitch_labels[pitch_idx],
                                      auto_scan_labels[settings_.dictionary_online ? 1 : 0],
                                      select_action_labels[std::max(0, std::min(reader::select_action_count - 1, settings_.select_action))],
                                      auto_scan_labels[settings_.show_welcome_guide ? 1 : 0]};

        card(220, 106, 408, 324, CardStyle::Standard, false, 8);
        const auto items = reader::ui::settings_tab_items(static_cast<reader::ui::SettingsTab>(setting_tab_));
        const int item_count = static_cast<int>(items.size());
        const int last = std::min(item_count, setting_first_ + reader::ui::settings_visible);
        for (int slot = setting_first_; slot < last; ++slot)
        {
            const int i = items[static_cast<std::size_t>(slot)];
            const auto box = reader::ui::settings_row(slot, setting_first_);
            const bool focused = setting_row_ == i;
            if (focused)
                rounded(box.x, box.y, box.width, box.height, t.surface_raised, 6);
            if (slot + 1 < last)
                divider(236, box.y + box.height + 1, 376, false, t.border);
            const auto tint = focused ? t.text : t.muted;
            text(238, box.y + 24, tint, 0.84f, labels[i], 224, focused ? reader::FontRole::Heading : reader::FontRole::Interface);
            if (i == 1 || i == 2 || i == 9 || i == 21)
            {
                const auto track = reader::ui::settings_slider(slot, setting_first_);
                const int steps = i == 1 ? 4 : i == 9 ? reader::night_dimmer_max
                                           : i == 21 ? (reader::auto_scroll_speed_max - reader::auto_scroll_speed_min)
                                                     : 2;
                const int step = i == 1 ? settings_.font * 2 + settings_.font_half_step
                                 : i == 9 ? settings_.night_dimmer
                                 : i == 21 ? (std::max(reader::auto_scroll_speed_min, std::min(reader::auto_scroll_speed_max, settings_.auto_scroll_speed)) - reader::auto_scroll_speed_min)
                                           : settings_.spacing;
                const int cy = track.y + track.height / 2, knob = track.x + track.width * step / steps;
                progress(track.x, cy - 3, track.width, static_cast<float>(step) / steps, 6);
                for (int s = 0; s <= steps; ++s)
                {
                    const int tx = track.x + track.width * s / steps;
                    vita2d_draw_fill_circle(tx, cy, 2.f, s <= step ? t.text : t.border_bright);
                }
                vita2d_draw_fill_circle(knob, cy, 9, t.bg_top);
                vita2d_draw_fill_circle(knob, cy, 7, t.accent);
                text(534, box.y + 50, t.text, 0.86f, values[i], 78, reader::FontRole::Heading);
            }
            else if (i == 14 || i == 17 || i == 22 || i == 24 || i == 25 || i == 28 || i == 30)
            {
                const bool on = i == 14 ? settings_.auto_scan_books : i == 22 ? settings_.auto_scroll_auto_advance
                                                                   : i == 24  ? settings_.ui_sounds
                                                                   : i == 25  ? settings_.tts_enabled
                                                                   : i == 28  ? settings_.dictionary_online
                                                                   : i == 30  ? settings_.show_welcome_guide
                                                                              : settings_.library_show_titles;
                const auto sw = reader::ui::settings_toggle(slot, setting_first_);
                toggle_switch(sw.x, sw.y, on, focused);
                const std::string lbl = on ? "On" : "Off";
                const int lw = fonts_.width(reader::FontRole::Heading, 20, lbl);
                fonts_.draw(reader::FontRole::Heading, 20, sw.x - 10 - lw, sw.y + 19, on ? t.accent : t.muted, lbl);
            }
            else
            {
                const int value = i == 0 ? tf_idx : i == 3 ? settings_.theme
                                                : i == 4   ? settings_.page_effect
                                                : i == 5   ? settings_.margin
                                                : i == 6   ? settings_.status_bar
                                                : i == 7   ? settings_.confirm_button
                                                : i == 8   ? settings_.rear_touch
                                                : i == 10  ? settings_.blue_light_warmth
                                                : i == 11  ? settings_.text_align
                                                : i == 12  ? settings_.paragraph_indent
                                                : i == 13  ? settings_.paragraph_spacing
                                                : i == 15  ? std::max(0, std::min(1, settings_.library_view))
                                                : i == 16  ? std::max(0, std::min(2, settings_.library_grid_size))
                                                : i == 18  ? std::max(0, std::min(reader::ui_theme_count - 1, settings_.ui_theme))
                                                : i == 19  ? std::max(0, std::min(reader::status_bar_position_count - 1, settings_.status_bar_position))
                                                : i == 20  ? std::max(0, std::min(reader::reading_layout_count - 1, settings_.reading_layout))
                                                : i == 26  ? v_idx
                                                : i == 27  ? pitch_idx
                                                : i == 29  ? std::max(0, std::min(reader::select_action_count - 1, settings_.select_action))
                                                           : std::max(0, std::min(reader::highlight_color_count - 1, settings_.highlight_default_color));
                const int max_value = i == 0 ? typeface_count() - 1 : i == 3 ? reader::page_theme_count - 1
                                                                  : i == 18  ? reader::ui_theme_count - 1
                                                                  : i == 19  ? reader::status_bar_position_count - 1
                                                                  : i == 20  ? reader::reading_layout_count - 1
                                                                  : i == 23  ? reader::highlight_color_count - 1
                                                                  : i == 26  ? std::max(0, static_cast<int>(speech_voices_.size()) - 1)
                                                                  : i == 27  ? 4
                                                                  : i == 29  ? reader::select_action_count - 1
                                                                  : i == 10  ? reader::blue_light_warmth_max
                                                                  : (i == 11 || i == 15) ? 1
                                                                                         : 2;
                icon(Icon::ChevronLeft, 424, box.y + 42, value > 0 ? tint : mix(t.surface, t.border, 0.7f), 0.92f);
                icon(Icon::Chevron, 604, box.y + 42, value < max_value ? tint : mix(t.surface, t.border, 0.7f), 0.92f);
                const unsigned pixels = 21;
                const std::string display_val = fit(values[i], 0.80f, 152, reader::FontRole::Interface);
                const auto width = fonts_.width(reader::FontRole::Interface, pixels, display_val);
                fonts_.draw(reader::FontRole::Interface, pixels, 514 - width / 2, box.y + 50, t.text, display_val);
                if (i == 18)
                {
                    for (int k = 0; k < reader::ui_theme_count; ++k)
                    {
                        const auto &tc = theme_colors(static_cast<reader::UiTheme>(k));
                        color_swatch(248 + k * 22, box.y + 42, 6, tc.bg_bottom, tc.accent, k == settings_.ui_theme);
                    }
                }
                else if (i == 3)
                {
                    for (int k = 0; k < reader::page_theme_count; ++k)
                    {
                        color_swatch(248 + k * 22, box.y + 42, 6, palettes[k].background, palettes[k].accent, k == settings_.theme);
                    }
                }
                else if (i == 23)
                {
                    for (int k = 0; k < reader::highlight_color_count; ++k)
                    {
                        color_swatch(248 + k * 24, box.y + 42, 6,
                                     highlight_accent_color(static_cast<reader::HighlightColor>(k)), t.text,
                                     k == settings_.highlight_default_color);
                    }
                }
            }
        }
        if (item_count > reader::ui::settings_visible)
        {
            const int track_top = 116, track_height = 304;
            const int max_first = item_count - reader::ui::settings_visible;
            const int thumb_height = std::max(28, track_height * reader::ui::settings_visible / item_count);
            const int thumb_y = track_top + (track_height - thumb_height) * setting_first_ / max_first;
            rounded(620, track_top, 4, track_height, t.border, 2);
            rounded(620, thumb_y, 4, thumb_height, t.accent, 2);
        }

        // Contextual Right-Pane Live Preview
        const auto pbox = reader::ui::settings_preview_box();
        if (setting_tab_ == static_cast<int>(reader::ui::SettingsTab::Library))
        {
            draw_settings_library_preview(pbox);
        }
        else if (setting_tab_ == static_cast<int>(reader::ui::SettingsTab::System))
        {
            draw_settings_system_preview(pbox);
        }
        else
        {
            const auto &paper = palettes[settings_.theme];
            const std::string mode_badge = layout_labels[std::max(0, std::min(reader::reading_layout_count - 1, settings_.reading_layout))];
            text(pbox.x + 2, pbox.y - 10, t.muted, 0.74f, "Reading preview · " + mode_badge, pbox.width);
            rounded(pbox.x, pbox.y, pbox.width, pbox.height, mix(paper.background, paper.muted, 0.35f), 12);
            rounded(pbox.x + 1, pbox.y + 1, pbox.width - 2, pbox.height - 2, paper.background, 11);
            if (settings_.reading_layout == static_cast<int>(reader::ReadingLayout::TwoColumnBook))
                vita2d_draw_rectangle(pbox.x + pbox.width / 2 - 1, pbox.y + 8, 2, pbox.height - 16, mix(paper.background, paper.muted, 0.45f));
            reader::Book sample;
            sample.text = "A quiet evening. The next adventure awaits beyond the familiar path.\n\nEvery story begins with a single page.";
            sample.styles = {{0, 16, reader::Strong}, {21, 35, reader::Emphasis}};
            const int inset = 12 + 8 * settings_.margin;
            const int preview_width = pbox.width - 2 * inset;
            auto preview_opts = layout_options();
            preview_opts.first_line_indent = std::min(preview_opts.first_line_indent, preview_width / 4);
            const auto preview_layout = reader::layout_book(sample, preview_width, pbox.height - 44, line_height(),
                                                            fonts_.line_measure(reading_font(), reading_pixels()),
                                                            nullptr, preview_opts);
            const int top = pbox.y + 20, bottom = pbox.y + pbox.height - 20;
            vita2d_enable_clipping();
            vita2d_set_clip_rectangle(pbox.x + inset, top, pbox.x + pbox.width - inset, bottom);
            int y = top;
            for (const auto &block : preview_layout.blocks)
            {
                if (y + static_cast<int>(reading_pixels()) > bottom)
                    break;
                if (!block.text.empty())
                    draw_styled_line(block, sample.styles, pbox.x + inset, preview_width, y + reading_pixels(), 0, paper.text, paper.accent);
                y += block.height;
            }
            vita2d_disable_clipping();
        }
        // Clean bottom help strip (no icon)
        card(220, 438, 716, 40, CardStyle::Recessed, false, 8);
        const int help_idx = std::max(0, std::min(reader::ui::settings_count - 1, setting_row_));
        text(238, 464, t.muted, 0.74f, help[help_idx], 680);
    }

    void App::clear_ignored(const std::string &identity)
    {
        const auto it = std::find(ignored_books_.begin(), ignored_books_.end(), identity);
        if (it != ignored_books_.end())
        {
            ignored_books_.erase(it);
            reader::save_ignored_books(ignored_path, ignored_books_);
        }
    }

    void App::scan_books_folder(bool notify_user)
    {
        if (!library_writable_)
        {
            if (notify_user)
                message_ = "Library index is unreadable. Restore library.txt first.";
            return;
        }
        const auto discovered = scan_books_directory(books_directory, library_books_, ignored_books_);
        if (discovered.empty())
        {
            if (notify_user)
                notify("No new books found in ux0:data/NovelReader/books/.");
            return;
        }
        auto updated = library_books_;
        for (const auto &id : discovered)
            updated.push_back(id);
        if (!reader::save_library(library_path, updated))
        {
            if (notify_user)
                message_ = "Could not save library. Check free storage.";
            return;
        }
        library_books_ = std::move(updated);
        collection_dirty_ = true;
        if (notify_user && !importing_)
        {
            scan();
            notify("Added " + std::to_string(discovered.size()) +
                   (discovered.size() == 1 ? " new book from books/." : " new books from books/."));
        }
    }

    std::string App::recursive_import_target() const
    {
        if (!importing_ || !relink_filename_.empty())
            return {};
        if (!order_.empty() && selected_ < order_.size())
        {
            const auto &item = entries_[order_[selected_]];
            if (item.directory && !reader::is_storage_root_path(item.path) && reader::allowed_storage_root(item.path))
                return item.path;
        }
        if (!current_folder_.empty() && !reader::is_storage_root_path(current_folder_) &&
            reader::allowed_storage_root(current_folder_))
            return current_folder_;
        return {};
    }

    void App::begin_recursive_import()
    {
        if (browser_loading_ || browser_import_busy_)
            return;
        if (!library_writable_)
        {
            browser_error_ = "Library index is unreadable. Restore it before importing.";
            return;
        }
        const auto target = recursive_import_target();
        if (target.empty())
        {
            browser_error_ = "Open or highlight a subfolder before importing recursively.";
            return;
        }
        browser_error_.clear();
        browser_import_busy_ = true;
        const std::string online_exclude = books_directory + "/Online";
        browser_.import_recursive(target, library_books_, load_library_item, online_exclude);
    }

    void App::start_wifi_upload()
    {
        if (!library_writable_)
        {
            message_ = "Library index is unreadable. Restore library.txt before uploading.";
            return;
        }
        if (importing_)
        {
            browser_.cancel();
            browser_loading_ = false;
            importing_ = false;
            relink_filename_.clear();
            scan();
        }
        std::string ip, error;
        if (!online_.ensure_network(ip, error))
        {
            message_ = error.empty() ? "Connect Wi-Fi in Vita Settings, then retry." : error;
            return;
        }
        wifi_uploads_.clear();
        if (!wifi_server_.start(books_directory, ip, shelves_.shelves))
        {
            wifi_status_ = wifi_server_.poll();
            message_ = wifi_status_.error.empty() ? "Could not start Wi-Fi uploader." : wifi_status_.error;
            return;
        }
        wifi_status_ = wifi_server_.poll();
        release_image();
        screen_ = Screen::WifiUpload;
        sidebar_focus_ = false;
        message_.clear();
        ++folder_revision_;
        redraw_ = true;
    }

    void App::stop_wifi_upload(bool return_to_library)
    {
        const bool had_uploads = !wifi_uploads_.empty();
        wifi_server_.stop();
        wifi_status_ = {};
        if (return_to_library)
        {
            screen_ = Screen::Library;
            nav_active_ = nav_selected_ = 1;
            sidebar_focus_ = false;
            if (had_uploads || collection_dirty_)
                scan();
            else
                ensure_library_order(selected_filename());
            update_cover();
            if (had_uploads)
                notify("Added " + std::to_string(wifi_uploads_.size()) +
                       (wifi_uploads_.size() == 1 ? " uploaded book to Library." : " uploaded books to Library."));
            ++folder_revision_;
            redraw_ = true;
        }
    }

    void App::tick_wifi_upload()
    {
        if (screen_ != Screen::WifiUpload && !wifi_server_.running())
            return;
        auto status = wifi_server_.poll();
        if (status.running != wifi_status_.running ||
            status.uploading != wifi_status_.uploading ||
            status.active_file != wifi_status_.active_file ||
            status.active_received != wifi_status_.active_received ||
            status.error != wifi_status_.error ||
            !status.newly_uploaded.empty())
            redraw_ = true;

        bool library_changed = false;
        bool shelves_changed = false;
        for (auto &book : status.newly_uploaded)
        {
            const auto id = reader::library_identity(book.path, books_directory);
            clear_ignored(id);
            if (std::find(library_books_.begin(), library_books_.end(), id) == library_books_.end() &&
                library_books_.size() < 20000)
            {
                library_books_.push_back(id);
                library_changed = true;
            }
            if (!book.shelf.empty() && !reader::book_in_shelf(shelves_, id, book.shelf))
            {
                if (reader::toggle_book_shelf(shelves_, id, book.shelf))
                    shelves_changed = true;
            }
            wifi_uploads_.push_back(std::move(book));
        }
        status.newly_uploaded.clear();
        if (library_changed)
        {
            reader::save_library(library_path, library_books_);
            collection_dirty_ = true;
        }
        if (shelves_changed)
        {
            reader::save_shelves(shelves_path, shelves_);
            library_order_dirty_ = true;
        }
        wifi_status_ = std::move(status);
    }

    void App::draw_wifi_upload() const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        heading("Wi-Fi Book Uploader", "Open this address in a browser on the same Wi-Fi network.");

        // URL Banner Card
        card(24, 148, 912, 118, CardStyle::Standard, false, 8);
        icon(Icon::Upload, 64, 207, t.accent, 1.6f);
        if (wifi_status_.running && !wifi_status_.url.empty())
        {
            pill(806, 164, 110, 24, mix(t.surface, t.success, 0.22f), t.success);
            vita2d_draw_fill_circle(820, 176, 4.f, t.success);
            fonts_.draw(reader::FontRole::Heading, 15, 830, 181, t.success, "LIVE");
            text(104, 198, t.accent, 1.25f, wifi_status_.url, 686, reader::FontRole::Heading);
            text(104, 236, t.muted, 0.80f,
                 "Drag and drop .epub or .txt books in your browser. Vita stays awake while open.", 800);
        }
        else
        {
            text(104, 198, t.text, 1.05f, "Server inactive", 800, reader::FontRole::Heading);
            text(104, 236, wifi_status_.error.empty() ? t.muted : t.warning, 0.80f,
                 wifi_status_.error.empty() ? "Press Circle to return to Library." : wifi_status_.error, 800);
        }

        // Transfer Status / Received List
        card(24, 282, 912, 184, CardStyle::Standard, false, 8);
        if (wifi_status_.uploading && !wifi_status_.active_file.empty())
        {
            text(44, 316, t.text, 0.88f, "Receiving: " + wifi_status_.active_file, 872, reader::FontRole::Heading);
            const float frac = wifi_status_.active_total > 0
                                   ? std::min(1.0f, static_cast<float>(wifi_status_.active_received) / static_cast<float>(wifi_status_.active_total))
                                   : 0.0f;
            progress(44, 334, 872, frac, 8);
            text(44, 368, t.muted, 0.76f,
                 std::to_string(wifi_status_.active_received / 1024) + " KB received", 872);
        }
        else
        {
            const std::string header = wifi_uploads_.empty()
                                           ? "Waiting for uploads..."
                                           : std::to_string(wifi_uploads_.size()) +
                                                 (wifi_uploads_.size() == 1 ? " book received (added to Library)"
                                                                            : " books received (added to Library)");
            text(44, 316, t.text, 0.88f, header, 872, reader::FontRole::Heading);
            if (wifi_uploads_.empty())
            {
                text(44, 354, t.muted, 0.78f,
                     "Uploaded books are saved to ux0:data/NovelReader/books/ and added automatically.", 872);
            }
            else
            {
                const std::size_t show = std::min<std::size_t>(4, wifi_uploads_.size());
                for (std::size_t i = 0; i < show; ++i)
                {
                    const auto &u = wifi_uploads_[wifi_uploads_.size() - 1 - i];
                    std::string line = "• " + u.filename;
                    if (!u.shelf.empty())
                        line += "  [" + u.shelf + "]";
                    text(44, 352 + static_cast<int>(i) * 26, t.muted, 0.76f, line, 872);
                }
            }
        }
    }
} // namespace novelreader
