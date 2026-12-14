#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace reader
{
    namespace wifi
    {
        constexpr std::size_t max_upload_bytes = 32 * 1024 * 1024;
        constexpr std::uint16_t default_port = 8080;

        struct UploadedBook
        {
            std::string path;     // Saved path under books_dir
            std::string filename; // Display basename
            std::string shelf;    // Optional target shelf name
            std::size_t bytes = 0;
        };

        struct Status
        {
            bool running = false;
            bool uploading = false;
            std::uint16_t port = 0;
            std::string ip;
            std::string url;
            std::string active_file;
            std::size_t active_received = 0;
            std::size_t active_total = 0;
            std::string error;
            std::vector<UploadedBook> newly_uploaded;
        };

        // Sanitizes a user-supplied upload filename (strips paths, rejects hidden/unsupported).
        // Returns empty string if invalid.
        std::string sanitize_upload_filename(const std::string &raw);

        class Server
        {
        public:
            Server();
            ~Server();
            Server(const Server &) = delete;
            Server &operator=(const Server &) = delete;

            // Starts listening on `port` (if port == default_port, falls back to 8081..8085 if busy;
            // on non-Vita host builds, port == 0 binds an OS-assigned ephemeral port).
            bool start(const std::string &books_dir, const std::string &ip,
                       std::vector<std::string> shelves, std::uint16_t port = default_port);
            void stop();
            bool running() const;
            std::uint16_t port() const;
            // Polls current server status and atomically drains newly_uploaded.
            Status poll();

        private:
            struct Impl;
            std::unique_ptr<Impl> impl_;
        };
    } // namespace wifi
} // namespace reader
