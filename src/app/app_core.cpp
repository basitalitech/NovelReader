#include "app/app_state.hpp"

namespace novelreader
{
    const std::string root = "ux0:data/NovelReader";
    const std::string books_directory = root + "/books";
    const std::string progress_directory = root + "/progress";
    const std::string thumbnails_directory = root + "/thumbnails";
    const std::string settings_path = root + "/settings.txt";
    const std::string library_path = root + "/library.txt";
    const std::string stats_path = root + "/stats.txt";
    const std::string shelves_path = root + "/shelves.txt";
    const std::string ignored_path = root + "/ignored.txt";
    const std::string updates_directory = root + "/updates";
    const std::string user_sources_directory = root + "/sources";
    const std::string voices_directory = root + "/voices";
    const std::string dicts_directory = root + "/dicts";

    const Palette palettes[5] = {
        {rgb(23, 23, 25), rgb(41, 38, 46), rgb(239, 234, 225),
         rgb(190, 183, 195), rgb(180, 125, 239)},
        {rgb(245, 245, 241), rgb(226, 232, 229), rgb(30, 40, 43),
         rgb(84, 97, 100), rgb(22, 109, 87)},
        {rgb(239, 226, 199), rgb(224, 207, 174), rgb(64, 49, 33),
         rgb(113, 90, 61), rgb(115, 66, 36)},
        {rgb(0, 0, 0), rgb(12, 12, 15), rgb(235, 235, 235),
         rgb(164, 164, 174), rgb(180, 125, 239)},
        {rgb(0, 0, 0), rgb(12, 10, 8), rgb(174, 149, 117),
         rgb(123, 105, 83), rgb(168, 119, 76)}};
    const Palette menu_palette = {reader::visual::background, reader::visual::surface,
                                  reader::visual::text, reader::visual::muted, reader::visual::accent};

