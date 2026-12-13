#include "speech.hpp"
#include "slt_engine.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <mutex>
#include <pthread.h>
#include <sys/stat.h>

namespace reader
{
    namespace speech
    {
        namespace
        {
            bool continuation(char c) { return (static_cast<unsigned char>(c) & 0xc0) == 0x80; }
            bool whitespace(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }

            bool is_closing_quote_or_bracket(const std::string &text, std::size_t pos, std::size_t &len)
            {
                if (pos >= text.size())
                    return false;
                const char c = text[pos];
                if (c == '"' || c == '\'' || c == ')' || c == ']')
                {
                    len = 1;
                    return true;
                }
                if (pos + 3 <= text.size())
                {
                    // ” (E2 80 9D), ’ (E2 80 99), 」 (E3 80 8D), 』 (E3 80 8F), ） (EF BC 89)
                    if (text.compare(pos, 3, "\xe2\x80\x9d") == 0 ||
                        text.compare(pos, 3, "\xe2\x80\x99") == 0 ||
                        text.compare(pos, 3, "\xe3\x80\x8d") == 0 ||
                        text.compare(pos, 3, "\xe3\x80\x8f") == 0 ||
                        text.compare(pos, 3, "\xef\xbc\x89") == 0)
                    {
                        len = 3;
                        return true;
                    }
                }
                return false;
            }

            bool is_cjk_terminator(const std::string &text, std::size_t pos)
            {
                if (pos + 3 > text.size())
                    return false;
                // 。 (E3 80 82), ！ (EF BC 81), ？ (EF BC 9F)
                return text.compare(pos, 3, "\xe3\x80\x82") == 0 ||
                       text.compare(pos, 3, "\xef\xbc\x81") == 0 ||
                       text.compare(pos, 3, "\xef\xbc\x9f") == 0;
            }

