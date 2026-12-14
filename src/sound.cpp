#include "sound.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <pthread.h>

namespace reader
{
    namespace sound
    {
        namespace
        {
            constexpr double kPi = 3.14159265358979323846;

            short clamp_pcm(double v)
            {
                const double scaled = v * 32767.0;
                if (scaled >= 32767.0)
                    return 32767;
                if (scaled <= -32767.0)
                    return -32767;
                return static_cast<short>(std::lround(scaled));
            }

            void apply_edge_ramps(std::vector<double> &buf, std::size_t fade_in, std::size_t fade_out)
            {
                const std::size_t n = buf.size();
                fade_in = std::min(fade_in, n);
                fade_out = std::min(fade_out, n);
                for (std::size_t i = 0; i < fade_in; ++i)
                    buf[i] *= static_cast<double>(i) / static_cast<double>(fade_in);
                for (std::size_t i = 0; i < fade_out; ++i)
                    buf[n - 1 - i] *= static_cast<double>(i) / static_cast<double>(fade_out);
            }

            std::vector<short> finalize_pcm(const std::vector<double> &raw)
            {
                const std::size_t padded = ((raw.size() + grain_samples - 1) / grain_samples) * grain_samples;
                std::vector<short> out(std::max(grain_samples, padded), 0);
                for (std::size_t i = 0; i < raw.size(); ++i)
                    out[i] = clamp_pcm(raw[i]);
                return out;
            }
        }

