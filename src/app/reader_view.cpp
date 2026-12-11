#include "app/app_state.hpp"

namespace novelreader
{
    std::size_t App::visible_illustration() const
    {
        std::size_t selected = reader::no_illustration;
        int largest = 0;
        if (screen_ != Screen::Reader)
            return selected;
        for (auto i = top_; i < visible_end(); ++i)
        {
            const auto &block = lines_[i];
            const int area = block.image_width * block.image_height;
            if (block.illustration != reader::no_illustration && area > largest)
            {
                largest = area;
                selected = block.illustration;
            }
        }
        return selected;
    }
    bool App::image_controls() const
    {
        return screen_ == Screen::Image || (screen_ == Screen::Reader &&
                                            (inspecting_ || visible_illustration() != reader::no_illustration));
    }
    bool App::reserve_image_sticks() const
    {
        return image_controls() &&
               !quick_hud_open_ && menu_.empty() && !ime_active_ && !feedback_active() && !online_busy_;
    }
    reader::ui::Rect App::image_area() const
    {
        return inspecting_ ? reader::ui::Rect{0, 0, 960, 544} : reader::ui::Rect{48, reader::ui::image_top, 864, reader::ui::image_height};
    }
    void App::end_inspection()
    {
        if (!inspecting_)
            return;
        inspecting_ = false;
        inspection_hint_until_ = 0;
        release_image();
        zoom_ = 1;
        pan_x_ = pan_y_ = 0;
        redraw_ = true;
    }
    void App::image_sticks(float x, float y, float zoom_axis, float seconds)
    {
        if (!can_pan_image())
            return;
        if (screen_ == Screen::Reader && !inspecting_)
        {
            if (zoom_axis <= 0)
                return;
            show_illustration(visible_illustration(), Screen::Reader);
            if (!inspecting_)
                return;
        }
        const float next = std::max(1.f, std::min(4.f, zoom_ * std::pow(2.f, zoom_axis * seconds)));
        if (next != zoom_)
        {
            const auto ratio = next / zoom_;
            pan_x_ *= ratio;
            pan_y_ *= ratio;
            zoom_ = next;
            clamp_pan();
            redraw_ = true;
        }
        if (inspecting_ && zoom_axis < 0 && zoom_ <= 1)
        {
            end_inspection();
            return;
        }
        pan_image(-x * 480 * seconds, -y * 480 * seconds);
    }
    void App::pan_image(float dx, float dy)
    {
        if (screen_ != Screen::Image && !inspecting_)
            return;
        const auto before_x = pan_x_, before_y = pan_y_;
        pan_x_ += dx;
        pan_y_ += dy;
        clamp_pan();
        if (pan_x_ != before_x || pan_y_ != before_y)
            redraw_ = true;
    }
    void App::transform_image(const reader::controls::Gesture &gesture)
    {
        redraw_ = true;
        pan_x_ += gesture.dx;
        pan_y_ += gesture.dy;
        const auto next = std::max(1.0f, std::min(4.0f, zoom_ * gesture.scale));
        const auto ratio = next / zoom_;
        // Keep the image point beneath the pinch midpoint stationary.
        const auto area = image_area();
        pan_x_ = gesture.x - 480 - (gesture.x - 480 - pan_x_) * ratio;
        pan_y_ = gesture.y - (area.y + area.height / 2) - (gesture.y - (area.y + area.height / 2) - pan_y_) * ratio;
        zoom_ = next;
        clamp_pan();
    }
    bool App::input_reader(unsigned pressed)
    {
        if (pressed & SCE_CTRL_CIRCLE)
        {
            const reader::perf::Scope timing(reader::perf::Event::ReaderExit);
            speech_.stop();
            if (publication_.online)
                online_selected_ = chapter_;
            save();
            screen_ = publication_.online ? Screen::OnlineChapters : Screen::Library;
            if (screen_ == Screen::Library)
            {
                nav_active_ = nav_selected_ = 1;
                sidebar_focus_ = false;
            }
            // The open chapter and offline summary already describe this
            // book. Closing it must not probe every downloaded chapter.
            if (publication_.online)
            {
                online_saved_chapter_ = chapter_;
                online_started_ = true;
            }
            const auto keep = active_filename_;
            clear_reading();
            ensure_library_order(keep);
            if (screen_ == Screen::Library)
                update_cover();
        }
        else if (pressed & SCE_CTRL_CROSS)
        {
            contents_from_details_ = false;
            contents_sections_ = false;
            contents_selected_ = chapter_;
            screen_ = Screen::Contents;
            message_.clear();
        }
        else
        {
            if ((publication_.epub || publication_.online || publication_.chapters.size() > 1) && (pressed & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)))
            {
                const bool forward = (pressed & SCE_CTRL_RTRIGGER) != 0;
                if ((forward && chapter_ + 1 < publication_.chapters.size()) || (!forward && chapter_ > 0))
                {
                    capture_turn_page();
                    ReaderTask opts;
                    opts.start_page_turn = true;
                    opts.turn_forward = forward;
                    opts.count_page_turn = true;
                    start_chapter_load(forward ? chapter_ + 1 : chapter_ - 1, 0, false, {}, true, &opts);
                }
                return true;
            }
            const auto previous = top_;
            const auto previous_chapter = chapter_;
            if (((pressed & (SCE_CTRL_RIGHT | SCE_CTRL_RTRIGGER)) &&
                 (visible_end() < lines_.size() || chapter_ + 1 < publication_.chapters.size())) ||
                ((pressed & (SCE_CTRL_LEFT | SCE_CTRL_LTRIGGER)) && (top_ || chapter_)))
                capture_turn_page();
            if (pressed & (SCE_CTRL_RIGHT | SCE_CTRL_RTRIGGER))
            {
                if (visible_end() >= lines_.size() && chapter_ + 1 < publication_.chapters.size())
                {
                    ReaderTask opts;
                    opts.start_page_turn = true;
                    opts.turn_forward = true;
                    opts.count_page_turn = true;
                    start_chapter_load(chapter_ + 1, 0, false, {}, true, &opts);
                    return true;
                }
                else if (visible_end() < lines_.size())
                    top_ = visible_end();
            }
            if (pressed & (SCE_CTRL_LEFT | SCE_CTRL_LTRIGGER))
            {
                if (top_ == 0 && chapter_ > 0)
                {
                    ReaderTask opts;
                    opts.start_page_turn = true;
                    opts.turn_forward = false;
                    opts.count_page_turn = true;
                    start_chapter_load(chapter_ - 1, 0, true, {}, true, &opts);
                    return true;
                }
                else
                    top_ = reader::previous_page_start(pages_, top_);
            }
            if (pressed & SCE_CTRL_UP)
                step_reading(false);
            if (pressed & SCE_CTRL_DOWN)
                step_reading(true);
            bool changed = previous != top_ || previous_chapter != chapter_;
            if (changed && (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT | SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)))
            {
                start_page_turn(pressed & (SCE_CTRL_RIGHT | SCE_CTRL_RTRIGGER));
                ++stats_.pages_turned;
                stats_dirty_ = true;
            }
            if (changed)
                message_.clear();
            if (pressed & SCE_CTRL_SELECT)
            {
                if (progress_.has_bookmark)
                {
                    if (progress_.bookmark_chapter == chapter_)
                    {
                        top_ = reader::block_at_offset(lines_, progress_.bookmark);
                        changed = true;
                    }
                    else
                    {
                        start_chapter_load(progress_.bookmark_chapter, progress_.bookmark);
                        return true;
                    }
                }
                else
                    message_ = "Open Reading controls → Bookmarks to save a bookmark.";
            }
            if (changed)
                save();
        }
        return true;
    }
    bool App::input_contents(unsigned pressed)
    {
        if ((pressed & SCE_CTRL_SQUARE) && !publication_.contents.empty())
            return perform({"Sections", 0, Command::ToggleSections});
        if (pressed & SCE_CTRL_TRIANGLE)
        {
            jump_to_chapter();
            return true;
        }
        if ((pressed & SCE_CTRL_UP) && contents_selected_ > 0)
            --contents_selected_;
        if ((pressed & SCE_CTRL_DOWN) && contents_selected_ + 1 < page_count())
            ++contents_selected_;
        if (pressed & SCE_CTRL_LEFT)
            contents_selected_ = contents_selected_ >= 5 ? contents_selected_ - 5 : 0;
        if ((pressed & SCE_CTRL_RIGHT) && page_count())
            contents_selected_ = std::min(contents_selected_ + 5, page_count() - 1);
        if (pressed & SCE_CTRL_CIRCLE)
        {
            if (contents_from_details_)
            {
                contents_from_details_ = false;
                screen_ = Screen::Book;
                clear_reading();
                update_cover();
            }
            else
                screen_ = Screen::Reader;
            message_.clear();
        }
        if (pressed & SCE_CTRL_CROSS)
        {
            if (contents_sections_)
            {
                if (contents_selected_ < publication_.contents.size())
                {
                    const auto &target = publication_.contents[contents_selected_].target;
                    const auto &chapters = publication_.chapters;
                    const auto found = std::find_if(chapters.begin(), chapters.end(), [&](const reader::Chapter &chapter)
                                                    { return chapter.path == target.path; });
                    if (found == chapters.end())
                    {
                        message_ = "This link points outside the readable chapters.";
                        return true;
                    }
                    const auto index = static_cast<std::size_t>(found - chapters.begin());
                    if (index == chapter_ && !lines_.empty())
                    {
                        if (open_document_target(target))
                        {
                            contents_from_details_ = false;
                            screen_ = Screen::Reader;
                            save();
                        }
                    }
                    else
                    {
                        ReaderTask opts;
                        opts.from_contents = true;
                        start_chapter_load(index, 0, false, target.fragment, true, &opts);
                    }
                }
            }
            else if (!lines_.empty() && contents_selected_ == chapter_)
            {
                contents_from_details_ = false;
                screen_ = Screen::Reader;
                save();
            }
            else if (contents_selected_ < publication_.chapters.size())
            {
                ReaderTask opts;
                opts.from_contents = true;
                start_chapter_load(contents_selected_, contents_selected_ == progress_.chapter ? progress_.offset : 0,
                                   false, {}, true, &opts);
            }
        }
        return true;
    }
    bool App::input_image(unsigned pressed)
    {
        if (pressed & SCE_CTRL_CIRCLE)
        {
            release_image();
            screen_ = image_return_;
            message_.clear();
        }
        else
        {
            if ((pressed & SCE_CTRL_LTRIGGER) && illustration_selected_ > 0)
                show_illustration(illustration_selected_ - 1, image_return_);
            if ((pressed & SCE_CTRL_RTRIGGER) && illustration_selected_ + 1 < book_.illustrations.size())
                show_illustration(illustration_selected_ + 1, image_return_);
            if (pressed & SCE_CTRL_CROSS)
                zoom_ = std::min(4.0f, zoom_ * 1.25f);
            if (pressed & SCE_CTRL_SQUARE)
                zoom_ = std::max(1.0f, zoom_ / 1.25f);
            if (pressed & SCE_CTRL_TRIANGLE)
            {
                zoom_ = 1.0f;
                pan_x_ = pan_y_ = 0;
            }
            if (pressed & SCE_CTRL_LEFT)
                pan_x_ += 40;
            if (pressed & SCE_CTRL_RIGHT)
                pan_x_ -= 40;
            if (pressed & SCE_CTRL_UP)
                pan_y_ += 40;
            if (pressed & SCE_CTRL_DOWN)
                pan_y_ -= 40;
            clamp_pan();
        }
        return true;
    }
    void App::clear_reading()
    {
        cancel_reader_load();
        flush_stats();
        reading_session_tick_ = 0;
        pending_reader_load_ = {};
        const reader::perf::Scope timing(reader::perf::Event::Cleanup);
        close_quick_hud(false);
        end_inspection();
        speech_.stop();
        page_turn_until_ = 0;
        drag_axis_ = 0;
        scroll_until_ = 0;
        bars_until_ = 0;
        vita2d_wait_rendering_done();
        turn_page_.reset();
        bookmarks_return_ = Screen::Home;
        inline_images_.clear();
        book_ = {};
        clear_reader_navigation();
        publication_ = {};
        std::vector<reader::LayoutBlock>().swap(lines_);
        pages_.clear();
        page_units_.clear();
        active_filename_.clear();
        persisted_filename_.clear();
    }
    void App::clear_reader_navigation()
    {
        link_returns_.clear();
        book_search_.cancel();
        book_search_.matches.clear();
    }
    void App::show_speech()
    {
        focus_memory_.erase(100);
        menu_title_ = "Read aloud (TTS)";
        const auto state = speech_.status().state;
        const bool playing = state == reader::speech::State::Speaking;
        const bool paused = state == reader::speech::State::Paused;
        menu_ = {{playing ? "Pause narration" : paused ? "Resume narration"
                                                       : "Start here",
                  0, Command::SpeechToggle, !lines_.empty()},
                 {"Stop narration", 0, Command::SpeechStop, playing || paused},
                 {"Slower (" + std::to_string(std::max(100, settings_.speech_rate - 25)) + " wpm)", 0, Command::SpeechSlower, settings_.speech_rate > 100},
                 {"Faster (" + std::to_string(std::min(350, settings_.speech_rate + 25)) + " wpm)", 0, Command::SpeechFaster, settings_.speech_rate < 350},
                 {settings_.speech_auto_advance ? "Next chapter: On" : "Next chapter: Off", 0, Command::SpeechAutoAdvance},
                 {speech_deadline_ ? "Sleep timer: On" : "Sleep timer", 0, Command::SpeechTimerMenu, playing || paused}};
        menu_selected_ = 0;
        ++folder_revision_;
    }
    void App::tick_speech()
    {
        if (reader_busy_)
            return;
        using reader::speech::State;
        auto status = speech_.status();
        if (screen_ != Screen::Reader)
        {
            if (status.state != State::Idle)
                speech_.stop();
            speech_deadline_ = 0;
            speech_seen_ = State::Idle;
            return;
        }
        if (speech_deadline_ && sceKernelGetProcessTimeWide() >= speech_deadline_ && !lines_.empty())
        {
            speech_deadline_ = 0;
            speech_.stop();
            speech_seen_ = State::Idle;
            end_inspection();
            top_ = reader::block_at_offset(lines_, status.playback_offset);
            if (save())
                notify("Sleep timer ended. Listening position saved.");
            if (menu_title_ == "Read aloud (TTS)" || menu_title_ == "Sleep timer")
            {
                if (!menu_.empty())
                    close_menu();
            }
            redraw_ = true;
            return;
        }
        if ((status.state == State::Speaking || status.state == State::Paused || status.state == State::Finished) && !lines_.empty())
        {
            // Follow the spoken sentence only when it advances, allowing manual page browsing.
            if (status.offset != speech_offset_)
            {
                end_inspection();
                redraw_ = true;
                speech_offset_ = status.offset;
                top_ = reader::block_at_offset(lines_, status.offset);
            }
        }
        if (status.state != speech_seen_)
        {
            redraw_ = true;
            if (status.state == State::Error)
            {
                speech_deadline_ = 0;
                notify(status.error);
            }
            if (status.state == State::Finished)
            {
                const auto next = chapter_ + 1;
                const bool ready = next < publication_.chapters.size() &&
                                   (!publication_.online || (next < offline_chapters_.size() && offline_chapters_[next]));
                if (settings_.speech_auto_advance && ready)
                {
                    ReaderTask opts;
                    opts.from_tts_auto = true;
                    speech_seen_ = State::Idle;
                    start_chapter_load(next, 0, false, {}, false, &opts);
                    return;
                }
                speech_deadline_ = 0;
                if (save())
                    notify("End of narration for this chapter.");
            }
            speech_seen_ = status.state;
            if (!menu_.empty() && menu_title_ == "Read aloud (TTS)")
                show_speech();
        }
    }
    void App::toggle_immersive()
    {
        if (lines_.empty())
            return;
        page_turn_until_ = 0;
        scroll_until_ = 0;
        bars_until_ = 0;
        capture_reader_frame();
        const auto offset = lines_[top_].offset;
        immersive_ = !immersive_;
        start_reflow(offset, false, true);
    }
    void App::show_find(std::size_t first, bool results)
    {
        menu_title_ = "Find in book";
        menu_.clear();
        const auto &matches = book_search_.matches;
        if (!results)
        {
            menu_.push_back({"Enter search text", 0, Command::BookSearchKeyboard});
            if (!matches.empty())
            {
                menu_.push_back({"Results (" + std::to_string(matches.size()) + ")", 0, Command::SearchResults});
                menu_.push_back({"Previous match", 0, Command::PreviousMatch});
                menu_.push_back({"Next match", 0, Command::NextMatch});
            }
        }
        else
        {
            menu_title_ = "Matches · " + std::to_string(matches.size()) + (matches.size() == reader::BookSearch::limit ? "+" : "");
            if (book_search_.unavailable)
                menu_title_ += " · " + std::to_string(book_search_.unavailable) + " skipped";
            constexpr std::size_t per_page = 6;
            for (auto i = first; i < matches.size() && i < first + per_page; ++i)
                menu_.push_back({std::to_string(matches[i].chapter + 1) + " · " + matches[i].preview, 0, Command::OpenSearchMatch, true, i});
            if (first)
                menu_.push_back({"Previous results", 0, Command::SearchResults, true, first - per_page});
            if (first + per_page < matches.size())
                menu_.push_back({"More results", 0, Command::SearchResults, true, first + per_page});
        }
        menu_selected_ = 0;
        focus_memory_.erase(100);
        ++folder_revision_;
    }
    void App::book_search_keyboard()
    {
        open_keyboard(KeyboardPurpose::BookSearch, u"Find in book");
    }
    void App::begin_book_search(const std::string &query)
    {
        if (query.empty())
            return;
        try
        {
            speech_.stop();
            speech_deadline_ = 0;
            book_search_.start(publication_, query);
            message_ = "Searching available chapters…";
        }
        catch (const std::exception &)
        {
            message_ = "Could not start book search.";
        }
    }
    void App::tick_book_search()
    {
        if (!book_search_.poll())
            return;
        redraw_ = true;
        message_ = book_search_.error;
        search_selected_ = 0;
        if (!message_.empty())
            return;
        if (book_search_.matches.empty())
            message_ = book_search_.unavailable ? "No matches in available chapters. Some chapters could not be read." : "No matches found.";
        else
            show_find(0, true);
    }
    void App::open_search_match(std::size_t index)
    {
        if (index >= book_search_.matches.size())
            return;
        const auto &match = book_search_.matches[index];
        search_selected_ = index;
        if (match.chapter != chapter_ || lines_.empty())
        {
            start_chapter_load(match.chapter, match.offset);
            return;
        }
        if (move_to_position(match.chapter, match.offset))
        {
            if (save())
                notify("Match " + std::to_string(index + 1) + " of " + std::to_string(book_search_.matches.size()));
        }
    }
    float App::animation_remaining(std::uint64_t until, std::uint64_t duration) const
    {
        const auto now = sceKernelGetProcessTimeWide();
        if (!until || now >= until)
            return 0;
        const float t = std::min(1.f, float(until - now) / duration);
        return t * t * (3 - 2 * t);
    }
    float App::scroll_displacement() const
    {
        return drag_axis_ == 2 ? drag_scroll_ : scroll_from_ * animation_remaining(scroll_until_, scroll_duration);
    }
    App::ReadingWindow App::reading_window() const
    {
        const auto area = reading_area();
        auto first = top_;
        if ((drag_axis_ == 1 || (page_drag_settle_ && page_turn_to_ == 1)) &&
            settings_.page_effect != static_cast<int>(reader::PageEffect::None))
        {
            if (page_turn_forward_ && visible_end() < lines_.size())
                first = visible_end();
            else if (!page_turn_forward_ && top_)
                first = reader::previous_page_start(pages_, top_);
            else
                return {first, first, area.top}; // Adjacent chapter opens on release.
        }
        const int displacement = static_cast<int>(scroll_displacement());
        if (!displacement)
            return {first, reader::layout_page_end(lines_, first, area.height), area.top};
        int y = area.top + displacement;
        while (y > area.top && first)
        {
            --first;
            y -= lines_[first].height;
        }
        auto end = first;
        int bottom = y;
        while (end < lines_.size() && bottom < area.top + area.height)
        {
            bottom += lines_[end].height;
            ++end;
        }
        return {first, end, y};
    }
    void App::step_reading(bool forward, std::size_t amount)
    {
        if (lines_.empty())
            return;
        const auto previous = top_;
        const auto displacement = scroll_displacement();
        top_ = forward ? std::min(top_ + amount, lines_.size() - 1) : top_ > amount ? top_ - amount
                                                                                    : 0;
        if (top_ == previous)
            return;
        float distance = 0;
        for (auto at = std::min(previous, top_); at < std::max(previous, top_); ++at)
            distance += lines_[at].height;
        scroll_from_ = displacement + (forward ? distance : -distance);
        scroll_until_ = sceKernelGetProcessTimeWide() + scroll_duration;
        redraw_ = true;
    }
    void App::cancel_reader_drag()
    {
        if (!drag_axis_)
            return;
        if (drag_axis_ == 2)
            top_ = drag_origin_top_;
        drag_axis_ = 0;
        drag_scroll_ = 0;
        page_turn_until_ = 0;
        page_drag_settle_ = false;
        scroll_until_ = 0;
        redraw_ = true;
    }
    void App::reader_drag(const reader::controls::Gesture &gesture)
    {
        using reader::controls::GestureKind;
        if (gesture.kind == GestureKind::Release)
        {
            if (drag_axis_ == 1)
            {
                const float remaining = 1 - drag_progress_;
                const float touch_y = curl_touch_y_;
                const bool commit = drag_progress_ >= 0.22f;
                const auto previous = top_, previous_chapter = chapter_;
                drag_axis_ = 0;
                if (commit)
                {
                    reuse_turn_capture_ = true;
                    input(page_turn_forward_ ? SCE_CTRL_RIGHT : SCE_CTRL_LEFT);
                    reuse_turn_capture_ = false;
                }
                if (settings_.page_effect != static_cast<int>(reader::PageEffect::None) &&
                    ((!commit) || previous != top_ || previous_chapter != chapter_))
                {
                    page_turn_from_ = remaining;
                    page_turn_to_ = commit ? 0.f : 1.f;
                    page_turn_span_ = std::max<std::uint64_t>(120000, turn_duration() * std::abs(page_turn_from_ - page_turn_to_));
                    page_turn_until_ = sceKernelGetProcessTimeWide() + page_turn_span_;
                    curl_touch_y_ = touch_y;
                    page_drag_settle_ = true;
                }
            }
            else if (drag_axis_ == 2)
            {
                float displacement = drag_scroll_;
                if (displacement < -lines_[top_].height / 2.f && top_ + 1 < lines_.size())
                {
                    displacement += lines_[top_].height;
                    ++top_;
                }
                drag_axis_ = 0;
                drag_scroll_ = 0;
                scroll_from_ = displacement;
                scroll_until_ = sceKernelGetProcessTimeWide() + scroll_duration;
                save();
            }
            redraw_ = true;
            return;
        }
        if (!drag_axis_)
        {
            const auto area = reading_area();
            if (!reader::ui::Rect{48, area.top, 864, area.height}.contains(gesture.start_x, gesture.start_y))
                return;
            const float ax = std::abs(gesture.dx), ay = std::abs(gesture.dy);
            if (std::max(ax, ay) < 16 || std::max(ax, ay) < 1.5f * std::min(ax, ay))
                return;
            page_turn_until_ = 0;
            page_drag_settle_ = false;
            bars_until_ = 0;
            scroll_until_ = 0;
            drag_origin_top_ = top_;
            if (ax > ay)
            {
                const bool forward = gesture.dx < 0;
                if ((forward && visible_end() >= lines_.size() && chapter_ + 1 >= publication_.chapters.size()) ||
                    (!forward && !top_ && !chapter_))
                    return;
                capture_turn_page(true);
                page_turn_forward_ = forward;
                drag_axis_ = 1;
            }
            else
                drag_axis_ = 2;
        }
        if (drag_axis_ == 1)
        {
            const float span = std::max(240.f, page_turn_forward_ ? gesture.start_x - 48 : 912 - gesture.start_x);
            drag_progress_ = std::max(0.f, std::min(1.f, (page_turn_forward_ ? -gesture.dx : gesture.dx) / span));
            curl_touch_y_ = std::max(0.f, std::min(1.f, (gesture.y - reading_area().top) / reading_area().height));
        }
        else
        {
            top_ = drag_origin_top_;
            drag_scroll_ = gesture.dy;
            while (drag_scroll_ <= -lines_[top_].height && top_ + 1 < lines_.size())
            {
                drag_scroll_ += lines_[top_].height;
                ++top_;
            }
            while (drag_scroll_ > 0 && top_)
            {
                --top_;
                drag_scroll_ -= lines_[top_].height;
            }
            if (!top_ && drag_scroll_ > 0)
                drag_scroll_ = 0;
            if (top_ + 1 == lines_.size() && drag_scroll_ < 0)
                drag_scroll_ = 0;
        }
        redraw_ = true;
    }
    void App::sync_inline_images()
    {
        std::vector<std::size_t> visible;
        const auto window = reading_window();
        const auto end = window.end;
        for (auto at = window.first; at < end; ++at)
            if (lines_[at].illustration != reader::no_illustration)
                visible.push_back(lines_[at].illustration);
        inline_images_.erase(std::remove_if(inline_images_.begin(), inline_images_.end(), [&](const InlineTexture &cached)
                                            { return std::find(visible.begin(), visible.end(), cached.illustration) == visible.end(); }),
                             inline_images_.end());
        for (auto at = window.first; at < end; ++at)
        {
            const auto &block = lines_[at];
            if (block.illustration == reader::no_illustration)
                continue;
            const auto found = std::find_if(inline_images_.begin(), inline_images_.end(), [&](const InlineTexture &cached)
                                            { return cached.illustration == block.illustration; });
            if (found != inline_images_.end())
                continue;
            InlineTexture cached{block.illustration, {}, book_.illustrations[block.illustration].error};
            if (cached.error.empty())
            {
                try
                {
                    std::string bytes;
                    if (reader::load_epub_image(publication_, book_.illustrations[block.illustration].path, bytes, cached.error))
                        cached.texture.reset(decode_thumbnail(bytes, block.image_width, block.image_height, cached.error));
                }
                catch (const std::exception &)
                {
                    cached.error = "Not enough memory for this illustration.";
                }
            }
            inline_images_.push_back(std::move(cached));
        }
    }
    void App::draw_inline_image(const reader::LayoutBlock &block, int y, int shift) const
    {
        const auto cached = std::find_if(inline_images_.begin(), inline_images_.end(), [&](const InlineTexture &item)
                                         { return item.illustration == block.illustration; });
        if (cached != inline_images_.end() && cached->texture)
        {
            auto *texture = cached->texture.get();
            const auto width = vita2d_texture_get_width(texture), height = vita2d_texture_get_height(texture);
            const auto scale = std::min(static_cast<float>(block.image_width) / width,
                                        static_cast<float>(block.image_height) / height);
            vita2d_draw_texture_scale(texture, 480 + shift - width * scale / 2,
                                      y + (block.height - height * scale) / 2, scale, scale);
        }
        else
        {
            vita2d_draw_rectangle(reading_left() + shift, y + 2, reading_width(), block.height - 4, palette().panel);
            text(60 + shift, y + 24, palette().text, 0.75f, book_.illustrations[block.illustration].label, 840);
            text(60 + shift, y + 47, palette().muted, 0.65f,
                 cached == inline_images_.end() || cached->error.empty() ? "Illustration unavailable" : cached->error, 840);
        }
    }
    void App::release_image()
    {
        if (image_)
        {
            vita2d_wait_rendering_done();
            vita2d_free_texture(image_);
            image_ = nullptr;
        }
        cover_key_.clear();
    }
    float App::fit_scale(float width, float height) const
    {
        if (!image_)
            return 1;
        return std::min(width / vita2d_texture_get_width(image_), height / vita2d_texture_get_height(image_));
    }
    void App::clamp_pan()
    {
        if (!image_)
            return;
        const auto area = image_area();
        const auto scale = fit_scale(area.width, area.height) * zoom_;
        const auto limit_x = std::max(0.0f, (vita2d_texture_get_width(image_) * scale - area.width) / 2);
        const auto limit_y = std::max(0.0f, (vita2d_texture_get_height(image_) * scale - area.height) / 2);
        pan_x_ = std::max(-limit_x, std::min(limit_x, pan_x_));
        pan_y_ = std::max(-limit_y, std::min(limit_y, pan_y_));
    }
    void App::show_illustration(std::size_t index, Screen return_to)
    {
        if (index >= book_.illustrations.size())
            return;
        message_ = "Opening illustration...";
        draw_loading();
        try
        {
            std::string bytes, error;
            if (!reader::load_epub_image(publication_, book_.illustrations[index].path, bytes, error))
            {
                message_ = error;
                return;
            }
            auto *candidate = decode_texture(bytes, error);
            if (!candidate)
            {
                message_ = error;
                return;
            }
            release_image();
            image_ = candidate;
            illustration_selected_ = index;
            zoom_ = 1;
            pan_x_ = pan_y_ = 0;
            inspecting_ = return_to == Screen::Reader;
            image_return_ = return_to;
            screen_ = inspecting_ ? Screen::Reader : Screen::Image;
            message_.clear();
            if (inspecting_)
            {
                cancel_reader_drag();
                page_turn_until_ = scroll_until_ = bars_until_ = 0;
                inspection_hint_until_ = sceKernelGetProcessTimeWide() + 4000000;
            }
        }
        catch (const std::exception &)
        {
            message_ = "Not enough memory for this illustration.";
        }
    }
    reader::FontRole App::reading_font() const
    {
        if (settings_.reading_font == reader::reading_font_custom && !fonts_.active_custom_font().empty())
            return reader::FontRole::Custom;
        return settings_.reading_font == 0 ? reader::FontRole::Serif : settings_.reading_font == 1 ? reader::FontRole::Sans
                                                                                                   : reader::FontRole::System;
    }
    reader::LayoutOptions App::layout_options() const
    {
        reader::LayoutOptions opts;
        opts.justify = settings_.text_align == 1;
        opts.first_line_indent = settings_.paragraph_indent == 1
                                     ? static_cast<int>(std::lround(reading_pixels() * 1.2f))
                                     : settings_.paragraph_indent == 2
                                           ? static_cast<int>(std::lround(reading_pixels() * 2.0f))
                                           : 0;
        opts.paragraph_spacing = settings_.paragraph_spacing;
        return opts;
    }
    void App::open_local_contents()
    {
        if (order_.empty())
            return;
        const auto &item = entries_[order_[selected_]];
        ReaderTask task;
        task.kind = ReaderTaskKind::OpenContents;
        task.path = item.path;
        task.filename = item.filename;
        task.progress_path = reader::progress_path(progress_directory, item.filename);
        task.entry_index = order_[selected_];
        start_reader_task(std::move(task));
    }
    void App::open()
    {
        open_with_bookmark({}, false);
    }
    void App::open_with_bookmark(const reader::BookmarkPosition &mark, bool has_mark)
    {
        speech_.stop();
        if (order_.empty())
            return;
        const auto entry_index = order_[selected_];
        if (entries_[entry_index].directory)
        {
            const auto folder = entries_[entry_index].filename;
            browse_folder(folder);
            return;
        }
        if (importing_)
        {
            const auto &item = entries_[entry_index];
            if (!relink_filename_.empty())
            {
                locate_book(item);
                return;
            }
            if (!import_marks_.erase(item.filename))
                import_marks_.emplace(item.filename, item);
            browser_error_.clear();
            return;
        }
        if (reader::is_online_book(entries_[entry_index].path))
        {
            if (reader::online::load_novel(entries_[entry_index].path, online_novel_, message_))
            {
                description_row_ = 0;
                online_manifest_ = entries_[entry_index].path;
                online_source_ = online_novel_.source;
                online_from_library_ = true;
                refresh_online_summary();
                online_selected_ = online_saved_chapter_;
                screen_ = Screen::Novel;
                release_image();
                if (has_mark)
                {
                    pending_bookmark_ = true;
                    pending_bookmark_position_ = mark;
                    online_read_in_place_ = false;
                    begin_online_read(mark.chapter);
                }
            }
            return;
        }
        ReaderTask task;
        task.kind = ReaderTaskKind::OpenBook;
        task.path = entries_[entry_index].path;
        task.filename = entries_[entry_index].filename;
        task.progress_path = reader::progress_path(progress_directory, entries_[entry_index].filename);
        task.entry_index = entry_index;
        if (has_mark)
        {
            task.has_target_bookmark = true;
            task.target_chapter = mark.chapter;
            task.target_offset = mark.offset;
        }
        task.width = reading_width();
        task.page_height = reading_area().height;
        task.line_height = line_height();
        task.options = layout_options();
        task.font_spec = fonts_.measure_spec(reading_font(), reading_pixels());
        task.perf_load = reader::perf::ReaderLoad(reader::is_epub_book(task.path), reader::perf::LoadKind::Book, input_started_);
        start_reader_task(std::move(task));
    }
    bool App::move_to_position(std::size_t chapter, std::size_t offset)
    {
        if (chapter != chapter_ || lines_.empty())
            return change_chapter(chapter, offset);
        speech_.stop();
        speech_deadline_ = 0;
        top_ = reader::block_at_offset(lines_, offset);
        message_.clear();
        return true;
    }
    bool App::open_document_target(const reader::DocumentTarget &target)
    {
        const auto &chapters = publication_.chapters;
        const auto found = std::find_if(chapters.begin(), chapters.end(), [&](const reader::Chapter &chapter)
                                        { return chapter.path == target.path; });
        if (found == chapters.end())
        {
            message_ = "This link points outside the readable chapters.";
            return false;
        }
        const auto index = static_cast<std::size_t>(found - chapters.begin());
        if (target.fragment.empty())
            return move_to_position(index, 0);
        if (index != chapter_ || lines_.empty())
            return change_chapter(index, 0, false, target.fragment);
        const auto anchor = book_.anchors.find(target.fragment);
        if (anchor == book_.anchors.end())
        {
            message_ = "This section is missing from the chapter.";
            return false;
        }
        return move_to_position(index, anchor->second);
    }
    std::vector<std::size_t> App::page_links() const
    {
        std::vector<std::size_t> links;
        if (lines_.empty() || book_.links.empty())
            return links;
        const auto end = visible_end();
        const auto begin_offset = lines_[top_].offset;
        const auto end_offset = end < lines_.size() ? lines_[end].offset : book_.text.size();
        for (std::size_t i = 0; i < book_.links.size(); ++i)
            if (book_.links[i].end > begin_offset && book_.links[i].begin < end_offset)
                links.push_back(i);
        return links;
    }
    void App::show_page_links(std::size_t first)
    {
        const auto links = page_links();
        menu_title_ = "Links on this page";
        menu_.clear();
        constexpr std::size_t per_page = 5;
        for (auto i = first; i < links.size() && i < first + per_page; ++i)
        {
            const auto &link = book_.links[links[i]];
            auto end = std::min(link.end, link.begin + 192);
            while (end < book_.text.size() && (static_cast<unsigned char>(book_.text[end]) & 0xc0) == 0x80)
                --end;
            menu_.push_back({book_.text.substr(link.begin, end - link.begin), 0, Command::FollowLink, true, links[i]});
        }
        if (first)
            menu_.push_back({"Previous links", 0, Command::PageLinks, true, first - per_page});
        if (first + per_page < links.size())
            menu_.push_back({"More links", 0, Command::PageLinks, true, first + per_page});
        menu_selected_ = 0;
        focus_memory_.erase(100);
        ++folder_revision_;
    }
    void App::start_narration()
    {
        speech_offset_ = lines_[top_].offset;
        speech_seen_ = reader::speech::State::Speaking;
        speech_.start(book_, speech_offset_, settings_.speech_rate);
    }
    bool App::change_chapter(std::size_t index, std::size_t offset, bool at_end, const std::string &fragment, bool allow_fetch,
                        const reader::perf::ReaderLoad *book_load)
    {
        auto loading = book_load ? *book_load : reader::perf::ReaderLoad(publication_.epub, lines_.empty() ? reader::perf::LoadKind::Book : reader::perf::LoadKind::Chapter, input_started_);
        speech_.stop();
        speech_deadline_ = 0;
        if (publication_.online && index < online_novel_.chapters.size() && !reader::online::cached(online_manifest_, online_novel_.chapters[index].url))
        {
            if (!allow_fetch)
            {
                message_ = "The next chapter is unavailable offline.";
                return false;
            }
            pending_offset_ = offset;
            pending_end_ = at_end;
            online_read_in_place_ = true;
            begin_online_read(index);
            return false;
        }
        message_ = "Opening chapter...";
        if (!book_load || !publication_.epub)
            draw_loading();
        try
        {
            reader::Book candidate;
            std::string error;
            if (!reader::load_chapter(publication_, index, candidate, error, true))
            {
                message_ = error;
                return false;
            }
            if (!fragment.empty())
            {
                const auto anchor = candidate.anchors.find(fragment);
                if (anchor == candidate.anchors.end())
                {
                    message_ = "This section is missing from the chapter.";
                    return false;
                }
                offset = anchor->second;
            }
            auto layout = reader::layout_book(candidate, reading_width(), reading_area().height, line_height(),
                                              fonts_.line_measure(reading_font(), reading_pixels()), loading.layout_work(), layout_options());
            const auto position = at_end ? layout.pages.back() : reader::block_at_offset(layout.blocks, offset);
            if (publication_.chapters[index].title == "Chapter " + std::to_string(index + 1))
                publication_.chapters[index].title = candidate.title;
            inline_images_.clear();
            book_ = std::move(candidate);
            lines_ = std::move(layout.blocks);
            pages_ = std::move(layout.pages);
            page_units_ = reader::page_reading_units(book_.text, lines_, pages_);
            top_ = position;
            chapter_ = index;
            message_.clear();
            pending_reader_load_ = loading;
            return true;
        }
        catch (const std::exception &)
        {
            message_ = "Chapter layout is too large for this version.";
            return false;
        }
    }
    void App::start_chapter_load(std::size_t index, std::size_t offset, bool at_end, const std::string &fragment,
                                 bool allow_fetch, ReaderTask *overrides)
    {
        const reader::Publication &pub = (overrides && overrides->online_open) ? overrides->publication : publication_;
        if (pub.online && index < online_novel_.chapters.size() && !reader::online::cached(online_manifest_, online_novel_.chapters[index].url))
        {
            if (!allow_fetch)
            {
                message_ = "The next chapter is unavailable offline.";
                return;
            }
            pending_offset_ = offset;
            pending_end_ = at_end;
            online_read_in_place_ = true;
            begin_online_read(index);
            return;
        }
        ReaderTask task = overrides ? std::move(*overrides) : ReaderTask{};
        task.kind = ReaderTaskKind::ChangeChapter;
        if (!task.online_open)
            task.publication = publication_;
        task.chapter_index = index;
        task.offset = offset;
        task.at_end = at_end;
        task.fragment = fragment;
        task.width = reading_width();
        task.page_height = reading_area().height;
        task.line_height = line_height();
        task.options = layout_options();
        task.font_spec = fonts_.measure_spec(reading_font(), reading_pixels());
        task.perf_load = reader::perf::ReaderLoad(task.publication.epub,
                                                  lines_.empty() ? reader::perf::LoadKind::Book : reader::perf::LoadKind::Chapter,
                                                  input_started_);
        start_reader_task(std::move(task));
    }
    void App::start_reflow(std::size_t offset, bool settings_apply, bool toggle_immersive)
    {
        if (lines_.empty())
            return;
        ReaderTask task;
        task.kind = ReaderTaskKind::Reflow;
        task.reflow_book = &book_;
        task.offset = offset;
        task.width = reading_width();
        task.page_height = reading_area().height;
        task.line_height = line_height();
        task.options = layout_options();
        task.font_spec = fonts_.measure_spec(reading_font(), reading_pixels());
        task.settings_apply = settings_apply;
        task.toggle_immersive = toggle_immersive;
        start_reader_task(std::move(task));
    }
    void App::start_reader_task(ReaderTask task)
    {
        if (!task.from_tts_auto)
        {
            speech_.stop();
            speech_deadline_ = 0;
        }
        else
        {
            speech_.stop();
        }
        reader_task_kind_ = task.kind;
        reader_busy_ = true;
        reader_cancel_requested_ = false;
        reader_load_started_ = sceKernelGetProcessTimeWide();
        redraw_ = true;
        reader_loader_.start(std::move(task));
    }
    void App::cancel_reader_load()
    {
        reader_loader_.cancel_and_wait();
        reader_busy_ = false;
        reader_cancel_requested_ = false;
    }
    void App::tick_reader_load()
    {
        auto result = reader_loader_.poll();
        if (!result)
            return;
        reader_busy_ = false;
        reader_cancel_requested_ = false;
        redraw_ = true;
        commit_reader_result(*result);
    }
    void App::commit_reader_result(ReaderResult &result)
    {
        const auto &t = result.task;
        if (result.canceled)
        {
            if (t.settings_apply)
            {
                cancel_settings();
                notify("Layout update canceled.");
            }
            else if (t.toggle_immersive)
            {
                immersive_ = !immersive_;
                settings_.immersive = immersive_ ? 1 : 0;
                notify("View change canceled.");
            }
            pending_reader_load_ = {};
            return;
        }
        if (!result.ok)
        {
            if (t.settings_apply)
            {
                cancel_settings();
                message_ = result.error;
            }
            else if (t.toggle_immersive)
            {
                immersive_ = !immersive_;
                settings_.immersive = immersive_ ? 1 : 0;
                message_ = "Could not change reading view. Previous view kept.";
            }
            else
            {
                pending_reader_load_ = {};
                message_ = result.error;
            }
            return;
        }

        if (t.kind == ReaderTaskKind::OpenContents)
        {
            clear_reading();
            publication_ = std::move(result.publication);
            active_filename_ = t.filename;
            progress_ = std::move(result.progress);
            chapter_ = result.resolved_chapter;
            contents_selected_ = chapter_;
            contents_sections_ = false;
            contents_from_details_ = true;
            screen_ = Screen::Contents;
            message_.clear();
            ++folder_revision_;
            focus_memory_.erase(static_cast<int>(Screen::Contents));
            return;
        }

        if (t.kind == ReaderTaskKind::OpenBook)
        {
            inline_images_.clear();
            publication_ = std::move(result.publication);
            progress_ = std::move(result.progress);
            book_ = std::move(result.book);
            lines_ = std::move(result.layout.blocks);
            pages_ = std::move(result.layout.pages);
            page_units_ = std::move(result.page_units);
            chapter_ = result.resolved_chapter;
            top_ = result.resolved_top;
            if (chapter_ < publication_.chapters.size() &&
                publication_.chapters[chapter_].title == "Chapter " + std::to_string(chapter_ + 1))
                publication_.chapters[chapter_].title = book_.title;
            clear_reader_navigation();
            active_filename_ = t.filename;
            if (t.entry_index < entries_.size() && entries_[t.entry_index].filename == t.filename)
            {
                if (entries_[t.entry_index].title != publication_.title)
                    library_order_dirty_ = true;
                entries_[t.entry_index].title = publication_.title;
            }
            message_.clear();
            release_image();
            screen_ = Screen::Reader;
            pending_reader_load_ = t.perf_load;
            reading_last_activity_ = sceKernelGetProcessTimeWide();
            save();
            return;
        }

        if (t.kind == ReaderTaskKind::ChangeChapter)
        {
            if (t.online_open)
            {
                publication_ = std::move(result.task.publication);
                progress_ = std::move(result.task.online_progress);
                clear_reader_navigation();
                active_filename_ = t.online_identity;
                online_selected_ = result.resolved_chapter;
                release_image();
                pending_bookmark_ = false;
            }
            if (result.resolved_chapter < publication_.chapters.size() &&
                publication_.chapters[result.resolved_chapter].title == "Chapter " + std::to_string(result.resolved_chapter + 1))
                publication_.chapters[result.resolved_chapter].title = result.book.title;
            inline_images_.clear();
            book_ = std::move(result.book);
            lines_ = std::move(result.layout.blocks);
            pages_ = std::move(result.layout.pages);
            page_units_ = std::move(result.page_units);
            chapter_ = result.resolved_chapter;
            top_ = result.resolved_top;
            message_.clear();
            pending_reader_load_ = t.perf_load;
            reading_last_activity_ = sceKernelGetProcessTimeWide();
            if (t.from_contents)
            {
                contents_from_details_ = false;
                screen_ = Screen::Reader;
            }
            if (t.online_open || t.online_in_place)
            {
                screen_ = Screen::Reader;
                online_saved_chapter_ = chapter_;
            }
            if (t.from_quick_hud)
            {
                if (t.quick_hud_undo)
                {
                    if (!lines_.empty())
                        top_ = std::min(t.quick_hud_restore_top, lines_.size() - 1);
                    quick_hud_scrubbed_ = false;
                    notify("Returned to previous position.");
                }
                else
                {
                    quick_hud_scrubbed_ = true;
                }
            }
            if (t.from_link_follow)
            {
                if (link_returns_.size() >= 16)
                    link_returns_.erase(link_returns_.begin());
                link_returns_.push_back(t.link_origin);
            }
            if (t.from_link_return && !link_returns_.empty())
                link_returns_.pop_back();
            if (t.open_illustrations)
            {
                illustration_selected_ = 0;
                for (std::size_t i = 0; i < book_.illustrations.size() && !lines_.empty(); ++i)
                    if (book_.illustrations[i].offset <= lines_[top_].offset)
                        illustration_selected_ = i;
                screen_ = Screen::Illustrations;
            }
            if (t.start_page_turn)
                start_page_turn(t.turn_forward);
            if (t.count_page_turn)
            {
                ++stats_.pages_turned;
                stats_dirty_ = true;
            }
            if (t.from_tts_auto)
                start_narration();
            save();
            return;
        }

        // Reflow
        lines_ = std::move(result.layout.blocks);
        pages_ = std::move(result.layout.pages);
        page_units_ = std::move(result.page_units);
        top_ = result.resolved_top;
        inline_images_.clear();
        if (t.settings_apply)
        {
            if (settings_.page_effect != static_cast<int>(reader::PageEffect::PageCurl))
            {
                vita2d_wait_rendering_done();
                turn_page_.reset();
            }
            save();
            const bool saved_ok = reader::save_settings(settings_path, settings_);
            previous_settings_ = settings_;
            screen_ = settings_return_;
            nav_active_ = nav_selected_ = settings_nav_return_;
            sidebar_focus_ = settings_sidebar_return_;
            if (!saved_ok)
                message_ = "Could not save settings. Check storage.";
            return;
        }
        if (t.toggle_immersive)
        {
            settings_.immersive = immersive_ ? 1 : 0;
            if (!reader::save_settings(settings_path, settings_))
                message_ = "Could not save reading view. Check storage.";
            ++folder_revision_;
            save();
            if (turn_page_ && !feedback_active())
                bars_until_ = sceKernelGetProcessTimeWide() + bars_duration;
        }
    }
    void App::draw_reader_spinner() const
    {
        if (!reader_busy_)
            return;
        const auto now = sceKernelGetProcessTimeWide();
        const auto elapsed = now >= reader_load_started_ ? now - reader_load_started_ : 0;
        if (elapsed < spinner_grace_us && !reader_cancel_requested_)
            return;
        const int top = has_sidebar() ? 0 : 44;
        vita2d_draw_rectangle(0, top, 960, reader::visual::hint_bar_top - top, 0x90000000u);
        const reader::ui::Rect box{300, 184, 360, 148};
        reader::visual::popup(box);
        const float phase = static_cast<float>(now % 900000) / 900000.0f;
        reader::visual::spinner(box.x + box.width / 2, box.y + 52, 22, phase, palette().accent);
        const std::string stage = reader_cancel_requested_ ? "Canceling..." : reader_loader_.stage();
        const std::string fitted = fit(stage, 0.88f, box.width - 32, reader::FontRole::Heading);
        const int stage_w = fonts_.width(reader::FontRole::Heading, 23, fitted);
        fonts_.draw(reader::FontRole::Heading, 23, box.x + (box.width - stage_w) / 2, box.y + 104, palette().text, fitted);
        if (!reader_cancel_requested_)
        {
            const std::string hint = std::string(circle_confirm() ? "Cross" : "Circle") + " to cancel";
            const int hint_w = fonts_.width(reader::FontRole::Interface, 18, hint);
            fonts_.draw(reader::FontRole::Interface, 18, box.x + (box.width - hint_w) / 2, box.y + 130, palette().muted, hint);
        }
    }
    void App::reflow(std::size_t offset)
    {
        auto layout = reader::layout_book(book_, reading_width(), reading_area().height, line_height(),
                                          fonts_.line_measure(reading_font(), reading_pixels()), nullptr, layout_options());
        lines_ = std::move(layout.blocks);
        pages_ = std::move(layout.pages);
        page_units_ = reader::page_reading_units(book_.text, lines_, pages_);
        top_ = reader::block_at_offset(lines_, offset);
        inline_images_.clear();
    }
    bool App::save()
    {
        if (reader_busy_)
            return true;
        flush_stats();
        if (active_filename_.empty() || lines_.empty())
            return true;
        progress_.offset = lines_[top_].offset;
        progress_.chapter = chapter_;
        if (publication_.online)
        {
            progress_.chapter_id = publication_.chapters[chapter_].path;
            if (progress_.has_bookmark)
                progress_.bookmark_id = publication_.chapters[progress_.bookmark_chapter].path;
            for (auto &mark : progress_.other_bookmarks)
                mark.chapter_id = publication_.chapters[mark.chapter].path;
        }
        progress_.percent = reader::reading_percent(chapter_, publication_.chapters.size(),
                                                    progress_.offset, book_.text.size(), visible_end() >= lines_.size());
        const auto now = std::time(nullptr);
        if (now > 0)
            progress_.last_read = std::max(progress_.last_read, static_cast<std::uint64_t>(now));
        // Progress files store seconds. Make the active book strictly newer than
        // the other books even when two are opened in one second or the clock
        // moves backward, so Home and Recent sorting agree after a restart.
        for (const auto &item : entries_)
            if (!item.directory && item.error.empty() && item.filename != active_filename_ &&
                item.progress.last_read >= progress_.last_read && item.progress.last_read < UINT64_C(32503680000))
                progress_.last_read = item.progress.last_read + 1;
        if (!progress_.last_read)
            progress_.last_read = 1;
        const auto same = [](const reader::Progress &a, const reader::Progress &b)
        {
            return std::tie(a.offset, a.has_bookmark, a.bookmark, a.chapter, a.bookmark_chapter, a.percent, a.last_read, a.chapter_id, a.bookmark_id, a.other_bookmarks) ==
                   std::tie(b.offset, b.has_bookmark, b.bookmark, b.chapter, b.bookmark_chapter, b.percent, b.last_read, b.chapter_id, b.bookmark_id, b.other_bookmarks);
        };
        if ((persisted_filename_ != active_filename_ || !same(progress_, persisted_progress_)) &&
            !reader::save_progress(reader::progress_path(progress_directory, active_filename_), progress_))
        {
            message_ = "Could not save progress. Check free space.";
            return false;
        }
        if (publication_.online && publication_.path == online_manifest_)
        {
            online_detail_item_.progress = progress_;
            online_started_ = reader::reading_started(progress_);
            online_saved_chapter_ = chapter_;
        }
        {
            persisted_filename_ = active_filename_;
            persisted_progress_ = progress_;
            for (auto &item : entries_)
                if (item.filename == active_filename_)
                {
                    if (item.cover_path != publication_.cover_path)
                        invalidate_book_assets(item);
                    if (item.progress.bookmark_count() != progress_.bookmark_count() ||
                        (progress_.has_bookmark && !(item.progress.bookmark_at(0) == progress_.bookmark_at(0))) ||
                        item.progress.other_bookmarks != progress_.other_bookmarks)
                        bookmarks_dirty_ = true;
                    if (item.title != publication_.title ||
                        (sort_ == reader::LibrarySort::Recent && item.progress.last_read != progress_.last_read) ||
                        (sort_ == reader::LibrarySort::Progress && item.progress.percent != progress_.percent) ||
                        (filter_ != reader::LibraryFilter::All &&
                         (reader::reading_started(item.progress) != reader::reading_started(progress_) ||
                          (item.progress.percent == 100) != (progress_.percent == 100))))
                        library_order_dirty_ = true;
                    item.progress = progress_;
                    item.chapters = publication_.chapters.size();
                    item.title = publication_.title;
                    item.author = publication_.author;
                    item.cover_path = publication_.cover_path;
                    remember_bookmark(item);
                }
        }
        return true;
    }
    void App::capture_reader_frame()
    {
        if (!turn_page_)
            turn_page_.reset(vita2d_create_empty_texture_rendertarget(960, 544, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8));
        if (!turn_page_)
            return;
        vita2d_texture_set_filters(turn_page_.get(), SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
        draw_frame(turn_page_.get());
        vita2d_wait_rendering_done();
        fonts_.finish_frame();
    }
    void App::capture_turn_page(bool dragging)
    {
        if (reuse_turn_capture_ || settings_.page_effect == static_cast<int>(reader::PageEffect::None) ||
            (!dragging && settings_.page_effect != static_cast<int>(reader::PageEffect::PageCurl)))
            return;
        // Reuse one outgoing-page snapshot. Capture before changing the chapter
        // so styled text and illustrations curl together, including at boundaries.
        capture_reader_frame(); // Include the margins, title, progress, and footer.
    }
    void App::start_page_turn(bool forward)
    {
        if (settings_.page_effect == static_cast<int>(reader::PageEffect::None))
            return;
        page_turn_forward_ = forward;
        page_turn_from_ = 1;
        page_turn_to_ = 0;
        curl_touch_y_ = 0.85f;
        page_turn_span_ = turn_duration();
        page_turn_until_ = sceKernelGetProcessTimeWide() + page_turn_span_;
        redraw_ = true;
    }
    std::uint64_t App::turn_duration() const
    {
        return settings_.page_effect == static_cast<int>(reader::PageEffect::PageCurl) && turn_page_ ? 650000 : page_turn_duration;
    }
    float App::page_turn_remaining() const
    {
        if (drag_axis_ == 1 && settings_.page_effect != static_cast<int>(reader::PageEffect::None))
            return 1 - drag_progress_;
        if (!page_turn_until_ || !menu_.empty() || feedback_active())
            return 0;
        return page_turn_to_ + (page_turn_from_ - page_turn_to_) * animation_remaining(page_turn_until_, page_turn_span_);
    }
    void App::draw_page_curl(float remaining) const
    {
        reader::curl::Mesh mesh;
        reader::curl::build(mesh, 1 - remaining, page_turn_forward_, curl_touch_y_);
        const auto f = mesh.front_count, b = mesh.back_count;
        constexpr std::size_t shadow_layers = 6;
        const auto bytes = (f + b) * sizeof(vita2d_texture_vertex) + (f + (1 + shadow_layers) * b) * sizeof(vita2d_color_vertex);
        auto *memory = mesh.complete ? static_cast<unsigned char *>(vita2d_pool_memalign(bytes, 8)) : nullptr;
        if (!memory)
        {
            // A bounded fade is preferable to retrying allocations or submitting
            // thousands of tiny draws if the shared frame pool is exhausted.
            const auto alpha = static_cast<unsigned>(255 * remaining);
            vita2d_draw_texture_tint(turn_page_.get(), 0, 0, (alpha << 24) | 0x00ffffffu);
            return;
        }
        auto *front = reinterpret_cast<vita2d_texture_vertex *>(memory);
        auto *back = front + f;
        auto *front_shade = reinterpret_cast<vita2d_color_vertex *>(back + b);
        auto *back_paper = front_shade + f;
        auto *shadows = back_paper + b;
        const auto &paper = palettes[settings_.theme];
        for (std::size_t i = 0; i < f; ++i)
        {
            const auto &v = mesh.front[i];
            front[i] = {v.x, v.y, 0.5f, v.u, v.v};
            front_shade[i] = {v.x, v.y, 0.5f, static_cast<unsigned>((1 - v.normal) * 34) << 24};
        }
        for (std::size_t i = 0; i < b; ++i)
        {
            const auto &v = mesh.back[i];
            back[i] = {v.x, v.y, 0.5f, v.u, v.v};
            // Preserve the theme-colored reverse side and faint mirrored print
            // of the original curl, with an opaque sheet underneath the print.
            const auto base = reader::visual::mix(paper.background, paper.panel, 0.15f);
            const auto shade = reader::visual::mix(base, rgb(0, 0, 0), 0.30f * (1 + v.normal));
            back_paper[i] = {v.x, v.y, 0.5f, shade};
            for (std::size_t layer = 0; layer < shadow_layers; ++layer)
            {
                const float spread = float(layer + 1) / shadow_layers;
                const float offset = (4 + v.height * 0.30f) * spread;
                const auto alpha = static_cast<unsigned>(8 * std::min(1.f, v.height / 16));
                shadows[layer * b + i] = {v.x + (page_turn_forward_ ? offset : -offset), v.y + offset * 0.5f, 0.5f, alpha << 24};
            }
        }
        vita2d_enable_clipping();
        vita2d_set_clip_rectangle(0, 0, 960, 544);
        // Five submissions, independent of page length, font size, or images.
        if (f)
        {
            vita2d_draw_array_textured(turn_page_.get(), SCE_GXM_PRIMITIVE_TRIANGLES, front, f, 0xffffffffu);
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, front_shade, f);
        }
        if (b)
        {
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, shadows, shadow_layers * b);
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, back_paper, b);
            vita2d_draw_array_textured(turn_page_.get(), SCE_GXM_PRIMITIVE_TRIANGLES, back, b, 0x38ffffffu);
        }
        vita2d_disable_clipping();
    }
    void App::draw_reader() const
    {
        if (inspecting_)
        {
            draw_image();
            return;
        }
        const auto end = visible_end();
        const int percent = reader::reading_percent(chapter_, publication_.chapters.size(), lines_[top_].offset, book_.text.size(), end == lines_.size());
        const auto area = reading_area();
        const auto window = reading_window();
        int y = window.y;
        // A short eased slide and paper-colored fade needs no extra framebuffer
        // or duplicate chapter/image textures on the Vita.
        const float remaining = page_turn_remaining();
        const bool curl = settings_.page_effect == static_cast<int>(reader::PageEffect::PageCurl) && turn_page_;
        const bool drag_slide = (drag_axis_ == 1 || page_drag_settle_) && settings_.page_effect == static_cast<int>(reader::PageEffect::SlideAndFade) && turn_page_;
        const float eased = curl ? 0 : remaining * remaining * remaining;
        const int shift = static_cast<int>((page_turn_forward_ ? 1 : -1) * (drag_slide ? reading_width() * remaining : 64 * eased));
        vita2d_enable_clipping();
        vita2d_set_clip_rectangle(reading_left(), area.top, 960 - reading_left(), area.top + area.height);
        for (auto i = window.first; i < window.end; ++i)
        {
            if (lines_[i].illustration == reader::no_illustration)
                draw_line(lines_[i], y + line_height() - 8, shift);
            else
                draw_inline_image(lines_[i], y, shift);
            y += lines_[i].height;
        }
        if (drag_slide)
        {
            const float offset = (page_turn_forward_ ? -1 : 1) * reading_width() * (1 - remaining);
            vita2d_draw_texture_tint(turn_page_.get(), offset, 0, 0xffffffffu);
        }
        else if (remaining > 0 && !curl)
        {
            const auto paper = (palette().background & 0x00ffffffu) | (static_cast<unsigned>(112 * eased) << 24);
            vita2d_draw_rectangle(reading_left(), area.top, reading_width(), area.height, paper);
            for (int i = 0; i < 24; ++i)
            {
                const auto shade = static_cast<unsigned>((24 - i) * 2 * eased) << 24;
                vita2d_draw_rectangle(page_turn_forward_ ? reading_left() + i : 959 - reading_left() - i, area.top, 1, area.height, shade);
            }
        }
        vita2d_disable_clipping();
        if (immersive_)
            return;
        const int bar_y = 434;
        const unsigned border_col = (reader::visual::mix(palette().panel, palette().muted, 0.28f) & 0x00ffffffu) | 0xd8000000u;
        const unsigned scrim = (palette().panel & 0x00ffffffu) | 0xd8000000u;
        reader::visual::rounded(24, 424, 912, 62, border_col, 31);
        reader::visual::rounded(25, 425, 910, 60, scrim, 30);
        if (visible_illustration() != reader::no_illustration)
            text(54, 418, palette().muted, 0.6f, "Right stick up: inspect illustration", 852, reader::FontRole::Interface);
        reader::visual::progress(54, bar_y, 852, std::max(0, percent) / 100.f, 4);
        const auto speech_state = speech_.status().state;
        const std::string narration = speech_state == reader::speech::State::Speaking ? " · Speaking" : speech_state == reader::speech::State::Paused ? " · Paused"
                                                                                                                                                      : "";
        text(54, 468, palette().text, 0.76f, "Chapter " + std::to_string(chapter_ + 1) + " / " + std::to_string(publication_.chapters.size()) + narration, 500, reader::FontRole::Interface);
        const auto page_num = current_page_index() + 1;
        const auto eta = reader::format_reading_time(current_reading_estimate(), true);
        const std::string right_status = (eta.empty() ? std::string() : eta + " · ") +
                                         std::to_string(page_num) + " / " + std::to_string(std::max<std::size_t>(1, pages_.size()));
        const auto width = fonts_.width(reader::FontRole::Interface, 20, right_status);
        text(906 - width, 468, palette().text, 0.76f, right_status, 340, reader::FontRole::Interface);
        if (progress_.has_bookmark)
        {
            const auto &at = reader::visual::active_theme();
            reader::visual::bookmark_ribbon(910, 72, 24, 38, at.accent, at.accent);
        }
    }
    reader::FontStyle App::font_style_for(unsigned style)
    {
        const bool italic = (style & reader::Emphasis) != 0;
        const bool bold = (style & reader::Strong) != 0;
        if (bold && italic)
            return reader::FontStyle::BoldItalic;
        if (bold)
            return reader::FontStyle::Bold;
        if (italic)
            return reader::FontStyle::Italic;
        return reader::FontStyle::Regular;
    }
    void App::draw_styled_line(const reader::LayoutBlock &line, const std::vector<reader::StyleSpan> &styles,
                          int left_x, int max_width, int y, int shift,
                          unsigned text_color, unsigned heading_color) const
    {
        const auto role = reading_font();
        const unsigned pixels = reading_pixels();
        struct StyledRun
        {
            std::string text;
            unsigned color;
            reader::FontStyle fstyle;
        };
        std::vector<StyledRun> runs;
        std::size_t at = 0;
        auto span = std::lower_bound(styles.begin(), styles.end(), line.offset,
                                     [](const reader::StyleSpan &value, std::size_t offset)
                                     { return value.end <= offset; });
        while (at < line.text.size())
        {
            const auto absolute = line.offset + at;
            while (span != styles.end() && span->end <= absolute)
                ++span;
            unsigned style = reader::Plain;
            auto end = line.text.size();
            if (span != styles.end())
            {
                if (span->begin <= absolute)
                {
                    style = span->style;
                    end = std::min(end, span->end - line.offset);
                }
                else
                    end = std::min(end, span->begin - line.offset);
            }
            runs.push_back({line.text.substr(at, end - at),
                            (style & reader::Heading) ? heading_color : text_color,
                            font_style_for(style)});
            at = end;
        }
        int x = left_x + line.indent + shift;
        int space_count = 0;
        if (line.justify)
        {
            for (char c : line.text)
                if (c == ' ')
                    ++space_count;
        }
        int slack = 0;
        if (line.justify && space_count > 0)
        {
            int natural_width = 0;
            for (const auto &run : runs)
                natural_width += fonts_.width(role, pixels, run.text, run.fstyle);
            const int avail = std::max(1, max_width - line.indent);
            const int diff = avail - natural_width;
            if (diff > 0 && diff <= avail * 35 / 100)
                slack = diff;
        }
        if (slack > 0)
        {
            const int base_extra = slack / space_count;
            const int rem = slack % space_count;
            int space_idx = 0;
            for (const auto &run : runs)
            {
                std::size_t pos = 0;
                while (pos < run.text.size())
                {
                    if (run.text[pos] == ' ')
                    {
                        const int sw = fonts_.width(role, pixels, " ", run.fstyle);
                        x += sw + base_extra + (space_idx < rem ? 1 : 0);
                        ++space_idx;
                        ++pos;
                    }
                    else
                    {
                        const auto next_sp = run.text.find(' ', pos);
                        const auto seg_end = next_sp == std::string::npos ? run.text.size() : next_sp;
                        const auto word = run.text.substr(pos, seg_end - pos);
                        fonts_.draw(role, pixels, x, y, run.color, word, run.fstyle);
                        x += fonts_.width(role, pixels, word, run.fstyle);
                        pos = seg_end;
                    }
                }
            }
            return;
        }
        for (std::size_t i = 0; i < runs.size(); ++i)
        {
            const auto &run = runs[i];
            fonts_.draw(role, pixels, x, y, run.color, run.text, run.fstyle);
            if (i + 1 < runs.size())
                x += fonts_.width(role, pixels, run.text, run.fstyle);
        }
    }
    void App::draw_line(const reader::LayoutBlock &line, int y, int shift) const
    {
        draw_styled_line(line, book_.styles, reading_left(), reading_width(), y, shift,
                         palette().text, palette().accent);
    }
    void App::draw_contents() const
    {
        draw_chapters(false);
    }
    void App::draw_chapters(bool online) const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        const bool sections = !online && contents_sections_;
        const auto count = online ? online_novel_.chapters.size() : page_count();
        const auto selected = online ? online_selected_ : contents_selected_, current = online ? online_saved_chapter_ : chapter_;
        const bool network = online || publication_.online, started = online ? online_started_ : reader::reading_started(progress_);
        const auto &saved = online ? online_detail_item_.progress : progress_;
        const reader::LibraryItem *entry = online ? &online_detail_item_ : nullptr;
        if (!online)
            for (const auto &item : entries_)
                if (item.filename == active_filename_)
                {
                    entry = &item;
                    break;
                }
        if (!entry && publication_.online)
            entry = &online_detail_item_;
        const auto cover = reader::ui::details_cover();
        if (entry)
            draw_cover(*entry, cover.x, cover.y, cover.width, cover.height);
        else
        {
            reader::LibraryItem fallback;
            fallback.title = publication_.title;
            draw_cover(fallback, cover.x, cover.y, cover.width, cover.height);
        }
        if (saved.percent >= 0)
            progress(cover.x, cover.y + cover.height + 10, cover.width, std::max(0, saved.percent) / 100.f, 5);
        text(288, 96, t.text, 1.15f, sections ? "Sections" : "Chapters", 440, reader::FontRole::Heading);
        text(288, 122, t.muted, 0.8f, online ? online_novel_.title : publication_.title, 648);
        const auto first = selected / reader::ui::contents_page_size * reader::ui::contents_page_size;
        for (auto i = first; i < count && i < first + reader::ui::contents_page_size; ++i)
        {
            const auto row = reader::ui::contents_row(static_cast<int>(i - first));
            const int center = row.y + row.height / 2;
            const bool is_sel = i == selected;
            card(row.x, row.y, row.width, row.height, is_sel ? CardStyle::Elevated : CardStyle::Standard, is_sel, 8);
            if (sections)
            {
                const auto &section = publication_.contents[i];
                const int indent = 18 * std::min(5u, section.depth);
                text(row.x + 24 + indent, center + 8, t.text, 0.92f, section.title, row.width - 48 - indent,
                     is_sel ? reader::FontRole::Heading : reader::FontRole::Interface);
                continue;
            }
            const bool reading = started && i == current && saved.percent < 100;
            const bool read = started && (i < current || (i == current && saved.percent >= 100));
            const bool downloaded = !network || (i < offline_chapters_.size() && offline_chapters_[i]);
            const bool locked = network && i < online_novel_.chapters.size() && online_novel_.chapters[i].locked;
            if (reading)
            {
                rounded(row.x + 3, row.y + 10, 3, row.height - 20, t.accent, 1);
                icon(Icon::Play, row.x + 24, center, t.accent, 0.88f);
            }
            text(row.x + 44, center + 8, read ? t.muted : t.text, 0.92f,
                 online ? online_novel_.chapters[i].title : publication_.chapters[i].title, row.width - 148,
                 reading || is_sel ? reader::FontRole::Heading : reader::FontRole::Interface);
            if (reading)
            {
                const int rw = fonts_.width(reader::FontRole::Heading, 17, "Reading") + 24;
                const int rx = row.x + row.width - 18 - rw;
                pill(rx, center - 12, rw, 24, t.accent_soft, t.accent);
                fonts_.draw(reader::FontRole::Heading, 17, rx + 12, center + 6, t.text, "Reading");
            }
            else if (read)
            {
                const int dw = fonts_.width(reader::FontRole::Heading, 17, "Done") + 24;
                const int dx = row.x + row.width - 18 - dw;
                pill(dx, center - 12, dw, 24, mix(t.surface, t.success, 0.22f), t.success);
                fonts_.draw(reader::FontRole::Heading, 17, dx + 12, center + 6, t.success, "Done");
            }
            else
            {
                icon(downloaded ? Icon::Downloaded : locked ? Icon::Lock : Icon::Download,
                     row.x + row.width - 30, center, downloaded ? t.accent : locked ? t.warning : t.muted, 0.92f);
            }
        }
        text(288, 481, t.muted, 0.76f, std::to_string(count) + (sections ? " sections" : " chapters"), 400);
        text(746, 481, t.muted, 0.7f, "Page " + std::to_string(count ? selected / reader::ui::contents_page_size + 1 : 0) + " / " + std::to_string((count + reader::ui::contents_page_size - 1) / reader::ui::contents_page_size), 190);
        if (!count)
            text(310, 190, t.muted, 0.92f, "No chapters available.", 600);
    }
    void App::draw_illustrations() const
    {
        heading("Illustrations", publication_.chapters[chapter_].title);
        const auto first = reader::ui::page_first(illustration_selected_);
        for (auto i = first; i < book_.illustrations.size() && i < first + list_page; ++i)
        {
            const int y = reader::ui::library_top + static_cast<int>(i - first) * reader::ui::library_pitch;
            list_row(y, std::to_string(i + 1) + ". " + book_.illustrations[i].label, "View and zoom", i == illustration_selected_);
        }
        if (book_.illustrations.empty())
            text(40, 188, palette().muted, 1.0f, "This chapter has no illustrations.", 800);
        draw_pager(illustration_selected_, book_.illustrations.size());
    }
    void App::draw_image() const
    {
        if (!inspecting_)
            heading(book_.illustrations[illustration_selected_].label, std::to_string(illustration_selected_ + 1) + " / " + std::to_string(book_.illustrations.size()) + " images  /  " + std::to_string(static_cast<int>(zoom_ * 100)) + "% zoom");
        if (image_)
        {
            const auto area = image_area();
            const auto scale = fit_scale(area.width, area.height) * zoom_;
            vita2d_enable_clipping();
            vita2d_set_clip_rectangle(area.x, area.y, area.x + area.width, area.y + area.height);
            vita2d_draw_texture_scale(image_, 480 - vita2d_texture_get_width(image_) * scale / 2 + pan_x_, area.y + area.height / 2 - vita2d_texture_get_height(image_) * scale / 2 + pan_y_, scale, scale);
            vita2d_disable_clipping();
        }
        if (inspecting_ && sceKernelGetProcessTimeWide() < inspection_hint_until_)
        {
            vita2d_draw_rectangle(0, 506, 960, 38, 0xc0000000u);
            text(24, 532, 0xffffffffu, 0.65f, "Left stick: pan   Right stick: zoom   Triangle: fit   D-pad / L / R: continue", 912);
        }
    }
    std::size_t App::current_page_index() const
    {
        if (pages_.empty())
            return 0;
        const auto pos = std::upper_bound(pages_.begin(), pages_.end(), top_);
        return pos == pages_.begin() ? 0 : static_cast<std::size_t>(pos - pages_.begin() - 1);
    }
    reader::ReadingEstimate App::current_reading_estimate() const
    {
        const bool final_page = lines_.empty() || visible_end() >= lines_.size();
        const int wpm = speech_.status().state == reader::speech::State::Speaking ? settings_.speech_rate
                                                                                  : reader::default_reading_wpm;
        return reader::reading_estimate(page_units_, current_page_index(), final_page, wpm);
    }
    void App::open_quick_hud(int initial_row)
    {
        if (screen_ != Screen::Reader || lines_.empty())
            return;
        cancel_reader_drag();
        page_turn_until_ = 0;
        page_drag_settle_ = false;
        bars_until_ = 0;
        scroll_until_ = 0;
        quick_hud_open_ = true;
        quick_hud_row_ = std::max(0, std::min(reader::ui::QuickHud::row_count - 1, initial_row));
        quick_hud_action_ = 0;
        quick_hud_drag_row_ = -1;
        quick_hud_settings_dirty_ = false;
        quick_hud_scrubbed_ = false;
        quick_hud_origin_chapter_ = chapter_;
        quick_hud_origin_top_ = top_;
        redraw_ = true;
    }
    void App::flush_quick_hud_settings()
    {
        if (!quick_hud_settings_dirty_)
            return;
        quick_hud_settings_dirty_ = false;
        previous_settings_.night_dimmer = settings_.night_dimmer;
        previous_settings_.blue_light_warmth = settings_.blue_light_warmth;
        if (!reader::save_settings(settings_path, settings_))
            notify("Could not save display settings. Check storage.");
    }
    void App::close_quick_hud(bool commit)
    {
        if (!quick_hud_open_)
            return;
        quick_hud_open_ = false;
        quick_hud_drag_row_ = -1;
        if (commit)
        {
            flush_quick_hud_settings();
            if (quick_hud_scrubbed_)
                save();
        }
        quick_hud_scrubbed_ = false;
        redraw_ = true;
    }
    void App::scrub_to_page(std::size_t target_page)
    {
        if (pages_.empty())
            return;
        const std::size_t clamped = std::min(target_page, pages_.size() - 1);
        if (top_ != pages_[clamped])
        {
            top_ = pages_[clamped];
            quick_hud_scrubbed_ = true;
            redraw_ = true;
        }
    }
    void App::activate_quick_hud_action(int index)
    {
        if (index == 0)
        {
            const auto state = speech_.status().state;
            if (state == reader::speech::State::Speaking)
                speech_.pause(true);
            else if (state == reader::speech::State::Paused)
                speech_.pause(false);
            else if (!lines_.empty())
                start_narration();
            redraw_ = true;
        }
        else if (index == 1)
        {
            toggle_immersive();
            redraw_ = true;
        }
        else if (index == 2)
        {
            close_quick_hud(true);
            perform({"Reader Settings", 0, Command::Appearance});
        }
    }
    bool App::input_quick_hud(unsigned pressed)
    {
        if (!pressed)
            return true;
        if (pressed & (SCE_CTRL_TRIANGLE | SCE_CTRL_CIRCLE))
        {
            close_quick_hud(true);
            return true;
        }
        if (pressed & SCE_CTRL_START)
        {
            close_quick_hud(true);
            show_more();
            return true;
        }
        if (pressed & SCE_CTRL_SELECT)
        {
            if (quick_hud_scrubbed_)
            {
                if (chapter_ != quick_hud_origin_chapter_)
                {
                    ReaderTask opts;
                    opts.from_quick_hud = true;
                    opts.quick_hud_undo = true;
                    opts.quick_hud_restore_top = quick_hud_origin_top_;
                    start_chapter_load(quick_hud_origin_chapter_, 0, false, {}, true, &opts);
                    return true;
                }
                if (!lines_.empty())
                    top_ = std::min(quick_hud_origin_top_, lines_.size() - 1);
                quick_hud_scrubbed_ = false;
                save();
                notify("Returned to previous position.");
                redraw_ = true;
            }
            return true;
        }
        if (pressed & SCE_CTRL_UP)
        {
            quick_hud_row_ = std::max(0, quick_hud_row_ - 1);
            return true;
        }
        if (pressed & SCE_CTRL_DOWN)
        {
            quick_hud_row_ = std::min(reader::ui::QuickHud::row_count - 1, quick_hud_row_ + 1);
            return true;
        }
        if (pressed & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER))
        {
            const bool forward = (pressed & SCE_CTRL_RTRIGGER) != 0;
            if (publication_.chapters.size() > 1)
            {
                if ((forward && chapter_ + 1 < publication_.chapters.size()) || (!forward && chapter_ > 0))
                {
                    ReaderTask opts;
                    opts.from_quick_hud = true;
                    start_chapter_load(forward ? chapter_ + 1 : chapter_ - 1, 0, false, {}, true, &opts);
                }
            }
            else if (!pages_.empty())
            {
                const std::size_t jump = std::max<std::size_t>(1, pages_.size() / 10);
                const std::size_t current = current_page_index();
                scrub_to_page(forward ? std::min(pages_.size() - 1, current + jump)
                                      : (current > jump ? current - jump : 0));
            }
            return true;
        }
        if (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))
        {
            const int delta = (pressed & SCE_CTRL_RIGHT) ? 1 : -1;
            if (quick_hud_row_ == 0 && !pages_.empty())
            {
                const std::size_t current = current_page_index();
                if (delta > 0 && current + 1 < pages_.size())
                    scrub_to_page(current + 1);
                else if (delta < 0 && current > 0)
                    scrub_to_page(current - 1);
            }
            else if (quick_hud_row_ == 1)
            {
                const int next = std::max(0, std::min(reader::night_dimmer_max, settings_.night_dimmer + delta));
                if (next != settings_.night_dimmer)
                {
                    settings_.night_dimmer = next;
                    quick_hud_settings_dirty_ = true;
                }
            }
            else if (quick_hud_row_ == 2)
            {
                const int next = std::max(0, std::min(reader::blue_light_warmth_max, settings_.blue_light_warmth + delta));
                if (next != settings_.blue_light_warmth)
                {
                    settings_.blue_light_warmth = next;
                    quick_hud_settings_dirty_ = true;
                }
            }
            else if (quick_hud_row_ == 3)
            {
                quick_hud_action_ = std::max(0, std::min(reader::ui::QuickHud::action_count - 1, quick_hud_action_ + delta));
            }
            return true;
        }
        if (pressed & SCE_CTRL_CROSS)
        {
            if (quick_hud_row_ == 0)
                close_quick_hud(true);
            else if (quick_hud_row_ == 1)
            {
                settings_.night_dimmer = (settings_.night_dimmer + 1) % (reader::night_dimmer_max + 1);
                quick_hud_settings_dirty_ = true;
            }
            else if (quick_hud_row_ == 2)
            {
                settings_.blue_light_warmth = (settings_.blue_light_warmth + 1) % (reader::blue_light_warmth_max + 1);
                quick_hud_settings_dirty_ = true;
            }
            else if (quick_hud_row_ == 3)
                activate_quick_hud_action(quick_hud_action_);
            return true;
        }
        return true;
    }
    bool App::gesture_quick_hud(const reader::controls::Gesture &gesture)
    {
        using reader::controls::GestureKind;
        using reader::ui::QuickHud;
        const int x = static_cast<int>(gesture.x), y = static_cast<int>(gesture.y);
        const int start_x = gesture.start_x < 0 ? x : static_cast<int>(gesture.start_x);
        const int start_y = gesture.start_y < 0 ? y : static_cast<int>(gesture.start_y);
        const auto apply_scrub_x = [&](int px)
        {
            if (pages_.size() <= 1)
                return;
            const auto track = QuickHud::scrub_track();
            const float frac = std::max(0.f, std::min(1.f, static_cast<float>(px - track.x) / track.width));
            scrub_to_page(static_cast<std::size_t>(std::lround(frac * (pages_.size() - 1))));
        };
        const auto apply_dimmer_x = [&](int px)
        {
            const auto track = QuickHud::dimmer_track();
            const float frac = std::max(0.f, std::min(1.f, static_cast<float>(px - track.x) / track.width));
            const int next = std::max(0, std::min(reader::night_dimmer_max, static_cast<int>(std::lround(frac * reader::night_dimmer_max))));
            if (next != settings_.night_dimmer)
            {
                settings_.night_dimmer = next;
                quick_hud_settings_dirty_ = true;
                redraw_ = true;
            }
        };
        if (gesture.kind == GestureKind::Drag)
        {
            if (quick_hud_drag_row_ < 0)
            {
                if (QuickHud::row(0).contains(start_x, start_y))
                {
                    quick_hud_drag_row_ = 0;
                    quick_hud_row_ = 0;
                }
                else if (QuickHud::row(1).contains(start_x, start_y))
                {
                    quick_hud_drag_row_ = 1;
                    quick_hud_row_ = 1;
                }
            }
            if (quick_hud_drag_row_ == 0)
                apply_scrub_x(x);
            else if (quick_hud_drag_row_ == 1)
                apply_dimmer_x(x);
            return true;
        }
        if (gesture.kind == GestureKind::Release)
        {
            quick_hud_drag_row_ = -1;
            return true;
        }
        if (gesture.kind != GestureKind::Tap)
            return true;
        redraw_ = true;
        // Allow tapping the Quick-HUD footer bar actions.
        const auto actions = toolbar();
        for (std::size_t i = 0; i < actions.size(); ++i)
        {
            const auto hit = footer_touch_rect(toolbar_rect(actions, i), actions[i]);
            if (hit.contains(x, y) && hit.contains(start_x, start_y) && actions[i].enabled)
            {
                if (actions[i].command == Command::More)
                {
                    close_quick_hud(true);
                    show_more();
                }
                else
                    input_quick_hud(actions[i].button);
                return true;
            }
        }
        if (!QuickHud::box().contains(x, y) && !QuickHud::box().contains(start_x, start_y))
        {
            close_quick_hud(true);
            return true;
        }
        if (QuickHud::row(0).contains(x, y) && QuickHud::row(0).contains(start_x, start_y))
        {
            quick_hud_row_ = 0;
            if (x >= QuickHud::scrub_track().x - 12)
                apply_scrub_x(x);
            return true;
        }
        if (QuickHud::row(1).contains(x, y) && QuickHud::row(1).contains(start_x, start_y))
        {
            quick_hud_row_ = 1;
            if (x >= QuickHud::dimmer_track().x - 12)
                apply_dimmer_x(x);
            return true;
        }
        if (QuickHud::row(2).contains(x, y) && QuickHud::row(2).contains(start_x, start_y))
        {
            quick_hud_row_ = 2;
            const auto sel = QuickHud::warmth_selector();
            const int delta = x < sel.x + sel.width / 2 ? -1 : 1;
            const int next = std::max(0, std::min(reader::blue_light_warmth_max, settings_.blue_light_warmth + delta));
            if (next != settings_.blue_light_warmth)
            {
                settings_.blue_light_warmth = next;
                quick_hud_settings_dirty_ = true;
            }
            return true;
        }
        for (int i = 0; i < QuickHud::action_count; ++i)
        {
            const auto pill = QuickHud::action_pill(i);
            if (pill.contains(x, y) && pill.contains(start_x, start_y))
            {
                quick_hud_row_ = 3;
                quick_hud_action_ = i;
                activate_quick_hud_action(i);
                return true;
            }
        }
        return true;
    }
    void App::draw_quick_hud() const
    {
        using namespace reader::visual;
        using reader::ui::QuickHud;
        const auto &t = active_theme();
        // Subtle dim scrim separates Quick-HUD cleanly from bright Paper/Sepia pages.
        vita2d_draw_rectangle(0, 0, 960, hint_bar_top, 0x66000000u);
        const auto box = QuickHud::box();
        popup(box);
        const std::size_t page_idx = current_page_index();
        const std::size_t total_pages = std::max<std::size_t>(1, pages_.size());
        const int pct = reader::reading_percent(chapter_, publication_.chapters.size(),
                                                lines_.empty() ? 0 : lines_[top_].offset,
                                                book_.text.size(), visible_end() >= lines_.size());
        const std::string header = publication_.chapters.size() > 1
                                       ? "Ch " + std::to_string(chapter_ + 1) + "/" + std::to_string(publication_.chapters.size()) +
                                             " · Page " + std::to_string(page_idx + 1) + "/" + std::to_string(total_pages) +
                                             " · " + std::to_string(std::max(0, pct)) + "%"
                                       : "Page " + std::to_string(page_idx + 1) + " / " + std::to_string(total_pages) +
                                             " · " + std::to_string(std::max(0, pct)) + "%";
        text(box.x + 20, box.y + 30, t.text, 0.88f, header, 520, reader::FontRole::Heading);
        const std::string eta_full = reader::format_reading_time(current_reading_estimate(), false);
        if (!eta_full.empty())
        {
            const std::string eta_label = publication_.chapters.size() > 1 && eta_full != "End"
                                              ? eta_full + " in ch"
                                              : eta_full;
            const int eta_w = fonts_.width(reader::FontRole::Interface, 19, eta_label);
            pill(box.x + box.width - 28 - eta_w, box.y + 11, eta_w + 16, 25, t.surface, t.border);
            fonts_.draw(reader::FontRole::Interface, 19, box.x + box.width - 20 - eta_w, box.y + 29, t.muted, eta_label);
        }
        divider(box.x + 16, box.y + 42, box.width - 32, false, t.border);

        const char *dimmer_labels[] = {"Off", "15%", "30%", "45%", "60%", "75%"};
        const char *warmth_labels[] = {"Off", "Warm", "Amber", "Deep"};

        // Row 0: Page Scrubber
        {
            const auto row = QuickHud::row(0);
            const bool focused = quick_hud_row_ == 0;
            if (focused)
            {
                rounded(row.x, row.y, row.width, row.height, t.accent_soft, 6);
                rounded(row.x + 2, row.y + 7, 3, row.height - 14, t.accent, 1);
            }
            const unsigned tint = focused ? t.text : t.muted;
            text(row.x + 14, row.y + 27, tint, 0.84f, "Progress", 104, focused ? reader::FontRole::Heading : reader::FontRole::Interface);
            const auto track = QuickHud::scrub_track();
            const float frac = total_pages > 1 ? static_cast<float>(page_idx) / static_cast<float>(total_pages - 1) : 1.0f;
            const int cy = track.y + track.height / 2;
            const int knob = track.x + static_cast<int>(std::lround(track.width * frac));
            progress(track.x, cy - 3, track.width, frac, 6);
            vita2d_draw_fill_circle(knob, cy, 9, t.bg_top);
            vita2d_draw_fill_circle(knob, cy, 7, t.accent);
            const std::string page_readout = std::to_string(page_idx + 1) + "/" + std::to_string(total_pages);
            const int pw = fonts_.width(reader::FontRole::Heading, 21, page_readout);
            fonts_.draw(reader::FontRole::Heading, 21, row.x + row.width - 14 - pw, row.y + 28, t.text, page_readout);
        }

        // Row 1: Night Dimmer
        {
            const auto row = QuickHud::row(1);
            const bool focused = quick_hud_row_ == 1;
            if (focused)
            {
                rounded(row.x, row.y, row.width, row.height, t.accent_soft, 6);
                rounded(row.x + 2, row.y + 7, 3, row.height - 14, t.accent, 1);
            }
            const unsigned tint = focused ? t.text : t.muted;
            icon(Icon::Sun, row.x + 22, row.y + 20, tint, 0.92f);
            text(row.x + 42, row.y + 27, tint, 0.84f, "Night dimmer", 158, focused ? reader::FontRole::Heading : reader::FontRole::Interface);
            const auto track = QuickHud::dimmer_track();
            const int step = std::max(0, std::min(reader::night_dimmer_max, settings_.night_dimmer));
            const float frac = static_cast<float>(step) / reader::night_dimmer_max;
            const int cy = track.y + track.height / 2;
            const int knob = track.x + static_cast<int>(std::lround(track.width * frac));
            progress(track.x, cy - 3, track.width, frac, 6);
            for (int s = 0; s <= reader::night_dimmer_max; ++s)
                vita2d_draw_fill_circle(track.x + track.width * s / reader::night_dimmer_max, cy, 2.f,
                                        s <= step ? t.text : t.border_bright);
            vita2d_draw_fill_circle(knob, cy, 9, t.bg_top);
            vita2d_draw_fill_circle(knob, cy, 7, t.accent);
            const std::string val = dimmer_labels[step];
            const int vw = fonts_.width(reader::FontRole::Heading, 21, val);
            fonts_.draw(reader::FontRole::Heading, 21, row.x + row.width - 14 - vw, row.y + 28, t.text, val);
        }

        // Row 2: Blue-Light Filter (segmented 4-pill selector)
        {
            const auto row = QuickHud::row(2);
            const bool focused = quick_hud_row_ == 2;
            if (focused)
            {
                rounded(row.x, row.y, row.width, row.height, t.accent_soft, 6);
                rounded(row.x + 2, row.y + 7, 3, row.height - 14, t.accent, 1);
            }
            const unsigned tint = focused ? t.text : t.muted;
            icon(Icon::Warmth, row.x + 22, row.y + 20, tint, 0.92f);
            text(row.x + 42, row.y + 27, tint, 0.84f, "Blue-light filter", 220, focused ? reader::FontRole::Heading : reader::FontRole::Interface);
            const int step = std::max(0, std::min(reader::blue_light_warmth_max, settings_.blue_light_warmth));
            const auto sel = QuickHud::warmth_selector();
            const int seg_w = (sel.width - 12) / 4;
            for (int k = 0; k < 4; ++k)
            {
                const int sx = sel.x + k * (seg_w + 4);
                const bool active = k == step;
                const unsigned fill = active ? (k == 0 ? t.accent_soft : mix(t.surface, color(234, 152, 64), 0.38f))
                                             : t.surface;
                const unsigned rim = active ? (k == 0 ? t.accent : color(242, 176, 94)) : t.border;
                pill(sx, sel.y + 3, seg_w, 28, fill, rim, active);
                const int lw = fonts_.width(active ? reader::FontRole::Heading : reader::FontRole::Interface, 18, warmth_labels[k]);
                fonts_.draw(active ? reader::FontRole::Heading : reader::FontRole::Interface, 18,
                            sx + (seg_w - lw) / 2, sel.y + 23, active ? t.text : t.muted, warmth_labels[k]);
            }
        }

        // Row 3: Quick Action Pill Buttons (TTS, Immersive, Settings)
        {
            const auto speech_state = speech_.status().state;
            const std::string tts_label = speech_state == reader::speech::State::Speaking ? "Pause TTS"
                                          : speech_state == reader::speech::State::Paused ? "Resume TTS"
                                                                                          : "Start TTS";
            const std::string bar_label = immersive_ ? "Show bar" : "Hide bar";
            const std::string pill_labels[3] = {tts_label, bar_label, "Reader Settings"};
            const Icon pill_icons[3] = {Icon::Play, Icon::Moon, Icon::Settings};
            for (int i = 0; i < QuickHud::action_count; ++i)
            {
                const auto action_box = QuickHud::action_pill(i);
                const bool focused = quick_hud_row_ == 3 && quick_hud_action_ == i;
                reader::visual::button(action_box.x, action_box.y, action_box.width, action_box.height,
                                       focused ? ButtonState::Focused : ButtonState::Normal,
                                       i == 0 ? ButtonStyle::Primary : ButtonStyle::Secondary);
                const unsigned tint = focused ? t.text : t.muted;
                const int lw = fonts_.width(reader::FontRole::Interface, 21, pill_labels[i]);
                const int total = 28 + lw;
                const int start_x = action_box.x + (action_box.width - total) / 2;
                icon(pill_icons[i], start_x + 10, action_box.y + action_box.height / 2, focused ? t.accent : tint, 0.90f);
                fonts_.draw(reader::FontRole::Interface, 21, start_x + 28, action_box.y + 27, t.text, pill_labels[i]);
            }
        }
    }
} // namespace novelreader
