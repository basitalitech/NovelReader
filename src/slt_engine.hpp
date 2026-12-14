#pragma once
#include <mutex>
#include <string>
extern "C"
{
#include <flite.h>
}

namespace reader
{
    namespace speech
    {
        // Call get()/select_voice()/configure()/disconnect() only while holding mutex().
        // Built-in SLT stays registered for the process lifetime; at most one external
        // .flitevox voice is loaded in RAM at a time and can be unloaded on demand.
        class SltEngine
        {
        public:
            static std::mutex &mutex();
            static SltEngine &get();
            static void release_external();

            // Selects built-in SLT (empty path) or loads an external .flitevox file.
            // Falls back to built-in SLT if external load fails (sets fallback_warning).
            cst_voice *select_voice(const std::string &voice_path, std::string &active_name, std::string &fallback_warning);
            cst_voice *voice() const { return active_voice_ ? active_voice_ : slt_voice_; }
            void configure(cst_audio_stream_callback callback, void *context, int words_per_minute, int pitch = 0);
            void disconnect();

        private:
            SltEngine();
            ~SltEngine();
            void unload_external_locked();

            cst_voice *slt_voice_ = nullptr;
            cst_audio_streaming_info *slt_streaming_ = nullptr; // Owned by slt_voice_->features.
            float slt_base_f0_ = 170.0f;

            cst_voice *ext_voice_ = nullptr;
            cst_audio_streaming_info *ext_streaming_ = nullptr; // Owned by ext_voice_->features.
            std::string ext_path_;
            std::string ext_name_;
            float ext_base_f0_ = 150.0f;

            cst_voice *active_voice_ = nullptr;
            cst_audio_streaming_info *active_streaming_ = nullptr;
            float active_base_f0_ = 170.0f;
        };
    }
}
