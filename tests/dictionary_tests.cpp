#include "dictionary.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include <zlib.h>

using namespace reader::dictionary;

namespace
{
    void check(bool cond, const char *msg)
    {
        if (!cond)
            throw std::runtime_error(msg);
    }

    void write_be32(std::string &out, std::uint32_t v)
    {
        out.push_back(static_cast<char>((v >> 24) & 0xff));
        out.push_back(static_cast<char>((v >> 16) & 0xff));
        out.push_back(static_cast<char>((v >> 8) & 0xff));
        out.push_back(static_cast<char>(v & 0xff));
    }

    void write_le16(std::string &out, std::uint16_t v)
    {
        out.push_back(static_cast<char>(v & 0xff));
        out.push_back(static_cast<char>((v >> 8) & 0xff));
    }

    void write_le32(std::string &out, std::uint32_t v)
    {
        out.push_back(static_cast<char>(v & 0xff));
        out.push_back(static_cast<char>((v >> 8) & 0xff));
        out.push_back(static_cast<char>((v >> 16) & 0xff));
        out.push_back(static_cast<char>((v >> 24) & 0xff));
    }

    // Build a valid RFC 1952 dictzip (.dict.dz) file with FEXTRA RA random-access table.
    std::string make_dictzip(const std::string &payload, std::uint16_t chlen = 32)
    {
        std::vector<std::string> comp_chunks;
        for (std::size_t off = 0; off < payload.size(); off += chlen)
        {
            const std::size_t len = std::min<std::size_t>(chlen, payload.size() - off);
            z_stream zs{};
            check(deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK, "deflateInit2");
            std::string comp(len + 64, '\0');
            zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(payload.data() + off));
            zs.avail_in = static_cast<uInt>(len);
            zs.next_out = reinterpret_cast<Bytef *>(&comp[0]);
            zs.avail_out = static_cast<uInt>(comp.size());
            const int rc = deflate(&zs, Z_FULL_FLUSH);
            check(rc == Z_OK, "deflate chunk");
            comp.resize(comp.size() - zs.avail_out);
            deflateEnd(&zs);
            comp_chunks.push_back(std::move(comp));
        }

        std::string extra;
        extra.push_back('R');
        extra.push_back('A');
        const std::uint16_t slen = static_cast<std::uint16_t>(6 + comp_chunks.size() * 2);
        write_le16(extra, slen);
        write_le16(extra, 1); // RA version 1
        write_le16(extra, chlen);
        write_le16(extra, static_cast<std::uint16_t>(comp_chunks.size()));
        for (const auto &c : comp_chunks)
            write_le16(extra, static_cast<std::uint16_t>(c.size()));

        std::string dz;
        dz.push_back(static_cast<char>(0x1f));
        dz.push_back(static_cast<char>(0x8b));
        dz.push_back(8);    // deflate
        dz.push_back(0x04); // FEXTRA
        write_le32(dz, 0);  // mtime
        dz.push_back(0);    // xfl
        dz.push_back(3);    // os
        write_le16(dz, static_cast<std::uint16_t>(extra.size()));
        dz += extra;
        for (const auto &c : comp_chunks)
            dz += c;
        // Minimal trailer
        write_le32(dz, static_cast<std::uint32_t>(crc32(0L, reinterpret_cast<const Bytef *>(payload.data()), static_cast<uInt>(payload.size()))));
        write_le32(dz, static_cast<std::uint32_t>(payload.size()));
        return dz;
    }

    void write_file(const std::string &path, const std::string &data)
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        check(static_cast<bool>(out), "write fixture file");
    }
} // namespace