            bool is_common_abbreviation(const std::string &text, std::size_t begin, std::size_t dot_pos)
            {
                // dot_pos is the index of '.'
                std::size_t word_start = dot_pos;
                while (word_start > begin && std::isalpha(static_cast<unsigned char>(text[word_start - 1])))
                    --word_start;
                if (word_start == dot_pos)
                    return false;
                const std::size_t len = dot_pos - word_start;
                if (len > 4)
                    return false;
                std::string word;
                word.reserve(len);
                for (std::size_t i = word_start; i < dot_pos; ++i)
                    word.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(text[i]))));
                static const char *const abbrevs[] = {
                    "mr", "mrs", "ms", "dr", "st", "prof", "sr", "jr",
                    "vs", "etc", "ch", "no", "vol", "fig", "inc", "ltd"};
                for (const char *a : abbrevs)
                    if (word == a)
                        return true;
                // Single-letter initials like "J. K. Rowling" or "e.g."
                if (len == 1 && (word_start == begin || whitespace(text[word_start - 1]) || text[word_start - 1] == '.'))
                    return true;
                return false;
            }

            bool is_scene_break(const std::string &s)
            {
                bool has_symbol = false;
                for (std::size_t i = 0; i < s.size();)
                {
                    const unsigned char c = static_cast<unsigned char>(s[i]);
                    if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                    {
                        ++i;
                        continue;
                    }
                    if (c == '*' || c == '-' || c == '=' || c == '~' || c == '_' || c == '#')
                    {
                        has_symbol = true;
                        ++i;
                        continue;
                    }
                    // Em-dash / en-dash / horizontal bar / bullet / flower
                    if (i + 3 <= s.size() &&
                        (s.compare(i, 3, "\xe2\x80\x94") == 0 ||
                         s.compare(i, 3, "\xe2\x80\x93") == 0 ||
                         s.compare(i, 3, "\xe2\x80\x95") == 0 ||
                         s.compare(i, 3, "\xe2\x80\xa2") == 0))
                    {
                        has_symbol = true;
                        i += 3;
                        continue;
                    }
                    return false;
                }
                return has_symbol;
            }

            bool next_segment(const Book &book, std::size_t &offset, Segment &result)
            {
                const auto size = book.text.size();
                offset = std::min(offset, size);
                while (offset < size && continuation(book.text[offset]))
                    ++offset;
                while (offset < size)
                {
                    const auto image = std::find_if(book.illustrations.begin(), book.illustrations.end(),
                                                    [offset](const Illustration &item)
                                                    { return item.offset <= offset && offset < item.end; });
                    if (image != book.illustrations.end())
                    {
                        offset = std::min(image->end, size);
                        continue;
                    }
                    if (whitespace(book.text[offset]))
                    {
                        ++offset;
                        continue;
                    }
                    const auto begin = offset;
                    auto limit = std::min(size, begin + max_segment_bytes);
                    for (const auto &item : book.illustrations)
                        if (item.offset > begin)
                            limit = std::min(limit, item.offset);
                    while (limit < size && continuation(book.text[limit]))
                        --limit;
                    auto end = begin;
                    bool saw_newline = false;
                    while (end < limit)
                    {
                        if (is_cjk_terminator(book.text, end) && end + 3 <= limit)
                        {
                            end += 3;
                            std::size_t qlen = 0;
                            while (end < limit && is_closing_quote_or_bracket(book.text, end, qlen) && end + qlen <= limit)
                                end += qlen;
                            break;
                        }
                        const auto c = book.text[end++];
                        if (c == '\n')
                        {
                            saw_newline = true;
                            break;
                        }
                        if (c == '.' || c == '!' || c == '?')
                        {
                            // Keep consecutive punctuation (e.g. "?!", "...") together.
                            bool is_ellipsis = false;
                            if (c == '.' && end < limit && book.text[end] == '.')
                            {
                                is_ellipsis = true;
                                while (end < limit && book.text[end] == '.')
                                    ++end;
                            }
                            else
                            {
                                while (end < limit && (book.text[end] == '!' || book.text[end] == '?'))
                                    ++end;
                            }
                            if (c == '.' && !is_ellipsis && is_common_abbreviation(book.text, begin, end - 1))
                                continue;
                            std::size_t qlen = 0;
                            while (end < limit && is_closing_quote_or_bracket(book.text, end, qlen) && end + qlen <= limit)
                                end += qlen;
                            if (end == size || whitespace(book.text[end]))
                            {
                                if (end < size && book.text[end] == '\n')
                                    saw_newline = true;
                                break;
                            }
                        }
                    }
                    // Prefer a word boundary when bounding a long sentence.
                    if (end == limit && limit < size && !whitespace(book.text[limit]))
                    {
                        auto word = end;
                        while (word > begin && !whitespace(book.text[word - 1]))
                            --word;
                        if (word > begin)
                            end = word;
                    }
                    if (end == begin)
                    {
                        ++offset;
                        continue;
                    }
                    // Trim trailing newline/whitespace from the highlighted span itself.
                    auto span_end = end;
                    while (span_end > begin && whitespace(book.text[span_end - 1]))
                    {
                        if (book.text[span_end - 1] == '\n')
                            saw_newline = true;
                        --span_end;
                    }
                    if (span_end == begin)
                    {
                        offset = end;
                        continue;
                    }
                    std::string slice = book.text.substr(begin, span_end - begin);
                    if (is_scene_break(slice))
                    {
                        offset = end;
                        continue;
                    }
                    if (!saw_newline && end < size && book.text[end] == '\n')
                        saw_newline = true;
                    result = {begin, span_end, std::move(slice), saw_newline};
                    offset = end;
                    return true;
                }
                return false;
            }

            std::string stem_from_filename(const std::string &filename)
            {
                const auto dot = filename.find_last_of('.');
                std::string stem = dot == std::string::npos ? filename : filename.substr(0, dot);
                for (char &c : stem)
                    if (c == '_')
                        c = ' ';
                return stem;
            }

            bool ends_with_flitevox(const std::string &name)
            {
                if (name.size() <= 9)
                    return false;
                const std::string ext = name.substr(name.size() - 9);
                std::string lower = ext;
                for (char &c : lower)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                return lower == ".flitevox";
            }

            std::uint32_t read_u32(const unsigned char *p, bool swap)
            {
                std::uint32_t v = static_cast<std::uint32_t>(p[0]) |
                                  (static_cast<std::uint32_t>(p[1]) << 8) |
                                  (static_cast<std::uint32_t>(p[2]) << 16) |
                                  (static_cast<std::uint32_t>(p[3]) << 24);
                if (swap)
                    v = ((v & 0xffu) << 24) | ((v & 0xff00u) << 8) | ((v & 0xff0000u) >> 8) | ((v & 0xff000000u) >> 24);
                return v;
            }

            bool peek_flitevox_header(const std::string &path, std::string &out_name, std::string &out_lang)
            {
                struct stat st{};
                if (stat(path.c_str(), &st) != 0 || st.st_size <= 32 ||
                    static_cast<std::size_t>(st.st_size) > max_voice_file_bytes)
                    return false;
                std::FILE *fp = std::fopen(path.c_str(), "rb");
                if (!fp)
                    return false;
                char header[32]{};
                const std::size_t hdr_len = 25; // strlen("CMU_FLITE_CG_VOXDATA-v2.0")
                if (std::fread(header, 1, hdr_len + 1, fp) != hdr_len + 1)
                {
                    std::fclose(fp);
                    return false;
                }
                if (std::memcmp(header, "CMU_FLITE_CG_VOXDATA-v2.0", hdr_len) != 0)
                {
                    std::fclose(fp);
                    return false;
                }
                // Next 4 bytes are endianness marker (0x01020304 / 1 in Flite's cst_cg_read_header).
                unsigned char endian_buf[4]{};
                if (std::fread(endian_buf, 1, 4, fp) != 4)
                {
                    std::fclose(fp);
                    return false;
                }
                const std::uint32_t raw_endian = read_u32(endian_buf, false);
                const bool swap = (raw_endian != 1u && read_u32(endian_buf, true) == 1u);

                auto read_str = [&](std::string &dest) -> bool
                {
                    unsigned char len_buf[4]{};
                    if (std::fread(len_buf, 1, 4, fp) != 4)
                        return false;
                    const std::uint32_t n = read_u32(len_buf, swap);
                    if (n == 0 || n > 256)
                        return false;
                    dest.resize(n);
                    if (std::fread(&dest[0], 1, n, fp) != n)
                        return false;
                    while (!dest.empty() && dest.back() == '\0')
                        dest.pop_back();
                    return true;
                };

                for (int i = 0; i < 64; ++i)
                {
                    std::string k, v;
                    if (!read_str(k))
                        break;
                    if (k == "end_of_features")
                        break;
                    if (!read_str(v))
                        break;
                    if (k == "name" && !v.empty())
                        out_name = v;
                    else if (k == "language" && !v.empty())
                        out_lang = v;
                }
                std::fclose(fp);
                return true;
            }
        } // namespace

        std::vector<VoiceInfo> discover_voices(const std::string &voices_directory)
        {
            std::vector<VoiceInfo> voices;
            voices.push_back({"", "SLT (Built-in)", "eng", "", true});
            if (voices_directory.empty())
                return voices;
            const auto close_dir = [](DIR *d)
            { closedir(d); };
            std::unique_ptr<DIR, decltype(close_dir)> dir(opendir(voices_directory.c_str()), close_dir);
            if (!dir)
                return voices;

            std::vector<VoiceInfo> external;
            while (const auto *entry = readdir(dir.get()))
            {
                const std::string filename = entry->d_name;
                if (filename.empty() || filename[0] == '.' || !ends_with_flitevox(filename))
                    continue;
                const std::string full_path = voices_directory + "/" + filename;
                std::string vname, vlang;
                if (!peek_flitevox_header(full_path, vname, vlang))
                    continue;
                if (vname.empty())
                    vname = stem_from_filename(filename);
                if (vlang.empty())
                    vlang = "eng";
                external.push_back({filename, vname, vlang, full_path, false});
                if (external.size() >= 64)
                    break;
            }
            std::sort(external.begin(), external.end(), [](const VoiceInfo &a, const VoiceInfo &b)
                      { return a.name < b.name; });
            for (auto &v : external)
                voices.push_back(std::move(v));
            return voices;
        }

        std::string normalize_speech_text(const std::string &raw)
        {
            std::string out;
            out.reserve(raw.size() + 16);
            for (std::size_t i = 0; i < raw.size();)
            {
                // 3-byte UTF-8 typographic punctuation
                if (i + 3 <= raw.size())
                {
                    if (raw.compare(i, 3, "\xe2\x80\x9c") == 0 || raw.compare(i, 3, "\xe2\x80\x9d") == 0)
                    {
                        out.push_back('"');
                        i += 3;
                        continue;
                    }
                    if (raw.compare(i, 3, "\xe2\x80\x98") == 0 || raw.compare(i, 3, "\xe2\x80\x99") == 0)
                    {
                        out.push_back('\'');
                        i += 3;
                        continue;
                    }
                    if (raw.compare(i, 3, "\xe2\x80\x94") == 0 || raw.compare(i, 3, "\xe2\x80\x93") == 0 ||
                        raw.compare(i, 3, "\xe2\x80\x95") == 0)
                    {
                        out.append(", ");
                        i += 3;
                        continue;
                    }
                    if (raw.compare(i, 3, "\xe2\x80\xa6") == 0)
                    {
                        out.append("...");
                        i += 3;
                        continue;
                    }
                }
                // 2-byte NBSP (C2 A0)
                if (i + 2 <= raw.size() && raw.compare(i, 2, "\xc2\xa0") == 0)
                {
                    out.push_back(' ');
                    i += 2;
                    continue;
                }
                const char c = raw[i];
                if (c == '!' || c == '?')
                {
                    out.push_back(c);
                    while (i < raw.size() && raw[i] == c)
                        ++i;
                    continue;
                }
                if (c == '\r' || c == '\t')
                {
                    out.push_back(' ');
                    ++i;
                    continue;
                }
                out.push_back(c);
                ++i;
            }
            return out;
        }

        std::vector<Segment> segments(const Book &book, std::size_t offset)
        {
            std::vector<Segment> result;
            Segment chunk;
            while (next_segment(book, offset, chunk))
                result.push_back(std::move(chunk));
            return result;
        }

        std::size_t previous_segment_offset(const Book &book, std::size_t current_offset)
        {
            if (book.text.empty() || current_offset == 0)
                return 0;
            const std::size_t clamped = std::min(current_offset, book.text.size());
            // Start scanning up to 2 KiB back (snapped to a paragraph start if possible).
            std::size_t scan = clamped > 2048 ? clamped - 2048 : 0;
            if (scan > 0)
            {
                const auto nl = book.text.find('\n', scan);
                scan = (nl != std::string::npos && nl + 1 < clamped) ? nl + 1 : 0;
            }
            std::size_t prev = 0;
            bool found_any = false;
            Segment chunk;
            while (next_segment(book, scan, chunk))
            {
                if (chunk.begin >= clamped)
                    break;
                prev = chunk.begin;
                found_any = true;
            }
            return found_any ? prev : 0;
        }

        std::size_t next_segment_offset(const Book &book, std::size_t current_offset)
        {
            if (book.text.empty())
                return 0;
            std::size_t scan = std::min(current_offset, book.text.size());
            Segment first, second;
            if (!next_segment(book, scan, first))
                return current_offset;
            if (first.begin > current_offset)
                return first.begin;
            if (next_segment(book, scan, second))
                return second.begin;
            return first.begin;
        }

        struct Player::Impl
        {
            AudioFactory factory;
            pthread_t worker{};
            bool worker_started = false;
            std::atomic<bool> canceled{false}, paused{false};
            std::atomic<int> speed{175};
            std::atomic<int> pitch_level{0};
            mutable std::mutex mutex;
            std::condition_variable wake;
            Status current{State::Idle, 0, {}, 0, 0, 0, {}};
            // Shared lifetime lets UI cancellation wake a producer blocked on a full queue.
            // Access to this handle is guarded by mutex; only the worker closes it.
            std::shared_ptr<Audio> audio;
            explicit Impl(AudioFactory f) : factory(std::move(f)) {}
            struct Work
            {
                Impl *self;
                Book book;
                std::size_t offset;
                std::string voice_path;
            };
            static void *entry(void *argument)
            {
                std::unique_ptr<Work> work(static_cast<Work *>(argument));
                work->self->run(std::move(work->book), work->offset, work->voice_path);
                return nullptr;
            }
            void launch(Book book, std::size_t offset, std::string voice_path)
            {
                std::unique_ptr<Work> work(new Work{this, std::move(book), offset, std::move(voice_path)});
                pthread_attr_t attributes;
                auto error = pthread_attr_init(&attributes);
                if (!error)
                {
                    // The SLT probe on Vita uses this explicit 512 KiB stack budget.
                    error = pthread_attr_setstacksize(&attributes, worker_stack_bytes);
                    if (!error)
                        error = pthread_create(&worker, &attributes, entry, work.get());
                    pthread_attr_destroy(&attributes);
                }
                if (error)
                {
                    fail("Could not create the narration worker (error " + std::to_string(error) + ").");
                    return;
                }
                work.release(); // The worker owns its snapshot after successful creation.
                worker_started = true;
            }
            void fail(const std::string &error)
            {
                std::lock_guard<std::mutex> lock(mutex);
                current.state = State::Error;
                current.error = error;
            }
            bool ready()
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [this]
                          { return canceled || !paused; });
                return !canceled;
            }
            bool write_silence(Audio &out, int sample_rate, int ms)
            {
                if (sample_rate <= 0 || ms <= 0)
                    return true;
                std::size_t remaining = static_cast<std::size_t>(sample_rate) * static_cast<std::size_t>(ms) / 1000u;
                static const std::array<short, 512> zeros{};
                while (remaining > 0)
                {
                    if (!ready() || !out.healthy())
                        return false;
                    const auto take = std::min(remaining, zeros.size());
                    if (!out.write(zeros.data(), take))
                        return false;
                    remaining -= take;
                }
                return true;
            }
            static int callback(const cst_wave *wave, int start, int count, int,
                                cst_audio_streaming_info *info) noexcept
            {
                auto &self = *static_cast<Impl *>(info->userdata);
                try
                {
                    if (!self.ready())
                        return CST_AUDIO_STREAM_STOP;
                    if (count > 0 && !self.audio->write(wave->samples + start, static_cast<std::size_t>(count)))
                    {
                        if (!self.canceled)
                            self.fail("Audio playback failed.");
                        return CST_AUDIO_STREAM_STOP;
                    }
                    return CST_AUDIO_STREAM_CONT;
                }
                catch (...)
                {
                    self.fail("Speech streaming failed.");
                    return CST_AUDIO_STREAM_STOP;
                }
            }
            void run(Book book, std::size_t offset, const std::string &voice_path)
            {
                // Cancellation must remain responsive if another player owns SLT.
                std::unique_lock<std::mutex> engine(SltEngine::mutex(), std::defer_lock);
                while (!engine.try_lock())
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    if (wake.wait_for(lock, std::chrono::milliseconds(10), [this]
                                      { return canceled.load(); }))
                        return;
                }
                if (canceled)
                    return;
                SltEngine *slt = nullptr;
                try
                {
                    slt = &SltEngine::get();
                    std::string active_name, fallback_warning;
                    cst_voice *voice = slt->select_voice(voice_path, active_name, fallback_warning);
                    {
                        std::lock_guard<std::mutex> lock(mutex);
                        current.active_voice = active_name;
                    }
                    const int sample_rate = feat_int(voice->features, "sample_rate");
                    {
                        auto output = std::shared_ptr<Audio>(buffered_audio(factory()));
                        if (!output || !output->open(sample_rate))
                            fail("Could not open the audio output.");
                        else
                        {
                            {
                                std::lock_guard<std::mutex> lock(mutex);
                                audio = output;
                                output->pause(paused);
                                if (canceled)
                                    output->cancel();
                            }
                            Segment chunk;
                            while (next_segment(book, offset, chunk))
                            {
                                if (!ready())
                                    break;
                                {
                                    std::lock_guard<std::mutex> lock(mutex);
                                    current.offset = chunk.begin;
                                    if (current.playback_end == 0)
                                    {
                                        current.playback_begin = chunk.begin;
                                        current.playback_end = chunk.end;
                                    }
                                }
                                output->begin_segment(chunk.begin, chunk.end);
                                slt->configure(callback, this, speed, pitch_level);
                                const std::string spoken = normalize_speech_text(chunk.text);
                                std::unique_ptr<cst_utterance, decltype(&delete_utterance)> utterance(
                                    flite_synth_text(spoken.c_str(), voice), delete_utterance);
                                if (canceled || !output->healthy())
                                    break;
                                if (status_error())
                                    break;
                                // Subtle natural pause between sentences and paragraph breaks.
                                const int base_pause = chunk.paragraph_break ? 320 : 140;
                                const int wpm = std::max(100, std::min(350, speed.load()));
                                const int scaled_pause = base_pause * 175 / wpm;
                                if (offset < book.text.size() && !write_silence(*output, sample_rate, scaled_pause))
                                    break;
                            }
                            // Natural EOF drains queued speech; cancel discards queued speech.
                            output->close();
                            if (!canceled && !output->healthy())
                                fail("Audio playback failed.");
                            std::lock_guard<std::mutex> lock(mutex);
                            const auto range = output->playback_range();
                            if (!canceled && current.state != State::Error)
                            {
                                current.playback_offset = current.offset;
                                current.playback_begin = current.offset;
                            }
                            else if (range.first != unknown_playback_offset)
                            {
                                current.playback_offset = range.first;
                                current.playback_begin = range.first;
                                current.playback_end = range.second;
                            }
                            audio.reset();
                        }
                    }
                }
                catch (const std::exception &)
                {
                    fail("Speech could not start. Check available memory.");
                }
                std::shared_ptr<Audio> remaining;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    remaining = std::move(audio);
                }
                if (remaining)
                {
                    remaining->cancel();
                    remaining->close();
                }
                if (slt)
                    slt->disconnect();
                // Publish completion only after draining, releasing all utterances and
                // disconnecting callback pointers. The UI may immediately start again.
                std::lock_guard<std::mutex> lock(mutex);
                if (!canceled && current.state != State::Error)
                    current.state = State::Finished;
            }
            bool status_error() const
            {
                std::lock_guard<std::mutex> lock(mutex);
                return current.state == State::Error;
            }
        };

        Player::Player(AudioFactory audio) : impl_(new Impl(std::move(audio))) {}
        Player::~Player() { stop(); }
        void Player::stop()
        {
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                impl_->canceled = true;
                if (impl_->audio)
                    impl_->audio->cancel();
            }
            impl_->wake.notify_all();
            if (impl_->worker_started)
            {
                pthread_join(impl_->worker, nullptr);
                impl_->worker_started = false;
            }
            std::lock_guard<std::mutex> lock(impl_->mutex);
            impl_->current.state = State::Idle;
            impl_->current.error.clear();
            impl_->current.playback_begin = 0;
            impl_->current.playback_end = 0;
        }
        void Player::start(const Book &book, std::size_t offset, int words_per_minute,
                           const std::string &voice_path, int pitch_val)
        {
            stop();
            try
            {
                // Keep one immutable text snapshot, then split lazily on the worker.
                // A chapter with many tiny sentences must not allocate millions of chunks.
                Book snapshot;
                snapshot.text = book.text;
                snapshot.illustrations = book.illustrations;
                impl_->canceled = false;
                impl_->paused = false;
                rate(words_per_minute);
                pitch(pitch_val);
                {
                    std::lock_guard<std::mutex> lock(impl_->mutex);
                    impl_->current = {State::Speaking, offset, {}, offset, offset, 0, {}};
                }
                impl_->launch(std::move(snapshot), offset, voice_path);
            }
            catch (const std::exception &)
            {
                impl_->fail("Speech could not start. Check available memory.");
            }
        }
        void Player::speak_word(const std::string &word, int words_per_minute,
                                const std::string &voice_path, int pitch_val)
        {
            if (word.empty())
                return;
            Book one_word;
            one_word.text = word;
            start(one_word, 0, words_per_minute, voice_path, pitch_val);
        }
        void Player::pause(bool paused)
        {
            // Use the same lock as ready() to avoid a lost cancellation/resume wakeup.
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                if (impl_->current.state != State::Speaking && impl_->current.state != State::Paused)
                    return;
                impl_->paused = paused;
                if (impl_->audio)
                    impl_->audio->pause(paused);
                impl_->current.state = paused ? State::Paused : State::Speaking;
            }
            impl_->wake.notify_all();
        }
        void Player::rate(int words_per_minute) { impl_->speed = std::max(100, std::min(350, words_per_minute)); }
        void Player::pitch(int level) { impl_->pitch_level = std::max(speech_pitch_min, std::min(speech_pitch_max, level)); }
        void Player::release_external_voice() { SltEngine::release_external(); }
        Status Player::status() const
        {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            auto current = impl_->current;
            if (impl_->audio)
            {
                const auto range = impl_->audio->playback_range();
                if (range.first != unknown_playback_offset)
                {
                    current.playback_offset = range.first;
                    current.playback_begin = range.first;
                    current.playback_end = range.second;
                }
            }
            return current;
        }

    }
}