        std::vector<short> synthesize(Effect effect)
        {
            const double sr = static_cast<double>(sample_rate);
            const std::size_t ramp_2ms = static_cast<std::size_t>(sr * 0.002);

            switch (effect)
            {
            case Effect::Focus:
            {
                // Soft crisp woody/marimba tap (~18 ms)
                const std::size_t n = static_cast<std::size_t>(sr * 0.018);
                std::vector<double> buf(n, 0.0);
                double phase = 0.0;
                for (std::size_t i = 0; i < n; ++i)
                {
                    const double t = static_cast<double>(i) / sr;
                    const double frac = static_cast<double>(i) / static_cast<double>(n);
                    const double freq = 920.0 - 240.0 * frac;
                    phase += 2.0 * kPi * freq / sr;
                    const double env = std::exp(-t * 175.0);
                    buf[i] = 0.18 * env * (std::sin(phase) + 0.25 * std::sin(phase * 2.0));
                }
                apply_edge_ramps(buf, static_cast<std::size_t>(sr * 0.0015), ramp_2ms);
                return finalize_pcm(buf);
            }
            case Effect::Confirm:
            {
                // Warm two-partial chime (~45 ms)
                const std::size_t n = static_cast<std::size_t>(sr * 0.045);
                std::vector<double> buf(n, 0.0);
                for (std::size_t i = 0; i < n; ++i)
                {
                    const double t = static_cast<double>(i) / sr;
                    const double env = std::exp(-t * 62.0);
                    const double s1 = std::sin(2.0 * kPi * 587.33 * t);
                    const double s2 = std::sin(2.0 * kPi * 880.0 * t);
                    buf[i] = 0.22 * env * (0.65 * s1 + 0.35 * s2);
                }
                apply_edge_ramps(buf, ramp_2ms, static_cast<std::size_t>(sr * 0.006));
                return finalize_pcm(buf);
            }
            case Effect::Back:
            {
                // Soft descending cancel tone (~38 ms)
                const std::size_t n = static_cast<std::size_t>(sr * 0.038);
                std::vector<double> buf(n, 0.0);
                double phase = 0.0;
                for (std::size_t i = 0; i < n; ++i)
                {
                    const double t = static_cast<double>(i) / sr;
                    const double frac = static_cast<double>(i) / static_cast<double>(n);
                    const double freq = 520.0 - 160.0 * frac;
                    phase += 2.0 * kPi * freq / sr;
                    const double env = std::exp(-t * 72.0);
                    buf[i] = 0.19 * env * std::sin(phase);
                }
                apply_edge_ramps(buf, ramp_2ms, static_cast<std::size_t>(sr * 0.005));
                return finalize_pcm(buf);
            }
            case Effect::PageTurn:
            {
                // Subtle paper rustle (~95 ms): seeded noise through swept resonant bandpass
                const std::size_t n = static_cast<std::size_t>(sr * 0.095);
                std::vector<double> buf(n, 0.0);
                std::uint32_t rng = 0x51a7c3d9u;
                double y1 = 0.0, y2 = 0.0, lp = 0.0;
                for (std::size_t i = 0; i < n; ++i)
                {
                    rng ^= rng << 13;
                    rng ^= rng >> 17;
                    rng ^= rng << 5;
                    const double white = (static_cast<double>(rng & 0xffffu) / 32767.5) - 1.0;
                    // Gentle pinking pre-filter
                    lp = 0.72 * lp + 0.28 * white;
                    const double frac = static_cast<double>(i) / static_cast<double>(n);
                    // Asymmetric paper lift -> flick -> settle envelope
                    const double env = std::sin(kPi * std::pow(frac, 0.78));
                    const double fc = 1200.0 + 1400.0 * std::sin(kPi * frac);
                    const double r = 0.86;
                    const double a1 = -2.0 * r * std::cos(2.0 * kPi * fc / sr);
                    const double a2 = r * r;
                    const double y = (1.0 - r) * lp - a1 * y1 - a2 * y2;
                    y2 = y1;
                    y1 = y;
                    buf[i] = 0.24 * env * std::max(-1.0, std::min(1.0, y * 1.4));
                }
                apply_edge_ramps(buf, static_cast<std::size_t>(sr * 0.008), static_cast<std::size_t>(sr * 0.014));
                return finalize_pcm(buf);
            }
            case Effect::Bookmark:
            {
                // Delicate ascending two-note bell chime: C6 -> E6 (~120 ms)
                const std::size_t n = static_cast<std::size_t>(sr * 0.120);
                std::vector<double> buf(n, 0.0);
                for (std::size_t i = 0; i < n; ++i)
                {
                    const double t = static_cast<double>(i) / sr;
                    double sample = 0.0;
                    sample += 0.15 * std::exp(-t * 34.0) * std::sin(2.0 * kPi * 1046.50 * t);
                    if (t >= 0.036)
                    {
                        const double t2 = t - 0.036;
                        sample += 0.17 * std::exp(-t2 * 28.0) * std::sin(2.0 * kPi * 1318.51 * t2);
                    }
                    buf[i] = sample;
                }
                apply_edge_ramps(buf, ramp_2ms, static_cast<std::size_t>(sr * 0.012));
                return finalize_pcm(buf);
            }
            case Effect::Notify:
            {
                // Subtle completion ping: G5 -> B5 (~110 ms)
                const std::size_t n = static_cast<std::size_t>(sr * 0.110);
                std::vector<double> buf(n, 0.0);
                for (std::size_t i = 0; i < n; ++i)
                {
                    const double t = static_cast<double>(i) / sr;
                    double sample = 0.0;
                    sample += 0.13 * std::exp(-t * 38.0) * std::sin(2.0 * kPi * 783.99 * t);
                    if (t >= 0.032)
                    {
                        const double t2 = t - 0.032;
                        sample += 0.15 * std::exp(-t2 * 30.0) * std::sin(2.0 * kPi * 987.77 * t2);
                    }
                    buf[i] = sample;
                }
                apply_edge_ramps(buf, ramp_2ms, static_cast<std::size_t>(sr * 0.010));
                return finalize_pcm(buf);
            }
            case Effect::Error:
            {
                // Muted low wooden thud (~90 ms)
                const std::size_t n = static_cast<std::size_t>(sr * 0.090);
                std::vector<double> buf(n, 0.0);
                double phase = 0.0;
                for (std::size_t i = 0; i < n; ++i)
                {
                    const double t = static_cast<double>(i) / sr;
                    const double frac = static_cast<double>(i) / static_cast<double>(n);
                    const double freq = 190.0 - 50.0 * frac;
                    phase += 2.0 * kPi * freq / sr;
                    const double env = std::exp(-t * 36.0);
                    buf[i] = 0.22 * env * (0.8 * std::sin(phase) + 0.2 * std::sin(phase * 2.0));
                }
                apply_edge_ramps(buf, ramp_2ms, static_cast<std::size_t>(sr * 0.010));
                return finalize_pcm(buf);
            }
            case Effect::Count:
                break;
            }
            return std::vector<short>(grain_samples, 0);
        }

        struct Engine::Impl
        {
            SinkFactory factory;
            std::array<std::vector<short>, static_cast<std::size_t>(Effect::Count)> clips;
            std::atomic<bool> enabled{true};
            mutable std::mutex mutex;
            std::condition_variable cv;
            std::condition_variable closed_cv;
            pthread_t worker{};
            bool worker_started = false;
            bool stopping = false;
            bool sink_open = false;
            bool close_requested = false;
            bool has_pending = false;
            Effect pending_effect = Effect::Focus;
            std::uint64_t generation = 0;

            explicit Impl(SinkFactory f) : factory(std::move(f))
            {
                for (std::size_t i = 0; i < clips.size(); ++i)
                    clips[i] = synthesize(static_cast<Effect>(i));
            }

            static void *entry(void *arg)
            {
                static_cast<Impl *>(arg)->run();
                return nullptr;
            }

