#include "dictionary.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <zlib.h>

namespace reader
{
    namespace dictionary
    {
        namespace
        {
            bool is_continuation(char c) { return (static_cast<unsigned char>(c) & 0xc0) == 0x80; }

            unsigned decode_utf8(const std::string &s, std::size_t pos, std::size_t &next)
            {
                if (pos >= s.size())
                {
                    next = s.size();
                    return 0;
                }
                const unsigned char b0 = static_cast<unsigned char>(s[pos]);
                if (b0 < 0x80)
                {
                    next = pos + 1;
                    return b0;
                }
                if ((b0 & 0xe0) == 0xc0 && pos + 1 < s.size())
                {
                    next = pos + 2;
                    return ((b0 & 0x1fu) << 6) | (static_cast<unsigned char>(s[pos + 1]) & 0x3fu);
                }
                if ((b0 & 0xf0) == 0xe0 && pos + 2 < s.size())
                {
                    next = pos + 3;
                    return ((b0 & 0x0fu) << 12) |
                           ((static_cast<unsigned char>(s[pos + 1]) & 0x3fu) << 6) |
                           (static_cast<unsigned char>(s[pos + 2]) & 0x3fu);
                }
                if ((b0 & 0xf8) == 0xf0 && pos + 3 < s.size())
                {
                    next = pos + 4;
                    return ((b0 & 0x07u) << 18) |
                           ((static_cast<unsigned char>(s[pos + 1]) & 0x3fu) << 12) |
                           ((static_cast<unsigned char>(s[pos + 2]) & 0x3fu) << 6) |
                           (static_cast<unsigned char>(s[pos + 3]) & 0x3fu);
                }
                next = pos + 1;
                return b0;
            }

