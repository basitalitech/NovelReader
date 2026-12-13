#include "online.hpp"
#include "dictionary.hpp"
#include <curl/curl.h>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <thread>
#ifdef __vita__
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#endif

namespace reader
{
    namespace online
    {
        namespace
        {
            void directories(const std::string &path)
            {
                for (std::size_t i = 1; i <= path.size(); ++i)
                    if (i == path.size() || path[i] == '/')
                    {
                        const auto part = path.substr(0, i);
                        if (part.empty() || part.back() == ':')
                            continue;
                        if (mkdir(part.c_str(), 0777) != 0 && errno != EEXIST)
                            throw std::runtime_error("Could not create download folder. Check free space.");
                    }
            }
            struct Network
            {
                std::mutex init_mutex;
                std::atomic<bool> control_ready{false};
#ifdef __vita__
                std::vector<unsigned char> memory;
                bool net = false, ctl = false, module = false;
#endif
                bool initialized = false;
                void init()
                {
                    std::lock_guard<std::mutex> lock(init_mutex);
                    if (initialized)
                        return;
#ifdef __vita__
                    if (!module)
                    {
                        if (sceSysmoduleLoadModule(SCE_SYSMODULE_NET) < 0)
                            throw std::runtime_error("Could not load networking.");
                        module = true;
                    }
                    if (!net)
                    {
                        memory.resize(2 * 1024 * 1024);
                        SceNetInitParam p{memory.data(), static_cast<int>(memory.size()), 0};
                        if (sceNetInit(&p) < 0)
                            throw std::runtime_error("Could not initialize networking.");
                        net = true;
                    }
                    if (!ctl)
                    {
                        if (sceNetCtlInit() < 0)
                            throw std::runtime_error("Could not initialize Wi-Fi control.");
                        ctl = true;
                        control_ready.store(true, std::memory_order_release);
                    }
#endif
                    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
                        throw std::runtime_error("Could not initialize HTTPS.");
                    initialized = true;
                }
                bool local_ip(std::string &ip_address, std::string &error)
                {
                    try
                    {
                        init();
                    }
                    catch (const std::exception &e)
                    {
                        error = e.what();
                        return false;
                    }
#ifdef __vita__
                    int state = 0;
                    if (sceNetCtlInetGetState(&state) < 0 || state != SCE_NETCTL_STATE_CONNECTED)
                    {
                        error = "Connect Wi-Fi in Vita Settings, then retry.";
                        return false;
                    }
                    SceNetCtlInfo info{};
                    if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) < 0 || info.ip_address[0] == '\0')
                    {
                        error = "Could not determine Vita IP address.";
                        return false;
                    }
                    info.ip_address[sizeof(info.ip_address) - 1] = '\0';
                    ip_address = info.ip_address;
                    return true;
#else
                    ip_address = "127.0.0.1";
                    return true;
#endif
                }
                int connection_state() const
                {
#ifdef __vita__
                    // Calling a NET export before its sysmodule and NetCtl are initialized
                    // can abort that first frame. Publish readiness from the worker before
                    // querying.
                    if (!control_ready.load(std::memory_order_acquire))
                        return -1;
                    int state = 0;
                    return sceNetCtlInetGetState(&state) >= 0 ? state : -1;
#else
                    return -1;
#endif
                }
                ~Network()
                {
                    if (initialized)
                        curl_global_cleanup();
#ifdef __vita__
                    if (ctl)
                        sceNetCtlTerm();
                    if (net)
                        sceNetTerm();
                    if (module)
                        sceSysmoduleUnloadModule(SCE_SYSMODULE_NET);
#endif
                }
            };
            struct Transfer
            {
                std::string bytes;
                const std::atomic<bool> &cancel;
                bool oversized = false, failed = false;
            };
            size_t write(char *data, size_t size, size_t count, void *ptr)
            {
                auto &t = *static_cast<Transfer *>(ptr);
                if (t.cancel || (count && size > max_response_bytes / count) || size * count > max_response_bytes - t.bytes.size())
                {
                    t.oversized = !t.cancel;
                    return 0;
                }
                try
                {
                    t.bytes.append(data, size * count);
                }
                catch (...)
                {
                    t.failed = true;
                    return 0;
                }
                return size * count;
            }
            int progress(void *ptr, curl_off_t, curl_off_t, curl_off_t, curl_off_t) { return static_cast<Transfer *>(ptr)->cancel ? 1 : 0; }
            std::string http(Network &network, const std::string &assets, const std::string &source, std::string url, const std::atomic<bool> &cancel, bool artwork = false, bool updates = false, bool dictionary = false)
            {
                network.init();
#ifdef __vita__
                int state = 0;
                if (sceNetCtlInetGetState(&state) < 0 || state != SCE_NETCTL_STATE_CONNECTED)
                    throw std::runtime_error("Connect Wi-Fi in Vita Settings, then retry.");
#endif
                for (int redirect = 0; redirect < 6; ++redirect)
                {
                    if (cancel)
                        throw std::runtime_error("Canceled.");
                    if (!(dictionary ? reader::dictionary::allowed_api_url(url)
                          : updates  ? url == latest_release_url
                          : artwork  ? allowed_cover_url(url)
                                     : allowed_url(source, url)))
                        throw std::runtime_error("Redirect left the allowed HTTPS hosts.");
                    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
                    if (!curl)
                        throw std::runtime_error("Not enough memory for HTTPS.");
                    auto *c = curl.get();
                    Transfer transfer{{}, cancel};
                    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
                    const std::string agent = std::string("NovelReader/") + app_version + " (PS Vita)";
                    curl_easy_setopt(c, CURLOPT_USERAGENT, agent.c_str());
                    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
                    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
                    curl_easy_setopt(c, CURLOPT_PROXY, "");
                    curl_easy_setopt(c, CURLOPT_CAINFO, (assets + "/cacert.pem").c_str());
                    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
                    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
                    curl_easy_setopt(c, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
                    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, (artwork || dictionary) ? 8L : 15L);
                    curl_easy_setopt(c, CURLOPT_TIMEOUT, artwork ? 10L : dictionary ? 15L : 40L);
                    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
                    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write);
                    curl_easy_setopt(c, CURLOPT_WRITEDATA, &transfer);
                    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
                    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, progress);
                    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &transfer);
                    const auto code = curl_easy_perform(c);
                    if (cancel)
                        throw std::runtime_error(updates ? "Update check canceled." : "Canceled. Completed chapters are kept.");
                    if (transfer.oversized)
                        throw std::runtime_error("Response exceeds 4 MiB.");
                    if (transfer.failed)
                        throw std::runtime_error("Not enough memory for response.");
                    if (code != CURLE_OK)
                        throw std::runtime_error(std::string("HTTPS: ") + curl_easy_strerror(code));
                    long status = 0;
                    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
                    if (status >= 300 && status < 400)
                    {
                        char *target = nullptr;
                        curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &target);
                        if (!target)
                            throw std::runtime_error("Invalid source redirect.");
                        url = target;
                        continue;
                    }
                    if (dictionary && status == 404)
                        return std::move(transfer.bytes);
                    if (updates && status == 404)
                        throw std::runtime_error("No published release found, or the repository is unavailable.");
                    if (updates && (status == 403 || status == 429))
                        throw std::runtime_error("GitHub denied the update check or its request limit was reached. Try later.");
                    if (status != 200)
                        throw std::runtime_error((updates ? "Update server" : "Source") + std::string(" returned HTTP ") + std::to_string(status) + ". Try again later.");
                    if (transfer.bytes.find("Just a moment...") != std::string::npos || transfer.bytes.find("cf-chl-") != std::string::npos)
                        throw std::runtime_error("Source requires browser verification. Try another source.");
                    return std::move(transfer.bytes);
                }
                throw std::runtime_error("Too many source redirects.");
            }
            std::string format_mb(std::uint64_t bytes)
            {
                std::ostringstream out;
                out << std::fixed << std::setprecision(1) << (static_cast<double>(bytes) / (1024.0 * 1024.0)) << " MB";
                return out.str();
            }
            struct FileTransfer
            {
                std::ofstream out;
                const std::atomic<bool> &cancel;
                std::function<void(std::uint64_t, std::uint64_t)> on_progress;
                std::uint64_t written = 0;
                std::uint64_t expected = 0;
                std::uint64_t last_reported = 0;
                bool oversized = false, failed = false;
            };
            size_t write_file_cb(char *data, size_t size, size_t count, void *ptr)
            {
                auto &t = *static_cast<FileTransfer *>(ptr);
                if (t.cancel)
                    return 0;
                if (count && size > max_vpk_bytes / count)
                {
                    t.oversized = true;
                    return 0;
                }
                const std::size_t bytes = size * count;
                if (bytes > max_vpk_bytes - t.written)
                {
                    t.oversized = true;
                    return 0;
                }
                t.out.write(data, static_cast<std::streamsize>(bytes));
                if (!t.out)
                {
                    t.failed = true;
                    return 0;
                }
                t.written += bytes;
                if (t.on_progress && (t.written - t.last_reported >= 131072 || t.written == t.expected))
                {
                    t.last_reported = t.written;
                    t.on_progress(t.written, t.expected);
                }
                return bytes;
            }
            int progress_file_cb(void *ptr, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t)
            {
                auto &t = *static_cast<FileTransfer *>(ptr);
                if (t.cancel)
                    return 1;
                if (dltotal > 0 && static_cast<std::uint64_t>(dltotal) <= max_vpk_bytes)
                    t.expected = static_cast<std::uint64_t>(dltotal);
                if (t.on_progress && dlnow > 0)
                {
                    const auto now_bytes = static_cast<std::uint64_t>(dlnow);
                    if (now_bytes >= t.last_reported + 131072)
                    {
                        t.last_reported = now_bytes;
                        t.on_progress(now_bytes, t.expected);
                    }
                }
                return 0;
            }
            void http_download_vpk(Network &network, const std::string &assets, std::string url,
                                   const std::string &tmp_path, std::uint64_t expected_size,
                                   const std::atomic<bool> &cancel,
                                   std::function<void(std::uint64_t, std::uint64_t)> on_progress)
            {
                network.init();
#ifdef __vita__
                int state = 0;
                if (sceNetCtlInetGetState(&state) < 0 || state != SCE_NETCTL_STATE_CONNECTED)
                    throw std::runtime_error("Connect Wi-Fi in Vita Settings, then retry.");
#endif
                for (int redirect = 0; redirect < 6; ++redirect)
                {
                    if (cancel)
                        throw std::runtime_error("Update download canceled.");
                    if (!allowed_release_asset_url(url, redirect > 0))
                        throw std::runtime_error("Update URL left the allowed GitHub hosts.");
                    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
                    if (!curl)
                        throw std::runtime_error("Not enough memory for HTTPS.");
                    auto *c = curl.get();
                    FileTransfer transfer{{}, cancel, on_progress, 0, expected_size, 0, false, false};
                    transfer.out.open(tmp_path, std::ios::binary | std::ios::trunc);
                    if (!transfer.out)
                        throw std::runtime_error("Could not create update file. Check free storage.");
                    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
                    const std::string agent = std::string("NovelReader/") + app_version + " (PS Vita)";
                    curl_easy_setopt(c, CURLOPT_USERAGENT, agent.c_str());
                    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
                    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
                    curl_easy_setopt(c, CURLOPT_PROXY, "");
                    curl_easy_setopt(c, CURLOPT_CAINFO, (assets + "/cacert.pem").c_str());
                    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
                    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
                    curl_easy_setopt(c, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
                    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
                    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1024L);
                    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
                    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
                    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_file_cb);
                    curl_easy_setopt(c, CURLOPT_WRITEDATA, &transfer);
                    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
                    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, progress_file_cb);
                    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &transfer);
                    const auto code = curl_easy_perform(c);
                    transfer.out.close();
                    if (cancel)
                    {
                        std::remove(tmp_path.c_str());
                        throw std::runtime_error("Update download canceled.");
                    }
                    if (transfer.oversized)
                    {
                        std::remove(tmp_path.c_str());
                        throw std::runtime_error("Update VPK exceeds 64 MiB limit.");
                    }
                    if (transfer.failed)
                    {
                        std::remove(tmp_path.c_str());
                        throw std::runtime_error("Could not write update file. Check free storage.");
                    }
                    if (code != CURLE_OK)
                    {
                        std::remove(tmp_path.c_str());
                        throw std::runtime_error(std::string("HTTPS: ") + curl_easy_strerror(code));
                    }
                    long status = 0;
                    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
                    if (status >= 300 && status < 400)
                    {
                        char *target = nullptr;
                        curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &target);
                        std::remove(tmp_path.c_str());
                        if (!target)
                            throw std::runtime_error("Invalid GitHub redirect.");
                        url = target;
                        continue;
                    }
                    if (status != 200)
                    {
                        std::remove(tmp_path.c_str());
                        throw std::runtime_error("GitHub returned HTTP " + std::to_string(status) + ". Try again later.");
                    }
                    if (expected_size > 0 && transfer.written != expected_size)
                    {
                        std::remove(tmp_path.c_str());
                        throw std::runtime_error("Downloaded VPK size did not match release metadata.");
                    }
                    return;
                }
                std::remove(tmp_path.c_str());
                throw std::runtime_error("Too many redirects while downloading update.");
            }
        }
        struct Service::Impl
        {
            std::string assets, directory;
            std::mutex mutex;
            std::thread thread;
            std::atomic<bool> canceled{false};
            Update state;
            Network network;
            Fetch transport;
            Impl(std::string a, std::string d, Fetch t) : assets(std::move(a)), directory(std::move(d)), transport(std::move(t)) {}
            ~Impl()
            {
                canceled = true;
                if (thread.joinable())
                    thread.join();
            }
            void status(std::size_t done, std::size_t total, const std::string &message)
            {
                std::lock_guard<std::mutex> lock(mutex);
                state.completed = done;
                state.total = total;
                state.message = message;
            }
            Result adapt(const Request &request, const std::string &operation, const std::string &url)
            {
                const Fetch fetch = [&](const std::string &target)
                { return transport ? transport(target) : http(network, assets, request.source, target, canceled); };
                return run_adapter(assets, request.source, operation, url, request.query, fetch, canceled);
            }
            void fetch_novel_chapters(const std::string &source, const std::string &novel_url, Novel &novel,
                                      bool report_pages, std::size_t progress_done, std::size_t progress_total,
                                      const std::string &status_prefix)
            {
                novel = {};
                novel.source = source;
                novel.url = novel_url;
                Request req;
                req.source = source;
                std::set<std::string> pages, chapters;
                auto url = novel_url;
                while (!url.empty())
                {
                    if (canceled)
                        throw std::runtime_error("Canceled.");
                    if (pages.size() >= 400 || !pages.insert(url).second)
                        throw std::runtime_error("Chapter pagination is too large or repeats.");
                    if (report_pages)
                        status(pages.size(), 0, "Loading chapter list, page " + std::to_string(pages.size()) + "...");
                    else
                        status(progress_done, progress_total,
                               status_prefix + (pages.size() > 1 ? (" (p." + std::to_string(pages.size()) + ")") : ""));
                    auto page = adapt(req, "chapters", url);
                    if (novel.title.empty())
                    {
                        novel.title = page.title;
                        novel.author = page.author;
                        novel.description = page.description;
                    }
                    if (novel.cover.empty())
                        novel.cover = page.cover;
                    for (auto &c : page.items)
                        if (chapters.insert(c.url).second)
                            novel.chapters.push_back(std::move(c));
                    if (novel.chapters.size() > 20000)
                        throw std::runtime_error("Novel exceeds 20,000 chapters.");
                    url = page.next;
                }
                if (novel.title.empty() || novel.chapters.empty())
                    throw std::runtime_error("Novel details or chapters unavailable. Source layout may have changed.");
            }
            static std::size_t count_added_chapters(const Novel &existing, const Novel &fresh)
            {
                std::set<std::string> known;
                for (const auto &c : existing.chapters)
                    known.insert(c.url);
                std::size_t added = 0;
                for (const auto &c : fresh.chapters)
                    if (!known.count(c.url))
                        ++added;
                return added;
            }
            void load_chapters(const Request &request, Update &result)
            {
                Novel novel;
                fetch_novel_chapters(request.source, request.url, novel, true, 0, 0, {});
                auto path = novel_path(directory, novel);
                Novel existing;
                std::string existing_err;
                if (load_novel(path, existing, existing_err) && existing.source == novel.source && existing.url == novel.url)
                {
                    const auto added = count_added_chapters(existing, novel);
                    novel.new_chapters = std::min<std::size_t>(20000, existing.new_chapters + added);
                    if (novel.cover.empty())
                        novel.cover = existing.cover;
                }
                novel.last_checked = static_cast<std::uint64_t>(std::time(nullptr));
                directories(directory + '/' + novel.source);
                if (!save_novel(path, novel))
                    throw std::runtime_error("Could not save novel index. Check free space.");
                if (!novel.cover.empty())
                {
                    status(0, 0, "Loading cover artwork...");
                    // Optional artwork is downloaded on this worker only. A
                    // failed image must never prevent opening a novel.
                    try
                    {
                        auto bytes = transport ? transport(novel.cover) : http(network, assets, request.source, novel.cover, canceled, true);
                        ImageInfo info;
                        std::string error;
                        if (!canceled && bytes.size() <= max_response_bytes && inspect_image(bytes, info, error))
                            atomic_write(cover_path(path), bytes);
                    }
                    catch (const std::exception &)
                    {
                    }
                    if (canceled)
                        throw std::runtime_error("Canceled.");
                }
                result.novel = std::move(novel);
                result.manifest = path;
            }
            void batch_check_chapters(const Request &request, Update &result)
            {
                const auto total = request.manifests.size();
                if (total == 0)
                    throw std::runtime_error("No online novels in Library to check.");
                status(0, total, "Checking 1 / " + std::to_string(total) + "...");
                for (std::size_t i = 0; i < total; ++i)
                {
                    if (canceled)
                    {
                        result.error = "Canceled after checking " + std::to_string(i) + " / " + std::to_string(total) + " novels.";
                        return;
                    }
                    const auto &manifest = request.manifests[i];
                    Novel existing;
                    std::string load_error;
                    if (!load_novel(manifest, existing, load_error))
                    {
                        result.batch_results.push_back({manifest, manifest, 0, 0, 0, load_error});
                        status(i + 1, total, "Checked " + std::to_string(i + 1) + " / " + std::to_string(total));
                        continue;
                    }
                    const std::string prefix = "Checking " + existing.title + " (" + std::to_string(i + 1) + "/" + std::to_string(total) + ")";
                    status(i, total, prefix + "...");
                    if (!has_source(existing.source))
                    {
                        result.batch_results.push_back({manifest, existing.title, existing.chapters.size(), existing.chapters.size(), 0,
                                                        "Source '" + existing.source + "' is not installed."});
                        status(i + 1, total, "Checked " + std::to_string(i + 1) + " / " + std::to_string(total));
                        continue;
                    }
                    try
                    {
                        Novel fresh;
                        fetch_novel_chapters(existing.source, existing.url, fresh, false, i, total, prefix);
                        const auto added = count_added_chapters(existing, fresh);
                        fresh.new_chapters = std::min<std::size_t>(20000, existing.new_chapters + added);
                        fresh.last_checked = static_cast<std::uint64_t>(std::time(nullptr));
                        if (fresh.cover.empty())
                            fresh.cover = existing.cover;
                        if (!save_novel(manifest, fresh))
                            throw std::runtime_error("Could not save updated novel index.");
                        result.batch_results.push_back({manifest, fresh.title, existing.chapters.size(), fresh.chapters.size(), added, ""});
                    }
                    catch (const std::exception &e)
                    {
                        if (canceled)
                        {
                            result.error = "Canceled after checking " + std::to_string(i) + " / " + std::to_string(total) + " novels.";
                            return;
                        }
                        result.batch_results.push_back({manifest, existing.title, existing.chapters.size(), existing.chapters.size(), 0, e.what()});
                    }
                    status(i + 1, total, "Checked " + std::to_string(i + 1) + " / " + std::to_string(total));
                    if (i + 1 < total && !transport)
                        for (int n = 0; n < 5 && !canceled; ++n)
                            std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
            }
            void download_chapters(const Request &request, Update &result)
            {
                auto novel = request.novel;
                if (novel.source != request.source || !allowed_url(novel.source, novel.url) || request.chapter >= novel.chapters.size())
                    throw std::runtime_error("Invalid download request.");
                const auto path = novel_path(directory, novel);
                directories(directory + '/' + novel.source);
                const auto chapter_file = chapter_path(path, novel.url);
                directories(chapter_file.substr(0, chapter_file.find_last_of('/')));
                if (!save_novel(path, novel))
                    throw std::runtime_error("Could not save novel index.");
                const auto begin = request.all ? 0 : request.chapter;
                const auto end = request.all ? novel.chapters.size() : begin + std::min(novel.chapters.size() - begin, std::max<std::size_t>(1, request.count));
                std::size_t done = 0, total = 0;
                for (auto i = begin; i < end; ++i)
                    if (!novel.chapters[i].locked)
                        ++total;
                for (auto i = begin; i < end; ++i)
                {
                    if (canceled)
                        throw std::runtime_error("Canceled. Completed chapters are kept.");
                    const auto &chapter = novel.chapters[i];
                    if (cached(path, chapter.url))
                    {
                        Book book;
                        std::string error;
                        if (load_book(chapter_path(path, chapter.url), book, error) && !book.text.empty())
                        {
                            if (!chapter.locked)
                                ++done;
                            continue;
                        }
                    }
                    if (chapter.locked)
                    {
                        if (!request.all && !request.count)
                            throw std::runtime_error("This chapter requires login or purchase.");
                        continue;
                    }
                    status(done, total, "Downloading " + std::to_string(done + 1) + " / " + std::to_string(total));
                    auto page = adapt(request, "chapter", chapter.url);
                    if (page.text.empty() || page.text.size() > max_chapter_bytes)
                        throw std::runtime_error("Chapter text is empty or exceeds 2 MiB.");
                    if (!atomic_write(chapter_path(path, chapter.url), page.text))
                        throw std::runtime_error("Could not save chapter. Check free space.");
                    ++done;
                    status(done, total, "Saved " + std::to_string(done) + " / " + std::to_string(total));
                    // Sequential requests with a short cancelable pause avoid flooding a source.
                    if (request.all || request.count)
                        for (int n = 0; n < 5 && !canceled; ++n)
                            std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                result.novel = std::move(novel);
                result.manifest = path;
            }
            void work(Request request)
            {
                Update result;
                result.request = request;
                try
                {
                    if (request.action == Action::CheckUpdates)
                    {
                        status(0, 0, "Checking GitHub for updates...");
                        const auto bytes = transport ? transport(latest_release_url) : http(network, assets, "", latest_release_url, canceled, false, true);
                        if (canceled)
                            throw std::runtime_error("Update check canceled.");
                        result.result = release_info(assets, bytes, app_version, canceled);
                    }
                    else if (request.action == Action::DownloadUpdate)
                    {
                        if (!allowed_release_asset_url(request.url, false) || request.target_path.empty())
                            throw std::runtime_error("Invalid update download request.");
                        const auto slash = request.target_path.find_last_of('/');
                        if (slash != std::string::npos)
                            directories(request.target_path.substr(0, slash));
                        const std::string tmp = request.target_path + ".tmp";
                        status(0, static_cast<std::size_t>(request.expected_size / 1024), "Downloading update VPK...");
                        if (transport)
                        {
                            const auto bytes = transport(request.url);
                            if (canceled)
                                throw std::runtime_error("Update download canceled.");
                            if (bytes.size() > max_vpk_bytes)
                                throw std::runtime_error("Update VPK exceeds 64 MiB limit.");
                            if (request.expected_size > 0 && bytes.size() != request.expected_size)
                                throw std::runtime_error("Downloaded VPK size did not match release metadata.");
                            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
                            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                            out.close();
                            if (!out)
                            {
                                std::remove(tmp.c_str());
                                throw std::runtime_error("Could not write update file. Check free storage.");
                            }
                            status(bytes.size() / 1024, bytes.size() / 1024, "Verifying VPK...");
                        }
                        else
                        {
                            http_download_vpk(network, assets, request.url, tmp, request.expected_size, canceled,
                                              [&](std::uint64_t done, std::uint64_t total)
                                              {
                                                  std::string msg = "Downloading update (" + format_mb(done);
                                                  if (total > 0)
                                                      msg += " / " + format_mb(total);
                                                  msg += ")...";
                                                  status(static_cast<std::size_t>(done / 1024),
                                                         static_cast<std::size_t>(total / 1024), msg);
                                              });
                            status(static_cast<std::size_t>(request.expected_size / 1024),
                                   static_cast<std::size_t>(request.expected_size / 1024), "Verifying VPK...");
                        }
                        std::string verify_error;
                        if (!verify_vpk_archive(tmp, verify_error))
                        {
                            std::remove(tmp.c_str());
                            throw std::runtime_error(verify_error);
                        }
                        if (std::rename(tmp.c_str(), request.target_path.c_str()) != 0)
                        {
                            std::remove(tmp.c_str());
                            throw std::runtime_error("Could not save verified VPK. Check free storage.");
                        }
                        result.manifest = request.target_path;
                    }
                    else if (request.action == Action::Browse)
                    {
                        status(0, 0, "Loading catalog...");
                        result.result = adapt(request, "browse", request.url);
                    }
                    else if (request.action == Action::Remove)
                    {
                        status(0, 0, "Deleting downloaded book data...");
                        if (!remove_downloads(request.manifest, result.error))
                            throw std::runtime_error(result.error);
                        result.manifest = request.manifest;
                    }
                    else if (request.action == Action::ClearCache)
                    {
                        status(0, 0, "Clearing downloaded chapters...");
                        if (!clear_cached_chapters(request.manifest, result.error))
                            throw std::runtime_error(result.error);
                        result.manifest = request.manifest;
                    }
                    else if (request.action == Action::Chapters)
                        load_chapters(request, result);
                    else if (request.action == Action::BatchCheckChapters)
                        batch_check_chapters(request, result);
                    else if (request.action == Action::LookupWord)
                    {
                        const std::string target_url = request.url;
                        if (!reader::dictionary::allowed_api_url(target_url))
                            throw std::runtime_error("Invalid dictionary request.");
                        status(0, 0, "Looking up definition...");
                        const auto bytes = transport ? transport(target_url) : http(network, assets, "", target_url, canceled, false, false, true);
                        if (canceled)
                            throw std::runtime_error("Lookup canceled.");
                        result.result.text = bytes;
                    }
                    else
                        download_chapters(request, result);
                    result.message = "Complete.";
                }
                catch (const std::exception &e)
                {
                    result.error = e.what();
                }
                catch (...)
                {
                    result.error = "Online operation failed.";
                }
                std::lock_guard<std::mutex> lock(mutex);
                result.completed = state.completed;
                result.total = state.total;
                result.done = true;
                state = std::move(result);
            }
        };
        Service::Service(const std::string &assets, const std::string &directory, Fetch transport) : impl_(new Impl(assets, directory, std::move(transport))) {}
        Service::~Service() = default;
        bool Service::start(const Request &request)
        {
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                if (impl_->state.busy)
                    return false;
            }
            if (impl_->thread.joinable())
                impl_->thread.join();
            impl_->canceled = false;
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                impl_->state = {};
                impl_->state.busy = true;
            }
            try
            {
                impl_->thread = std::thread([this, request]
                                            { impl_->work(request); });
            }
            catch (const std::exception &e)
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                impl_->state = {};
                impl_->state.done = true;
                impl_->state.request = request;
                impl_->state.error = std::string("Worker start failed: ") + e.what();
                return false;
            }
            catch (...)
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                impl_->state = {};
                impl_->state.done = true;
                impl_->state.request = request;
                impl_->state.error = "Worker start failed: unknown exception.";
                return false;
            }
            return true;
        }
        void Service::cancel() { impl_->canceled = true; }
        int Service::connection_state() const { return impl_->network.connection_state(); }
        bool Service::ensure_network(std::string &ip_address, std::string &error)
        {
            return impl_->network.local_ip(ip_address, error);
        }
        Update Service::poll()
        {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            if (impl_->state.done)
            {
                auto result = std::move(impl_->state);
                impl_->state = {};
                return result;
            }
            Update result;
            result.busy = impl_->state.busy;
            result.completed = impl_->state.completed;
            result.total = impl_->state.total;
            result.message = impl_->state.message;
            return result;
        }
    }
}
