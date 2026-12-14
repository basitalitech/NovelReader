#include "app/app_state.hpp"

namespace novelreader
{
    std::size_t App::visible_end() const
    {
        if (lines_.empty() || top_ >= lines_.size())
            return lines_.size();
        const std::size_t left_end = visible_end_single(top_);
        if (!is_two_column() || left_end >= lines_.size())
            return left_end;
        if (lines_[top_].standalone || lines_[left_end].standalone)
            return left_end;
        return visible_end_single(left_end);
    }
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
                auto_scroll_offset_px_ = 0.0f;
                auto_scroll_turn_accum_us_ = 0;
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
                auto_scroll_offset_px_ = 0.0f;
                auto_scroll_turn_accum_us_ = 0;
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
                {
                    auto prev = reader::previous_page_start(pages_, top_);
                    if (is_two_column() && prev > 0 && !lines_[prev].standalone)
                    {
                        const auto prev2 = reader::previous_page_start(pages_, prev);
                        if (!lines_[prev2].standalone)
                            prev = prev2;
                    }
                    top_ = prev;
                }
            }
            if (pressed & SCE_CTRL_UP)
            {
                if (auto_scroll_active_ && !auto_scroll_paused_)
                    adjust_auto_scroll_speed(-1);
                else if (speech_seen_ == reader::speech::State::Speaking)
                {
                    settings_.speech_rate = std::max(100, settings_.speech_rate - 25);
                    previous_settings_.speech_rate = settings_.speech_rate;
                    speech_.rate(settings_.speech_rate);
                    reader::save_settings(settings_path, settings_);
                    notify("TTS speed: " + std::to_string(settings_.speech_rate) + " wpm");
                }
                else
                    step_reading(false);
            }
            if (pressed & SCE_CTRL_DOWN)
            {
                if (auto_scroll_active_ && !auto_scroll_paused_)
                    adjust_auto_scroll_speed(1);
                else if (speech_seen_ == reader::speech::State::Speaking)
                {
                    settings_.speech_rate = std::min(350, settings_.speech_rate + 25);
                    previous_settings_.speech_rate = settings_.speech_rate;
                    speech_.rate(settings_.speech_rate);
                    reader::save_settings(settings_path, settings_);
                    notify("TTS speed: " + std::to_string(settings_.speech_rate) + " wpm");
                }
                else
                    step_reading(true);
            }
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
                const auto action = static_cast<reader::SelectAction>(
                    std::max(0, std::min(reader::select_action_count - 1, settings_.select_action)));
                if (action == reader::SelectAction::WordSelection)
                {
                    if (!lines_.empty())
                        enter_passage_selection(lines_[top_].offset, true);
                    return true;
                }
                if (action == reader::SelectAction::DictionaryLookup)
                {
                    if (!lines_.empty())
                        enter_word_lookup(lines_[top_].offset);
                    return true;
                }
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
        stop_auto_scroll(false);
        cancel_passage_selection();
        cancel_word_lookup();
        close_dictionary();
        end_inspection();
        speech_.stop();
        speech_seen_ = reader::speech::State::Idle;
        speech_active_begin_ = speech_active_end_ = 0;
        page_turn_until_ = 0;
        drag_axis_ = 0;
        scroll_until_ = 0;
        bars_until_ = 0;
        vita2d_wait_rendering_done();
        turn_page_.reset();
        turn_page_in_.reset();
        turn_page_in_dirty_ = false;
        turn_page_w_ = turn_page_h_ = 0;
        portrait_top_.reset();
        portrait_bottom_.reset();
        stop_motion_sampling();
        annotations_ = {};
        active_annotation_id_ = 0;
        pending_delete_annotation_id_ = 0;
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
    void App::refresh_speech_voices()
    {
        speech_voices_ = reader::speech::discover_voices(voices_directory);
        if (speech_voices_.empty())
            speech_voices_.push_back({"", "SLT (Built-in)", "eng", "", true});
    }
    int App::speech_voice_index() const
    {
        if (settings_.speech_voice.empty())
            return 0;
        for (std::size_t i = 0; i < speech_voices_.size(); ++i)
            if (speech_voices_[i].id == settings_.speech_voice)
                return static_cast<int>(i);
        return 0;
    }
    std::string App::resolved_speech_voice_path() const
    {
        if (settings_.speech_voice.empty())
            return {};
        for (const auto &v : speech_voices_)
            if (v.id == settings_.speech_voice)
                return v.path;
        return {};
    }
    void App::show_speech_voices()
    {
        refresh_speech_voices();
        focus_memory_.erase(100);
        menu_title_ = "TTS voice";
        menu_.clear();
        for (std::size_t i = 0; i < speech_voices_.size(); ++i)
        {
            const auto &v = speech_voices_[i];
            std::string label = v.name;
            if (!v.builtin && !v.language.empty())
                label += " (" + v.language + ")";
            menu_.push_back({label, 0, Command::SpeechSelectVoice, true, i});
        }
        menu_selected_ = static_cast<std::size_t>(std::max(0, speech_voice_index()));
        ++folder_revision_;
    }
    void App::skip_speech_sentence(bool forward)
    {
        if (!settings_.tts_enabled || lines_.empty() || book_.text.empty())
            return;
        const std::size_t base = speech_active_begin_ ? speech_active_begin_ : speech_offset_;
        const std::size_t target = forward ? reader::speech::next_segment_offset(book_, base)
                                           : reader::speech::previous_segment_offset(book_, base);
        start_narration_at(target);
    }
    void App::show_speech()
    {
        if (!settings_.tts_enabled)
        {
            notify("Read aloud (TTS) is disabled in Settings → System.");
            return;
        }
        if (speech_voices_.empty())
            refresh_speech_voices();
        focus_memory_.erase(100);
        menu_title_ = "Read aloud (TTS)";
        const auto state = speech_.status().state;
        const bool playing = state == reader::speech::State::Speaking;
        const bool paused = state == reader::speech::State::Paused;
        const int v_idx = speech_voice_index();
        const std::string v_name = (v_idx >= 0 && v_idx < static_cast<int>(speech_voices_.size()))
                                       ? speech_voices_[static_cast<std::size_t>(v_idx)].name
                                       : std::string("SLT (Built-in)");
        const char *pitch_names[] = {"Very low", "Low", "Normal", "High", "Very high"};
        const int p_idx = std::max(0, std::min(4, settings_.speech_pitch - reader::speech_pitch_min));
        menu_ = {{playing ? "Pause narration" : paused ? "Resume narration"
                                                       : "Start here",
                  0, Command::SpeechToggle, !lines_.empty()},
                 {"Stop narration", 0, Command::SpeechStop, playing || paused},
                 {"Previous sentence", 0, Command::SpeechPrevSentence, playing || paused},
                 {"Next sentence", 0, Command::SpeechNextSentence, playing || paused},
                 {"Slower (" + std::to_string(std::max(100, settings_.speech_rate - 25)) + " wpm)", 0, Command::SpeechSlower, settings_.speech_rate > 100},
                 {"Faster (" + std::to_string(std::min(350, settings_.speech_rate + 25)) + " wpm)", 0, Command::SpeechFaster, settings_.speech_rate < 350},
                 {"Pitch: " + std::string(pitch_names[p_idx]) + " (+)", 0, Command::SpeechPitchUp, settings_.speech_pitch < reader::speech_pitch_max},
                 {"Pitch: " + std::string(pitch_names[p_idx]) + " (-)", 0, Command::SpeechPitchDown, settings_.speech_pitch > reader::speech_pitch_min},
                 {"Voice: " + v_name, 0, Command::SpeechVoiceMenu},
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
        // When dictionary pronunciation runs, speech_seen_ stays Idle so we don't hijack reader state.
        if (dict_open_ && speech_seen_ == State::Idle)
            return;
        if (screen_ != Screen::Reader)
        {
            if (status.state != State::Idle)
                speech_.stop();
            speech_deadline_ = 0;
            speech_seen_ = State::Idle;
            speech_active_begin_ = speech_active_end_ = 0;
            return;
        }
        if (speech_deadline_ && sceKernelGetProcessTimeWide() >= speech_deadline_ && !lines_.empty())
        {
            speech_deadline_ = 0;
            speech_.stop();
            speech_seen_ = State::Idle;
            speech_active_begin_ = speech_active_end_ = 0;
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
            const std::size_t active_begin = status.playback_end > status.playback_begin ? status.playback_begin : status.offset;
            const std::size_t active_end = status.playback_end > status.playback_begin ? status.playback_end : status.offset;
            if (active_begin != speech_active_begin_ || active_end != speech_active_end_)
            {
                speech_active_begin_ = active_begin;
                speech_active_end_ = active_end;
                redraw_ = true;
            }
            // Follow the spoken sentence calmly: turn/snap page only when the active sentence leaves the visible page.
            if (active_begin != speech_offset_)
            {
                end_inspection();
                redraw_ = true;
                speech_offset_ = active_begin;
                const std::size_t blk = reader::block_at_offset(lines_, active_begin);
                if (blk < top_ || blk >= visible_end())
                {
                    // Snap to the page start containing blk for calm page-by-page reading.
                    std::size_t page_start = blk;
                    if (!pages_.empty())
                    {
                        auto it = std::upper_bound(pages_.begin(), pages_.end(), blk);
                        if (it != pages_.begin())
                            page_start = *(--it);
                        else
                            page_start = pages_.front();
                    }
                    top_ = page_start;
                }
            }
        }
        if (status.state != speech_seen_)
        {
            redraw_ = true;
            if (status.state == State::Error)
            {
                speech_deadline_ = 0;
                speech_active_begin_ = speech_active_end_ = 0;
                notify(status.error);
            }
            if (status.state == State::Finished)
            {
                speech_active_begin_ = speech_active_end_ = 0;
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
        if (drag_axis_ == 2)
            return drag_scroll_;
        if (scroll_until_)
            return scroll_from_ * animation_remaining(scroll_until_, scroll_duration);
        if (auto_scroll_active_ && !is_two_column())
            return auto_scroll_offset_px_;
        return 0.f;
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
            const int cw = canvas_width();
            const int margin_x = is_portrait() ? 16 : 48;
            if (!reader::ui::Rect{margin_x, area.top, cw - 2 * margin_x, area.height}.contains(gesture.start_x, gesture.start_y))
                return;
            const float ax = std::abs(gesture.dx), ay = std::abs(gesture.dy);
            if (std::max(ax, ay) < 16 || std::max(ax, ay) < 1.5f * std::min(ax, ay))
                return;
            page_turn_until_ = 0;
            page_drag_settle_ = false;
            bars_until_ = 0;
            scroll_until_ = 0;
            auto_scroll_offset_px_ = 0.0f;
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
            else if (!is_two_column())
                drag_axis_ = 2;
            else
                return;
        }
        if (drag_axis_ == 1)
        {
            const int cw = canvas_width();
            const int margin_x = is_portrait() ? 16 : 48;
            const float span = std::max(200.f, page_turn_forward_ ? gesture.start_x - margin_x : (cw - margin_x) - gesture.start_x);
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
    void App::draw_inline_image(const reader::LayoutBlock &block, int y, int shift, int col_left, int col_width) const
    {
        const int cl = col_left >= 0 ? col_left : reading_left();
        const int cw = col_width >= 0 ? col_width : reading_width();
        const int cx = cl + cw / 2;
        const auto cached = std::find_if(inline_images_.begin(), inline_images_.end(), [&](const InlineTexture &item)
                                         { return item.illustration == block.illustration; });
        if (cached != inline_images_.end() && cached->texture)
        {
            auto *texture = cached->texture.get();
            const auto width = vita2d_texture_get_width(texture), height = vita2d_texture_get_height(texture);
            const auto scale = std::min(static_cast<float>(block.image_width) / width,
                                        static_cast<float>(block.image_height) / height);
            vita2d_draw_texture_scale(texture, cx + shift - width * scale / 2,
                                      y + (block.height - height * scale) / 2, scale, scale);
        }
        else
        {
            vita2d_draw_rectangle(cl + shift, y + 2, cw, block.height - 4, palette().panel);
            text(cl + 12 + shift, y + 24, palette().text, 0.75f, book_.illustrations[block.illustration].label, std::max(64, cw - 24));
            text(cl + 12 + shift, y + 47, palette().muted, 0.65f,
                 cached == inline_images_.end() || cached->error.empty() ? "Illustration unavailable" : cached->error, std::max(64, cw - 24));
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
                clear_online_new_chapters(online_manifest_);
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
        if (lines_.empty())
            return;
        start_narration_at(lines_[top_].offset);
    }
    void App::start_narration_at(std::size_t offset)
    {
        if (!settings_.tts_enabled || lines_.empty())
            return;
        stop_auto_scroll(false);
        if (speech_voices_.empty())
            refresh_speech_voices();
        speech_offset_ = offset;
        speech_active_begin_ = offset;
        speech_active_end_ = offset;
        speech_seen_ = reader::speech::State::Speaking;
        speech_.start(book_, offset, settings_.speech_rate, resolved_speech_voice_path(), settings_.speech_pitch);
        redraw_ = true;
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
            load_book_annotations();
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
                load_book_annotations();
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
        const int cw = canvas_width(), ch = canvas_height();
        const int top = has_sidebar() ? 0 : 44;
        const int scrim_h = ch - reader::visual::hint_bar_height - top;
        vita2d_draw_rectangle(0, top + draw_y_offset_, cw, scrim_h, 0x90000000u);
        const int bw = 360, bh = 148;
        const reader::ui::Rect box{(cw - bw) / 2, (ch - bh) / 2 + draw_y_offset_, bw, bh};
        if (box.y + box.height < 0 || box.y > 544)
            return;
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
        if (is_portrait())
            return;
        if (!turn_page_ || turn_page_w_ != 960 || turn_page_h_ != 544)
        {
            vita2d_wait_rendering_done();
            turn_page_.reset(vita2d_create_empty_texture_rendertarget(960, 544, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8));
            turn_page_w_ = turn_page_ ? 960 : 0;
            turn_page_h_ = turn_page_ ? 544 : 0;
        }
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
            is_portrait() ||
            (!dragging && !is_two_column() && settings_.page_effect != static_cast<int>(reader::PageEffect::PageCurl)))
            return;
        // Reuse one outgoing-page snapshot. Capture before changing the chapter
        // so styled text and illustrations curl together, including at boundaries.
        capture_reader_frame(); // Include the margins, title, progress, and footer.
    }
    void App::start_page_turn(bool forward)
    {
        play_sound(reader::sound::Effect::PageTurn);
        if (settings_.page_effect == static_cast<int>(reader::PageEffect::None))
            return;
        page_turn_forward_ = forward;
        page_turn_from_ = 1;
        page_turn_to_ = 0;
        curl_touch_y_ = 0.85f;
        turn_page_in_dirty_ = is_two_column();
        page_turn_span_ = turn_duration();
        page_turn_until_ = sceKernelGetProcessTimeWide() + page_turn_span_;
        redraw_ = true;
    }
    std::uint64_t App::turn_duration() const
    {
        if (is_two_column() && settings_.page_effect != static_cast<int>(reader::PageEffect::None) && turn_page_)
            return 580000;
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
        const int cw = canvas_width(), ch = canvas_height();
        reader::curl::Mesh mesh;
        reader::curl::build(mesh, 1 - remaining, page_turn_forward_, curl_touch_y_,
                            static_cast<float>(cw), static_cast<float>(ch));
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
        vita2d_set_clip_rectangle(0, 0, cw, ch);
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
        const int cw = canvas_width(), ch = canvas_height();
        const auto end = visible_end();
        const int percent = reader::reading_percent(chapter_, publication_.chapters.size(), lines_[top_].offset, book_.text.size(), end == lines_.size());
        const auto area = reading_area();
        const float remaining = page_turn_remaining();
        const bool curl = settings_.page_effect == static_cast<int>(reader::PageEffect::PageCurl) && turn_page_;
        const bool drag_slide = (drag_axis_ == 1 || page_drag_settle_) && settings_.page_effect == static_cast<int>(reader::PageEffect::SlideAndFade) && turn_page_;
        const float eased = curl ? 0 : remaining * remaining * remaining;
        const int shift = static_cast<int>((page_turn_forward_ ? 1 : -1) * (drag_slide ? cw * remaining : 64 * eased));

        const int baseline_off = std::max<int>(static_cast<int>(reading_pixels()) + 1, line_height() - 6);
        if (is_two_column())
        {
            const auto spread = reader::ui::book_spread_geometry(immersive_, settings_.margin);
            reader::visual::draw_book_spread_bg(settings_.theme, std::max(0, percent) / 100.f, immersive_);

            auto left_first = top_;
            if ((drag_axis_ == 1 || (page_drag_settle_ && page_turn_to_ == 1)) &&
                settings_.page_effect != static_cast<int>(reader::PageEffect::None))
            {
                if (page_turn_forward_ && end < lines_.size())
                    left_first = end;
                else if (!page_turn_forward_ && top_)
                {
                    auto prev = reader::previous_page_start(pages_, top_);
                    if (prev > 0 && !lines_[prev].standalone)
                        prev = reader::previous_page_start(pages_, prev);
                    left_first = prev;
                }
                else
                    left_first = lines_.size();
            }
            const auto left_end = left_first < lines_.size() ? visible_end_single(left_first) : left_first;
            const bool has_right = left_end < lines_.size() && !lines_[left_first].standalone && !lines_[left_end].standalone;
            const auto right_end = has_right ? visible_end_single(left_end) : left_end;
            const int book_shift = (settings_.page_effect != static_cast<int>(reader::PageEffect::None) && turn_page_) ? 0 : shift;

            // Left column
            vita2d_enable_clipping();
            vita2d_set_clip_rectangle(spread.left_text.x, spread.left_text.y,
                                      spread.left_text.x + spread.left_text.width,
                                      spread.left_text.y + spread.left_text.height);
            int ly = spread.left_text.y;
            for (auto i = left_first; i < left_end; ++i)
            {
                if (lines_[i].illustration == reader::no_illustration)
                    draw_line_in_column(lines_[i], spread.left_text.x, spread.left_text.width, ly + baseline_off, book_shift);
                else
                    draw_inline_image(lines_[i], ly, book_shift, spread.left_text.x, spread.left_text.width);
                ly += lines_[i].height;
            }
            vita2d_disable_clipping();

            // Right column
            vita2d_enable_clipping();
            vita2d_set_clip_rectangle(spread.right_text.x, spread.right_text.y,
                                      spread.right_text.x + spread.right_text.width,
                                      spread.right_text.y + spread.right_text.height);
            int ry = spread.right_text.y;
            for (auto i = left_end; i < right_end; ++i)
            {
                if (lines_[i].illustration == reader::no_illustration)
                    draw_line_in_column(lines_[i], spread.right_text.x, spread.right_text.width, ry + baseline_off, book_shift);
                else
                    draw_inline_image(lines_[i], ry, book_shift, spread.right_text.x, spread.right_text.width);
                ry += lines_[i].height;
            }
            vita2d_disable_clipping();

            // Subtle running folios at bottom of each book page.
            const auto page_idx = current_page_index();
            const int folio_y = spread.left_page.y + spread.left_page.height - 6;
            const std::string left_folio = std::to_string(page_idx + 1);
            fonts_.draw(reader::FontRole::Interface, 16,
                        spread.left_text.x + (spread.left_text.width - fonts_.width(reader::FontRole::Interface, 16, left_folio)) / 2,
                        folio_y, palette().muted, left_folio);
            if (has_right)
            {
                const std::string right_folio = std::to_string(page_idx + 2);
                fonts_.draw(reader::FontRole::Interface, 16,
                            spread.right_text.x + (spread.right_text.width - fonts_.width(reader::FontRole::Interface, 16, right_folio)) / 2,
                            folio_y, palette().muted, right_folio);
            }
        }
        else
        {
            const auto window = reading_window();
            const int y_off = draw_y_offset_;
            const int clip_top_raw = area.top + y_off;
            const int clip_bot_raw = area.top + area.height + y_off;
            const int tile_h = is_portrait() ? 480 : 544;
            const int clip_top = std::max(0, std::min(tile_h, clip_top_raw));
            const int clip_bot = std::max(clip_top, std::min(tile_h, clip_bot_raw));
            if (clip_bot > clip_top)
            {
                int y = window.y + y_off;
                vita2d_enable_clipping();
                vita2d_set_clip_rectangle(reading_left(), clip_top, cw - reading_left(), clip_bot);
                for (auto i = window.first; i < window.end; ++i)
                {
                    if (y + lines_[i].height >= clip_top - 4 && y <= clip_bot + 4)
                    {
                        if (lines_[i].illustration == reader::no_illustration)
                            draw_line(lines_[i], y + baseline_off, shift);
                        else
                            draw_inline_image(lines_[i], y, shift);
                    }
                    y += lines_[i].height;
                }
                // Soft paper-colored top & bottom edge fades during smooth scrolling so lines never appear sharply sliced.
                if (auto_scroll_active_ || drag_axis_ == 2 || scroll_until_)
                {
                    const unsigned opaque_bg = (palette().background & 0x00ffffffu) | 0xff000000u;
                    const unsigned clear_bg = palette().background & 0x00ffffffu;
                    const int fade_h = 20;
                    if (clip_top_raw + fade_h > 0 && clip_top_raw < tile_h)
                        reader::visual::gradient(reading_left(), clip_top_raw, reading_width(), fade_h, opaque_bg, clear_bg);
                    if (clip_bot_raw > 0 && clip_bot_raw - fade_h < tile_h)
                        reader::visual::gradient(reading_left(), clip_bot_raw - fade_h, reading_width(), fade_h, clear_bg, opaque_bg);
                }
                if (drag_slide && !is_portrait())
                {
                    const float offset = (page_turn_forward_ ? -1 : 1) * reading_width() * (1 - remaining);
                    vita2d_draw_texture_tint(turn_page_.get(), offset, 0, 0xffffffffu);
                }
                else if (remaining > 0 && (!curl || is_portrait()))
                {
                    const auto paper = (palette().background & 0x00ffffffu) | (static_cast<unsigned>(112 * eased) << 24);
                    vita2d_draw_rectangle(reading_left(), clip_top, reading_width(), clip_bot - clip_top, paper);
                    for (int i = 0; i < 24; ++i)
                    {
                        const auto shade = static_cast<unsigned>((24 - i) * 2 * eased) << 24;
                        vita2d_draw_rectangle(page_turn_forward_ ? reading_left() + i : cw - 1 - reading_left() - i, clip_top, 1, clip_bot - clip_top, shade);
                    }
                }
                vita2d_disable_clipping();
            }
        }

        if (auto_scroll_active_)
            draw_auto_scroll_bar();
        if ((speech_seen_ == reader::speech::State::Speaking || speech_seen_ == reader::speech::State::Paused) &&
            !quick_hud_open_ && !selecting_passage_ && !word_lookup_mode_ && !dict_open_ && menu_.empty())
            draw_tts_mini_player();
        if (selecting_passage_)
            draw_passage_selection_bar();
        if (word_lookup_mode_)
            draw_word_lookup_bar();

        if (immersive_)
            return;
        const int strip_x = is_portrait() ? 20 : 24;
        const int strip_w = cw - 2 * strip_x;
        const int strip_y = ch - 120 + draw_y_offset_;
        if (strip_y + 62 >= 0 && strip_y <= 544)
        {
            const int bar_y = strip_y + 10;
            const unsigned border_col = (reader::visual::mix(palette().panel, palette().muted, 0.28f) & 0x00ffffffu) | 0xd8000000u;
            const unsigned scrim = (palette().panel & 0x00ffffffu) | 0xd8000000u;
            reader::visual::rounded(strip_x, strip_y, strip_w, 62, border_col, 31);
            reader::visual::rounded(strip_x + 1, strip_y + 1, strip_w - 2, 60, scrim, 30);
            if (visible_illustration() != reader::no_illustration)
                text(strip_x + 30, strip_y - 6, palette().muted, 0.6f, "Right stick up: inspect illustration", strip_w - 60, reader::FontRole::Interface);
            reader::visual::progress(strip_x + 30, bar_y, strip_w - 60, std::max(0, percent) / 100.f, 4);
            const auto speech_state = speech_.status().state;
            const std::string narration = speech_state == reader::speech::State::Speaking ? " · Speaking"
                                          : speech_state == reader::speech::State::Paused ? " · Paused"
                                          : auto_scroll_active_ ? (auto_scroll_paused_ ? " · Scroll Paused" : " · Auto-scroll")
                                                                : "";
            text(strip_x + 30, strip_y + 44, palette().text, 0.76f,
                 "Ch " + std::to_string(chapter_ + 1) + " / " + std::to_string(publication_.chapters.size()) + narration,
                 strip_w / 2, reader::FontRole::Interface);
            const auto page_num = current_page_index() + 1;
            const auto eta = reader::format_reading_time(current_reading_estimate(), true);
            const std::string right_status = (eta.empty() ? std::string() : eta + " · ") +
                                             std::to_string(page_num) + " / " + std::to_string(std::max<std::size_t>(1, pages_.size()));
            const auto width = fonts_.width(reader::FontRole::Interface, 20, right_status);
            text(strip_x + strip_w - 30 - width, strip_y + 44, palette().text, 0.76f, right_status, strip_w / 2, reader::FontRole::Interface);
        }
        if (progress_.has_bookmark && draw_y_offset_ == 0)
        {
            const auto &at = reader::visual::active_theme();
            reader::visual::bookmark_ribbon(cw - 50, 72, 24, 38, at.accent, at.accent);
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
        const int base_x = left_x + line.indent + shift;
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
        // Helper: measure x-position of a byte offset within this line (respecting justification).
        const auto x_at_byte = [&](std::size_t byte_in_line) -> int
        {
            byte_in_line = std::min(byte_in_line, line.text.size());
            int cx = base_x;
            std::size_t cursor = 0;
            int sp_idx = 0;
            const int base_extra = (slack > 0 && space_count > 0) ? slack / space_count : 0;
            const int rem = (slack > 0 && space_count > 0) ? slack % space_count : 0;
            for (const auto &run : runs)
            {
                if (cursor >= byte_in_line)
                    break;
                const std::size_t take = std::min(run.text.size(), byte_in_line - cursor);
                if (slack > 0)
                {
                    std::size_t p = 0;
                    while (p < take)
                    {
                        if (run.text[p] == ' ')
                        {
                            cx += fonts_.width(role, pixels, " ", run.fstyle) + base_extra + (sp_idx < rem ? 1 : 0);
                            ++sp_idx;
                            ++p;
                        }
                        else
                        {
                            const auto ns = run.text.find(' ', p);
                            const auto se = std::min(take, ns == std::string::npos ? run.text.size() : ns);
                            cx += fonts_.width(role, pixels, run.text.substr(p, se - p), run.fstyle);
                            p = se;
                        }
                    }
                }
                else
                {
                    cx += fonts_.width(role, pixels, run.text.substr(0, take), run.fstyle);
                }
                cursor += run.text.size();
            }
            return cx;
        };

        // Draw saved passage highlights and active passage selection behind text.
        if (screen_ == Screen::Reader && !line.text.empty())
        {
            const std::size_t line_begin = line.offset;
            const std::size_t line_end = line.offset + line.text.size();
            const int hl_top = y - static_cast<int>(pixels) + 3;
            const int hl_h = static_cast<int>(pixels) + 4;
            for (const auto &ann : annotations_.items)
            {
                if (ann.chapter != chapter_ || ann.end <= line_begin || ann.begin >= line_end)
                    continue;
                const std::size_t lo = ann.begin > line_begin ? ann.begin - line_begin : 0;
                const std::size_t hi = std::min(line.text.size(), ann.end - line_begin);
                if (hi <= lo)
                    continue;
                const int x0 = x_at_byte(lo);
                const int x1 = x_at_byte(hi);
                if (x1 > x0)
                {
                    const auto c = static_cast<reader::HighlightColor>(ann.color);
                    const unsigned fill = reader::visual::highlight_fill_color(c, settings_.theme);
                    vita2d_draw_rectangle(x0 - 1, hl_top, (x1 - x0) + 2, hl_h, fill);
                    if (!ann.note.empty())
                    {
                        const unsigned accent = reader::visual::highlight_accent_color(c);
                        vita2d_draw_rectangle(x0 - 1, hl_top + hl_h - 2, (x1 - x0) + 2, 2, accent);
                        if (ann.end <= line_end)
                            vita2d_draw_fill_circle(x1 + 3, hl_top + 4, 3.5f, accent);
                    }
                }
            }
            if (selecting_passage_ && selection_end_ > selection_begin_ &&
                selection_end_ > line_begin && selection_begin_ < line_end)
            {
                const std::size_t lo = selection_begin_ > line_begin ? selection_begin_ - line_begin : 0;
                const std::size_t hi = std::min(line.text.size(), selection_end_ - line_begin);
                if (hi > lo)
                {
                    const int x0 = x_at_byte(lo);
                    const int x1 = x_at_byte(hi);
                    const auto c = static_cast<reader::HighlightColor>(selection_color_);
                    const unsigned fill = reader::visual::highlight_fill_color(c, settings_.theme);
                    const unsigned accent = reader::visual::highlight_accent_color(c);
                    vita2d_draw_rectangle(x0 - 1, hl_top, (x1 - x0) + 2, hl_h, fill);
                    if (selection_begin_ >= line_begin && selection_begin_ < line_end)
                        vita2d_draw_rectangle(x0 - 2, hl_top - 2, 3, hl_h + 4, selection_adjust_start_ ? palette().accent : accent);
                    if (selection_end_ > line_begin && selection_end_ <= line_end)
                        vita2d_draw_rectangle(x1, hl_top - 2, 3, hl_h + 4, !selection_adjust_start_ ? palette().accent : accent);
                }
            }
            if ((speech_seen_ == reader::speech::State::Speaking || speech_seen_ == reader::speech::State::Paused) &&
                speech_active_end_ > speech_active_begin_ &&
                speech_active_end_ > line_begin && speech_active_begin_ < line_end)
            {
                const std::size_t lo = speech_active_begin_ > line_begin ? speech_active_begin_ - line_begin : 0;
                const std::size_t hi = std::min(line.text.size(), speech_active_end_ - line_begin);
                if (hi > lo)
                {
                    const int x0 = x_at_byte(lo);
                    const int x1 = x_at_byte(hi);
                    if (x1 > x0)
                    {
                        const unsigned fill = reader::visual::tts_highlight_fill_color(settings_.theme);
                        const unsigned accent = reader::visual::tts_highlight_accent_color(settings_.theme);
                        vita2d_draw_rectangle(x0 - 2, hl_top, (x1 - x0) + 4, hl_h, fill);
                        vita2d_draw_rectangle(x0 - 2, hl_top + hl_h - 2, (x1 - x0) + 4, 2, accent);
                    }
                }
            }
            if ((word_lookup_mode_ && word_lookup_end_ > word_lookup_begin_ &&
                 word_lookup_end_ > line_begin && word_lookup_begin_ < line_end) ||
                (dict_open_ && dict_anchor_end_ > dict_anchor_begin_ &&
                 dict_anchor_end_ > line_begin && dict_anchor_begin_ < line_end))
            {
                const std::size_t a_begin = word_lookup_mode_ ? word_lookup_begin_ : dict_anchor_begin_;
                const std::size_t a_end = word_lookup_mode_ ? word_lookup_end_ : dict_anchor_end_;
                const std::size_t lo = a_begin > line_begin ? a_begin - line_begin : 0;
                const std::size_t hi = std::min(line.text.size(), a_end - line_begin);
                if (hi > lo)
                {
                    const int x0 = x_at_byte(lo);
                    const int x1 = x_at_byte(hi);
                    if (x1 > x0)
                    {
                        const unsigned fill = reader::visual::tts_highlight_fill_color(settings_.theme);
                        const unsigned accent = reader::visual::tts_highlight_accent_color(settings_.theme);
                        vita2d_draw_rectangle(x0 - 2, hl_top, (x1 - x0) + 4, hl_h, fill);
                        vita2d_draw_rectangle(x0 - 2, hl_top + hl_h - 2, (x1 - x0) + 4, 2, accent);
                    }
                }
            }
        }

        int x = base_x;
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
    void App::draw_line_in_column(const reader::LayoutBlock &line, int col_left, int col_width, int y, int shift) const
    {
        draw_styled_line(line, book_.styles, col_left, col_width, y, shift,
                         palette().text, palette().accent);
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
            if (!settings_.tts_enabled)
            {
                close_quick_hud(true);
                if (!lines_.empty())
                    enter_word_lookup(lines_[top_].offset);
                redraw_ = true;
                return;
            }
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
            if (auto_scroll_active_)
                toggle_auto_scroll_pause();
            else
                start_auto_scroll();
            redraw_ = true;
        }
        else if (index == 3)
        {
            close_quick_hud(true);
            if (!lines_.empty())
                enter_passage_selection(lines_[top_].offset);
            redraw_ = true;
        }
        else if (index == 4)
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
        const bool portrait = is_portrait();
        const int x = static_cast<int>(gesture.x), y = static_cast<int>(gesture.y);
        const int start_x = gesture.start_x < 0 ? x : static_cast<int>(gesture.start_x);
        const int start_y = gesture.start_y < 0 ? y : static_cast<int>(gesture.start_y);
        const auto apply_scrub_x = [&](int px)
        {
            if (pages_.size() <= 1)
                return;
            const auto track = QuickHud::scrub_track(portrait);
            const float frac = std::max(0.f, std::min(1.f, static_cast<float>(px - track.x) / track.width));
            scrub_to_page(static_cast<std::size_t>(std::lround(frac * (pages_.size() - 1))));
        };
        const auto apply_dimmer_x = [&](int px)
        {
            const auto track = QuickHud::dimmer_track(portrait);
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
                if (QuickHud::row(0, portrait).contains(start_x, start_y))
                {
                    quick_hud_drag_row_ = 0;
                    quick_hud_row_ = 0;
                }
                else if (QuickHud::row(1, portrait).contains(start_x, start_y))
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
        if (!QuickHud::box(portrait).contains(x, y) && !QuickHud::box(portrait).contains(start_x, start_y))
        {
            close_quick_hud(true);
            return true;
        }
        if (QuickHud::row(0, portrait).contains(x, y) && QuickHud::row(0, portrait).contains(start_x, start_y))
        {
            quick_hud_row_ = 0;
            if (x >= QuickHud::scrub_track(portrait).x - 12)
                apply_scrub_x(x);
            return true;
        }
        if (QuickHud::row(1, portrait).contains(x, y) && QuickHud::row(1, portrait).contains(start_x, start_y))
        {
            quick_hud_row_ = 1;
            if (x >= QuickHud::dimmer_track(portrait).x - 12)
                apply_dimmer_x(x);
            return true;
        }
        if (QuickHud::row(2, portrait).contains(x, y) && QuickHud::row(2, portrait).contains(start_x, start_y))
        {
            quick_hud_row_ = 2;
            const auto sel = QuickHud::warmth_selector(portrait);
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
            const auto pill = QuickHud::action_pill(i, portrait);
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
        const bool portrait = is_portrait();
        const int cw = canvas_width(), ch = canvas_height();
        const int y_off = draw_y_offset_;
        const auto &t = active_theme();
        // Subtle dim scrim separates Quick-HUD cleanly from bright Paper/Sepia pages.
        vita2d_draw_rectangle(0, y_off, cw, ch - hint_bar_height, 0x66000000u);
        auto box = QuickHud::box(portrait);
        box.y += y_off;
        if (box.y + box.height < 0 || box.y > 544)
            return;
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
        text(box.x + 20, box.y + 30, t.text, portrait ? 0.78f : 0.88f, header, portrait ? 320 : 520, reader::FontRole::Heading);
        const std::string eta_full = reader::format_reading_time(current_reading_estimate(), false);
        if (!eta_full.empty())
        {
            const std::string eta_label = publication_.chapters.size() > 1 && eta_full != "End"
                                              ? eta_full + (portrait ? "" : " in ch")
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
            auto row = QuickHud::row(0, portrait);
            row.y += y_off;
            const bool focused = quick_hud_row_ == 0;
            if (focused)
            {
                rounded(row.x, row.y, row.width, row.height, t.accent_soft, 6);
                rounded(row.x + 2, row.y + 7, 3, row.height - 14, t.accent, 1);
            }
            const unsigned tint = focused ? t.text : t.muted;
            text(row.x + 14, row.y + 27, tint, 0.84f, "Progress", portrait ? 88 : 104, focused ? reader::FontRole::Heading : reader::FontRole::Interface);
            auto track = QuickHud::scrub_track(portrait);
            track.y += y_off;
            const float frac = total_pages > 1 ? static_cast<float>(page_idx) / static_cast<float>(total_pages - 1) : 1.0f;
            const int cy = track.y + track.height / 2;
            const int knob = track.x + static_cast<int>(std::lround(track.width * frac));
            progress(track.x, cy - 3, track.width, frac, 6);
            vita2d_draw_fill_circle(knob, cy, 9, t.bg_top);
            vita2d_draw_fill_circle(knob, cy, 7, t.accent);
            const std::string page_readout = std::to_string(page_idx + 1) + "/" + std::to_string(total_pages);
            const int pw = fonts_.width(reader::FontRole::Heading, 20, page_readout);
            fonts_.draw(reader::FontRole::Heading, 20, row.x + row.width - 12 - pw, row.y + 28, t.text, page_readout);
        }

        // Row 1: Night Dimmer
        {
            auto row = QuickHud::row(1, portrait);
            row.y += y_off;
            const bool focused = quick_hud_row_ == 1;
            if (focused)
            {
                rounded(row.x, row.y, row.width, row.height, t.accent_soft, 6);
                rounded(row.x + 2, row.y + 7, 3, row.height - 14, t.accent, 1);
            }
            const unsigned tint = focused ? t.text : t.muted;
            icon(Icon::Sun, row.x + 22, row.y + 20, tint, 0.92f);
            text(row.x + 42, row.y + 27, tint, 0.84f, portrait ? "Dimmer" : "Night dimmer", portrait ? 100 : 158, focused ? reader::FontRole::Heading : reader::FontRole::Interface);
            auto track = QuickHud::dimmer_track(portrait);
            track.y += y_off;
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
            const int vw = fonts_.width(reader::FontRole::Heading, 20, val);
            fonts_.draw(reader::FontRole::Heading, 20, row.x + row.width - 12 - vw, row.y + 28, t.text, val);
        }

        // Row 2: Blue-Light Filter (segmented 4-pill selector)
        {
            auto row = QuickHud::row(2, portrait);
            row.y += y_off;
            const bool focused = quick_hud_row_ == 2;
            if (focused)
            {
                rounded(row.x, row.y, row.width, row.height, t.accent_soft, 6);
                rounded(row.x + 2, row.y + 7, 3, row.height - 14, t.accent, 1);
            }
            const unsigned tint = focused ? t.text : t.muted;
            icon(Icon::Warmth, row.x + 22, row.y + 20, tint, 0.92f);
            text(row.x + 42, row.y + 27, tint, 0.84f, portrait ? "Warmth" : "Blue-light filter", portrait ? 132 : 220, focused ? reader::FontRole::Heading : reader::FontRole::Interface);
            const int step = std::max(0, std::min(reader::blue_light_warmth_max, settings_.blue_light_warmth));
            auto sel = QuickHud::warmth_selector(portrait);
            sel.y += y_off;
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

        // Row 3: Quick Action Pill Buttons (TTS, Bar, Auto-scroll, Highlight, Settings)
        {
            const auto speech_state = speech_.status().state;
            const std::string tts_label = !settings_.tts_enabled ? "Define"
                                          : speech_state == reader::speech::State::Speaking ? "Pause TTS"
                                          : speech_state == reader::speech::State::Paused ? "Resume TTS"
                                                                                          : "TTS";
            const std::string bar_label = immersive_ ? "Show bar" : "Hide bar";
            const std::string scroll_label = auto_scroll_active_ ? (auto_scroll_paused_ ? "Resume" : "Pause") : "Auto-scroll";
            const std::string pill_labels[5] = {tts_label, bar_label, scroll_label, "Highlight", "Settings"};
            const Icon pill_icons[5] = {settings_.tts_enabled ? Icon::Play : Icon::Search, Icon::Moon, Icon::PlayCircle, Icon::BookmarkFilled, Icon::Settings};
            for (int i = 0; i < QuickHud::action_count; ++i)
            {
                auto action_box = QuickHud::action_pill(i, portrait);
                action_box.y += y_off;
                const bool focused = quick_hud_row_ == 3 && quick_hud_action_ == i;
                reader::visual::button(action_box.x, action_box.y, action_box.width, action_box.height,
                                       focused ? ButtonState::Focused : ButtonState::Normal,
                                       i == 0 ? ButtonStyle::Primary : ButtonStyle::Secondary);
                const unsigned tint = focused ? t.text : t.muted;
                const int lw = fonts_.width(reader::FontRole::Interface, 19, pill_labels[i]);
                const int total = 24 + lw;
                const int start_x = action_box.x + std::max(8, (action_box.width - total) / 2);
                icon(pill_icons[i], start_x + 9, action_box.y + action_box.height / 2, focused ? t.accent : tint, 0.84f);
                fonts_.draw(reader::FontRole::Interface, 19, start_x + 24, action_box.y + 26, t.text, pill_labels[i]);
            }
        }
    }

    // ---- Portrait, Two-Column Layout, Auto-Scroll & Highlights/Notes ----

    void App::set_reading_layout(int layout)
    {
        const int clamped = std::max(0, std::min(reader::reading_layout_count - 1, layout));
        if (settings_.reading_layout == clamped)
            return;
        stop_auto_scroll(false);
        cancel_passage_selection();
        page_turn_until_ = 0;
        scroll_until_ = 0;
        bars_until_ = 0;
        motion_portrait_orient_ = 0;
        const std::size_t keep_offset = lines_.empty() ? 0 : lines_[top_].offset;
        settings_.reading_layout = clamped;
        previous_settings_.reading_layout = clamped;
        vita2d_wait_rendering_done();
        if (!is_portrait())
        {
            portrait_top_.reset();
            portrait_bottom_.reset();
        }
        if (reading_layout() != reader::ReadingLayout::FollowOrientation)
            stop_motion_sampling();
        if (!is_two_column())
            turn_page_in_.reset();
        turn_page_.reset();
        turn_page_in_dirty_ = false;
        turn_page_w_ = turn_page_h_ = 0;
        reader::save_settings(settings_path, settings_);
        if (!lines_.empty())
            start_reflow(keep_offset, false, false);
        redraw_ = true;
    }

    void App::stop_motion_sampling()
    {
        if (motion_sampling_)
        {
            sceMotionStopSampling();
            motion_sampling_ = false;
        }
        motion_portrait_orient_ = 0;
        motion_next_poll_ = 0;
    }

    void App::tick_orientation(std::uint64_t now)
    {
        const bool want = screen_ == Screen::Reader &&
                          reading_layout() == reader::ReadingLayout::FollowOrientation;
        if (!want)
        {
            if (motion_sampling_)
                stop_motion_sampling();
            return;
        }
        if (!motion_sampling_)
        {
            if (sceMotionStartSampling() >= 0)
                motion_sampling_ = true;
            else
                return;
        }
        if (motion_next_poll_ && now < motion_next_poll_)
            return;
        motion_next_poll_ = now + 200000; // Poll at 5 Hz
        SceMotionState ms{};
        if (sceMotionGetState(&ms) < 0)
            return;
        // Follow physical handheld orientation:
        // 1 = Portrait CCW (D-pad bottom), 2 = Portrait CW (D-pad top), 0 = Landscape upright.
        // When held flat (z-dominant), retain current orientation to avoid flicker.
        int detected = -1;
        if (ms.basicOrientation.x <= -0.5f || ms.acceleration.x <= -0.60f)
            detected = 1;
        else if (ms.basicOrientation.x >= 0.5f || ms.acceleration.x >= 0.60f)
            detected = 2;
        else if (ms.basicOrientation.y <= -0.5f || ms.acceleration.y <= -0.60f)
            detected = 0;
        if (detected >= 0 && detected != motion_portrait_orient_)
        {
            const bool was_portrait = motion_portrait_orient_ != 0;
            const bool now_portrait = detected != 0;
            motion_portrait_orient_ = detected;
            if (was_portrait != now_portrait && !lines_.empty() && !reader_busy_)
            {
                const auto keep_offset = lines_[top_].offset;
                if (!now_portrait)
                {
                    vita2d_wait_rendering_done();
                    portrait_top_.reset();
                    portrait_bottom_.reset();
                }
                start_reflow(keep_offset, false, false);
            }
            redraw_ = true;
        }
    }

    bool App::bottom_status_bar_visible() const
    {
        if (!immersive_ || settings_.status_bar != static_cast<int>(reader::StatusBarMode::Always))
            return false;
        const auto pos = static_cast<reader::StatusBarPosition>(
            std::max(0, std::min(reader::status_bar_position_count - 1, settings_.status_bar_position)));
        return pos == reader::StatusBarPosition::BottomLeft ||
               pos == reader::StatusBarPosition::BottomRight ||
               pos == reader::StatusBarPosition::BottomSplit;
    }

    void App::draw_portrait_present(vita2d_texture *top_tex, vita2d_texture *bot_tex) const
    {
        if (!top_tex || !bot_tex)
            return;
        const int orient = portrait_orientation();
        // Each tile is a native 960x544 render target whose active 1:1 region is [0..544) x [0..480).
        constexpr float u_max = 544.0f / 960.0f;
        constexpr float v_max = 480.0f / 544.0f;
        const auto blit_tile = [&](vita2d_texture *tex, bool is_top)
        {
            auto *verts = static_cast<vita2d_texture_vertex *>(vita2d_pool_memalign(6 * sizeof(vita2d_texture_vertex), 8));
            if (!verts)
                return;
            vita2d_texture_vertex tl, tr, bl, br;
            if (orient == 1)
            {
                // 90° CCW (D-pad at bottom): top tile -> physical x [480..960], bottom tile -> x [0..480]
                const float x_top = is_top ? 960.f : 480.f;
                const float x_bot = is_top ? 480.f : 0.f;
                tl = {x_top, 0.f, 0.5f, 0.f, 0.f};
                tr = {x_top, 544.f, 0.5f, u_max, 0.f};
                bl = {x_bot, 0.f, 0.5f, 0.f, v_max};
                br = {x_bot, 544.f, 0.5f, u_max, v_max};
            }
            else
            {
                // 90° CW (D-pad at top): top tile -> physical x [0..480], bottom tile -> x [480..960]
                const float x_top = is_top ? 0.f : 480.f;
                const float x_bot = is_top ? 480.f : 960.f;
                tl = {x_top, 544.f, 0.5f, 0.f, 0.f};
                tr = {x_top, 0.f, 0.5f, u_max, 0.f};
                bl = {x_bot, 544.f, 0.5f, 0.f, v_max};
                br = {x_bot, 0.f, 0.5f, u_max, v_max};
            }
            verts[0] = tl;
            verts[1] = tr;
            verts[2] = bl;
            verts[3] = tr;
            verts[4] = br;
            verts[5] = bl;
            vita2d_draw_array_textured(tex, SCE_GXM_PRIMITIVE_TRIANGLES, verts, 6, 0xffffffffu);
        };
        blit_tile(top_tex, true);
        blit_tile(bot_tex, false);
    }

    void App::draw_book_page_turn(float remaining) const
    {
        if (!turn_page_)
            return;
        const float p_raw = std::max(0.f, std::min(1.f, 1.f - remaining));
        const auto spread = reader::ui::book_spread_geometry(immersive_, settings_.margin);
        const float left_x = static_cast<float>(spread.left_page.x);
        const float spine_x = static_cast<float>(spread.spine_x);
        const float right_x = static_cast<float>(spread.right_page.x + spread.right_page.width);
        const float top_y = static_cast<float>(spread.left_page.y);
        const float bot_y = static_cast<float>(spread.left_page.y + spread.left_page.height);
        const float page_w = spine_x - left_x;
        const float page_h = bot_y - top_y;
        const float mid_y = 0.5f * (top_y + bot_y);
        const float v_top = top_y / 544.f;
        const float v_bot = bot_y / 544.f;
        const bool forward = page_turn_forward_;
        constexpr float pi = 3.14159265358979323846f;

        // 1. Cover the stationary half that hasn't been reached yet with the outgoing page.
        // Forward: left half still shows outgoing left page (A_L) until the turning leaf lands.
        // Backward: right half still shows outgoing right page (A_R) until the turning leaf lands.
        {
            auto *sv = static_cast<vita2d_texture_vertex *>(vita2d_pool_memalign(6 * sizeof(vita2d_texture_vertex), 8));
            if (sv)
            {
                const float x0 = forward ? left_x : spine_x;
                const float x1 = forward ? spine_x : right_x;
                const float u0 = x0 / 960.f;
                const float u1 = x1 / 960.f;
                sv[0] = {x0, top_y, 0.5f, u0, v_top};
                sv[1] = {x1, top_y, 0.5f, u1, v_top};
                sv[2] = {x0, bot_y, 0.5f, u0, v_bot};
                sv[3] = {x1, top_y, 0.5f, u1, v_top};
                sv[4] = {x1, bot_y, 0.5f, u1, v_bot};
                sv[5] = {x0, bot_y, 0.5f, u0, v_bot};
                vita2d_draw_array_textured(turn_page_.get(), SCE_GXM_PRIMITIVE_TRIANGLES, sv, 6, 0xffffffffu);
            }
        }

        // 2. Build a supple 20x6 arc-length-preserving 3D paper mesh hinged at the spine,
        //    with gentle corner lead, true pinhole perspective, Lambertian + specular lighting,
        //    and per-quad front/back face splitting as the sheet curls over.
        constexpr int strips_x = 20;
        constexpr int strips_y = 6;
        constexpr float cam_d = 1550.f;

        // Bias corner lead subtly toward touch height when dragging, or bottom corner on button turns.
        const float touch_v = std::max(0.15f, std::min(0.85f, (curl_touch_y_ - top_y) / std::max(1.f, page_h)));
        const float lead_sign = (touch_v < 0.45f) ? -1.f : 1.f;

        float gx[strips_y + 1][strips_x + 1];
        float gy[strips_y + 1][strips_x + 1];
        float gz[strips_y + 1][strips_x + 1];
        float gphi[strips_y + 1][strips_x + 1];
        float gu_front[strips_x + 1];
        float gu_back[strips_x + 1];
        float gv[strips_y + 1];

        for (int s = 0; s <= strips_x; ++s)
        {
            const float t = static_cast<float>(s) / strips_x;
            gu_front[s] = (forward ? (spine_x + page_w * t) : (spine_x - page_w * t)) / 960.f;
            gu_back[s] = (forward ? (spine_x - page_w * t) : (spine_x + page_w * t)) / 960.f;
        }
        for (int r = 0; r <= strips_y; ++r)
            gv[r] = (top_y + page_h * (static_cast<float>(r) / strips_y)) / 544.f;

        const float ds = page_w / strips_x;
        const float turn_bell = std::sin(pi * p_raw);

        for (int r = 0; r <= strips_y; ++r)
        {
            const float v_norm = static_cast<float>(r) / strips_y;
            const float world_y = top_y + page_h * v_norm;
            // Gentle diagonal corner peel that vanishes cleanly at p_raw = 0 and p_raw = 1.
            const float row_lead = 0.11f * turn_bell * lead_sign * (v_norm - 0.5f);
            const float pv = std::max(0.f, std::min(1.f, p_raw + row_lead));
            // Quintic smootherstep for organic paper acceleration and soft landing.
            const float e = pv * pv * pv * (pv * (pv * 6.f - 15.f) + 10.f);
            const float base_ang = pi * e;
            const float arch = std::sin(base_ang);

            auto sample_phi = [&](float t) -> float
            {
                const float omt = 1.f - t;
                // Stiffer near spine binding, graceful convex belly in middle, soft feather at outer edge.
                const float raw = base_ang - 0.52f * arch * omt * omt + 0.36f * arch * std::sin(pi * t) - 0.28f * arch * t * t;
                return std::max(0.f, std::min(pi, raw));
            };

            float lx = 0.f;
            float lz = 0.f;
            gx[r][0] = spine_x;
            gy[r][0] = world_y;
            gz[r][0] = 0.f;
            gphi[r][0] = sample_phi(0.f);

            for (int s = 1; s <= strips_x; ++s)
            {
                const float t_mid = (static_cast<float>(s) - 0.5f) / strips_x;
                const float t_end = static_cast<float>(s) / strips_x;
                const float phi_mid = sample_phi(t_mid);
                lx += ds * std::cos(phi_mid);
                lz += ds * std::sin(phi_mid);
                const float persp = cam_d / std::max(400.f, cam_d - lz);
                gx[r][s] = spine_x + (forward ? 1.f : -1.f) * lx * persp;
                gy[r][s] = mid_y + (world_y - mid_y) * persp - lz * 0.042f;
                gz[r][s] = lz;
                gphi[r][s] = sample_phi(t_end);
            }
        }

        // 3. Soft curved cast shadow on the underlying book bed following the actual lifted edge.
        {
            auto *sh = static_cast<vita2d_color_vertex *>(vita2d_pool_memalign(strips_y * 12 * sizeof(vita2d_color_vertex), 8));
            if (sh)
            {
                int sh_n = 0;
                for (int r = 0; r < strips_y; ++r)
                {
                    const float y0 = top_y + page_h * (static_cast<float>(r) / strips_y);
                    const float y1 = top_y + page_h * (static_cast<float>(r + 1) / strips_y);
                    const float ex0 = gx[r][strips_x];
                    const float ex1 = gx[r + 1][strips_x];
                    const float ez0 = gz[r][strips_x];
                    const float ez1 = gz[r + 1][strips_x];
                    const float lift0 = std::min(1.f, ez0 / (page_w * 0.55f));
                    const float lift1 = std::min(1.f, ez1 / (page_w * 0.55f));
                    const unsigned a0 = static_cast<unsigned>(78.f * lift0 * turn_bell);
                    const unsigned a1 = static_cast<unsigned>(78.f * lift1 * turn_bell);
                    const float spread0 = 22.f + 56.f * lift0;
                    const float spread1 = 22.f + 56.f * lift1;

                    // Outer soft penumbra extending from the curved edge toward the landing direction.
                    const float ox0 = std::max(left_x, std::min(right_x, ex0 + (forward ? -spread0 : spread0)));
                    const float ox1 = std::max(left_x, std::min(right_x, ex1 + (forward ? -spread1 : spread1)));
                    const float cx0 = std::max(left_x, std::min(right_x, ex0));
                    const float cx1 = std::max(left_x, std::min(right_x, ex1));
                    sh[sh_n++] = {cx0, y0, 0.5f, a0 << 24};
                    sh[sh_n++] = {ox0, y0, 0.5f, 0u};
                    sh[sh_n++] = {cx1, y1, 0.5f, a1 << 24};
                    sh[sh_n++] = {ox0, y0, 0.5f, 0u};
                    sh[sh_n++] = {ox1, y1, 0.5f, 0u};
                    sh[sh_n++] = {cx1, y1, 0.5f, a1 << 24};

                    // Inner soft shadow under the lifted arch toward the spine.
                    const unsigned ia0 = static_cast<unsigned>(52.f * lift0 * turn_bell);
                    const unsigned ia1 = static_cast<unsigned>(52.f * lift1 * turn_bell);
                    const float ix0 = std::max(left_x, std::min(right_x, ex0 + (forward ? spread0 * 0.7f : -spread0 * 0.7f)));
                    const float ix1 = std::max(left_x, std::min(right_x, ex1 + (forward ? spread1 * 0.7f : -spread1 * 0.7f)));
                    sh[sh_n++] = {cx0, y0, 0.5f, ia0 << 24};
                    sh[sh_n++] = {ix0, y0, 0.5f, 0u};
                    sh[sh_n++] = {cx1, y1, 0.5f, ia1 << 24};
                    sh[sh_n++] = {ix0, y0, 0.5f, 0u};
                    sh[sh_n++] = {ix1, y1, 0.5f, 0u};
                    sh[sh_n++] = {cx1, y1, 0.5f, ia1 << 24};
                }
                if (sh_n > 0)
                    vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, sh, sh_n);
            }
        }

        // 4. Split quads into Front face (outgoing page) and Back face (incoming page) per quad
        //    so the curled corner seamlessly reveals the underside as it rolls over the crest.
        constexpr int max_verts = strips_x * strips_y * 6;
        auto *tv_front = static_cast<vita2d_texture_vertex *>(vita2d_pool_memalign(max_verts * sizeof(vita2d_texture_vertex), 8));
        auto *tv_back = static_cast<vita2d_texture_vertex *>(vita2d_pool_memalign(max_verts * sizeof(vita2d_texture_vertex), 8));
        auto *cv_front = static_cast<vita2d_color_vertex *>(vita2d_pool_memalign(max_verts * sizeof(vita2d_color_vertex), 8));
        auto *cv_back = static_cast<vita2d_color_vertex *>(vita2d_pool_memalign(max_verts * sizeof(vita2d_color_vertex), 8));
        auto *hv_all = static_cast<vita2d_color_vertex *>(vita2d_pool_memalign(max_verts * sizeof(vita2d_color_vertex), 8));
        if (!tv_front || !tv_back || !cv_front || !cv_back || !hv_all)
            return;

        int nf = 0, nb = 0, nh = 0;
        const auto shade_at = [&](int r, int s) -> unsigned
        {
            const float t = static_cast<float>(s) / strips_x;
            const float phi = gphi[r][s];
            const float nx = -std::sin(phi);
            const float nz = std::cos(phi);
            // Overhead reading light angled slightly from upper-left.
            const float ndotl = std::abs(nx * (-0.28f) + nz * 0.96f);
            const float spine_crease = (1.f - t) * (1.f - t) * 42.f;
            const float tilt_dark = (1.f - ndotl) * 76.f;
            const unsigned dark = static_cast<unsigned>(std::min(128.f, spine_crease + tilt_dark));
            return dark << 24;
        };
        const auto spec_at = [&](int r, int s) -> unsigned
        {
            const float phi = gphi[r][s];
            const float nx = -std::sin(phi);
            const float nz = std::cos(phi);
            const float ndotl = std::abs(nx * (-0.28f) + nz * 0.96f);
            const float lift = std::min(1.f, gz[r][s] / 110.f);
            if (ndotl <= 0.84f || lift <= 0.05f)
                return 0x00ffffffu;
            const float k = (ndotl - 0.84f) / 0.16f;
            const unsigned a = static_cast<unsigned>(std::min(42.f, k * k * lift * 42.f));
            return (a << 24) | 0x00ffffffu;
        };

        for (int r = 0; r < strips_y; ++r)
        {
            for (int s = 0; s < strips_x; ++s)
            {
                const float dx_mid = 0.5f * ((gx[r][s + 1] - gx[r][s]) + (gx[r + 1][s + 1] - gx[r + 1][s]));
                const bool is_front = forward ? (dx_mid >= 0.f) : (dx_mid <= 0.f);
                const float u0 = is_front ? gu_front[s] : gu_back[s];
                const float u1 = is_front ? gu_front[s + 1] : gu_back[s + 1];
                const float v0 = gv[r];
                const float v1 = gv[r + 1];
                const unsigned c00 = shade_at(r, s);
                const unsigned c10 = shade_at(r, s + 1);
                const unsigned c01 = shade_at(r + 1, s);
                const unsigned c11 = shade_at(r + 1, s + 1);

                vita2d_texture_vertex *tv = is_front ? (tv_front + nf) : (tv_back + nb);
                vita2d_color_vertex *cv = is_front ? (cv_front + nf) : (cv_back + nb);
                tv[0] = {gx[r][s], gy[r][s], 0.5f, u0, v0};
                tv[1] = {gx[r][s + 1], gy[r][s + 1], 0.5f, u1, v0};
                tv[2] = {gx[r + 1][s], gy[r + 1][s], 0.5f, u0, v1};
                tv[3] = {gx[r][s + 1], gy[r][s + 1], 0.5f, u1, v0};
                tv[4] = {gx[r + 1][s + 1], gy[r + 1][s + 1], 0.5f, u1, v1};
                tv[5] = {gx[r + 1][s], gy[r + 1][s], 0.5f, u0, v1};

                cv[0] = {gx[r][s], gy[r][s], 0.5f, c00};
                cv[1] = {gx[r][s + 1], gy[r][s + 1], 0.5f, c10};
                cv[2] = {gx[r + 1][s], gy[r + 1][s], 0.5f, c01};
                cv[3] = {gx[r][s + 1], gy[r][s + 1], 0.5f, c10};
                cv[4] = {gx[r + 1][s + 1], gy[r + 1][s + 1], 0.5f, c11};
                cv[5] = {gx[r + 1][s], gy[r + 1][s], 0.5f, c01};

                if (is_front)
                    nf += 6;
                else
                    nb += 6;

                const unsigned h00 = spec_at(r, s);
                const unsigned h10 = spec_at(r, s + 1);
                const unsigned h01 = spec_at(r + 1, s);
                const unsigned h11 = spec_at(r + 1, s + 1);
                if ((h00 | h10 | h01 | h11) & 0xff000000u)
                {
                    hv_all[nh + 0] = {gx[r][s], gy[r][s], 0.5f, h00};
                    hv_all[nh + 1] = {gx[r][s + 1], gy[r][s + 1], 0.5f, h10};
                    hv_all[nh + 2] = {gx[r + 1][s], gy[r + 1][s], 0.5f, h01};
                    hv_all[nh + 3] = {gx[r][s + 1], gy[r][s + 1], 0.5f, h10};
                    hv_all[nh + 4] = {gx[r + 1][s + 1], gy[r + 1][s + 1], 0.5f, h11};
                    hv_all[nh + 5] = {gx[r + 1][s], gy[r + 1][s], 0.5f, h01};
                    nh += 6;
                }
            }
        }

        // Draw front-facing quads first, then back-facing curled quads on top, then soft specular crest.
        if (nf > 0)
        {
            vita2d_draw_array_textured(turn_page_.get(), SCE_GXM_PRIMITIVE_TRIANGLES, tv_front, nf, 0xffffffffu);
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, cv_front, nf);
        }
        if (nb > 0)
        {
            vita2d_texture *back_tex = turn_page_in_ ? turn_page_in_.get() : turn_page_.get();
            vita2d_draw_array_textured(back_tex, SCE_GXM_PRIMITIVE_TRIANGLES, tv_back, nb, 0xffffffffu);
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, cv_back, nb);
        }
        if (nh > 0)
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, hv_all, nh);

        // 5. Crisp physical paper rim along the outer turning edge.
        if (turn_bell > 0.04f)
        {
            const unsigned rim_col = (static_cast<unsigned>(96.f * turn_bell) << 24) | 0x00d8d2c6u;
            for (int r = 0; r < strips_y; ++r)
                vita2d_draw_line(gx[r][strips_x], gy[r][strips_x], gx[r + 1][strips_x], gy[r + 1][strips_x], rim_col);
        }
    }

    void App::start_auto_scroll()
    {
        if (screen_ != Screen::Reader || lines_.empty())
            return;
        speech_.stop();
        speech_deadline_ = 0;
        cancel_passage_selection();
        auto_scroll_active_ = true;
        auto_scroll_paused_ = false;
        auto_scroll_offset_px_ = 0.0f;
        auto_scroll_turn_accum_us_ = 0;
        const auto now = sceKernelGetProcessTimeWide();
        auto_scroll_last_us_ = now;
        auto_scroll_save_us_ = now + 10000000;
        auto_scroll_pill_until_ = now + 3000000;
        notify("Auto-scroll started (" + std::to_string(settings_.auto_scroll_speed) + "/10).");
        redraw_ = true;
    }

    void App::toggle_auto_scroll_pause()
    {
        if (!auto_scroll_active_)
            return;
        auto_scroll_paused_ = !auto_scroll_paused_;
        const auto now = sceKernelGetProcessTimeWide();
        auto_scroll_last_us_ = now;
        auto_scroll_pill_until_ = now + 3000000;
        if (auto_scroll_paused_)
            save();
        redraw_ = true;
    }

    void App::stop_auto_scroll(bool save_pos)
    {
        if (!auto_scroll_active_)
            return;
        auto_scroll_active_ = false;
        auto_scroll_paused_ = false;
        auto_scroll_offset_px_ = 0.0f;
        auto_scroll_last_us_ = 0;
        auto_scroll_turn_accum_us_ = 0;
        auto_scroll_pill_until_ = 0;
        if (save_pos)
            save();
        redraw_ = true;
    }

    void App::adjust_auto_scroll_speed(int delta)
    {
        const int next = std::max(reader::auto_scroll_speed_min,
                                  std::min(reader::auto_scroll_speed_max, settings_.auto_scroll_speed + delta));
        if (next == settings_.auto_scroll_speed)
            return;
        settings_.auto_scroll_speed = next;
        previous_settings_.auto_scroll_speed = next;
        reader::save_settings(settings_path, settings_);
        auto_scroll_pill_until_ = sceKernelGetProcessTimeWide() + 2500000;
        notify("Auto-scroll speed: " + std::to_string(next) + "/10");
        redraw_ = true;
    }

    void App::tick_auto_scroll(std::uint64_t now)
    {
        if (!auto_scroll_active_ || auto_scroll_paused_ || screen_ != Screen::Reader ||
            lines_.empty() || reader_busy_ || quick_hud_open_ || !menu_.empty() ||
            feedback_active() || selecting_passage_ || ime_active_ || inspecting_)
        {
            auto_scroll_last_us_ = now;
            return;
        }
        if (!auto_scroll_last_us_ || now <= auto_scroll_last_us_)
        {
            auto_scroll_last_us_ = now;
            return;
        }
        const std::uint64_t dt_us = std::min<std::uint64_t>(now - auto_scroll_last_us_, 50000);
        auto_scroll_last_us_ = now;
        reading_last_activity_ = now;

        const int spd = std::max(reader::auto_scroll_speed_min,
                                 std::min(reader::auto_scroll_speed_max, settings_.auto_scroll_speed));
        if (is_two_column())
        {
            // Timed auto-spread-turn: 24s at speed 1 down to 4.2s at speed 10.
            const std::uint64_t interval_us = static_cast<std::uint64_t>((24.0f - (spd - 1) * 2.2f) * 1000000.0f);
            auto_scroll_turn_accum_us_ += dt_us;
            redraw_ = true;
            if (auto_scroll_turn_accum_us_ >= interval_us)
            {
                auto_scroll_turn_accum_us_ = 0;
                const auto end = visible_end();
                if (end < lines_.size())
                {
                    capture_turn_page();
                    top_ = end;
                    start_page_turn(true);
                    ++stats_.pages_turned;
                    stats_dirty_ = true;
                    save();
                }
                else
                {
                    const auto next_ch = chapter_ + 1;
                    const bool can_next = settings_.auto_scroll_auto_advance &&
                                          next_ch < publication_.chapters.size() &&
                                          (!publication_.online || (next_ch < offline_chapters_.size() && offline_chapters_[next_ch]));
                    if (can_next)
                    {
                        capture_turn_page();
                        ReaderTask opts;
                        opts.start_page_turn = true;
                        opts.turn_forward = true;
                        opts.count_page_turn = true;
                        start_chapter_load(next_ch, 0, false, {}, false, &opts);
                    }
                    else
                    {
                        stop_auto_scroll(true);
                        notify(chapter_ + 1 >= publication_.chapters.size() ? "Reached end of book." : "Reached end of chapter.");
                    }
                }
            }
            return;
        }

        // Smooth sub-pixel vertical auto-scroll in Single-Page and Portrait modes.
        const float px_per_sec = 10.0f + static_cast<float>(spd - 1) * 9.0f;
        auto_scroll_offset_px_ -= px_per_sec * (static_cast<float>(dt_us) / 1000000.0f);
        while (auto_scroll_offset_px_ <= -static_cast<float>(lines_[top_].height) && top_ + 1 < lines_.size())
        {
            auto_scroll_offset_px_ += static_cast<float>(lines_[top_].height);
            ++top_;
        }
        if (visible_end() >= lines_.size() && top_ + 1 >= lines_.size())
        {
            auto_scroll_offset_px_ = 0.0f;
            const auto next_ch = chapter_ + 1;
            const bool can_next = settings_.auto_scroll_auto_advance &&
                                  next_ch < publication_.chapters.size() &&
                                  (!publication_.online || (next_ch < offline_chapters_.size() && offline_chapters_[next_ch]));
            if (can_next)
            {
                ReaderTask opts;
                opts.count_page_turn = true;
                start_chapter_load(next_ch, 0, false, {}, false, &opts);
            }
            else
            {
                stop_auto_scroll(true);
                notify(chapter_ + 1 >= publication_.chapters.size() ? "Reached end of book." : "Reached end of chapter.");
            }
            return;
        }
        if (now >= auto_scroll_save_us_)
        {
            auto_scroll_save_us_ = now + 10000000;
            save();
        }
        redraw_ = true;
    }

    void App::draw_auto_scroll_bar() const
    {
        using namespace reader::visual;
        const int cw = canvas_width(), ch = canvas_height();
        const auto &t = active_theme();
        if (is_two_column())
        {
            const int spd = std::max(reader::auto_scroll_speed_min,
                                     std::min(reader::auto_scroll_speed_max, settings_.auto_scroll_speed));
            const float interval_us = (24.0f - (spd - 1) * 2.2f) * 1000000.0f;
            const float frac = std::max(0.f, std::min(1.f, static_cast<float>(auto_scroll_turn_accum_us_) / interval_us));
            const auto spread = reader::ui::book_spread_geometry(immersive_, settings_.margin);
            progress(spread.book.x + 16, spread.book.y + spread.book.height - 4, spread.book.width - 32, frac, 3);
        }
        const std::string label = auto_scroll_paused_
                                      ? ("Auto-scroll paused · " + std::to_string(settings_.auto_scroll_speed) + "/10")
                                      : ("Auto-scroll · " + std::to_string(settings_.auto_scroll_speed) + "/10");
        const int lw = fonts_.width(reader::FontRole::Heading, 17, label);
        const int pw = lw + 28;
        const int px = (cw - pw) / 2;
        const int py = (immersive_ ? (bottom_status_bar_visible() ? (ch - 68) : (ch - 36)) : (ch - 154)) + draw_y_offset_;
        if (py + 26 < 0 || py > 544)
            return;
        const unsigned bg = (t.surface & 0x00ffffffu) | (auto_scroll_paused_ ? 0xe0000000u : 0x9c000000u);
        pill(px, py, pw, 26, bg, auto_scroll_paused_ ? t.warning : t.accent);
        fonts_.draw(reader::FontRole::Heading, 17, px + 14, py + 19, t.text, label);
    }

    void App::load_book_annotations()
    {
        if (active_filename_.empty())
        {
            annotations_ = {};
            return;
        }
        annotations_ = reader::load_annotations(reader::annotations_path(progress_directory, active_filename_));
        reader::restore_annotations(publication_, annotations_);
    }

    bool App::save_book_annotations()
    {
        if (active_filename_.empty())
            return true;
        highlights_dirty_ = true;
        return reader::save_annotations(reader::annotations_path(progress_directory, active_filename_), annotations_);
    }

    int App::selection_screen_y(std::size_t offset) const
    {
        if (lines_.empty())
            return 0;
        if (is_two_column())
        {
            const auto spread = reader::ui::book_spread_geometry(immersive_, settings_.margin);
            const auto left_end = visible_end_single(top_);
            int by = spread.left_text.y;
            for (auto i = top_; i < left_end; ++i)
            {
                const std::size_t lend = lines_[i].offset + lines_[i].text.size();
                if (offset >= lines_[i].offset && offset <= lend)
                    return by + lines_[i].height / 2;
                by += lines_[i].height;
            }
            if (left_end < lines_.size() && !lines_[top_].standalone && !lines_[left_end].standalone)
            {
                const auto right_end = visible_end_single(left_end);
                by = spread.right_text.y;
                for (auto i = left_end; i < right_end; ++i)
                {
                    const std::size_t lend = lines_[i].offset + lines_[i].text.size();
                    if (offset >= lines_[i].offset && offset <= lend)
                        return by + lines_[i].height / 2;
                    by += lines_[i].height;
                }
            }
            return spread.left_text.y;
        }
        const auto window = reading_window();
        int by = window.y;
        for (auto i = window.first; i < window.end; ++i)
        {
            const std::size_t lend = lines_[i].offset + lines_[i].text.size();
            if (offset >= lines_[i].offset && offset <= lend)
                return by + lines_[i].height / 2;
            by += lines_[i].height;
        }
        return window.y;
    }

    bool App::dock_overlay_at_top(std::size_t offset) const
    {
        return selection_screen_y(offset) >= canvas_height() / 2;
    }

    int App::overlay_bar_y(std::size_t anchor_offset, int bar_h) const
    {
        if (dock_overlay_at_top(anchor_offset))
            return immersive_ ? 10 : 54;
        const int bottom_pad = bottom_status_bar_visible() ? 40 : 8;
        return canvas_height() - bar_h - bottom_pad;
    }

    std::uint64_t App::overlapping_annotation_id() const
    {
        if (annotations_.items.empty() || selection_end_ <= selection_begin_)
            return 0;
        std::uint64_t best_id = 0;
        std::size_t best_score = 0;
        for (const auto &ann : annotations_.items)
        {
            if (ann.chapter != chapter_ || ann.end <= selection_begin_ || ann.begin >= selection_end_)
                continue;
            const std::size_t lo = std::max(ann.begin, selection_begin_);
            const std::size_t hi = std::min(ann.end, selection_end_);
            std::size_t score = hi > lo ? (hi - lo) : 0;
            if (ann.begin == selection_begin_ && ann.end == selection_end_)
                return ann.id;
            if (selection_tap_offset_ >= ann.begin && selection_tap_offset_ < ann.end)
                score += 100000;
            if (score > best_score)
            {
                best_score = score;
                best_id = ann.id;
            }
        }
        return best_id;
    }

    void App::enter_passage_selection(std::size_t initial_offset, bool word_first)
    {
        if (screen_ != Screen::Reader || lines_.empty() || book_.text.empty())
            return;
        stop_auto_scroll(false);
        cancel_word_lookup();
        std::pair<std::size_t, std::size_t> bounds{0, 0};
        bool in_word_mode = word_first;
        if (word_first)
        {
            bounds = reader::dictionary::word_bounds_at(book_.text, initial_offset);
            if (bounds.second <= bounds.first)
            {
                bounds = reader::sentence_bounds_at(book_.text, initial_offset);
                in_word_mode = false;
            }
        }
        else
        {
            bounds = reader::sentence_bounds_at(book_.text, initial_offset);
        }
        if (bounds.second <= bounds.first)
        {
            notify("No selectable text on this page.");
            return;
        }
        selecting_passage_ = true;
        selection_word_mode_ = in_word_mode;
        selection_adjust_start_ = false;
        selection_tap_offset_ = initial_offset;
        selection_begin_ = bounds.first;
        selection_end_ = bounds.second;
        selection_color_ = std::max(0, std::min(reader::highlight_color_count - 1, settings_.highlight_default_color));
        if (const auto existing_id = overlapping_annotation_id())
        {
            if (const auto *existing = annotations_.find(existing_id))
                selection_color_ = std::max(0, std::min(reader::highlight_color_count - 1, existing->color));
        }
        redraw_ = true;
    }

    void App::toggle_selection_unit()
    {
        if (!selecting_passage_ || book_.text.empty())
            return;
        const std::size_t anchor = (selection_tap_offset_ >= selection_begin_ && selection_tap_offset_ < selection_end_)
                                       ? selection_tap_offset_
                                       : selection_begin_;
        if (selection_word_mode_)
        {
            const auto sb = reader::sentence_bounds_at(book_.text, anchor);
            if (sb.second > sb.first)
            {
                selection_begin_ = sb.first;
                selection_end_ = sb.second;
            }
            selection_word_mode_ = false;
            selection_adjust_start_ = false;
        }
        else
        {
            const auto wb = reader::dictionary::word_bounds_at(book_.text, anchor);
            if (wb.second > wb.first)
            {
                selection_begin_ = wb.first;
                selection_end_ = wb.second;
                selection_tap_offset_ = wb.first;
                selection_word_mode_ = true;
            }
        }
        play_sound(reader::sound::Effect::Focus);
        redraw_ = true;
    }

    void App::cancel_passage_selection()
    {
        if (!selecting_passage_)
            return;
        selecting_passage_ = false;
        selection_adjust_start_ = false;
        redraw_ = true;
    }

    void App::commit_passage_selection(bool open_note_ime)
    {
        if (!selecting_passage_ || selection_end_ <= selection_begin_)
        {
            cancel_passage_selection();
            return;
        }
        // If an existing highlight already covers the exact same span, update it instead of duplicating.
        for (auto &existing : annotations_.items)
        {
            if (existing.chapter == chapter_ && existing.begin == selection_begin_ && existing.end == selection_end_)
            {
                const int prev_color = existing.color;
                existing.color = selection_color_;
                selecting_passage_ = false;
                settings_.highlight_default_color = selection_color_;
                previous_settings_.highlight_default_color = selection_color_;
                reader::save_settings(settings_path, settings_);
                if (!save_book_annotations())
                {
                    existing.color = prev_color;
                    message_ = "Could not update highlight. Check storage.";
                    return;
                }
                active_annotation_id_ = existing.id;
                play_sound(reader::sound::Effect::Bookmark);
                if (open_note_ime)
                    open_keyboard(KeyboardPurpose::HighlightNote,
                                  existing.note.empty() ? u"Add note to highlight" : u"Edit highlight note",
                                  existing.note);
                else
                    notify("Highlight updated.");
                redraw_ = true;
                return;
            }
        }
        reader::Annotation ann;
        ann.chapter = chapter_;
        ann.chapter_id = (publication_.online && chapter_ < publication_.chapters.size()) ? publication_.chapters[chapter_].path : "";
        ann.begin = selection_begin_;
        ann.end = selection_end_;
        ann.color = selection_color_;
        ann.quote = reader::extract_excerpt(book_.text, ann.begin, ann.end);
        const auto now = std::time(nullptr);
        ann.created_at = now > 0 ? static_cast<std::uint64_t>(now) : 0;
        const auto id = annotations_.add(std::move(ann));
        selecting_passage_ = false;
        if (!id)
        {
            message_ = "This book has reached the 256 highlight limit.";
            return;
        }
        settings_.highlight_default_color = selection_color_;
        previous_settings_.highlight_default_color = selection_color_;
        reader::save_settings(settings_path, settings_);
        if (!save_book_annotations())
        {
            annotations_.remove(id);
            message_ = "Could not save highlight. Check storage.";
            return;
        }
        active_annotation_id_ = id;
        play_sound(reader::sound::Effect::Bookmark);
        if (open_note_ime)
            open_keyboard(KeyboardPurpose::HighlightNote, u"Add note to highlight");
        else
            notify("Passage highlighted.");
        redraw_ = true;
    }

    bool App::input_passage_selection(unsigned pressed)
    {
        if (!pressed)
            return true;
        if (pressed & SCE_CTRL_CIRCLE)
        {
            cancel_passage_selection();
            return true;
        }
        if (pressed & SCE_CTRL_CROSS)
        {
            commit_passage_selection(false);
            return true;
        }
        if (pressed & SCE_CTRL_TRIANGLE)
        {
            commit_passage_selection(true);
            return true;
        }
        if (pressed & SCE_CTRL_SQUARE)
        {
            selection_color_ = (selection_color_ + 1) % reader::highlight_color_count;
            play_sound(reader::sound::Effect::Focus);
            redraw_ = true;
            return true;
        }
        if (pressed & SCE_CTRL_START)
        {
            toggle_selection_unit();
            return true;
        }
        if (pressed & SCE_CTRL_SELECT)
        {
            const std::size_t off = (selection_tap_offset_ >= selection_begin_ && selection_tap_offset_ < selection_end_)
                                        ? selection_tap_offset_
                                        : selection_begin_;
            const auto wb = reader::dictionary::word_bounds_at(book_.text, off);
            cancel_passage_selection();
            if (wb.second > wb.first)
                lookup_word(book_.text.substr(wb.first, wb.second - wb.first), wb.first, wb.second);
            else
                notify("No word found to look up.");
            return true;
        }
        if (pressed & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER))
        {
            if (selection_word_mode_)
            {
                toggle_selection_unit();
                selection_adjust_start_ = (pressed & SCE_CTRL_LTRIGGER) != 0;
            }
            else
            {
                selection_adjust_start_ = (pressed & SCE_CTRL_LTRIGGER) != 0;
                play_sound(reader::sound::Effect::Focus);
            }
            redraw_ = true;
            return true;
        }
        if (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))
        {
            const bool forward = (pressed & SCE_CTRL_RIGHT) != 0;
            if (selection_word_mode_)
            {
                std::size_t probe = forward ? selection_end_ : selection_begin_;
                if (forward)
                {
                    while (probe < book_.text.size())
                    {
                        const auto wb = reader::dictionary::word_bounds_at(book_.text, probe);
                        if (wb.second > wb.first && wb.first >= selection_end_)
                        {
                            selection_begin_ = wb.first;
                            selection_end_ = wb.second;
                            selection_tap_offset_ = wb.first;
                            break;
                        }
                        const auto nxt = reader::step_word_boundary(book_.text, probe, true);
                        if (nxt <= probe)
                            break;
                        probe = nxt;
                    }
                }
                else if (probe > 0)
                {
                    const std::size_t prev = reader::step_word_boundary(book_.text, probe, false);
                    const auto wb = reader::dictionary::word_bounds_at(book_.text, prev);
                    if (wb.second > wb.first)
                    {
                        selection_begin_ = wb.first;
                        selection_end_ = wb.second;
                        selection_tap_offset_ = wb.first;
                    }
                }
            }
            else if (selection_adjust_start_)
            {
                const auto next = reader::step_word_boundary(book_.text, selection_begin_, forward);
                if (next < selection_end_)
                    selection_begin_ = next;
            }
            else
            {
                const auto next = reader::step_word_boundary(book_.text, selection_end_, forward);
                if (next > selection_begin_)
                    selection_end_ = next;
            }
            redraw_ = true;
            return true;
        }
        if (pressed & (SCE_CTRL_UP | SCE_CTRL_DOWN))
        {
            const bool down = (pressed & SCE_CTRL_DOWN) != 0;
            const std::size_t cur_off = selection_word_mode_ ? selection_begin_
                                        : selection_adjust_start_ ? selection_begin_
                                                                  : (selection_end_ > 0 ? selection_end_ - 1 : 0);
            const std::size_t blk = reader::block_at_offset(lines_, cur_off);
            const std::size_t target = down ? std::min(lines_.size() - 1, blk + 1) : (blk > 0 ? blk - 1 : 0);
            if (selection_word_mode_)
            {
                const std::size_t col_in_line = cur_off >= lines_[blk].offset ? (cur_off - lines_[blk].offset) : 0;
                const std::size_t cand = lines_[target].offset + std::min(col_in_line, lines_[target].text.size());
                auto wb = reader::dictionary::word_bounds_at(book_.text, cand);
                if (wb.second <= wb.first)
                    wb = reader::dictionary::word_bounds_at(book_.text, lines_[target].offset);
                if (wb.second > wb.first)
                {
                    selection_begin_ = wb.first;
                    selection_end_ = wb.second;
                    selection_tap_offset_ = wb.first;
                }
            }
            else if (selection_adjust_start_)
            {
                const std::size_t cand = lines_[target].offset;
                if (cand < selection_end_)
                    selection_begin_ = cand;
            }
            else
            {
                const std::size_t cand = lines_[target].offset + lines_[target].text.size();
                if (cand > selection_begin_)
                    selection_end_ = cand;
            }
            redraw_ = true;
            return true;
        }
        return true;
    }

    App::SelectionBarLayout App::passage_selection_bar_layout() const
    {
        SelectionBarLayout layout;
        const int cw = canvas_width();
        const bool portrait = is_portrait();
        const int bar_h = 78;
        const int bar_x = 16;
        const int bar_w = cw - 32;
        const int bar_y = overlay_bar_y(selection_begin_, bar_h);
        layout.box = {bar_x, bar_y, bar_w, bar_h};
        layout.overlap_id = overlapping_annotation_id();

        // Top row: [Word | Sentence] segmented toggle | (optional handle badge) | ... | 4 color swatches
        const int top_y = bar_y + 6;
        const int top_h = 24;
        const int toggle_w = portrait ? 136 : 152;
        const int word_w = toggle_w * 42 / 100;
        layout.unit_word = {bar_x + 10, top_y, word_w, top_h};
        layout.unit_sentence = {bar_x + 10 + word_w, top_y, toggle_w - word_w, top_h};

        if (!selection_word_mode_)
            layout.handle_toggle = {bar_x + 10 + toggle_w + 8, top_y, portrait ? 78 : 92, top_h};

        const int swatch_step = 26;
        const int swatches_right = bar_x + bar_w - 10;
        const int swatches_left = swatches_right - reader::highlight_color_count * swatch_step;
        for (int i = 0; i < reader::highlight_color_count; ++i)
            layout.swatches[i] = {swatches_left + i * swatch_step, top_y - 1, swatch_step, top_h + 2};

        // Bottom row: Action pills (4 normally, 5 when overlapping an existing highlight)
        if (layout.overlap_id)
        {
            layout.action_count = 5;
            layout.action_ids[0] = 0; // Define
            layout.action_ids[1] = 1; // Note
            layout.action_ids[2] = 2; // Highlight / Update
            layout.action_ids[3] = 3; // Delete
            layout.action_ids[4] = 4; // Cancel
        }
        else
        {
            layout.action_count = 4;
            layout.action_ids[0] = 0; // Define
            layout.action_ids[1] = 1; // Note
            layout.action_ids[2] = 2; // Highlight
            layout.action_ids[3] = 4; // Cancel
        }
        const int pills_x = bar_x + 10;
        const int pills_w = bar_w - 20;
        const int gap = 6;
        const int pw = (pills_w - gap * (layout.action_count - 1)) / layout.action_count;
        const int pills_y = bar_y + 36;
        const int pills_h = 34;
        for (int i = 0; i < layout.action_count; ++i)
            layout.actions[i] = {pills_x + i * (pw + gap), pills_y, pw, pills_h};

        return layout;
    }

    bool App::gesture_passage_selection(const reader::controls::Gesture &gesture)
    {
        using reader::controls::GestureKind;
        if (gesture.kind != GestureKind::Tap && gesture.kind != GestureKind::Drag)
            return true;
        const int x = static_cast<int>(gesture.x), y = static_cast<int>(gesture.y);
        const auto layout = passage_selection_bar_layout();
        if (layout.box.contains(x, y))
        {
            if (gesture.kind != GestureKind::Tap)
                return true;
            if (layout.unit_word.contains(x, y))
            {
                if (!selection_word_mode_)
                    toggle_selection_unit();
                redraw_ = true;
                return true;
            }
            if (layout.unit_sentence.contains(x, y))
            {
                if (selection_word_mode_)
                    toggle_selection_unit();
                redraw_ = true;
                return true;
            }
            if (!selection_word_mode_ && layout.handle_toggle.contains(x, y))
            {
                selection_adjust_start_ = !selection_adjust_start_;
                play_sound(reader::sound::Effect::Focus);
                redraw_ = true;
                return true;
            }
            for (int c = 0; c < reader::highlight_color_count; ++c)
            {
                if (layout.swatches[c].contains(x, y))
                {
                    selection_color_ = c;
                    play_sound(reader::sound::Effect::Focus);
                    redraw_ = true;
                    return true;
                }
            }
            for (int i = 0; i < layout.action_count; ++i)
            {
                if (!layout.actions[i].contains(x, y))
                    continue;
                const int act = layout.action_ids[i];
                if (act == 0)
                {
                    const std::size_t off = (selection_tap_offset_ >= selection_begin_ && selection_tap_offset_ < selection_end_)
                                                ? selection_tap_offset_
                                                : selection_begin_;
                    const auto wb = reader::dictionary::word_bounds_at(book_.text, off);
                    cancel_passage_selection();
                    if (wb.second > wb.first)
                        lookup_word(book_.text.substr(wb.first, wb.second - wb.first), wb.first, wb.second);
                    else
                        notify("No word found to look up.");
                }
                else if (act == 1)
                    commit_passage_selection(true);
                else if (act == 2)
                    commit_passage_selection(false);
                else if (act == 3 && layout.overlap_id)
                {
                    const auto del_id = layout.overlap_id;
                    cancel_passage_selection();
                    if (annotations_.remove(del_id) && save_book_annotations())
                    {
                        if (active_annotation_id_ == del_id)
                            active_annotation_id_ = 0;
                        if (pending_delete_annotation_id_ == del_id)
                            pending_delete_annotation_id_ = 0;
                        play_sound(reader::sound::Effect::Confirm);
                        notify("Highlight deleted.");
                    }
                    else
                        message_ = "Could not delete highlight. Check storage.";
                }
                else if (act == 4)
                    cancel_passage_selection();
                redraw_ = true;
                return true;
            }
            return true;
        }
        const std::size_t off = offset_at_point(x, y);
        if (off < book_.text.size())
        {
            if (selection_word_mode_)
            {
                const auto wb = reader::dictionary::word_bounds_at(book_.text, off);
                if (wb.second > wb.first)
                {
                    selection_begin_ = wb.first;
                    selection_end_ = wb.second;
                    selection_tap_offset_ = wb.first;
                }
            }
            else
            {
                const auto wb = reader::dictionary::word_bounds_at(book_.text, off);
                const std::size_t b_start = wb.second > wb.first ? wb.first : off;
                const std::size_t b_end = wb.second > wb.first ? wb.second : std::min(book_.text.size(), off + 1);
                if (selection_adjust_start_)
                {
                    if (b_start < selection_end_)
                        selection_begin_ = b_start;
                }
                else
                {
                    if (b_end > selection_begin_)
                        selection_end_ = b_end;
                    else if (b_start < selection_begin_)
                        selection_begin_ = b_start;
                }
            }
            redraw_ = true;
        }
        return true;
    }

    void App::draw_passage_selection_bar() const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        const auto layout = passage_selection_bar_layout();
        const int bar_x = layout.box.x;
        const int bar_y = layout.box.y + draw_y_offset_;
        const int bar_w = layout.box.width;
        const int bar_h = layout.box.height;
        if (bar_y + bar_h < 0 || bar_y > 544)
            return;

        card(bar_x, bar_y, bar_w, bar_h, CardStyle::Elevated, false, 10);

        // Top row: [Word | Sentence] segmented toggle
        const int seg_x = layout.unit_word.x;
        const int seg_y = layout.unit_word.y + draw_y_offset_;
        const int seg_w = layout.unit_word.width + layout.unit_sentence.width;
        const int seg_h = layout.unit_word.height;
        rounded(seg_x, seg_y, seg_w, seg_h, t.surface, seg_h / 2);
        const auto &active_seg = selection_word_mode_ ? layout.unit_word : layout.unit_sentence;
        pill(active_seg.x, seg_y, active_seg.width, seg_h, t.accent_soft, t.accent, true);
        const auto draw_seg_lbl = [&](const reader::ui::Rect &r, const std::string &lbl, bool active)
        {
            const auto role = active ? reader::FontRole::Heading : reader::FontRole::Interface;
            const int tw = fonts_.width(role, 15, lbl);
            fonts_.draw(role, 15, r.x + (r.width - tw) / 2, seg_y + 17, active ? t.text : t.muted, lbl);
        };
        draw_seg_lbl(layout.unit_word, "Word", selection_word_mode_);
        draw_seg_lbl(layout.unit_sentence, "Sentence", !selection_word_mode_);

        // Optional Sentence-mode active handle pill (◀ Start / End ▶)
        int preview_left = seg_x + seg_w + 10;
        if (!selection_word_mode_ && layout.handle_toggle.width > 0)
        {
            const int hx = layout.handle_toggle.x;
            const int hy = layout.handle_toggle.y + draw_y_offset_;
            const int hw = layout.handle_toggle.width;
            const int hh = layout.handle_toggle.height;
            pill(hx, hy, hw, hh, t.surface_raised, t.border, false);
            const std::string hlbl = selection_adjust_start_ ? "< Start" : "End >";
            const int htw = fonts_.width(reader::FontRole::Heading, 14, hlbl);
            fonts_.draw(reader::FontRole::Heading, 14, hx + (hw - htw) / 2, hy + 16, t.accent, hlbl);
            preview_left = hx + hw + 10;
        }

        // 4 inline highlight color swatches at top-right
        int preview_right = layout.swatches[0].x - 8;
        if (!is_portrait())
        {
            const int sq_w = static_cast<int>(controller_icon_width(ControllerButton::Square) * 0.58f);
            controller_icon_scaled(ControllerButton::Square, layout.swatches[0].x - sq_w - 6, seg_y + seg_h / 2, 0.58f, t.muted);
            preview_right = layout.swatches[0].x - sq_w - 14;
        }
        for (int c = 0; c < reader::highlight_color_count; ++c)
        {
            const auto &sr = layout.swatches[c];
            const bool active = c == selection_color_;
            const unsigned col = highlight_accent_color(static_cast<reader::HighlightColor>(c));
            color_swatch(sr.x + sr.width / 2, seg_y + seg_h / 2, active ? 8 : 6, col, t.text, active);
        }

        // Middle selection preview text (when room permits)
        const int preview_w = preview_right - preview_left;
        if (preview_w >= 64 && selection_end_ > selection_begin_ && selection_end_ <= book_.text.size())
        {
            std::string snippet = reader::extract_excerpt(book_.text, selection_begin_, selection_end_, 64);
            std::string preview = "\"" + snippet + "\"";
            if (layout.overlap_id)
                preview += " · Saved";
            const std::string fitted = fit(preview, 0.62f, preview_w, reader::FontRole::Interface);
            fonts_.draw(reader::FontRole::Interface, 15, preview_left, seg_y + 17, t.muted, fitted);
        }

        // Bottom row: Action pills with Vita controller icons
        const bool portrait = is_portrait();
        const auto *overlap_ann = layout.overlap_id ? annotations_.find(layout.overlap_id) : nullptr;
        const bool exact_overlap = overlap_ann && overlap_ann->begin == selection_begin_ && overlap_ann->end == selection_end_;
        for (int i = 0; i < layout.action_count; ++i)
        {
            const auto &r = layout.actions[i];
            const int px = r.x;
            const int py = r.y + draw_y_offset_;
            const int pw = r.width;
            const int ph = r.height;
            const int act = layout.action_ids[i];

            std::string lbl;
            ControllerButton btn = ControllerButton::None;
            bool primary = false;
            bool danger = false;
            if (act == 0)
            {
                lbl = "Define";
                btn = ControllerButton::Select;
            }
            else if (act == 1)
            {
                lbl = (exact_overlap && !overlap_ann->note.empty() && !portrait) ? "Edit Note" : "Note";
                btn = ControllerButton::Triangle;
            }
            else if (act == 2)
            {
                lbl = exact_overlap ? "Update" : "Highlight";
                btn = ControllerButton::Cross;
                primary = true;
            }
            else if (act == 3)
            {
                lbl = "Delete";
                danger = true;
            }
            else
            {
                lbl = "Cancel";
                btn = ControllerButton::Circle;
            }

            const unsigned fill = primary ? t.accent_soft
                                          : danger ? mix(t.surface_raised, t.warning, 0.28f)
                                                   : t.surface_raised;
            const unsigned rim = primary ? t.accent
                                         : danger ? t.warning
                                                  : (act == 0 && selection_word_mode_ ? t.accent : t.border);
            const unsigned text_col = primary ? t.text : danger ? t.warning : (act == 0 && selection_word_mode_ ? t.text : t.muted);
            pill(px, py, pw, ph, fill, rim, primary || danger);

            const unsigned font_px = portrait ? 16 : 17;
            const float icon_scale = btn == ControllerButton::Select ? 0.68f : 0.66f;
            const int icon_w = btn != ControllerButton::None ? static_cast<int>(controller_icon_width(btn) * icon_scale) : 0;
            const int icon_gap = icon_w > 0 ? 6 : 0;
            const int text_w = fonts_.width(reader::FontRole::Heading, font_px, lbl);
            const bool show_icon = icon_w > 0 && (icon_w + icon_gap + text_w + 10 <= pw);
            const int total_w = (show_icon ? icon_w + icon_gap : 0) + std::min(text_w, pw - 10);
            int draw_x = px + (pw - total_w) / 2;
            if (show_icon)
            {
                controller_icon_scaled(btn, draw_x, py + ph / 2, icon_scale, text_col);
                if (btn == ControllerButton::Select || btn == ControllerButton::Start ||
                    btn == ControllerButton::L || btn == ControllerButton::R)
                {
                    const std::string key_word = btn == ControllerButton::Select ? "SELECT"
                                                 : btn == ControllerButton::Start ? "START"
                                                 : btn == ControllerButton::L     ? "L"
                                                                                  : "R";
                    const int kw = fonts_.width(reader::FontRole::Heading, 12, key_word);
                    fonts_.draw(reader::FontRole::Heading, 12, draw_x + (icon_w - kw) / 2, py + ph / 2 + 4,
                                color(255, 255, 255), key_word);
                }
                draw_x += icon_w + icon_gap;
            }
            const std::string fitted = fit(lbl, font_px / 26.f, std::max(16, pw - (show_icon ? icon_w + icon_gap + 10 : 10)), reader::FontRole::Heading);
            fonts_.draw(reader::FontRole::Heading, font_px, draw_x, py + ph / 2 + 6, text_col, fitted);
        }
    }

    int App::line_x_at_byte(const reader::LayoutBlock &line, int left_x, int max_width, std::size_t byte_in_line) const
    {
        const auto role = reading_font();
        const unsigned pixels = reading_pixels();
        byte_in_line = std::min(byte_in_line, line.text.size());
        struct StyledRun
        {
            std::string text;
            reader::FontStyle fstyle;
        };
        std::vector<StyledRun> runs;
        std::size_t at = 0;
        auto span = std::lower_bound(book_.styles.begin(), book_.styles.end(), line.offset,
                                     [](const reader::StyleSpan &value, std::size_t offset)
                                     { return value.end <= offset; });
        while (at < line.text.size())
        {
            const auto absolute = line.offset + at;
            while (span != book_.styles.end() && span->end <= absolute)
                ++span;
            unsigned style = reader::Plain;
            auto end = line.text.size();
            if (span != book_.styles.end())
            {
                if (span->begin <= absolute)
                {
                    style = span->style;
                    end = std::min(end, span->end - line.offset);
                }
                else
                    end = std::min(end, span->begin - line.offset);
            }
            runs.push_back({line.text.substr(at, end - at), font_style_for(style)});
            at = end;
        }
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
        int cx = left_x + line.indent;
        std::size_t cursor = 0;
        int sp_idx = 0;
        const int base_extra = (slack > 0 && space_count > 0) ? slack / space_count : 0;
        const int rem = (slack > 0 && space_count > 0) ? slack % space_count : 0;
        for (const auto &run : runs)
        {
            if (cursor >= byte_in_line)
                break;
            const std::size_t take = std::min(run.text.size(), byte_in_line - cursor);
            if (slack > 0)
            {
                std::size_t p = 0;
                while (p < take)
                {
                    if (run.text[p] == ' ')
                    {
                        cx += fonts_.width(role, pixels, " ", run.fstyle) + base_extra + (sp_idx < rem ? 1 : 0);
                        ++sp_idx;
                        ++p;
                    }
                    else
                    {
                        const auto ns = run.text.find(' ', p);
                        const auto se = std::min(take, ns == std::string::npos ? run.text.size() : ns);
                        cx += fonts_.width(role, pixels, run.text.substr(p, se - p), run.fstyle);
                        p = se;
                    }
                }
            }
            else
            {
                cx += fonts_.width(role, pixels, run.text.substr(0, take), run.fstyle);
            }
            cursor += run.text.size();
        }
        return cx;
    }

    std::size_t App::line_byte_at_x(const reader::LayoutBlock &line, int left_x, int max_width, int x) const
    {
        if (line.text.empty())
            return 0;
        const int base_x = left_x + line.indent;
        if (x <= base_x)
            return 0;
        // Walk UTF-8 codepoint boundaries and find the glyph spanning x.
        std::size_t pos = 0;
        int prev_x = base_x;
        while (pos < line.text.size())
        {
            std::size_t next = pos + 1;
            const unsigned char lead = static_cast<unsigned char>(line.text[pos]);
            if ((lead & 0xe0u) == 0xc0u)
                next = std::min(line.text.size(), pos + 2);
            else if ((lead & 0xf0u) == 0xe0u)
                next = std::min(line.text.size(), pos + 3);
            else if ((lead & 0xf8u) == 0xf0u)
                next = std::min(line.text.size(), pos + 4);
            const int next_x = line_x_at_byte(line, left_x, max_width, next);
            if (x < next_x)
                return pos;
            prev_x = next_x;
            pos = next;
        }
        (void)prev_x;
        return line.text.size();
    }

    std::size_t App::offset_at_point(int x, int y) const
    {
        if (lines_.empty())
            return 0;
        if (is_two_column())
        {
            const auto spread = reader::ui::book_spread_geometry(immersive_, settings_.margin);
            const auto left_end = visible_end_single(top_);
            const bool right_col = x >= spread.spine_x && left_end < lines_.size() && !lines_[top_].standalone && !lines_[left_end].standalone;
            const auto start = right_col ? left_end : top_;
            const auto end = right_col ? visible_end_single(left_end) : left_end;
            const auto &col = right_col ? spread.right_text : spread.left_text;
            int by = col.y;
            for (auto i = start; i < end; ++i)
            {
                if (y >= by && y < by + lines_[i].height && lines_[i].illustration == reader::no_illustration && !lines_[i].text.empty())
                    return lines_[i].offset + line_byte_at_x(lines_[i], col.x, col.width, x);
                by += lines_[i].height;
            }
            return lines_[start].offset;
        }
        const auto window = reading_window();
        const int rl = reading_left(), rw = reading_width();
        int by = window.y;
        for (auto i = window.first; i < window.end; ++i)
        {
            if (y >= by && y < by + lines_[i].height && lines_[i].illustration == reader::no_illustration && !lines_[i].text.empty())
                return lines_[i].offset + line_byte_at_x(lines_[i], rl, rw, x);
            by += lines_[i].height;
        }
        return lines_[top_].offset;
    }

    std::uint64_t App::annotation_at_point(int x, int y) const
    {
        if (annotations_.items.empty() || lines_.empty())
            return 0;
        auto check_column = [&](std::size_t start, std::size_t end, int col_left, int col_width, int col_top) -> std::uint64_t
        {
            int by = col_top;
            for (auto i = start; i < end; ++i)
            {
                const auto &line = lines_[i];
                if (y >= by && y < by + line.height)
                {
                    if (line.illustration != reader::no_illustration || line.text.empty())
                        return 0;
                    const std::size_t line_begin = line.offset;
                    const std::size_t line_end = line.offset + line.text.size();
                    for (const auto &ann : annotations_.items)
                    {
                        if (ann.chapter != chapter_ || ann.end <= line_begin || ann.begin >= line_end)
                            continue;
                        const std::size_t lo = ann.begin > line_begin ? ann.begin - line_begin : 0;
                        const std::size_t hi = std::min(line.text.size(), ann.end - line_begin);
                        if (hi <= lo)
                            continue;
                        const int x0 = line_x_at_byte(line, col_left, col_width, lo);
                        const int x1 = line_x_at_byte(line, col_left, col_width, hi);
                        if (x1 > x0 && x >= x0 - 6 && x <= x1 + 10)
                            return ann.id;
                    }
                    return 0;
                }
                by += line.height;
            }
            return 0;
        };
        if (is_two_column())
        {
            const auto spread = reader::ui::book_spread_geometry(immersive_, settings_.margin);
            const auto left_end = visible_end_single(top_);
            const bool right_col = x >= spread.spine_x && left_end < lines_.size() && !lines_[top_].standalone && !lines_[left_end].standalone;
            if (right_col)
                return check_column(left_end, visible_end_single(left_end), spread.right_text.x, spread.right_text.width, spread.right_text.y);
            return check_column(top_, left_end, spread.left_text.x, spread.left_text.width, spread.left_text.y);
        }
        const auto window = reading_window();
        return check_column(window.first, window.end, reading_left(), reading_width(), window.y);
    }

    // ---- Compact On-Screen TTS Mini-Player ----

    void App::draw_tts_mini_player() const
    {
        using namespace reader::visual;
        using reader::ui::TtsMiniPlayer;
        const bool portrait = is_portrait();
        const bool bot_status = bottom_status_bar_visible();
        auto box = TtsMiniPlayer::box(portrait, immersive_, bot_status);
        box.y += draw_y_offset_;
        if (box.y + box.height < 0 || box.y > 544)
            return;
        const auto &t = active_theme();
        const bool paused = speech_seen_ == reader::speech::State::Paused;
        const unsigned bg = (t.surface & 0x00ffffffu) | 0xe6000000u;
        pill(box.x, box.y, box.width, box.height, bg, paused ? t.warning : t.accent, true);

        const auto draw_btn = [&](int idx, const std::string &lbl, bool primary = false)
        {
            auto r = TtsMiniPlayer::button(idx, portrait, immersive_, bot_status);
            r.y += draw_y_offset_;
            const unsigned fill = primary ? (paused ? mix(t.surface, t.warning, 0.35f) : t.accent_soft)
                                          : (t.surface_raised & 0x00ffffffu) | 0xcc000000u;
            rounded(r.x, r.y, r.width, r.height, fill, r.height / 2);
            const int tw = fonts_.width(reader::FontRole::Heading, 18, lbl);
            fonts_.draw(reader::FontRole::Heading, 18, r.x + (r.width - tw) / 2, r.y + r.height / 2 + 6,
                        primary ? t.text : t.muted, lbl);
        };

        draw_btn(0, "<<");
        draw_btn(1, paused ? "Play" : "||", true);
        draw_btn(2, ">>");

        std::string speed_lbl = std::to_string(settings_.speech_rate) + " wpm";
        if (speech_deadline_)
        {
            const auto now = sceKernelGetProcessTimeWide();
            const std::uint64_t rem_min = speech_deadline_ > now ? ((speech_deadline_ - now + 59999999ULL) / 60000000ULL) : 0;
            speed_lbl += " · " + std::to_string(rem_min) + "m";
        }
        draw_btn(3, speed_lbl);
        draw_btn(4, "X");
    }

    bool App::gesture_tts_mini_player(const reader::controls::Gesture &gesture)
    {
        if (speech_seen_ != reader::speech::State::Speaking && speech_seen_ != reader::speech::State::Paused)
            return false;
        const bool portrait = is_portrait();
        const bool bot_status = bottom_status_bar_visible();
        const int x = static_cast<int>(gesture.x), y = static_cast<int>(gesture.y);
        const int sx = gesture.start_x < 0 ? x : static_cast<int>(gesture.start_x);
        const int sy = gesture.start_y < 0 ? y : static_cast<int>(gesture.start_y);
        const auto box = reader::ui::TtsMiniPlayer::box(portrait, immersive_, bot_status);
        if (!box.contains(x, y) || !box.contains(sx, sy))
            return false;
        for (int i = 0; i < reader::ui::TtsMiniPlayer::button_count; ++i)
        {
            const auto r = reader::ui::TtsMiniPlayer::button(i, portrait, immersive_, bot_status);
            if (!r.contains(x, y))
                continue;
            play_sound(reader::sound::Effect::Confirm);
            if (i == 0)
                skip_speech_sentence(false);
            else if (i == 1)
                speech_.pause(speech_seen_ == reader::speech::State::Speaking);
            else if (i == 2)
                skip_speech_sentence(true);
            else if (i == 3)
            {
                static const int rates[] = {125, 150, 175, 200, 225, 250, 300};
                int next_rate = rates[0];
                for (int rval : rates)
                {
                    if (rval > settings_.speech_rate)
                    {
                        next_rate = rval;
                        break;
                    }
                }
                settings_.speech_rate = next_rate;
                previous_settings_.speech_rate = next_rate;
                speech_.rate(next_rate);
                reader::save_settings(settings_path, settings_);
                notify("TTS speed: " + std::to_string(next_rate) + " wpm");
            }
            else if (i == 4)
            {
                speech_.stop();
                speech_deadline_ = 0;
                speech_seen_ = reader::speech::State::Idle;
                speech_active_begin_ = speech_active_end_ = 0;
                save();
                notify("Narration stopped.");
            }
            redraw_ = true;
            return true;
        }
        return true;
    }

    // ---- Reader Word Lookup & Hybrid Dictionary Card ----

    void App::enter_word_lookup(std::size_t initial_offset)
    {
        if (screen_ != Screen::Reader || lines_.empty() || book_.text.empty())
            return;
        stop_auto_scroll(false);
        cancel_passage_selection();
        close_quick_hud(true);
        const auto wb = reader::dictionary::word_bounds_at(book_.text, initial_offset);
        if (wb.second <= wb.first)
        {
            open_keyboard(KeyboardPurpose::DictionarySearch, u"Look up word in dictionary");
            return;
        }
        word_lookup_mode_ = true;
        word_lookup_begin_ = wb.first;
        word_lookup_end_ = wb.second;
        redraw_ = true;
    }

    void App::cancel_word_lookup()
    {
        if (!word_lookup_mode_)
            return;
        word_lookup_mode_ = false;
        word_lookup_begin_ = word_lookup_end_ = 0;
        redraw_ = true;
    }

    bool App::input_word_lookup(unsigned pressed)
    {
        if (!pressed)
            return true;
        if (pressed & SCE_CTRL_CIRCLE)
        {
            play_sound(reader::sound::Effect::Back);
            cancel_word_lookup();
            return true;
        }
        if (pressed & SCE_CTRL_CROSS)
        {
            if (word_lookup_end_ > word_lookup_begin_ && word_lookup_end_ <= book_.text.size())
            {
                const std::size_t ab = word_lookup_begin_, ae = word_lookup_end_;
                const std::string word = book_.text.substr(ab, ae - ab);
                cancel_word_lookup();
                lookup_word(word, ab, ae);
            }
            return true;
        }
        if (pressed & SCE_CTRL_SQUARE)
        {
            const std::string seed = (word_lookup_end_ > word_lookup_begin_ && word_lookup_end_ <= book_.text.size())
                                         ? book_.text.substr(word_lookup_begin_, word_lookup_end_ - word_lookup_begin_)
                                         : std::string{};
            cancel_word_lookup();
            open_keyboard(KeyboardPurpose::DictionarySearch, u"Look up word in dictionary", seed);
            return true;
        }
        if (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))
        {
            const bool forward = (pressed & SCE_CTRL_RIGHT) != 0;
            std::size_t probe = forward ? word_lookup_end_ : word_lookup_begin_;
            if (forward)
            {
                while (probe < book_.text.size())
                {
                    const auto wb = reader::dictionary::word_bounds_at(book_.text, probe);
                    if (wb.second > wb.first && wb.first >= word_lookup_end_)
                    {
                        word_lookup_begin_ = wb.first;
                        word_lookup_end_ = wb.second;
                        break;
                    }
                    probe = reader::step_word_boundary(book_.text, probe, true);
                    if (probe <= word_lookup_end_)
                        break;
                }
            }
            else if (probe > 0)
            {
                const std::size_t prev = reader::step_word_boundary(book_.text, probe, false);
                const auto wb = reader::dictionary::word_bounds_at(book_.text, prev);
                if (wb.second > wb.first)
                {
                    word_lookup_begin_ = wb.first;
                    word_lookup_end_ = wb.second;
                }
            }
            play_sound(reader::sound::Effect::Focus);
            redraw_ = true;
            return true;
        }
        if (pressed & (SCE_CTRL_UP | SCE_CTRL_DOWN))
        {
            const bool down = (pressed & SCE_CTRL_DOWN) != 0;
            const std::size_t blk = reader::block_at_offset(lines_, word_lookup_begin_);
            const std::size_t target = down ? std::min(lines_.size() - 1, blk + 1) : (blk > 0 ? blk - 1 : 0);
            const auto wb = reader::dictionary::word_bounds_at(book_.text, lines_[target].offset);
            if (wb.second > wb.first)
            {
                word_lookup_begin_ = wb.first;
                word_lookup_end_ = wb.second;
            }
            play_sound(reader::sound::Effect::Focus);
            redraw_ = true;
            return true;
        }
        return true;
    }

    bool App::gesture_word_lookup(const reader::controls::Gesture &gesture)
    {
        using reader::controls::GestureKind;
        if (gesture.kind != GestureKind::Tap)
            return true;
        const int x = static_cast<int>(gesture.x), y = static_cast<int>(gesture.y);
        const int cw = canvas_width();
        const int bar_h = 60;
        const int bar_top = overlay_bar_y(word_lookup_begin_);
        if (y >= bar_top && y < bar_top + bar_h)
        {
            if (x < cw / 3)
            {
                if (word_lookup_end_ > word_lookup_begin_)
                {
                    const std::size_t ab = word_lookup_begin_, ae = word_lookup_end_;
                    const std::string word = book_.text.substr(ab, ae - ab);
                    cancel_word_lookup();
                    lookup_word(word, ab, ae);
                }
            }
            else if (x < 2 * cw / 3)
            {
                cancel_word_lookup();
                open_keyboard(KeyboardPurpose::DictionarySearch, u"Look up word in dictionary");
            }
            else
                cancel_word_lookup();
            redraw_ = true;
            return true;
        }
        const std::size_t off = offset_at_point(x, y);
        const auto wb = reader::dictionary::word_bounds_at(book_.text, off);
        if (wb.second > wb.first)
        {
            const std::string word = book_.text.substr(wb.first, wb.second - wb.first);
            cancel_word_lookup();
            lookup_word(word, wb.first, wb.second);
        }
        return true;
    }

    void App::draw_word_lookup_bar() const
    {
        using namespace reader::visual;
        const int cw = canvas_width();
        const auto &t = active_theme();
        const int bar_h = 60;
        const int bar_y = overlay_bar_y(word_lookup_begin_) + draw_y_offset_;
        if (bar_y + bar_h < 0 || bar_y > 544)
            return;
        const int bar_x = 16;
        const int bar_w = cw - 32;
        card(bar_x, bar_y, bar_w, bar_h, CardStyle::Elevated, false, 10);
        const std::string word = (word_lookup_end_ > word_lookup_begin_ && word_lookup_end_ <= book_.text.size())
                                     ? book_.text.substr(word_lookup_begin_, word_lookup_end_ - word_lookup_begin_)
                                     : std::string{};
        const std::string line1 = "Dictionary: " + (word.empty() ? "(select word)" : word);
        const std::string line2 = is_portrait()
                                      ? "D-pad/Tap word · Confirm: Define · □ Type · Cancel"
                                      : "D-pad or tap word  ·  Confirm: define  ·  Square: type word  ·  Cancel: exit";
        icon(Icon::Search, bar_x + 22, bar_y + bar_h / 2, t.accent, 0.95f);
        fonts_.draw(reader::FontRole::Heading, 18, bar_x + 42, bar_y + 24, t.text, fit(line1, 0.72f, bar_w - 56, reader::FontRole::Heading));
        fonts_.draw(reader::FontRole::Interface, 16, bar_x + 42, bar_y + 46, t.muted, fit(line2, 0.65f, bar_w - 56, reader::FontRole::Interface));
    }

    void App::lookup_word(const std::string &raw_word, std::size_t anchor_begin, std::size_t anchor_end)
    {
        const std::string norm = reader::dictionary::normalize_word(raw_word);
        if (norm.empty())
        {
            notify("Select a valid word to look up.");
            return;
        }
        dict_open_ = true;
        dict_lookup_pending_ = false;
        dict_anchor_begin_ = anchor_begin;
        dict_anchor_end_ = anchor_end;
        dict_dock_top_ = (anchor_end > anchor_begin) ? dock_overlay_at_top(anchor_begin) : false;
        dict_query_ = norm;
        dict_entry_ = {};
        dict_error_.clear();
        dict_scroll_ = 0;

        // 1. Offline StarDict lookup (instant, highest priority)
        if (dictionary_.lookup_offline(norm, dict_entry_))
        {
            redraw_ = true;
            return;
        }
        // 2. Local disk cache from previous online lookups (instant, offline)
        if (dictionary_.lookup_cache(norm, dict_entry_))
        {
            redraw_ = true;
            return;
        }
        // 3. Online Free Dictionary API fallback (if enabled)
        if (!settings_.dictionary_online)
        {
            dict_error_ = dictionary_.dictionaries().empty()
                              ? "No offline dictionary found in ux0:data/NovelReader/dicts/ and online lookup is off."
                              : ("\"" + norm + "\" not found in offline dictionaries.");
            redraw_ = true;
            return;
        }
        reader::online::Request req;
        req.action = reader::online::Action::LookupWord;
        req.url = reader::dictionary::api_url(norm, "en");
        req.query = norm;
        if (online_.start(req))
        {
            dict_lookup_pending_ = true;
        }
        else
        {
            dict_error_ = "Another network request is currently busy. Try again shortly.";
        }
        redraw_ = true;
    }

    void App::close_dictionary()
    {
        if (!dict_open_)
            return;
        if (dict_lookup_pending_)
        {
            online_.cancel();
            dict_lookup_pending_ = false;
        }
        dict_open_ = false;
        dict_dock_top_ = false;
        dict_anchor_begin_ = dict_anchor_end_ = 0;
        dict_error_.clear();
        dict_scroll_ = 0;
        redraw_ = true;
    }

    bool App::input_dictionary(unsigned pressed)
    {
        if (!pressed)
            return true;
        if (pressed & SCE_CTRL_CIRCLE)
        {
            play_sound(reader::sound::Effect::Back);
            close_dictionary();
            return true;
        }
        if (pressed & SCE_CTRL_UP)
        {
            if (dict_scroll_ > 0)
            {
                --dict_scroll_;
                redraw_ = true;
            }
            return true;
        }
        if (pressed & SCE_CTRL_DOWN)
        {
            ++dict_scroll_;
            redraw_ = true;
            return true;
        }
        if (pressed & SCE_CTRL_SQUARE)
        {
            if (settings_.tts_enabled && !dict_lookup_pending_)
                perform({"Pronounce", 0, Command::DictionaryPronounce});
            return true;
        }
        if (pressed & SCE_CTRL_TRIANGLE)
        {
            perform({"Search word", 0, Command::DictionarySearchWord});
            return true;
        }
        return true;
    }

    bool App::gesture_dictionary(const reader::controls::Gesture &gesture)
    {
        using reader::controls::GestureKind;
        const bool portrait = is_portrait();
        const auto box = reader::ui::DictionaryCard::box(portrait, dict_dock_top_);
        const int x = static_cast<int>(gesture.x), y = static_cast<int>(gesture.y);
        if (gesture.kind == GestureKind::Swipe)
        {
            if (std::abs(gesture.dy) > std::abs(gesture.dx))
            {
                if (gesture.dy < 0)
                    ++dict_scroll_;
                else if (dict_scroll_ > 0)
                    --dict_scroll_;
                redraw_ = true;
            }
            return true;
        }
        if (gesture.kind != GestureKind::Tap)
            return true;
        if (!box.contains(x, y))
        {
            play_sound(reader::sound::Effect::Back);
            close_dictionary();
            return true;
        }
        for (int i = 0; i < reader::ui::DictionaryCard::action_count; ++i)
        {
            if (reader::ui::DictionaryCard::action(i, portrait, dict_dock_top_).contains(x, y))
            {
                if (i == 0 && settings_.tts_enabled && !dict_lookup_pending_)
                    perform({"Pronounce", 0, Command::DictionaryPronounce});
                else if (i == 1)
                    perform({"Search word", 0, Command::DictionarySearchWord});
                else if (i == 2)
                {
                    play_sound(reader::sound::Effect::Back);
                    close_dictionary();
                }
                redraw_ = true;
                return true;
            }
        }
        return true;
    }

    void App::draw_dictionary_card() const
    {
        using namespace reader::visual;
        using reader::ui::DictionaryCard;
        const bool portrait = is_portrait();
        const int cw = canvas_width(), ch = canvas_height();
        const int y_off = draw_y_offset_;
        const auto &t = active_theme();

        // Subtle dim keeps the opposite half of the book page crisp and readable in context.
        vita2d_draw_rectangle(0, y_off, cw, ch, 0x28000000u);
        auto box = DictionaryCard::box(portrait, dict_dock_top_);
        box.y += y_off;
        if (box.y + box.height < 0 || box.y > 544)
            return;
        popup(box);

        // Compact Header: Headword + inline Phonetic + Source Badge
        const std::string badge = dict_lookup_pending_ ? "Online..."
                                  : dict_entry_.from_offline ? ("Offline · " + dict_entry_.source)
                                  : dict_entry_.from_cache   ? "Cached"
                                  : !dict_entry_.senses.empty() ? "Online"
                                                                : "Dictionary";
        const int max_badge_text = portrait ? 164 : 230;
        const std::string badge_fit = fit(badge, 17.f / 26.f, max_badge_text, reader::FontRole::Heading);
        const int badge_tw = fonts_.width(reader::FontRole::Heading, 17, badge_fit);
        const int badge_pad_x = 14;
        const int bw = badge_tw + badge_pad_x * 2;
        const int bx = box.x + box.width - 18 - bw;
        const int by = box.y + 11;
        const int bh = 28;
        const std::string headword = !dict_entry_.word.empty() ? dict_entry_.word : dict_query_;
        const std::string title_line = dict_entry_.phonetic.empty() ? headword : (headword + "  " + dict_entry_.phonetic);
        const int title_max_w = std::max(80, bx - (box.x + 18) - 12);
        text(box.x + 18, box.y + 34, t.text, 0.98f, title_line, title_max_w, reader::FontRole::Heading);
        pill(bx, by, bw, bh, t.accent_soft, t.accent, true);
        fonts_.draw(reader::FontRole::Heading, 17, bx + (bw - badge_tw) / 2, by + bh / 2 + 6, t.text, badge_fit);
        divider(box.x + 16, box.y + 48, box.width - 32, false, t.border);

        // Body
        auto body = DictionaryCard::body(portrait, dict_dock_top_);
        body.y += y_off;
        if (dict_lookup_pending_)
        {
            const float phase = static_cast<float>((sceKernelGetProcessTimeWide() / 16000) % 60) / 60.f;
            spinner(body.x + body.width / 2, body.y + body.height / 2 - 14, 16, phase, t.accent);
            const std::string msg = "Looking up \"" + dict_query_ + "\"...";
            const int mw = fonts_.width(reader::FontRole::Interface, 21, msg);
            fonts_.draw(reader::FontRole::Interface, 21, body.x + (body.width - mw) / 2, body.y + body.height / 2 + 24, t.muted, msg);
        }
        else if (!dict_error_.empty())
        {
            const auto wrapped = ui_wrap(dict_error_, body.width - 16, 22, reader::FontRole::Interface);
            int y = body.y + 32;
            for (std::size_t i = 0; i < wrapped.size() && y < body.y + body.height - 8; ++i, y += 28)
                fonts_.draw(reader::FontRole::Interface, 22, body.x + 8, y, t.muted, wrapped[i].text);
        }
        else
        {
            struct RenderRow
            {
                std::string text;
                unsigned color;
                reader::FontRole role;
                bool is_pos = false;
            };
            std::vector<RenderRow> rows;
            std::string last_pos;
            int idx = 1;
            for (const auto &s : dict_entry_.senses)
            {
                if (!s.part_of_speech.empty() && s.part_of_speech != last_pos)
                {
                    last_pos = s.part_of_speech;
                    rows.push_back({s.part_of_speech, t.accent, reader::FontRole::Heading, true});
                }
                const auto def_lines = ui_wrap(std::to_string(idx++) + ". " + s.definition, body.width - 12, 20, reader::FontRole::Interface);
                for (const auto &dl : def_lines)
                    rows.push_back({dl.text, t.text, reader::FontRole::Interface, false});
                if (!s.example.empty())
                {
                    const auto ex_lines = ui_wrap("\"" + s.example + "\"", body.width - 28, 19, reader::FontRole::Interface);
                    for (const auto &el : ex_lines)
                        rows.push_back({"   " + el.text, t.muted, reader::FontRole::Interface, false});
                }
            }
            const std::size_t line_pitch = 26;
            const std::size_t visible_rows = std::max<std::size_t>(1, static_cast<std::size_t>(body.height) / line_pitch);
            const std::size_t max_scroll = rows.size() > visible_rows ? rows.size() - visible_rows : 0;
            const std::size_t first = std::min(dict_scroll_, max_scroll);
            int y = body.y + 22;
            for (std::size_t i = first; i < rows.size() && i < first + visible_rows; ++i)
            {
                const auto &r = rows[i];
                if (r.is_pos)
                {
                    const int pw = fonts_.width(reader::FontRole::Heading, 17, r.text) + 14;
                    pill(body.x, y - 16, pw, 22, t.accent_soft, t.accent, false);
                    fonts_.draw(reader::FontRole::Heading, 17, body.x + 7, y, t.accent, r.text);
                }
                else
                {
                    fonts_.draw(r.role, 20, body.x + 4, y, r.color, r.text);
                }
                y += static_cast<int>(line_pitch);
            }
            if (max_scroll > 0)
            {
                const float frac = static_cast<float>(first) / static_cast<float>(max_scroll);
                const int track_h = std::max(24, body.height - 12);
                const int thumb_h = std::max(20, track_h * static_cast<int>(visible_rows) / static_cast<int>(rows.size()));
                const int thumb_y = body.y + 6 + static_cast<int>(std::lround(frac * (track_h - thumb_h)));
                rounded(body.x + body.width - 4, body.y + 6, 3, track_h, t.border, 1);
                rounded(body.x + body.width - 4, thumb_y, 3, thumb_h, t.accent, 1);
            }
        }

        // Footer action pills: Pronounce (Square), Search word (Triangle), Close (Circle)
        const std::string action_labels[3] = {
            settings_.tts_enabled ? "Pronounce" : "TTS Off",
            "Search word",
            "Close"};
        const bool action_enabled[3] = {
            settings_.tts_enabled && !dict_lookup_pending_,
            true,
            true};
        for (int i = 0; i < DictionaryCard::action_count; ++i)
        {
            auto r = DictionaryCard::action(i, portrait, dict_dock_top_);
            r.y += y_off;
            reader::visual::button(r.x, r.y, r.width, r.height,
                                   action_enabled[i] ? ButtonState::Normal : ButtonState::Disabled,
                                   i == 2 ? ButtonStyle::Primary : ButtonStyle::Secondary);
            const int tw = fonts_.width(reader::FontRole::Interface, 18, action_labels[i]);
            fonts_.draw(reader::FontRole::Interface, 18, r.x + (r.width - tw) / 2, r.y + 23,
                        action_enabled[i] ? t.text : t.muted, action_labels[i]);
        }
    }
} // namespace novelreader