    App::App(vita2d_pgf *font, reader::speech::Player::AudioFactory audio,
                 reader::online::Fetch transport, std::uint64_t launched_at,
                 reader::sound::Engine::SinkFactory sound_sink)
        : fonts_(font), speech_(std::move(audio)), sound_(std::move(sound_sink)),
          online_("app0:", books_directory + "/Online", std::move(transport)),
          settings_(reader::load_settings(settings_path)),
          reader_loader_([this]
                         { return fonts_.create_measurer(); }),
          stats_(reader::load_stats(stats_path))
    {
#ifdef NOVELREADER_PROFILE
        startup_started_ = launched_at ? launched_at : reader::perf::now();
#else
        (void)launched_at;
#endif
        sort_ = static_cast<reader::LibrarySort>(settings_.library_sort);
        filter_ = static_cast<reader::LibraryFilter>(settings_.library_filter);
        immersive_ = settings_.immersive != 0;
        sound_.set_enabled(settings_.ui_sounds);
        reader::online::load_user_sources("app0:", user_sources_directory, &source_issues_);
        refresh_speech_voices();
        dictionary_.rescan();
        sync_custom_font();
        sync_ui_theme();
        previous_settings_ = settings_;
        query_system_params();
        refresh_status(sceKernelGetProcessTimeWide());
        if (reader::roll_stats_day(stats_, local_ymd()))
            stats_dirty_ = true;
        {
            const reader::perf::Scope timing(reader::perf::Event::Resources);
            logo_.reset(vita2d_load_PNG_file("app0:/ui/logo.png"));
            reader::visual::init_icons("app0:/ui/icons.png");
        }
        draw_startup(0.15f, "Loading library");
        if (!reader::load_library(library_path, library_books_))
        {
            SceIoStat state{};
            library_writable_ = sceIoGetstat(library_path.c_str(), &state) < 0;
        }
        reader::load_shelves(shelves_path, shelves_);
        reader::load_ignored_books(ignored_path, ignored_books_);
        if (!settings_.library_shelf.empty() &&
            std::find(shelves_.shelves.begin(), shelves_.shelves.end(), settings_.library_shelf) != shelves_.shelves.end())
            active_shelf_ = settings_.library_shelf;
        if (settings_.auto_scan_books && library_writable_)
            scan_books_folder(false);
        draw_startup(0.25f, "Reading book metadata");
        scan({}, false, true);
        prepare_startup_views();
        draw_startup(1.f, "Ready");
        if (!fonts_.complete())
            message_ = "Some bundled fonts are unavailable. Using the system font as fallback.";
    }
    App::~App()
    {
        reader_loader_.stop();
        wifi_server_.stop();
        flush_stats();
        speech_.stop();
        sound_.shutdown();
        online_.cancel();
        library_assets_.stop();
        stop_motion_sampling();
        if (ime_active_)
        {
            sceImeDialogAbort();
            sceImeDialogTerm();
        }
        release_image();
        reader::visual::shutdown_icons();
#if defined(NOVELREADER_PROFILE) && !defined(NOVELREADER_FRONTEND_TESTS)
        if (auto *log = std::fopen((root + "/performance.csv").c_str(), "w"))
        {
            reader::perf::dump(log);
            std::fclose(log);
        }
#endif
    }
    void App::draw()
    {
        draw_frame();
        redraw_ = false;
        {
            const reader::perf::Duration timing(pending_reader_load_.frame_time(reader::perf::FrameStage::Present, screen_ == Screen::Reader));
            present();
        }
        if (screen_ == Screen::Reader)
            pending_reader_load_.presented();
        else
            pending_reader_load_ = {};
#ifdef NOVELREADER_PROFILE
        record_view_timing();
        reader::perf::sample_heap();
#endif
        schedule_library_assets();
    }
    void App::draw_loading()
    {
        draw();
        // The operation will still change screen/content or report an error.
        redraw_ = true;
    }
    void App::draw_startup(float fraction, const std::string &status) const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        vita2d_set_clear_color(t.bg_top);
        vita2d_start_drawing();
        vita2d_clear_screen();
        vita2d_draw_rectangle(0, 0, 960, 544, t.bg_top);
        // Clean Flat 2.0 centered brand mark with subtle tonal ring.
        vita2d_draw_fill_circle(480, 178, 56, t.surface);
        draw_logo(480, 178, 92, 0xffffffffu);
        const auto centered = [&](const std::string &value, unsigned pixels, int baseline, unsigned tint,
                                  reader::FontRole role = reader::FontRole::Heading)
        {
            fonts_.draw(role, pixels, 480 - fonts_.width(role, pixels, value) / 2, baseline, tint, value);
        };
        centered("NovelReader", 40, 278, t.text);
        const std::string ver = std::string("v") + reader::online::app_version;
        const int vw = fonts_.width(reader::FontRole::Heading, 18, ver) + 22;
        pill(480 - vw / 2, 294, vw, 24, t.accent_soft, t.accent);
        centered(ver, 18, 312, t.text);
        centered("by basitalitech", 20, 344, t.muted, reader::FontRole::Interface);
        progress(310, 372, 340, fraction, 6);
        centered(status, 20, 412, t.muted, reader::FontRole::Interface);
        vita2d_end_drawing();
        vita2d_swap_buffers();
        vita2d_wait_rendering_done();
        fonts_.finish_frame();
    }
    void App::prepare_startup_views()
    {
        draw_startup(0.65f, "Preparing screen resources");
        std::unique_ptr<vita2d_texture, TextureDeleter> target(
            vita2d_create_empty_texture_rendertarget(960, 544, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8));
        const auto saved_filter = filter_;
        const auto saved_selected = selected_;
        const auto saved_scroll = library_scroll_;
        const auto saved_sidebar = sidebar_focus_;
        auto saved_focus = std::move(focus_memory_);
        std::vector<std::size_t> saved_order;
        if (filter_ != reader::LibraryFilter::All)
        {
            saved_order = reader::library_order(entries_, sort_, reader::LibraryFilter::All);
            saved_order.swap(order_);
            filter_ = reader::LibraryFilter::All;
        }
        selected_ = 0;
        library_scroll_ = library_scroll_drawn_ = 0;
        const Screen screens[] = {Screen::Library, Screen::Bookmarks, Screen::Settings, Screen::About, Screen::Home};
        const char *stages[] = {"Preparing library covers", "Preparing bookmark passages",
                                "Preparing reader settings", "Preparing About", "Preparing Home"};
        for (std::size_t i = 0; i < 5; ++i)
        {
            draw_startup(0.65f + 0.065f * i, stages[i]);
            screen_ = screens[i];
            nav_active_ = nav_selected_ = i == 4 ? 0 : static_cast<int>(i) + 1;
            if (screen_ == Screen::Library)
                for (auto item = library_first(); item < library_end(); ++item)
                    warm_cached_cover(entries_[order_[item]]);
            if (screen_ == Screen::Bookmarks)
                warm_bookmark_previews();
            if (screen_ == Screen::Home)
            {
                const auto recents = reader::ui::recent_books(entries_, 1 + reader::ui::home_shelf_max);
                for (const auto idx : recents)
                    warm_cached_cover(entries_[idx]);
            }
            if (target)
            {
                draw_frame(target.get());
                vita2d_wait_rendering_done();
                fonts_.finish_frame();
            }
        }
        if (filter_ != saved_filter)
            order_.swap(saved_order);
        filter_ = saved_filter;
        selected_ = saved_selected;
        library_scroll_ = library_scroll_drawn_ = saved_scroll;
        sidebar_focus_ = saved_sidebar;
        focus_memory_ = std::move(saved_focus);
    }
    bool App::needs_redraw()
    {
        tick_browser();
        tick_reader_load();
        tick_wifi_upload();
        if (auto asset = library_assets_.poll())
        {
            if (asset->kind != LibraryAsset::Kind::CacheOnly && !asset->discarded)
            {
                if (asset->revision == library_assets_revision_)
                    apply_library_asset(std::move(*asset));
                redraw_ = true;
            }
            if (!redraw_)
                schedule_library_assets();
        }
        const auto now = sceKernelGetProcessTimeWide();
        tick_power(now);
        tick_reading_stats(now);
        tick_auto_scroll(now);
        tick_orientation(now);
        if (!status_polled_ || now >= status_next_poll_)
            refresh_status(now);
        if (library_scroll_started_)
        {
            const auto elapsed = now >= library_scroll_started_ ? now - library_scroll_started_ : 0;
            const auto fraction = std::min(1.0f, elapsed / 160000.0f);
            const auto remaining = 1.0f - fraction;
            library_scroll_drawn_ = library_scroll_ + static_cast<int>(std::lround((library_scroll_from_ - library_scroll_) * remaining * remaining * remaining));
            if (fraction == 1.0f || screen_ != Screen::Library || importing_)
            {
                library_scroll_started_ = 0;
                library_scroll_drawn_ = library_scroll_;
            }
            redraw_ = true;
        }
        if (inspection_hint_until_ && now >= inspection_hint_until_)
        {
            inspection_hint_until_ = 0;
            redraw_ = true;
        }
        if (scroll_until_ && (now >= scroll_until_ || screen_ != Screen::Reader))
        {
            scroll_until_ = 0;
            redraw_ = true;
        }
        if (bars_until_ && (now >= bars_until_ || screen_ != Screen::Reader))
        {
            bars_until_ = 0;
            redraw_ = true;
        }
        if (page_turn_until_ && (now >= page_turn_until_ || screen_ != Screen::Reader || !menu_.empty() || feedback_active()))
        {
            page_turn_until_ = 0;
            page_drag_settle_ = false;
            redraw_ = true;
        }
        if (pressed_until_ && now >= pressed_until_)
        {
            pressed_until_ = 0;
            redraw_ = true;
        }
        if (notice_until_ && message_ == notice_ && now >= notice_until_)
        {
            message_.clear();
            notice_until_ = 0;
            redraw_ = true;
        }
        if (focus_anim_until_ && now >= focus_anim_until_)
        {
            focus_anim_until_ = 0;
            redraw_ = true;
        }
        const bool toast_fading = notice_until_ && message_ == notice_ && notice_until_ > now && (notice_until_ - now) <= 320000;
        if (screen_ == Screen::Library && !importing_ && menu_.empty() && !feedback_active() &&
            current_library_layout().list && !order_.empty() && selected_ < order_.size() &&
            fonts_.width(reader::FontRole::Heading, 23, entries_[order_[selected_]].title) > 452)
            redraw_ = true;
        // System dialogs require regular common-dialog updates even without input.
        return redraw_ || ime_active_ || reader_busy_ || dict_lookup_pending_ || page_turn_until_ || scroll_until_ || bars_until_ ||
               focus_anim_until_ || toast_fading || (auto_scroll_active_ && !auto_scroll_paused_);
    }
    void App::step_frame()
    {
        // Keep ticking timers, animations, and background workers, then
        // present a clean framebuffer every VBlank so kernel display hooks
        // (such as PSVshell.skprx) continue rendering even while they mask
        // controller inputs from the app.
        needs_redraw();
        draw();
    }
    void App::draw_frame(vita2d_texture *target)
    {
        if (!target && screen_ == Screen::Reader && is_portrait())
        {
            if (!portrait_top_)
            {
                portrait_top_.reset(vita2d_create_empty_texture_rendertarget(960, 544, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8));
                if (portrait_top_)
                    vita2d_texture_set_filters(portrait_top_.get(), SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
            }
            if (!portrait_bottom_)
            {
                portrait_bottom_.reset(vita2d_create_empty_texture_rendertarget(960, 544, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8));
                if (portrait_bottom_)
                    vita2d_texture_set_filters(portrait_bottom_.get(), SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
            }
            if (portrait_top_ && portrait_bottom_)
            {
                draw_y_offset_ = 0;
                draw_frame(portrait_top_.get());
                draw_y_offset_ = -480;
                draw_frame(portrait_bottom_.get());
                draw_y_offset_ = 0;
                vita2d_set_clear_color(palette().background);
                vita2d_start_drawing();
                vita2d_clear_screen();
                draw_portrait_present(portrait_top_.get(), portrait_bottom_.get());
                draw_night_overlay();
                vita2d_end_drawing();
                if (ime_active_)
                    vita2d_common_dialog_update();
                return;
            }
        }
        if (!target && screen_ == Screen::Reader && is_two_column() && turn_page_in_dirty_ &&
            settings_.page_effect != static_cast<int>(reader::PageEffect::None) && page_turn_remaining() > 0)
        {
            turn_page_in_dirty_ = false;
            if (!turn_page_in_)
            {
                turn_page_in_.reset(vita2d_create_empty_texture_rendertarget(960, 544, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8));
                if (turn_page_in_)
                    vita2d_texture_set_filters(turn_page_in_.get(), SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
            }
            if (turn_page_in_)
            {
                const auto saved_until = page_turn_until_;
                const auto saved_drag = drag_axis_;
                page_turn_until_ = 0;
                drag_axis_ = 0;
                draw_frame(turn_page_in_.get());
                vita2d_wait_rendering_done();
                fonts_.finish_frame();
                page_turn_until_ = saved_until;
                drag_axis_ = saved_drag;
            }
        }
        const reader::perf::Scope frame(reader::perf::Event::FrameWork);
        tick_speech();
        const reader::perf::Duration timing(pending_reader_load_.frame_time(reader::perf::FrameStage::Draw, !target && screen_ == Screen::Reader));
        if (message_ == notice_ && sceKernelGetProcessTimeWide() >= notice_until_)
            message_.clear();
        if (screen_ == Screen::Reader)
            sync_inline_images();
        normalize_focus();
        if (screen_ == Screen::Novel || screen_ == Screen::OnlineChapters || screen_ == Screen::Contents)
            update_cover();
        const auto color = palette();
        vita2d_set_clear_color(color.background);
        if (target)
            vita2d_start_drawing_advanced(target, 0);
        else
            vita2d_start_drawing();
        vita2d_clear_screen();
        if (screen_ != Screen::Reader && screen_ != Screen::Image)
            draw_background();
        if (has_sidebar())
            draw_sidebar();
        if (screen_ == Screen::Home)
            draw_home();
        else if (screen_ == Screen::Bookmarks)
            draw_bookmarks();
        else if (screen_ == Screen::About)
            draw_about();
        else if (is_online_screen())
            draw_online();
        else if (screen_ == Screen::Library)
            draw_library();
        else if (screen_ == Screen::Book)
            draw_book();
        else if (screen_ == Screen::Reader)
            draw_reader();
        else if (screen_ == Screen::Contents)
            draw_contents();
        else if (screen_ == Screen::Illustrations)
            draw_illustrations();
        else if (screen_ == Screen::Image)
            draw_image();
        else if (screen_ == Screen::WifiUpload)
            draw_wifi_upload();
        else
            draw_settings();
        interface_layer_ = true;
        if (!inspecting_)
        {
            if (screen_ != Screen::Reader || !immersive_)
                draw_chrome();
            draw_status_strip();
            draw_toolbar();
        }
        // Page-turn overlays: exclusive 3D open-book spine flip in Two-Column mode,
        // classic single-sheet Page Curl in landscape Single-Page mode.
        if (screen_ == Screen::Reader && turn_page_ && menu_.empty() && !quick_hud_open_ && !feedback_active() && page_turn_remaining() > 0)
        {
            if (is_two_column() && settings_.page_effect != static_cast<int>(reader::PageEffect::None))
                draw_book_page_turn(page_turn_remaining());
            else if (!is_portrait() && settings_.page_effect == static_cast<int>(reader::PageEffect::PageCurl))
                draw_page_curl(page_turn_remaining());
        }
        if (screen_ == Screen::Reader && quick_hud_open_ && menu_.empty() && !feedback_active() && !online_busy_ && !reader_busy_)
            draw_quick_hud();
        if (screen_ == Screen::Reader && dict_open_ && menu_.empty() && !feedback_active() && !reader_busy_)
            draw_dictionary_card();
        draw_feedback();
        if (!menu_.empty())
            draw_menu();
        if (reader_busy_)
            draw_reader_spinner();
        draw_focus();
        interface_layer_ = false;
        if (screen_ == Screen::Reader && bars_until_ && turn_page_)
        {
            const auto alpha = static_cast<unsigned>(255 * animation_remaining(bars_until_, bars_duration));
            vita2d_draw_texture_tint(turn_page_.get(), 0, 0, (alpha << 24) | 0x00ffffffu);
        }
        if (!target)
            draw_night_overlay();
        vita2d_end_drawing();
        if (ime_active_)
            vita2d_common_dialog_update();
    }
    void App::present()
    {
        const reader::perf::Scope timing(reader::perf::Event::FramePresent);
        vita2d_swap_buffers();
        vita2d_wait_rendering_done();
        fonts_.finish_frame();
    }
    bool App::circle_confirm() const
    {
        const int mode = screen_ == Screen::Settings ? previous_settings_.confirm_button : settings_.confirm_button;
        if (mode == static_cast<int>(reader::ConfirmButtonMode::Circle))
            return true;
        if (mode == static_cast<int>(reader::ConfirmButtonMode::Cross))
            return false;
        return system_circle_confirm_;
    }
    unsigned App::display_button(unsigned logical) const
    {
        return circle_confirm() ? reader::controls::swap_buttons(logical, SCE_CTRL_CROSS, SCE_CTRL_CIRCLE) : logical;
    }
    bool App::reader_surface_active() const
    {
        return screen_ == Screen::Reader && !inspecting_ && !quick_hud_open_ && !selecting_passage_ && menu_.empty() && !feedback_active() && !online_busy_ && !reader_busy_ && !ime_active_;
    }
    bool App::keep_awake_active() const
    {
        return speech_.status().state == reader::speech::State::Speaking ||
               (auto_scroll_active_ && !auto_scroll_paused_) ||
               reader_busy_ ||
               wifi_server_.running() ||
               (online_busy_ && (retry_request_.action == reader::online::Action::Download ||
                                 retry_request_.action == reader::online::Action::DownloadUpdate ||
                                 retry_request_.action == reader::online::Action::BatchCheckChapters));
    }
    void App::play_sound(reader::sound::Effect effect)
    {
        if (!settings_.ui_sounds)
            return;
        if (speech_.status().state == reader::speech::State::Speaking)
            return;
        if (effect == reader::sound::Effect::Focus)
        {
            const auto now = sceKernelGetProcessTimeWide();
            if (last_focus_sound_ && now >= last_focus_sound_ && now - last_focus_sound_ < 45000)
                return;
            last_focus_sound_ = now;
        }
        sound_.play(effect);
    }
    void App::tick_power(std::uint64_t now)
    {
        if (keep_awake_active())
        {
            if (!keep_awake_next_tick_ || now >= keep_awake_next_tick_)
            {
                sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
                keep_awake_next_tick_ = now + 1000000;
            }
        }
        else
        {
            keep_awake_next_tick_ = 0;
        }
    }
    void App::handle_power_event(unsigned flags)
    {
        const unsigned suspend_mask = SCE_POWER_CB_APP_SUSPEND | SCE_POWER_CB_SYSTEM_SUSPEND |
                                      SCE_POWER_CB_LOW_BATTERY_SUSPEND | SCE_POWER_CB_THERMAL_SUSPEND;
        const unsigned resume_mask = SCE_POWER_CB_APP_RESUME | SCE_POWER_CB_SYSTEM_RESUME |
                                     SCE_POWER_CB_AFTER_SYSTEM_RESUME;
        if (flags & suspend_mask)
        {
            finish_library_drag();
            cancel_reader_drag();
            quick_hud_drag_row_ = -1;
            if (wifi_server_.running())
            {
                wifi_server_.stop();
                wifi_status_.running = false;
                wifi_status_.uploading = false;
                wifi_status_.error = "Server stopped on suspend. Return to Library and re-open Wi-Fi upload.";
            }
            const auto status = speech_.status();
            if (status.state == reader::speech::State::Speaking)
            {
                speech_.pause(true);
                if (!lines_.empty() && status.playback_offset != reader::speech::unknown_playback_offset)
                    top_ = reader::block_at_offset(lines_, status.playback_offset);
            }
            sound_.suspend();
            if (auto_scroll_active_ && !auto_scroll_paused_)
            {
                auto_scroll_paused_ = true;
                auto_scroll_offset_px_ = 0.0f;
            }
            flush_quick_hud_settings();
            flush_stats();
            save();
            reading_session_tick_ = 0;
        }
        if (flags & resume_mask)
        {
            query_system_params();
            status_next_poll_ = 0;
            refresh_status(sceKernelGetProcessTimeWide());
            reading_session_tick_ = 0;
            page_turn_until_ = 0;
            page_drag_settle_ = false;
            scroll_until_ = 0;
            bars_until_ = 0;
            library_scroll_started_ = 0;
            power_resumed_ = true;
            redraw_ = true;
        }
    }
    bool App::consume_power_resumed()
    {
        const bool resumed = power_resumed_;
        power_resumed_ = false;
        return resumed;
    }
    bool App::physical_input(unsigned raw_pressed)
    {
        unsigned logical = circle_confirm() ? reader::controls::swap_buttons(raw_pressed, SCE_CTRL_CROSS, SCE_CTRL_CIRCLE) : raw_pressed;
        if (portrait_orientation() != 0 && !ime_active_)
            logical = reader::controls::remap_directions(logical, SCE_CTRL_UP, SCE_CTRL_DOWN, SCE_CTRL_LEFT, SCE_CTRL_RIGHT, portrait_orientation());
        return input(logical, true);
    }
    bool App::input(unsigned pressed, bool physical)
    {
        const reader::perf::InputTimer timing(input_started_, pressed != 0);
        tick_browser();
        tick_reader_load();
        if (browser_import_busy_)
            return true;
        if (pressed)
        {
            if (screen_ == Screen::Reader)
                reading_last_activity_ = sceKernelGetProcessTimeWide();
            finish_library_drag();
            cancel_reader_drag();
            redraw_ = true;
            page_turn_until_ = 0;
            page_drag_settle_ = false;
            bars_until_ = 0;
            if (!(pressed & (SCE_CTRL_UP | SCE_CTRL_DOWN)))
                scroll_until_ = 0;
        }
        const auto context = input_context();
        tick_speech();
        const bool keyboard_was_active = ime_active_;
        tick_online();
        tick_book_search();
        if (keyboard_was_active)
            return true; // Never reuse the keyboard's dismissing press.
        if (ime_active_ || input_context() != context)
            return true;
        // One action per sample. Cancel wins even when confirm is also pressed.
        if (physical)
        {
            for (const unsigned key : {SCE_CTRL_CIRCLE, SCE_CTRL_START, SCE_CTRL_CROSS,
                                       SCE_CTRL_TRIANGLE, SCE_CTRL_SQUARE, SCE_CTRL_SELECT, SCE_CTRL_LTRIGGER, SCE_CTRL_RTRIGGER,
                                       SCE_CTRL_LEFT, SCE_CTRL_RIGHT, SCE_CTRL_UP, SCE_CTRL_DOWN})
                if (pressed & key)
                {
                    pressed = key;
                    break;
                }
        }
        // Active layers own all input, including START and contextual shortcuts.
        if (reader_busy_)
        {
            if ((pressed & SCE_CTRL_CIRCLE) && !reader_cancel_requested_)
            {
                reader_cancel_requested_ = true;
                reader_loader_.cancel();
                redraw_ = true;
            }
            return true;
        }
        if (online_busy_)
        {
            if (removal_busy_)
                return true;
            if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_CROSS))
            {
                pending_bookmark_ = false;
                online_.cancel();
                message_ = "Canceling...";
            }
            return true;
        }
        if (book_search_.pending())
        {
            if (pressed & SCE_CTRL_CIRCLE)
                perform({"Cancel search", 0, Command::Dismiss});
            return true;
        }
        if (feedback_active() && feedback_pages() > 1 && (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)))
            return perform({"", 0, pressed & SCE_CTRL_LEFT ? Command::FeedbackPrevious : Command::FeedbackNext});
        if (physical && (!menu_.empty() || feedback_active()))
        {
            focus_input(pressed);
            return focus_result_;
        }
        if (screen_ == Screen::Reader && dict_open_)
            return input_dictionary(pressed);
        if (screen_ == Screen::Reader && word_lookup_mode_)
            return input_word_lookup(pressed);
        if (screen_ == Screen::Reader && quick_hud_open_)
            return input_quick_hud(pressed);
        if (screen_ == Screen::Reader && selecting_passage_)
            return input_passage_selection(pressed);
        if (physical && focus_input(pressed))
            return focus_result_;
        if (screen_ == Screen::Reader && inspecting_ && pressed)
        {
            const bool fit = pressed & (SCE_CTRL_TRIANGLE | SCE_CTRL_CIRCLE);
            end_inspection();
            if (fit)
                return true;
        }
        if (pressed & SCE_CTRL_START)
        {
            show_more();
            return true;
        }
        if (!menu_.empty())
            return true;
        if (physical && has_sidebar() && (pressed & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)))
        {
            const int step = pressed & SCE_CTRL_RTRIGGER ? 1 : reader::ui::sidebar_count - 1;
            navigate((nav_active_ + step) % reader::ui::sidebar_count);
            sidebar_focus_ = false;
            normalize_focus();
            return true;
        }
        if (screen_ == Screen::Reader && (pressed & SCE_CTRL_SQUARE))
            return perform({"Bookmark", SCE_CTRL_SQUARE, Command::SaveBookmark});
        if (screen_ == Screen::Reader && (pressed & SCE_CTRL_TRIANGLE))
        {
            open_quick_hud(0);
            return true;
        }
        if ((pressed & SCE_CTRL_TRIANGLE) && screen_ == Screen::Library && !importing_)
        {
            show_sort();
            return true;
        }
        if (screen_ == Screen::Home)
        {
            if (pressed & SCE_CTRL_LEFT)
                sidebar_focus_ = true;

            if (pressed & SCE_CTRL_CROSS)
            {
                if (reader::ui::recent_book(entries_) < entries_.size())
                    resume_recent();
                else
                {
                    navigate(1);
                    sidebar_focus_ = false;
                }
            }
            if (pressed & SCE_CTRL_CIRCLE)
                sidebar_focus_ = true;
            return true;
        }
        if (screen_ == Screen::Bookmarks)
        {
            if (pressed & (SCE_CTRL_TRIANGLE | SCE_CTRL_SQUARE))
            {
                bookmarks_tab_ = 1 - bookmarks_tab_;
                focus_memory_.erase(focus_key());
                ++folder_revision_;
                return true;
            }
            if (pressed & SCE_CTRL_LEFT)
                sidebar_focus_ = true;
            if (bookmarks_tab_ == 1)
            {
                const auto &hls = global_highlights();
                if ((pressed & SCE_CTRL_UP) && highlight_selected_)
                    --highlight_selected_;
                if ((pressed & SCE_CTRL_DOWN) && highlight_selected_ + 1 < hls.size())
                    ++highlight_selected_;
                if (pressed & SCE_CTRL_CIRCLE)
                {
                    screen_ = bookmarks_return_;
                    nav_active_ = nav_selected_ = bookmarks_nav_return_;
                    sidebar_focus_ = false;
                    return true;
                }
                if ((pressed & SCE_CTRL_CROSS) && highlight_selected_ < hls.size())
                {
                    const auto &row = hls[highlight_selected_];
                    reader::BookmarkPosition pos{row.annotation.chapter, row.annotation.begin, row.annotation.chapter_id};
                    resume_book(row.entry, true, pos);
                }
                return true;
            }
            const auto &marks = bookmarks();
            if ((pressed & SCE_CTRL_UP) && bookmark_selected_)
                --bookmark_selected_;
            if ((pressed & SCE_CTRL_DOWN) && bookmark_selected_ + 1 < marks.size())
                ++bookmark_selected_;
            if (pressed & SCE_CTRL_CIRCLE)
            {
                screen_ = bookmarks_return_;
                nav_active_ = nav_selected_ = bookmarks_nav_return_;
                sidebar_focus_ = false;
                return true;
            }
            if ((pressed & SCE_CTRL_CROSS) && bookmark_selected_ < marks.size())
                open_bookmark(marks[bookmark_selected_]);
            return true;
        }
        if (screen_ == Screen::About)
        {
            if (pressed & SCE_CTRL_LEFT)
                sidebar_focus_ = true;
            if ((pressed & SCE_CTRL_UP) && about_selected_ > 0)
                --about_selected_;
            if ((pressed & SCE_CTRL_DOWN) && about_selected_ < 2)
                ++about_selected_;
            if (pressed & SCE_CTRL_CROSS)
                perform({"", 0, about_selected_ == 0 ? Command::CheckUpdates : about_selected_ == 1 ? Command::Credits
                                                                                                    : Command::License});
            if (pressed & SCE_CTRL_CIRCLE)
                navigate(0);
            return true;
        }
        if (screen_ == Screen::WifiUpload)
        {
            if (pressed & SCE_CTRL_CIRCLE)
                stop_wifi_upload(true);
            return true;
        }
        if (screen_ == Screen::Book)
        {
            if (pressed & SCE_CTRL_CIRCLE)
            {
                screen_ = Screen::Library;
                message_.clear();
            }
            else if (pressed & SCE_CTRL_SQUARE)
            {
                if (!order_.empty() && !entries_[order_[selected_]].guide)
                    show_book_shelves(entries_[order_[selected_]].filename);
            }
            else if (pressed & SCE_CTRL_CROSS)
            {
                open();
                if (screen_ == Screen::Novel)
                    resume_online();
            }
            return true;
        }
        if (is_online_screen())
            return input_online(pressed);
        if (screen_ == Screen::Library)
            return input_library(pressed);
        else if (screen_ == Screen::Reader)
            return input_reader(pressed);
        else if (screen_ == Screen::Contents)
            return input_contents(pressed);
        else if (screen_ == Screen::Illustrations)
        {
            if ((pressed & SCE_CTRL_UP) && illustration_selected_ > 0)
                --illustration_selected_;
            if ((pressed & SCE_CTRL_DOWN) && illustration_selected_ + 1 < book_.illustrations.size())
                ++illustration_selected_;
            if ((pressed & SCE_CTRL_LEFT) && !book_.illustrations.empty())
                illustration_selected_ = illustration_selected_ > list_page ? illustration_selected_ - list_page : 0;
            if ((pressed & SCE_CTRL_RIGHT) && !book_.illustrations.empty())
                illustration_selected_ = std::min(illustration_selected_ + list_page, book_.illustrations.size() - 1);
            if (pressed & SCE_CTRL_CIRCLE)
            {
                screen_ = Screen::Contents;
                message_.clear();
            }
            if ((pressed & SCE_CTRL_CROSS) && !book_.illustrations.empty())
                show_illustration(illustration_selected_, Screen::Illustrations);
        }
        else if (screen_ == Screen::Image)
            return input_image(pressed);
        else if (screen_ == Screen::Settings)
        {
            if (pressed & SCE_CTRL_TRIANGLE)
                select_settings_tab((setting_tab_ + 1) % reader::ui::settings_tab_count);
            else if (pressed & SCE_CTRL_SQUARE)
                select_settings_tab((setting_tab_ + reader::ui::settings_tab_count - 1) % reader::ui::settings_tab_count);
            else if (pressed & SCE_CTRL_SELECT)
                perform({"Reset", 0, Command::ResetSettings});
            else if (pressed & SCE_CTRL_CIRCLE)
                finish_settings(false);
        }
        return true;
    }
    std::uint64_t App::input_context() const
    {
        // Content identity plus exclusive input layer; no strings or allocation.
        return folder_revision_ * 8192 + (selecting_passage_ ? 4096 : 0) + (reader_busy_ ? 1024 : 0) + static_cast<unsigned>(screen_) * 64 + (importing_ ? 32 : 0) +
               (quick_hud_open_ ? 16 : 0) + (!menu_.empty() ? 1 : 0) + (online_busy_ ? 2 : 0) +
               (feedback_active() ? 4 : 0) + (ime_active_ ? 8 : 0);
    }
    unsigned App::repeatable_buttons() const
    {
        const unsigned directions = SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT;
        return directions | ((!menu_.empty() || screen_ == Screen::Reader || screen_ == Screen::Image) ? SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER : 0);
    }
    unsigned App::navigation_sticks(unsigned left, unsigned right) const
    {
        if (reserve_image_sticks())
            return 0;
        const auto directions = left | right;
        unsigned buttons = 0;
        if (directions & reader::controls::Left)
            buttons |= SCE_CTRL_LEFT;
        if (directions & reader::controls::Right)
            buttons |= SCE_CTRL_RIGHT;
        if (directions & reader::controls::Up)
            buttons |= SCE_CTRL_UP;
        if (directions & reader::controls::Down)
            buttons |= SCE_CTRL_DOWN;
        return buttons;
    }
    bool App::can_drag_library() const
    {
        return screen_ == Screen::Library && !importing_ && !ime_active_ && menu_.empty() && !feedback_active() && !online_busy_ && !reader_busy_;
    }
    bool App::gesture(const reader::controls::Gesture &raw_gesture)
    {
        const auto gesture = (portrait_orientation() != 0 && !ime_active_)
                                 ? reader::controls::map_gesture_to_portrait(raw_gesture, portrait_orientation())
                                 : raw_gesture;
        const reader::perf::InputTimer timing(input_started_, gesture.kind != reader::controls::GestureKind::None);
        tick_browser();
        tick_reader_load();
        if (browser_import_busy_ || reader_busy_)
            return true;
        using reader::controls::GestureKind;
        if (gesture.kind == GestureKind::None || ime_active_)
            return true;
        if (screen_ == Screen::Reader)
            reading_last_activity_ = sceKernelGetProcessTimeWide();
        if (gesture.kind == GestureKind::Cancel)
        {
            finish_library_drag();
            cancel_reader_drag();
            quick_hud_drag_row_ = -1;
            return true;
        }
        if (inspecting_ && can_pan_image())
        {
            if (gesture.kind == GestureKind::Transform)
                transform_image(gesture);
            else if (gesture.kind == GestureKind::Tap)
                end_inspection();
            return true;
        }
        if (screen_ == Screen::Reader && dict_open_ && menu_.empty() && !feedback_active())
            return gesture_dictionary(gesture);
        if (screen_ == Screen::Reader && word_lookup_mode_ && menu_.empty() && !feedback_active() && !online_busy_)
            return gesture_word_lookup(gesture);
        if (screen_ == Screen::Reader && quick_hud_open_ && menu_.empty() && !feedback_active() && !online_busy_)
            return gesture_quick_hud(gesture);
        if (screen_ == Screen::Reader && selecting_passage_ && menu_.empty() && !feedback_active() && !online_busy_)
            return gesture_passage_selection(gesture);
        if (screen_ == Screen::Reader && menu_.empty() && !feedback_active() && !online_busy_ &&
            gesture.kind == GestureKind::Tap && gesture_tts_mini_player(gesture))
            return true;
        if (gesture.kind == GestureKind::Drag || gesture.kind == GestureKind::Release)
        {
            if (can_drag_library())
                drag_library(gesture);
            else if (screen_ == Screen::Reader && menu_.empty() && !feedback_active() && !online_busy_)
                reader_drag(gesture);
            else
                cancel_reader_drag();
            return true;
        }
        page_turn_until_ = 0;
        page_drag_settle_ = false;
        bars_until_ = 0;
        redraw_ = true;
        const int x = static_cast<int>(gesture.x), y = static_cast<int>(gesture.y);
        const int start_x = gesture.start_x < 0 ? x : static_cast<int>(gesture.start_x);
        const int start_y = gesture.start_y < 0 ? y : static_cast<int>(gesture.start_y);
        if (!menu_.empty())
        {
            // A modal owns the entire gesture, including dismissal. Never reuse
            // an outside tap on the screen that becomes visible underneath it.
            if (gesture.kind == GestureKind::Tap)
            {
                normalize_focus();
                for (const auto &control : widgets())
                    if (control.target.enabled && control.target.box.contains(x, y) && control.target.box.contains(start_x, start_y))
                    {
                        set_focus(control.target.id);
                        return activate(control);
                    }
                const auto popup = menu_layout();
                if (!menu_parents_.empty() && popup.back().contains(x, y) && popup.back().contains(start_x, start_y))
                {
                    back_menu();
                    return true;
                }
                const auto actions = menu_toolbar();
                for (std::size_t i = 0; i < actions.size(); ++i)
                {
                    const auto hit = footer_touch_rect(toolbar_rect(actions, i), actions[i]);
                    if (hit.contains(x, y) && hit.contains(start_x, start_y))
                    {
                        if (actions[i].button == SCE_CTRL_CIRCLE)
                            back_menu();
                        else
                            for (const auto &control : widgets())
                                if (control.target.id == 2000 + static_cast<int>(menu_selected_) && control.target.enabled)
                                    return activate(control);
                        return true;
                    }
                }
                if (!popup.box.contains(x, y) && !popup.box.contains(start_x, start_y))
                    close_menu();
            }
            return true;
        }
        if (gesture.kind == GestureKind::Tap)
        {
            normalize_focus();
            const auto controls = widgets();
            for (const auto &control : controls)
                if (control.target.enabled && control.target.box.contains(x, y) && control.target.box.contains(start_x, start_y))
                {
                    set_focus(control.target.id);
                    if (control.kind == WidgetKind::Setting)
                    {
                        const int row = control.index;
                        const int slot = reader::ui::settings_slot_in_tab(row);
                        if (row == 1 || row == 2 || row == 9 || row == 21)
                        {
                            const auto track = reader::ui::settings_slider(slot, setting_first_);
                            if (track.contains(x, y))
                            {
                                const int steps = row == 1 ? 4 : row == 9 ? reader::night_dimmer_max
                                                               : row == 21 ? (reader::auto_scroll_speed_max - reader::auto_scroll_speed_min)
                                                                           : 2;
                                const int step = std::max(0, std::min(steps, static_cast<int>(std::lround(static_cast<float>(steps) * (x - track.x) / track.width))));
                                if (row == 1)
                                    set_font_step(step);
                                else if (row == 2)
                                    settings_.spacing = step;
                                else if (row == 21)
                                    settings_.auto_scroll_speed = reader::auto_scroll_speed_min + step;
                                else
                                    settings_.night_dimmer = step;
                                commit_settings_live(row == 1 || row == 2);
                            }
                        }
                        else if (row == 14 || row == 17 || row == 22 || row == 24 || row == 25 || row == 28 || row == 30)
                        {
                            const auto sw = reader::ui::settings_toggle(slot, setting_first_);
                            if (x >= sw.x - 16)
                            {
                                if (row == 14)
                                    settings_.auto_scan_books = !settings_.auto_scan_books;
                                else if (row == 22)
                                    settings_.auto_scroll_auto_advance = !settings_.auto_scroll_auto_advance;
                                else if (row == 24)
                                {
                                    settings_.ui_sounds = !settings_.ui_sounds;
                                    sound_.set_enabled(settings_.ui_sounds);
                                    if (settings_.ui_sounds)
                                        play_sound(reader::sound::Effect::Confirm);
                                }
                                else if (row == 25)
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
                                else if (row == 28)
                                    settings_.dictionary_online = !settings_.dictionary_online;
                                else if (row == 30)
                                    settings_.show_welcome_guide = !settings_.show_welcome_guide;
                                else
                                    settings_.library_show_titles = !settings_.library_show_titles;
                                commit_settings_live(false);
                                if (row == 30)
                                    sync_welcome_guide();
                            }
                        }
                        else if (x >= 412)
                            adjust_setting(row, x < 514 ? -1 : 1);
                        return true;
                    }
                    return activate(control);
                }
            if (screen_ == Screen::Bookmarks && menu_.empty() && !feedback_active() && !online_busy_)
            {
                for (int t = 0; t < 2; ++t)
                {
                    const auto tab_box = reader::ui::bookmarks_tab_rect(t);
                    if (tab_box.contains(x, y) && tab_box.contains(start_x, start_y))
                    {
                        bookmarks_tab_ = t;
                        focus_memory_.erase(focus_key());
                        ++folder_revision_;
                        return true;
                    }
                }
            }
            if (screen_ == Screen::Settings && menu_.empty() && !feedback_active() && !online_busy_)
            {
                for (int t = 0; t < reader::ui::settings_tab_count; ++t)
                {
                    const auto tab_box = reader::ui::settings_tab_rect(t);
                    if (tab_box.contains(x, y) && tab_box.contains(start_x, start_y))
                    {
                        select_settings_tab(t);
                        return true;
                    }
                }
            }
            // The existing legend and sidebar also serve as touch controls;
            // keep them out of the D-pad content focus graph.
            if (!(screen_ == Screen::Reader && immersive_ && menu_.empty() && !feedback_active() && !online_busy_))
            {
                const auto actions = !menu_.empty() ? menu_toolbar() : toolbar();
                for (std::size_t i = 0; i < actions.size(); ++i)
                {
                    auto box = !menu_.empty() ? reader::ui::toolbar_button(i, actions.size()) : toolbar_rect(actions, i);
                    box = footer_touch_rect(box, actions[i]);
                    if (box.contains(x, y) && box.contains(start_x, start_y) && actions[i].enabled)
                    {
                        if (actions[i].command == Command::Button)
                            return input(actions[i].button);
                        return perform(actions[i]);
                    }
                }
            }
            if (!menu_.empty() || feedback_active() || online_busy_)
                return true;
            if (has_sidebar())
                for (int i = 0; i < reader::ui::sidebar_count; ++i)
                {
                    const auto box = reader::ui::sidebar_item(i);
                    if (box.contains(x, y) && box.contains(start_x, start_y))
                    {
                        navigate(i);
                        normalize_focus();
                        return true;
                    }
                }
            if (screen_ != Screen::Reader && screen_ != Screen::Image)
                return true;
        }
        if (!menu_.empty())
            return true;
        if (feedback_active())
            return true;
        if (online_busy_)
            return true;
        if (gesture.kind == GestureKind::Tap && y >= canvas_height() - reader::visual::hint_bar_height && !(screen_ == Screen::Reader && immersive_))
            return true;
        if (gesture.kind == GestureKind::Transform)
        {
            const reader::ui::Rect image_area{48, reader::ui::image_top, 864, reader::ui::image_height};
            if (screen_ == Screen::Image && image_area.contains(start_x, start_y) && image_area.contains(x, y))
                transform_image(gesture);
            return true;
        }
        if (gesture.kind == GestureKind::Hold)
        {
            const int cw = canvas_width();
            const int margin_x = is_portrait() ? 16 : 48;
            if (screen_ == Screen::Reader && x >= margin_x && x < cw - margin_x && y >= reading_area().top &&
                y < reading_area().top + reading_area().height &&
                reader::ui::Rect{margin_x, reading_area().top, cw - 2 * margin_x, reading_area().height}.contains(start_x, start_y))
            {
                enter_passage_selection(offset_at_point(x, y));
                return true;
            }
            return true;
        }
        if (gesture.kind == GestureKind::Swipe)
        {
            const int origin_x = gesture.start_x < 0 ? static_cast<int>(gesture.x - gesture.dx) : start_x;
            const int origin_y = gesture.start_y < 0 ? static_cast<int>(gesture.y - gesture.dy) : start_y;
            const int left = (screen_ == Screen::Contents || screen_ == Screen::OnlineChapters) ? 288 : has_sidebar()           ? 220
                                                                                                    : screen_ == Screen::Reader ? 48
                                                                                                                                : 24;
            const int top = screen_ == Screen::Reader ? reading_area().top : screen_ == Screen::Settings                                                 ? 80
                                                                         : (screen_ == Screen::Contents || screen_ == Screen::OnlineChapters)            ? 136
                                                                         : (screen_ == Screen::Bookmarks || (screen_ == Screen::Library && !importing_)) ? 100
                                                                                                                                                         : 144;
            const int bottom = screen_ == Screen::Reader ? reading_area().top + reading_area().height : 480;
            if (!reader::ui::Rect{left, top, 936 - left, bottom - top}.contains(origin_x, origin_y))
                return true;
            const bool horizontal = std::abs(gesture.dx) > std::abs(gesture.dy);
            const bool forward = horizontal ? gesture.dx < 0 : gesture.dy < 0;
            if (screen_ == Screen::Reader)
            {
                if (std::max(std::abs(gesture.dx), std::abs(gesture.dy)) < 1.5f * std::min(std::abs(gesture.dx), std::abs(gesture.dy)))
                    return true;
                if (horizontal)
                    return input(forward ? SCE_CTRL_RIGHT : SCE_CTRL_LEFT);
                const auto amount = static_cast<std::size_t>(std::max(1, std::min(6, static_cast<int>(std::abs(gesture.dy) / 40))));
                step_reading(forward, amount);
                message_.clear();
                save();
            }
            else if (screen_ == Screen::Novel)
            {
                return input(forward ? SCE_CTRL_DOWN : SCE_CTRL_UP);
            }
            else if (screen_ == Screen::Settings)
            {
                if (horizontal)
                {
                    bool row_hit = false;
                    const auto items = reader::ui::settings_tab_items(static_cast<reader::ui::SettingsTab>(setting_tab_));
                    const int last = std::min(static_cast<int>(items.size()), setting_first_ + reader::ui::settings_visible);
                    for (int slot = setting_first_; slot < last; ++slot)
                        if (reader::ui::settings_row(slot, setting_first_).contains(origin_x, origin_y))
                        {
                            set_focus(1000 + items[static_cast<std::size_t>(slot)]);
                            row_hit = true;
                            break;
                        }
                    if (!row_hit)
                        return true;
                }
                return input(horizontal ? (forward ? SCE_CTRL_RIGHT : SCE_CTRL_LEFT) : (forward ? SCE_CTRL_DOWN : SCE_CTRL_UP));
            }
            else if (screen_ == Screen::Library && !importing_)
            {
                if (!horizontal)
                    move_library_row(forward);
            }
            else if (screen_ == Screen::Library && importing_)
            {
                if (!order_.empty())
                {
                    const auto amount = static_cast<std::size_t>(std::max(1, static_cast<int>(std::abs(horizontal ? gesture.dx : gesture.dy) / 80)));
                    set_item(forward ? std::min(selected_ + amount, order_.size() - 1) : selected_ > amount ? selected_ - amount
                                                                                                            : 0);
                    focus_memory_[focus_key()] = 1000 + selected_;
                }
            }
            else if (screen_ == Screen::Contents || screen_ == Screen::Illustrations ||
                     screen_ == Screen::Catalog || screen_ == Screen::OnlineChapters || screen_ == Screen::Sources || screen_ == Screen::Bookmarks)
            {
                turn_collection_page(forward);
            }
            return true;
        }
        if (gesture.kind != GestureKind::Tap)
            return true;
        if (screen_ == Screen::Reader)
        {
            const auto area = reading_area();
            const int cw = canvas_width();
            const int margin_x = is_portrait() ? 16 : 48;
            if (!immersive_ && y < area.top && start_y < area.top)
            {
                show_more();
                return true;
            }
            const auto strip = reader::ui::reader_progress_strip(is_portrait());
            if (!immersive_ && strip.contains(x, y) && strip.contains(start_x, start_y))
            {
                open_quick_hud(0);
                return true;
            }
            const reader::ui::Rect body{margin_x, area.top, cw - 2 * margin_x, area.height};
            if (!body.contains(x, y) || !body.contains(start_x, start_y))
                return true;
            // Tap an existing highlight to inspect its note, change color, or delete.
            if (const auto hl_id = annotation_at_point(x, y))
            {
                show_highlight_popup(hl_id);
                return true;
            }
            int block_y = area.top;
            const int img_cx = cw / 2;
            for (auto at = top_; at < visible_end(); ++at)
            {
                const auto &block = lines_[at];
                if (block.illustration != reader::no_illustration && y >= block_y && y < block_y + block.height &&
                    (!block.image_width || std::abs(x - img_cx) <= block.image_width / 2))
                {
                    if (start_y < block_y || start_y >= block_y + block.height || (block.image_width && std::abs(start_x - img_cx) > block.image_width / 2))
                        return true;
                    show_illustration(block.illustration, Screen::Reader);
                    return true;
                }
                block_y += block.height;
            }
            const int third = cw / 3;
            const auto zone = [third](int px)
            { return px < third ? 0 : px < 2 * third ? 1
                                                     : 2; };
            if (zone(x) != zone(start_x))
                return true;
            if (x >= third && x < 2 * third)
            {
                if (auto_scroll_active_)
                    toggle_auto_scroll_pause();
                else
                    toggle_immersive();
                return true;
            }
            return input(x < third ? SCE_CTRL_LEFT : SCE_CTRL_RIGHT);
        }
        if (screen_ == Screen::Image)
        {
            const reader::ui::Rect body{48, reader::ui::image_top, 864, reader::ui::image_height};
            if (body.contains(x, y) && body.contains(start_x, start_y))
            {
                auto zoom = gesture;
                zoom.scale = zoom_ > 1 ? 1 / zoom_ : 2;
                transform_image(zoom);
            }
            return true;
        }
        return true;
    }
    bool App::has_sidebar() const
    {
        return screen_ == Screen::Home || (screen_ == Screen::Library && !importing_) ||
               screen_ == Screen::Bookmarks || screen_ == Screen::Settings || screen_ == Screen::About;
    }
    void App::navigate(int destination)
    {
        finish_library_drag();
        if (screen_ == Screen::Library && destination != 1)
            library_assets_.discard_queued_covers();
        const reader::perf::Scope timing(reader::perf::Event::Navigation);
#ifdef NOVELREADER_PROFILE
        if (destination == 1 && !library_first_presented_)
            library_started_ = input_started_ ? input_started_ : reader::perf::now();
#endif
        redraw_ = true;
        const auto origin = screen_;
        const int origin_nav = nav_active_;
        if (origin == Screen::Settings && destination == 3)
            return;
        if (screen_ == Screen::Library && !importing_)
            library_views_[nav_active_] = {selected_filename(), library_query_, filter_, library_search_active_};
        if (screen_ == Screen::Settings)
            cancel_settings();
        save();
        if (destination != 3)
            clear_reading();
        release_image();
        message_.clear();
        nav_selected_ = nav_active_ = destination;
        if (importing_)
        {
            browser_.cancel();
            browser_loading_ = false;
            importing_ = false;
            relink_filename_.clear();
            scan();
        }
        if (destination == 0)
            screen_ = Screen::Home;
        else if (destination == 1)
        {
            screen_ = Screen::Library;
            const auto view = library_views_.find(destination);
            library_query_ = view == library_views_.end() ? "" : view->second.query;
            library_search_active_ = view != library_views_.end() && view->second.search_active;
            filter_ = view == library_views_.end() ? reader::LibraryFilter::All : view->second.filter;
            selected_ = 0;
            const auto keep = view == library_views_.end() ? "" : view->second.filename;
            if (collection_dirty_)
                scan(keep);
            else
                ensure_library_order(keep);
            update_cover();
            save_library_preferences();
        }
        else if (destination == 2)
        {
            screen_ = Screen::Bookmarks;
            bookmarks_return_ = Screen::Home;
            bookmarks_nav_return_ = 0;
            bookmark_selected_ = 0;
        }
        else if (destination == 3)
        {
            previous_settings_ = settings_;
            settings_return_ = origin == Screen::Settings ? Screen::Home : origin;
            settings_nav_return_ = origin_nav;
            settings_sidebar_return_ = true;
            setting_tab_ = 0;
            setting_row_ = 0;
            setting_first_ = 0;
            screen_ = Screen::Settings;
            focus_memory_[static_cast<int>(Screen::Settings)] = 1000;
        }
        else
            screen_ = Screen::About;
        ++folder_revision_;
    }
