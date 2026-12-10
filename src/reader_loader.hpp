#pragma once

#include "performance.hpp"
#include "reader.hpp"
#include "vita_fonts.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace novelreader
{
    enum class ReaderTaskKind
    {
        OpenBook,
        OpenContents,
        ChangeChapter,
        Reflow
    };

    struct ReaderTask
    {
        ReaderTaskKind kind = ReaderTaskKind::OpenBook;

        // OpenBook / OpenContents inputs
        std::string path;
        std::string filename;
        std::string progress_path;
        std::size_t entry_index = 0;
        bool has_target_bookmark = false;
        std::size_t target_chapter = 0;
        std::size_t target_offset = 0;

        // ChangeChapter inputs
        reader::Publication publication;
        std::size_t chapter_index = 0;
        std::size_t offset = 0;
        bool at_end = false;
        std::string fragment;

        // Reflow inputs (non-owning; App guarantees cancel_and_wait() before mutating/destroying book_)
        const reader::Book *reflow_book = nullptr;

        // Shared layout parameters
        int width = 896;
        int page_height = 340;
        int line_height = 36;
        reader::LayoutOptions options;
        reader::FontMeasureSpec font_spec;
        reader::perf::ReaderLoad perf_load;

        // Post-commit continuation flags
        bool start_page_turn = false;
        bool turn_forward = true;
        bool count_page_turn = false;
        bool from_contents = false;
        bool from_quick_hud = false;
        bool quick_hud_undo = false;
        std::size_t quick_hud_restore_top = 0;
        bool from_link_follow = false;
        std::pair<std::size_t, std::size_t> link_origin = {0, 0};
        bool from_link_return = false;
        bool from_tts_auto = false;
        bool open_illustrations = false;
        bool online_open = false;
        bool online_in_place = false;
        std::string online_identity;
        reader::Progress online_progress;
        bool settings_apply = false;
        bool toggle_immersive = false;
    };

    struct ReaderResult
    {
        bool ok = false;
        bool canceled = false;
        std::string error;
        ReaderTask task;
        reader::Publication publication;
        reader::Progress progress;
        reader::Book book;
        reader::ChapterLayout layout;
        std::vector<std::size_t> page_units;
        std::size_t resolved_chapter = 0;
        std::size_t resolved_offset = 0;
        std::size_t resolved_top = 0;
    };

    // Single persistent background worker for opening publications, loading/probing
    // chapters, and reflowing layouts without blocking the Vita render thread.
    class ReaderLoader
    {
    public:
        using MeasurerFactory = std::function<std::unique_ptr<reader::FontMeasurer>()>;

        explicit ReaderLoader(MeasurerFactory factory = {}) : measurer_factory_(std::move(factory)) {}
        ~ReaderLoader() { stop(); }

        ReaderLoader(const ReaderLoader &) = delete;
        ReaderLoader &operator=(const ReaderLoader &) = delete;

        void set_measurer_factory(MeasurerFactory factory)
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            measurer_factory_ = std::move(factory);
        }

        void start(ReaderTask task)
        {
            cancel_and_wait();
            const std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_)
                return;
            canceled_.store(false, std::memory_order_relaxed);
            stage_ = initial_stage(task.kind);
            pending_ = std::unique_ptr<ReaderTask>(new ReaderTask(std::move(task)));
            ready_.reset();
            if (!worker_.joinable())
                worker_ = std::thread([this]
                                      { run(); });
            wake_.notify_one();
        }

        void cancel()
        {
            canceled_.store(true, std::memory_order_relaxed);
        }

        void cancel_and_wait()
        {
            canceled_.store(true, std::memory_order_relaxed);
            std::unique_lock<std::mutex> lock(mutex_);
            pending_.reset();
            done_.wait(lock, [this]
                       { return !in_flight_ && !pending_; });
            ready_.reset();
        }

        void stop()
        {
            canceled_.store(true, std::memory_order_relaxed);
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                stopping_ = true;
                pending_.reset();
            }
            wake_.notify_one();
            if (worker_.joinable())
                worker_.join();
            const std::lock_guard<std::mutex> lock(mutex_);
            ready_.reset();
        }

        bool busy() const
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            return pending_ != nullptr || in_flight_;
        }

        std::string stage() const
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            return stage_;
        }

        std::unique_ptr<ReaderResult> poll()
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            return std::move(ready_);
        }

    private:
        static std::string initial_stage(ReaderTaskKind kind)
        {
            if (kind == ReaderTaskKind::OpenBook || kind == ReaderTaskKind::OpenContents)
                return "Opening book...";
            if (kind == ReaderTaskKind::ChangeChapter)
                return "Loading chapter...";
            return "Updating layout...";
        }

        void set_stage(const char *text)
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            stage_ = text;
        }

        void run()
        {
            std::unique_ptr<reader::FontMeasurer> measurer;
            std::unique_lock<std::mutex> lock(mutex_);
            while (true)
            {
                wake_.wait(lock, [this]
                           { return stopping_ || pending_ != nullptr; });
                if (stopping_)
                    break;
                auto task = std::move(pending_);
                in_flight_ = true;
                auto factory = measurer_factory_;
                lock.unlock();

                if (!measurer)
                    measurer = factory ? factory() : std::unique_ptr<reader::FontMeasurer>(new reader::FontMeasurer());

                auto result = execute(std::move(*task), *measurer);

                lock.lock();
                in_flight_ = false;
                if (!stopping_)
                    ready_ = std::move(result);
                done_.notify_all();
            }
            // Destroy measurer on the worker thread before exiting.
            lock.unlock();
            measurer.reset();
        }

        std::unique_ptr<ReaderResult> execute(ReaderTask task, reader::FontMeasurer &measurer)
        {
            std::unique_ptr<ReaderResult> res(new ReaderResult());
            res->task = std::move(task);
            const auto &t = res->task;
            try
            {
                if (canceled_.load(std::memory_order_relaxed))
                {
                    res->canceled = true;
                    return res;
                }

                if (t.kind == ReaderTaskKind::OpenBook || t.kind == ReaderTaskKind::OpenContents)
                {
                    set_stage("Opening book...");
                    if (!reader::open_publication(t.path, res->publication, res->error))
                        return res;
                    if (canceled_.load(std::memory_order_relaxed))
                    {
                        res->canceled = true;
                        return res;
                    }
                    if (res->publication.chapters.empty())
                    {
                        res->error = "This book contains no readable chapters.";
                        return res;
                    }
                    res->progress = reader::load_progress(t.progress_path);
                    reader::migrate_txt_progress(res->publication, res->progress);
                    if (res->progress.chapter >= res->publication.chapters.size())
                    {
                        res->progress.chapter = 0;
                        res->progress.offset = 0;
                    }
                    auto &marks = res->progress.other_bookmarks;
                    marks.erase(std::remove_if(marks.begin(), marks.end(), [&](const reader::BookmarkPosition &mark)
                                               { return mark.chapter >= res->publication.chapters.size(); }),
                                marks.end());
                    if (res->progress.has_bookmark && res->progress.bookmark_chapter >= res->publication.chapters.size())
                        res->progress.remove_bookmark(0);

                    if (t.kind == ReaderTaskKind::OpenContents)
                    {
                        res->resolved_chapter = std::min(res->progress.chapter, res->publication.chapters.size() - 1);
                        res->ok = true;
                        return res;
                    }

                    const std::size_t chap = t.has_target_bookmark
                                                 ? std::min(t.target_chapter, res->publication.chapters.size() - 1)
                                                 : res->progress.chapter;
                    const std::size_t off = t.has_target_bookmark ? t.target_offset : res->progress.offset;

                    set_stage("Loading chapter...");
                    if (!reader::load_chapter(res->publication, chap, res->book, res->error, true))
                        return res;
                    if (canceled_.load(std::memory_order_relaxed))
                    {
                        res->canceled = true;
                        return res;
                    }

                    set_stage("Formatting pages...");
                    res->layout = reader::layout_book(res->book, t.width, t.page_height, t.line_height,
                                                      measurer.line_measure(t.font_spec),
                                                      res->task.perf_load.layout_work(), t.options, &canceled_);
                    if (canceled_.load(std::memory_order_relaxed))
                    {
                        res->canceled = true;
                        return res;
                    }
                    res->page_units = reader::page_reading_units(res->book.text, res->layout.blocks, res->layout.pages);
                    res->resolved_chapter = chap;
                    res->resolved_offset = off;
                    res->resolved_top = reader::block_at_offset(res->layout.blocks, off);
                    res->ok = true;
                    return res;
                }

                if (t.kind == ReaderTaskKind::ChangeChapter)
                {
                    set_stage("Loading chapter...");
                    if (!reader::load_chapter(t.publication, t.chapter_index, res->book, res->error, true))
                        return res;
                    if (canceled_.load(std::memory_order_relaxed))
                    {
                        res->canceled = true;
                        return res;
                    }
                    std::size_t offset = t.offset;
                    if (!t.fragment.empty())
                    {
                        const auto anchor = res->book.anchors.find(t.fragment);
                        if (anchor == res->book.anchors.end())
                        {
                            res->error = "This section is missing from the chapter.";
                            return res;
                        }
                        offset = anchor->second;
                    }
                    set_stage("Formatting pages...");
                    res->layout = reader::layout_book(res->book, t.width, t.page_height, t.line_height,
                                                      measurer.line_measure(t.font_spec),
                                                      res->task.perf_load.layout_work(), t.options, &canceled_);
                    if (canceled_.load(std::memory_order_relaxed))
                    {
                        res->canceled = true;
                        return res;
                    }
                    res->page_units = reader::page_reading_units(res->book.text, res->layout.blocks, res->layout.pages);
                    res->resolved_chapter = t.chapter_index;
                    res->resolved_offset = offset;
                    res->resolved_top = t.at_end ? res->layout.pages.back()
                                                 : reader::block_at_offset(res->layout.blocks, offset);
                    res->ok = true;
                    return res;
                }

                // Reflow
                if (!t.reflow_book)
                {
                    res->error = "No book loaded to reflow.";
                    return res;
                }
                set_stage("Updating layout...");
                res->layout = reader::layout_book(*t.reflow_book, t.width, t.page_height, t.line_height,
                                                  measurer.line_measure(t.font_spec),
                                                  nullptr, t.options, &canceled_);
                if (canceled_.load(std::memory_order_relaxed))
                {
                    res->canceled = true;
                    return res;
                }
                res->page_units = reader::page_reading_units(t.reflow_book->text, res->layout.blocks, res->layout.pages);
                res->resolved_offset = t.offset;
                res->resolved_top = reader::block_at_offset(res->layout.blocks, t.offset);
                res->ok = true;
                return res;
            }
            catch (const reader::LayoutCanceled &)
            {
                res->canceled = true;
                res->ok = false;
                return res;
            }
            catch (const std::exception &)
            {
                res->ok = false;
                if (t.kind == ReaderTaskKind::OpenBook)
                    res->error = "Book layout is too large for this version.";
                else if (t.kind == ReaderTaskKind::ChangeChapter)
                    res->error = "Chapter layout is too large for this version.";
                else if (t.kind == ReaderTaskKind::Reflow)
                    res->error = "Layout too large. Previous settings restored.";
                else
                    res->error = "Could not open this book.";
                return res;
            }
        }

        mutable std::mutex mutex_;
        std::condition_variable wake_;
        std::condition_variable done_;
        std::thread worker_;
        MeasurerFactory measurer_factory_;
        std::unique_ptr<ReaderTask> pending_;
        std::unique_ptr<ReaderResult> ready_;
        std::string stage_;
        bool in_flight_ = false;
        bool stopping_ = false;
        std::atomic<bool> canceled_{false};
    };
} // namespace novelreader
