#include "sound.hpp"
#include <algorithm>
#include <array>
#ifdef __vita__
#include <psp2/audioout.h>
#endif

namespace reader
{
    namespace sound
    {
#ifdef __vita__
        namespace
        {
            class VitaSoundSink final : public Sink
            {
                int port_ = -1;
                std::size_t grain_ = grain_samples;
                std::array<std::array<short, grain_samples>, 2> buffers_{};
                std::size_t buffer_index_ = 0;

            public:
                ~VitaSoundSink() override { close(); }
                bool open(int rate, std::size_t grain) override
                {
                    close();
                    if (rate != sample_rate || grain == 0 || grain > grain_samples)
                        return false;
                    grain_ = grain;
                    buffer_index_ = 0;
                    port_ = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN,
                                                static_cast<int>(grain_), rate, SCE_AUDIO_OUT_MODE_MONO);
                    return port_ >= 0;
                }
                bool write(const short *samples, std::size_t count) override
                {
                    if (port_ < 0 || !samples || count == 0)
                        return false;
                    auto &buf = buffers_[buffer_index_];
                    const std::size_t n = std::min(count, grain_);
                    std::copy(samples, samples + n, buf.begin());
                    if (n < grain_)
                        std::fill(buf.begin() + n, buf.begin() + grain_, 0);
                    if (sceAudioOutOutput(port_, buf.data()) < 0)
                        return false;
                    buffer_index_ ^= 1;
                    return true;
                }
                void close() override
                {
                    if (port_ < 0)
                        return;
                    sceAudioOutOutput(port_, nullptr);
                    sceAudioOutReleasePort(port_);
                    port_ = -1;
                }
            };
        }
        std::unique_ptr<Sink> platform_sink() { return std::unique_ptr<Sink>(new VitaSoundSink); }
#else
        namespace
        {
            class NullSoundSink final : public Sink
            {
            public:
                bool open(int, std::size_t) override { return true; }
                bool write(const short *, std::size_t) override { return true; }
                void close() override {}
            };
        }
        std::unique_ptr<Sink> platform_sink() { return std::unique_ptr<Sink>(new NullSoundSink); }
#endif
    }
}