int main()
{
    try
    {
        // 1. Word boundary extraction & normalization
        {
            const std::string sample = "\"Ephemeral,\" she whispered — well-known's caf\xc3\xa9.";
            const auto wb = word_bounds_at(sample, 3);
            check(sample.substr(wb.first, wb.second - wb.first) == "Ephemeral", "word_bounds_at failed");
            check(normalize_word("\"Ephemeral,\"") == "ephemeral", "normalize_word punctuation failed");
            check(normalize_word("12345").empty(), "numeric token must normalize to empty");
            const auto cands = lookup_candidates("studied");
            check(!cands.empty() && cands.front() == "studied", "exact candidate missing");
            bool has_study = false;
            for (const auto &c : cands)
                if (c == "study")
                    has_study = true;
            check(has_study, "inflection fallback 'studied' -> 'study' missing");
            const auto run_cands = lookup_candidates("running");
            bool has_run = false;
            for (const auto &c : run_cands)
                if (c == "run")
                    has_run = true;
            check(has_run, "doubled consonant fallback 'running' -> 'run' missing");
        }

        // 2. Online API URL & allowlist security
        {
            const std::string url = api_url("ephemeral", "en");
            check(url == "https://api.dictionaryapi.dev/api/v2/entries/en/ephemeral", "api_url mismatch");
            check(allowed_api_url(url), "valid api_url rejected");
            check(!allowed_api_url("http://api.dictionaryapi.dev/api/v2/entries/en/test"), "HTTP must be rejected");
            check(!allowed_api_url("https://evil.example/api/v2/entries/en/test"), "wrong host must be rejected");
            check(!allowed_api_url("https://api.dictionaryapi.dev/api/v2/entries/en/../secret"), "traversal must be rejected");
        }

        // 3. Free Dictionary API JSON parsing (with IPA \uXXXX escapes)
        {
            const std::string json =
                "[{\"word\":\"ephemeral\",\"phonetic\":\"/\\u026a\\u02c8f\\u025bm.\\u0259.r\\u0259l/\","
                "\"meanings\":[{\"partOfSpeech\":\"adjective\",\"definitions\":["
                "{\"definition\":\"Lasting for a very short time.\",\"example\":\"Fashions are ephemeral.\"}]}]}]";
            Entry entry;
            std::string err;
            check(parse_free_dictionary_json(json, entry, err), err.c_str());
            check(entry.word == "ephemeral", "JSON word mismatch");
            check(entry.phonetic.find("f") != std::string::npos && entry.phonetic.size() > 8, "IPA unicode decode failed");
            check(entry.senses.size() == 1 && entry.senses[0].part_of_speech == "adjective", "JSON meaning mismatch");
            check(entry.senses[0].example == "Fashions are ephemeral.", "JSON example mismatch");

            Entry not_found;
            check(!parse_free_dictionary_json("{\"title\":\"No Definitions Found\"}", not_found, err), "404 JSON should fail");
            check(err == "No Definitions Found", "404 JSON title mismatch");
        }

        // 4. Offline StarDict (.ifo + .idx + .dict.dz) + Cache round-trip
        {
            char tmpl[] = "/tmp/nr_dict_test_XXXXXX";
            char *dir_c = mkdtemp(tmpl);
            check(dir_c != nullptr, "mkdtemp failed");
            const std::string dir(dir_c);

            // Build sorted StarDict entries: "apple", "ephemeral", "zenith"
            const std::string b1 = "<b>A round fruit.</b><br>Often red or green.";
            const std::string b2 = "Lasting for a very short time.\nTransitory.";
            const std::string b3 = "The highest point reached in the heavens.";
            const std::string dict_payload = b1 + b2 + b3;

            std::string idx;
            idx += std::string("apple", 6);
            write_be32(idx, 0);
            write_be32(idx, static_cast<std::uint32_t>(b1.size()));
            idx += std::string("ephemeral", 10);
            write_be32(idx, static_cast<std::uint32_t>(b1.size()));
            write_be32(idx, static_cast<std::uint32_t>(b2.size()));
            idx += std::string("zenith", 7);
            write_be32(idx, static_cast<std::uint32_t>(b1.size() + b2.size()));
            write_be32(idx, static_cast<std::uint32_t>(b3.size()));

            const std::string ifo =
                "StarDict's dict ifo file\n"
                "version=2.4.2\n"
                "bookname=TestDict\n"
                "wordcount=3\n"
                "idxfilesize=" + std::to_string(idx.size()) + "\n"
                "sametypesequence=h\n";

            write_file(dir + "/test.ifo", ifo);
            write_file(dir + "/test.idx", idx);
            write_file(dir + "/test.dict.dz", make_dictzip(dict_payload, 24));

            Store store(dir);
            store.rescan();
            check(store.dictionaries().size() == 1 && store.dictionaries()[0].name == "TestDict", "StarDict scan failed");
            check(store.dictionaries()[0].dictzip, "dictzip flag not set");

            Entry hit;
            check(store.lookup_offline("Ephemeral", hit), "StarDict dictzip lookup failed");
            check(hit.from_offline && hit.source == "TestDict" && hit.senses.size() == 2, "StarDict parsed senses mismatch");
            check(store.lookup_offline("apples", hit), "StarDict inflection lookup ('apples' -> 'apple') failed");
            check(hit.senses.size() >= 1 && hit.senses[0].definition == "A round fruit.", "HTML stripping failed");

            // Cache round-trip
            Entry online_entry;
            online_entry.word = "serendipity";
            online_entry.phonetic = "/sɛrənˈdɪpɪti/";
            online_entry.source = "Free Dictionary";
            online_entry.senses.push_back({"noun", "The occurrence of events by chance in a happy way.", "A fortunate stroke of serendipity."});
            check(store.save_cache(online_entry), "save_cache failed");

            Store reloaded(dir);
            Entry cached;
            check(reloaded.lookup_cache("serendipity", cached), "lookup_cache after reload failed");
            check(cached.from_cache && cached.senses.size() == 1 && cached.phonetic == online_entry.phonetic, "cached entry mismatch");

            std::remove((dir + "/test.ifo").c_str());
            std::remove((dir + "/test.idx").c_str());
            std::remove((dir + "/test.dict.dz").c_str());
            std::remove((dir + "/cache.txt").c_str());
            rmdir(dir.c_str());
        }

        std::cout << "dictionary_tests: all checks passed\n";
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << "dictionary_tests FAILED: " << e.what() << "\n";
        return 1;
    }
}
