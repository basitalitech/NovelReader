#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace reader
{
    namespace sound
    {
        constexpr int sample_rate = 48000;
        constexpr std::size_t grain_samples = 512; // ~10.67 ms per SceAudioOut block
        constexpr std::size_t worker_stack_bytes = 64 * 1024;

        enum class Effect : std::size_t
        {
            Focus = 0,
            Confirm = 1,
            Back = 2,
            PageTurn = 3,
            Bookmark = 4,
            Notify = 5,
            Error = 6,
            Count = 7
        };

        class Sink
        {
        public:
            virtual ~Sink() = default;
            virtual bool open(int rate, std::size_t grain) = 0;
            virtual bool write(const short *samples, std::size_t count) = 0;
            virtual void close() = 0;
        };

        // Generates a deterministic 48 kHz mono 16-bit PCM waveform padded to grain_samples.
        std::vector<short> synthesize(Effect effect);
        // On PS Vita returns a double-buffered SceAudioOut sink; on host returns a no-op sink.
        std::unique_ptr<Sink> platform_sink();

        class Engine
        {
        public:
            using SinkFactory = std::function<std::unique_ptr<Sink>()>;
            explicit Engine(SinkFactory factory = platform_sink);
            ~Engine();
            Engine(const Engine &) = delete;
            Engine &operator=(const Engine &) = delete;

            void set_enabled(bool enabled);
            bool enabled() const;
            void play(Effect effect);
            void suspend();
            void shutdown();

        private:
            struct Impl;
            std::unique_ptr<Impl> impl_;
        };
    }
}
