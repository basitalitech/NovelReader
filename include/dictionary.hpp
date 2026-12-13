#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace reader
{
    namespace dictionary
    {
        constexpr std::size_t max_word_bytes = 64;
        constexpr std::size_t max_entry_bytes = 64 * 1024;
        constexpr std::size_t max_json_bytes = 256 * 1024;
        constexpr std::size_t max_senses = 12;
        constexpr std::size_t max_cache_entries = 500;
        constexpr std::size_t max_installed_dicts = 16;

        struct Sense
        {
            std::string part_of_speech;
            std::string definition;
            std::string example;
        };

        struct Entry
        {
            std::string word;
            std::string phonetic;
            std::string source;
            bool from_offline = false;
            bool from_cache = false;
            std::vector<Sense> senses;
        };

        struct InstalledDict
        {
            std::string name;
            std::string ifo_path;
            std::string idx_path;
            std::string dict_path;
            std::string sametypesequence;
            std::uint32_t word_count = 0;
            bool dictzip = false;
            bool idx64 = false;
        };

        // Word boundary detection & normalization for Reader word selection.
        std::pair<std::size_t, std::size_t> word_bounds_at(const std::string &text, std::size_t offset);
        std::string normalize_word(const std::string &raw);
        std::vector<std::string> lookup_candidates(const std::string &normalized);

        // Online Free Dictionary API helpers (HTTPS only, strict host allowlist).
        std::string api_url(const std::string &normalized_word, const std::string &lang = "en");
        bool allowed_api_url(const std::string &url);
        bool parse_free_dictionary_json(const std::string &json, Entry &out, std::string &error);

        // Hybrid local store: offline StarDict dictionaries + bounded on-disk cache.
        class Store
        {
        public:
            explicit Store(std::string dicts_directory);
            ~Store();
            Store(const Store &) = delete;
            Store &operator=(const Store &) = delete;

            void rescan();
            const std::vector<InstalledDict> &dictionaries() const;
            const std::string &directory() const;

            bool lookup_offline(const std::string &raw_word, Entry &out) const;
            bool lookup_cache(const std::string &raw_word, Entry &out) const;
            bool save_cache(const Entry &entry);

        private:
            struct Impl;
            std::unique_ptr<Impl> impl_;
        };
    }
}
