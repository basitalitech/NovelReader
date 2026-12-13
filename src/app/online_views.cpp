#include "app/app_state.hpp"

namespace novelreader
{
    bool App::is_online_screen() const
    {
        return screen_ == Screen::Sources || screen_ == Screen::Catalog || screen_ == Screen::Novel || screen_ == Screen::OnlineChapters;
    }
    std::size_t App::online_size() const
    {
        return screen_ == Screen::Sources ? reader::online::sources().size() : screen_ == Screen::Catalog ? online_catalog_.items.size()
                                                                                                          : online_novel_.chapters.size();
    }
    bool App::in_library() const
    {
        const auto filename = reader::library_identity(online_manifest_, books_directory);
        return std::find(library_books_.begin(), library_books_.end(), filename) != library_books_.end();
    }
    std::string App::removal_filename() const
    {
        const auto filename = (screen_ == Screen::Novel || screen_ == Screen::OnlineChapters) ? (in_library() ? reader::library_identity(online_manifest_, books_directory) : std::string()) : selected_filename();
        for (const auto &item : entries_)
            if (item.filename == filename && item.guide)
                return {};
        return filename;
    }
    void App::resume_online()
    {
        reader::Publication publication;
        if (reader::open_publication(online_manifest_, publication, message_))
        {
            auto saved = reader::load_progress(reader::progress_path(progress_directory, reader::library_identity(online_manifest_, books_directory)));
            reader::online::restore_progress(publication, saved);
            online_read_in_place_ = false;
            begin_online_read(saved.chapter);
        }
    }
    void App::jump_to_chapter()
    {
        const auto count = screen_ == Screen::Contents ? publication_.chapters.size() : online_novel_.chapters.size();
        if (!count)
        {
            notify("This book has no chapters.");
            return;
        }
        open_keyboard(KeyboardPurpose::ChapterJump, u"Jump to chapter number");
    }
    void App::start_online(reader::online::Request request)
    {
        removal_busy_ = request.action == reader::online::Action::Remove || request.action == reader::online::Action::ClearCache;
        request.source = online_source_;
        retry_request_ = request;
        retry_in_place_ = online_read_in_place_;
        retry_bookmark_ = pending_bookmark_;
        retry_available_ = false;
        download_completed_ = download_total_ = 0;
        if (online_.start(request))
        {
            online_busy_ = true;
            message_ = removal_busy_ ? "Updating downloads…" : "Loading... CIRCLE cancels.";
        }
        else
        {
            removal_busy_ = false;
            const auto failure = online_.poll();
            message_ = failure.error.empty() ? "An online operation is already running." : failure.error;
            retry_available_ = true;
        }
    }
    void App::browse_online(const std::string &url, const std::string &query)
    {
        reader::online::Request request;
        request.action = reader::online::Action::Browse;
        request.url = url;
        request.query = query;
        start_online(request);
    }
    void App::refresh_online_novel()
    {
        reader::online::Request request;
        request.action = reader::online::Action::Chapters;
        request.url = online_novel_.url;
        start_online(request);
    }
    void App::begin_online_read(std::size_t chapter)
    {
        reader::online::Request request;
        request.action = reader::online::Action::Read;
        request.novel = online_novel_;
        request.chapter = chapter;
        request.manifest = online_manifest_;
        start_online(request);
    }
    void App::download_online(bool all, std::size_t count)
    {
        if (online_novel_.chapters.empty())
            return;
        reader::online::Request request;
        request.action = reader::online::Action::Download;
        request.novel = online_novel_;
        const auto start = count && screen_ == Screen::Novel ? online_saved_chapter_ : online_selected_;
        request.chapter = std::min(start, online_novel_.chapters.size() - 1);
        request.manifest = online_manifest_;
        request.all = all;
        request.count = count;
        start_online(request);
    }
    void App::search_online()
    {
        open_keyboard(KeyboardPurpose::OnlineSearch, u"Search novels");
    }
    void App::exit_library_search()
    {
        const auto keep = selected_filename();
        library_search_active_ = false;
        library_query_.clear();
        refresh_library(keep);
        update_cover();
        focus_memory_[static_cast<int>(Screen::Library)] = 200;
        ++folder_revision_;
    }
    void App::apply_library_search(const std::string &query)
    {
        library_search_active_ = true;
        library_query_ = query;
        selected_ = 0;
        refresh_library("");
        update_cover();
        focus_memory_[static_cast<int>(Screen::Library)] = order_.empty() ? 200 : 1000;
    }
    void App::search_library()
    {
        open_keyboard(KeyboardPurpose::LibrarySearch, u"Search library (empty clears search)");
    }
    void App::open_keyboard(KeyboardPurpose purpose, const char16_t *title, const std::string &initial_utf8)
    {
        ime_purpose_ = purpose;
        const bool number = purpose == KeyboardPurpose::ChapterJump;
        const std::size_t max_len = number ? 5 : (purpose == KeyboardPurpose::HighlightNote ? 256 : 64);
        SceImeDialogParam param;
        sceImeDialogParamInit(&param);
        param.supportedLanguages = SCE_IME_LANGUAGE_ENGLISH;
        param.type = number ? SCE_IME_TYPE_NUMBER : SCE_IME_TYPE_DEFAULT;
        param.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
        param.title = reinterpret_cast<const SceWChar16 *>(title);
        param.maxTextLength = static_cast<unsigned>(max_len);
        ime_input_[0] = ime_initial_[0] = 0;
        std::size_t out_i = 0;
        for (std::size_t i = 0; i < initial_utf8.size() && out_i < max_len;)
        {
            const unsigned char lead = static_cast<unsigned char>(initial_utf8[i]);
            unsigned cp = lead;
            std::size_t step = 1;
            if (lead >= 0xf0 && i + 3 < initial_utf8.size())
            {
                cp = ((lead & 0x07u) << 18) | ((static_cast<unsigned char>(initial_utf8[i + 1]) & 0x3fu) << 12) |
                     ((static_cast<unsigned char>(initial_utf8[i + 2]) & 0x3fu) << 6) |
                     (static_cast<unsigned char>(initial_utf8[i + 3]) & 0x3fu);
                step = 4;
            }
            else if (lead >= 0xe0 && i + 2 < initial_utf8.size())
            {
                cp = ((lead & 0x0fu) << 12) | ((static_cast<unsigned char>(initial_utf8[i + 1]) & 0x3fu) << 6) |
                     (static_cast<unsigned char>(initial_utf8[i + 2]) & 0x3fu);
                step = 3;
            }
            else if (lead >= 0xc0 && i + 1 < initial_utf8.size())
            {
                cp = ((lead & 0x1fu) << 6) | (static_cast<unsigned char>(initial_utf8[i + 1]) & 0x3fu);
                step = 2;
            }
            i += step;
            if (cp < 0x10000)
                ime_initial_[out_i++] = static_cast<SceWChar16>(cp);
            else if (out_i + 1 < max_len)
            {
                cp -= 0x10000;
                ime_initial_[out_i++] = static_cast<SceWChar16>(0xd800 + (cp >> 10));
                ime_initial_[out_i++] = static_cast<SceWChar16>(0xdc00 + (cp & 0x3ff));
            }
        }
        ime_initial_[out_i] = 0;
        param.initialText = ime_initial_;
        param.inputTextBuffer = ime_input_;
        if (sceImeDialogInit(&param) >= 0)
            ime_active_ = true;
        else
            message_ = number ? "Could not open chapter keyboard. Use left/right to browse chapters." : "Could not open keyboard.";
    }
    bool App::has_online_library_books() const
    {
        for (const auto &item : entries_)
            if (!item.directory && !item.guide && !item.missing && reader::is_online_book(item.filename))
                return true;
        return false;
    }
    void App::start_batch_check_chapters()
    {
        std::vector<std::string> manifests;
        for (const auto &item : entries_)
            if (!item.directory && !item.guide && !item.missing && reader::is_online_book(item.filename))
                manifests.push_back(item.path);
        if (manifests.empty())
        {
            notify("No online novels in your Library to check.");
            return;
        }
        reader::online::Request request;
        request.action = reader::online::Action::BatchCheckChapters;
        request.manifests = std::move(manifests);
        start_online(request);
    }
    void App::reload_user_sources(bool show_toast)
    {
        reader::online::load_user_sources("app0:", user_sources_directory, &source_issues_);
        const auto list = reader::online::sources();
        if (online_selected_ >= list.size())
            online_selected_ = list.empty() ? 0 : list.size() - 1;
        if (source_selected_ >= list.size())
            source_selected_ = 0;
        std::size_t ext_count = 0;
        for (const auto &s : list)
            if (s.external)
                ++ext_count;
        redraw_ = true;
        if (show_toast)
        {
            std::string msg = "Loaded " + std::to_string(list.size()) + " sources";
            if (ext_count > 0)
                msg += " (" + std::to_string(ext_count) + " external)";
            if (!source_issues_.empty())
                msg += " · " + std::to_string(source_issues_.size()) + " failed";
            notify(msg + ".");
        }
    }
    void App::show_source_issues()
    {
        if (source_issues_.empty())
        {
            notify("No custom source errors.");
            return;
        }
        std::string report = "Custom source errors in ux0:data/NovelReader/sources/:\n";
        for (const auto &issue : source_issues_)
            report += "• " + issue.filename + ": " + issue.error + "\n";
        message_ = report;
        feedback_page_ = 0;
        redraw_ = true;
    }
    void App::clear_online_new_chapters(const std::string &manifest)
    {
        if (manifest.empty())
            return;
        reader::online::clear_new_chapters(manifest);
        online_novel_.new_chapters = 0;
        for (auto &item : entries_)
            if (item.path == manifest)
            {
                item.new_chapters = 0;
                break;
            }
    }
    void App::open_online_reader(std::size_t chapter)
    {
        clear_online_new_chapters(online_manifest_);
        if (online_read_in_place_)
        {
            online_read_in_place_ = false;
            ReaderTask opts;
            opts.online_in_place = true;
            start_chapter_load(chapter, pending_offset_, pending_end_, {}, true, &opts);
            return;
        }
        reader::Publication candidate;
        if (!reader::open_publication(online_manifest_, candidate, message_))
            return;
        const auto identity = reader::library_identity(online_manifest_, books_directory);
        auto saved = reader::load_progress(reader::progress_path(progress_directory, identity));
        reader::online::restore_progress(candidate, saved);
        const auto offset = pending_bookmark_ ? pending_bookmark_position_.offset : chapter == saved.chapter ? saved.offset
                                                                                                             : 0;
        ReaderTask opts;
        opts.online_open = true;
        opts.publication = std::move(candidate);
        opts.online_identity = identity;
        opts.online_progress = saved;
        start_chapter_load(chapter, offset, false, {}, true, &opts);
    }
    void App::refresh_online_summary()
    {
        offline_chapters_.clear();
        offline_count_ = 0;
        for (const auto &chapter : online_novel_.chapters)
        {
            const bool available = reader::online::cached(online_manifest_, chapter.url);
            offline_chapters_.push_back(available);
            if (available)
                ++offline_count_;
        }
        online_saved_chapter_ = 0;
        online_started_ = false;
        online_detail_item_ = {};
        online_detail_item_.path = online_manifest_;
        online_detail_item_.title = online_novel_.title;
        online_detail_item_.author = online_novel_.author;
        online_detail_item_.chapters = online_novel_.chapters.size();
        online_detail_item_.filename = "Online";
        reader::Publication publication;
        std::string error;
        if (!online_manifest_.empty() && reader::open_publication(online_manifest_, publication, error))
        {
            auto saved = reader::load_progress(reader::progress_path(progress_directory, reader::library_identity(online_manifest_, books_directory)));
            reader::online::restore_progress(publication, saved);
            online_started_ = reader::reading_started(saved);
            online_saved_chapter_ = saved.chapter;
            online_detail_item_.progress = saved;
            online_detail_item_.cover_path = publication.cover_path;
        }
    }
    void App::tick_online()
    {
        if (ime_active_)
        {
            if (sceImeDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED)
                return;
            redraw_ = true;
            SceImeDialogResult result{};
            sceImeDialogGetResult(&result);
            sceImeDialogTerm();
            ime_active_ = false;
            ++folder_revision_; // Suppress any touch left over from the keyboard.
            if (result.button == SCE_IME_DIALOG_BUTTON_ENTER)
            {
                std::string query;
                const std::size_t read_limit = ime_purpose_ == KeyboardPurpose::HighlightNote ? 256 : 64;
                for (std::size_t i = 0; i < read_limit && ime_input_[i]; ++i)
                {
                    unsigned c = ime_input_[i];
                    if (c >= 0xd800 && c <= 0xdbff && i + 1 < read_limit && ime_input_[i + 1] >= 0xdc00 && ime_input_[i + 1] <= 0xdfff)
                    {
                        c = 0x10000 + (c - 0xd800) * 1024 + ime_input_[++i] - 0xdc00;
                    }
                    if (c < 128)
                        query += static_cast<char>(c);
                    else if (c < 2048)
                    {
                        query += static_cast<char>(0xc0 | (c >> 6));
                        query += static_cast<char>(0x80 | (c & 63));
                    }
                    else if (c < 65536)
                    {
                        query += static_cast<char>(0xe0 | (c >> 12));
                        query += static_cast<char>(0x80 | ((c >> 6) & 63));
                        query += static_cast<char>(0x80 | (c & 63));
                    }
                    else
                    {
                        query += static_cast<char>(0xf0 | (c >> 18));
                        query += static_cast<char>(0x80 | ((c >> 12) & 63));
                        query += static_cast<char>(0x80 | ((c >> 6) & 63));
                        query += static_cast<char>(0x80 | (c & 63));
                    }
                }
                if (ime_purpose_ == KeyboardPurpose::ChapterJump)
                {
                    const auto count = screen_ == Screen::Contents ? publication_.chapters.size() : online_novel_.chapters.size();
                    std::size_t index = 0;
                    if (reader::ui::chapter_number(query, count, index))
                    {
                        if (screen_ == Screen::Contents)
                        {
                            contents_sections_ = false;
                            contents_selected_ = index;
                        }
                        else
                            online_selected_ = index;
                        focus_memory_[static_cast<int>(screen_)] = 1000 + index;
                        message_.clear();
                    }
                    else
                        message_ = "Enter a chapter number from 1 to " + std::to_string(count) + ".";
                }
                else if (ime_purpose_ == KeyboardPurpose::LibrarySearch)
                {
                    apply_library_search(query);
                }
                else if (ime_purpose_ == KeyboardPurpose::BookSearch)
                    begin_book_search(query);
                else if (ime_purpose_ == KeyboardPurpose::HighlightNote)
                {
                    if (auto *ann = annotations_.find(active_annotation_id_))
                    {
                        ann->note = query;
                        if (save_book_annotations())
                            notify(query.empty() ? "Note cleared." : "Note saved.");
                        else
                            message_ = "Could not save note. Check storage.";
                    }
                }
                else if (ime_purpose_ == KeyboardPurpose::NewShelf)
                {
                    const auto clean = reader::normalize_shelf_name(query);
                    if (!reader::valid_shelf_name(clean))
                        message_ = "Enter a valid shelf name (1-32 characters).";
                    else if (!reader::add_shelf(shelves_, clean))
                        message_ = "Shelf already exists or limit (32) reached.";
                    else
                    {
                        if (new_shelf_for_book_ && !shelf_book_target_.empty())
                            reader::toggle_book_shelf(shelves_, shelf_book_target_, clean);
                        if (reader::save_shelves(shelves_path, shelves_))
                        {
                            library_order_dirty_ = true;
                            notify(new_shelf_for_book_ ? ("Created and added to " + clean + ".") : ("Shelf '" + clean + "' created."));
                        }
                        else
                        {
                            reader::delete_shelf(shelves_, clean);
                            message_ = "Could not save shelves. Check storage.";
                        }
                    }
                    new_shelf_for_book_ = false;
                }
                else if (ime_purpose_ == KeyboardPurpose::RenameShelf)
                {
                    const std::string old_name = renaming_shelf_;
                    renaming_shelf_.clear();
                    const auto clean = reader::normalize_shelf_name(query);
                    if (!reader::valid_shelf_name(clean))
                        message_ = "Enter a valid shelf name (1-32 characters).";
                    else if (!reader::rename_shelf(shelves_, old_name, clean))
                        message_ = "Could not rename shelf (name already in use).";
                    else if (reader::save_shelves(shelves_path, shelves_))
                    {
                        if (active_shelf_ == old_name)
                        {
                            active_shelf_ = clean;
                            save_library_preferences();
                        }
                        library_order_dirty_ = true;
                        notify("Shelf renamed to " + clean + ".");
                    }
                    else
                    {
                        reader::rename_shelf(shelves_, clean, old_name);
                        message_ = "Could not save shelves. Check storage.";
                    }
                }
                else if (ime_purpose_ == KeyboardPurpose::DictionarySearch)
                {
                    if (!query.empty())
                        lookup_word(query);
                }
                else
                    browse_online("", query);
            }
        }
        auto update = online_.poll();
        if (update.busy)
        {
            if (dict_lookup_pending_)
            {
                redraw_ = true;
                return;
            }
            if (!online_busy_ || message_ != update.message || download_completed_ != update.completed || download_total_ != update.total)
                redraw_ = true;
            online_busy_ = true;
            message_ = update.message;
            download_completed_ = update.completed;
            download_total_ = update.total;
            return;
        }
        if (!update.done)
            return;
        redraw_ = true;
        if (update.request.action == reader::online::Action::LookupWord)
        {
            dict_lookup_pending_ = false;
            if (!dict_open_)
                return;
            if (!update.error.empty())
            {
                dict_error_ = update.error;
                dict_entry_ = {};
            }
            else
            {
                reader::dictionary::Entry parsed;
                std::string parse_err;
                if (reader::dictionary::parse_free_dictionary_json(update.result.text, parsed, parse_err))
                {
                    if (parsed.word.empty())
                        parsed.word = dict_query_;
                    dictionary_.save_cache(parsed);
                    dict_entry_ = std::move(parsed);
                    dict_error_.clear();
                    dict_scroll_ = 0;
                }
                else
                {
                    dict_entry_ = {};
                    dict_error_ = parse_err.empty() ? ("No definition found for \"" + dict_query_ + "\".") : parse_err;
                }
            }
            return;
        }
        online_busy_ = false;
        removal_busy_ = false;
        if (update.request.action == reader::online::Action::CheckUpdates)
        {
            retry_available_ = false;
            update_download_ready_ = false;
            if (!update.error.empty())
            {
                message_ = update.error;
                return;
            }
            if (update.result.update_available && !update.result.asset_url.empty())
            {
                update_download_ready_ = true;
                pending_update_tag_ = update.result.title;
                pending_update_url_ = update.result.asset_url;
                pending_update_size_ = update.result.asset_size;
                pending_update_path_ = updates_directory + "/NovelReader-" + update.result.title + ".vpk";
                std::string size_str;
                if (pending_update_size_ > 0)
                {
                    char buf[32]{};
                    std::snprintf(buf, sizeof(buf), " (%.1f MB)", static_cast<double>(pending_update_size_) / (1024.0 * 1024.0));
                    size_str = buf;
                }
                message_ = "Update available: " + pending_update_tag_ + size_str +
                           ".\nInstalled: v" + std::string(reader::online::app_version) +
                           ".\nDownload VPK to ux0:data/NovelReader/updates/?";
            }
            else
            {
                message_ = update.result.text;
            }
            return;
        }
        if (update.request.action == reader::online::Action::DownloadUpdate)
        {
            update_download_ready_ = false;
            retry_available_ = !update.error.empty();
            if (!update.error.empty())
            {
                message_ = update.error;
            }
            else
            {
                const auto slash = update.manifest.find_last_of('/');
                const std::string vpk_name = slash == std::string::npos ? update.manifest : update.manifest.substr(slash + 1);
                message_ = "Downloaded " + vpk_name + " to ux0:data/NovelReader/updates/.\nOpen VitaShell and select the VPK to install the update.";
            }
            return;
        }
        if (update.request.action == reader::online::Action::Remove)
        {
            retry_available_ = !update.error.empty();
            if (retry_available_)
                message_ = update.error;
            else
                notify("Book, downloads and saved progress removed.");
            return;
        }
        if (update.request.action == reader::online::Action::BatchCheckChapters)
        {
            std::size_t new_total = 0, updated_novels = 0, failed_novels = 0;
            std::vector<std::string> updated_lines, failed_lines;
            for (const auto &r : update.batch_results)
            {
                if (r.error.empty())
                {
                    refresh_online_library_item(r.manifest);
                    if (r.added_chapters > 0)
                    {
                        ++updated_novels;
                        new_total += r.added_chapters;
                        if (updated_lines.size() < 8)
                            updated_lines.push_back("• " + r.title + " (+" + std::to_string(r.added_chapters) + ")");
                    }
                }
                else
                {
                    ++failed_novels;
                    if (failed_lines.size() < 4)
                        failed_lines.push_back("• " + r.title + ": " + r.error);
                }
            }
            const std::size_t checked = update.batch_results.size();
            retry_available_ = false;
            if (!update.error.empty())
            {
                std::string msg = update.error;
                if (new_total > 0)
                    msg += "\nFound " + std::to_string(new_total) + " new chapters across " + std::to_string(updated_novels) + " novel(s).";
                message_ = msg;
                play_sound(reader::sound::Effect::Notify);
                return;
            }
            if (new_total == 0 && failed_novels == 0)
            {
                notify("All " + std::to_string(checked) + (checked == 1 ? " online novel is" : " online novels are") + " up to date.");
                return;
            }
            std::string summary = "Checked " + std::to_string(checked) + (checked == 1 ? " novel" : " novels") + ": ";
            if (new_total > 0)
                summary += std::to_string(new_total) + (new_total == 1 ? " new chapter" : " new chapters") +
                           " in " + std::to_string(updated_novels) + (updated_novels == 1 ? " novel" : " novels");
            else
                summary += "no new chapters";
            if (failed_novels > 0)
                summary += ", " + std::to_string(failed_novels) + " failed";
            summary += ".";
            for (const auto &line : updated_lines)
                summary += "\n" + line;
            if (updated_novels > updated_lines.size())
                summary += "\n• …and " + std::to_string(updated_novels - updated_lines.size()) + " more";
            for (const auto &line : failed_lines)
                summary += "\n" + line;
            if (failed_novels > failed_lines.size())
                summary += "\n• …and " + std::to_string(failed_novels - failed_lines.size()) + " more error(s)";
            message_ = summary;
            feedback_page_ = 0;
            play_sound(new_total > 0 ? reader::sound::Effect::Notify : reader::sound::Effect::Error);
            return;
        }
        // A chapter refresh can reorder stable bookmark paths; a download can
        // replace chapter text. Refresh only the affected collection member.
        if (update.request.action != reader::online::Action::Browse)
            refresh_online_library_item(update.manifest.empty() ? online_manifest_ : update.manifest);
        download_completed_ = update.completed;
        download_total_ = update.total;
        if (!update.error.empty())
        {
            pending_bookmark_ = false;
            online_read_in_place_ = false;
            retry_available_ = true;
            refresh_online_summary();
            message_ = update.error;
            if (download_total_)
                message_ += "  " + std::to_string(download_completed_) + "/" + std::to_string(download_total_) + " completed.";
            message_ += "  Tap Retry or open Options.";
            return;
        }
        using reader::online::Action;
        if (update.request.action == Action::Browse)
        {
            online_catalog_ = std::move(update.result);
            online_selected_ = 0;
            screen_ = Screen::Catalog;
            online_browse_url_ = update.request.url;
            online_query_ = update.request.query;
            message_ = online_catalog_.items.empty() ? "No novels found. Try Search or another source." : "";
        }
        else if (update.request.action == Action::Chapters)
        {
            online_novel_ = std::move(update.novel);
            online_manifest_ = update.manifest;
            description_row_ = 0;
            clear_online_new_chapters(online_manifest_);
            refresh_online_summary();
            online_selected_ = online_saved_chapter_;
            screen_ = Screen::Novel;
            message_.clear();
        }
        else if (update.request.action == Action::Read)
        {
            online_manifest_ = update.manifest;
            refresh_online_summary();
            open_online_reader(update.request.chapter);
        }
        else
        {
            refresh_online_summary();
            if (update.request.action == Action::ClearCache)
                notify("Downloaded chapters cleared. Reading progress and bookmarks kept.");
            else
                notify("Download complete. " + std::to_string(offline_count_) + " chapters available offline.");
        }
    }
    bool App::input_online(unsigned pressed)
    {
        if (pressed & SCE_CTRL_CIRCLE)
        {
            retry_available_ = false;
            if (screen_ == Screen::Sources)
            {
                screen_ = Screen::Library;
                if (collection_dirty_)
                    scan();
            }
            else if (screen_ == Screen::Catalog)
            {
                screen_ = Screen::Sources;
                online_selected_ = source_selected_;
            }
            else if (screen_ == Screen::Novel)
            {
                screen_ = online_from_library_ ? Screen::Library : Screen::Catalog;
                online_selected_ = catalog_selected_;
                if (online_from_library_ && collection_dirty_)
                    scan();
            }
            else
            {
                screen_ = Screen::Novel;
                online_selected_ = online_saved_chapter_;
            }
            message_.clear();
            return true;
        }
        const auto size = online_size();
        if (screen_ == Screen::Novel)
        {
            if ((pressed & SCE_CTRL_UP) && description_row_)
                --description_row_;
            if ((pressed & SCE_CTRL_DOWN) && description_row_ + 5 < description_lines().size())
                ++description_row_;
        }
        if (size && screen_ != Screen::Novel)
        {
            if ((pressed & SCE_CTRL_UP) && online_selected_)
                --online_selected_;
            if ((pressed & SCE_CTRL_DOWN) && online_selected_ + 1 < size)
                ++online_selected_;
            if (pressed & SCE_CTRL_LEFT)
                online_selected_ = online_selected_ > page_limit() ? online_selected_ - page_limit() : 0;
            if (pressed & SCE_CTRL_RIGHT)
                online_selected_ = std::min(online_selected_ + page_limit(), size - 1);
        }
        if (screen_ == Screen::Sources)
        {
            const auto source_list = reader::online::sources();
            if ((pressed & SCE_CTRL_CROSS) && online_selected_ < source_list.size())
            {
                source_selected_ = online_selected_;
                online_source_ = source_list[online_selected_].id;
                browse_online();
            }
            else if (pressed & SCE_CTRL_SQUARE)
                reload_user_sources(true);
            else if (pressed & SCE_CTRL_TRIANGLE)
                start_batch_check_chapters();
        }
        else if (screen_ == Screen::Catalog)
        {
            if (pressed & SCE_CTRL_SQUARE)
                search_online();
            else if (pressed & SCE_CTRL_SELECT)
                browse_online();
            else if (pressed & SCE_CTRL_TRIANGLE)
                browse_online(online_catalog_.next.empty() ? online_browse_url_ : online_catalog_.next, online_query_);
            else if ((pressed & SCE_CTRL_CROSS) && size)
            {
                catalog_selected_ = online_selected_;
                online_from_library_ = false;
                reader::online::Request request;
                request.action = reader::online::Action::Chapters;
                request.url = online_catalog_.items[online_selected_].url;
                start_online(request);
            }
        }
        else if (screen_ == Screen::Novel)
        {
            if (pressed & SCE_CTRL_CROSS)
            {
                screen_ = Screen::OnlineChapters;
                online_selected_ = online_saved_chapter_;
                message_.clear();
            }
            else if (pressed & SCE_CTRL_SQUARE)
                add_to_library(reader::library_identity(online_manifest_, books_directory));
            else if (pressed & SCE_CTRL_TRIANGLE)
                refresh_online_novel();
            else if (pressed & SCE_CTRL_SELECT)
            {
                resume_online();
            }
        }
        else
        {
            if ((pressed & SCE_CTRL_CROSS) && size)
            {
                online_read_in_place_ = false;
                begin_online_read(online_selected_);
            }
            else if (pressed & SCE_CTRL_SQUARE)
                download_online(false);
            else if (pressed & SCE_CTRL_SELECT)
                download_online(true);
            else if (pressed & SCE_CTRL_TRIANGLE)
                refresh_online_novel();
        }
        return true;
    }
    void App::refresh_online_library_item(const std::string &path)
    {
        if (path.empty())
            return;
        if (path == online_manifest_)
            cover_key_.clear();
        for (auto &item : entries_)
            if (item.path == path)
            {
                invalidate_book_assets(item);
                item.error.clear();
                load_library_item(item);
                defer_thumbnail(item);
                library_order_dirty_ = true;
                bookmarks_dirty_ = true;
                break;
            }
    }
    std::vector<reader::Line> App::description_lines() const
    {
        return ui_wrap(online_novel_.description.empty() ? "No description provided." : online_novel_.description, 412, 22, reader::FontRole::Interface);
    }
    reader::ui::Rect App::details_description(const std::string &title, bool online) const
    {
        const auto rows = std::min<std::size_t>(ui_wrap(title, 412, 30, reader::FontRole::Heading).size(), 3);
        const int top = 112 + static_cast<int>(rows) * 34;
        return {288, top, 412, (online ? 338 : 382) - top};
    }
    void App::draw_online() const
    {
        if (screen_ == Screen::Novel)
        {
            draw_book_details(online_detail_item_, true);
            return;
        }
        if (screen_ == Screen::OnlineChapters)
        {
            draw_chapters(true);
            return;
        }
        const auto source_list = screen_ == Screen::Sources ? reader::online::sources() : std::vector<reader::online::Source>{};
        const auto title = screen_ == Screen::Sources ? "Online novels" : screen_ == Screen::Catalog ? "Browse / " + online_source_
                                                                                                     : online_novel_.title;
        std::string subtitle;
        if (screen_ == Screen::Sources)
            subtitle = !source_issues_.empty()
                           ? (std::to_string(source_issues_.size()) + (source_issues_.size() == 1 ? " custom source error — Start for details" : " custom source errors — Start for details"))
                           : "Built-in & ux0:data/NovelReader/sources/";
        else if (screen_ == Screen::Novel)
            subtitle = online_novel_.author;
        else if (screen_ == Screen::OnlineChapters)
            subtitle = std::to_string(offline_count_) + " chapters available offline";
        else if (screen_ == Screen::Catalog && !online_query_.empty())
            subtitle = "Search: " + online_query_;
        else
            subtitle = "Choose your next read";
        heading(title, subtitle);
        const auto size = screen_ == Screen::Sources ? source_list.size() : online_size();
        const auto first = reader::ui::page_first(online_selected_);
        for (auto i = first; i < size && i < first + list_page; ++i)
        {
            const auto y = reader::ui::library_top + static_cast<int>(i - first) * reader::ui::library_pitch;
            std::string label, sub;
            bool reading = false;
            if (screen_ == Screen::Sources)
            {
                const auto &src = source_list[i];
                label = src.name;
                std::string host = src.home.size() > 8 ? src.home.substr(8) : src.home;
                const auto slash = host.find('/');
                if (slash != std::string::npos)
                    host = host.substr(0, slash);
                if (src.overrides_builtin)
                    sub = "Custom override  ·  " + host;
                else if (src.external)
                    sub = "External source  ·  " + host;
                else
                    sub = "Browse public novels  ·  " + host;
            }
            else if (screen_ == Screen::Catalog)
            {
                label = online_catalog_.items[i].title;
                sub = "View details and chapters";
            }
            else
            {
                const auto &chapter = online_novel_.chapters[i];
                label = std::to_string(i + 1) + ". " + chapter.title;
                sub = i < offline_chapters_.size() && offline_chapters_[i] ? "Downloaded / Offline" : chapter.locked ? "Locked"
                                                                                                                     : "Available to download";
                reading = online_started_ && i == online_saved_chapter_;
                if (reading)
                    sub = "Reading / " + sub;
            }
            list_row(y, label, sub, i == online_selected_, reading);
        }
        if (!size)
        {
            reader::visual::card(160, 206, 640, 140, reader::visual::CardStyle::Recessed, false, 8);
            text(200, 282, reader::visual::active_theme().muted, 0.94f, "No results. Try Search or another source.", 560);
        }
        draw_pager(online_selected_, size);
    }
} // namespace novelreader
