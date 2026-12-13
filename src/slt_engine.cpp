#include "slt_engine.hpp"
#include "speech.hpp"
#include <algorithm>
#include <stdexcept>
#include <sys/stat.h>

extern "C"
{
#include "usenglish.h"
#include "cmu_lex.h"
#include "cmu_grapheme_lang.h"
#include "cmu_grapheme_lex.h"
    cst_voice *register_cmu_us_slt(const char *);
    void unregister_cmu_us_slt(cst_voice *);
}

namespace reader
{
    namespace speech
    {
        namespace
        {
            SltEngine *g_engine_instance = nullptr;
            float base_f0_for(cst_voice *v, float fallback)
            {
                if (!v || !v->features)
                    return fallback;
                const float f0 = get_param_float(v->features, "int_f0_target_mean", 0.0f);
                return f0 > 40.0f ? f0 : fallback;
            }
        }

        std::mutex &SltEngine::mutex()
        {
            static std::mutex value;
            return value;
        }

        SltEngine &SltEngine::get()
        {
            static SltEngine value;
            return value;
        }

        void SltEngine::release_external()
        {
            std::lock_guard<std::mutex> lock(mutex());
            if (g_engine_instance)
                g_engine_instance->unload_external_locked();
        }

        SltEngine::SltEngine()
        {
            g_engine_instance = this;
            flite_init();
            flite_add_lang("eng", usenglish_init, cmu_lex_init);
            flite_add_lang("usenglish", usenglish_init, cmu_lex_init);
            flite_add_lang("cmu_grapheme_lang", cmu_grapheme_lang_init, cmu_grapheme_lex_init);
            flite_add_lang("grapheme", cmu_grapheme_lang_init, cmu_grapheme_lex_init);

            slt_voice_ = register_cmu_us_slt(nullptr);
            if (!slt_voice_)
                throw std::runtime_error("Could not initialize the SLT voice.");
            slt_streaming_ = new_audio_streaming_info();
            slt_streaming_->min_buffsize = 1024;
            feat_set(slt_voice_->features, "streaming_info", audio_streaming_info_val(slt_streaming_));
            slt_base_f0_ = base_f0_for(slt_voice_, 170.0f);
            active_voice_ = slt_voice_;
            active_streaming_ = slt_streaming_;
            active_base_f0_ = slt_base_f0_;
        }

        SltEngine::~SltEngine()
        {
            unload_external_locked();
            unregister_cmu_us_slt(slt_voice_);
            if (g_engine_instance == this)
                g_engine_instance = nullptr;
        }

        void SltEngine::unload_external_locked()
        {
            if (active_voice_ == ext_voice_)
            {
                active_voice_ = slt_voice_;
                active_streaming_ = slt_streaming_;
                active_base_f0_ = slt_base_f0_;
            }
            if (ext_voice_)
            {
                if (ext_streaming_)
                {
                    ext_streaming_->userdata = nullptr;
                    ext_streaming_->asc = nullptr;
                    ext_streaming_->utt = nullptr;
                    ext_streaming_->item = nullptr;
                }
                delete_voice(ext_voice_);
                ext_voice_ = nullptr;
                ext_streaming_ = nullptr;
                ext_path_.clear();
                ext_name_.clear();
            }
        }

        cst_voice *SltEngine::select_voice(const std::string &voice_path, std::string &active_name, std::string &fallback_warning)
        {
            fallback_warning.clear();
            if (voice_path.empty())
            {
                active_voice_ = slt_voice_;
                active_streaming_ = slt_streaming_;
                active_base_f0_ = slt_base_f0_;
                active_name = "SLT (Built-in)";
                return active_voice_;
            }
            if (ext_voice_ && ext_path_ == voice_path)
            {
                active_voice_ = ext_voice_;
                active_streaming_ = ext_streaming_;
                active_base_f0_ = ext_base_f0_;
                active_name = ext_name_;
                return active_voice_;
            }

            unload_external_locked();

            struct stat st{};
            if (stat(voice_path.c_str(), &st) != 0 || st.st_size <= 0 ||
                static_cast<std::size_t>(st.st_size) > max_voice_file_bytes)
            {
                fallback_warning = "External voice unavailable or exceeds 32 MiB. Using built-in SLT.";
                active_voice_ = slt_voice_;
                active_streaming_ = slt_streaming_;
                active_base_f0_ = slt_base_f0_;
                active_name = "SLT (Built-in)";
                return active_voice_;
            }

            cst_voice *loaded = flite_voice_load(voice_path.c_str());
            if (!loaded)
            {
                fallback_warning = "Could not load external voice. Using built-in SLT.";
                active_voice_ = slt_voice_;
                active_streaming_ = slt_streaming_;
                active_base_f0_ = slt_base_f0_;
                active_name = "SLT (Built-in)";
                return active_voice_;
            }

            ext_voice_ = loaded;
            ext_streaming_ = new_audio_streaming_info();
            ext_streaming_->min_buffsize = 1024;
            feat_set(ext_voice_->features, "streaming_info", audio_streaming_info_val(ext_streaming_));
            ext_base_f0_ = base_f0_for(ext_voice_, 150.0f);
            ext_path_ = voice_path;
            const char *vname = get_param_string(ext_voice_->features, "name", "");
            ext_name_ = (vname && vname[0]) ? std::string(vname) : std::string("External voice");

            active_voice_ = ext_voice_;
            active_streaming_ = ext_streaming_;
            active_base_f0_ = ext_base_f0_;
            active_name = ext_name_;
            return active_voice_;
        }

        void SltEngine::configure(cst_audio_stream_callback callback, void *context, int words_per_minute, int pitch)
        {
            cst_voice *v = voice();
            cst_audio_streaming_info *s = active_streaming_ ? active_streaming_ : slt_streaming_;
            s->asc = callback;
            s->userdata = context;
            feat_set_float(v->features, "duration_stretch", 175.f / std::max(100, std::min(350, words_per_minute)));
            const int clamped_pitch = std::max(speech_pitch_min, std::min(speech_pitch_max, pitch));
            feat_set_float(v->features, "int_f0_target_mean", active_base_f0_ * (1.0f + clamped_pitch * 0.08f));
        }

        void SltEngine::disconnect()
        {
            // Drop borrowed pointers after every utterance has been released. Preserve
            // registration so EOF does not repeatedly tear down shared voice features.
            if (active_streaming_)
            {
                active_streaming_->userdata = nullptr;
                active_streaming_->asc = nullptr;
                active_streaming_->utt = nullptr;
                active_streaming_->item = nullptr;
            }
        }
    }
}
