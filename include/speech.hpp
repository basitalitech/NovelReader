#pragma once

#include "reader.hpp"
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace reader
{
    namespace speech
    {

        // Match the SLT stack budget verified by the standalone Vita probe.
        constexpr std::size_t worker_stack_bytes = 512 * 1024;
        constexpr std::size_t max_segment_bytes = 180;
        constexpr std::size_t max_voice_file_bytes = 32 * 1024 * 1024;
        constexpr std::size_t unknown_playback_offset = static_cast<std::size_t>(-1);

        struct VoiceInfo
        {
            std::string id;       // Empty for built-in SLT; filename for external .flitevox.
            std::string name;     // Display label.
            std::string language; // e.g. "eng", "usenglish", "cmu_grapheme_lang".
            std::string path;     // Full filesystem path for external .flitevox.
            bool builtin = false;
        };

        // Always returns built-in SLT first, followed by validated .flitevox files in voices_directory.
        std::vector<VoiceInfo> discover_voices(const std::string &voices_directory);

        struct Segment
        {
            std::size_t begin, end;
            std::string text;
            bool paragraph_break = false;
        };
        // UTF-8 byte offsets remain in the original Book, including skipped illustrations.
        std::vector<Segment> segments(const Book &book, std::size_t offset);
        // Normalizes smart punctuation/dashes/ellipses right before Flite synthesis.
        std::string normalize_speech_text(const std::string &raw);
        // Sentence-step navigation helpers for the TTS mini-player.
        std::size_t previous_segment_offset(const Book &book, std::size_t current_offset);
        std::size_t next_segment_offset(const Book &book, std::size_t current_offset);

        enum class State
        {
            Idle,
            Speaking,
            Paused,
            Finished,
            Error
        };
        struct Status
        {
            State state;
            std::size_t offset;
            std::string error;
            std::size_t playback_offset = 0;
            std::size_t playback_begin = 0;
            std::size_t playback_end = 0;
            std::string active_voice;
        };

        class Audio
        {
        public:
            virtual ~Audio() = default;
            virtual bool open(int sample_rate) = 0;
            virtual bool write(const short *samples, std::size_t count) = 0;
            virtual void close() = 0;
            virtual void pause(bool) {}
            virtual void cancel() {}
            virtual bool healthy() const { return true; }
            virtual void begin_segment(std::size_t) {}
            virtual void begin_segment(std::size_t begin, std::size_t) { begin_segment(begin); }
            virtual std::size_t playback_offset() const { return unknown_playback_offset; }
            virtual std::pair<std::size_t, std::size_t> playback_range() const
            {
                const auto off = playback_offset();
                return {off, off};
            }
        };

        class Player
        {
        public:
            using AudioFactory = std::function<std::unique_ptr<Audio>()>;
            explicit Player(AudioFactory audio);
            ~Player();
            Player(const Player &) = delete;
            Player &operator=(const Player &) = delete;
            void start(const Book &book, std::size_t offset, int words_per_minute = 175,
                       const std::string &voice_path = {}, int pitch = 0);
            void speak_word(const std::string &word, int words_per_minute = 160,
                            const std::string &voice_path = {}, int pitch = 0);
            void stop();
            void pause(bool paused);
            void rate(int words_per_minute);
            void pitch(int level);
            Status status() const;
            static void release_external_voice();

        private:
            struct Impl;
            std::unique_ptr<Impl> impl_;
        };

        // Host builds return a sink that reports unavailable instead of playing audio.
        std::unique_ptr<Audio> platform_audio();
        // A bounded queue separates synthesis from the device's playback clock.
        std::unique_ptr<Audio> buffered_audio(std::unique_ptr<Audio> device);

    }
}