#ifdef NOVELREADER_PROFILE
    void App::record_view_timing()
    {
        const auto now = reader::perf::now();
        if (screen_ == Screen::Home && startup_started_)
        {
            reader::perf::record(reader::perf::Event::StartupHome, now - startup_started_);
            startup_started_ = 0;
        }
        if (screen_ != Screen::Library || importing_)
        {
            library_started_ = 0;
            return;
        }
        if (!library_started_)
            return;
        if (!library_first_presented_)
        {
            reader::perf::record(reader::perf::Event::FirstLibrary, now - library_started_);
            library_first_presented_ = true;
        }
        for (auto i = library_first(); i < library_end(); ++i)
        {
            const auto &item = entries_[order_[i]];
            if (!item.cover_path.empty() && std::none_of(covers_.begin(), covers_.end(), [&](const CoverTexture &cover)
                                                         { return cover.key == item.path; }))
                return;
        }
        reader::perf::record(reader::perf::Event::FirstLibraryCovers, now - library_started_);
        library_started_ = 0;
    }
#endif
    std::string App::breadcrumb_text() const
    {
        if (screen_ == Screen::Book)
            return "Library  ›  Book Details";
        if (screen_ == Screen::Contents)
            return contents_sections_ ? "Book  ›  Sections" : "Book  ›  Chapters";
        if (screen_ == Screen::Illustrations)
            return "Chapters  ›  Illustrations";
        if (screen_ == Screen::Image)
            return "Illustrations  ›  Viewer";
        if (screen_ == Screen::Library && importing_)
            return relink_filename_.empty() ? "Library  ›  Import Books" : "Library  ›  Locate File";
        if (screen_ == Screen::WifiUpload)
            return "Library  ›  Wi-Fi Upload";
        if (screen_ == Screen::Sources)
            return "Library  ›  Online Novels";
        if (screen_ == Screen::Catalog)
            return "Online  ›  " + online_source_;
        if (screen_ == Screen::Novel)
            return "Online  ›  Novel Details";
        if (screen_ == Screen::OnlineChapters)
            return "Online  ›  Chapters";
        return "NovelReader";
    }
    void App::draw_background() const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        const int top = has_sidebar() ? 0 : 44;
        vita2d_draw_rectangle(0, top, 960, 544 - top, t.bg_top);
    }
    void App::draw_sidebar() const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        const int sw = reader::ui::sidebar_width;
        vita2d_draw_rectangle(0, 0, sw, hint_bar_top, t.sidebar);
        divider(sw - 1, 0, hint_bar_top, true, t.border);
        this->text(16, 45, t.text, 1.00f, "NovelReader", sw - 28, reader::FontRole::Heading);
        divider(12, 60, sw - 24, false, t.border);
        const char *names[] = {"Home", "Library", "Bookmarks", "Settings", "About"};
        const Icon icons[] = {Icon::Home, Icon::Library, Icon::Bookmark, Icon::Settings, Icon::Info};
        for (int i = 0; i < reader::ui::sidebar_count; ++i)
        {
            const auto box = reader::ui::sidebar_item(i);
            const auto memory = focus_memory_.find(focus_key());
            const bool focused = memory != focus_memory_.end() && memory->second == 100 + i && menu_.empty() && !feedback_active();
            const bool active = i == nav_active_;
            if (active)
                rounded(box.x, box.y, box.width, box.height, t.accent_soft, 8);
            else if (focused)
                rounded(box.x, box.y, box.width, box.height, t.surface_raised, 8);
            const unsigned item_tint = (active || focused) ? t.text : t.muted;
            icon(icons[i], box.x + 21, box.y + box.height / 2, active ? t.accent : item_tint, 1.05f);
            this->text(box.x + 41, box.y + box.height / 2 + 8, item_tint, 0.90f, names[i], box.width - 45,
                       active ? reader::FontRole::Heading : reader::FontRole::Interface);
        }
        // Subtle L/R switch affordance near sidebar bottom.
        divider(14, 444, sw - 28, false, t.border);
        controller_icon_scaled(ControllerButton::L, 14, 469, 0.76f, t.muted);
        fonts_.draw(reader::FontRole::Heading, 14, 21, 474, t.text, "L");
        controller_icon_scaled(ControllerButton::R, 40, 469, 0.76f, t.muted);
        fonts_.draw(reader::FontRole::Heading, 14, 47, 474, t.text, "R");
        this->text(70, 476, t.muted, 0.76f, "Switch tab", sw - 76);
    }
    void App::query_system_params()
    {
        int enter_button = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
        if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter_button) >= 0)
            system_circle_confirm_ = enter_button == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE;
        int time_format = SCE_SYSTEM_PARAM_TIME_FORMAT_24HR;
        if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_TIME_FORMAT, &time_format) >= 0)
            system_time_24h_ = time_format != SCE_SYSTEM_PARAM_TIME_FORMAT_12HR;
    }
    void App::refresh_status(std::uint64_t now)
    {
        StatusSnapshot next = status_;
        SceDateTime local{};
        if (sceRtcGetCurrentClockLocalTime(&local) >= 0)
        {
            next.has_time = true;
            next.hour = local.hour;
            next.minute = local.minute;
        }
        const int battery = scePowerGetBatteryLifePercent();
        next.battery_percent = battery >= 0 ? std::min(100, battery) : -1;
        next.charging = next.battery_percent >= 0 && scePowerIsBatteryCharging() != 0;
        next.wifi_state = online_.connection_state();
        if (!status_polled_ || next.has_time != status_.has_time || next.hour != status_.hour ||
            next.minute != status_.minute || next.battery_percent != status_.battery_percent ||
            next.charging != status_.charging || next.wifi_state != status_.wifi_state)
        {
            status_ = next;
            if (status_polled_)
                redraw_ = true;
        }
        status_polled_ = true;
        status_next_poll_ = now + 1000000;
    }
    std::string App::format_clock() const
    {
        if (!status_.has_time)
            return {};
        char buffer[16]{};
        if (system_time_24h_)
        {
            std::snprintf(buffer, sizeof(buffer), "%02u:%02u",
                          static_cast<unsigned>(status_.hour % 24),
                          static_cast<unsigned>(status_.minute % 60));
        }
        else
        {
            const unsigned hour24 = status_.hour % 24;
            const unsigned hour12 = hour24 % 12 ? hour24 % 12 : 12;
            std::snprintf(buffer, sizeof(buffer), "%u:%02u %s",
                          hour12, static_cast<unsigned>(status_.minute % 60),
                          hour24 >= 12 ? "PM" : "AM");
        }
        return buffer;
    }
    void App::draw_status_strip() const
    {
        if (settings_.status_bar == static_cast<int>(reader::StatusBarMode::Off))
            return;
        const bool in_reader = screen_ == Screen::Reader;
        const bool immersive_reader = in_reader && immersive_;
        if (immersive_reader && settings_.status_bar != static_cast<int>(reader::StatusBarMode::Always))
            return;
        const std::string clock_text = format_clock();
        const bool show_battery = status_.battery_percent >= 0;
        const bool show_wifi = status_.wifi_state >= 0;
        const bool show_chapter_pct = in_reader && !lines_.empty();
        std::string ch_pct_text;
        if (show_chapter_pct)
        {
            const int ch_pct = std::max(0, reader::reading_percent(0, 1, lines_[top_].offset, book_.text.size(), visible_end() >= lines_.size()));
            ch_pct_text = std::to_string(ch_pct) + "%";
        }
        if (clock_text.empty() && !show_battery && !show_wifi && !show_chapter_pct)
            return;
        const unsigned pixels = 19;
        const int clock_w = clock_text.empty() ? 0 : fonts_.width(reader::FontRole::Interface, pixels, clock_text);
        const std::string batt_text = show_battery ? std::to_string(status_.battery_percent) + "%" : std::string();
        const int batt_w = show_battery ? fonts_.width(reader::FontRole::Interface, pixels, batt_text) : 0;
        const int ch_w = show_chapter_pct ? fonts_.width(reader::FontRole::Heading, pixels, ch_pct_text) : 0;
        const auto pos = static_cast<reader::StatusBarPosition>(
            std::max(0, std::min(reader::status_bar_position_count - 1, settings_.status_bar_position)));
        const unsigned tone = immersive_reader ? palette().muted : reader::visual::active_theme().muted;
        const unsigned text_tone = immersive_reader ? palette().muted : reader::visual::active_theme().text;
        const unsigned accent_tone = immersive_reader ? palette().accent : reader::visual::active_theme().accent;
        const unsigned pill_fill = (palette().panel & 0x00ffffffu) | 0xb8000000u;

        const int cw = canvas_width(), ch = canvas_height();
        // Bottom-split mode in immersive Reader: Battery/Wi-Fi left, chapter % center, clock right.
        if (immersive_reader && pos == reader::StatusBarPosition::BottomSplit)
        {
            const int bar_y = ch - 34 + draw_y_offset_, bar_h = 26, center_y = bar_y + bar_h / 2, baseline = center_y + 6;
            if (bar_y + bar_h < 0 || bar_y > 544)
                return;
            const int pad_x = 10;
            // Left: Wi-Fi + Battery
            int left_w = 0;
            if (show_wifi)
                left_w += 18;
            if (show_battery)
                left_w += (left_w ? 10 : 0) + 24 + 6 + batt_w;
            if (left_w > 0)
            {
                const int lx = 20;
                reader::visual::rounded(lx - pad_x, bar_y, left_w + pad_x * 2, bar_h, pill_fill, 13);
                int cx = lx;
                if (show_wifi)
                {
                    reader::visual::wifi_icon(cx, center_y, status_.wifi_state == 3, tone);
                    cx += 18 + 10;
                }
                if (show_battery)
                {
                    reader::visual::battery_icon(cx, center_y, status_.battery_percent, status_.charging, tone);
                    cx += 24 + 6;
                    fonts_.draw(reader::FontRole::Interface, pixels, cx, baseline, tone, batt_text);
                }
            }
            // Center: Chapter progress %
            if (show_chapter_pct)
            {
                const int cx = cw / 2 - ch_w / 2;
                reader::visual::rounded(cx - pad_x, bar_y, ch_w + pad_x * 2, bar_h, pill_fill, 13);
                fonts_.draw(reader::FontRole::Heading, pixels, cx, baseline, accent_tone, ch_pct_text);
            }
            // Right: Clock
            if (!clock_text.empty())
            {
                const int rx = cw - 20 - clock_w;
                reader::visual::rounded(rx - pad_x, bar_y, clock_w + pad_x * 2, bar_h, pill_fill, 13);
                fonts_.draw(reader::FontRole::Interface, pixels, rx, baseline, text_tone, clock_text);
            }
            return;
        }

        int total_w = clock_w;
        if (show_chapter_pct)
            total_w += (total_w ? 12 : 0) + ch_w;
        if (show_battery)
            total_w += (total_w ? 12 : 0) + batt_w + 6 + 24;
        if (show_wifi)
            total_w += (total_w ? 10 : 0) + 18;

        const auto strip = reader::ui::status_strip();
        const bool align_left = in_reader && (pos == reader::StatusBarPosition::TopLeft ||
                                              (immersive_reader && pos == reader::StatusBarPosition::BottomLeft));
        const bool align_bottom = immersive_reader && (pos == reader::StatusBarPosition::BottomLeft ||
                                                       pos == reader::StatusBarPosition::BottomRight);
        const int y = (align_bottom ? (ch - 34) : (immersive_reader ? 4 : strip.y)) + draw_y_offset_;
        const int h = align_bottom ? 26 : strip.height;
        if (y + h < 0 || y > 544)
            return;
        const int right = align_left ? (20 + total_w) : (has_sidebar() ? 936 : (cw - 16));
        const int center_y = y + h / 2;
        const int baseline = center_y + 6;
        if (immersive_reader)
        {
            const int pad_x = 10;
            reader::visual::rounded(right - total_w - pad_x, y, total_w + pad_x * 2, h, pill_fill, h / 2);
        }
        int cursor = right;
        if (!clock_text.empty())
        {
            cursor -= clock_w;
            fonts_.draw(reader::FontRole::Interface, pixels, cursor, baseline, text_tone, clock_text);
        }
        if (show_chapter_pct)
        {
            if (!clock_text.empty())
                cursor -= 12;
            cursor -= ch_w;
            fonts_.draw(reader::FontRole::Heading, pixels, cursor, baseline, accent_tone, ch_pct_text);
        }
        if (show_battery)
        {
            if (!clock_text.empty() || show_chapter_pct)
                cursor -= 12;
            cursor -= batt_w;
            fonts_.draw(reader::FontRole::Interface, pixels, cursor, baseline, tone, batt_text);
            cursor -= 6 + 24;
            reader::visual::battery_icon(cursor, center_y, status_.battery_percent, status_.charging, tone);
        }
        if (show_wifi)
        {
            if (!clock_text.empty() || show_chapter_pct || show_battery)
                cursor -= 10;
            cursor -= 18;
            reader::visual::wifi_icon(cursor, center_y, status_.wifi_state == 3, tone);
        }
    }
    void App::draw_chrome() const
    {
        if (has_sidebar() || draw_y_offset_ < 0)
            return;
        using namespace reader::visual;
        const auto &t = active_theme();
        const int cw = canvas_width();
        vita2d_draw_rectangle(0, 0, cw, 44, t.sidebar);
        if (screen_ == Screen::Reader)
        {
            const bool status_top_left = settings_.status_bar != static_cast<int>(reader::StatusBarMode::Off) &&
                                         settings_.status_bar_position == static_cast<int>(reader::StatusBarPosition::TopLeft);
            if (!status_top_left && !is_portrait())
                this->text(16, 30, t.muted, 0.88f, "NovelReader", 190, reader::FontRole::Heading);
            const int max_tw = is_portrait() ? 280 : 480;
            const auto title = fit(publication_.title, 0.96f, max_tw, reader::FontRole::Interface);
            const int width = fonts_.width(reader::FontRole::Interface, 25, title);
            const int tx = is_portrait() ? (status_top_left ? cw - 16 - width : 16) : (cw / 2 - width / 2);
            this->text(tx, 30, t.text, 0.96f, title, max_tw, reader::FontRole::Interface);
        }
        else
        {
            this->text(16, 30, t.text, 0.92f, breadcrumb_text(), 696, reader::FontRole::Heading);
        }
        divider(0, 43, cw, false, t.border);
    }
    void App::draw_home() const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        const auto hs = reader::ui::home_stats(entries_);
        this->text(220, 46, t.text, 1.23f, "Welcome Back", 480, reader::FontRole::Heading);
        const std::string subtitle = hs.books_reading > 0
                                         ? std::to_string(hs.books_reading) + (hs.books_reading == 1 ? " book in progress" : " books in progress") +
                                               "  ·  " + std::to_string(hs.books_total) + (hs.books_total == 1 ? " in library" : " in library")
                                         : "Pick up your story where you left off.";
        this->text(220, 72, t.muted, 0.76f, subtitle, 500);

        const auto recents = reader::ui::recent_books(entries_, 1 + reader::ui::home_shelf_max);
        const auto box = reader::ui::home_continue();
        card(box.x, box.y, box.width, box.height, CardStyle::Elevated, false, 8);
        if (!recents.empty())
        {
            const auto &item = entries_[recents[0]];
            draw_cover(item, box.x + 16, box.y + 22, 102, 154);
            const int left = box.x + 134, width = box.width - 150;
            fonts_.draw(reader::FontRole::Heading, 17, left, box.y + 35, t.accent, "CONTINUE READING");
            const auto rows = ui_wrap(item.title, width, 24, reader::FontRole::Heading, true);
            for (std::size_t i = 0; i < std::min<std::size_t>(2, rows.size()); ++i)
            {
                auto line = i == 1 ? item.title.substr(rows[i].offset) : rows[i].text;
                if (fonts_.title_width(24, line) > width)
                {
                    while (!line.empty() && fonts_.title_width(24, line + "...") > width)
                    {
                        auto last = line.size() - 1;
                        while (last && (static_cast<unsigned char>(line[last]) & 0xc0) == 0x80)
                            --last;
                        line.resize(last);
                    }
                    line += "...";
                }
                fonts_.draw_title(24, left, box.y + 68 + static_cast<int>(i) * 28, t.text, line);
            }
            const std::string ch_text = "Chapter " + std::to_string(item.progress.chapter + 1) + " of " + std::to_string(item.chapters);
            this->text(left, box.y + 130, t.muted, 0.78f, ch_text, width);
            const auto percent = item.progress.percent >= 0 ? std::to_string(item.progress.percent) + "%" : "Started";
            const int pill_w = fonts_.width(reader::FontRole::Heading, 18, percent) + 18;
            const int pill_x = box.x + box.width - 16 - pill_w;
            progress(left, box.y + 158, std::max(24, pill_x - left - 12), std::max(0, item.progress.percent) / 100.f, 5);
            pill(pill_x, box.y + 148, pill_w, 24, t.accent_soft, t.accent);
            fonts_.draw(reader::FontRole::Heading, 18, pill_x + 9, box.y + 166, t.text, percent);
        }
        else
        {
            fonts_.draw(reader::FontRole::Heading, 17, box.x + 22, box.y + 38, t.accent, "GET STARTED");
            this->text(box.x + 22, box.y + 78, t.text, 1.04f, "Your next chapter awaits.", box.width - 44, reader::FontRole::Heading);
            this->text(box.x + 22, box.y + 110, t.muted, 0.80f, "Open Library to import local books or browse online novels.", box.width - 44);
            pill(box.x + 22, box.y + 138, 176, 36, t.accent_soft, t.accent);
            this->text(box.x + 38, box.y + 163, t.text, 0.84f, "Browse Library  ›", 150, reader::FontRole::Heading);
        }

        // Top-right: Flat Reading Stats card (2x2 clean typographic grid)
        const auto sbox = reader::ui::home_stats_card();
        card(sbox.x, sbox.y, sbox.width, sbox.height, CardStyle::Standard, false, 8);
        fonts_.draw(reader::FontRole::Heading, 21, sbox.x + 16, sbox.y + 31, t.muted, "Reading Stats");
        divider(sbox.x + 14, sbox.y + 44, sbox.width - 28, false, t.border);
        const int mid_x = sbox.x + sbox.width / 2;
        const int mid_y = sbox.y + 119;
        divider(mid_x, sbox.y + 54, sbox.height - 66, true, t.border);
        divider(sbox.x + 14, mid_y, sbox.width - 28, false, t.border);
        const auto metric_cell = [&](int cx, int cy, const char *label, const std::string &val, unsigned val_col)
        {
            const std::string clipped = fit(val, 0.92f, 98, reader::FontRole::Heading);
            this->text(cx, cy, val_col, 0.92f, clipped, 98, reader::FontRole::Heading);
            this->text(cx, cy + 23, t.muted, 0.76f, label, 98);
        };
        metric_cell(sbox.x + 16, sbox.y + 79, "Today", reader::format_duration(stats_.today_seconds), t.accent);
        metric_cell(mid_x + 12, sbox.y + 79, "Total", reader::format_duration(stats_.total_seconds), t.text);
        metric_cell(sbox.x + 16, mid_y + 32, "Finished", std::to_string(hs.books_finished), t.text);
        metric_cell(mid_x + 12, mid_y + 32, stats_.pages_turned > 0 ? "Pages" : "Chapters",
                    std::to_string(stats_.pages_turned > 0 ? stats_.pages_turned : hs.chapters_completed), t.text);

        // Bottom-left: Recently Read shelf (flat cards + frameless covers)
        this->text(220, 312, t.text, 0.88f, "Recently Read", 472, reader::FontRole::Heading);
        if (recents.size() > 1)
        {
            const std::size_t shelf_count = std::min<std::size_t>(reader::ui::home_shelf_max, recents.size() - 1);
            for (std::size_t i = 0; i < shelf_count; ++i)
            {
                const auto &item = entries_[recents[i + 1]];
                const auto cbox = reader::ui::home_shelf_item(static_cast<int>(i));
                card(cbox.x, cbox.y, cbox.width, cbox.height, CardStyle::Standard, false, 8);
                draw_cover(item, cbox.x + 42, cbox.y + 10, 68, 94);
                this->text(cbox.x + 10, cbox.y + 124, t.text, 0.80f, item.title, cbox.width - 20, reader::FontRole::Heading);
                const auto pct = item.progress.percent >= 0 ? std::to_string(item.progress.percent) + "%" : "0%";
                const int pct_w = fonts_.width(reader::FontRole::Interface, 18, pct);
                const int bar_w = std::max(20, cbox.width - 28 - pct_w);
                progress(cbox.x + 10, cbox.y + 139, bar_w, std::max(0, item.progress.percent) / 100.f, 4);
                fonts_.draw(reader::FontRole::Interface, 18, cbox.x + cbox.width - 10 - pct_w, cbox.y + 146, t.muted, pct);
            }
        }
        else
        {
            card(220, 322, 472, 156, CardStyle::Recessed, false, 8);
            const std::string empty_msg = "More books you open will appear here.";
            const int w = fonts_.width(reader::FontRole::Interface, 21, empty_msg);
            fonts_.draw(reader::FontRole::Interface, 21, 220 + (472 - w) / 2, 406, t.muted, empty_msg);
        }

        // Bottom-right: Flat Last Bookmark card
        this->text(708, 312, t.text, 0.88f, "Last Bookmark", 228, reader::FontRole::Heading);
        const auto qbox = reader::ui::home_bookmark_card();
        card(qbox.x, qbox.y, qbox.width, qbox.height, CardStyle::Standard, false, 8);
        const auto qb = reader::ui::latest_bookmark(entries_);
        if (qb.valid)
        {
            const auto &item = entries_[qb.entry];
            const auto mark = item.progress.bookmark_at(qb.index);
            icon(Icon::BookmarkFilled, qbox.x + 22, qbox.y + 24, t.accent, 0.95f);
            this->text(qbox.x + 38, qbox.y + 31, t.text, 0.84f, "Go to Passage", qbox.width - 50, reader::FontRole::Heading);
            std::string quote = item.title;
            const auto key = bookmark_key(item, mark);
            for (const auto &preview : bookmark_previews_)
                if (preview.key == key)
                {
                    quote = preview.quote;
                    break;
                }
            rounded(qbox.x + 14, qbox.y + 44, 3, 44, t.accent, 1);
            const auto lines = ui_wrap(quote, qbox.width - 34, 20, reader::FontRole::Interface);
            for (std::size_t i = 0; i < std::min<std::size_t>(2, lines.size()); ++i)
                this->text(qbox.x + 24, qbox.y + 61 + static_cast<int>(i) * 22, t.text, 0.78f, lines[i].text, qbox.width - 34);
            this->text(qbox.x + 14, qbox.y + 116, t.muted, 0.76f, item.title, qbox.width - 28);
            this->text(qbox.x + 14, qbox.y + 141, t.accent, 0.78f,
                       "Ch. " + std::to_string(mark.chapter + 1) + (item.error.empty() ? "  ·  Jump ›" : "  ·  Missing"), qbox.width - 28, reader::FontRole::Heading);
        }
        else
        {
            icon(Icon::Bookmark, qbox.x + qbox.width / 2, qbox.y + 52, t.muted, 1.35f);
            const std::string line1 = "No bookmarks yet";
            const int w1 = fonts_.width(reader::FontRole::Interface, 21, line1);
            fonts_.draw(reader::FontRole::Interface, 21, qbox.x + (qbox.width - w1) / 2, qbox.y + 98, t.text, line1);
            const std::string line2 = "Square saves a passage.";
            const int w2 = fonts_.width(reader::FontRole::Interface, 19, line2);
            fonts_.draw(reader::FontRole::Interface, 19, qbox.x + (qbox.width - w2) / 2, qbox.y + 124, t.muted, line2);
        }
    }
    void App::draw_about() const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        const auto centered = [&](int y, unsigned pixels, unsigned col, const std::string &value,
                                  reader::FontRole role = reader::FontRole::Interface)
        {
            const auto width = fonts_.width(role, pixels, value);
            fonts_.draw(role, pixels, 578 - width / 2, y, col, value);
        };
        this->text(220, 48, t.text, 1.23f, "About", 716, reader::FontRole::Heading);
        vita2d_draw_fill_circle(578, 142, 52, t.surface);
        draw_logo(578, 142, 86, 0xffffffffu);
        centered(220, 32, t.text, "NovelReader", reader::FontRole::Heading);
        const std::string ver = std::string("v") + reader::online::app_version;
        const int vw = fonts_.width(reader::FontRole::Heading, 18, ver) + 22;
        pill(578 - vw / 2, 234, vw, 24, t.accent_soft, t.accent);
        centered(252, 18, t.text, ver, reader::FontRole::Heading);
        centered(286, 21, t.muted, "by basitalitech");
        centered(320, 21, t.text, "A calm, native novel reader for PS Vita.");
        const char *labels[] = {"Check for Updates", "Credits", "License"};
        for (int i = 0; i < 3; ++i)
        {
            const auto box = reader::ui::about_action(i);
            const bool sel = !sidebar_focus_ && about_selected_ == i;
            reader::visual::button(box.x, box.y, box.width, box.height,
                                   sel ? ButtonState::Focused : ButtonState::Normal,
                                   i == 0 ? ButtonStyle::Primary : ButtonStyle::Secondary);
            const unsigned pixels = 22;
            const auto width = fonts_.width(reader::FontRole::Interface, pixels, labels[i]);
            fonts_.draw(reader::FontRole::Interface, pixels, box.x + (box.width - width) / 2, box.y + 32,
                        t.text, labels[i]);
        }
    }
    bool App::perform(const Action &action)
    {
        if (!action.enabled)
            return true;
        redraw_ = true;
        pressed_action_ = action.label;
        pressed_until_ = sceKernelGetProcessTimeWide() + 160000;
        switch (action.command)
        {
        case Command::CloseMenu:
            close_menu();
            break;
        case Command::ReadOnline:
            resume_online();
            break;
        case Command::LocalContents:
            open_local_contents();
            break;
        case Command::OnlineContents:
            screen_ = Screen::OnlineChapters;
            online_selected_ = online_saved_chapter_;
            message_.clear();
            break;
        case Command::Dismiss:
            if (book_search_.pending())
            {
                book_search_.cancel();
                book_search_.matches.clear();
            }
            update_download_ready_ = false;
            message_.clear();
            feedback_page_ = 0;
            break;
        case Command::FeedbackPrevious:
            feedback_rows();
            if (feedback_page_ > 0)
                --feedback_page_;
            break;
        case Command::FeedbackNext:
            if (feedback_page_ + 1 < feedback_pages())
                ++feedback_page_;
            break;
        case Command::CheckUpdates:
        {
            update_download_ready_ = false;
            reader::online::Request request;
            request.action = reader::online::Action::CheckUpdates;
            start_online(request);
            break;
        }
        case Command::DownloadUpdate:
        {
            if (!update_download_ready_ || pending_update_url_.empty())
                break;
            update_download_ready_ = false;
            reader::online::Request request;
            request.action = reader::online::Action::DownloadUpdate;
            request.url = pending_update_url_;
            request.target_path = pending_update_path_;
            request.expected_size = pending_update_size_;
            start_online(request);
            break;
        }
        case Command::WifiUpload:
            start_wifi_upload();
            break;
        case Command::ImportRecursive:
            begin_recursive_import();
            break;
        case Command::ScanBooksFolder:
            scan_books_folder(true);
            break;
        case Command::CheckNewChapters:
            start_batch_check_chapters();
            break;
        case Command::ReloadSources:
            reload_user_sources(true);
            break;
        case Command::ViewSourceIssues:
            show_source_issues();
            break;
        case Command::ShelvesMenu:
            show_shelves_menu();
            break;
        case Command::ManageShelves:
            show_manage_shelves();
            break;
        case Command::SelectShelf:
            if (action.index == 0)
                active_shelf_.clear();
            else if (action.index - 1 < shelves_.shelves.size())
                active_shelf_ = shelves_.shelves[action.index - 1];
            selected_ = 0;
            refresh_library("");
            update_cover();
            save_library_preferences();
            break;
        case Command::NewShelf:
            new_shelf_for_book_ = action.index != 0;
            if (shelves_.shelves.size() >= reader::max_shelves)
            {
                notify("Maximum of 32 shelves reached.");
                break;
            }
            open_keyboard(KeyboardPurpose::NewShelf, u"New shelf name");
            break;
        case Command::RenameShelf:
            if (action.index < shelves_.shelves.size())
            {
                renaming_shelf_ = shelves_.shelves[action.index];
                open_keyboard(KeyboardPurpose::RenameShelf, u"Rename shelf");
            }
            break;
        case Command::DeleteShelf:
            if (action.index < shelves_.shelves.size())
            {
                pending_delete_shelf_ = shelves_.shelves[action.index];
                menu_title_ = "Delete shelf '" + pending_delete_shelf_ + "'?";
                menu_ = {{"Yes, delete shelf", 0, Command::ConfirmDeleteShelf}, {"Cancel", 0}};
                menu_selected_ = 1;
                focus_memory_.erase(100);
                ++folder_revision_;
            }
            break;
        case Command::ConfirmDeleteShelf:
            if (!pending_delete_shelf_.empty())
            {
                const std::string target = pending_delete_shelf_;
                pending_delete_shelf_.clear();
                if (reader::delete_shelf(shelves_, target) && reader::save_shelves(shelves_path, shelves_))
                {
                    if (active_shelf_ == target)
                    {
                        active_shelf_.clear();
                        refresh_library("");
                        save_library_preferences();
                    }
                    notify("Shelf deleted.");
                }
                else
                    message_ = "Could not delete shelf. Check storage.";
            }
            break;
        case Command::BookShelves:
        {
            const std::string target = (screen_ == Screen::Novel || screen_ == Screen::OnlineChapters)
                                           ? (in_library() ? reader::library_identity(online_manifest_, books_directory) : std::string())
                                           : selected_filename();
            if (!target.empty() && target != "@welcome")
                show_book_shelves(target);
            break;
        }
        case Command::ToggleBookShelf:
            if (!shelf_book_target_.empty() && action.index < shelves_.shelves.size())
            {
                const auto &shelf = shelves_.shelves[action.index];
                const bool added = reader::toggle_book_shelf(shelves_, shelf_book_target_, shelf);
                if (reader::save_shelves(shelves_path, shelves_))
                {
                    library_order_dirty_ = true;
                    show_book_shelves(shelf_book_target_);
                    notify(added ? ("Added to " + shelf + ".") : ("Removed from " + shelf + "."));
                }
                else
                {
                    reader::toggle_book_shelf(shelves_, shelf_book_target_, shelf);
                    message_ = "Could not save shelves. Check storage.";
                }
            }
            break;
        case Command::SaveBookmark:
            if (!lines_.empty())
            {
                const auto previous = progress_;
                const reader::BookmarkPosition mark{chapter_, lines_[top_].offset, publication_.online ? publication_.chapters[chapter_].path : ""};
                std::size_t index = 0;
                while (index < progress_.bookmark_count() && !(progress_.bookmark_at(index) == mark))
                    ++index;
                const bool removing = action.button == SCE_CTRL_SQUARE && index < progress_.bookmark_count();
                if (removing)
                    progress_.remove_bookmark(index);
                else if (!progress_.add_bookmark(mark))
                {
                    message_ = "This book has reached its bookmark limit. Remove a saved passage first.";
                    break;
                }
                if (save())
                {
                    if (!removing)
                        play_sound(reader::sound::Effect::Bookmark);
                    notify(removing ? "Bookmark removed." : "Bookmark saved. SELECT returns here.");
                }
                else
                    progress_ = previous;
            }
            break;
        case Command::LocateBook:
            if (!order_.empty() && can_locate(entries_[order_[selected_]]))
            {
                const auto missing = selected_filename();
                begin_import();
                relink_filename_ = missing;
            }
            break;
        case Command::ToggleSections:
            contents_sections_ = !contents_sections_;
            contents_selected_ = contents_sections_ ? 0 : chapter_;
            focus_memory_.erase(focus_key());
            ++folder_revision_;
            break;
        case Command::PageLinks:
            show_page_links(action.index);
            break;
        case Command::FollowLink:
            if (action.index < book_.links.size())
            {
                const auto target = book_.links[action.index].target;
                const auto origin = std::make_pair(chapter_, lines_[top_].offset);
                const auto &chapters = publication_.chapters;
                const auto found = std::find_if(chapters.begin(), chapters.end(), [&](const reader::Chapter &chapter)
                                                { return chapter.path == target.path; });
                if (found == chapters.end())
                {
                    message_ = "This link points outside the readable chapters.";
                    break;
                }
                const auto idx = static_cast<std::size_t>(found - chapters.begin());
                if (idx != chapter_ || lines_.empty())
                {
                    ReaderTask opts;
                    opts.from_link_follow = true;
                    opts.link_origin = origin;
                    start_chapter_load(idx, 0, false, target.fragment, true, &opts);
                }
                else if (open_document_target(target))
                {
                    if (link_returns_.size() >= 16)
                        link_returns_.erase(link_returns_.begin());
                    link_returns_.push_back(origin);
                    save();
                }
            }
            break;
        case Command::ReturnFromLink:
            if (!link_returns_.empty())
            {
                const auto target_chap = link_returns_.back().first;
                const auto target_off = link_returns_.back().second;
                if (target_chap != chapter_ || lines_.empty())
                {
                    ReaderTask opts;
                    opts.from_link_return = true;
                    start_chapter_load(target_chap, target_off, false, {}, true, &opts);
                }
                else if (move_to_position(target_chap, target_off))
                {
                    link_returns_.pop_back();
                    save();
                }
            }
            break;
        case Command::FindInBook:
            show_find();
            break;
        case Command::BookSearchKeyboard:
            book_search_keyboard();
            break;
        case Command::SearchResults:
            show_find(action.index, true);
            break;
        case Command::OpenSearchMatch:
            open_search_match(action.index);
            break;
        case Command::PreviousMatch:
        case Command::NextMatch:
            if (!book_search_.matches.empty())
            {
                const auto count = book_search_.matches.size();
                const auto next = action.command == Command::NextMatch ? (search_selected_ + 1) % count : (search_selected_ + count - 1) % count;
                open_search_match(next);
            }
            break;
        case Command::QuickHud:
            if (screen_ == Screen::Reader)
            {
                if (quick_hud_open_)
                    close_quick_hud(true);
                else
                    open_quick_hud(0);
            }
            break;
        case Command::Speech:
            show_speech();
            break;
        case Command::BookmarkActions:
            focus_memory_.erase(100);
            menu_title_ = "Bookmarks";
            menu_ = {{"Save bookmark", 0, Command::SaveBookmark},
                     {"Go to bookmark", 0, Command::JumpToBookmark, progress_.has_bookmark},
                     {"All bookmarks", 0, Command::Bookmarks}};
            menu_selected_ = 0;
            ++folder_revision_;
            break;
        case Command::JumpToBookmark:
            if (progress_.has_bookmark)
            {
                if (progress_.bookmark_chapter == chapter_)
                {
                    top_ = reader::block_at_offset(lines_, progress_.bookmark);
                    message_.clear();
                    save();
                }
                else
                    start_chapter_load(progress_.bookmark_chapter, progress_.bookmark);
            }
            else
                message_ = "Open Reading controls → Bookmarks to save a bookmark.";
            break;
        case Command::SpeechToggle:
        {
            if (!settings_.tts_enabled)
            {
                notify("Read aloud (TTS) is disabled in Settings → System.");
                break;
            }
            const auto state = speech_.status().state;
            if (state == reader::speech::State::Speaking)
                speech_.pause(true);
            else if (state == reader::speech::State::Paused)
                speech_.pause(false);
            else if (!lines_.empty())
                start_narration();
            show_speech();
            break;
        }
        case Command::SpeechStop:
            speech_.stop();
            speech_deadline_ = 0;
            speech_seen_ = reader::speech::State::Idle;
            speech_active_begin_ = speech_active_end_ = 0;
            save();
            show_speech();
            break;
        case Command::SpeechPrevSentence:
            skip_speech_sentence(false);
            break;
        case Command::SpeechNextSentence:
            skip_speech_sentence(true);
            break;
        case Command::SpeechVoiceMenu:
            show_speech_voices();
            break;
        case Command::SpeechSelectVoice:
            if (action.index < speech_voices_.size())
            {
                settings_.speech_voice = speech_voices_[action.index].id;
                previous_settings_.speech_voice = settings_.speech_voice;
                reader::save_settings(settings_path, settings_);
                notify("TTS voice: " + speech_voices_[action.index].name);
                if (speech_seen_ == reader::speech::State::Speaking || speech_seen_ == reader::speech::State::Paused)
                    start_narration_at(speech_active_begin_ ? speech_active_begin_ : speech_offset_);
            }
            show_speech();
            break;
        case Command::SpeechPitchDown:
        case Command::SpeechPitchUp:
            settings_.speech_pitch = std::max(reader::speech_pitch_min,
                                              std::min(reader::speech_pitch_max,
                                                       settings_.speech_pitch + (action.command == Command::SpeechPitchDown ? -1 : 1)));
            previous_settings_.speech_pitch = settings_.speech_pitch;
            speech_.pitch(settings_.speech_pitch);
            reader::save_settings(settings_path, settings_);
            show_speech();
            break;
        case Command::SpeechReadFromSelection:
            if (settings_.tts_enabled && !lines_.empty())
            {
                if (const auto *ann = annotations_.find(active_annotation_id_))
                    start_narration_at(ann->begin);
                else if (selecting_passage_)
                {
                    const auto off = selection_begin_;
                    cancel_passage_selection();
                    start_narration_at(off);
                }
            }
            break;
        case Command::DictionaryLookup:
            if (!lines_.empty())
                enter_word_lookup(lines_[top_].offset);
            break;
        case Command::DictionaryDefineWord:
            if (const auto *ann = annotations_.find(active_annotation_id_))
            {
                const auto wb = reader::dictionary::word_bounds_at(book_.text, ann->begin);
                if (wb.second > wb.first)
                    lookup_word(book_.text.substr(wb.first, wb.second - wb.first), wb.first, wb.second);
                else
                    lookup_word(ann->quote, ann->begin, ann->end);
            }
            break;
        case Command::DictionarySearchWord:
            open_keyboard(KeyboardPurpose::DictionarySearch, u"Look up word in dictionary", dict_query_);
            break;
        case Command::DictionaryPronounce:
            if (settings_.tts_enabled && !dict_query_.empty())
            {
                const std::string word = !dict_entry_.word.empty() ? dict_entry_.word : dict_query_;
                speech_.speak_word(word, std::min(settings_.speech_rate, 175), resolved_speech_voice_path(), settings_.speech_pitch);
                speech_seen_ = reader::speech::State::Idle;
                speech_active_begin_ = speech_active_end_ = 0;
            }
            break;
        case Command::SpeechAutoAdvance:
            settings_.speech_auto_advance = !settings_.speech_auto_advance;
            if (!reader::save_settings(settings_path, settings_))
            {
                settings_.speech_auto_advance = !settings_.speech_auto_advance;
                notify("Could not save narration settings. Check storage.");
            }
            show_speech();
            break;
        case Command::SpeechTimerMenu:
            menu_title_ = "Sleep timer";
            menu_ = {{"Off", 0, Command::SpeechTimer},
                     {"15 minutes", 0, Command::SpeechTimer, true, 15},
                     {"30 minutes", 0, Command::SpeechTimer, true, 30},
                     {"60 minutes", 0, Command::SpeechTimer, true, 60}};
            menu_selected_ = 0;
            focus_memory_.erase(100);
            ++folder_revision_;
            break;
        case Command::SpeechTimer:
            speech_deadline_ = action.index ? sceKernelGetProcessTimeWide() + action.index * UINT64_C(60000000) : 0;
            show_speech();
            break;
        case Command::SpeechSlower:
        case Command::SpeechFaster:
            settings_.speech_rate = std::max(100, std::min(350, settings_.speech_rate + (action.command == Command::SpeechSlower ? -25 : 25)));
            speech_.rate(settings_.speech_rate);
            if (!reader::save_settings(settings_path, settings_))
                notify("Could not save narration speed. Check storage.");
            show_speech();
            break;
        case Command::AddBook:
            show_add_book();
            break;
        case Command::Online:
        {
            const bool restore_collection = importing_;
            browser_.cancel();
            browser_loading_ = false;
            importing_ = false;
            relink_filename_.clear();
            if (restore_collection)
                scan();
            release_image();
            screen_ = Screen::Sources;
            online_selected_ = 0;
            message_.clear();
            break;
        }
        case Command::ClearSearch:
            if (library_search_active_)
            {
                exit_library_search();
                break;
            }
            library_query_.clear();
            filter_ = reader::LibraryFilter::All;
            active_shelf_.clear();
            selected_ = 0;
            refresh_library("");
            update_cover();
            save_library_preferences();
            break;
        case Command::PreviousPage:
            turn_collection_page(false);
            break;
        case Command::NextPage:
            turn_collection_page(true);
            break;
        case Command::ApplySettings:
            finish_settings(true);
            break;
        case Command::CancelSettings:
            finish_settings(false);
            break;
        case Command::ResetSettings:
        {
            const int sort = settings_.library_sort, filter = settings_.library_filter;
            const std::string shelf = settings_.library_shelf;
            settings_ = reader::Settings{};
            settings_.library_sort = sort;
            settings_.library_filter = filter;
            settings_.library_shelf = shelf;
            commit_settings_live(true);
            sync_welcome_guide();
            notify("Settings reset to defaults.");
            break;
        }
        case Command::HideWelcomeGuide:
        {
            settings_.show_welcome_guide = false;
            commit_settings_live(false);
            sync_welcome_guide();
            if (screen_ == Screen::Book)
                screen_ = Screen::Library;
            notify("Welcome guide hidden. Re-enable in Settings -> Library.");
            break;
        }
        case Command::SettingsNextTab:
            select_settings_tab((setting_tab_ + 1) % reader::ui::settings_tab_count);
            break;
        case Command::ReadingLayoutMenu:
            show_reading_layout_menu();
            break;
        case Command::SetReadingLayout:
            set_reading_layout(static_cast<int>(action.index));
            break;
        case Command::AutoScrollMenu:
            show_auto_scroll_menu();
            break;
        case Command::AutoScrollToggle:
            if (auto_scroll_active_)
                toggle_auto_scroll_pause();
            else
                start_auto_scroll();
            break;
        case Command::AutoScrollStop:
            stop_auto_scroll(true);
            notify("Auto-scroll stopped.");
            break;
        case Command::AutoScrollSlower:
            adjust_auto_scroll_speed(-1);
            show_auto_scroll_menu();
            break;
        case Command::AutoScrollFaster:
            adjust_auto_scroll_speed(1);
            show_auto_scroll_menu();
            break;
        case Command::AutoScrollAutoAdvance:
            settings_.auto_scroll_auto_advance = !settings_.auto_scroll_auto_advance;
            previous_settings_.auto_scroll_auto_advance = settings_.auto_scroll_auto_advance;
            reader::save_settings(settings_path, settings_);
            show_auto_scroll_menu();
            break;
        case Command::HighlightsMenu:
            show_highlights_menu();
            break;
        case Command::StartHighlightSelection:
            if (!lines_.empty())
                enter_passage_selection(lines_[top_].offset);
            break;
        case Command::ViewBookHighlights:
            show_book_highlights(action.index);
            break;
        case Command::HighlightEditNote:
            if (const auto *ann = annotations_.find(active_annotation_id_))
                open_keyboard(KeyboardPurpose::HighlightNote, u"Edit highlight note", ann->note);
            break;
        case Command::HighlightClearNote:
            if (auto *ann = annotations_.find(active_annotation_id_))
            {
                ann->note.clear();
                if (save_book_annotations())
                    notify("Note deleted.");
                else
                    message_ = "Could not update note. Check storage.";
            }
            break;
        case Command::HighlightCycleColor:
            if (auto *ann = annotations_.find(active_annotation_id_))
            {
                ann->color = (ann->color + 1) % reader::highlight_color_count;
                save_book_annotations();
                show_highlight_popup(active_annotation_id_);
            }
            break;
        case Command::HighlightDelete:
            if (annotations_.find(active_annotation_id_))
            {
                pending_delete_annotation_id_ = active_annotation_id_;
                menu_title_ = "Delete this highlight?";
                menu_ = {{"Yes, delete", 0, Command::ConfirmDeleteHighlight}, {"Keep highlight", 0}};
                menu_selected_ = 1;
                focus_memory_.erase(100);
                ++folder_revision_;
            }
            break;
        case Command::ConfirmDeleteHighlight:
            if (pending_delete_annotation_id_)
            {
                const auto id = pending_delete_annotation_id_;
                pending_delete_annotation_id_ = 0;
                active_annotation_id_ = 0;
                if (annotations_.remove(id) && save_book_annotations())
                    notify("Highlight deleted.");
                else
                    message_ = "Could not delete highlight. Check storage.";
            }
            break;
        case Command::DeleteGlobalHighlight:
            if (highlight_selected_ < global_highlights().size())
            {
                menu_title_ = "Delete this highlight?";
                menu_ = {{"Yes, delete", 0, Command::ConfirmDeleteGlobalHighlight}, {"Keep highlight", 0}};
                menu_selected_ = 1;
                focus_memory_.erase(100);
                ++folder_revision_;
            }
            break;
        case Command::ConfirmDeleteGlobalHighlight:
            delete_global_highlight();
            break;
        case Command::ClearGlobalHighlightNote:
            clear_global_highlight_note();
            break;
        case Command::JumpToHighlight:
            if (const auto *ann = annotations_.find(action.index))
            {
                if (ann->chapter != chapter_ || lines_.empty())
                    start_chapter_load(ann->chapter, ann->begin);
                else if (move_to_position(ann->chapter, ann->begin))
                    save();
            }
            break;
        case Command::Illustrations:
            if (screen_ == Screen::Contents && lines_.empty())
            {
                ReaderTask opts;
                opts.open_illustrations = true;
                start_chapter_load(chapter_, progress_.offset, false, {}, true, &opts);
                break;
            }
            illustration_selected_ = 0;
            for (std::size_t i = 0; i < book_.illustrations.size() && !lines_.empty(); ++i)
                if (book_.illustrations[i].offset <= lines_[top_].offset)
                    illustration_selected_ = i;
            screen_ = Screen::Illustrations;
            message_.clear();
            break;

        case Command::BookBookmark:
            if (!order_.empty())
            {
                auto &item = entries_[order_[selected_]];
                auto saved = item.progress;
                if (!item.error.empty())
                {
                    message_ = item.error;
                    break;
                }
                if (!saved.add_bookmark({saved.chapter, saved.offset, saved.chapter_id}))
                {
                    message_ = "This book has reached its bookmark limit. Remove a saved passage first.";
                    break;
                }
                if (reader::save_progress(reader::progress_path(progress_directory, item.filename), saved))
                {
                    item.progress = saved;
                    bookmarks_dirty_ = true;
                    if (item.filename == active_filename_)
                        progress_ = saved;
                    notify("Reading position bookmarked.");
                }
                else
                    message_ = "Could not save bookmark. Check storage.";
            }
            break;
        case Command::RemoveBook:
            if (!removal_filename().empty())
            {
                menu_title_ = "Remove book and saved data?";
                menu_ = {{"Remove and delete saved data", 0, Command::ConfirmRemoveBook}, {"Keep book", 0}};
                menu_selected_ = 1;
                focus_memory_.erase(100);
                ++folder_revision_;
            }
            break;
        case Command::ConfirmRemoveBook:
            if (!library_writable_)
            {
                message_ = "Library index is damaged. Restore it before changing the collection.";
                break;
            }
            if (!removal_filename().empty())
            {
                auto books = library_books_;
                const auto filename = removal_filename();
                books.erase(std::remove(books.begin(), books.end(), filename), books.end());
                if (reader::save_library(library_path, books))
                {
                    library_books_ = std::move(books);
                    reader::remove_book_shelves(shelves_, filename);
                    reader::save_shelves(shelves_path, shelves_);
                    if (!reader::is_online_book(filename) && !reader::valid_device_path(filename))
                    {
                        if (std::find(ignored_books_.begin(), ignored_books_.end(), filename) == ignored_books_.end())
                        {
                            ignored_books_.push_back(filename);
                            reader::save_ignored_books(ignored_path, ignored_books_);
                        }
                    }
                    navigate(1);
                    sidebar_focus_ = false;
                    scan();
                    if (reader::is_epub_book(filename) || reader::is_online_book(filename))
                        thumbnail_generation_[reader::library_book_path(filename, books_directory)] = "";
                    const auto progress = reader::progress_path(progress_directory, filename);
                    const bool progress_removed = std::remove(progress.c_str()) == 0 || errno == ENOENT;
                    std::remove(reader::annotations_path(progress_directory, filename).c_str());
                    highlights_dirty_ = true;
                    if (!progress_removed)
                    {
                        message_ = "Removed from Library, but saved progress could not be deleted. Check storage.";
                        break;
                    }
                    if (reader::is_online_book(filename))
                    {
                        reader::online::Request request;
                        request.action = reader::online::Action::Remove;
                        request.manifest = reader::library_book_path(filename, books_directory);
                        start_online(request);
                    }
                    else
                        notify("Removed from Library and deleted saved progress.");
                }
                else
                    message_ = "Could not update Library. Check storage.";
            }
            break;
        case Command::Search:
            search_library();
            break;
        case Command::Exit:
            if (!save())
                break;
            online_.cancel();
            if (screen_ == Screen::Settings)
                cancel_settings();
            return false;
        case Command::Home:
            navigate(0);
            sidebar_focus_ = true;
            break;
        case Command::Library:
            navigate(1);
            sidebar_focus_ = false;
            break;
        case Command::Import:
            begin_import();
            break;
        case Command::Bookmarks:
            bookmarks_return_ = screen_;
            bookmarks_nav_return_ = nav_active_;
            save();
            screen_ = Screen::Bookmarks;
            bookmark_selected_ = 0;
            nav_active_ = nav_selected_ = 2;
            sidebar_focus_ = false;
            break;
        case Command::DeleteBookmark:
            if (!bookmarks().empty())
            {
                menu_title_ = "Remove this bookmark?";
                menu_ = {{"Yes, remove", 0, Command::ConfirmDeleteBookmark}, {"No, keep", 0}};
                menu_selected_ = 1;
                focus_memory_.erase(100);
                ++folder_revision_;
            }
            break;
        case Command::ConfirmDeleteBookmark:
            delete_bookmark();
            break;
        case Command::Credits:
            retry_available_ = false;
            message_ = "Credits\nNovelReader by basitalitech.\n"
                       "Platform: VitaSDK and vita2d; font rendering: FreeType and the Vita system font.\n"
                       "Interface: Inter by Rasmus Andersson. Reading: Literata and Atkinson Hyperlegible Next project authors.\n"
                       "EPUB: TinyXML-2 10.0.0, minizip from zlib 1.3.1, and zlib. Images: libpng, libjpeg-turbo and JPEG.\n"
                       "Online: Lua 5.4.8, curl 8.17.0, Mbed TLS 3.6.5 and Mozilla CA certificates.\n"
                       "Offline narration: Flite 2.2 by Carnegie Mellon University and contributors, with the CMU SLT English voice and CMU grapheme frontends for external .flitevox voices.\n"
                       "Dictionary: Offline StarDict support and optional online lookup via Free Dictionary API.\n"
                       "Thanks to the Vita homebrew community and all upstream contributors. Books belong to their authors and publishers.";
            break;
        case Command::License:
            retry_available_ = false;
            message_ = "Licenses and notices\nNovelReader is open-source software released under the MIT License (Copyright basitalitech). You are free to fork, modify, and redistribute it with attribution.\n"
                       "Third-party licenses apply to their respective components. Books, artwork, and user-supplied dictionaries retain their original copyrights.\n"
                       "Fonts: Inter, Literata and Atkinson Hyperlegible Next use SIL Open Font License 1.1. Full notices are in app0:/fonts/.\n"
                       "TinyXML-2: zlib license. minizip and zlib: zlib-style permissive licenses. Lua: MIT license. curl: curl permission notice.\n"
                       "Mbed TLS: distributed using its Apache License 2.0 option. Mozilla CA bundle: provenance and license link are in app0:/cacert.pem.\n"
                       "Flite and CMU SLT: Carnegie Mellon University and contributor permissive licenses, with additional notices in Flite COPYING and ACKNOWLEDGEMENTS.\n"
                       "Full bundled notices: app0:/licenses/ contains tinyxml2-LICENSE.txt, minizip-LICENSE.txt, lua-readme.html, curl-COPYING.txt, mbedtls-LICENSE.txt, flite-COPYING.txt and flite-ACKNOWLEDGEMENTS.txt.\n"
                       "VitaSDK, vita2d, FreeType, libpng, JPEG and libjpeg-turbo retain their upstream licenses. Source and dependency references: github.com/basitalitech/NovelReader.";
            break;
        case Command::More:
            show_more();
            break;
        case Command::DownloadAll:
            download_online(true);
            break;
        case Command::DownloadRange:
            if (action.index)
                download_online(false, action.index);
            else
            {
                menu_title_ = "Download from current chapter";
                menu_ = {{"Next 5 chapters", 0, Command::DownloadRange, true, 5},
                         {"Next 10 chapters", 0, Command::DownloadRange, true, 10},
                         {"Next 25 chapters", 0, Command::DownloadRange, true, 25}};
                menu_selected_ = 0;
                focus_memory_.erase(100);
                ++folder_revision_;
            }
            break;
        case Command::ClearOnlineCache:
            menu_title_ = "Clear downloaded chapters?";
            menu_ = {{"Clear chapters", 0, Command::ConfirmClearOnlineCache}, {"Keep downloads", 0}};
            menu_selected_ = 1;
            focus_memory_.erase(100);
            ++folder_revision_;
            break;
        case Command::ConfirmClearOnlineCache:
        {
            reader::online::Request request;
            request.action = reader::online::Action::ClearCache;
            request.manifest = online_manifest_;
            start_online(request);
            break;
        }
        case Command::Sort:
            show_sort();
            break;
        case Command::LibraryLayoutMenu:
            show_library_layout();
            break;
        case Command::LibraryViewGrid:
            settings_.library_view = static_cast<int>(reader::LibraryViewMode::Grid);
            apply_library_layout_change();
            break;
        case Command::LibraryViewList:
            settings_.library_view = static_cast<int>(reader::LibraryViewMode::List);
            apply_library_layout_change();
            break;
        case Command::LibraryGridLarge:
            settings_.library_view = static_cast<int>(reader::LibraryViewMode::Grid);
            settings_.library_grid_size = static_cast<int>(reader::LibraryGridSize::Large);
            apply_library_layout_change();
            break;
        case Command::LibraryGridNormal:
            settings_.library_view = static_cast<int>(reader::LibraryViewMode::Grid);
            settings_.library_grid_size = static_cast<int>(reader::LibraryGridSize::Normal);
            apply_library_layout_change();
            break;
        case Command::LibraryGridCompact:
            settings_.library_view = static_cast<int>(reader::LibraryViewMode::Grid);
            settings_.library_grid_size = static_cast<int>(reader::LibraryGridSize::Compact);
            apply_library_layout_change();
            break;
        case Command::LibraryToggleTitles:
            settings_.library_show_titles = !settings_.library_show_titles;
            apply_library_layout_change();
            break;
        case Command::Jump:
            jump_to_chapter();
            break;
        case Command::Immersive:
            toggle_immersive();
            break;
        case Command::Resume:
            resume_recent();
            break;
        case Command::ResumeBook:
            resume_book(action.index);
            break;
        case Command::ResumeBookmark:
        {
            const auto qb = reader::ui::latest_bookmark(entries_);
            if (qb.valid)
                open_bookmark({qb.entry, qb.index});
            break;
        }
        case Command::Details:
            if (!order_.empty())
            {
                if (reader::is_online_book(selected_filename()))
                    open();
                else
                {
                    screen_ = Screen::Book;
                    update_cover();
                    ++folder_revision_;
                }
            }
            break;
        case Command::Appearance:
            if (screen_ != Screen::Settings)
            {
                settings_return_ = screen_;
                previous_settings_ = settings_;
                settings_nav_return_ = nav_active_;
                settings_sidebar_return_ = sidebar_focus_;
            }
            setting_tab_ = 0;
            setting_row_ = 0;
            setting_first_ = 0;
            screen_ = Screen::Settings;
            nav_active_ = nav_selected_ = 3;
            sidebar_focus_ = false;
            focus_memory_[static_cast<int>(Screen::Settings)] = 1000;
            break;
        case Command::Retry:
            online_read_in_place_ = retry_in_place_;
            pending_bookmark_ = retry_bookmark_;
            start_online(retry_request_);
            break;
        case Command::SortTitle:
        case Command::SortRecent:
        case Command::SortProgress:
        {
            const auto keep = selected_filename();
            sort_ = action.command == Command::SortTitle ? reader::LibrarySort::Title : action.command == Command::SortRecent ? reader::LibrarySort::Recent
                                                                                                                              : reader::LibrarySort::Progress;
            refresh_library(keep);
            update_cover();
            save_library_preferences();
            break;
        }
        case Command::FilterAll:
        case Command::FilterReading:
        case Command::FilterFinished:
            filter_ = action.command == Command::FilterAll ? reader::LibraryFilter::All : action.command == Command::FilterReading ? reader::LibraryFilter::Reading
                                                                                                                                   : reader::LibraryFilter::Finished;
            selected_ = 0;
            refresh_library("");
            update_cover();
            save_library_preferences();
            break;
        case Command::Button:
            return input(action.button, false);
        }
        return true;
    }
    void App::resume_recent()
    {
        const auto recent = reader::ui::recent_book(entries_);
        if (recent == entries_.size())
        {
            notify("Open a book to start your reading journey.");
            return;
        }
        resume_book(recent);
    }
    void App::resume_book(std::size_t entry_index, bool with_bookmark, reader::BookmarkPosition target_bookmark)
    {
        if (entry_index >= entries_.size() || entries_[entry_index].directory)
            return;
        const auto filename = entries_[entry_index].filename;
        library_query_.clear();
        library_search_active_ = false;
        filter_ = reader::LibraryFilter::All;
        refresh_library(filename);
        save_library_preferences();
        update_cover();
        if (with_bookmark)
            open_with_bookmark(target_bookmark);
        else
        {
            open();
            if (screen_ == Screen::Novel)
                resume_online();
        }
    }
    std::uint32_t App::local_ymd() const
    {
        SceDateTime local{};
        if (sceRtcGetCurrentClockLocalTime(&local) >= 0 && local.year >= 2000 && local.month >= 1 && local.month <= 12 &&
            local.day >= 1 && local.day <= 31)
            return static_cast<std::uint32_t>(local.year) * 10000u +
                   static_cast<std::uint32_t>(local.month) * 100u +
                   static_cast<std::uint32_t>(local.day);
        const auto now = std::time(nullptr);
        if (now > 0)
        {
            if (const auto *tm = std::localtime(&now))
                return static_cast<std::uint32_t>(tm->tm_year + 1900) * 10000u +
                       static_cast<std::uint32_t>(tm->tm_mon + 1) * 100u +
                       static_cast<std::uint32_t>(tm->tm_mday);
        }
        return 0;
    }
    void App::tick_reading_stats(std::uint64_t now)
    {
        const bool active = screen_ == Screen::Reader && !reader_busy_ && !lines_.empty() &&
                            menu_.empty() && !feedback_active() && !online_busy_ && !ime_active_;
        if (!active)
        {
            reading_session_tick_ = 0;
            return;
        }
        if (speech_.status().state == reader::speech::State::Speaking || (auto_scroll_active_ && !auto_scroll_paused_))
            reading_last_activity_ = now;
        if (!reading_session_tick_)
        {
            reading_session_tick_ = now;
            if (!reading_last_activity_)
                reading_last_activity_ = now;
            return;
        }
        const std::uint64_t delta = now >= reading_session_tick_ ? now - reading_session_tick_ : 0;
        reading_session_tick_ = now;
        // Ignore suspend/clock jumps (> 5s) and idle periods (> 120s without input or TTS).
        constexpr std::uint64_t max_step_us = UINT64_C(5000000);
        constexpr std::uint64_t idle_limit_us = UINT64_C(120000000);
        if (delta == 0 || delta > max_step_us)
            return;
        if (now >= reading_last_activity_ && now - reading_last_activity_ > idle_limit_us)
            return;
        reading_accum_us_ += delta;
        if (reading_accum_us_ >= UINT64_C(1000000))
        {
            const std::uint64_t whole = reading_accum_us_ / UINT64_C(1000000);
            reading_accum_us_ %= UINT64_C(1000000);
            reader::roll_stats_day(stats_, local_ymd());
            stats_.total_seconds += whole;
            stats_.today_seconds = std::min<std::uint64_t>(86400, stats_.today_seconds + whole);
            stats_dirty_ = true;
        }
    }
    void App::flush_stats()
    {
        if (!stats_dirty_)
            return;
        if (reader::save_stats(stats_path, stats_))
            stats_dirty_ = false;
    }
    void App::panel(int x, int y, int width, int height, bool selected, bool enabled, bool pressed, bool primary) const
    {
        bool interactive = false;
        const auto memory = focus_memory_.find(focus_key());
        bool focused = false;
        for (const auto &control : widgets())
        {
            const auto &box = control.target.box;
            if (box.x == x && box.y == y && box.width == width && box.height == height)
            {
                interactive = true;
                enabled = enabled && control.target.enabled;
                focused = memory != focus_memory_.end() && control.target.id == memory->second;
                pressed = pressed || (control.action.label == pressed_action_ && sceKernelGetProcessTimeWide() < pressed_until_);
                break;
            }
        }
        if (interactive)
        {
            using reader::visual::ButtonState;
            using reader::visual::ButtonStyle;
            reader::visual::button(x, y, width, height, !enabled ? ButtonState::Disabled : pressed           ? ButtonState::Pressed
                                                                                       : focused || selected ? ButtonState::Focused
                                                                                                             : ButtonState::Normal,
                                   primary ? ButtonStyle::Primary : ButtonStyle::Secondary);
        }
        else
            reader::visual::panel(x, y, width, height, false);
    }
    int App::button_hint_width(unsigned button) const
    {
        return reader::visual::controller_icon_width(controller_key(button));
    }
    void App::draw_logo(int x, int y, int size, unsigned tint) const
    {
        if (logo_)
        {
            const float scale = static_cast<float>(size) / vita2d_texture_get_width(logo_.get());
            vita2d_draw_texture_tint_scale(logo_.get(), x - size / 2.f, y - size / 2.f, scale, scale, tint);
        }
        else
            reader::visual::icon(reader::visual::Icon::Book, x, y, tint, size / 28.f);
    }
    void App::button_hint(int x, int y, const Action &action) const
    {
        using namespace reader::visual;
        const auto key = controller_key(action.button);
        if (key == ControllerButton::None)
            return;
        const float scale = 0.80f;
        const int w = static_cast<int>(std::lround(controller_icon_width(key) * scale));
        const int left = x - w / 2;
        const unsigned fg = action.enabled ? reader::visual::text : mix(active_theme().surface, active_theme().muted, 0.55f);
        controller_icon_scaled(key, left, y, scale, fg);
        if (key == ControllerButton::Start || key == ControllerButton::Select || key == ControllerButton::L || key == ControllerButton::R)
        {
            const std::string word = key == ControllerButton::Start ? "START" : key == ControllerButton::Select ? "SELECT"
                                                                            : key == ControllerButton::L        ? "L"
                                                                                                                : "R";
            const int tw = fonts_.width(reader::FontRole::Heading, 14, word);
            fonts_.draw(reader::FontRole::Heading, 14, left + (w - tw) / 2, y + 4,
                        action.enabled ? color(255, 255, 255) : fg, word);
        }
    }
    void App::button(const reader::ui::Rect &box, const Action &action, bool focused, bool primary) const
    {
        const auto &t = reader::visual::active_theme();
        const bool pressed = action.label == pressed_action_ && sceKernelGetProcessTimeWide() < pressed_until_;
        panel(box.x, box.y, box.width, box.height, focused, action.enabled, pressed, primary);
        const auto c = !action.enabled ? reader::visual::mix(t.surface, t.muted, 0.55f) : t.text;
        const bool hint = action.button && box.width >= fonts_.width(reader::FontRole::Interface, 24, action.label) + button_hint_width(action.button) + 44;
        const int hint_width = hint ? button_hint_width(action.button) : 0;
        if (hint)
            button_hint(box.x + 16 + hint_width / 2, box.y + box.height / 2, action);
        const int left = box.x + (hint ? hint_width + 24 : 16), available = box.width - (hint ? hint_width + 36 : 32);
        const auto lines = ui_wrap(action.label, available, 24, reader::FontRole::Interface);
        const auto count = std::min<std::size_t>(2, lines.size());
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto &line = lines[i].text;
            const auto width = fonts_.width(reader::FontRole::Interface, 24, line);
            text(left + (available - width) / 2, box.y + box.height / 2 + 8 + (static_cast<int>(i) * 26 - static_cast<int>(count - 1) * 13), c, 24.f / 26, line, available);
        }
    }
    void App::draw_pager(std::size_t selected, std::size_t count) const
    {
        const auto limit = page_limit();
        text(752, 102, reader::visual::active_theme().muted, 0.8f, "Page " + std::to_string(count ? selected / limit + 1 : 0) + " / " + std::to_string((count + limit - 1) / limit), 184);
    }
    void App::list_row(int y, const std::string &title, const std::string &subtitle, bool selected, bool reading) const
    {
        using namespace reader::visual;
        const auto &t = active_theme();
        const int width = reader::ui::list_right - reader::ui::list_left;
        const int text_width = reader::ui::list_right - 92;
        card(reader::ui::list_left, y, width, reader::ui::library_row_height,
             selected ? CardStyle::Elevated : CardStyle::Standard, selected, 8);
        if (reading)
            rounded(reader::ui::list_left + 3, y + 12, 3, reader::ui::library_row_height - 24, t.accent, 1);
        text(52, y + 31, t.text, 0.98f, title, text_width, selected ? reader::FontRole::Heading : reader::FontRole::Interface);
        text(52, y + 59, reading ? t.accent : t.muted, 0.82f, subtitle, text_width);
        icon(Icon::Chevron, reader::ui::list_right - 22, y + reader::ui::library_row_height / 2,
             selected ? t.accent : t.muted, 1.0f);
    }
    std::string App::fit(std::string text, float scale, int width, reader::FontRole role) const
    {
        const auto pixels = std::max(20u, static_cast<unsigned>(std::lround(26 * scale)));
        const auto key = std::make_tuple(width, pixels, role, text);
        const auto cached = fit_cache_.find(key);
        if (cached != fit_cache_.end())
            return cached->second;
        if (fonts_.width(role, pixels, text) > width)
        {
            while (!text.empty() && fonts_.width(role, pixels, text + "...") > width)
            {
                auto last = text.size() - 1;
                while (last > 0 && (static_cast<unsigned char>(text[last]) & 0xc0) == 0x80)
                    --last;
                text.resize(last);
            }
            text += "...";
        }
        if (std::get<3>(key).size() <= 1024)
        {
            if (fit_cache_.size() >= 128)
                fit_cache_.clear();
            fit_cache_.emplace(key, text);
        }
        return text;
    }
    std::vector<reader::Line> App::ui_wrap(const std::string &value, int width, unsigned pixels, reader::FontRole role, bool title) const
    {
        const auto key = std::make_tuple(width, pixels, role, title, value);
        const auto cached = wrap_cache_.find(key);
        if (cached != wrap_cache_.end())
            return cached->second;
        auto lines = reader::wrap_text(value, width, [&](const std::string &text)
                                       { return title ? fonts_.title_width(pixels, text) : fonts_.width(role, pixels, text); });
        if (value.size() <= 4096)
        {
            if (wrap_cache_.size() >= 32)
                wrap_cache_.clear();
            wrap_cache_.emplace(key, lines);
        }
        return lines;
    }
    void App::text(int x, int y, unsigned color, float scale, const std::string &value, int width,
              reader::FontRole role) const
    {
        const auto clipped = fit(value, scale, width, role);
        fonts_.draw(role, std::max(20u, static_cast<unsigned>(std::lround(26 * scale))), x, y, color, clipped);
    }
    void App::heading(const std::string &title, const std::string &subtitle) const
    {
        text(24, 96, palette().text, 1.15f, title, 688, reader::FontRole::Heading);
        text(24, 125, palette().muted, 0.80f, subtitle, 912);
    }
    void App::draw_night_overlay() const
    {
        const int warmth = std::max(0, std::min(reader::blue_light_warmth_max, settings_.blue_light_warmth));
        if (warmth > 0)
        {
            static constexpr unsigned warmth_alpha[] = {0x00u, 0x1cu, 0x32u, 0x48u};
            // Warm amber tint (R=255, G=140, B=30 in ABGR: 0xAA1e8cff).
            vita2d_draw_rectangle(0, 0, 960, 544, (warmth_alpha[warmth] << 24) | 0x001e8cffu);
        }
        const int dimmer = std::max(0, std::min(reader::night_dimmer_max, settings_.night_dimmer));
        if (dimmer > 0)
        {
            const unsigned alpha = static_cast<unsigned>(std::lround(dimmer * 0.15f * 255.0f));
            vita2d_draw_rectangle(0, 0, 960, 544, alpha << 24);
        }
    }
} // namespace novelreader