            bool ensure_worker_locked()
            {
                if (worker_started)
                    return true;
                if (stopping)
                    return false;
                pthread_attr_t attr;
                int err = pthread_attr_init(&attr);
                if (!err)
                {
                    err = pthread_attr_setstacksize(&attr, worker_stack_bytes);
                    if (!err)
                        err = pthread_create(&worker, &attr, entry, this);
                    pthread_attr_destroy(&attr);
                }
                if (err == 0)
                {
                    worker_started = true;
                    return true;
                }
                return false;
            }

            void run()
            {
                std::unique_ptr<Sink> sink;
                auto close_sink = [&]()
                {
                    if (sink)
                    {
                        sink->close();
                        sink.reset();
                    }
                    std::lock_guard<std::mutex> lock(mutex);
                    sink_open = false;
                    close_requested = false;
                    closed_cv.notify_all();
                };

                while (true)
                {
                    Effect fx = Effect::Focus;
                    std::uint64_t my_gen = 0;
                    {
                        std::unique_lock<std::mutex> lock(mutex);
                        if (stopping)
                            break;
                        if (close_requested)
                        {
                            lock.unlock();
                            close_sink();
                            continue;
                        }
                        if (!has_pending)
                        {
                            if (sink)
                            {
                                // Release Vita audio port automatically after 2 seconds of idle silence.
                                const bool woke = cv.wait_for(lock, std::chrono::milliseconds(2000), [this]
                                                              { return stopping || close_requested || has_pending; });
                                if (!woke && !stopping && !has_pending)
                                {
                                    lock.unlock();
                                    close_sink();
                                    continue;
                                }
                            }
                            else
                            {
                                cv.wait(lock, [this]
                                        { return stopping || close_requested || has_pending; });
                            }
                        }
                        if (stopping)
                            break;
                        if (close_requested)
                        {
                            lock.unlock();
                            close_sink();
                            continue;
                        }
                        if (!has_pending)
                            continue;
                        fx = pending_effect;
                        my_gen = generation;
                        has_pending = false;
                    }

                    if (!enabled.load(std::memory_order_acquire))
                    {
                        close_sink();
                        continue;
                    }

                    if (!sink)
                    {
                        sink = factory ? factory() : nullptr;
                        if (!sink || !sink->open(sample_rate, grain_samples))
                        {
                            sink.reset();
                            continue;
                        }
                        std::lock_guard<std::mutex> lock(mutex);
                        sink_open = true;
                    }

                    const auto idx = static_cast<std::size_t>(fx);
                    if (idx >= clips.size())
                        continue;
                    const auto &pcm = clips[idx];
                    for (std::size_t pos = 0; pos < pcm.size(); pos += grain_samples)
                    {
                        {
                            std::lock_guard<std::mutex> lock(mutex);
                            if (stopping || close_requested || generation != my_gen || !enabled.load(std::memory_order_acquire))
                                break;
                        }
                        const std::size_t count = std::min(grain_samples, pcm.size() - pos);
                        if (!sink->write(pcm.data() + pos, count))
                        {
                            close_sink();
                            break;
                        }
                    }
                }
                close_sink();
            }
        };

        Engine::Engine(SinkFactory factory) : impl_(new Impl(std::move(factory))) {}
        Engine::~Engine() { shutdown(); }

        void Engine::set_enabled(bool enabled)
        {
            impl_->enabled.store(enabled, std::memory_order_release);
            if (!enabled)
                suspend();
        }
        bool Engine::enabled() const
        {
            return impl_->enabled.load(std::memory_order_acquire);
        }
        void Engine::play(Effect effect)
        {
            if (!impl_->enabled.load(std::memory_order_acquire))
                return;
            if (static_cast<std::size_t>(effect) >= static_cast<std::size_t>(Effect::Count))
                return;
            std::lock_guard<std::mutex> lock(impl_->mutex);
            if (impl_->stopping)
                return;
            if (!impl_->ensure_worker_locked())
                return;
            impl_->pending_effect = effect;
            impl_->has_pending = true;
            ++impl_->generation;
            impl_->cv.notify_one();
        }
        void Engine::suspend()
        {
            std::unique_lock<std::mutex> lock(impl_->mutex);
            impl_->has_pending = false;
            ++impl_->generation;
            if (!impl_->worker_started || !impl_->sink_open)
                return;
            impl_->close_requested = true;
            impl_->cv.notify_one();
            impl_->closed_cv.wait_for(lock, std::chrono::milliseconds(150), [this]
                                      { return !impl_->sink_open; });
        }
        void Engine::shutdown()
        {
            bool join_worker = false;
            pthread_t thread{};
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                if (impl_->stopping)
                    return;
                impl_->stopping = true;
                impl_->has_pending = false;
                ++impl_->generation;
                join_worker = impl_->worker_started;
                thread = impl_->worker;
                impl_->worker_started = false;
            }
            impl_->cv.notify_all();
            if (join_worker)
                pthread_join(thread, nullptr);
        }
    }
}
