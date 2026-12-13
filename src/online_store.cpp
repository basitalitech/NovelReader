#include "online.hpp"
#include "performance.hpp"
#include "file_io.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <mbedtls/sha256.h>
#include "unzip.h"
#include <dirent.h>
#include <unistd.h>
#include <cerrno>

namespace reader
{
    namespace online
    {
        namespace
        {
            std::vector<Source> builtin_sources()
            {
                return {
                    {"novgo", "Novgo", "https://novgo.net", {}, {}, false, false},
                    {"asura", "Asura Novels", "https://asurascans.com", {"https://api.asurascans.com/api"}, {}, false, false},
                    {"beast", "Beast Novels", "https://beastnovels.com", {}, {}, false, false}};
            }
            struct SourceRegistry
            {
                std::mutex mutex;
                std::vector<Source> list = builtin_sources();
            };
            SourceRegistry &registry()
            {
                static SourceRegistry instance;
                return instance;
            }
            std::string trim_trailing_slash(std::string url)
            {
                while (url.size() > 8 && url.back() == '/')
                    url.pop_back();
                return url;
            }
            bool url_matches_prefix(const std::string &url, const std::string &prefix)
            {
                if (prefix.empty())
                    return false;
                if (url == prefix)
                    return true;
                if (url.size() > prefix.size() && url.compare(0, prefix.size(), prefix) == 0 &&
                    (url[prefix.size()] == '/' || url[prefix.size()] == '?'))
                    return true;
                return false;
            }
            bool valid_manifest_url(const std::string &source, const std::string &url)
            {
                if (has_source(source))
                    return allowed_url(source, url);
                // Allow previously downloaded novels whose external .lua source was removed
                // to stay readable offline, while still enforcing strict public HTTPS URLs.
                return valid_source_id(source) && allowed_cover_url(url);
            }
        }
        bool valid_source_id(const std::string &id)
        {
            if (id.empty() || id.size() > 32 || id == "common" || id == "json")
                return false;
            for (unsigned char c : id)
                if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
                    return false;
            return true;
        }
        bool allowed_source_home(const std::string &raw_url)
        {
            const std::string url = trim_trailing_slash(raw_url);
            if (url.size() <= 8 || url.size() > 2048 || url.compare(0, 8, "https://") != 0)
                return false;
            if (url.find_first_of("?#") != std::string::npos)
                return false;
            return allowed_cover_url(url);
        }
        std::vector<Source> sources()
        {
            auto &reg = registry();
            std::lock_guard<std::mutex> lock(reg.mutex);
            return reg.list;
        }
        bool has_source(const std::string &source)
        {
            auto &reg = registry();
            std::lock_guard<std::mutex> lock(reg.mutex);
            for (const auto &s : reg.list)
                if (s.id == source)
                    return true;
            return false;
        }
        bool find_source(const std::string &id, Source &out)
        {
            auto &reg = registry();
            std::lock_guard<std::mutex> lock(reg.mutex);
            for (const auto &s : reg.list)
                if (s.id == id)
                {
                    out = s;
                    return true;
                }
            return false;
        }
        void set_user_sources(std::vector<Source> external_sources)
        {
            auto merged = builtin_sources();
            std::vector<Source> extras;
            for (auto &ext : external_sources)
            {
                if (!valid_source_id(ext.id) || ext.name.empty() || !allowed_source_home(ext.home))
                    continue;
                ext.home = trim_trailing_slash(ext.home);
                for (auto &h : ext.extra_hosts)
                    h = trim_trailing_slash(h);
                ext.external = true;
                bool replaced = false;
                for (auto &b : merged)
                    if (b.id == ext.id)
                    {
                        ext.overrides_builtin = true;
                        b = std::move(ext);
                        replaced = true;
                        break;
                    }
                if (!replaced)
                {
                    ext.overrides_builtin = false;
                    extras.push_back(std::move(ext));
                }
            }
            std::sort(extras.begin(), extras.end(), [](const Source &a, const Source &b)
                      { return a.name < b.name; });
            for (auto &e : extras)
                merged.push_back(std::move(e));
            auto &reg = registry();
            std::lock_guard<std::mutex> lock(reg.mutex);
            reg.list = std::move(merged);
        }
        void reset_user_sources()
        {
            auto &reg = registry();
            std::lock_guard<std::mutex> lock(reg.mutex);
            reg.list = builtin_sources();
        }
        bool allowed_url(const std::string &source, const std::string &url)
        {
            if (url.size() > 2048 || url.find_first_of("\r\n\t \\") != std::string::npos || url.find('\0') != std::string::npos)
                return false;
            Source s;
            if (!find_source(source, s))
                return false;
            if (url_matches_prefix(url, s.home))
                return true;
            for (const auto &prefix : s.extra_hosts)
                if (url_matches_prefix(url, prefix))
                    return true;
            return false;
        }
        std::string stable_id(const std::string &value)
        {
            unsigned char digest[32];
            if (mbedtls_sha256(reinterpret_cast<const unsigned char *>(value.data()), value.size(), digest, 0) != 0)
                throw std::runtime_error("Could not identify source URL.");
            std::ostringstream out;
            out << std::hex << std::setfill('0');
            for (auto byte : digest)
                out << std::setw(2) << static_cast<unsigned>(byte);
            return out.str();
        }
        bool allowed_cover_url(const std::string &url)
        {
            if (url.size() > 2048 || url.compare(0, 8, "https://") != 0)
                return false;
            for (unsigned char c : url)
                if (c <= 32 || c == 127 || c == '\\')
                    return false;
            const auto host = url.substr(8, url.find_first_of("/?#", 8) - 8);
            if (host.empty() || host.find_first_of("@:[]") != std::string::npos || host.find('.') == std::string::npos)
                return false;
            // Image CDNs differ from chapter hosts; require a DNS name over HTTPS.
            if (host.find_first_not_of("0123456789.") == std::string::npos || host == "localhost" ||
                (host.size() >= 6 && host.compare(host.size() - 6, 6, ".local") == 0))
                return false;
            return true;
        }
        bool allowed_release_asset_url(const std::string &url, bool is_redirect)
        {
            if (url.size() > 2048 || url.compare(0, 8, "https://") != 0)
                return false;
            for (unsigned char c : url)
                if (c <= 32 || c == 127 || c == '\\')
                    return false;
            if (!is_redirect)
            {
                static const std::string prefix = "https://github.com/basitalitech/NovelReader/releases/download/";
                return url.size() > prefix.size() && url.compare(0, prefix.size(), prefix) == 0;
            }
            const auto end = url.find_first_of("/?#", 8);
            const auto host = url.substr(8, end == std::string::npos ? end : end - 8);
            return host == "github.com" ||
                   host == "objects.githubusercontent.com" ||
                   host == "release-assets.githubusercontent.com" ||
                   host == "github-releases.githubusercontent.com";
        }
        bool verify_vpk_archive(const std::string &path, std::string &error)
        {
            std::ifstream in(path, std::ios::binary);
            if (!in)
            {
                error = "Downloaded VPK could not be opened.";
                return false;
            }
            char magic[4]{};
            if (!in.read(magic, 4) || magic[0] != 'P' || magic[1] != 'K' || magic[2] != 0x03 || magic[3] != 0x04)
            {
                error = "Downloaded file is not a valid VPK archive.";
                return false;
            }
            in.close();
            unzFile archive = unzOpen(path.c_str());
            if (!archive)
            {
                error = "Downloaded VPK archive is corrupted.";
                return false;
            }
            const bool has_eboot = unzLocateFile(archive, "eboot.bin", 2) == UNZ_OK;
            const bool has_sfo = unzLocateFile(archive, "sce_sys/param.sfo", 2) == UNZ_OK;
            unzClose(archive);
            if (!has_eboot || !has_sfo)
            {
                error = "Downloaded VPK is missing required PS Vita package files.";
                return false;
            }
            error.clear();
            return true;
        }
        std::string cover_path(const std::string &manifest) { return manifest + ".cover"; }
        bool load_cover(const std::string &manifest, std::string &bytes, std::string &error)
        {
            try
            {
                auto data = read_file(cover_path(manifest), max_response_bytes);
                ImageInfo info;
                if (!inspect_image(data, info, error))
                    return false;
                bytes = std::move(data);
                error.clear();
                return true;
            }
            catch (const std::exception &e)
            {
                error = e.what();
                return false;
            }
        }
        bool clear_cached_chapters(const std::string &manifest, std::string &error)
        {
            if (!is_online_book(manifest))
            {
                error = "Invalid online book index.";
                return false;
            }
            bool ok = true;
            const auto erase = [&](const std::string &path)
            {
                if (std::remove(path.c_str()) != 0 && errno != ENOENT)
                    ok = false;
            };
            const auto chapter = chapter_path(manifest, "");
            const auto folder = chapter.substr(0, chapter.find_last_of('/'));
            const auto close_directory = [](DIR *directory)
            { closedir(directory); };
            std::unique_ptr<DIR, decltype(close_directory)> directory(opendir(folder.c_str()), close_directory);
            if (directory)
            {
                while (true)
                {
                    errno = 0;
                    const auto *entry = readdir(directory.get());
                    if (!entry)
                    {
                        if (errno)
                            ok = false;
                        break;
                    }
                    const std::string name = entry->d_name;
                    if (name == "." || name == "..")
                        continue;
                    // A book owns this single directory. Never recursively follow
                    // other directories; remove its chapters and interrupted writes.
                    erase(folder + '/' + name);
                }
                if (closedir(directory.release()) != 0)
                    ok = false;
                if (rmdir(folder.c_str()) != 0 && errno != ENOENT)
                    ok = false;
            }
            else if (errno != ENOENT)
                ok = false;
            error = ok ? "" : "Some downloaded chapters could not be deleted. Retry cleanup.";
            return ok;
        }
        bool remove_downloads(const std::string &manifest, std::string &error)
        {
            if (!is_online_book(manifest))
            {
                error = "Invalid online book index.";
                return false;
            }
            bool ok = clear_cached_chapters(manifest, error);
            const auto erase = [&](const std::string &path)
            {
                if (std::remove(path.c_str()) != 0 && errno != ENOENT)
                    ok = false;
            };
            erase(cover_path(manifest));
            erase(cover_path(manifest) + ".tmp");
            erase(manifest + ".tmp");
            erase(manifest);
            error = ok ? "" : "Removed from Library, but some downloaded files could not be deleted. Retry cleanup.";
            return ok;
        }
        std::string read_file(const std::string &path, std::size_t limit)
        {
            std::ifstream in(path, std::ios::binary | std::ios::ate);
            if (!in)
                throw std::runtime_error("File unavailable. Download this chapter first.");
            auto size = in.tellg();
            if (size < 0 || size > static_cast<std::streamoff>(limit))
                throw std::runtime_error("File exceeds size limit.");
            std::string data(static_cast<std::size_t>(size), '\0');
            in.seekg(0);
            if (!data.empty() && !in.read(&data[0], size))
                throw std::runtime_error("Could not read complete file.");
            return data;
        }
        bool atomic_write(const std::string &path, const std::string &data)
        {
            return detail::atomic_write(path, data);
        }
        std::string novel_path(const std::string &directory, const Novel &novel) { return directory + '/' + novel.source + '/' + stable_id(novel.url) + ".nvr"; }
        std::string chapter_path(const std::string &manifest, const std::string &url)
        {
            const auto slash = manifest.find_last_of('/');
            return manifest.substr(0, slash) + "/.chapters/" + manifest.substr(slash + 1) + '/' + stable_id(url) + ".txt";
        }
        bool cached(const std::string &manifest, const std::string &url)
        {
            const perf::Scope timing(perf::Event::OfflineProbe);
            std::ifstream in(chapter_path(manifest, url), std::ios::binary | std::ios::ate);
            return in && in.tellg() > 0 && in.tellg() <= static_cast<std::streamoff>(max_chapter_bytes);
        }
        bool save_novel(const std::string &path, const Novel &novel)
        {
            if (!allowed_url(novel.source, novel.url) || novel.title.empty() || novel.chapters.empty() || novel.chapters.size() > 20000)
                return false;
            // A collision or unrelated file must never be silently replaced.
            std::ifstream existing(path);
            if (existing)
            {
                Novel old;
                std::string error;
                if (!load_novel(path, old, error) || old.url != novel.url || old.source != novel.source)
                    return false;
            }
            std::ostringstream out;
            out << "NRONLINE1\n"
                << std::quoted(novel.source) << ' ' << std::quoted(novel.url) << '\n'
                << std::quoted(novel.title) << ' ' << std::quoted(novel.author) << ' ' << std::quoted(novel.description) << '\n'
                << novel.chapters.size() << '\n';
            for (const auto &c : novel.chapters)
            {
                if (!allowed_url(novel.source, c.url))
                    return false;
                out << std::quoted(c.title) << ' ' << std::quoted(c.url) << ' ' << c.locked << '\n';
            }
            if (!novel.cover.empty() && allowed_cover_url(novel.cover))
                out << "COVER " << std::quoted(novel.cover) << '\n';
            if (novel.new_chapters > 0)
                out << "NEW_CHAPTERS " << novel.new_chapters << '\n';
            if (novel.last_checked > 0)
                out << "LAST_CHECKED " << novel.last_checked << '\n';
            const auto data = out.str();
            if (data.size() > max_response_bytes)
                return false;
            return atomic_write(path, data);
        }
        bool load_novel(const std::string &path, Novel &novel, std::string &error)
        {
            try
            {
                std::istringstream in(read_file(path, max_response_bytes));
                std::string magic;
                Novel n;
                std::size_t count = 0;
                if (!(in >> magic >> std::quoted(n.source) >> std::quoted(n.url) >> std::quoted(n.title) >> std::quoted(n.author) >> std::quoted(n.description) >> count) || magic != "NRONLINE1" || !valid_manifest_url(n.source, n.url) || n.title.empty() || count == 0 || count > 20000)
                    throw std::runtime_error("Invalid downloaded novel index.");
                for (std::size_t i = 0; i < count; ++i)
                {
                    Entry c;
                    if (!(in >> std::quoted(c.title) >> std::quoted(c.url) >> c.locked) || !valid_manifest_url(n.source, c.url))
                        throw std::runtime_error("Invalid downloaded chapter index.");
                    n.chapters.push_back(std::move(c));
                }
                // Optional trailing metadata keeps existing NRONLINE1 libraries valid.
                std::string tag;
                while (in >> tag)
                {
                    if (tag == "COVER")
                    {
                        if (!(in >> std::quoted(n.cover)) || !allowed_cover_url(n.cover))
                            throw std::runtime_error("Invalid cover metadata.");
                    }
                    else if (tag == "NEW_CHAPTERS")
                    {
                        std::size_t unread = 0;
                        if (!(in >> unread) || unread > 20000)
                            throw std::runtime_error("Invalid unread chapter metadata.");
                        n.new_chapters = unread;
                    }
                    else if (tag == "LAST_CHECKED")
                    {
                        std::uint64_t ts = 0;
                        if (!(in >> ts))
                            throw std::runtime_error("Invalid check timestamp metadata.");
                        n.last_checked = ts;
                    }
                    else
                        throw std::runtime_error("Invalid trailing novel metadata.");
                }
                novel = std::move(n);
                error.clear();
                return true;
            }
            catch (const std::exception &e)
            {
                error = e.what();
                return false;
            }
        }
        bool clear_new_chapters(const std::string &manifest)
        {
            Novel n;
            std::string error;
            if (!load_novel(manifest, n, error))
                return false;
            if (n.new_chapters == 0)
                return true;
            n.new_chapters = 0;
            if (has_source(n.source))
                return save_novel(manifest, n);
            // If external source was uninstalled, still clear the badge safely.
            std::ostringstream out;
            out << "NRONLINE1\n"
                << std::quoted(n.source) << ' ' << std::quoted(n.url) << '\n'
                << std::quoted(n.title) << ' ' << std::quoted(n.author) << ' ' << std::quoted(n.description) << '\n'
                << n.chapters.size() << '\n';
            for (const auto &c : n.chapters)
                out << std::quoted(c.title) << ' ' << std::quoted(c.url) << ' ' << c.locked << '\n';
            if (!n.cover.empty() && allowed_cover_url(n.cover))
                out << "COVER " << std::quoted(n.cover) << '\n';
            if (n.last_checked > 0)
                out << "LAST_CHECKED " << n.last_checked << '\n';
            const auto data = out.str();
            if (data.size() > max_response_bytes)
                return false;
            return atomic_write(manifest, data);
        }
        bool open_cached(const std::string &path, Publication &publication, std::string &error)
        {
            Novel n;
            if (!load_novel(path, n, error))
                return false;
            Publication p;
            p.path = path;
            p.title = n.title;
            p.author = n.author;
            p.online = true;
            p.new_chapters = n.new_chapters;
            std::ifstream cover(cover_path(path), std::ios::binary | std::ios::ate);
            if (cover && cover.tellg() > 0 && cover.tellg() <= static_cast<std::streamoff>(max_response_bytes))
                p.cover_path = cover_path(path);
            for (const auto &c : n.chapters)
                p.chapters.push_back({c.title, chapter_path(path, c.url)});
            publication = std::move(p);
            return true;
        }
        void restore_progress(const Publication &publication, Progress &progress)
        {
            auto find = [&](const std::string &id, std::size_t &chapter)
            {
                for (std::size_t i = 0; i < publication.chapters.size(); ++i)
                    if (publication.chapters[i].path == id)
                    {
                        chapter = i;
                        return true;
                    }
                return false;
            };
            if (!progress.chapter_id.empty() && !find(progress.chapter_id, progress.chapter))
            {
                progress.chapter = 0;
                progress.offset = 0;
            }
            if (progress.chapter >= publication.chapters.size())
            {
                progress.chapter = 0;
                progress.offset = 0;
            }
            auto available = [&](const std::string &id, std::size_t &chapter)
            {
                return (id.empty() || find(id, chapter)) && chapter < publication.chapters.size();
            };
            auto &marks = progress.other_bookmarks;
            marks.erase(std::remove_if(marks.begin(), marks.end(), [&](BookmarkPosition &mark)
                                       { return !available(mark.chapter_id, mark.chapter); }),
                        marks.end());
            if (progress.has_bookmark && !available(progress.bookmark_id, progress.bookmark_chapter))
                progress.remove_bookmark(0);
        }
    }
}
