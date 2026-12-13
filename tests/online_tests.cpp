#include "online.hpp"
#include "../src/online_html.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <map>
#include <stdexcept>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

using namespace reader;
using namespace reader::online;
namespace
{
    const std::string assets = NOVELREADER_ASSETS;
    void check(bool ok, const char *message)
    {
        if (!ok)
            throw std::runtime_error(message);
    }
    std::string scratch()
    {
        char name[] = "./online-tests-XXXXXX";
        char *result = mkdtemp(name);
        if (!result)
            throw std::runtime_error("Cannot create test directory.");
        return result;
    }
    Result parse(const std::string &source, const std::string &op, const std::string &html, const std::string &url = "", const std::string &query = "")
    {
        std::atomic<bool> cancel{false};
        return run_adapter(assets, source, op, url, query, [&](const std::string &)
                           { return html; }, cancel);
    }
    Update finish(Service &service)
    {
        for (unsigned i = 0; i < 12000; ++i)
        {
            auto u = service.poll();
            if (u.done)
                return u;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        throw std::runtime_error("Worker did not finish.");
    }
    void parsers()
    {
        check(html_text("Chapter <!-- -->1") == "Chapter 1", "HTML comments are not visible text");
        check(html_text("<p>A &amp; B &#x1F600;</p><script>ignore <a>evil</a></script><style>hide</style><p>C<br>D</p>") == "A & B 😀\nC\nD", "HTML text and raw elements");
        auto nodes = html_select("<div data-x='a > b'><div>inside</div>outside</div>", "div", "data-x", "a > b");
        check(nodes.size() == 1 && nodes[0].text == "inside\noutside", "Nested HTML and quoted tag delimiter");
        auto n = parse("novgo", "chapters", "<h1>Test novel</h1><meta property='og:novel:author' content='Author'><a href='/book/last.html'>Latest</a><div id='list-chapter'><ul><li><a title='Chapter 1' href='/book/1.html'>one</a></li></ul><a rel='next' href='/book.html?page=2'>Next</a></div>", "https://novgo.net/book.html");
        check(n.items.size() == 1 && n.items[0].title == "Chapter 1" && n.author == "Author" && n.next == "https://novgo.net/book.html?page=2", "Novgo chapter scope and pagination");
        auto a = parse("asura", "chapters", "<h1>Novel</h1><a href='/novels/book/chapter/2'>Last</a><astro-island component-url='/NovelChapterList.hash.js'><a href='/novels/book/chapter/2'><span title='Locked chapter'>Chapter 2</span></a><a href='/novels/book/chapter/1'>Chapter 1</a></astro-island>", "https://asurascans.com/novels/book");
        check(a.items.size() == 2 && a.items[0].url.back() == '1' && a.items[1].locked, "Asura ordering and locked chapters");
        check(parse("asura", "chapter", "<p>Chrome</p><p data-para='1'>Story &amp; text</p><p data-para='2'>More.</p><p>Comments</p>", "https://asurascans.com/novels/book/chapter/1").text == "Story & text\n\nMore.", "Asura excludes reader chrome");
        auto search = parse("asura", "browse", "{\"data\":[{\"title\":\"A \\uD83D\\uDE00\",\"slug\":\"book\"}]}", "", "test");
        check(search.items.size() == 1 && search.items[0].title == "A 😀", "Asura JSON search");
        auto b = parse("beast", "chapters", "<h1>Novel</h1><div id='chapterList'><a data-premium='1' href='/series/book/2'>Chapter 2</a><a data-premium='0' href='/series/book/1'>Chapter 1</a></div>", "https://beastnovels.com/series/book");
        check(b.items.size() == 2 && b.items[1].locked, "Beast premium detection");
        check(parse("beast", "chapter", "<div class='reader'><div class='chapter-content'><p>Story</p><div>Another paragraph</div></div><p>Comments</p></div>", "https://beastnovels.com/series/book/1").text == "Story\nAnother paragraph", "Beast nested content");
        check(parse("novgo", "chapter", "<div id='chapter-content'><p>Words</p><p>Next</p></div>", "https://novgo.net/book/1.html").text == "Words\nNext", "Novgo text");
        check(parse("beast", "browse", "[{\"name\":\"Book\",\"url\":\"https:\\/\\/beastnovels.com\\/series\\/book\"}]", "", "book").items.size() == 1, "Beast JSON search");
        for (const auto &s : sources())
        {
            bool failed = false;
            try
            {
                parse(s.id, "chapter", "<html><h1>Login required</h1></html>", s.home + "/missing");
            }
            catch (...)
            {
                failed = true;
            }
            check(failed, "Missing chapter content must fail rather than cache login HTML");
            check(!allowed_url(s.id, s.home + ".evil.test/path") && !allowed_url(s.id, "file:///etc/passwd") && !allowed_url(s.id, s.home + "/\r\nInjected"), "Host and scheme validation");
        }
        check(allowed_url("asura", "https://api.asurascans.com/api/novel-series?search=a"), "Asura public API allowed");
        bool failed = false;
        try
        {
            parse("beast", "browse", "[{\"name\":\"Book\",\"url\":\"https://evil.test/book\"}]", "", "book");
        }
        catch (...)
        {
            failed = true;
        }
        check(failed, "Remote URLs cannot escape source");
    }
    void updates()
    {
        std::atomic<bool> canceled{false};
        const auto json = [](const std::string &tag)
        { return "{\"tag_name\":\"" + tag + "\",\"draft\":false,\"prerelease\":false}"; };
        check(release_info(assets, json("v0.8.0"), "0.7.0", canceled).text.find("Update available") != std::string::npos, "New release was not detected");
        check(release_info(assets, json("v0.10"), "0.9.0", canceled).text.find("Update available") != std::string::npos, "Version comparison is lexical");
        for (const auto *tag : {"v0.7", "0.7.0", "v0.6.99"})
            check(release_info(assets, json(tag), "0.7.0", canceled).text.find("up to date") != std::string::npos, "Equal or older release offered as update");
        for (const auto *data : {"{}", "[]", "not JSON", "{\"tag_name\":\"v0.8\",\"draft\":false,\"prerelease\":true}",
                                 "{\"tag_name\":\"v0.8\",\"draft\":true,\"prerelease\":false}"})
        {
            bool failed = false;
            try
            {
                release_info(assets, data, "0.7.0", canceled);
            }
            catch (...)
            {
                failed = true;
            }
            check(failed, "Malformed or unpublished release accepted");
        }
        for (const auto *tag : {"latest", "v0.8.0-beta", "v1.2.3.4", "v9999999.0", "v1..2", "v1.2x"})
        {
            bool failed = false;
            try
            {
                release_info(assets, json(tag), "0.7.0", canceled);
            }
            catch (...)
            {
                failed = true;
            }
            check(failed, "Unsupported version accepted");
        }
        const auto dir = scratch();
        unsigned calls = 0;
        Service service(assets, dir, [&](const std::string &url)
                        {check(url==latest_release_url,"Update URL is not fixed");++calls;return json("v9.0.0"); });
        Request request;
        request.action = Action::CheckUpdates;
        request.url = "https://evil.test/";
        check(service.start(request), "Update worker did not start");
        auto result = finish(service);
        check(result.error.empty() && result.request.action == Action::CheckUpdates && calls == 1 &&
                  result.result.text.find("Update available") != std::string::npos && result.manifest.empty(),
              "Update worker changed novel state or lost its result");
        Service failure(assets, dir, [](const std::string &) -> std::string
                        { throw std::runtime_error("Offline test"); });
        check(failure.start(request), "Offline update worker did not start");
        result = finish(failure);
        check(result.error == "Offline test" && result.request.action == Action::CheckUpdates, "Update errors are not surfaced");
        std::atomic<bool> entered{false}, release{false};
        Service cancel(assets, dir, [&](const std::string &)
                       {entered=true;while(!release)std::this_thread::yield();return json("v9.0.0"); });
        check(cancel.start(request), "Cancelable update worker did not start");
        while (!entered)
            std::this_thread::yield();
        cancel.cancel();
        release = true;
        result = finish(cancel);
        check(!result.error.empty() && result.result.text.empty(), "Canceled update check reported success");

        // v0.9.4: GitHub release .vpk asset parsing, host allowlist, and Action::DownloadUpdate
        const std::string asset_url = "https://github.com/basitalitech/NovelReader/releases/download/v9.0.0/NovelReader.vpk";
        const std::string release_with_asset =
            "{\"tag_name\":\"v9.0.0\",\"draft\":false,\"prerelease\":false,\"assets\":["
            "{\"name\":\"notes.txt\",\"browser_download_url\":\"https://github.com/basitalitech/NovelReader/releases/download/v9.0.0/notes.txt\",\"size\":100},"
            "{\"name\":\"NovelReader.vpk\",\"browser_download_url\":\"" + asset_url + "\",\"size\":12345}]}";
        const auto parsed = release_info(assets, release_with_asset, "0.9.4", canceled);
        check(parsed.update_available && parsed.asset_name == "NovelReader.vpk" &&
                  parsed.asset_url == asset_url && parsed.asset_size == 12345,
              "Release VPK asset was not extracted");
        check(allowed_release_asset_url(asset_url, false), "Valid GitHub release asset URL rejected");
        check(!allowed_release_asset_url("https://github.com/other/repo/releases/download/v1/a.vpk", false),
              "Other GitHub repo accepted as release source");
        check(allowed_release_asset_url("https://objects.githubusercontent.com/github-production-release-asset/123", true),
              "GitHub CDN redirect host rejected");
        check(!allowed_release_asset_url("https://evil.test/NovelReader.vpk", true),
              "Untrusted redirect host accepted");

        // Build a minimal valid stored ZIP archive containing eboot.bin and sce_sys/param.sfo
        auto make_zip = [](const std::vector<std::pair<std::string, std::string>> &files) -> std::string
        {
            std::string out, central;
            auto put16 = [](std::string &s, std::uint16_t v)
            { s.push_back(static_cast<char>(v & 0xff)); s.push_back(static_cast<char>((v >> 8) & 0xff)); };
            auto put32 = [](std::string &s, std::uint32_t v)
            { for (int i = 0; i < 4; ++i) s.push_back(static_cast<char>((v >> (i * 8)) & 0xff)); };
            for (const auto &f : files)
            {
                const std::uint32_t offset = static_cast<std::uint32_t>(out.size());
                out.append("PK\x03\x04", 4);
                put16(out, 20); put16(out, 0); put16(out, 0); put16(out, 0); put16(out, 0);
                put32(out, 0);
                put32(out, static_cast<std::uint32_t>(f.second.size()));
                put32(out, static_cast<std::uint32_t>(f.second.size()));
                put16(out, static_cast<std::uint16_t>(f.first.size()));
                put16(out, 0);
                out.append(f.first);
                out.append(f.second);

                central.append("PK\x01\x02", 4);
                put16(central, 20); put16(central, 20); put16(central, 0); put16(central, 0); put16(central, 0); put16(central, 0);
                put32(central, 0);
                put32(central, static_cast<std::uint32_t>(f.second.size()));
                put32(central, static_cast<std::uint32_t>(f.second.size()));
                put16(central, static_cast<std::uint16_t>(f.first.size()));
                put16(central, 0); put16(central, 0); put16(central, 0); put16(central, 0);
                put32(central, 0);
                put32(central, offset);
                central.append(f.first);
            }
            const std::uint32_t cd_offset = static_cast<std::uint32_t>(out.size());
            out.append(central);
            out.append("PK\x05\x06", 4);
            put16(out, 0); put16(out, 0);
            put16(out, static_cast<std::uint16_t>(files.size()));
            put16(out, static_cast<std::uint16_t>(files.size()));
            put32(out, static_cast<std::uint32_t>(central.size()));
            put32(out, cd_offset);
            put16(out, 0);
            return out;
        };
        const std::string valid_vpk = make_zip({{"eboot.bin", "ELF"}, {"sce_sys/param.sfo", "SFO"}});
        const std::string vpk_dest = dir + "/updates/NovelReader-v9.0.0.vpk";
        Service dl_ok(assets, dir, [&](const std::string &u)
                      { check(u == asset_url, "Unexpected VPK URL"); return valid_vpk; });
        Request dl_req;
        dl_req.action = Action::DownloadUpdate;
        dl_req.url = asset_url;
        dl_req.target_path = vpk_dest;
        dl_req.expected_size = valid_vpk.size();
        check(dl_ok.start(dl_req), "DownloadUpdate worker did not start");
        auto dl_res = finish(dl_ok);
        check(dl_res.error.empty() && dl_res.manifest == vpk_dest && access(vpk_dest.c_str(), F_OK) == 0,
              "Valid VPK download did not succeed");

        Service dl_bad(assets, dir, [&](const std::string &) { return std::string("<html>not a vpk</html>"); });
        dl_req.target_path = dir + "/updates/bad.vpk";
        dl_req.expected_size = 0;
        check(dl_bad.start(dl_req), "Bad VPK worker did not start");
        dl_res = finish(dl_bad);
        check(!dl_res.error.empty() && access(dl_req.target_path.c_str(), F_OK) != 0 &&
                  access((dl_req.target_path + ".tmp").c_str(), F_OK) != 0,
              "Corrupt VPK was not rejected or left temporary file");
    }
    void persistence()
    {
        const auto dir = scratch();
        check(!atomic_write(dir, "bytes") && access((dir + ".tmp").c_str(), F_OK) != 0,
              "Failed cache replacement left a temporary file");
        mkdir((dir + "/novgo").c_str(), 0777);
        Novel n{"novgo", "A \"novel\"", "Author", "https://novgo.net/book.html", "Description", {{"One", "https://novgo.net/book/one.html", false}, {"Two", "https://novgo.net/book/two.html", false}}};
        const auto path = novel_path(dir, n);
        check(save_novel(path, n), "Save manifest");
        Novel loaded;
        std::string error;
        check(load_novel(path, loaded, error) && loaded.title == n.title && loaded.chapters.size() == 2, "Manifest round trip");
        check(loaded.cover.empty(), "Legacy manifests must work without cover metadata");
        n.cover = "https://cdn.example.org/cover.png";
        check(save_novel(path, n) && load_novel(path, loaded, error) && loaded.cover == n.cover, "Cover metadata round trip");
        Publication p;
        check(open_publication(path, p, error) && p.online, "Offline publication");
        Progress progress;
        progress.chapter = 1;
        progress.offset = 12;
        progress.has_bookmark = true;
        progress.bookmark_chapter = 0;
        progress.bookmark = 3;
        progress.chapter_id = p.chapters[1].path;
        progress.bookmark_id = p.chapters[0].path;
        check(save_progress(dir + "/save", progress), "Save online progress");
        progress = load_progress(dir + "/save");
        std::swap(p.chapters[0], p.chapters[1]);
        restore_progress(p, progress);
        check(progress.chapter == 0 && progress.offset == 12 && progress.bookmark_chapter == 1 && progress.has_bookmark, "Progress follows stable chapter identity after reordering");
        p.chapters.pop_back();
        restore_progress(p, progress);
        check(!progress.has_bookmark, "Removed bookmarks disabled");
        check(atomic_write(path, "NRONLINE1\n\"novgo\" \"https://evil.test/\"\n\"Title\" \"\" \"\" 1\n\"Chapter\" \"file:///etc/passwd\" 0\n"), "Write malformed manifest");
        check(!load_novel(path, loaded, error), "Untrusted manifest URLs rejected");
    }
    void artwork()
    {
        const auto png = read_file(NOVELREADER_TEST_ICON, max_response_bytes);
        const auto dir = scratch();
        const std::string image_url = "https://cdn.example.org/cover.png";
        const std::string html = "<h1>Artwork fixture</h1><meta property='og:image' content='" + image_url + "'><div id='list-chapter'><a href='/art/1.html'>One</a></div>";
        check(parse("novgo", "chapters", html, "https://novgo.net/art.html").cover == image_url, "Novgo artwork extraction");
        check(parse("asura", "chapters", "<h1>A</h1><meta property='og:image' content='/cover.jpg'><astro-island component-url='NovelChapterList'><a href='/novels/a/chapter/1'>One</a></astro-island>", "https://asurascans.com/novels/a").cover == "https://asurascans.com/cover.jpg", "Asura relative artwork");
        check(parse("beast", "chapters", "<h1>B</h1><meta name='twitter:image' content='//cdn.example.org/b.png'><div id='chapterList'><a href='/series/b/1'>One</a></div>", "https://beastnovels.com/series/b").cover == "https://cdn.example.org/b.png", "Beast artwork extraction");
        for (const auto *url : {"file:///cover.png", "http://cdn.example.org/a.png", "https://127.0.0.1/a", "https://user@cdn.example.org/a", "https://cdn.example.org/\nheader"})
            check(!allowed_cover_url(url), "Unsafe image URL accepted");
        bool fail_art = false;
        unsigned images = 0;
        Service service(assets, dir, [&](const std::string &url)
                        {
        if(url==image_url){++images;if(fail_art)throw std::runtime_error("Image unavailable");return png;}
        return html; });
        Request request;
        request.source = "novgo";
        request.url = "https://novgo.net/art.html";
        request.action = Action::Chapters;
        check(service.start(request), "Start artwork metadata load");
        auto result = finish(service);
        check(result.error.empty() && images == 1 && result.novel.cover == image_url, "Artwork download failed");
        Publication publication;
        std::string error, bytes;
        check(open_publication(result.manifest, publication, error) && publication.cover_path == cover_path(result.manifest), "Library metadata lost the cached cover");
        check(load_cover(result.manifest, bytes, error) && bytes == png, "Offline artwork cache bytes changed");
        fail_art = true;
        check(service.start(request), "Retry optional artwork");
        result = finish(service);
        check(result.error.empty() && load_cover(result.manifest, bytes, error) && bytes == png, "Failed artwork refresh broke the novel or its saved cover");
        request.url = "https://novgo.net/no-cover.html";
        check(service.start(request), "Start novel with unavailable artwork");
        result = finish(service);
        check(result.error.empty() && open_publication(result.manifest, publication, error) && publication.cover_path.empty(), "Unavailable artwork must preserve readable novel metadata");
    }
    void adapter_limits()
    {
        const auto dir = scratch();
        mkdir((dir + "/sources").c_str(), 0777);
        for (const auto *name : {"common", "json"})
            check(atomic_write(dir + "/sources/" + name + ".lua", read_file(assets + "/sources/" + name + ".lua", 128 * 1024)), "Prepare adapter fixture");
        std::atomic<bool> cancel{false};
        const Fetch fetch = [](const std::string &)
        { return std::string(); };
        check(atomic_write(dir + "/sources/novgo.lua", "assert(not os and not io and not package and not debug and not load and not dofile); return function() return {} end"), "Prepare sandbox fixture");
        run_adapter(dir, "novgo", "browse", "", "", fetch, cancel);
        for (const auto *script : {"return function() while true do end end", "return function() return {text=string.rep('x',32*1024*1024)} end"})
        {
            check(atomic_write(dir + "/sources/novgo.lua", script), "Prepare adapter limit fixture");
            bool failed = false;
            try
            {
                run_adapter(dir, "novgo", "browse", "", "", fetch, cancel);
            }
            catch (...)
            {
                failed = true;
            }
            check(failed, "Runaway and oversized adapters must fail safely");
        }
    }
    void worker()
    {
        const auto dir = scratch();
        Novel n{"novgo", "Test", "", "https://novgo.net/book.html", "", {{"One", "https://novgo.net/book/one.html", false}, {"Two", "https://novgo.net/book/two.html", false}, {"Locked", "https://novgo.net/book/three.html", true}}};
        std::atomic<unsigned> requests{0};
        bool fail_second = true;
        Service service(assets, dir, [&](const std::string &url)
                        {
        ++requests;
        if(url==n.chapters[1].url && fail_second) throw std::runtime_error("Interrupted transfer");
        return std::string("<div id='chapter-content'><p>Cached chapter text.</p></div>"); });
        Request request;
        request.action = Action::Download;
        request.source = n.source;
        request.novel = n;
        request.all = true;
        check(service.start(request), "Start background download");
        check(!service.start(request), "Reject overlapping jobs");
        auto result = finish(service);
        const auto manifest = novel_path(dir, n);
        check(!result.error.empty() && cached(manifest, n.chapters[0].url) && !cached(manifest, n.chapters[1].url), "Interrupted download preserves completed chapters");
        fail_second = false;
        check(service.start(request), "Retry download");
        result = finish(service);
        check(result.error.empty() && requests == 3 && cached(manifest, n.chapters[1].url) && !cached(manifest, n.chapters[2].url), "Retry skips saved chapters and excludes locked chapters");
        Publication p;
        Book b;
        std::string error;
        check(open_publication(manifest, p, error) && load_chapter(p, 1, b, error) && b.text == "Cached chapter text.", "Download opens through existing offline reader");
        request.action = Action::Read;
        request.all = false;
        request.chapter = 1;
        check(service.start(request), "Start cached read");
        result = finish(service);
        check(result.error.empty() && requests == 3, "Offline read makes no HTTP request");
        request.action = Action::Download;
        request.all = true;
        check(service.start(request), "Start cancelable download");
        service.cancel();
        result = finish(service);
        check(!result.error.empty() && cached(manifest, n.chapters[0].url), "Cancellation retains completed chapters");
        request.action = Action::ClearCache;
        request.manifest = manifest;
        check(service.start(request) && finish(service).error.empty() && open_publication(manifest, p, error) &&
                  !cached(manifest, n.chapters[0].url) && !cached(manifest, n.chapters[1].url),
              "Clear cache removed the index or left chapters behind");
        request.action = Action::Download;
        request.all = false;
        request.chapter = 1;
        request.count = 2;
        check(service.start(request) && finish(service).error.empty() && requests == 4 && !cached(manifest, n.chapters[0].url) &&
                  cached(manifest, n.chapters[1].url) && !cached(manifest, n.chapters[2].url),
              "Range download fetched outside its range or failed on a locked chapter");
    }
    void external_sources_and_batch_check()
    {
        const auto dir = scratch();
        const auto user_src = dir + "/user_sources";
        mkdir(user_src.c_str(), 0777);

        // 1. Valid custom external .lua source with extra API host
        const std::string custom_lua =
            "return {\n"
            "  name = 'Custom Hub',\n"
            "  home = 'https://custom.example.org/',\n"
            "  hosts = { 'https://api.custom.example.org/v1/' },\n"
            "  run = function(op, url, query)\n"
            "    if op == 'browse' then\n"
            "      local raw = get('https://api.custom.example.org/v1/list')\n"
            "      return { items = { { title = 'Custom Book', url = 'https://custom.example.org/book/1' } } }\n"
            "    elseif op == 'chapters' then\n"
            "      local html = get(url)\n"
            "      return { title = 'Custom Book', author = 'Tester', items = common.links(html, 'https://custom.example.org', '^https://custom%.example%.org/ch/%d+$', true) }\n"
            "    end\n"
            "    return { text = 'Hello from custom source!' }\n"
            "  end\n"
            "}\n";
        check(atomic_write(user_src + "/custom_hub.lua", custom_lua), "Write custom source");

        // 2. Invalid external scripts (insecure HTTP home, bad filename, syntax error)
        check(atomic_write(user_src + "/insecure.lua", "return { name='Bad', home='http://insecure.example.org', run=function() return {} end }"), "Write insecure source");
        check(atomic_write(user_src + "/BadUpper.lua", "return { name='Bad', home='https://ok.example.org', run=function() return {} end }"), "Write bad-id source");
        check(atomic_write(user_src + "/broken.lua", "return { name='Broken'"), "Write syntax-error source");

        // 3. Built-in override (novgo.lua)
        const std::string override_lua =
            "return {\n"
            "  name = 'Novgo Custom',\n"
            "  home = 'https://novgo.net',\n"
            "  run = function(op, url, query)\n"
            "    local html = get(url)\n"
            "    return { title = 'Overridden Novgo', items = common.links(html, 'https://novgo.net', '^https://novgo%.net/book/%d+%.html$', true) }\n"
            "  end\n"
            "}\n";
        check(atomic_write(user_src + "/novgo.lua", override_lua), "Write override source");

        std::vector<SourceIssue> issues;
        load_user_sources(assets, user_src, &issues);
        check(issues.size() == 3, "Expected exactly 3 invalid external source issues");
        check(has_source("custom_hub"), "Custom source not registered");
        Source custom_info, novgo_info;
        check(find_source("custom_hub", custom_info) && custom_info.external && !custom_info.overrides_builtin && custom_info.home == "https://custom.example.org", "Custom source metadata mismatch");
        check(find_source("novgo", novgo_info) && novgo_info.external && novgo_info.overrides_builtin && novgo_info.name == "Novgo Custom", "Built-in override metadata mismatch");
        check(allowed_url("custom_hub", "https://custom.example.org/book/1"), "Custom home URL rejected");
        check(allowed_url("custom_hub", "https://api.custom.example.org/v1/list"), "Custom extra host URL rejected");
        check(!allowed_url("custom_hub", "https://evil.example.org/book/1"), "Unlisted host accepted for custom source");

        // Run custom external adapter
        std::atomic<bool> cancel{false};
        const auto browse = run_adapter(assets, "custom_hub", "browse", "", "", [](const std::string &) { return std::string("{}"); }, cancel);
        check(browse.items.size() == 1 && browse.items[0].title == "Custom Book", "Custom external adapter browse failed");

        // Save manifests for batch check: 1 custom_hub novel (gains +2 ch), 1 novgo novel (unchanged), 1 failing novel
        const auto books_dir = dir + "/books";
        mkdir(books_dir.c_str(), 0777);
        mkdir((books_dir + "/custom_hub").c_str(), 0777);
        mkdir((books_dir + "/novgo").c_str(), 0777);

        Novel n1{"custom_hub", "Custom Book", "Tester", "https://custom.example.org/book/1", "",
                 {{"Ch 1", "https://custom.example.org/ch/1", false}}};
        Novel n2{"novgo", "Overridden Novgo", "", "https://novgo.net/book.html", "",
                 {{"Ch 1", "https://novgo.net/book/1.html", false}}};
        Novel n3{"novgo", "Failing Book", "", "https://novgo.net/fail.html", "",
                 {{"Ch 1", "https://novgo.net/book/1.html", false}}};
        const auto m1 = novel_path(books_dir, n1);
        const auto m2 = novel_path(books_dir, n2);
        const auto m3 = novel_path(books_dir, n3);
        check(save_novel(m1, n1) && save_novel(m2, n2) && save_novel(m3, n3), "Save batch test manifests");

        Service batch_svc(assets, books_dir, [&](const std::string &url) -> std::string
                          {
            if (url == n1.url)
                return "<a href='/ch/1'>Ch 1</a><a href='/ch/2'>Ch 2</a><a href='/ch/3'>Ch 3</a>";
            if (url == n2.url)
                return "<a href='/book/1.html'>Ch 1</a>";
            throw std::runtime_error("HTTP 503"); });

        Request batch_req;
        batch_req.action = Action::BatchCheckChapters;
        batch_req.manifests = {m1, m2, m3};
        check(batch_svc.start(batch_req), "Start batch check worker");
        const auto batch_res = finish(batch_svc);
        check(batch_res.error.empty() && batch_res.batch_results.size() == 3, "Batch check did not complete all 3 novels");
        check(batch_res.batch_results[0].error.empty() && batch_res.batch_results[0].added_chapters == 2 && batch_res.batch_results[0].total_chapters == 3, "Novel 1 did not detect +2 new chapters");
        check(batch_res.batch_results[1].error.empty() && batch_res.batch_results[1].added_chapters == 0, "Novel 2 falsely reported new chapters");
        check(!batch_res.batch_results[2].error.empty(), "Novel 3 failure was not isolated and reported");

        // Verify NEW_CHAPTERS and LAST_CHECKED persisted and clear_new_chapters works
        Novel loaded1;
        std::string err;
        check(load_novel(m1, loaded1, err) && loaded1.new_chapters == 2 && loaded1.last_checked > 0 && loaded1.chapters.size() == 3,
              "Manifest did not persist NEW_CHAPTERS / LAST_CHECKED");
        Publication pub1;
        check(open_publication(m1, pub1, err) && pub1.new_chapters == 2, "open_publication did not expose new_chapters");
        check(clear_new_chapters(m1) && load_novel(m1, loaded1, err) && loaded1.new_chapters == 0,
              "clear_new_chapters did not reset badge count");

        // Reset user sources (simulating uninstalling custom_hub.lua): offline manifest remains readable!
        reset_user_sources();
        check(!has_source("custom_hub"), "reset_user_sources did not clear custom source");
        check(load_novel(m1, loaded1, err) && loaded1.title == "Custom Book",
              "Uninstalled external source novel must remain readable offline");
    }
}
int main(int argc, char **argv)
{
    try
    {
        if (argc == 5 && std::string(argv[1]) == "--sample")
        {
            std::string url;
            for (const auto &s : sources())
                if (s.id == argv[2])
                    url = s.home + "/sample";
            auto r = parse(argv[2], argv[3], read_file(argv[4], max_response_bytes), url);
            unsigned locked = 0;
            for (const auto &i : r.items)
                if (i.locked)
                    ++locked;
            std::cout << "items=" << r.items.size() << " locked=" << locked << " text_bytes=" << r.text.size() << " next=" << r.next << '\n';
            return 0;
        }
        if (argc == 5 && std::string(argv[1]) == "--live-read")
        {
            Service service(assets, scratch());
            Request r;
            r.source = argv[2];
            r.action = Action::Read;
            r.novel = {r.source, "Live test", "", argv[3], "", {{"Chapter", argv[4], false}}};
            check(service.start(r), "Start live read");
            const auto result = finish(service);
            if (!result.error.empty())
                throw std::runtime_error(result.error);
            std::cout << "Verified HTTPS download and cache: " << read_file(chapter_path(result.manifest, argv[4]), max_chapter_bytes).size() << " text bytes\n";
            return 0;
        }
        parsers();
        updates();
        persistence();
        artwork();
        adapter_limits();
        worker();
        external_sources_and_batch_check();
        std::cout << "Online tests passed\n";
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
