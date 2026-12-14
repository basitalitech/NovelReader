#include "sound.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace reader::sound;

namespace
{
    void check(bool ok, const char *message)
    {
        if (!ok)
            throw std::runtime_error(message);
    }

    struct MockStats
    {
        std::atomic<int> opens{0};
        std::atomic<int> writes{0};
        std::atomic<int> closes{0};
        std::atomic<bool> currently_open{false};
        std::atomic<std::size_t> total_samples{0};
    };

    class MockSink final : public Sink
    {
        MockStats &stats_;
        int delay_ms_;

    public:
        explicit MockSink(MockStats &stats, int delay_ms = 0) : stats_(stats), delay_ms_(delay_ms) {}
        bool open(int rate, std::size_t grain) override
        {
            if (rate != sample_rate || grain != grain_samples)
                return false;
            ++stats_.opens;
            stats_.currently_open.store(true);
            return true;
        }
        bool write(const short *, std::size_t count) override
        {
            ++stats_.writes;
            stats_.total_samples += count;
            if (delay_ms_ > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms_));
            return true;
        }
        void close() override
        {
            ++stats_.closes;
            stats_.currently_open.store(false);
        }
    };

    void test_waveforms()
    {
        for (std::size_t i = 0; i < static_cast<std::size_t>(Effect::Count); ++i)
        {
            const auto fx = static_cast<Effect>(i);
            const auto pcm = synthesize(fx);
            check(!pcm.empty(), "Synthesized clip must not be empty");
            check(pcm.size() % grain_samples == 0, "Clip length must be a multiple of grain_samples");
            int peak = 0;
            for (short s : pcm)
            {
                const int a = std::abs(static_cast<int>(s));
                if (a > peak)
                    peak = a;
            }
            check(peak > 500, "Clip must have audible non-zero energy");
            check(peak <= 16384, "Clip peak amplitude must remain subtle (<= 0.5 FS)");
            check(std::abs(static_cast<int>(pcm.front())) < 200, "Clip must start near zero (no click)");
            check(std::abs(static_cast<int>(pcm.back())) < 200, "Clip must end near zero (no pop)");
        }
        // Determinism check for PageTurn noise synthesis
        check(synthesize(Effect::PageTurn) == synthesize(Effect::PageTurn), "PageTurn synthesis must be deterministic");
    }

    void test_engine_lifecycle()
    {
        MockStats stats;
        Engine engine([&stats]() { return std::unique_ptr<Sink>(new MockSink(stats, 1)); });

        // Disabled engine never opens the audio sink.
        engine.set_enabled(false);
        check(!engine.enabled(), "Engine should report disabled");
        engine.play(Effect::Confirm);
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        check(stats.opens.load() == 0 && stats.writes.load() == 0, "Disabled engine must not open or write to sink");

        // Enable and play a clip.
        engine.set_enabled(true);
        check(engine.enabled(), "Engine should report enabled");
        engine.play(Effect::Confirm);
        for (int i = 0; i < 100 && stats.writes.load() == 0; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        check(stats.opens.load() == 1 && stats.writes.load() > 0, "Enabled engine should open sink and stream PCM");

        // Rapid burst coalesces/preempts without hanging.
        for (int i = 0; i < 20; ++i)
            engine.play(Effect::Focus);

        // Suspend immediately closes the audio port.
        engine.suspend();
        check(!stats.currently_open.load() && stats.closes.load() >= 1, "Suspend must close the active audio sink");

        // Plays again cleanly after resume.
        const int prev_writes = stats.writes.load();
        engine.play(Effect::Bookmark);
        for (int i = 0; i < 100 && stats.writes.load() == prev_writes; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        check(stats.writes.load() > prev_writes, "Engine should reopen sink cleanly after suspend");

        // Shutdown joins worker and closes sink.
        engine.shutdown();
        check(!stats.currently_open.load(), "Shutdown must leave sink closed");
    }
}

int main()
{
    try
    {
        test_waveforms();
        test_engine_lifecycle();
        std::cout << "Sound tests passed\n";
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