            void append_utf8(std::string &out, unsigned cp)
            {
                if (cp < 0x80)
                    out.push_back(static_cast<char>(cp));
                else if (cp < 0x800)
                {
                    out.push_back(static_cast<char>(0xc0u | (cp >> 6)));
                    out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
                }
                else if (cp < 0x10000)
                {
                    out.push_back(static_cast<char>(0xe0u | (cp >> 12)));
                    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3fu)));
                    out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
                }
                else if (cp <= 0x10ffff)
                {
                    out.push_back(static_cast<char>(0xf0u | (cp >> 18)));
                    out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3fu)));
                    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3fu)));
                    out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
                }
            }

            bool is_word_letter(unsigned cp)
            {
                if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z'))
                    return true;
                // Latin-1 Supplement & Extended-A/B letters
                if ((cp >= 0x00c0 && cp <= 0x024f && cp != 0x00d7 && cp != 0x00f7))
                    return true;
                // Greek, Cyrillic, CJK Unified Ideographs, Hiragana, Katakana, Hangul
                if ((cp >= 0x0370 && cp <= 0x052f) ||
                    (cp >= 0x3040 && cp <= 0x30ff) ||
                    (cp >= 0x4e00 && cp <= 0x9fff) ||
                    (cp >= 0xac00 && cp <= 0xd7af))
                    return true;
                return false;
            }

            bool is_word_inner_joiner(unsigned cp)
            {
                return cp == '\'' || cp == '-' || cp == 0x2019; // ' - ’
            }

            std::size_t prev_utf8(const std::string &s, std::size_t pos)
            {
                if (pos == 0)
                    return 0;
                --pos;
                while (pos > 0 && is_continuation(s[pos]))
                    --pos;
                return pos;
            }

            std::string trim_spaces(const std::string &s)
            {
                std::size_t a = 0, b = s.size();
                while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
                    ++a;
                while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n'))
                    --b;
                return s.substr(a, b - a);
            }

            std::string strip_markup(const std::string &raw)
            {
                std::string out;
                out.reserve(raw.size());
                bool in_tag = false;
                for (std::size_t i = 0; i < raw.size(); ++i)
                {
                    const char c = raw[i];
                    if (c == '<')
                    {
                        // Preserve newline on <br>, </p>, </div>, </li>
                        if (i + 3 < raw.size() &&
                            (raw.compare(i, 3, "<br") == 0 || raw.compare(i, 4, "</p>") == 0 ||
                             raw.compare(i, 5, "</div") == 0 || raw.compare(i, 4, "</li") == 0))
                        {
                            if (!out.empty() && out.back() != '\n')
                                out.push_back('\n');
                        }
                        in_tag = true;
                        continue;
                    }
                    if (c == '>')
                    {
                        in_tag = false;
                        continue;
                    }
                    if (in_tag)
                        continue;
                    if (c == '&')
                    {
                        if (raw.compare(i, 4, "&lt;") == 0) { out.push_back('<'); i += 3; continue; }
                        if (raw.compare(i, 4, "&gt;") == 0) { out.push_back('>'); i += 3; continue; }
                        if (raw.compare(i, 5, "&amp;") == 0) { out.push_back('&'); i += 4; continue; }
                        if (raw.compare(i, 6, "&quot;") == 0) { out.push_back('"'); i += 5; continue; }
                        if (raw.compare(i, 6, "&apos;") == 0) { out.push_back('\''); i += 5; continue; }
                        if (raw.compare(i, 6, "&nbsp;") == 0) { out.push_back(' '); i += 5; continue; }
                        if (i + 3 < raw.size() && raw[i + 1] == '#')
                        {
                            const auto semi = raw.find(';', i + 2);
                            if (semi != std::string::npos && semi - i <= 8)
                            {
                                unsigned cp = 0;
                                bool valid = false;
                                if (raw[i + 2] == 'x' || raw[i + 2] == 'X')
                                {
                                    valid = (semi > i + 3);
                                    for (std::size_t k = i + 3; k < semi && valid; ++k)
                                    {
                                        const char ch = raw[k];
                                        if (ch >= '0' && ch <= '9') cp = cp * 16 + static_cast<unsigned>(ch - '0');
                                        else if (ch >= 'a' && ch <= 'f') cp = cp * 16 + static_cast<unsigned>(10 + ch - 'a');
                                        else if (ch >= 'A' && ch <= 'F') cp = cp * 16 + static_cast<unsigned>(10 + ch - 'A');
                                        else valid = false;
                                    }
                                }
                                else
                                {
                                    valid = (semi > i + 2);
                                    for (std::size_t k = i + 2; k < semi && valid; ++k)
                                    {
                                        const char ch = raw[k];
                                        if (ch >= '0' && ch <= '9') cp = cp * 10 + static_cast<unsigned>(ch - '0');
                                        else valid = false;
                                    }
                                }
                                if (valid && cp > 0 && cp <= 0x10ffffu)
                                {
                                    if (cp < 0x80u)
                                        out.push_back(static_cast<char>(cp));
                                    else if (cp < 0x800u)
                                    {
                                        out.push_back(static_cast<char>(0xc0u | (cp >> 6)));
                                        out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
                                    }
                                    else if (cp < 0x10000u)
                                    {
                                        out.push_back(static_cast<char>(0xe0u | (cp >> 12)));
                                        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3fu)));
                                        out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
                                    }
                                    else
                                    {
                                        out.push_back(static_cast<char>(0xf0u | (cp >> 18)));
                                        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3fu)));
                                        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3fu)));
                                        out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
                                    }
                                    i = semi;
                                    continue;
                                }
                            }
                        }
                    }
                    if (c == '\r')
                        continue;
                    out.push_back(c);
                }
                return out;
            }

            // StarDict collation: ASCII case-insensitive primary, exact strcmp tie-break.
            int stardict_strcmp(const char *a, const char *b)
            {
                const unsigned char *p1 = reinterpret_cast<const unsigned char *>(a);
                const unsigned char *p2 = reinterpret_cast<const unsigned char *>(b);
                while (*p1 && *p2)
                {
                    const int c1 = std::tolower(*p1);
                    const int c2 = std::tolower(*p2);
                    if (c1 != c2)
                        return c1 - c2;
                    ++p1;
                    ++p2;
                }
                if (*p1 != *p2)
                    return std::tolower(*p1) - std::tolower(*p2);
                return std::strcmp(a, b);
            }

            int ascii_strcasecmp(const char *a, const char *b)
            {
                const unsigned char *p1 = reinterpret_cast<const unsigned char *>(a);
                const unsigned char *p2 = reinterpret_cast<const unsigned char *>(b);
                while (*p1 && *p2)
                {
                    const int c1 = std::tolower(*p1);
                    const int c2 = std::tolower(*p2);
                    if (c1 != c2)
                        return c1 - c2;
                    ++p1;
                    ++p2;
                }
                return std::tolower(*p1) - std::tolower(*p2);
            }

            std::uint32_t read_be32(const unsigned char *p)
            {
                return (static_cast<std::uint32_t>(p[0]) << 24) |
                       (static_cast<std::uint32_t>(p[1]) << 16) |
                       (static_cast<std::uint32_t>(p[2]) << 8) |
                       static_cast<std::uint32_t>(p[3]);
            }

            std::uint64_t read_be64(const unsigned char *p)
            {
                return (static_cast<std::uint64_t>(read_be32(p)) << 32) | read_be32(p + 4);
            }

            std::uint16_t read_le16(const unsigned char *p)
            {
                return static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8);
            }

            bool file_exists(const std::string &path)
            {
                struct stat st{};
                return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
            }

            void ensure_dirs(const std::string &path)
            {
                for (std::size_t i = 1; i <= path.size(); ++i)
                {
                    if (i == path.size() || path[i] == '/')
                    {
                        const auto part = path.substr(0, i);
                        if (part.empty() || part.back() == ':')
                            continue;
                        mkdir(part.c_str(), 0777);
                    }
                }
            }

            bool read_dictzip_slice(const std::string &path, std::uint64_t offset, std::uint32_t size, std::string &out)
            {
                if (size == 0 || size > max_entry_bytes)
                    return false;
                std::FILE *fp = std::fopen(path.c_str(), "rb");
                if (!fp)
                    return false;
                unsigned char hdr[10]{};
                if (std::fread(hdr, 1, 10, fp) != 10 || hdr[0] != 0x1f || hdr[1] != 0x8b || hdr[2] != 8)
                {
                    std::fclose(fp);
                    return false;
                }
                const unsigned char flg = hdr[3];
                bool has_ra = false;
                std::uint16_t chlen = 0;
                std::vector<std::uint16_t> chunks;
                if (flg & 0x04) // FEXTRA
                {
                    unsigned char xl_buf[2]{};
                    if (std::fread(xl_buf, 1, 2, fp) != 2)
                    {
                        std::fclose(fp);
                        return false;
                    }
                    const std::uint16_t xlen = read_le16(xl_buf);
                    std::vector<unsigned char> extra(xlen);
                    if (xlen > 0 && std::fread(extra.data(), 1, xlen, fp) != xlen)
                    {
                        std::fclose(fp);
                        return false;
                    }
                    std::size_t pos = 0;
                    while (pos + 4 <= extra.size())
                    {
                        const unsigned char si1 = extra[pos];
                        const unsigned char si2 = extra[pos + 1];
                        const std::uint16_t slen = read_le16(&extra[pos + 2]);
                        pos += 4;
                        if (pos + slen > extra.size())
                            break;
                        if (si1 == 'R' && si2 == 'A' && slen >= 6)
                        {
                            const std::uint16_t ver = read_le16(&extra[pos]);
                            if (ver == 1)
                            {
                                chlen = read_le16(&extra[pos + 2]);
                                const std::uint16_t chcnt = read_le16(&extra[pos + 4]);
                                if (chlen > 0 && 6u + static_cast<std::size_t>(chcnt) * 2u <= slen)
                                {
                                    chunks.resize(chcnt);
                                    for (std::uint16_t i = 0; i < chcnt; ++i)
                                        chunks[i] = read_le16(&extra[pos + 6 + i * 2]);
                                    has_ra = true;
                                }
                            }
                        }
                        pos += slen;
                    }
                }
                // Skip FNAME, FCOMMENT, FHCRC
                auto skip_cstr = [&]() -> bool
                {
                    int ch = 0;
                    while ((ch = std::fgetc(fp)) != EOF)
                        if (ch == 0)
                            return true;
                    return false;
                };
                if ((flg & 0x08) && !skip_cstr()) { std::fclose(fp); return false; }
                if ((flg & 0x10) && !skip_cstr()) { std::fclose(fp); return false; }
                if (flg & 0x02)
                {
                    if (std::fseek(fp, 2, SEEK_CUR) != 0) { std::fclose(fp); return false; }
                }
                const long data_start = std::ftell(fp);
                if (data_start < 0)
                {
                    std::fclose(fp);
                    return false;
                }

                if (has_ra && chlen > 0 && !chunks.empty())
                {
                    const std::uint64_t first_chunk = offset / chlen;
                    const std::uint64_t last_chunk = (offset + size - 1) / chlen;
                    if (last_chunk >= chunks.size() || last_chunk - first_chunk > 8)
                    {
                        std::fclose(fp);
                        return false;
                    }
                    std::uint64_t comp_off = static_cast<std::uint64_t>(data_start);
                    for (std::uint64_t i = 0; i < first_chunk; ++i)
                        comp_off += chunks[static_cast<std::size_t>(i)];

                    std::string inflated;
                    inflated.reserve(static_cast<std::size_t>((last_chunk - first_chunk + 1) * chlen));
                    for (std::uint64_t c = first_chunk; c <= last_chunk; ++c)
                    {
                        const std::uint16_t clen = chunks[static_cast<std::size_t>(c)];
                        if (std::fseek(fp, static_cast<long>(comp_off), SEEK_SET) != 0)
                        {
                            std::fclose(fp);
                            return false;
                        }
                        std::vector<unsigned char> comp(clen);
                        if (std::fread(comp.data(), 1, clen, fp) != clen)
                        {
                            std::fclose(fp);
                            return false;
                        }
                        comp_off += clen;

                        z_stream zs{};
                        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
                        {
                            std::fclose(fp);
                            return false;
                        }
                        zs.next_in = comp.data();
                        zs.avail_in = clen;
                        std::vector<char> chunk_out(static_cast<std::size_t>(chlen) + 64);
                        zs.next_out = reinterpret_cast<unsigned char *>(chunk_out.data());
                        zs.avail_out = static_cast<uInt>(chunk_out.size());
                        const int rc = inflate(&zs, Z_FINISH);
                        const std::size_t produced = chunk_out.size() - zs.avail_out;
                        inflateEnd(&zs);
                        if (rc != Z_OK && rc != Z_STREAM_END && rc != Z_BUF_ERROR)
                        {
                            std::fclose(fp);
                            return false;
                        }
                        inflated.append(chunk_out.data(), produced);
                    }
                    std::fclose(fp);
                    const std::size_t local_off = static_cast<std::size_t>(offset - first_chunk * chlen);
                    if (local_off + size > inflated.size())
                        return false;
                    out = inflated.substr(local_off, size);
                    return true;
                }

                // Fallback: bounded streaming inflate (up to 8 MiB) for non-RA gzip files.
                std::fclose(fp);
                if (offset + size > 8 * 1024 * 1024)
                    return false;
                gzFile gz = gzopen(path.c_str(), "rb");
                if (!gz)
                    return false;
                std::vector<char> buf(4096);
                std::uint64_t pos = 0;
                out.clear();
                out.reserve(size);
                while (pos < offset + size)
                {
                    const int n = gzread(gz, buf.data(), static_cast<unsigned>(buf.size()));
                    if (n <= 0)
                        break;
                    const std::uint64_t end = pos + static_cast<std::uint64_t>(n);
                    if (end > offset)
                    {
                        const std::size_t lo = offset > pos ? static_cast<std::size_t>(offset - pos) : 0;
                        const std::size_t hi = static_cast<std::size_t>(std::min(end, offset + size) - pos);
                        out.append(buf.data() + lo, hi - lo);
                    }
                    pos = end;
                }
                gzclose(gz);
                return out.size() == size;
            }

            bool read_dict_slice(const InstalledDict &dict, std::uint64_t offset, std::uint32_t size, std::string &out)
            {
                if (size == 0 || size > max_entry_bytes)
                    return false;
                if (dict.dictzip)
                    return read_dictzip_slice(dict.dict_path, offset, size, out);
                std::FILE *fp = std::fopen(dict.dict_path.c_str(), "rb");
                if (!fp)
                    return false;
                if (std::fseek(fp, static_cast<long>(offset), SEEK_SET) != 0)
                {
                    std::fclose(fp);
                    return false;
                }
                out.resize(size);
                const std::size_t got = std::fread(&out[0], 1, size, fp);
                std::fclose(fp);
                if (got != size)
                {
                    out.clear();
                    return false;
                }
                return true;
            }

            void parse_stardict_body(const std::string &raw, const std::string &sametypesequence, Entry &out)
            {
                std::string text;
                if (sametypesequence.empty())
                {
                    // Multi-record stream: [type byte][payload...]
                    std::size_t pos = 0;
                    while (pos < raw.size())
                    {
                        const char type = raw[pos++];
                        if (type == 'm' || type == 'h' || type == 'g' || type == 'x' || type == 't' || type == 'l')
                        {
                            const auto nul = raw.find('\0', pos);
                            const std::size_t end = nul == std::string::npos ? raw.size() : nul;
                            const std::string part = raw.substr(pos, end - pos);
                            if (type == 't' && out.phonetic.empty())
                                out.phonetic = trim_spaces(part);
                            else
                            {
                                if (!text.empty())
                                    text.push_back('\n');
                                text += (type == 'h' || type == 'g' || type == 'x') ? strip_markup(part) : part;
                            }
                            pos = nul == std::string::npos ? raw.size() : nul + 1;
                        }
                        else
                        {
                            break;
                        }
                    }
                }
                else
                {
                    const bool markup = sametypesequence.find('h') != std::string::npos ||
                                        sametypesequence.find('g') != std::string::npos ||
                                        sametypesequence.find('x') != std::string::npos;
                    text = markup ? strip_markup(raw) : raw;
                }

                std::istringstream lines(text);
                std::string line;
                while (std::getline(lines, line) && out.senses.size() < max_senses)
                {
                    std::string clean = trim_spaces(line);
                    if (clean.empty())
                        continue;
                    if (clean.size() > 360)
                        clean.resize(360);
                    Sense s;
                    s.definition = std::move(clean);
                    out.senses.push_back(std::move(s));
                }
            }

            // ---- Minimal bounded JSON parser for Free Dictionary API ----
            struct JsonValue
            {
                enum class Kind { Null, Bool, Number, String, Array, Object } kind = Kind::Null;
                std::string str;
                std::vector<JsonValue> arr;
                std::vector<std::pair<std::string, JsonValue>> obj;

                const JsonValue *field(const char *key) const
                {
                    if (kind != Kind::Object)
                        return nullptr;
                    for (const auto &kv : obj)
                        if (kv.first == key)
                            return &kv.second;
                    return nullptr;
                }
            };

            class JsonParser
            {
                const std::string &src_;
                std::size_t pos_ = 0;

                void skip_ws()
                {
                    while (pos_ < src_.size() &&
                           (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\r' || src_[pos_] == '\n'))
                        ++pos_;
                }

                bool parse_hex4(unsigned &out)
                {
                    if (pos_ + 4 > src_.size())
                        return false;
                    out = 0;
                    for (int i = 0; i < 4; ++i)
                    {
                        const char c = src_[pos_++];
                        out <<= 4;
                        if (c >= '0' && c <= '9') out |= static_cast<unsigned>(c - '0');
                        else if (c >= 'a' && c <= 'f') out |= static_cast<unsigned>(c - 'a' + 10);
                        else if (c >= 'A' && c <= 'F') out |= static_cast<unsigned>(c - 'A' + 10);
                        else return false;
                    }
                    return true;
                }

                bool parse_string(std::string &out)
                {
                    if (pos_ >= src_.size() || src_[pos_] != '"')
                        return false;
                    ++pos_;
                    out.clear();
                    while (pos_ < src_.size())
                    {
                        const char c = src_[pos_++];
                        if (c == '"')
                            return true;
                        if (c == '\\')
                        {
                            if (pos_ >= src_.size())
                                return false;
                            const char esc = src_[pos_++];
                            switch (esc)
                            {
                            case '"': out.push_back('"'); break;
                            case '\\': out.push_back('\\'); break;
                            case '/': out.push_back('/'); break;
                            case 'b': out.push_back('\b'); break;
                            case 'f': out.push_back('\f'); break;
                            case 'n': out.push_back('\n'); break;
                            case 'r': out.push_back('\r'); break;
                            case 't': out.push_back('\t'); break;
                            case 'u':
                            {
                                unsigned cp = 0;
                                if (!parse_hex4(cp))
                                    return false;
                                if (cp >= 0xd800 && cp <= 0xdbff && pos_ + 2 <= src_.size() &&
                                    src_[pos_] == '\\' && src_[pos_ + 1] == 'u')
                                {
                                    pos_ += 2;
                                    unsigned low = 0;
                                    if (!parse_hex4(low))
                                        return false;
                                    if (low >= 0xdc00 && low <= 0xdfff)
                                        cp = 0x10000u + (((cp - 0xd800u) << 10) | (low - 0xdc00u));
                                }
                                append_utf8(out, cp);
                                break;
                            }
                            default:
                                out.push_back(esc);
                                break;
                            }
                        }
                        else
                        {
                            out.push_back(c);
                        }
                        if (out.size() > 8192)
                            return false;
                    }
                    return false;
                }

            public:
                explicit JsonParser(const std::string &src) : src_(src) {}

                bool parse(JsonValue &out, int depth = 0)
                {
                    if (depth > 16)
                        return false;
                    skip_ws();
                    if (pos_ >= src_.size())
                        return false;
                    const char c = src_[pos_];
                    if (c == '"')
                    {
                        out.kind = JsonValue::Kind::String;
                        return parse_string(out.str);
                    }
                    if (c == '[')
                    {
                        ++pos_;
                        out.kind = JsonValue::Kind::Array;
                        skip_ws();
                        if (pos_ < src_.size() && src_[pos_] == ']')
                        {
                            ++pos_;
                            return true;
                        }
                        while (pos_ < src_.size())
                        {
                            if (out.arr.size() >= 128)
                                return false;
                            JsonValue elem;
                            if (!parse(elem, depth + 1))
                                return false;
                            out.arr.push_back(std::move(elem));
                            skip_ws();
                            if (pos_ < src_.size() && src_[pos_] == ',')
                            {
                                ++pos_;
                                continue;
                            }
                            if (pos_ < src_.size() && src_[pos_] == ']')
                            {
                                ++pos_;
                                return true;
                            }
                            return false;
                        }
                        return false;
                    }
                    if (c == '{')
                    {
                        ++pos_;
                        out.kind = JsonValue::Kind::Object;
                        skip_ws();
                        if (pos_ < src_.size() && src_[pos_] == '}')
                        {
                            ++pos_;
                            return true;
                        }
                        while (pos_ < src_.size())
                        {
                            if (out.obj.size() >= 64)
                                return false;
                            skip_ws();
                            std::string key;
                            if (!parse_string(key))
                                return false;
                            skip_ws();
                            if (pos_ >= src_.size() || src_[pos_] != ':')
                                return false;
                            ++pos_;
                            JsonValue val;
                            if (!parse(val, depth + 1))
                                return false;
                            out.obj.emplace_back(std::move(key), std::move(val));
                            skip_ws();
                            if (pos_ < src_.size() && src_[pos_] == ',')
                            {
                                ++pos_;
                                continue;
                            }
                            if (pos_ < src_.size() && src_[pos_] == '}')
                            {
                                ++pos_;
                                return true;
                            }
                            return false;
                        }
                        return false;
                    }
                    if (src_.compare(pos_, 4, "true") == 0) { pos_ += 4; out.kind = JsonValue::Kind::Bool; return true; }
                    if (src_.compare(pos_, 5, "false") == 0) { pos_ += 5; out.kind = JsonValue::Kind::Bool; return true; }
                    if (src_.compare(pos_, 4, "null") == 0) { pos_ += 4; out.kind = JsonValue::Kind::Null; return true; }
                    if (c == '-' || (c >= '0' && c <= '9'))
                    {
                        out.kind = JsonValue::Kind::Number;
                        while (pos_ < src_.size() &&
                               (std::isdigit(static_cast<unsigned char>(src_[pos_])) ||
                                src_[pos_] == '-' || src_[pos_] == '+' || src_[pos_] == '.' ||
                                src_[pos_] == 'e' || src_[pos_] == 'E'))
                            ++pos_;
                        return true;
                    }
                    return false;
                }
            };

            std::string escape_cache_field(const std::string &s)
            {
                std::string out;
                out.reserve(s.size());
                for (char c : s)
                {
                    if (c == '\\') out += "\\\\";
                    else if (c == '\t') out += "\\t";
                    else if (c == '\n') out += "\\n";
                    else if (c == '\r') continue;
                    else out.push_back(c);
                }
                return out;
            }

            std::string unescape_cache_field(const std::string &s)
            {
                std::string out;
                out.reserve(s.size());
                for (std::size_t i = 0; i < s.size(); ++i)
                {
                    if (s[i] == '\\' && i + 1 < s.size())
                    {
                        const char n = s[++i];
                        if (n == 't') out.push_back('\t');
                        else if (n == 'n') out.push_back('\n');
                        else out.push_back(n);
                    }
                    else
                        out.push_back(s[i]);
                }
                return out;
            }

            std::vector<std::string> split_tabs(const std::string &line)
            {
                std::vector<std::string> parts;
                std::size_t start = 0;
                while (start <= line.size())
                {
                    const auto tab = line.find('\t', start);
                    if (tab == std::string::npos)
                    {
                        parts.push_back(line.substr(start));
                        break;
                    }
                    parts.push_back(line.substr(start, tab - start));
                    start = tab + 1;
                }
                return parts;
            }
        } // namespace

        std::pair<std::size_t, std::size_t> word_bounds_at(const std::string &text, std::size_t offset)
        {
            if (text.empty())
                return {0, 0};
            std::size_t pos = std::min(offset, text.size() - 1);
            while (pos > 0 && is_continuation(text[pos]))
                --pos;

            auto at_letter = [&](std::size_t p) -> bool
            {
                std::size_t nxt = p;
                const unsigned cp = decode_utf8(text, p, nxt);
                return is_word_letter(cp);
            };

            // If cursor is on whitespace/punctuation, snap forward (up to 64 bytes on same line) or backward.
            if (!at_letter(pos))
            {
                std::size_t fwd = pos;
                bool found = false;
                while (fwd < text.size() && fwd < pos + 64 && text[fwd] != '\n')
                {
                    if (at_letter(fwd))
                    {
                        pos = fwd;
                        found = true;
                        break;
                    }
                    std::size_t nxt = fwd;
                    decode_utf8(text, fwd, nxt);
                    fwd = nxt;
                }
                if (!found)
                {
                    std::size_t bwd = pos;
                    while (bwd > 0 && pos - bwd < 64)
                    {
                        bwd = prev_utf8(text, bwd);
                        if (text[bwd] == '\n')
                            break;
                        if (at_letter(bwd))
                        {
                            pos = bwd;
                            found = true;
                            break;
                        }
                    }
                }
                if (!found)
                    return {0, 0};
            }

            std::size_t begin = pos;
            while (begin > 0)
            {
                const std::size_t p = prev_utf8(text, begin);
                std::size_t nxt = p;
                const unsigned cp = decode_utf8(text, p, nxt);
                if (is_word_letter(cp))
                {
                    begin = p;
                    continue;
                }
                if (is_word_inner_joiner(cp) && p > 0)
                {
                    const std::size_t pp = prev_utf8(text, p);
                    if (at_letter(pp))
                    {
                        begin = p;
                        continue;
                    }
                }
                break;
            }

            std::size_t end = pos;
            while (end < text.size())
            {
                std::size_t nxt = end;
                const unsigned cp = decode_utf8(text, end, nxt);
                if (is_word_letter(cp))
                {
                    end = nxt;
                    continue;
                }
                if (is_word_inner_joiner(cp) && nxt < text.size() && at_letter(nxt))
                {
                    end = nxt;
                    continue;
                }
                break;
            }
            return {begin, end};
        }

        std::string normalize_word(const std::string &raw)
        {
            std::string out;
            out.reserve(std::min(raw.size(), max_word_bytes));
            bool has_letter = false;
            for (std::size_t i = 0; i < raw.size() && out.size() < max_word_bytes;)
            {
                std::size_t nxt = i;
                unsigned cp = decode_utf8(raw, i, nxt);
                i = nxt;
                if (cp == 0x2019)
                    cp = '\'';
                if (cp >= 'A' && cp <= 'Z')
                {
                    out.push_back(static_cast<char>(cp - 'A' + 'a'));
                    has_letter = true;
                }
                else if (is_word_letter(cp))
                {
                    append_utf8(out, cp);
                    has_letter = true;
                }
                else if ((cp == '\'' || cp == '-') && !out.empty())
                {
                    out.push_back(static_cast<char>(cp));
                }
            }
            while (!out.empty() && (out.back() == '\'' || out.back() == '-'))
                out.pop_back();
            return has_letter ? out : std::string{};
        }

        std::vector<std::string> lookup_candidates(const std::string &normalized)
        {
            std::vector<std::string> out;
            if (normalized.empty())
                return out;
            auto add = [&](const std::string &w)
            {
                if (w.size() >= 2 && std::find(out.begin(), out.end(), w) == out.end())
                    out.push_back(w);
            };
            out.push_back(normalized);
            std::string base = normalized;
            if (base.size() > 2 && base.compare(base.size() - 2, 2, "'s") == 0)
            {
                base = base.substr(0, base.size() - 2);
                add(base);
            }
            const auto n = base.size();
            if (n > 4 && base.compare(n - 3, 3, "ies") == 0)
                add(base.substr(0, n - 3) + "y");
            if (n > 4 && base.compare(n - 3, 3, "ves") == 0)
            {
                add(base.substr(0, n - 3) + "f");
                add(base.substr(0, n - 3) + "fe");
            }
            if (n > 3 && base.compare(n - 2, 2, "es") == 0)
                add(base.substr(0, n - 2));
            if (n > 3 && base.back() == 's' && base[n - 2] != 's')
                add(base.substr(0, n - 1));
            if (n > 4 && base.compare(n - 3, 3, "ied") == 0)
                add(base.substr(0, n - 3) + "y");
            if (n > 4 && base.compare(n - 2, 2, "ed") == 0)
            {
                const std::string stem = base.substr(0, n - 2);
                add(stem);
                add(stem + "e");
                if (stem.size() >= 3 && stem[stem.size() - 1] == stem[stem.size() - 2])
                    add(stem.substr(0, stem.size() - 1));
            }
            if (n > 5 && base.compare(n - 3, 3, "ing") == 0)
            {
                const std::string stem = base.substr(0, n - 3);
                add(stem);
                add(stem + "e");
                if (stem.size() >= 3 && stem[stem.size() - 1] == stem[stem.size() - 2])
                    add(stem.substr(0, stem.size() - 1));
            }
            if (n > 4 && base.compare(n - 2, 2, "ly") == 0)
                add(base.substr(0, n - 2));
            return out;
        }

        std::string api_url(const std::string &normalized_word, const std::string &lang)
        {
            static const char hex[] = "0123456789ABCDEF";
            std::string encoded;
            encoded.reserve(normalized_word.size() * 3);
            for (unsigned char c : normalized_word)
            {
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                    c == '-' || c == '_' || c == '.' || c == '\'')
                    encoded.push_back(static_cast<char>(c));
                else
                {
                    encoded.push_back('%');
                    encoded.push_back(hex[(c >> 4) & 0xf]);
                    encoded.push_back(hex[c & 0xf]);
                }
            }
            const std::string safe_lang = (lang.size() == 2 && std::isalpha(static_cast<unsigned char>(lang[0])) &&
                                           std::isalpha(static_cast<unsigned char>(lang[1])))
                                              ? lang
                                              : std::string("en");
            return "https://api.dictionaryapi.dev/api/v2/entries/" + safe_lang + "/" + encoded;
        }

        bool allowed_api_url(const std::string &url)
        {
            static const std::string prefix = "https://api.dictionaryapi.dev/api/v2/entries/";
            if (url.size() <= prefix.size() || url.size() > 256)
                return false;
            if (url.compare(0, prefix.size(), prefix) != 0)
                return false;
            if (url.find("..") != std::string::npos || url.find('?') != std::string::npos ||
                url.find('#') != std::string::npos || url.find('@') != std::string::npos)
                return false;
            return true;
        }

        bool parse_free_dictionary_json(const std::string &json, Entry &out, std::string &error)
        {
            out = {};
            error.clear();
            if (json.empty() || json.size() > max_json_bytes)
            {
                error = "Dictionary response was empty or too large.";
                return false;
            }
            JsonParser parser(json);
            JsonValue root;
            if (!parser.parse(root))
            {
                error = "Could not parse dictionary response.";
                return false;
            }
            if (root.kind == JsonValue::Kind::Object)
            {
                if (const auto *title = root.field("title"))
                    if (title->kind == JsonValue::Kind::String && !title->str.empty())
                    {
                        error = title->str;
                        return false;
                    }
                error = "No definition found.";
                return false;
            }
            if (root.kind != JsonValue::Kind::Array || root.arr.empty())
            {
                error = "No definition found.";
                return false;
            }
            for (const auto &item : root.arr)
            {
                if (item.kind != JsonValue::Kind::Object)
                    continue;
                if (out.word.empty())
                    if (const auto *w = item.field("word"))
                        if (w->kind == JsonValue::Kind::String)
                            out.word = trim_spaces(w->str);
                if (out.phonetic.empty())
                {
                    if (const auto *ph = item.field("phonetic"))
                        if (ph->kind == JsonValue::Kind::String)
                            out.phonetic = trim_spaces(ph->str);
                    if (out.phonetic.empty())
                    {
                        if (const auto *phs = item.field("phonetics"))
                            if (phs->kind == JsonValue::Kind::Array)
                                for (const auto &p : phs->arr)
                                    if (const auto *t = p.field("text"))
                                        if (t->kind == JsonValue::Kind::String && !trim_spaces(t->str).empty())
                                        {
                                            out.phonetic = trim_spaces(t->str);
                                            break;
                                        }
                    }
                }
                if (const auto *meanings = item.field("meanings"))
                {
                    if (meanings->kind == JsonValue::Kind::Array)
                    {
                        for (const auto &m : meanings->arr)
                        {
                            if (out.senses.size() >= max_senses)
                                break;
                            std::string pos_str;
                            if (const auto *pos = m.field("partOfSpeech"))
                                if (pos->kind == JsonValue::Kind::String)
                                    pos_str = trim_spaces(pos->str);
                            const auto *defs = m.field("definitions");
                            if (!defs || defs->kind != JsonValue::Kind::Array)
                                continue;
                            for (const auto &d : defs->arr)
                            {
                                if (out.senses.size() >= max_senses)
                                    break;
                                const auto *def = d.field("definition");
                                if (!def || def->kind != JsonValue::Kind::String)
                                    continue;
                                std::string def_text = trim_spaces(def->str);
                                if (def_text.empty())
                                    continue;
                                Sense sense;
                                sense.part_of_speech = pos_str;
                                sense.definition = std::move(def_text);
                                if (const auto *ex = d.field("example"))
                                    if (ex->kind == JsonValue::Kind::String)
                                        sense.example = trim_spaces(ex->str);
                                out.senses.push_back(std::move(sense));
                            }
                        }
                    }
                }
            }
            if (out.senses.empty())
            {
                error = "No definition found.";
                return false;
            }
            out.source = "Free Dictionary";
            out.from_offline = false;
            out.from_cache = false;
            return true;
        }

        // ---- Store Implementation ----
        struct Store::Impl
        {
            struct SparseAnchor
            {
                std::string word;
                std::uint64_t idx_offset = 0;
            };
            struct LoadedDict
            {
                InstalledDict info;
                mutable bool anchors_built = false;
                mutable std::vector<SparseAnchor> anchors;
                mutable std::uint64_t idx_size = 0;
            };

            std::string dir;
            std::vector<LoadedDict> dicts;
            std::vector<InstalledDict> public_dicts;
            mutable bool cache_loaded = false;
            mutable std::vector<Entry> cache;

            explicit Impl(std::string d) : dir(std::move(d)) {}

            bool parse_ifo(const std::string &ifo_path, InstalledDict &out)
            {
                std::ifstream in(ifo_path);
                if (!in)
                    return false;
                std::string magic;
                if (!std::getline(in, magic))
                    return false;
                if (trim_spaces(magic) != "StarDict's dict ifo file")
                    return false;
                out = {};
                out.ifo_path = ifo_path;
                std::string line;
                while (std::getline(in, line))
                {
                    const auto eq = line.find('=');
                    if (eq == std::string::npos)
                        continue;
                    const std::string k = trim_spaces(line.substr(0, eq));
                    const std::string v = trim_spaces(line.substr(eq + 1));
                    if (k == "bookname")
                        out.name = v;
                    else if (k == "wordcount")
                        out.word_count = static_cast<std::uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
                    else if (k == "idxoffsetbits")
                        out.idx64 = (v == "64");
                    else if (k == "sametypesequence")
                        out.sametypesequence = v;
                }
                const std::string base = ifo_path.substr(0, ifo_path.size() - 4);
                out.idx_path = base + ".idx";
                if (!file_exists(out.idx_path))
                    return false;
                if (file_exists(base + ".dict.dz"))
                {
                    out.dict_path = base + ".dict.dz";
                    out.dictzip = true;
                }
                else if (file_exists(base + ".dict"))
                {
                    out.dict_path = base + ".dict";
                    out.dictzip = false;
                }
                else
                    return false;
                if (out.name.empty())
                {
                    const auto slash = base.find_last_of('/');
                    out.name = slash == std::string::npos ? base : base.substr(slash + 1);
                }
                return true;
            }

            void scan_dir(const std::string &path, int depth)
            {
                if (depth > 2 || dicts.size() >= max_installed_dicts)
                    return;
                const auto close_dir = [](DIR *d) { closedir(d); };
                std::unique_ptr<DIR, decltype(close_dir)> d(opendir(path.c_str()), close_dir);
                if (!d)
                    return;
                std::vector<std::string> subdirs;
                while (const auto *ent = readdir(d.get()))
                {
                    if (dicts.size() >= max_installed_dicts)
                        break;
                    const std::string name = ent->d_name;
                    if (name.empty() || name[0] == '.')
                        continue;
                    const std::string full = path + "/" + name;
                    struct stat st{};
                    if (stat(full.c_str(), &st) != 0)
                        continue;
                    if (S_ISDIR(st.st_mode))
                    {
                        if (depth < 2)
                            subdirs.push_back(full);
                        continue;
                    }
                    if (S_ISREG(st.st_mode) && name.size() > 4 &&
                        name.compare(name.size() - 4, 4, ".ifo") == 0)
                    {
                        InstalledDict info;
                        if (parse_ifo(full, info))
                            dicts.push_back({std::move(info), false, {}, 0});
                    }
                }
                for (const auto &sub : subdirs)
                    scan_dir(sub, depth + 1);
            }

            void rescan()
            {
                dicts.clear();
                public_dicts.clear();
                if (!dir.empty())
                    scan_dir(dir, 0);
                std::sort(dicts.begin(), dicts.end(), [](const LoadedDict &a, const LoadedDict &b)
                          { return a.info.name < b.info.name; });
                public_dicts.reserve(dicts.size());
                for (const auto &d : dicts)
                    public_dicts.push_back(d.info);
            }

            void build_anchors(const LoadedDict &d) const
            {
                if (d.anchors_built)
                    return;
                d.anchors_built = true;
                struct stat st{};
                if (stat(d.info.idx_path.c_str(), &st) != 0 || st.st_size <= 0)
                    return;
                d.idx_size = static_cast<std::uint64_t>(st.st_size);
                std::FILE *fp = std::fopen(d.info.idx_path.c_str(), "rb");
                if (!fp)
                    return;
                constexpr std::size_t stride = 64 * 1024;
                const std::size_t meta_bytes = d.info.idx64 ? 12 : 8;
                std::vector<unsigned char> buf(stride);
                std::uint64_t file_pos = 0;
                std::uint64_t next_anchor = 0;
                std::string cur_word;
                int state = 0; // 0 = reading word, 1 = skipping meta_bytes
                std::size_t meta_left = 0;
                std::uint64_t entry_start = 0;

                while (true)
                {
                    const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp);
                    if (n == 0)
                        break;
                    for (std::size_t i = 0; i < n; ++i)
                    {
                        const std::uint64_t abs_pos = file_pos + i;
                        if (state == 0)
                        {
                            if (cur_word.empty())
                                entry_start = abs_pos;
                            if (buf[i] == 0)
                            {
                                if (entry_start >= next_anchor)
                                {
                                    d.anchors.push_back({cur_word, entry_start});
                                    next_anchor = entry_start + stride;
                                }
                                cur_word.clear();
                                state = 1;
                                meta_left = meta_bytes;
                            }
                            else if (cur_word.size() < 256)
                            {
                                cur_word.push_back(static_cast<char>(buf[i]));
                            }
                        }
                        else
                        {
                            if (--meta_left == 0)
                                state = 0;
                        }
                    }
                    file_pos += n;
                }
                std::fclose(fp);
            }

            bool lookup_in_dict(const LoadedDict &d, const std::string &target, Entry &out) const
            {
                build_anchors(d);
                if (d.anchors.empty())
                    return false;
                // Binary search anchors for the last anchor <= target
                std::size_t lo = 0, hi = d.anchors.size();
                while (lo + 1 < hi)
                {
                    const std::size_t mid = lo + (hi - lo) / 2;
                    if (stardict_strcmp(d.anchors[mid].word.c_str(), target.c_str()) <= 0)
                        lo = mid;
                    else
                        hi = mid;
                }
                // Check lo (and lo - 1 if case-insensitive match could straddle anchor boundary)
                const std::size_t start_anchor = lo > 0 && ascii_strcasecmp(d.anchors[lo].word.c_str(), target.c_str()) == 0 ? lo - 1 : lo;
                const std::uint64_t chunk_begin = d.anchors[start_anchor].idx_offset;
                const std::uint64_t chunk_end = (lo + 1 < d.anchors.size()) ? d.anchors[lo + 1].idx_offset : d.idx_size;
                if (chunk_end <= chunk_begin || chunk_end - chunk_begin > 256 * 1024)
                    return false;

                std::FILE *fp = std::fopen(d.info.idx_path.c_str(), "rb");
                if (!fp)
                    return false;
                if (std::fseek(fp, static_cast<long>(chunk_begin), SEEK_SET) != 0)
                {
                    std::fclose(fp);
                    return false;
                }
                const std::size_t len = static_cast<std::size_t>(chunk_end - chunk_begin);
                std::vector<unsigned char> block(len);
                if (std::fread(block.data(), 1, len, fp) != len)
                {
                    std::fclose(fp);
                    return false;
                }
                std::fclose(fp);

                const std::size_t meta_bytes = d.info.idx64 ? 12 : 8;
                std::size_t pos = 0;
                while (pos < block.size())
                {
                    const std::size_t nul = static_cast<std::size_t>(
                        std::find(block.begin() + pos, block.end(), 0) - block.begin());
                    if (nul >= block.size() || nul + 1 + meta_bytes > block.size())
                        break;
                    const char *word_ptr = reinterpret_cast<const char *>(block.data() + pos);
                    const int cmp = ascii_strcasecmp(word_ptr, target.c_str());
                    if (cmp == 0)
                    {
                        const unsigned char *meta = block.data() + nul + 1;
                        const std::uint64_t data_off = d.info.idx64 ? read_be64(meta) : read_be32(meta);
                        const std::uint32_t data_len = read_be32(meta + (d.info.idx64 ? 8 : 4));
                        std::string raw_body;
                        if (read_dict_slice(d.info, data_off, data_len, raw_body))
                        {
                            out = {};
                            out.word = std::string(word_ptr);
                            out.source = d.info.name;
                            out.from_offline = true;
                            out.from_cache = false;
                            parse_stardict_body(raw_body, d.info.sametypesequence, out);
                            if (!out.senses.empty())
                                return true;
                        }
                    }
                    else if (cmp > 0)
                    {
                        break;
                    }
                    pos = nul + 1 + meta_bytes;
                }
                return false;
            }

            std::string cache_path() const { return dir.empty() ? std::string{} : (dir + "/cache.txt"); }

            void load_cache_once() const
            {
                if (cache_loaded)
                    return;
                cache_loaded = true;
                cache.clear();
                const auto path = cache_path();
                if (path.empty())
                    return;
                std::ifstream in(path);
                std::string magic;
                if (!std::getline(in, magic) || trim_spaces(magic) != "NRDC1")
                    return;
                std::string line;
                while (std::getline(in, line) && cache.size() < max_cache_entries)
                {
                    const auto parts = split_tabs(line);
                    if (parts.size() < 4)
                        continue;
                    Entry e;
                    e.word = unescape_cache_field(parts[0]);
                    e.phonetic = unescape_cache_field(parts[1]);
                    e.source = unescape_cache_field(parts[2]);
                    e.from_cache = true;
                    e.from_offline = false;
                    const std::size_t count = std::min<std::size_t>(
                        max_senses, static_cast<std::size_t>(std::strtoul(parts[3].c_str(), nullptr, 10)));
                    for (std::size_t i = 0; i < count && 4 + i * 3 + 2 < parts.size(); ++i)
                    {
                        Sense s;
                        s.part_of_speech = unescape_cache_field(parts[4 + i * 3]);
                        s.definition = unescape_cache_field(parts[4 + i * 3 + 1]);
                        s.example = unescape_cache_field(parts[4 + i * 3 + 2]);
                        if (!s.definition.empty())
                            e.senses.push_back(std::move(s));
                    }
                    if (!e.word.empty() && !e.senses.empty())
                        cache.push_back(std::move(e));
                }
            }

            bool persist_cache() const
            {
                const auto path = cache_path();
                if (path.empty())
                    return false;
                ensure_dirs(dir);
                std::ostringstream out;
                out << "NRDC1\n";
                for (const auto &e : cache)
                {
                    const std::size_t cnt = std::min(e.senses.size(), max_senses);
                    out << escape_cache_field(e.word) << '\t'
                        << escape_cache_field(e.phonetic) << '\t'
                        << escape_cache_field(e.source) << '\t'
                        << cnt;
                    for (std::size_t i = 0; i < cnt; ++i)
                    {
                        out << '\t' << escape_cache_field(e.senses[i].part_of_speech)
                            << '\t' << escape_cache_field(e.senses[i].definition)
                            << '\t' << escape_cache_field(e.senses[i].example);
                    }
                    out << '\n';
                }
                const std::string data = out.str();
                const std::string tmp = path + ".tmp";
                std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
                f.write(data.data(), static_cast<std::streamsize>(data.size()));
                f.close();
                if (!f)
                {
                    std::remove(tmp.c_str());
                    return false;
                }
                if (std::rename(tmp.c_str(), path.c_str()) != 0)
                {
                    std::remove(path.c_str());
                    if (std::rename(tmp.c_str(), path.c_str()) != 0)
                    {
                        std::remove(tmp.c_str());
                        return false;
                    }
                }
                return true;
            }
        };

        Store::Store(std::string dicts_directory) : impl_(new Impl(std::move(dicts_directory))) {}
        Store::~Store() = default;
        void Store::rescan() { impl_->rescan(); }
        const std::vector<InstalledDict> &Store::dictionaries() const { return impl_->public_dicts; }
        const std::string &Store::directory() const { return impl_->dir; }

        bool Store::lookup_offline(const std::string &raw_word, Entry &out) const
        {
            if (impl_->dicts.empty())
                return false;
            const std::string norm = normalize_word(raw_word);
            if (norm.empty())
                return false;
            const auto cands = lookup_candidates(norm);
            for (const auto &cand : cands)
            {
                for (const auto &d : impl_->dicts)
                {
                    if (impl_->lookup_in_dict(d, cand, out))
                        return true;
                }
            }
            return false;
        }

        bool Store::lookup_cache(const std::string &raw_word, Entry &out) const
        {
            impl_->load_cache_once();
            const std::string norm = normalize_word(raw_word);
            if (norm.empty())
                return false;
            const auto cands = lookup_candidates(norm);
            for (const auto &cand : cands)
            {
                for (const auto &e : impl_->cache)
                {
                    if (normalize_word(e.word) == cand)
                    {
                        out = e;
                        out.from_cache = true;
                        out.from_offline = false;
                        return true;
                    }
                }
            }
            return false;
        }

        bool Store::save_cache(const Entry &entry)
        {
            if (entry.word.empty() || entry.senses.empty())
                return false;
            impl_->load_cache_once();
            const std::string key = normalize_word(entry.word);
            impl_->cache.erase(
                std::remove_if(impl_->cache.begin(), impl_->cache.end(),
                               [&](const Entry &e) { return normalize_word(e.word) == key; }),
                impl_->cache.end());
            Entry copy = entry;
            copy.from_cache = true;
            impl_->cache.push_back(std::move(copy));
            if (impl_->cache.size() > max_cache_entries)
                impl_->cache.erase(impl_->cache.begin(),
                                   impl_->cache.begin() + static_cast<std::ptrdiff_t>(impl_->cache.size() - max_cache_entries));
            return impl_->persist_cache();
        }
    } // namespace dictionary
} // namespace reader
