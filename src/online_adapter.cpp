#include "online.hpp"
#include "online_html.hpp"
#include "lua_cpp.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <dirent.h>
#include <stdexcept>

namespace reader
{
    namespace online
    {
        namespace
        {
            struct Context
            {
                const Fetch &fetch;
                const std::atomic<bool> &cancel;
                std::string source;
                std::size_t memory = 0, instructions = 0, requests = 0;
                std::size_t memory_limit = 24 * 1024 * 1024;
                std::size_t instruction_limit = 30000000;
            };
            void *allocate(void *ud, void *p, std::size_t old, std::size_t n)
            {
                auto &c = *static_cast<Context *>(ud);
                if (!p)
                    old = 0;
                if (!n)
                {
                    c.memory -= old;
                    std::free(p);
                    return nullptr;
                }
                if (n > c.memory_limit - (c.memory - old))
                    return nullptr;
                auto *result = std::realloc(p, n);
                if (result)
                    c.memory = c.memory - old + n;
                return result;
            }
            Context &context(lua_State *L) { return **static_cast<Context **>(lua_getextraspace(L)); }
            void hook(lua_State *L, lua_Debug *)
            {
                auto &c = context(L);
                c.instructions += 10000;
                if (c.cancel || c.instructions > c.instruction_limit)
                    luaL_error(L, "Canceled or adapter execution limit reached.");
            }
            int fetch(lua_State *L)
            {
                auto &c = context(L);
                bool ok = false;
                {
                    std::string data;
                    try
                    {
                        const auto *url = luaL_checkstring(L, 1);
                        if (c.cancel)
                            throw std::runtime_error("Canceled.");
                        if (!allowed_url(c.source, url) || ++c.requests > 2)
                            throw std::runtime_error("Unsupported adapter request.");
                        data = c.fetch(url);
                        if (data.size() > max_response_bytes)
                            throw std::runtime_error("Response exceeds 4 MiB.");
                        ok = true;
                    }
                    catch (const std::exception &e)
                    {
                        data = e.what();
                    }
                    if (!ok)
                        lua_pushnil(L);
                    lua_pushlstring(L, data.data(), data.size());
                }
                return ok ? 1 : 2;
            }
            int select(lua_State *L)
            {
                const char *h = luaL_checkstring(L, 1), *tag = luaL_optstring(L, 2, ""), *attr = luaL_optstring(L, 3, ""), *val = luaL_optstring(L, 4, "");
                bool ok = false;
                {
                    std::string failure;
                    try
                    {
                        const auto nodes = html_select(h, tag, attr, val);
                        lua_createtable(L, static_cast<int>(nodes.size()), 0);
                        int i = 0;
                        for (const auto &n : nodes)
                        {
                            lua_createtable(L, 0, 3);
                            lua_pushlstring(L, n.html.data(), n.html.size());
                            lua_setfield(L, -2, "html");
                            lua_pushlstring(L, n.text.data(), n.text.size());
                            lua_setfield(L, -2, "text");
                            lua_createtable(L, 0, static_cast<int>(n.attrs.size()));
                            for (const auto &a : n.attrs)
                            {
                                lua_pushlstring(L, a.second.data(), a.second.size());
                                lua_setfield(L, -2, a.first.c_str());
                            }
                            lua_setfield(L, -2, "attrs");
                            lua_rawseti(L, -2, ++i);
                        }
                        ok = true;
                    }
                    catch (const std::exception &e)
                    {
                        failure = e.what();
                    }
                    if (!ok)
                    {
                        lua_pushnil(L);
                        lua_pushlstring(L, failure.data(), failure.size());
                    }
                }
                return ok ? 1 : 2;
            }
            std::string field(lua_State *L, const char *name, std::size_t limit = 4096)
            {
                lua_getfield(L, -1, name);
                std::size_t size = 0;
                const char *value = lua_tolstring(L, -1, &size);
                if (size > limit)
                    throw std::runtime_error("Adapter field exceeds limit.");
                std::string result = value ? std::string(value, size) : "";
                lua_pop(L, 1);
                if (!valid_utf8(result) || result.find('\0') != std::string::npos)
                    throw std::runtime_error("Adapter returned invalid UTF-8.");
                return result;
            }
            void execute(lua_State *L, const std::string &script, const std::string &name)
            {
                if (luaL_loadbufferx(L, script.data(), script.size(), name.c_str(), "t") || lua_pcall(L, 0, 1, 0))
                {
                    const auto *e = lua_tostring(L, -1);
                    throw std::runtime_error(e ? e : "Lua adapter failed.");
                }
            }
            bool valid_source_name(const std::string &name)
            {
                if (name.empty() || name.size() > 64 || !valid_utf8(name))
                    return false;
                for (unsigned char ch : name)
                    if (ch < 0x20 || ch == 0x7f)
                        return false;
                return true;
            }
            Source probe_user_source(const std::string &assets, const std::string &id, const std::string &script_path)
            {
                const Fetch unused;
                const std::atomic<bool> cancel{false};
                Context c{unused, cancel, id, 0, 0, 0, 512 * 1024, 200000};
                std::unique_ptr<lua_State, decltype(&lua_close)> state(lua_newstate(allocate, &c), lua_close);
                if (!state)
                    throw std::runtime_error("Not enough memory to inspect source.");
                auto *L = state.get();
                *static_cast<Context **>(lua_getextraspace(L)) = &c;
                const struct
                {
                    const char *name;
                    lua_CFunction fn;
                } libraries[] = {{"_G", luaopen_base}, {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string}, {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8}};
                for (const auto &lib : libraries)
                {
                    luaL_requiref(L, lib.name, lib.fn, 1);
                    lua_pop(L, 1);
                }
                for (const auto *name : {"dofile", "loadfile", "load", "collectgarbage"})
                {
                    lua_pushnil(L);
                    lua_setglobal(L, name);
                }
                lua_sethook(L, hook, LUA_MASKCOUNT, 10000);
                // Provide json and common helpers during metadata probe (no network access).
                execute(L, read_file(assets + "/sources/json.lua", 128 * 1024), "json");
                lua_setglobal(L, "json");
                execute(L, read_file(assets + "/sources/common.lua", 128 * 1024), "common");
                lua_setglobal(L, "common");
                execute(L, read_file(script_path, 128 * 1024), id);
                if (!lua_istable(L, -1))
                    throw std::runtime_error("External source must return a table { name, home, run }.");
                Source src;
                src.id = id;
                src.name = field(L, "name", 64);
                src.home = field(L, "home", 2048);
                src.script_path = script_path;
                src.external = true;
                if (!valid_source_name(src.name))
                    throw std::runtime_error("Invalid or missing source 'name'.");
                if (!allowed_source_home(src.home))
                    throw std::runtime_error("Source 'home' must be a valid public HTTPS URL.");
                lua_getfield(L, -1, "hosts");
                if (!lua_isnil(L, -1))
                {
                    if (!lua_istable(L, -1))
                        throw std::runtime_error("Source 'hosts' must be a list of HTTPS URLs.");
                    const std::size_t count = lua_rawlen(L, -1);
                    if (count > 8)
                        throw std::runtime_error("Source 'hosts' exceeds maximum of 8 entries.");
                    for (std::size_t i = 1; i <= count; ++i)
                    {
                        lua_rawgeti(L, -1, static_cast<lua_Integer>(i));
                        std::size_t len = 0;
                        const char *val = lua_tolstring(L, -1, &len);
                        const std::string host = val ? std::string(val, len) : "";
                        lua_pop(L, 1);
                        if (!allowed_source_home(host))
                            throw std::runtime_error("Invalid HTTPS URL in source 'hosts'.");
                        src.extra_hosts.push_back(host);
                    }
                }
                lua_pop(L, 1);
                lua_getfield(L, -1, "run");
                const bool has_run = lua_isfunction(L, -1);
                lua_pop(L, 1);
                if (!has_run)
                    throw std::runtime_error("External source must provide a 'run' function.");
                return src;
            }
        }
        void load_user_sources(const std::string &assets, const std::string &user_sources_dir,
                               std::vector<SourceIssue> *issues)
        {
            if (issues)
                issues->clear();
            const auto close_dir = [](DIR *d)
            { closedir(d); };
            std::unique_ptr<DIR, decltype(close_dir)> dir(opendir(user_sources_dir.c_str()), close_dir);
            if (!dir)
            {
                reset_user_sources();
                return;
            }
            std::vector<std::string> files;
            while (const auto *entry = readdir(dir.get()))
            {
                const std::string name = entry->d_name;
                if (name.empty() || name[0] == '.' || name.size() <= 4)
                    continue;
                if (name.compare(name.size() - 4, 4, ".lua") != 0)
                    continue;
                if (name == "common.lua" || name == "json.lua")
                    continue;
                files.push_back(name);
                if (files.size() >= 64)
                    break;
            }
            std::sort(files.begin(), files.end());
            std::vector<Source> loaded;
            for (const auto &file : files)
            {
                const std::string id = file.substr(0, file.size() - 4);
                if (!valid_source_id(id))
                {
                    if (issues)
                        issues->push_back({file, "Filename must use lowercase letters, digits, '-' or '_' (max 32 chars)."});
                    continue;
                }
                try
                {
                    loaded.push_back(probe_user_source(assets, id, user_sources_dir + "/" + file));
                }
                catch (const std::exception &e)
                {
                    if (issues)
                        issues->push_back({file, e.what()});
                }
            }
            set_user_sources(std::move(loaded));
        }
        Result release_info(const std::string &assets, const std::string &json, const std::string &current, const std::atomic<bool> &cancel)
        {
            if (json.size() > max_response_bytes)
                throw std::runtime_error("Release response exceeds 4 MiB.");
            const Fetch unused;
            Context c{unused, cancel, ""};
            std::unique_ptr<lua_State, decltype(&lua_close)> state(lua_newstate(allocate, &c), lua_close);
            if (!state)
                throw std::runtime_error("Not enough memory to check updates.");
            auto *L = state.get();
            *static_cast<Context **>(lua_getextraspace(L)) = &c;
            const struct
            {
                const char *name;
                lua_CFunction fn;
            } libs[] = {{"_G", luaopen_base}, {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string}, {LUA_UTF8LIBNAME, luaopen_utf8}};
            for (const auto &lib : libs)
            {
                luaL_requiref(L, lib.name, lib.fn, 1);
                lua_pop(L, 1);
            }
            lua_sethook(L, hook, LUA_MASKCOUNT, 10000);
            execute(L, read_file(assets + "/sources/json.lua", 128 * 1024), "json");
            lua_pushlstring(L, json.data(), json.size());
            if (lua_pcall(L, 1, 1, 0) || !lua_istable(L, -1))
                throw std::runtime_error("Invalid release response. Try again later.");
            for (const auto *flag : {"draft", "prerelease"})
            {
                lua_getfield(L, -1, flag);
                const bool stable = lua_isboolean(L, -1) && !lua_toboolean(L, -1);
                lua_pop(L, 1);
                if (!stable)
                    throw std::runtime_error("No stable published release was returned.");
            }
            Result result;
            result.title = field(L, "tag_name", 64);
            const auto version = [](const std::string &tag)
            {
                std::array<unsigned, 3> parts{};
                std::size_t at = (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) ? 1 : 0;
                for (unsigned i = 0; i < 3; ++i)
                {
                    const auto begin = at;
                    while (at < tag.size() && tag[at] >= '0' && tag[at] <= '9')
                    {
                        if (at - begin >= 6)
                            throw std::runtime_error("Unsupported release version.");
                        parts[i] = parts[i] * 10 + tag[at++] - '0';
                    }
                    if (at == begin)
                        throw std::runtime_error("Unsupported release version.");
                    if (at == tag.size() && i >= 1)
                        return parts; // Accept v0.7 as well as v0.7.0.
                    if (i == 2 || at == tag.size() || tag[at++] != '.')
                        throw std::runtime_error("Unsupported release version.");
                }
                return parts;
            };
            const auto latest = version(result.title), installed = version(current);
            result.update_available = latest > installed;
            if (result.update_available)
            {
                lua_getfield(L, -1, "assets");
                if (lua_istable(L, -1))
                {
                    const auto count = std::min<std::size_t>(lua_rawlen(L, -1), 64);
                    for (std::size_t i = 1; i <= count; ++i)
                    {
                        lua_rawgeti(L, -1, i);
                        if (lua_istable(L, -1))
                        {
                            const std::string name = field(L, "name", 128);
                            const std::string dl_url = field(L, "browser_download_url", 2048);
                            lua_getfield(L, -1, "size");
                            const double raw_size = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0.0;
                            lua_pop(L, 1);
                            const std::uint64_t size = raw_size > 0 && raw_size <= static_cast<double>(max_vpk_bytes)
                                                           ? static_cast<std::uint64_t>(raw_size)
                                                           : 0;
                            const bool is_vpk = name.size() > 4 &&
                                                (name.compare(name.size() - 4, 4, ".vpk") == 0 ||
                                                 name.compare(name.size() - 4, 4, ".VPK") == 0);
                            if (is_vpk && allowed_release_asset_url(dl_url, false))
                            {
                                const bool exact = name == "NovelReader.vpk";
                                if (result.asset_url.empty() || exact)
                                {
                                    result.asset_name = name;
                                    result.asset_url = dl_url;
                                    result.asset_size = size;
                                }
                                if (exact)
                                {
                                    lua_pop(L, 1);
                                    break;
                                }
                            }
                        }
                        lua_pop(L, 1);
                    }
                }
                lua_pop(L, 1);
            }
            result.text = result.update_available
                              ? "Update available: " + result.title + ". Installed: v" + current +
                                    ". Download NovelReader.vpk from github.com/basitalitech/NovelReader/releases and install with VitaShell."
                              : "You are up to date. Installed: v" + current + ". Latest published release: " + result.title + ".";
            return result;
        }
        Result run_adapter(const std::string &assets, const std::string &source, const std::string &operation, const std::string &url, const std::string &query, const Fetch &fetcher, const std::atomic<bool> &cancel)
        {
            Source src;
            if (!find_source(source, src) || query.size() > 256 || (!url.empty() && !allowed_url(source, url)))
                throw std::runtime_error("Unsupported source request.");
            Context c{fetcher, cancel, source};
            std::unique_ptr<lua_State, decltype(&lua_close)> state(lua_newstate(allocate, &c), lua_close);
            if (!state)
                throw std::runtime_error("Not enough memory for source adapter.");
            auto *L = state.get();
            *static_cast<Context **>(lua_getextraspace(L)) = &c;
            const struct
            {
                const char *name;
                lua_CFunction fn;
            } libraries[] = {{"_G", luaopen_base}, {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string}, {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8}};
            for (const auto &lib : libraries)
            {
                luaL_requiref(L, lib.name, lib.fn, 1);
                lua_pop(L, 1);
            }
            for (const auto *name : {"dofile", "loadfile", "load", "collectgarbage"})
            {
                lua_pushnil(L);
                lua_setglobal(L, name);
            }
            lua_pushcfunction(L, fetch);
            lua_setglobal(L, "_fetch");
            lua_pushcfunction(L, select);
            lua_setglobal(L, "_select");
            lua_sethook(L, hook, LUA_MASKCOUNT, 10000);
            execute(L, "function get(url) local x,e=_fetch(url); assert(x,e); return x end\nfunction select_html(...) local x,e=_select(...); assert(x,e); return x end\nreturn true", "helpers");
            lua_pop(L, 1);
            execute(L, read_file(assets + "/sources/json.lua", 128 * 1024), "json");
            lua_setglobal(L, "json");
            execute(L, read_file(assets + "/sources/common.lua", 128 * 1024), "common");
            lua_setglobal(L, "common");
            const std::string script_path = (src.external && !src.script_path.empty()) ? src.script_path : (assets + "/sources/" + source + ".lua");
            execute(L, read_file(script_path, 128 * 1024), source);
            if (lua_istable(L, -1))
            {
                lua_getfield(L, -1, "run");
                lua_remove(L, -2);
            }
            if (!lua_isfunction(L, -1))
                throw std::runtime_error("Source adapter did not return a callable handler.");
            lua_pushstring(L, operation.c_str());
            lua_pushstring(L, url.c_str());
            lua_pushstring(L, query.c_str());
            if (lua_pcall(L, 3, 1, 0))
            {
                const auto *e = lua_tostring(L, -1);
                throw std::runtime_error(e ? e : "Source adapter failed.");
            }
            if (!lua_istable(L, -1))
                throw std::runtime_error("Source returned no result.");
            Result r;
            r.title = field(L, "title");
            r.author = field(L, "author");
            r.description = field(L, "description", 16384);
            r.next = field(L, "next", 2048);
            r.text = field(L, "text", max_chapter_bytes);
            r.cover = field(L, "cover", 2048);
            if (!r.cover.empty() && !allowed_cover_url(r.cover))
                r.cover.clear();
            if (!r.next.empty() && !allowed_url(source, r.next))
                throw std::runtime_error("Invalid next-page URL.");
            lua_getfield(L, -1, "items");
            if (lua_istable(L, -1))
            {
                auto count = lua_rawlen(L, -1);
                if (count > 20000)
                    throw std::runtime_error("Source has too many entries.");
                for (std::size_t i = 1; i <= count; ++i)
                {
                    lua_rawgeti(L, -1, i);
                    if (!lua_istable(L, -1))
                        throw std::runtime_error("Invalid source entry.");
                    Entry e;
                    e.title = field(L, "title");
                    e.url = field(L, "url", 2048);
                    lua_getfield(L, -1, "locked");
                    e.locked = lua_toboolean(L, -1);
                    lua_pop(L, 1);
                    if (!allowed_url(source, e.url))
                        throw std::runtime_error("Invalid entry URL.");
                    r.items.push_back(std::move(e));
                    lua_pop(L, 1);
                }
            }
            return r;
        }
    }
}