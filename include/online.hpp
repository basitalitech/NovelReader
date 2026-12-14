#pragma once

#include "reader.hpp"
#include <atomic>
#include <memory>

namespace reader
{
    namespace online
    {

        constexpr std::size_t max_response_bytes = 4 * 1024 * 1024;
        constexpr std::size_t max_vpk_bytes = 64 * 1024 * 1024;
        struct Source
        {
            std::string id, name, home;
            std::vector<std::string> extra_hosts = {};
            std::string script_path = {}; // Empty for built-in app0:/sources/<id>.lua.
            bool external = false;
            bool overrides_builtin = false;
        };
        struct SourceIssue
        {
            std::string filename;
            std::string error;
        };
        struct Entry
        {
            std::string title, url;
            bool locked = false;
        };
        struct Result
        {
            std::string title, author, description, next, text;
            std::vector<Entry> items;
            std::string cover = {};
            bool update_available = false;
            std::string asset_name = {};
            std::string asset_url = {};
            std::uint64_t asset_size = 0;
        };
        std::vector<Source> sources();
        bool valid_source_id(const std::string &id);
        bool allowed_source_home(const std::string &url);
        bool has_source(const std::string &source);
        bool find_source(const std::string &id, Source &out);
        void set_user_sources(std::vector<Source> external_sources);
        void reset_user_sources();
        void load_user_sources(const std::string &assets, const std::string &user_sources_dir,
                               std::vector<SourceIssue> *issues = nullptr);
        bool allowed_url(const std::string &source, const std::string &url);
        bool allowed_cover_url(const std::string &url);
        bool allowed_release_asset_url(const std::string &url, bool is_redirect = false);
        bool verify_vpk_archive(const std::string &path, std::string &error);
        std::string stable_id(const std::string &value);
        std::string read_file(const std::string &path, std::size_t limit);
        bool atomic_write(const std::string &path, const std::string &bytes);
        using Fetch = std::function<std::string(const std::string &)>;
        constexpr const char *app_version = NOVELREADER_VERSION;
        constexpr const char *latest_release_url = "https://api.github.com/repos/basitalitech/NovelReader/releases/latest";
        // Parse a stable GitHub release using the bounded, packaged JSON decoder.
        Result release_info(const std::string &assets, const std::string &json,
                            const std::string &current, const std::atomic<bool> &cancel);
        // Each call owns a bounded Lua state. Only packaged adapters and safe helpers run.
        Result run_adapter(const std::string &assets, const std::string &source,
                           const std::string &operation, const std::string &url,
                           const std::string &query, const Fetch &fetch, const std::atomic<bool> &cancel);
        struct Novel
        {
            std::string source, title, author, url, description;
            std::vector<Entry> chapters;
            std::string cover = {};
            std::size_t new_chapters = 0;
            std::uint64_t last_checked = 0;
        };
        std::string novel_path(const std::string &directory, const Novel &novel);
        bool save_novel(const std::string &path, const Novel &novel);
        bool load_novel(const std::string &path, Novel &novel, std::string &error);
        bool clear_new_chapters(const std::string &manifest);
        std::string cover_path(const std::string &manifest);
        bool load_cover(const std::string &manifest, std::string &bytes, std::string &error);
        bool remove_downloads(const std::string &manifest, std::string &error);
        bool clear_cached_chapters(const std::string &manifest, std::string &error);
        std::string chapter_path(const std::string &manifest, const std::string &url);
        bool cached(const std::string &manifest, const std::string &url);
        bool open_cached(const std::string &path, Publication &publication, std::string &error);
        void restore_progress(const Publication &publication, Progress &progress);

        // Worker results are transferred to the UI only after completion.
        enum class Action
        {
            Browse,
            Chapters,
            Read,
            Download,
            Remove,
            ClearCache,
            CheckUpdates,
            DownloadUpdate,
            BatchCheckChapters,
            LookupWord
        };
        struct BatchNovelResult
        {
            std::string manifest;
            std::string title;
            std::size_t previous_chapters = 0;
            std::size_t total_chapters = 0;
            std::size_t added_chapters = 0;
            std::string error;
        };
        struct Request
        {
            Action action = Action::Browse;
            std::string source, url, query, manifest;
            Novel novel;
            std::size_t chapter = 0;
            bool all = false;
            std::size_t count = 0; // For a chapter range starting at chapter.
            std::string target_path = {};
            std::uint64_t expected_size = 0;
            std::vector<std::string> manifests = {}; // For Action::BatchCheckChapters.
        };
        struct Update
        {
            bool busy = false, done = false;
            std::size_t completed = 0, total = 0;
            std::string message, error, manifest;
            Request request;
            Result result;
            Novel novel;
            std::vector<BatchNovelResult> batch_results = {};
        };
        class Service
        {
        public:
            Service(const std::string &assets, const std::string &directory, Fetch transport = {});
            ~Service();
            bool start(const Request &request);
            void cancel();
            Update poll();
            // -1 until networking is initialized (or when status is unavailable).
            // Safe for the frontend to poll before the first online request.
            int connection_state() const;
            // Ensures Vita SceNet/SceNetCtl (or host loopback) is initialized and Wi-Fi is connected.
            bool ensure_network(std::string &ip_address, std::string &error);

        private:
            struct Impl;
            std::unique_ptr<Impl> impl_;
        };

    }
}
