#include "app/app_state.hpp"

namespace novelreader
{
    int App::focus_key() const
    {
        if (!menu_.empty())
            return 100;
        if (reader_busy_)
            return 103;
        if (online_busy_)
            return 101;
        if (feedback_active())
            return 102;
        return static_cast<int>(screen_) + (importing_ ? 32 : 0);
    }
    std::size_t App::page_count() const
    {
        if (screen_ == Screen::Library)
            return order_.size();
        if (screen_ == Screen::Contents)
            return contents_sections_ ? publication_.contents.size() : publication_.chapters.size();
        if (screen_ == Screen::Illustrations)
            return book_.illustrations.size();
        if (screen_ == Screen::Bookmarks)
            return bookmarks_tab_ == 1 ? global_highlights().size() : bookmarks().size();
        if (is_online_screen() && screen_ != Screen::Novel)
            return online_size();
        return 0;
    }
    std::size_t App::page_limit() const
    {
        return (screen_ == Screen::Contents || screen_ == Screen::OnlineChapters) ? reader::ui::contents_page_size : screen_ == Screen::Bookmarks ? 3
                                                                                                                                                  : 4;
    }
    std::size_t App::page_selection() const
    {
        if (screen_ == Screen::Library)
            return selected_;
        if (screen_ == Screen::Contents)
            return contents_selected_;
        if (screen_ == Screen::Illustrations)
            return illustration_selected_;
        if (screen_ == Screen::Bookmarks)
            return bookmarks_tab_ == 1 ? highlight_selected_ : bookmark_selected_;
        return online_selected_;
    }
    bool App::paged_screen() const
    {
        return screen_ == Screen::Library || screen_ == Screen::Contents || screen_ == Screen::Illustrations ||
               screen_ == Screen::Bookmarks || (is_online_screen() && screen_ != Screen::Novel);
    }
    std::vector<App::Widget> App::widgets() const
    {
        std::vector<Widget> result;
        const auto add = [&](int id, reader::ui::Rect box, Action action, WidgetKind kind = WidgetKind::Action, int index = 0)
        {
            result.push_back({{id, box, action.enabled}, std::move(action), kind, index});
        };
        if (!menu_.empty())
        {
            const auto popup = menu_layout();
            for (int i = popup.first; i < popup.first + popup.visible && i < static_cast<int>(menu_.size()); ++i)
                add(2000 + i, popup.row(i), menu_[i], WidgetKind::Menu, i);
            return result;
        }
        if (reader_busy_)
            return result;
        if (online_busy_)
        {
            if (!removal_busy_)
                add(4002, feedback_action(false), {"Cancel", SCE_CTRL_CIRCLE});
            return result;
        }
        if (feedback_active())
        {
            if (feedback_pages() > 1)
            {
                add(4003, feedback_page_action(0), {"Previous", 0, Command::FeedbackPrevious, feedback_page_ > 0});
                add(4004, feedback_page_action(1), {"Next", 0, Command::FeedbackNext, feedback_page_ + 1 < feedback_pages()});
            }
            if (retry_available_)
                add(4000, feedback_action(true), {"Retry", 0, Command::Retry});
            else if (update_download_ready_)
                add(4000, feedback_action(true), {"Download VPK", 0, Command::DownloadUpdate});
            add(4001, feedback_action(false), {"Dismiss"}, WidgetKind::Dismiss);
            return result;
        }
        if (screen_ == Screen::Reader || screen_ == Screen::Image)
            return result;
        if (screen_ == Screen::Home)
        {
            const auto recents = reader::ui::recent_books(entries_, 1 + reader::ui::home_shelf_max);
            add(1000, reader::ui::home_continue(), {"Continue", 0, !recents.empty() ? Command::Resume : Command::Library});
            if (recents.size() > 1)
            {
                const std::size_t shelf_count = std::min<std::size_t>(reader::ui::home_shelf_max, recents.size() - 1);
                for (std::size_t i = 0; i < shelf_count; ++i)
                    add(1010 + static_cast<int>(i), reader::ui::home_shelf_item(static_cast<int>(i)),
                        {"Resume", 0, Command::ResumeBook, true, recents[i + 1]});
            }
            const auto qb = reader::ui::latest_bookmark(entries_);
            if (qb.valid)
                add(1020, reader::ui::home_bookmark_card(), {"Open Bookmark", 0, Command::ResumeBookmark});
        }
        else if (screen_ == Screen::Library && !importing_)
        {
            add(200, reader::ui::library_action(0), {"Add Book", 0, Command::AddBook});
            const auto layout = current_library_layout();
            for (auto i = library_first(); i < library_end(); ++i)
            {
                auto box = layout.item_rect(static_cast<int>(i), library_scroll_drawn_);
                const auto bottom = std::min(box.y + box.height, reader::ui::grid_bottom);
                box.y = std::max(box.y, reader::ui::grid_top);
                box.height = bottom - box.y;
                if (box.height > 0)
                    add(1000 + i, box, {"Open", 0, Command::Details}, WidgetKind::Item, i);
            }
            if (order_.empty() && (!library_query_.empty() || filter_ != reader::LibraryFilter::All || !active_shelf_.empty()))
                add(204, {410, 328, 336, 48}, {library_search_active_ ? "Clear search" : "Show all books", 0, Command::ClearSearch});
        }
        else if (screen_ == Screen::Book)
        {
            const bool available = !order_.empty() && entries_[order_[selected_]].error.empty();
            add(200, reader::ui::details_primary(false), !order_.empty() && can_locate(entries_[order_[selected_]]) ? Action{"Locate file", 0, Command::LocateBook} : Action{"Read", SCE_CTRL_CROSS, Command::Button, available});
            add(201, reader::ui::details_secondary(false), {"Chapters", 0, Command::LocalContents, available});
        }
        else if (screen_ == Screen::Settings)
        {
            const auto items = reader::ui::settings_tab_items(static_cast<reader::ui::SettingsTab>(setting_tab_));
            const int last = std::min(static_cast<int>(items.size()), setting_first_ + reader::ui::settings_visible);
            for (int slot = setting_first_; slot < last; ++slot)
            {
                const int id = items[static_cast<std::size_t>(slot)];
                add(1000 + id, reader::ui::settings_row(slot, setting_first_), {"Adjust"}, WidgetKind::Setting, id);
            }
        }
        else if (screen_ == Screen::About)
        {
            add(1000, reader::ui::about_action(0), {"Check for Updates", 0, Command::CheckUpdates});
            add(1001, reader::ui::about_action(1), {"Credits", 0, Command::Credits});
            add(1002, reader::ui::about_action(2), {"License", 0, Command::License});
        }
        else if (screen_ == Screen::Novel)
        {
            add(1000, details_description(online_novel_.title, true), {"Description"}, WidgetKind::Description);
            add(200, reader::ui::details_primary(true), {online_started_ ? "Continue Reading" : "Start Reading", 0, Command::ReadOnline});
            add(201, reader::ui::details_secondary(true), {"Chapters", 0, Command::OnlineContents});
            add(202, reader::ui::details_utility(0), {"Download all", 0, Command::DownloadAll});
            add(203, reader::ui::details_utility(1), {"Refresh chapters", SCE_CTRL_TRIANGLE});
        }
        else
        {
            const auto limit = page_limit(), selected = page_selection(), count = page_count();
            const auto first = screen_ == Screen::Library && importing_ ? browser_first_ : selected / limit * limit;
            for (auto i = first; i < count && i < first + limit; ++i)
            {
                const int row = static_cast<int>(i - first);
                const auto box = (screen_ == Screen::Contents || screen_ == Screen::OnlineChapters) ? reader::ui::contents_row(row) : screen_ == Screen::Bookmarks ? reader::ui::bookmark_row(row)
                                                                                                                                                                   : reader::ui::Rect{reader::ui::list_left, reader::ui::library_top + row * reader::ui::library_pitch, reader::ui::list_right - reader::ui::list_left, reader::ui::library_row_height};
                add(1000 + i, box, {"Open", SCE_CTRL_CROSS}, WidgetKind::Item, i);
            }
        }
        return result;
    }
    void App::normalize_focus()
    {
        sidebar_focus_ = false;
        auto &id = focus_memory_[focus_key()];
        if (can_drag_library() && (library_scroll_started_ || library_dragging_) && !order_.empty() && id == 1000 + static_cast<int>(selected_))
            return; // The focused card can be between viewports during a scroll.
        const auto controls = widgets();
        for (const auto &control : controls)
            if (control.target.id == id && control.target.enabled)
            {
                set_focus(id);
                return;
            }
        int preferred = 1000;
        if (!menu_.empty())
            preferred = 2000 + menu_selected_;
        else if (screen_ == Screen::Novel)
            preferred = 200;
        else if (paged_screen())
            preferred = 1000 + page_selection();
        for (const auto &control : controls)
            if (control.target.id == preferred && control.target.enabled)
            {
                id = preferred;
                return;
            }
        for (const auto &control : controls)
            if (control.target.enabled && control.kind != WidgetKind::Sidebar)
            {
                id = control.target.id;
                if (!menu_.empty())
                    set_focus(id);
                return;
            }
        id = controls.empty() ? -1 : controls.front().target.id;
    }
    void App::set_focus(int id)
    {
        focus_memory_[focus_key()] = id;
        if (!menu_.empty())
        {
            if (id >= 2000)
                menu_selected_ = id - 2000;
            return;
        }
        if (feedback_active() || online_busy_)
            return;
        sidebar_focus_ = id >= 100 && id < 100 + reader::ui::sidebar_count;
        if (sidebar_focus_)
            nav_selected_ = id - 100;
        const auto controls = widgets();
        for (const auto &control : controls)
            if (control.target.id == id)
            {
                if (control.kind == WidgetKind::Item)
                    set_item(control.index);
                if (control.kind == WidgetKind::Setting)
                {
                    setting_row_ = control.index;
                    ensure_setting_visible();
                }
                if (screen_ == Screen::About && id >= 1000)
                    about_selected_ = id - 1000;
            }
    }
    bool App::activate(const Widget &control)
    {
        switch (control.kind)
        {
        case WidgetKind::Sidebar:
        {
            navigate(control.index);
            sidebar_focus_ = false;
            auto &id = focus_memory_[focus_key()];
            if (id >= 100 && id < 100 + reader::ui::sidebar_count)
                id = 0;
            normalize_focus();
            return true;
        }
        case WidgetKind::Item:
            set_item(control.index);
            return perform(control.action);
        case WidgetKind::Setting:
            return true;
        case WidgetKind::Menu:
        {
            const auto action = control.action;
            if (menu_opens_submenu(action.command))
            {
                menu_parents_.push_back({menu_, menu_title_, menu_selected_, add_book_menu_});
                menu_.clear();
                focus_memory_.erase(100);
            }
            else
                close_menu();
            return perform(action);
        }
        case WidgetKind::Close:
            close_menu();
            return true;
        case WidgetKind::Dismiss:
            return perform({"Dismiss", 0, Command::Dismiss});
        case WidgetKind::Description:
            return true;
        case WidgetKind::Action:
            return perform(control.action);
        }
        return true;
    }
    bool App::focus_input(unsigned pressed)
    {
        focus_result_ = true;
        if (!menu_.empty())
        {
            if (pressed & SCE_CTRL_START)
            {
                close_menu();
                return true;
            }
            if (pressed & SCE_CTRL_CIRCLE)
            {
                back_menu();
                return true;
            }
            normalize_focus();
            if (pressed & SCE_CTRL_CROSS)
            {
                for (const auto &control : widgets())
                    if (control.target.id == 2000 + static_cast<int>(menu_selected_) && control.target.enabled)
                    {
                        focus_result_ = activate(control);
                        break;
                    }
            }
            else if (pressed & (SCE_CTRL_UP | SCE_CTRL_DOWN))
            {
                const int step = pressed & SCE_CTRL_UP ? -1 : 1;
                for (int i = static_cast<int>(menu_selected_) + step; i >= 0 && i < static_cast<int>(menu_.size()); i += step)
                    if (menu_[i].enabled)
                    {
                        set_focus(2000 + i);
                        break;
                    }
            }
            return true;
        }
        if (screen_ == Screen::Settings && menu_.empty() && !feedback_active() && !online_busy_ && (pressed & SCE_CTRL_CROSS))
        {
            if (setting_row_ == 14 || setting_row_ == 17 || setting_row_ == 22 || setting_row_ == 24 ||
                setting_row_ == 25 || setting_row_ == 28 || setting_row_ == 30)
            {
                if (setting_row_ == 14)
                    settings_.auto_scan_books = !settings_.auto_scan_books;
                else if (setting_row_ == 22)
                    settings_.auto_scroll_auto_advance = !settings_.auto_scroll_auto_advance;
                else if (setting_row_ == 24)
                {
                    settings_.ui_sounds = !settings_.ui_sounds;
                    sound_.set_enabled(settings_.ui_sounds);
                    if (settings_.ui_sounds)
                        play_sound(reader::sound::Effect::Confirm);
                }
                else if (setting_row_ == 25)
                {
                    settings_.tts_enabled = !settings_.tts_enabled;
                    if (!settings_.tts_enabled)
                    {
                        speech_.stop();
                        speech_deadline_ = 0;
                        speech_seen_ = reader::speech::State::Idle;
                        speech_active_begin_ = speech_active_end_ = 0;
                        reader::speech::Player::release_external_voice();
                    }
                }
                else if (setting_row_ == 28)
                    settings_.dictionary_online = !settings_.dictionary_online;
                else if (setting_row_ == 30)
                    settings_.show_welcome_guide = !settings_.show_welcome_guide;
                else
                    settings_.library_show_titles = !settings_.library_show_titles;
                if (setting_row_ != 24)
                    play_sound(reader::sound::Effect::Confirm);
                commit_settings_live(false);
                if (setting_row_ == 30)
                    sync_welcome_guide();
            }
            return true;
        }
        if (pressed & SCE_CTRL_CIRCLE)
        {
            if (!menu_.empty())
            {
                close_menu();
                return true;
            }
            if (feedback_active())
            {
                play_sound(reader::sound::Effect::Back);
                update_download_ready_ = false;
                message_.clear();
                feedback_page_ = 0;
                return true;
            }
            if (screen_ == Screen::Settings)
            {
                play_sound(reader::sound::Effect::Back);
                finish_settings(false);
                return true;
            }
        }
        const auto mask = SCE_CTRL_LEFT | SCE_CTRL_RIGHT | SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_CROSS;
        if (!(pressed & mask))
            return feedback_active();
        normalize_focus();
        const int id = focus_memory_[focus_key()];
        if (can_drag_library() && !order_.empty() && id == 1000 + static_cast<int>(selected_))
        {
            const auto layout = current_library_layout();
            if (pressed & SCE_CTRL_CROSS)
            {
                focus_result_ = perform({"Open", 0, Command::Details});
                return true;
            }
            if (pressed & SCE_CTRL_LEFT)
            {
                if (layout.list)
                    focus_library_book(selected_ > list_page ? selected_ - list_page : 0);
                else if (selected_ > 0)
                    focus_library_book(selected_ - 1);
                return true;
            }
            if (pressed & SCE_CTRL_RIGHT)
            {
                if (layout.list)
                    focus_library_book(std::min(selected_ + list_page, order_.size() - 1));
                else if (selected_ + 1 < order_.size())
                    focus_library_book(selected_ + 1);
                return true;
            }
            if ((pressed & SCE_CTRL_DOWN) || ((pressed & SCE_CTRL_UP) && selected_ >= static_cast<std::size_t>(layout.columns)))
            {
                move_library_row((pressed & SCE_CTRL_DOWN) != 0);
                return true;
            }
        }
        const auto controls = widgets();
        if (controls.empty())
            return false; // Reader turns pages; viewer pans.
        const Widget *current = nullptr;
        std::vector<reader::ui::FocusTarget> targets;
        for (const auto &control : controls)
        {
            targets.push_back(control.target);
            if (control.target.id == id)
                current = &control;
        }
        if (!current)
            return true;
        if (pressed & SCE_CTRL_CROSS)
        {
            play_sound(reader::sound::Effect::Confirm);
            focus_result_ = activate(*current);
            return true;
        }
        if (current->kind == WidgetKind::Setting)
        {
            if (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))
            {
                if (current->index != 24)
                    play_sound(reader::sound::Effect::Focus);
                adjust_setting(current->index, pressed & SCE_CTRL_LEFT ? -1 : 1);
            }
            else
            {
                const auto items = reader::ui::settings_tab_items(static_cast<reader::ui::SettingsTab>(setting_tab_));
                const int slot = reader::ui::settings_slot_in_tab(current->index);
                const int next_slot = std::max(0, std::min(static_cast<int>(items.size()) - 1, slot + (pressed & SCE_CTRL_UP ? -1 : 1)));
                if (next_slot != slot)
                    play_sound(reader::sound::Effect::Focus);
                setting_row_ = items[static_cast<std::size_t>(next_slot)];
                ensure_setting_visible();
                focus_memory_[focus_key()] = 1000 + setting_row_;
            }
            return true;
        }
        if (current->kind == WidgetKind::Description && (pressed & (SCE_CTRL_UP | SCE_CTRL_DOWN)))
        {
            if ((pressed & SCE_CTRL_UP) && description_row_)
            {
                --description_row_;
                return true;
            }
            if ((pressed & SCE_CTRL_DOWN) && description_row_ + description_visible() < description_lines().size())
            {
                ++description_row_;
                return true;
            }
        }
        const auto direction = pressed & SCE_CTRL_LEFT ? reader::ui::Direction::Left : pressed & SCE_CTRL_RIGHT ? reader::ui::Direction::Right
                                                                                   : pressed & SCE_CTRL_UP      ? reader::ui::Direction::Up
                                                                                                                : reader::ui::Direction::Down;
        const int next = reader::ui::focus_neighbor(targets, id, direction);
        if (current->kind == WidgetKind::Item && paged_screen() && !can_drag_library())
        {
            if (screen_ == Screen::Library && importing_ &&
                (((pressed & SCE_CTRL_UP) && selected_ > 0) || ((pressed & SCE_CTRL_DOWN) && selected_ + 1 < order_.size())))
            {
                set_item(pressed & SCE_CTRL_UP ? selected_ - 1 : selected_ + 1);
                focus_memory_[focus_key()] = 1000 + selected_;
                return true;
            }
            const auto first = screen_ == Screen::Library && importing_ ? browser_first_ : page_selection() / page_limit() * page_limit();
            const auto end = std::min(first + page_limit(), page_count());
            if (pressed & SCE_CTRL_RIGHT)
            {
                turn_collection_page(true);
                normalize_focus();
                return true;
            }
            if (pressed & SCE_CTRL_LEFT)
            {
                turn_collection_page(false);
                normalize_focus();
                return true;
            }
            if (next == id && (pressed & (SCE_CTRL_UP | SCE_CTRL_DOWN)))
            {
                const bool forward = pressed & SCE_CTRL_DOWN;
                if ((forward && end < page_count()) || (!forward && first > 0))
                {
                    set_item(forward ? end : first - 1);
                    focus_memory_[focus_key()] = 1000 + static_cast<int>(page_selection());
                    return true;
                }
            }
        }
        if (next != id)
            play_sound(reader::sound::Effect::Focus);
        set_focus(next);
        return true;
    }
    void App::draw_focus() const
    {
        if (!menu_.empty())
            return; // Popup rows already draw the selected state.
        const int key = focus_key();
        const auto found = focus_memory_.find(key);
        if (found == focus_memory_.end())
            return;
        for (const auto &control : widgets())
            if (control.target.id == found->second && control.target.enabled)
            {
                if (screen_ == Screen::Library && !importing_ && control.kind == WidgetKind::Item)
                    return; // The grid draws its focus within the scrolling clip.
                const auto &b = control.target.box;
                const float tx = static_cast<float>(b.x);
                const float ty = static_cast<float>(b.y >= reader::ui::toolbar_top ? reader::visual::hint_bar_top + 5 : b.y);
                const float tw = static_cast<float>(b.width);
                const float th = static_cast<float>(b.y >= reader::ui::toolbar_top ? 38 : b.height);
                const auto now = sceKernelGetProcessTimeWide();
                if (focus_anim_key_ != key || focus_w_ <= 0.f)
                {
                    focus_anim_key_ = key;
                    focus_anim_id_ = control.target.id;
                    focus_x_ = focus_from_x_ = focus_to_x_ = tx;
                    focus_y_ = focus_from_y_ = focus_to_y_ = ty;
                    focus_w_ = focus_from_w_ = focus_to_w_ = tw;
                    focus_h_ = focus_from_h_ = focus_to_h_ = th;
                    focus_anim_until_ = 0;
                }
                else if (focus_anim_id_ != control.target.id ||
                         std::abs(focus_to_x_ - tx) > 0.5f || std::abs(focus_to_y_ - ty) > 0.5f ||
                         std::abs(focus_to_w_ - tw) > 0.5f || std::abs(focus_to_h_ - th) > 0.5f)
                {
                    focus_anim_id_ = control.target.id;
                    focus_from_x_ = focus_x_;
                    focus_from_y_ = focus_y_;
                    focus_from_w_ = focus_w_;
                    focus_from_h_ = focus_h_;
                    focus_to_x_ = tx;
                    focus_to_y_ = ty;
                    focus_to_w_ = tw;
                    focus_to_h_ = th;
                    focus_anim_until_ = now + focus_anim_duration;
                }
                if (focus_anim_until_ > now)
                {
                    const float rem = static_cast<float>(focus_anim_until_ - now) / static_cast<float>(focus_anim_duration);
                    const float p = 1.f - rem * rem * rem; // Ease-out cubic
                    focus_x_ = focus_from_x_ + (focus_to_x_ - focus_from_x_) * p;
                    focus_y_ = focus_from_y_ + (focus_to_y_ - focus_from_y_) * p;
                    focus_w_ = focus_from_w_ + (focus_to_w_ - focus_from_w_) * p;
                    focus_h_ = focus_from_h_ + (focus_to_h_ - focus_from_h_) * p;
                }
                else
                {
                    focus_x_ = tx;
                    focus_y_ = ty;
                    focus_w_ = tw;
                    focus_h_ = th;
                }
                const bool is_pill_button = (control.kind == WidgetKind::Action || control.kind == WidgetKind::Dismiss) &&
                                            (feedback_active() || online_busy_ ||
                                             screen_ == Screen::Book || screen_ == Screen::Novel || screen_ == Screen::About ||
                                             (screen_ == Screen::Library && !importing_ && (control.target.id == 200 || control.target.id == 204)));
                const float ring_radius = is_pill_button ? focus_h_ * 0.5f : 8.f;
                reader::visual::focus_ring(focus_x_, focus_y_, focus_w_, focus_h_, ring_radius, 1.f);
            }
    }
    void App::notify(const std::string &value)
    {
        redraw_ = true;
        message_ = notice_ = value;
        notice_until_ = sceKernelGetProcessTimeWide() + 2800000;
        play_sound(reader::sound::Effect::Notify);
    }
    void App::close_menu()
    {
        if (!menu_.empty())
            play_sound(reader::sound::Effect::Back);
        menu_.clear();
        menu_parents_.clear();
        add_book_menu_ = false;
        focus_memory_.erase(100);
        ++folder_revision_;
    }
    void App::back_menu()
    {
        if (menu_parents_.empty())
        {
            close_menu();
            return;
        }
        play_sound(reader::sound::Effect::Back);
        auto parent = std::move(menu_parents_.back());
        menu_parents_.pop_back();
        menu_ = std::move(parent.actions);
        menu_title_ = std::move(parent.title);
        menu_selected_ = parent.selected;
        add_book_menu_ = parent.add_book;
        focus_memory_[100] = 2000 + menu_selected_;
        ++folder_revision_;
    }
    void App::show_add_book()
    {
        focus_memory_.erase(100);
        add_book_menu_ = true;
        menu_title_ = "Add a new book";
        menu_ = {{"Import books", 0, Command::Import}, {"Online novels", 0, Command::Online}, {"Wi-Fi upload", 0, Command::WifiUpload}};
        menu_selected_ = 0;
        ++folder_revision_;
    }
    void App::show_sort()
    {
        add_book_menu_ = false;
        focus_memory_.erase(100);
        menu_title_ = "Sort and filter books";
        const std::string shelf_label = active_shelf_.empty() ? "Shelves: All" : ("Shelf: " + active_shelf_);
        menu_ = {{"Sort: Title", 0, Command::SortTitle},
                 {"Sort: Recently read", 0, Command::SortRecent},
                 {"Sort: Reading progress", 0, Command::SortProgress},
                 {"Filter: All books", 0, Command::FilterAll},
                 {"Filter: Reading", 0, Command::FilterReading},
                 {"Filter: Finished", 0, Command::FilterFinished},
                 {shelf_label, 0, Command::ShelvesMenu},
                 {"View and layout", 0, Command::LibraryLayoutMenu}};
        menu_selected_ = static_cast<std::size_t>(sort_);
        ++folder_revision_;
    }
    void App::show_library_layout()
    {
        add_book_menu_ = false;
        focus_memory_.erase(100);
        menu_title_ = "View and layout";
        const bool is_grid = settings_.library_view == static_cast<int>(reader::LibraryViewMode::Grid);
        menu_ = {{"View: Grid", 0, Command::LibraryViewGrid},
                 {"View: List", 0, Command::LibraryViewList},
                 {"Grid size: Large (3 cols)", 0, Command::LibraryGridLarge, is_grid},
                 {"Grid size: Normal (4 cols)", 0, Command::LibraryGridNormal, is_grid},
                 {"Grid size: Compact (5 cols)", 0, Command::LibraryGridCompact, is_grid},
                 {"Show titles below covers", 0, Command::LibraryToggleTitles, is_grid}};
        menu_selected_ = is_grid ? 0 : 1;
        ++folder_revision_;
    }
    void App::show_shelves_menu()
    {
        add_book_menu_ = false;
        focus_memory_.erase(100);
        menu_title_ = "Shelves / Tags";
        menu_.clear();
        menu_.push_back({"All shelves", 0, Command::SelectShelf, true, 0});
        for (std::size_t i = 0; i < shelves_.shelves.size(); ++i)
        {
            std::size_t count = 0;
            for (const auto &entry : entries_)
                if (!entry.directory && !entry.guide && reader::book_in_shelf(shelves_, entry.filename, shelves_.shelves[i]))
                    ++count;
            menu_.push_back({shelves_.shelves[i] + " (" + std::to_string(count) + ")", 0, Command::SelectShelf, true, i + 1});
        }
        menu_.push_back({"+ New shelf...", 0, Command::NewShelf, shelves_.shelves.size() < reader::max_shelves, 0});
        if (!shelves_.shelves.empty())
            menu_.push_back({"Manage shelves...", 0, Command::ManageShelves});
        menu_selected_ = 0;
        if (!active_shelf_.empty())
            for (std::size_t i = 0; i < shelves_.shelves.size(); ++i)
                if (shelves_.shelves[i] == active_shelf_)
                    menu_selected_ = i + 1;
        ++folder_revision_;
    }
    void App::show_manage_shelves()
    {
        add_book_menu_ = false;
        focus_memory_.erase(100);
        menu_title_ = "Manage shelves";
        menu_.clear();
        for (std::size_t i = 0; i < shelves_.shelves.size(); ++i)
        {
            menu_.push_back({"Rename: " + shelves_.shelves[i], 0, Command::RenameShelf, true, i});
            menu_.push_back({"Delete: " + shelves_.shelves[i], 0, Command::DeleteShelf, true, i});
        }
        if (menu_.empty())
            menu_.push_back({"No shelves yet", 0, Command::Dismiss, false});
        menu_selected_ = 0;
        ++folder_revision_;
    }
    void App::show_book_shelves(const std::string &book_id)
    {
        add_book_menu_ = false;
        focus_memory_.erase(100);
        shelf_book_target_ = book_id;
        menu_title_ = "Book shelves";
        menu_.clear();
        for (std::size_t i = 0; i < shelves_.shelves.size(); ++i)
            menu_.push_back({shelves_.shelves[i], 0, Command::ToggleBookShelf, true, i});
        menu_.push_back({"+ New shelf...", 0, Command::NewShelf, shelves_.shelves.size() < reader::max_shelves, 1});
        menu_selected_ = 0;
        ++folder_revision_;
    }
    void App::show_more()
    {
        if (screen_ == Screen::Home || screen_ == Screen::About || screen_ == Screen::WifiUpload)
            return;
        if (quick_hud_open_)
            close_quick_hud(true);
        add_book_menu_ = false;
        focus_memory_.erase(100);
        menu_title_ = screen_ == Screen::Reader ? "Reading controls" : "Options";
        if (screen_ == Screen::Library && importing_)
        {
            menu_ = {{"Back", SCE_CTRL_CIRCLE},
                     {"Import selected", SCE_CTRL_SQUARE, Command::Button, !import_marks_.empty()},
                     {"Import folder (recursive)", 0, Command::ImportRecursive, !recursive_import_target().empty()},
                     {"Refresh folder", SCE_CTRL_TRIANGLE}};
            if (!relink_filename_.empty())
            {
                menu_.erase(menu_.begin() + 2);
                menu_.erase(menu_.begin() + 1);
            }
        }
        else if (screen_ == Screen::Library)
        {
            menu_ = {{"Book details", 0, Command::Details, !order_.empty()},
                     {"Search Library", 0, Command::Search},
                     {"Sort and Filter", 0, Command::Sort},
                     {"Shelves / Tags", 0, Command::ShelvesMenu},
                     {"View and layout", 0, Command::LibraryLayoutMenu},
                     {"Add a new book", 0, Command::AddBook},
                     {"Check for new chapters", 0, Command::CheckNewChapters, has_online_library_books()},
                     {"Scan books folder", 0, Command::ScanBooksFolder},
                     {"Save and exit app", 0, Command::Exit}};
        }
        else if (screen_ == Screen::Sources)
        {
            menu_ = {{"Reload sources", 0, Command::ReloadSources},
                     {"Check library for new chapters", 0, Command::CheckNewChapters, has_online_library_books()}};
            if (!source_issues_.empty())
                menu_.push_back({"Source errors (" + std::to_string(source_issues_.size()) + ")", 0, Command::ViewSourceIssues});
            menu_.push_back({"Back to library", SCE_CTRL_CIRCLE});
        }
        else if (screen_ == Screen::Reader)
        {
            menu_.clear();
            if (settings_.tts_enabled)
                menu_.push_back({"Read aloud (TTS)", 0, Command::Speech});
            else
                menu_.push_back({"Dictionary lookup", 0, Command::DictionaryLookup, !lines_.empty()});
            menu_.push_back({"Chapters", SCE_CTRL_CROSS});
            menu_.push_back({"Illustrations", 0, Command::Illustrations});
            menu_.push_back({"Reader Settings", 0, Command::Appearance});
            menu_.push_back({"Bookmarks", 0, Command::BookmarkActions});
            menu_.push_back({"Highlights & Dictionary", 0, Command::HighlightsMenu});
            menu_.push_back({"Auto-scroll", 0, Command::AutoScrollMenu});
            menu_.push_back({"Reading layout", 0, Command::ReadingLayoutMenu});
            menu_.push_back({publication_.online ? "Back to chapters" : "Back to library", SCE_CTRL_CIRCLE});
        }
        else if (screen_ == Screen::Catalog)
        {
            menu_ = {{"Search", SCE_CTRL_SQUARE}, {online_catalog_.next.empty() ? "Reload catalog" : "Next catalog page", SCE_CTRL_TRIANGLE}, {"Initial catalog", SCE_CTRL_SELECT}};
        }
        else if (screen_ == Screen::Novel)
        {
            menu_ = {{"Chapters", SCE_CTRL_CROSS},
                     {in_library() ? "In your library" : "Add to library", SCE_CTRL_SQUARE, Command::Button, !in_library()},
                     {"Download all", 0, Command::DownloadAll},
                     {"Refresh chapters", SCE_CTRL_TRIANGLE}};
            if (in_library())
            {
                menu_.push_back({"Shelves / Tags", 0, Command::BookShelves});
                menu_.push_back({"Remove from library", 0, Command::RemoveBook});
            }
        }
        else if (screen_ == Screen::OnlineChapters)
        {
            menu_ = {{"Read chapter", SCE_CTRL_CROSS}, {"Download chapter", SCE_CTRL_SQUARE}, {"Download all", SCE_CTRL_SELECT}, {"Jump to chapter", 0, Command::Jump}, {"Refresh chapters", SCE_CTRL_TRIANGLE}};
            if (in_library())
                menu_.push_back({"Remove from library", 0, Command::RemoveBook});
        }
        else if (screen_ == Screen::Contents)
        {
            menu_ = {{"Jump to chapter", 0, Command::Jump}, {"Illustrations", 0, Command::Illustrations}, {"Back to reading", SCE_CTRL_CIRCLE}};
        }
        else if (screen_ == Screen::Image)
        {
            menu_ = {{"Zoom in", SCE_CTRL_CROSS, Command::Button, zoom_ < 4}, {"Zoom out", SCE_CTRL_SQUARE, Command::Button, zoom_ > 1}, {"Fit image", SCE_CTRL_TRIANGLE}, {"Previous image", SCE_CTRL_LTRIGGER, Command::Button, illustration_selected_ > 0}, {"Next image", SCE_CTRL_RTRIGGER, Command::Button, illustration_selected_ + 1 < book_.illustrations.size()}, {"Back", SCE_CTRL_CIRCLE}};
        }
        else if (screen_ == Screen::Book)
        {
            const bool is_guide = !order_.empty() && entries_[order_[selected_]].guide;
            if (is_guide)
                menu_ = {{"Hide welcome guide", 0, Command::HideWelcomeGuide},
                         {"Back to library", SCE_CTRL_CIRCLE}};
            else
                menu_ = {{"Shelves / Tags", 0, Command::BookShelves, !order_.empty()},
                         {"Remove from library", 0, Command::RemoveBook, !order_.empty()},
                         {"Back to library", SCE_CTRL_CIRCLE}};
        }
        else if (screen_ == Screen::Settings)
        {
            menu_ = {{"Next category", SCE_CTRL_TRIANGLE, Command::SettingsNextTab},
                     {"Reset all settings", SCE_CTRL_SELECT, Command::ResetSettings},
                     {"Back", SCE_CTRL_CIRCLE, Command::CancelSettings}};
        }
        else if (screen_ == Screen::Bookmarks)
        {
            if (bookmarks_tab_ == 1)
            {
                const auto &hls = global_highlights();
                const bool has_hl = highlight_selected_ < hls.size();
                menu_ = {{"Open", SCE_CTRL_CROSS, Command::Button, has_hl}};
                if (has_hl && !hls[highlight_selected_].annotation.note.empty())
                    menu_.push_back({"Delete note", 0, Command::ClearGlobalHighlightNote, true});
                menu_.push_back({"Delete highlight", 0, Command::DeleteGlobalHighlight, has_hl});
            }
            else
            {
                menu_ = {{"Open", SCE_CTRL_CROSS, Command::Button, !bookmarks().empty()},
                         {"Remove", 0, Command::DeleteBookmark, !bookmarks().empty()}};
            }
        }
        else
        {
            menu_ = {{"Back", SCE_CTRL_CIRCLE}, {"Home", 0, Command::Home}};
        }
        if (screen_ == Screen::Reader)
        {
            if (!page_links().empty())
                menu_.push_back({"Links on this page", 0, Command::PageLinks});
            if (!link_returns_.empty())
                menu_.push_back({"Back to reading position", 0, Command::ReturnFromLink});
            menu_.push_back({"Find in book", 0, Command::FindInBook});
            menu_.push_back({"Save and exit", 0, Command::Exit});
        }
        if (screen_ == Screen::Novel || screen_ == Screen::OnlineChapters)
        {
            menu_.push_back({"Download chapter range", 0, Command::DownloadRange});
            if (offline_count_)
                menu_.push_back({"Clear downloaded chapters", 0, Command::ClearOnlineCache});
        }
        if (retry_available_ && (is_online_screen() || screen_ == Screen::Reader))
            menu_.insert(menu_.begin(), {"Retry request", 0, Command::Retry});
        menu_selected_ = 0;
        ++folder_revision_;
    }
    std::vector<Action> App::menu_toolbar() const
    {
        return {{"Select", SCE_CTRL_CROSS}, {"Close", SCE_CTRL_CIRCLE, Command::CloseMenu}};
    }
    std::vector<Action> App::toolbar() const
    {
        if (!menu_.empty())
            return menu_toolbar();
        if (ime_active_)
            return {};
        if (reader_busy_)
            return reader_cancel_requested_ ? std::vector<Action>{} : std::vector<Action>{{"Cancel", SCE_CTRL_CIRCLE}};
        if (book_search_.pending())
            return {{"Cancel search", SCE_CTRL_CIRCLE, Command::Dismiss}};
        if (online_busy_)
            return removal_busy_ ? std::vector<Action>{} : std::vector<Action>{{"Cancel", SCE_CTRL_CIRCLE}};
        if (feedback_active())
        {
            if (feedback_pages() > 1)
                return {{"Previous", SCE_CTRL_LEFT, Command::FeedbackPrevious, feedback_page_ > 0},
                        {"Next", SCE_CTRL_RIGHT, Command::FeedbackNext, feedback_page_ + 1 < feedback_pages()},
                        {"Close", SCE_CTRL_CIRCLE}};
            return {{"Select", SCE_CTRL_CROSS}, {"Close", SCE_CTRL_CIRCLE}};
        }
        const Action options{"Options", SCE_CTRL_START, Command::More};
        const auto confirm = [&](const std::string &fallback)
        {
            const auto focus = focus_memory_.find(focus_key());
            if (focus != focus_memory_.end())
                for (const auto &control : widgets())
                    if (control.target.id == focus->second && control.kind == WidgetKind::Action)
                        return Action{control.action.label, SCE_CTRL_CROSS, Command::Button, control.action.enabled};
            return Action{fallback, SCE_CTRL_CROSS};
        };
        if (screen_ == Screen::About)
            return {{"Select", SCE_CTRL_CROSS}};
        if (screen_ == Screen::WifiUpload)
            return {{"Stop & Back", SCE_CTRL_CIRCLE}};
        if (screen_ == Screen::Reader && (selecting_passage_ || word_lookup_mode_ || dict_open_))
            return {};
        if (screen_ == Screen::Reader && quick_hud_open_)
        {
            std::vector<Action> actions = {{"Select", SCE_CTRL_CROSS}, {"Close", SCE_CTRL_CIRCLE}};
            if (quick_hud_scrubbed_)
                actions.push_back({"Undo jump", SCE_CTRL_SELECT});
            actions.push_back({"Controls", SCE_CTRL_START, Command::More});
            return actions;
        }
        if (screen_ == Screen::Reader)
            return {{"Chapters", SCE_CTRL_CROSS}, {"Back", SCE_CTRL_CIRCLE}, {"Bookmark", SCE_CTRL_SQUARE, Command::SaveBookmark, !lines_.empty()}, {"Quick", SCE_CTRL_TRIANGLE, Command::QuickHud}, {"Controls", SCE_CTRL_START, Command::More}};
        if (screen_ == Screen::Image)
            return {{"Zoom in", SCE_CTRL_CROSS}, {"Back", SCE_CTRL_CIRCLE}, options};
        if (screen_ == Screen::Library && !importing_)
            return {confirm("Open"),
                    {library_search_active_ ? "Clear search" : "Back", SCE_CTRL_CIRCLE},
                    {"Search", SCE_CTRL_SQUARE, Command::Search},
                    {"Filter", SCE_CTRL_TRIANGLE, Command::Sort},
                    options};
        if (screen_ == Screen::Library && importing_)
        {
            if (!relink_filename_.empty())
                return {{"Open / Locate", SCE_CTRL_CROSS, Command::Button, !order_.empty() && !browser_loading_},
                        {"Back", SCE_CTRL_CIRCLE},
                        {"Refresh", SCE_CTRL_TRIANGLE}};
            return {{"Open / Select", SCE_CTRL_CROSS, Command::Button, !order_.empty() && !browser_loading_},
                    {"Back", SCE_CTRL_CIRCLE},
                    {"Import selected", SCE_CTRL_SQUARE, Command::Button, !import_marks_.empty()},
                    options};
        }
        if (screen_ == Screen::Settings)
            return {{"Back", SCE_CTRL_CIRCLE, Command::CancelSettings}, {"Category", SCE_CTRL_TRIANGLE, Command::SettingsNextTab}, {"Reset", SCE_CTRL_SELECT, Command::ResetSettings}, options};
        if (screen_ == Screen::Contents && !publication_.contents.empty())
            return {{"Open", SCE_CTRL_CROSS}, {"Back", SCE_CTRL_CIRCLE}, {contents_sections_ ? "Chapters" : "Sections", SCE_CTRL_SQUARE, Command::ToggleSections}, options};
        if (screen_ == Screen::Sources)
            return {{"Open", SCE_CTRL_CROSS, Command::Button, online_size() > 0},
                    {"Back", SCE_CTRL_CIRCLE},
                    {"Reload", SCE_CTRL_SQUARE, Command::ReloadSources},
                    {"Check new", SCE_CTRL_TRIANGLE, Command::CheckNewChapters, has_online_library_books()},
                    options};
        if (paged_screen())
        {
            const auto count = page_count();
            return {{screen_ == Screen::Library && importing_ ? "Import" : "Open", SCE_CTRL_CROSS, Command::Button, count > 0},
                    {"Back", SCE_CTRL_CIRCLE},
                    options};
        }
        if (screen_ == Screen::Book || screen_ == Screen::Novel)
        {
            bool selectable = false;
            const auto focus = focus_memory_.find(focus_key());
            if (focus != focus_memory_.end())
                for (const auto &control : widgets())
                    if (control.target.id == focus->second)
                        selectable = control.kind == WidgetKind::Action && control.target.enabled;
            const Action select{"Select", SCE_CTRL_CROSS, Command::Button, selectable};
            if (screen_ == Screen::Book)
                return {select, {"Back", SCE_CTRL_CIRCLE}, {"Shelves", SCE_CTRL_SQUARE, Command::BookShelves, !order_.empty() && !entries_[order_[selected_]].guide}, options};
            return {select, {"Back", SCE_CTRL_CIRCLE}, {"Add to Library", SCE_CTRL_SQUARE, Command::Button, !in_library()}, options};
        }
        if (screen_ == Screen::Home)
        {
            const auto focus = focus_memory_.find(focus_key());
            if (focus != focus_memory_.end())
            {
                if (focus->second >= 1010 && focus->second < 1010 + reader::ui::home_shelf_max)
                    return {{"Resume", SCE_CTRL_CROSS}};
                if (focus->second == 1020)
                    return {{"Open Bookmark", SCE_CTRL_CROSS}};
            }
            return {{reader::ui::recent_book(entries_) < entries_.size() ? "Continue" : "Library", SCE_CTRL_CROSS}};
        }
        return {{screen_ == Screen::About ? "Select" : "Open", SCE_CTRL_CROSS}, {"Back", SCE_CTRL_CIRCLE}, options};
    }
    reader::ui::Rect App::toolbar_rect(const std::vector<Action> &actions, int index) const
    {
        const int count = static_cast<int>(actions.size());
        if (count <= 0 || index < 0 || index >= count)
            return {0, 0, 0, 0};
        const int cw = canvas_width(), ch = canvas_height();
        const int bar_y = ch - 60;
        const auto action_width = [&](const Action &action)
        {
            const auto icon = reader::visual::controller_icon_width(controller_key(action.button));
            return icon + (icon ? 10 : 0) + fonts_.width(reader::FontRole::Interface, 22, action.label) + 32;
        };
        if (count > 1 && actions.back().command == Command::More)
        {
            const int options_width = std::max(is_portrait() ? 136 : 200, action_width(actions.back()));
            const int options_x = cw - 28 - options_width;
            if (index == count - 1)
                return {options_x, bar_y, options_width, 56};
            const int gap = 8;
            const int available = std::max(0, options_x - 28 - gap * (count - 1));
            int total = 0;
            for (int i = 0; i < count - 1; ++i)
                total += action_width(actions[i]);
            int x = 28;
            for (int i = 0; i < count - 1; ++i)
            {
                const int desired = action_width(actions[i]);
                const int w = total > available && total > 0 ? desired * available / total : desired;
                if (i == index)
                    return {x, bar_y, w, 56};
                x += w + gap;
            }
        }
        if (screen_ == Screen::Home && menu_.empty() && !feedback_active() && !online_busy_ && count == 1)
            return {28, bar_y, 240, 56};
        if (is_portrait())
        {
            const int w = (cw - 56 - (count - 1) * 12) / count;
            return {28 + index * (w + 12), bar_y, w, 56};
        }
        return reader::ui::toolbar_button(index, count);
    }
    void App::draw_toolbar() const
    {
        using namespace reader::visual;
        if (screen_ == Screen::Reader && (selecting_passage_ || (immersive_ && !quick_hud_open_ && menu_.empty() && !feedback_active() && !online_busy_)))
            return;
        const auto actions = toolbar();
        if (actions.empty())
            return;
        hint_bar(canvas_width(), canvas_height(), draw_y_offset_);
        for (std::size_t i = 0; i < actions.size(); ++i)
            draw_footer_action(toolbar_rect(actions, i), actions[i]);
    }
    reader::visual::ControllerButton App::controller_key(unsigned button) const
    {
        using namespace reader::visual;
        const unsigned shown = display_button(button);
        return shown == SCE_CTRL_CROSS ? ControllerButton::Cross : shown == SCE_CTRL_CIRCLE ? ControllerButton::Circle
                                                                 : shown == SCE_CTRL_SQUARE   ? ControllerButton::Square
                                                                 : shown == SCE_CTRL_TRIANGLE ? ControllerButton::Triangle
                                                                 : shown == SCE_CTRL_START    ? ControllerButton::Start
                                                                 : shown == SCE_CTRL_SELECT   ? ControllerButton::Select
                                                                 : shown == SCE_CTRL_LTRIGGER ? ControllerButton::L
                                                                 : shown == SCE_CTRL_RTRIGGER ? ControllerButton::R
                                                                                              : ControllerButton::None;
    }
    reader::ui::Rect App::footer_hint_rect(const reader::ui::Rect &box, const Action &action) const
    {
        using namespace reader::visual;
        const auto key = controller_key(action.button);
        const int desired = controller_icon_width(key) + (key == ControllerButton::None ? 0 : 10) + fonts_.width(reader::FontRole::Interface, 22, action.label);
        const bool right = action.button == SCE_CTRL_START;
        const int edge = box.x + box.width - 16;
        const int left = right ? std::max(box.x, edge - desired) : box.x + 16;
        const int top = canvas_height() - hint_bar_height;
        return {left, top, std::min(desired, edge - left), hint_bar_height};
    }
    reader::ui::Rect App::footer_touch_rect(const reader::ui::Rect &box, const Action &action) const
    {
        auto hit = footer_hint_rect(box, action);
        hit.x -= 8;
        hit.width += 16;
        return hit;
    }
    void App::draw_footer_action(const reader::ui::Rect &box, const Action &action) const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        const auto key = controller_key(action.button);
        const auto bounds = footer_hint_rect(box, action);
        const int edge = box.x + box.width - 16;
        const bool pressed = action.enabled && action.label == pressed_action_ && sceKernelGetProcessTimeWide() < pressed_until_;
        const auto tint = !action.enabled ? mix(t.surface, t.muted, 0.55f) : pressed ? t.accent
                                                                                     : reader::visual::text;
        const int center_y = canvas_height() - hint_bar_height / 2 + draw_y_offset_;
        if (center_y < -24 || center_y > 568)
            return;
        controller_hint(fonts_, key, action.label, bounds.x, center_y, edge - bounds.x, tint);
    }
    void App::draw_menu() const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        const int cw = canvas_width(), ch = canvas_height();
        const int scrim_top = has_sidebar() ? 0 : 44;
        vita2d_draw_rectangle(0, scrim_top + draw_y_offset_, cw, ch - hint_bar_height - scrim_top, 0x58000000u);
        const auto layout = menu_layout();
        auto box = layout.box;
        box.y += draw_y_offset_;
        popup(box);
        const bool submenu = !menu_parents_.empty();
        if (submenu)
        {
            const auto back = layout.back();
            icon(Icon::ChevronLeft, back.x + 16, back.y + 16 + draw_y_offset_, t.accent, 1.0f);
        }
        const int title_left = submenu ? 40 : 14;
        text(box.x + title_left, box.y + 25, t.text, 0.88f, menu_title_, box.width - title_left - 14, reader::FontRole::Heading);
        divider(box.x + 12, box.y + 33, box.width - 24, false, t.border);
        for (int i = layout.first; i < layout.first + layout.visible && i < static_cast<int>(menu_.size()); ++i)
        {
            auto row = layout.row(i);
            row.y += draw_y_offset_;
            const auto &action = menu_[i];
            const bool selected = i == static_cast<int>(menu_selected_);
            if (selected)
            {
                rounded(row.x, row.y, row.width, row.height, t.accent_soft, 6);
                rounded(row.x + 2, row.y + 6, 3, row.height - 12, t.accent, 1);
            }
            bool active = menu_option_active(action.command);
            if (action.command == Command::SelectShelf)
                active = action.index == 0 ? active_shelf_.empty()
                                           : (action.index - 1 < shelves_.shelves.size() && shelves_.shelves[action.index - 1] == active_shelf_);
            else if (action.command == Command::ToggleBookShelf && action.index < shelves_.shelves.size())
                active = reader::book_in_shelf(shelves_, shelf_book_target_, shelves_.shelves[action.index]);
            else if (action.command == Command::SetReadingLayout)
                active = static_cast<int>(action.index) == settings_.reading_layout;
            const auto tint = action.enabled ? t.text : t.muted;
            if (active)
                icon(Icon::Check, row.x + 17, row.y + 17, t.accent, 0.88f);
            const bool child = menu_opens_submenu(action.command);
            if (child)
                icon(Icon::Chevron, row.x + row.width - 16, row.y + 17, action.enabled ? t.accent : t.muted, 0.92f);
            text(row.x + 34, row.y + 24, tint, 0.84f, action.label, row.width - (child ? 66 : 44),
                 selected ? reader::FontRole::Heading : reader::FontRole::Interface);
        }
    }
    bool App::menu_opens_submenu(Command command)
    {
        return command == Command::Sort || command == Command::AddBook || command == Command::Speech || command == Command::SpeechVoiceMenu || command == Command::BookmarkActions || command == Command::RemoveBook || command == Command::DeleteBookmark || command == Command::DeleteGlobalHighlight || command == Command::ClearOnlineCache || command == Command::SpeechTimerMenu || command == Command::ShelvesMenu || command == Command::ManageShelves || command == Command::BookShelves || command == Command::DeleteShelf || command == Command::LibraryLayoutMenu || command == Command::ReadingLayoutMenu || command == Command::AutoScrollMenu || command == Command::HighlightsMenu || command == Command::ViewBookHighlights || command == Command::HighlightDelete;
    }
    void App::show_reading_layout_menu()
    {
        add_book_menu_ = false;
        focus_memory_.erase(100);
        menu_title_ = "Reading layout";
        menu_ = {{"Single page (Landscape)", 0, Command::SetReadingLayout, true, 0},
                 {"Two-column 3D book", 0, Command::SetReadingLayout, true, 1},
                 {"Portrait 90° CCW (Locked)", 0, Command::SetReadingLayout, true, 2},
                 {"Portrait 90° CW (Locked)", 0, Command::SetReadingLayout, true, 3},
                 {"Follow orientation (Auto)", 0, Command::SetReadingLayout, true, 4},
                 {immersive_ ? "Show reading bar" : "Hide reading bar", 0, Command::Immersive}};
        menu_selected_ = static_cast<std::size_t>(std::max(0, std::min(reader::reading_layout_count - 1, settings_.reading_layout)));
        ++folder_revision_;
    }
    void App::show_auto_scroll_menu()
    {
        add_book_menu_ = false;
        focus_memory_.erase(100);
        menu_title_ = "Auto-scroll";
        const std::string toggle_lbl = auto_scroll_active_ ? (auto_scroll_paused_ ? "Resume auto-scroll" : "Pause auto-scroll") : "Start auto-scroll";
        menu_ = {{toggle_lbl, 0, Command::AutoScrollToggle, !lines_.empty()},
                 {"Stop auto-scroll", 0, Command::AutoScrollStop, auto_scroll_active_},
                 {"Slower (" + std::to_string(std::max(reader::auto_scroll_speed_min, settings_.auto_scroll_speed - 1)) + "/10)", 0, Command::AutoScrollSlower, settings_.auto_scroll_speed > reader::auto_scroll_speed_min},
                 {"Faster (" + std::to_string(std::min(reader::auto_scroll_speed_max, settings_.auto_scroll_speed + 1)) + "/10)", 0, Command::AutoScrollFaster, settings_.auto_scroll_speed < reader::auto_scroll_speed_max},
                 {settings_.auto_scroll_auto_advance ? "Next chapter: On" : "Next chapter: Off", 0, Command::AutoScrollAutoAdvance}};
        menu_selected_ = 0;
        ++folder_revision_;
    }
    void App::show_highlights_menu()
    {
        add_book_menu_ = false;
        focus_memory_.erase(100);
        menu_title_ = "Highlights & Dictionary";
        menu_ = {{"Dictionary lookup", 0, Command::DictionaryLookup, !lines_.empty()},
                 {"Highlight passage", 0, Command::StartHighlightSelection, !lines_.empty()},
                 {"Book highlights (" + std::to_string(annotations_.items.size()) + ")", 0, Command::ViewBookHighlights, !annotations_.items.empty(), 0}};
        menu_selected_ = 0;
        ++folder_revision_;
    }
    void App::show_book_highlights(std::size_t first)
    {
        add_book_menu_ = false;
        focus_memory_.erase(100);
        menu_title_ = "Highlights (" + std::to_string(annotations_.items.size()) + ")";
        menu_.clear();
        constexpr std::size_t per_page = 6;
        for (auto i = first; i < annotations_.items.size() && i < first + per_page; ++i)
        {
            const auto &ann = annotations_.items[i];
            std::string lbl = "Ch " + std::to_string(ann.chapter + 1) + " · " + (ann.note.empty() ? ann.quote : (ann.note + " — " + ann.quote));
            menu_.push_back({lbl, 0, Command::JumpToHighlight, true, static_cast<std::size_t>(ann.id)});
        }
        if (first)
            menu_.push_back({"Previous highlights", 0, Command::ViewBookHighlights, true, first - per_page});
        if (first + per_page < annotations_.items.size())
            menu_.push_back({"More highlights", 0, Command::ViewBookHighlights, true, first + per_page});
        menu_selected_ = 0;
        ++folder_revision_;
    }
    void App::show_highlight_popup(std::uint64_t id)
    {
        const auto *ann = annotations_.find(id);
        if (!ann)
            return;
        active_annotation_id_ = id;
        add_book_menu_ = false;
        focus_memory_.erase(100);
        const char *color_names[] = {"Yellow", "Green", "Blue", "Pink"};
        menu_title_ = ann->note.empty() ? "Highlight" : ("Note: " + ann->note);
        menu_ = {{"Look up word", 0, Command::DictionaryDefineWord},
                 {ann->note.empty() ? "Add note..." : "Edit note...", 0, Command::HighlightEditNote}};
        if (!ann->note.empty())
            menu_.push_back({"Delete note", 0, Command::HighlightClearNote});
        menu_.push_back({"Color: " + std::string(color_names[std::max(0, std::min(3, ann->color))]), 0, Command::HighlightCycleColor});
        if (settings_.tts_enabled)
            menu_.push_back({"Read from here", 0, Command::SpeechReadFromSelection});
        menu_.push_back({"Delete highlight", 0, Command::HighlightDelete});
        menu_selected_ = 0;
        ++folder_revision_;
    }
    bool App::menu_option_active(Command command) const
    {
        const bool is_grid = settings_.library_view == static_cast<int>(reader::LibraryViewMode::Grid);
        return (command == Command::SortTitle && sort_ == reader::LibrarySort::Title) ||
               (command == Command::SortRecent && sort_ == reader::LibrarySort::Recent) ||
               (command == Command::SortProgress && sort_ == reader::LibrarySort::Progress) ||
               (command == Command::FilterAll && filter_ == reader::LibraryFilter::All) ||
               (command == Command::FilterReading && filter_ == reader::LibraryFilter::Reading) ||
               (command == Command::FilterFinished && filter_ == reader::LibraryFilter::Finished) ||
               (command == Command::LibraryViewGrid && is_grid) ||
               (command == Command::LibraryViewList && !is_grid) ||
               (command == Command::LibraryGridLarge && is_grid && settings_.library_grid_size == static_cast<int>(reader::LibraryGridSize::Large)) ||
               (command == Command::LibraryGridNormal && is_grid && settings_.library_grid_size == static_cast<int>(reader::LibraryGridSize::Normal)) ||
               (command == Command::LibraryGridCompact && is_grid && settings_.library_grid_size == static_cast<int>(reader::LibraryGridSize::Compact)) ||
               (command == Command::LibraryToggleTitles && is_grid && settings_.library_show_titles);
    }
    std::vector<reader::Line> App::feedback_rows() const
    {
        if (feedback_message_ != message_)
        {
            feedback_message_ = message_;
            feedback_page_ = 0;
        }
        return ui_wrap(message_, feedback_box().width - 48, 24, reader::FontRole::Interface);
    }
    std::size_t App::feedback_pages() const
    {
        const auto count = (feedback_rows().size() + 5) / 6;
        return (retry_available_ || update_download_ready_) ? 1 : count;
    }
    reader::ui::Rect App::feedback_page_action(int index) const
    {
        const auto box = feedback_box();
        return {box.x + 16 + index * 160, box.y + box.height - 72, 152, 56};
    }
    reader::ui::Rect App::feedback_action(bool retry) const
    {
        const auto box = feedback_box();
        if (!online_busy_ && feedback_pages() > 1)
            return feedback_page_action(retry ? 0 : 2);
        if ((retry_available_ || update_download_ready_) && !online_busy_)
            return {box.x + 16 + (retry ? 0 : 248), box.y + box.height - 72, 232, 56};
        return {box.x + 16, box.y + box.height - 72, box.width - 32, 56};
    }
    void App::draw_feedback() const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        if (message_.empty())
            return;
        if (message_ == notice_)
        {
            const auto now = sceKernelGetProcessTimeWide();
            float opacity = 1.0f;
            if (notice_until_ > now && (notice_until_ - now) < 300000)
                opacity = static_cast<float>(notice_until_ - now) / 300000.f;
            const int cw = canvas_width(), ch = canvas_height();
            const std::string clipped = fit(message_, 0.80f, std::min(576, cw - 80), reader::FontRole::Interface);
            const int tw = fonts_.width(reader::FontRole::Interface, 21, clipped);
            auto tbox = reader::ui::toast_rect(tw);
            if (is_portrait())
            {
                tbox.width = std::min(tbox.width, cw - 32);
                tbox.x = (cw - tbox.width) / 2;
                tbox.y = ch - 100;
            }
            tbox.y += draw_y_offset_;
            if (tbox.y + tbox.height < 0 || tbox.y > 544)
                return;
            toast_box(tbox.x, tbox.y, tbox.width, tbox.height, opacity);
            const unsigned text_alpha = static_cast<unsigned>(255 * std::max(0.f, std::min(1.f, opacity)));
            const unsigned tint = (t.text & 0x00ffffffu) | (text_alpha << 24);
            const unsigned icon_tint = (t.accent & 0x00ffffffu) | (text_alpha << 24);
            icon(Icon::Info, tbox.x + 22, tbox.y + tbox.height / 2, icon_tint, 0.90f);
            fonts_.draw(reader::FontRole::Interface, 21, tbox.x + 40, tbox.y + 26, tint, clipped);
            return;
        }
        const auto rows = feedback_rows();
        const auto count = std::min<std::size_t>(rows.size(), online_busy_ ? 4 : 6);
        const auto box = feedback_box();
        const auto bottom = box.y + box.height;
        if (feedback_active() || online_busy_)
        {
            const int top = has_sidebar() ? 0 : 44;
            vita2d_draw_rectangle(0, top, 960, reader::visual::hint_bar_top - top, 0xb0000000);
        }
        reader::visual::popup(box);
        const auto first = online_busy_ ? 0 : feedback_page_ * 6;
        for (std::size_t i = 0; i < count && first + i < rows.size(); ++i)
            text(box.x + 24, box.y + 36 + i * 28, t.text, 0.92f, rows[first + i].text, box.width - 48);
        if (!online_busy_ && feedback_pages() > 1)
        {
            text(box.x + 24, box.y + 203, t.muted, 0.65f,
                 "Page " + std::to_string(feedback_page_ + 1) + " / " + std::to_string(feedback_pages()), box.width - 48);
            button(feedback_page_action(0), {"Previous", 0, Command::FeedbackPrevious, feedback_page_ > 0});
            button(feedback_page_action(1), {"Next", 0, Command::FeedbackNext, feedback_page_ + 1 < feedback_pages()});
        }
        if (retry_available_ && !online_busy_)
            button(feedback_action(true), {"Retry", 0, Command::Retry}, false, true);
        else if (update_download_ready_ && !online_busy_)
            button(feedback_action(true), {"Download VPK", 0, Command::DownloadUpdate}, false, true);
        if (feedback_active())
            button(feedback_action(false), {"Dismiss"});
        if (online_busy_)
        {
            if (download_total_ > 0)
            {
                progress(box.x + 24, bottom - 120, box.width - 48, float(download_completed_) / download_total_, 6);
                text(box.x + 24, bottom - 92, t.muted, 0.8f,
                     std::to_string(download_completed_) + " / " + std::to_string(download_total_) + " completed", box.width - 48);
            }
            else
            {
                const float phase = static_cast<float>((sceKernelGetProcessTimeWide() / 16000) % 60) / 60.f;
                spinner(box.x + 42, bottom - 104, 13, phase, t.accent);
                text(box.x + 68, bottom - 97, t.muted, 0.82f,
                     removal_busy_ ? "Deleting saved data..." : "Connecting...", box.width - 92);
            }
            if (!removal_busy_)
                button(feedback_action(false), {"Cancel",
                                                (retry_request_.action == reader::online::Action::CheckUpdates ||
                                                 retry_request_.action == reader::online::Action::Browse)
                                                    ? 0u
                                                    : static_cast<unsigned>(SCE_CTRL_CIRCLE)});
        }
    }
} // namespace novelreader
