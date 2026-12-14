#include "reader.hpp"
#include "performance.hpp"
#include "file_io.hpp"
#include "unicode_marks.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>

namespace reader
{
    namespace
    {

        std::size_t next_character(const std::string &text, std::size_t at)
        {
            ++at;
            while (at < text.size() && (static_cast<unsigned char>(text[at]) & 0xc0) == 0x80)
                ++at;
            return at;
        }

        unsigned codepoint(const std::string &text, std::size_t at)
        {
            const unsigned lead = static_cast<unsigned char>(text[at++]);
            if (lead < 0x80)
                return lead;
            const unsigned length = lead < 0xe0 ? 2 : lead < 0xf0 ? 3
                                                                  : 4;
            unsigned code = lead & (0x7f >> length);
            for (unsigned i = 1; i < length && at < text.size(); ++i)
                code = (code << 6) | (static_cast<unsigned char>(text[at++]) & 0x3f);
            return code;
        }

        bool between(unsigned code, unsigned first, unsigned last) { return code >= first && code <= last; }

        bool combining_mark(unsigned code)
        {
            const auto end = std::end(unicode_mark_ranges);
            const auto found = std::lower_bound(std::begin(unicode_mark_ranges), end, code,
                                                [](const unsigned (&range)[2], unsigned value)
                                                { return range[1] < value; });
            return found != end && (*found)[0] <= code;
        }

        unsigned hangul_class(unsigned code)
        {
            if (between(code, 0x1100, 0x115f) || between(code, 0xa960, 0xa97c))
                return 1; // L
            if (between(code, 0x1160, 0x11a7) || between(code, 0xd7b0, 0xd7c6))
                return 2; // V
            if (between(code, 0x11a8, 0x11ff) || between(code, 0xd7cb, 0xd7fb))
                return 3; // T
            if (between(code, 0xac00, 0xd7a3))
                return (code - 0xac00) % 28 ? 5 : 4; // LVT or LV
            return 0;
        }

        std::size_t next_cluster(const std::string &text, std::size_t at)
        {
            auto previous = codepoint(text, at);
            auto end = next_character(text, at);
            bool join_flag = between(previous, 0x1f1e6, 0x1f1ff);
            while (end < text.size() && text[end] != '\n' && static_cast<unsigned char>(text[end]) >= 0x80)
            {
                const auto next = codepoint(text, end);
                const auto left = hangul_class(previous), right = hangul_class(next);
                const bool hangul = (left == 1 && (right == 1 || right == 2 || right >= 4)) ||
                                    ((left == 2 || left == 4) && (right == 2 || right == 3)) ||
                                    ((left == 3 || left == 5) && right == 3);
                if (!hangul && previous != 0x200d && next != 0x200d && next != 0x200c &&
                    !between(next, 0x1f3fb, 0x1f3ff) && !between(next, 0xe0020, 0xe007f) &&
                    !(join_flag && between(next, 0x1f1e6, 0x1f1ff)) && !combining_mark(next))
                    break;
                join_flag = false;
                previous = next;
                end = next_character(text, end);
            }
            return end;
        }

        bool east_asian(unsigned code)
        {
            return between(code, 0x2e80, 0x9fff) || between(code, 0xf900, 0xfaff) ||
                   between(code, 0x20000, 0x323af) || between(code, 0xff61, 0xff9f);
        }

        bool opens_punctuation(unsigned code)
        {
            static const std::u32string openings = U"([{‘“〈《「『【〔〖〘〚（［｛｟｢";
            return openings.find(code) != std::u32string::npos;
        }

        bool closes_punctuation(unsigned code)
        {
            static const std::u32string closings = U")]}!?,.:;’”〉》」』】〕〗〙〛）、。！？：；］｝｠｣､｡ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶー々…・";
            return closings.find(code) != std::u32string::npos;
        }

        bool decode_utf16(std::string &raw)
        {
            const bool little = static_cast<unsigned char>(raw[0]) == 0xff;
            if (raw.size() % 2)
                return false;
            const auto unit = [&](std::size_t at) -> unsigned
            {
                const auto a = static_cast<unsigned char>(raw[at]);
                const auto b = static_cast<unsigned char>(raw[at + 1]);
                return little ? a | (b << 8) : (a << 8) | b;
            };
            std::string utf8;
            utf8.reserve(raw.size());
            for (std::size_t at = 2; at < raw.size(); at += 2)
            {
                unsigned code = unit(at);
                if (code >= 0xd800 && code <= 0xdbff)
                {
                    if (at + 3 >= raw.size())
                        return false;
                    const auto low = unit(at + 2);
                    if (low < 0xdc00 || low > 0xdfff)
                        return false;
                    code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
                    at += 2;
                }
                else if (code >= 0xdc00 && code <= 0xdfff)
                    return false;
                if (code < 0x80)
                    utf8 += static_cast<char>(code);
                else
                {
                    if (code >= 0x10000)
                    {
                        utf8 += static_cast<char>(0xf0 | (code >> 18));
                        utf8 += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
                    }
                    else if (code >= 0x800)
                        utf8 += static_cast<char>(0xe0 | (code >> 12));
                    else
                        utf8 += static_cast<char>(0xc0 | (code >> 6));
                    if (code >= 0x800)
                        utf8 += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
                    utf8 += static_cast<char>(0x80 | (code & 0x3f));
                }
                if (utf8.size() > max_book_bytes)
                    return false;
            }
            raw = std::move(utf8);
            return true;
        }

    } // namespace

    bool valid_utf8(const std::string &text)
    {
        for (std::size_t i = 0; i < text.size();)
        {
            const auto first = static_cast<unsigned char>(text[i++]);
            if (first < 0x80)
                continue;
            unsigned count = 0;
            std::uint32_t value = 0, minimum = 0;
            if (first >= 0xc2 && first <= 0xdf)
            {
                count = 1;
                value = first & 0x1f;
                minimum = 0x80;
            }
            else if (first >= 0xe0 && first <= 0xef)
            {
                count = 2;
                value = first & 0x0f;
                minimum = 0x800;
            }
            else if (first >= 0xf0 && first <= 0xf4)
            {
                count = 3;
                value = first & 0x07;
                minimum = 0x10000;
            }
            else
                return false;
            if (count > text.size() - i)
                return false;
            while (count--)
            {
                const auto byte = static_cast<unsigned char>(text[i++]);
                if ((byte & 0xc0) != 0x80)
                    return false;
                value = (value << 6) | (byte & 0x3f);
            }
            if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
                return false;
        }
        return true;
    }

    namespace
    {

        bool has_extension(const std::string &name, const std::string &suffix)
        {
            const auto slash = name.find_last_of("/\\");
            const auto start = slash == std::string::npos ? 0 : slash + 1;
            if (name.size() - start < suffix.size() || name[start] == '.')
                return false;
            auto extension = name.substr(name.size() - suffix.size());
            for (auto &ch : extension)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return extension == suffix;
        }

        int bounded(int value) { return std::max(0, std::min(2, value)); }

    } // namespace

    bool is_text_book(const std::string &name)
    {
        return has_extension(name, ".txt");
    }

    bool is_epub_book(const std::string &name)
    {
        return has_extension(name, ".epub");
    }

    bool is_supported_book(const std::string &name)
    {
        return is_text_book(name) || is_epub_book(name) || is_online_book(name);
    }
    bool is_online_book(const std::string &name)
    {
        return name.size() > 4 && name.compare(name.size() - 4, 4, ".nvr") == 0;
    }

    std::string title_from_filename(const std::string &name)
    {
        const auto slash = name.find_last_of("/\\");
        auto title = name.substr(slash == std::string::npos ? 0 : slash + 1);
        if (is_text_book(title))
            title.resize(title.size() - 4);
        else if (is_epub_book(title))
            title.resize(title.size() - 5);
        std::replace(title.begin(), title.end(), '_', ' ');
        return title.empty() ? "Untitled" : title;
    }

    bool load_book(const std::string &path, Book &book, std::string &error)
    {
        const perf::Scope timing(perf::Event::TextRead);
        error.clear();
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (!input)
        {
            error = "Cannot open this book.";
            return false;
        }
        const auto size = input.tellg();
        if (size < 0 || size > static_cast<std::streamoff>(max_book_bytes))
        {
            error = "Book exceeds the 8 MiB limit.";
            return false;
        }
        std::string raw(static_cast<std::size_t>(size), '\0');
        input.seekg(0);
        if (!raw.empty() && !input.read(&raw[0], size))
        {
            error = "Could not read the complete book.";
            return false;
        }
        if (raw.compare(0, 2, "\xff\xfe") == 0 || raw.compare(0, 2, "\xfe\xff") == 0)
        {
            if (!decode_utf16(raw))
            {
                error = "Invalid UTF-16 text or decoded text exceeds the 8 MiB limit.";
                return false;
            }
        }
        else if (raw.compare(0, 3, "\xef\xbb\xbf") == 0)
            raw.erase(0, 3);
        if (!valid_utf8(raw) || raw.find('\0') != std::string::npos)
        {
            error = "Save this book as UTF-8 or UTF-16 text (with a BOM) first.";
            return false;
        }
        std::string normalized;
        normalized.reserve(raw.size());
        for (std::size_t i = 0; i < raw.size(); ++i)
        {
            const auto ch = static_cast<unsigned char>(raw[i]);
            if (ch == '\r')
            {
                normalized += '\n';
                if (i + 1 < raw.size() && raw[i + 1] == '\n')
                    ++i;
            }
            else if (ch == '\t')
                normalized += "    ";
            else if (ch == '\n' || ch >= 0x20)
                normalized += static_cast<char>(ch);
            if (normalized.size() > max_book_bytes)
            {
                error = "Expanded text exceeds the 8 MiB limit.";
                return false;
            }
        }
        if (normalized.find_first_not_of(" \n") == std::string::npos)
        {
            error = "This book contains no readable text.";
            return false;
        }
        book = {title_from_filename(path), std::move(normalized), {}, {}};
        return true;
    }

    std::vector<Line> wrap_text(const std::string &text, int width, const Measure &measure,
                                const LayoutOptions &options, const std::vector<StyleSpan> *styles,
                                std::size_t base_offset, const std::atomic<bool> *cancel)
    {
        return wrap_text(text, width, [&](const std::string &source, std::size_t begin, std::size_t end, bool)
                         { return measure(source.substr(begin, end - begin)); }, options, styles, base_offset, cancel);
    }

    namespace
    {
        bool is_heading_offset(const std::vector<StyleSpan> *styles, std::size_t absolute)
        {
            if (!styles || styles->empty())
                return false;
            const auto it = std::lower_bound(styles->begin(), styles->end(), absolute,
                                             [](const StyleSpan &span, std::size_t pos)
                                             { return span.end <= pos; });
            return it != styles->end() && it->begin <= absolute && (it->style & Heading) != 0;
        }

        bool is_scene_break(const std::string &text, std::size_t start, std::size_t line_end)
        {
            if (line_end <= start || line_end - start > 24)
                return false;
            bool has_symbol = false;
            for (std::size_t i = start; i < line_end; ++i)
            {
                const char c = text[i];
                if (c == ' ')
                    continue;
                if (c == '*' || c == '-' || c == '~' || c == '=' || c == '#')
                    has_symbol = true;
                else
                    return false;
            }
            return has_symbol;
        }

        bool eligible_for_indent(const std::string &text, std::size_t start,
                                 const std::vector<StyleSpan> *styles, std::size_t base_offset)
        {
            if (start >= text.size() || text[start] == '\n' || text[start] == ' ' || text[start] == '\t')
                return false;
            // Skip lines already starting with full-width ideographic space U+3000 or list bullet "- ".
            if (text.compare(start, 3, "\xe3\x80\x80") == 0 || text.compare(start, 2, "- ") == 0)
                return false;
            if (is_heading_offset(styles, base_offset + start))
                return false;
            const auto nl = text.find('\n', start);
            const auto line_end = nl == std::string::npos ? text.size() : nl;
            if (is_scene_break(text, start, line_end))
                return false;
            return true;
        }
    } // namespace

    std::vector<Line> wrap_text(const std::string &text, int width, const LineMeasure &measure,
                                const LayoutOptions &options, const std::vector<StyleSpan> *styles,
                                std::size_t base_offset, const std::atomic<bool> *cancel)
    {
        std::vector<Line> lines;
        std::vector<std::size_t> ends;
        ends.reserve(128);
        width = std::max(1, width);
        std::size_t start = 0;
        bool paragraph_start = true;
        while (start < text.size())
        {
            if (cancel && (lines.size() & 31u) == 0 && cancel->load(std::memory_order_relaxed))
                throw LayoutCanceled{};
            if (lines.size() >= 100000)
                throw std::length_error("Too many display lines");
            if (text[start] == '\n')
            {
                lines.push_back({start++, "", 0, false, false});
                paragraph_start = true;
                continue;
            }
            const bool heading = is_heading_offset(styles, base_offset + start);
            const int line_indent = (paragraph_start && options.first_line_indent > 0 &&
                                     options.first_line_indent < width / 2 &&
                                     eligible_for_indent(text, start, styles, base_offset))
                                        ? options.first_line_indent
                                        : 0;
            const int line_width = std::max(1, width - line_indent);
            // Probe exponentially, then bisect on UTF-8 boundaries. Measuring
            // every growing prefix made each line quadratic in glyph work.
            // Only scan the current probe, even for a book with no newlines.
            ends.clear();
            ends.push_back(start);
            std::size_t fit = 0, probe = 16;
            bool overflow = false;
            bool first = true;
            const auto measure_prefix = [&](std::size_t end)
            {
                const auto result = measure(text, start, end, first);
                first = false;
                return result;
            };
            for (;;)
            {
                while (ends.size() <= probe && ends.back() < text.size() && text[ends.back()] != '\n')
                    ends.push_back(next_cluster(text, ends.back()));
                const auto count = ends.size() - 1;
                if (measure_prefix(ends.back()) > line_width)
                {
                    std::size_t high = count;
                    while (fit + 1 < high)
                    {
                        const auto mid = fit + (high - fit) / 2;
                        if (measure_prefix(ends[mid]) <= line_width)
                            fit = mid;
                        else
                            high = mid;
                    }
                    overflow = true;
                    break;
                }
                fit = count;
                if (count < probe || ends.back() == text.size() || text[ends.back()] == '\n')
                    break;
                probe *= 2;
            }
            std::size_t end = ends[std::max<std::size_t>(1, fit)];
            if (overflow && fit)
            {
                // Prefer word boundaries and East Asian breaks that keep punctuation with its text.
                for (auto boundary = fit; boundary > 0; --boundary)
                {
                    const auto left = codepoint(text, ends[boundary - 1]);
                    if (ends[boundary] >= text.size())
                        break;
                    const auto right = codepoint(text, ends[boundary]);
                    if (left == ' ' || right == ' ' || left == 0x3000 || right == 0x3000 ||
                        ((east_asian(left) || east_asian(right)) && !opens_punctuation(left) && !closes_punctuation(right) &&
                         left != 0xa0 && right != 0xa0 && left != 0x2060 && right != 0x2060))
                    {
                        end = ends[boundary];
                        break;
                    }
                }
            }
            auto visible_end = end;
            while (visible_end > start && text[visible_end - 1] == ' ')
                --visible_end;
            const bool reached_para_end = !overflow;
            const bool should_justify = options.justify && overflow && !heading;
            lines.push_back({start, text.substr(start, visible_end - start), line_indent, should_justify, reached_para_end});
            start = end;
            while (start < text.size() && text[start] == ' ')
                ++start;
            if (start < text.size() && text[start] == '\n')
            {
                ++start;
                paragraph_start = true;
            }
            else
            {
                paragraph_start = false;
            }
        }
        if (lines.empty())
            lines.push_back({0, "", 0, false, false});
        return lines;
    }

    std::size_t line_at_offset(const std::vector<Line> &lines, std::size_t offset)
    {
        const auto found = std::upper_bound(lines.begin(), lines.end(), offset,
                                            [](std::size_t position, const Line &line)
                                            { return position < line.offset; });
        return found == lines.begin() ? 0 : static_cast<std::size_t>(found - lines.begin() - 1);
    }

    std::string progress_path(const std::string &directory, const std::string &filename)
    {
        // Stable across launches and toolchains; avoids book names becoming save paths.
        std::uint64_t hash = UINT64_C(14695981039346656037);
        for (unsigned char ch : filename)
        {
            hash ^= ch;
            hash *= UINT64_C(1099511628211);
        }
        std::ostringstream result;
        result << directory << '/' << std::hex << std::setw(16) << std::setfill('0') << hash << ".pos";
        return result.str();
    }

    BookmarkPosition Progress::bookmark_at(std::size_t index) const
    {
        return index ? other_bookmarks[index - 1] : BookmarkPosition{bookmark_chapter, bookmark, bookmark_id};
    }

    bool Progress::add_bookmark(const BookmarkPosition &position)
    {
        for (std::size_t i = 0; i < bookmark_count(); ++i)
        {
            if (bookmark_at(i) == position)
            {
                if (!i)
                    return true;
                remove_bookmark(i);
                break;
            }
        }
        if (bookmark_count() >= max_bookmarks)
            return false;
        if (has_bookmark)
            other_bookmarks.insert(other_bookmarks.begin(), bookmark_at(0));
        bookmark_chapter = position.chapter;
        bookmark = position.offset;
        bookmark_id = position.chapter_id;
        has_bookmark = true;
        return true;
    }

    void Progress::remove_bookmark(std::size_t index)
    {
        if (index)
            other_bookmarks.erase(other_bookmarks.begin() + index - 1);
        else if (other_bookmarks.empty())
        {
            has_bookmark = false;
            bookmark = bookmark_chapter = 0;
            bookmark_id.clear();
        }
        else
        {
            auto first = std::move(other_bookmarks.front());
            other_bookmarks.erase(other_bookmarks.begin());
            bookmark = first.offset;
            bookmark_chapter = first.chapter;
            bookmark_id = std::move(first.chapter_id);
        }
    }

    Progress load_progress(const std::string &path)
    {
        std::ifstream input(path);
        std::string magic;
        std::uint64_t offset = 0, bookmark = 0;
        std::uint64_t chapter = 0, bookmark_chapter = 0;
        int has_bookmark = 0;
        if (!(input >> magic >> offset >> has_bookmark >> bookmark) ||
            (magic != "NRP1" && magic != "NRP2" && magic != "NRP3" && magic != "NRP4" && magic != "NRP5") ||
            offset > max_book_bytes * 4 || bookmark > max_book_bytes * 4 ||
            (has_bookmark != 0 && has_bookmark != 1))
            return {};
        if (magic != "NRP1" && (!(input >> chapter >> bookmark_chapter) ||
                                chapter >= 20000 || bookmark_chapter >= 20000))
            return {};
        int percent = -1;
        std::uint64_t last_read = 0;
        if ((magic == "NRP3" || magic == "NRP4" || magic == "NRP5") && (!(input >> percent >> last_read) || percent < -1 || percent > 100 ||
                                                                        last_read > UINT64_C(32503680000)))
            return {};
        Progress result{static_cast<std::size_t>(offset), has_bookmark == 1, static_cast<std::size_t>(bookmark),
                        static_cast<std::size_t>(chapter), static_cast<std::size_t>(bookmark_chapter), percent, last_read};
        if ((magic == "NRP4" || magic == "NRP5") && (!(input >> std::quoted(result.chapter_id) >> std::quoted(result.bookmark_id)) || result.chapter_id.size() > 1024 || result.bookmark_id.size() > 1024))
            return {};
        if (magic == "NRP5")
        {
            std::size_t count = 0;
            if (!(input >> count) || count >= max_bookmarks || !result.has_bookmark)
                return {};
            for (std::size_t i = 0; i < count; ++i)
            {
                BookmarkPosition mark;
                if (!(input >> mark.chapter >> mark.offset >> std::quoted(mark.chapter_id)) ||
                    mark.chapter >= 20000 || mark.offset > max_book_bytes * 4 || mark.chapter_id.size() > 1024)
                    return {};
                result.other_bookmarks.push_back(std::move(mark));
            }
        }
        return result;
    }

    bool save_progress(const std::string &path, const Progress &progress)
    {
        const perf::Scope timing(perf::Event::ProgressWrite);
        std::ostringstream output;
        const bool multiple = progress.has_bookmark && !progress.other_bookmarks.empty();
        output << (multiple ? "NRP5\n" : "NRP4\n")
               << progress.offset << ' ' << progress.has_bookmark << ' ' << progress.bookmark
               << ' ' << progress.chapter << ' ' << progress.bookmark_chapter << ' ' << progress.percent
               << ' ' << progress.last_read << '\n'
               << std::quoted(progress.chapter_id) << ' ' << std::quoted(progress.bookmark_id) << '\n';
        if (multiple)
        {
            output << progress.other_bookmarks.size() << '\n';
            for (const auto &mark : progress.other_bookmarks)
                output << mark.chapter << ' ' << mark.offset << ' ' << std::quoted(mark.chapter_id) << '\n';
        }
        return detail::atomic_write(path, output.str());
    }

    Settings load_settings(const std::string &path)
    {
        std::ifstream input(path);
        std::string magic;
        Settings result;
        if (!(input >> magic >> result.font >> result.spacing >> result.theme) ||
            (magic != "NRS1" && magic != "NRS2" && magic != "NRS3" && magic != "NRS4"))
            return {};
        if (magic != "NRS1" && !(input >> result.library_sort >> result.library_filter))
            return {};
        if ((magic == "NRS3" || magic == "NRS4") && !(input >> result.reading_font))
            return {};
        if (magic == "NRS4" && !(input >> result.immersive))
            return {};
        if (magic != "NRS4")
            result.immersive = 1; // Preserve the view used by older installations.
        int speech_rate = 175;
        if (magic == "NRS4" && (input >> speech_rate))
            result.speech_rate = std::max(100, std::min(350, speech_rate));
        int page_effect;
        if (magic == "NRS4" && (input >> page_effect))
            result.page_effect = bounded(page_effect);
        int font_half_step = 0, margin = 1, speech_auto_advance = 0;
        if (magic == "NRS4" && (input >> font_half_step >> margin))
        {
            result.font_half_step = result.font < 2 && font_half_step == 1 ? 1 : 0;
            result.margin = bounded(margin);
            if (input >> speech_auto_advance)
            {
                result.speech_auto_advance = speech_auto_advance == 1;
                int status_bar = 0, confirm_button = 0, rear_touch = 0;
                if (input >> status_bar)
                {
                    result.status_bar = bounded(status_bar);
                    if (input >> confirm_button)
                    {
                        result.confirm_button = bounded(confirm_button);
                        if (input >> rear_touch)
                        {
                            result.rear_touch = bounded(rear_touch);
                            int night_dimmer = 0, blue_light_warmth = 0;
                            if (input >> night_dimmer)
                            {
                                result.night_dimmer = std::max(0, std::min(night_dimmer_max, night_dimmer));
                                if (input >> blue_light_warmth)
                                {
                                    result.blue_light_warmth = std::max(0, std::min(blue_light_warmth_max, blue_light_warmth));
                                    int text_align = 0, paragraph_indent = 0, paragraph_spacing = 1;
                                    if (input >> text_align)
                                    {
                                        result.text_align = std::max(0, std::min(1, text_align));
                                        if (input >> paragraph_indent)
                                        {
                                            result.paragraph_indent = bounded(paragraph_indent);
                                            if (input >> paragraph_spacing)
                                            {
                                                result.paragraph_spacing = bounded(paragraph_spacing);
                                                std::string custom_font;
                                                if (input >> std::quoted(custom_font) && custom_font.size() <= 128)
                                                {
                                                    result.custom_font = std::move(custom_font);
                                                    int auto_scan = 1;
                                                    if (input >> auto_scan)
                                                    {
                                                        result.auto_scan_books = auto_scan != 0;
                                                        std::string shelf;
                                                        if (input >> std::quoted(shelf))
                                                        {
                                                            if (shelf.size() <= max_shelf_name_bytes)
                                                                result.library_shelf = std::move(shelf);
                                                            int library_view = 0, library_grid_size = 1, library_show_titles = 1;
                                                            if (input >> library_view)
                                                            {
                                                                result.library_view = std::max(0, std::min(1, library_view));
                                                                if (input >> library_grid_size)
                                                                {
                                                                    result.library_grid_size = bounded(library_grid_size);
                                                                    if (input >> library_show_titles)
                                                                    {
                                                                        result.library_show_titles = library_show_titles != 0;
                                                                        int ui_theme = 0;
                                                                        if (input >> ui_theme)
                                                                        {
                                                                            result.ui_theme = std::max(0, std::min(ui_theme_count - 1, ui_theme));
                                                                            int status_pos = 0;
                                                                            if (input >> status_pos)
                                                                            {
                                                                                result.status_bar_position = std::max(0, std::min(status_bar_position_count - 1, status_pos));
                                                                                int reading_layout = 0, auto_scroll_speed = 4, auto_scroll_advance = 1, hl_color = 0;
                                                                                if (input >> reading_layout)
                                                                                {
                                                                                    result.reading_layout = std::max(0, std::min(reading_layout_count - 1, reading_layout));
                                                                                    if (input >> auto_scroll_speed)
                                                                                    {
                                                                                        result.auto_scroll_speed = std::max(auto_scroll_speed_min, std::min(auto_scroll_speed_max, auto_scroll_speed));
                                                                                        if (input >> auto_scroll_advance)
                                                                                        {
                                                                                            result.auto_scroll_auto_advance = auto_scroll_advance != 0;
                                                                                            if (input >> hl_color)
                                                                                            {
                                                                                                result.highlight_default_color = std::max(0, std::min(highlight_color_count - 1, hl_color));
                                                                                                int ui_sounds = 1;
                                                                                                if (input >> ui_sounds)
                                                                                                {
                                                                                                    result.ui_sounds = ui_sounds != 0;
                                                                                                    int tts_enabled = 1;
                                                                                                    if (input >> tts_enabled)
                                                                                                    {
                                                                                                        result.tts_enabled = tts_enabled != 0;
                                                                                                        std::string voice;
                                                                                                        if (input >> std::quoted(voice) && voice.size() <= 128)
                                                                                                        {
                                                                                                            result.speech_voice = std::move(voice);
                                                                                                            int pitch = 0;
                                                                                                            if (input >> pitch)
                                                                                                            {
                                                                                                                result.speech_pitch = std::max(speech_pitch_min, std::min(speech_pitch_max, pitch));
                                                                                                                int dict_online = 1;
                                                                                                                if (input >> dict_online)
                                                                                                                {
                                                                                                                    result.dictionary_online = dict_online != 0;
                                                                                                                    int sel_act = static_cast<int>(SelectAction::WordSelection);
                                                                                                                    if (input >> sel_act)
                                                                                                                    {
                                                                                                                        result.select_action = std::max(0, std::min(select_action_count - 1, sel_act));
                                                                                                                        int show_guide = 1;
                                                                                                                        if (input >> show_guide)
                                                                                                                            result.show_welcome_guide = show_guide != 0;
                                                                                                                    }
                                                                                                                }
                                                                                                            }
                                                                                                        }
                                                                                                    }
                                                                                                }
                                                                                            }
                                                                                        }
                                                                                    }
                                                                                }
                                                                            }
                                                                        }
                                                                    }
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        result.font = bounded(result.font);
        result.spacing = bounded(result.spacing);
        result.theme = std::max(0, std::min(page_theme_count - 1, result.theme));
        result.library_sort = bounded(result.library_sort);
        result.library_filter = bounded(result.library_filter);
        result.reading_font = std::max(0, std::min(reading_font_custom, result.reading_font));
        result.immersive = std::max(0, std::min(1, result.immersive));
        result.status_bar = bounded(result.status_bar);
        result.confirm_button = bounded(result.confirm_button);
        result.rear_touch = bounded(result.rear_touch);
        result.night_dimmer = std::max(0, std::min(night_dimmer_max, result.night_dimmer));
        result.blue_light_warmth = std::max(0, std::min(blue_light_warmth_max, result.blue_light_warmth));
        result.text_align = std::max(0, std::min(1, result.text_align));
        result.paragraph_indent = bounded(result.paragraph_indent);
        result.paragraph_spacing = bounded(result.paragraph_spacing);
        result.library_view = std::max(0, std::min(1, result.library_view));
        result.library_grid_size = bounded(result.library_grid_size);
        result.ui_theme = std::max(0, std::min(ui_theme_count - 1, result.ui_theme));
        result.status_bar_position = std::max(0, std::min(status_bar_position_count - 1, result.status_bar_position));
        result.reading_layout = std::max(0, std::min(reading_layout_count - 1, result.reading_layout));
        result.auto_scroll_speed = std::max(auto_scroll_speed_min, std::min(auto_scroll_speed_max, result.auto_scroll_speed));
        result.highlight_default_color = std::max(0, std::min(highlight_color_count - 1, result.highlight_default_color));
        result.speech_pitch = std::max(speech_pitch_min, std::min(speech_pitch_max, result.speech_pitch));
        result.select_action = std::max(0, std::min(select_action_count - 1, result.select_action));
        return result;
    }

    bool save_settings(const std::string &path, const Settings &settings)
    {
        const perf::Scope timing(perf::Event::SettingsWrite);
        std::ostringstream output;
        const std::string safe_custom = settings.custom_font.size() > 128 ? settings.custom_font.substr(0, 128) : settings.custom_font;
        const std::string safe_shelf = valid_shelf_name(settings.library_shelf) ? settings.library_shelf : std::string{};
        const std::string safe_voice = settings.speech_voice.size() > 128 ? settings.speech_voice.substr(0, 128) : settings.speech_voice;
        output << "NRS4\n"
               << bounded(settings.font) << ' ' << bounded(settings.spacing) << ' '
               << std::max(0, std::min(page_theme_count - 1, settings.theme)) << ' ' << bounded(settings.library_sort) << ' '
               << bounded(settings.library_filter) << ' ' << std::max(0, std::min(reading_font_custom, settings.reading_font)) << ' '
               << std::max(0, std::min(1, settings.immersive)) << ' '
               << std::max(100, std::min(350, settings.speech_rate)) << ' '
               << bounded(settings.page_effect) << ' '
               << (settings.font < 2 && settings.font_half_step == 1) << ' '
               << bounded(settings.margin) << ' ' << settings.speech_auto_advance << ' '
               << bounded(settings.status_bar) << ' ' << bounded(settings.confirm_button) << ' '
               << bounded(settings.rear_touch) << ' '
               << std::max(0, std::min(night_dimmer_max, settings.night_dimmer)) << ' '
               << std::max(0, std::min(blue_light_warmth_max, settings.blue_light_warmth)) << ' '
               << std::max(0, std::min(1, settings.text_align)) << ' '
               << bounded(settings.paragraph_indent) << ' '
               << bounded(settings.paragraph_spacing) << ' '
               << std::quoted(safe_custom) << ' '
               << (settings.auto_scan_books ? 1 : 0) << ' '
               << std::quoted(safe_shelf) << ' '
               << std::max(0, std::min(1, settings.library_view)) << ' '
               << bounded(settings.library_grid_size) << ' '
               << (settings.library_show_titles ? 1 : 0) << ' '
               << std::max(0, std::min(ui_theme_count - 1, settings.ui_theme)) << ' '
               << std::max(0, std::min(status_bar_position_count - 1, settings.status_bar_position)) << ' '
               << std::max(0, std::min(reading_layout_count - 1, settings.reading_layout)) << ' '
               << std::max(auto_scroll_speed_min, std::min(auto_scroll_speed_max, settings.auto_scroll_speed)) << ' '
               << (settings.auto_scroll_auto_advance ? 1 : 0) << ' '
               << std::max(0, std::min(highlight_color_count - 1, settings.highlight_default_color)) << ' '
               << (settings.ui_sounds ? 1 : 0) << ' '
               << (settings.tts_enabled ? 1 : 0) << ' '
               << std::quoted(safe_voice) << ' '
               << std::max(speech_pitch_min, std::min(speech_pitch_max, settings.speech_pitch)) << ' '
               << (settings.dictionary_online ? 1 : 0) << ' '
               << std::max(0, std::min(select_action_count - 1, settings.select_action)) << ' '
               << (settings.show_welcome_guide ? 1 : 0) << '\n';
        return detail::atomic_write(path, output.str());
    }

    ReadingStats load_stats(const std::string &path)
    {
        std::ifstream input(path);
        std::string magic;
        ReadingStats result;
        if (!(input >> magic >> result.total_seconds >> result.today_seconds >> result.today_ymd >> result.pages_turned) ||
            magic != "NRST1")
            return {};
        // Sanity caps: <= ~100 years of reading, <= 86400s per day, valid YYYYMMDD range.
        constexpr std::uint64_t max_seconds = UINT64_C(3153600000);
        if (result.total_seconds > max_seconds || result.today_seconds > 86400 ||
            result.today_ymd > 99991231u || result.pages_turned > UINT64_C(1000000000))
            return {};
        return result;
    }

    bool save_stats(const std::string &path, const ReadingStats &stats)
    {
        std::ostringstream output;
        output << "NRST1\n"
               << stats.total_seconds << ' '
               << std::min<std::uint64_t>(stats.today_seconds, 86400) << ' '
               << stats.today_ymd << ' '
               << stats.pages_turned << '\n';
        return detail::atomic_write(path, output.str());
    }

    bool roll_stats_day(ReadingStats &stats, std::uint32_t current_ymd)
    {
        if (!current_ymd || stats.today_ymd == current_ymd)
            return false;
        stats.today_ymd = current_ymd;
        stats.today_seconds = 0;
        return true;
    }

    std::string format_duration(std::uint64_t seconds)
    {
        if (seconds == 0)
            return "0m";
        if (seconds < 60)
            return "< 1m";
        const std::uint64_t minutes = seconds / 60;
        if (minutes < 60)
            return std::to_string(minutes) + "m";
        const std::uint64_t hours = minutes / 60;
        const std::uint64_t rem = minutes % 60;
        if (rem == 0)
            return std::to_string(hours) + "h";
        return std::to_string(hours) + "h " + std::to_string(rem) + "m";
    }

    std::vector<std::size_t> page_reading_units(const std::string &text,
                                                const std::vector<LayoutBlock> &blocks,
                                                const std::vector<std::size_t> &pages)
    {
        std::vector<std::size_t> result(pages.size() + 1, 0);
        if (text.empty())
            return result;
        const auto page_offset = [&](std::size_t p) -> std::size_t
        {
            if (p >= pages.size() || blocks.empty())
                return text.size();
            const std::size_t idx = std::min(pages[p], blocks.size() - 1);
            return std::min(blocks[idx].offset, text.size());
        };
        std::size_t words = 0;
        std::size_t cjk_chars = 0;
        bool in_word = false;
        std::size_t next_page = 0;
        const auto current_units = [&]() -> std::size_t
        {
            return words + (cjk_chars + 1) / 2;
        };
        for (std::size_t at = 0; at < text.size();)
        {
            while (next_page < pages.size() && at >= page_offset(next_page))
                result[next_page++] = current_units();
            const unsigned char ch = static_cast<unsigned char>(text[at]);
            if (ch < 0x80)
            {
                if (std::isspace(ch))
                    in_word = false;
                else if (!in_word)
                {
                    ++words;
                    in_word = true;
                }
                ++at;
                continue;
            }
            const unsigned cp = codepoint(text, at);
            const std::size_t end = next_character(text, at);
            if (cp == 0x3000 || cp == 0x00a0)
            {
                in_word = false;
            }
            else if (east_asian(cp) || between(cp, 0xac00, 0xd7af))
            {
                in_word = false;
                if (!opens_punctuation(cp) && !closes_punctuation(cp))
                    ++cjk_chars;
            }
            else if (!in_word)
            {
                ++words;
                in_word = true;
            }
            at = end;
        }
        const std::size_t total = current_units();
        while (next_page <= pages.size())
            result[next_page++] = total;
        return result;
    }

    ReadingEstimate reading_estimate(const std::vector<std::size_t> &page_units,
                                     std::size_t page_index,
                                     bool final_page,
                                     int words_per_minute)
    {
        ReadingEstimate est;
        if (page_units.empty())
            return est;
        est.total_units = page_units.back();
        if (final_page || est.total_units == 0)
            return est;
        const std::size_t idx = std::min(page_index, page_units.size() - 1);
        est.remaining_units = est.total_units > page_units[idx] ? est.total_units - page_units[idx] : 0;
        if (est.remaining_units == 0)
            return est;
        const int wpm = std::max(60, words_per_minute);
        if (est.remaining_units < static_cast<std::size_t>(wpm))
        {
            est.less_than_minute = true;
            est.minutes_left = 1;
        }
        else
        {
            est.minutes_left = static_cast<int>((est.remaining_units + static_cast<std::size_t>(wpm) / 2) / static_cast<std::size_t>(wpm));
            if (est.minutes_left < 1)
                est.minutes_left = 1;
        }
        return est;
    }

    std::string format_reading_time(const ReadingEstimate &estimate, bool compact)
    {
        if (estimate.remaining_units == 0)
            return compact ? "" : "End";
        if (estimate.less_than_minute)
            return compact ? "<1m left" : "< 1 min left";
        if (estimate.minutes_left < 60)
            return compact ? std::to_string(estimate.minutes_left) + "m left"
                           : "~" + std::to_string(estimate.minutes_left) + " min left";
        const int hours = estimate.minutes_left / 60;
        const int mins = estimate.minutes_left % 60;
        if (mins == 0)
            return (compact ? "" : "~") + std::to_string(hours) + "h left";
        return (compact ? "" : "~") + std::to_string(hours) + "h " + std::to_string(mins) + "m left";
    }

    namespace
    {
        std::string ascii_lower(const std::string &value)
        {
            std::string out = value;
            for (auto &c : out)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return out;
        }

        bool is_roman_numeral(const std::string &token)
        {
            if (token.empty() || token.size() > 12)
                return false;
            for (char c : token)
            {
                const char u = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                if (u != 'I' && u != 'V' && u != 'X' && u != 'L' && u != 'C' && u != 'D' && u != 'M')
                    return false;
            }
            return true;
        }

        bool is_number_word(const std::string &lower)
        {
            static const char *const words[] = {
                "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten",
                "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen",
                "eighteen", "nineteen", "twenty", "zero"};
            for (const char *w : words)
                if (lower == w)
                    return true;
            return false;
        }

        bool is_heading_separator(const std::string &s, std::size_t pos)
        {
            if (pos >= s.size())
                return true;
            const char c = s[pos];
            if (c == ':' || c == '-' || c == '.' || c == '|' || c == '/' || c == '(' || c == '[')
                return true;
            // UTF-8 en-dash (E2 80 93), em-dash (E2 80 94), fullwidth colon (EF BC 9A),
            // ideographic comma (E3 80 81), fullwidth paren (EF BC 88), black lenticular bracket (E3 80 90),
            // fullwidth hyphen-minus (EF BC 8D).
            if (s.compare(pos, 3, "\xe2\x80\x93") == 0 || s.compare(pos, 3, "\xe2\x80\x94") == 0 ||
                s.compare(pos, 3, "\xef\xbc\x9a") == 0 || s.compare(pos, 3, "\xe3\x80\x81") == 0 ||
                s.compare(pos, 3, "\xef\xbc\x88") == 0 || s.compare(pos, 3, "\xe3\x80\x90") == 0 ||
                s.compare(pos, 3, "\xef\xbc\x8d") == 0)
                return true;
            return false;
        }

        bool is_txt_chapter_heading(const std::string &trimmed)
        {
            if (trimmed.empty() || trimmed.size() > 120)
                return false;
            // Reject prose lines ending in common sentence-ending punctuation (except abbreviations like "Ch. 1").
            const char last = trimmed.back();
            if (last == ',' || last == ';' || last == '?' || last == '!')
                return false;
            if (trimmed.size() >= 3 &&
                (trimmed.compare(trimmed.size() - 3, 3, "\xe3\x80\x82") == 0 || // 。
                 trimmed.compare(trimmed.size() - 3, 3, "\xef\xbc\x8c") == 0 || // ，
                 trimmed.compare(trimmed.size() - 3, 3, "\xef\xbc\x9b") == 0))  // ；
                return false;

            // 1. CJK headings: 第[digits/kanji numerals][unit]
            if (trimmed.compare(0, 3, "\xe7\xac\xac") == 0) // 第
            {
                std::size_t at = 3;
                std::size_t num_chars = 0;
                while (at < trimmed.size())
                {
                    const unsigned cp = codepoint(trimmed, at);
                    const bool is_num = (cp >= '0' && cp <= '9') || (cp >= 0xff10 && cp <= 0xff19) ||
                                        cp == 0x4e00 || cp == 0x4e8c || cp == 0x4e09 || cp == 0x56db ||
                                        cp == 0x4e94 || cp == 0x516d || cp == 0x4e03 || cp == 0x516b ||
                                        cp == 0x4e5d || cp == 0x5341 || cp == 0x767e || cp == 0x5343 ||
                                        cp == 0x4e07 || cp == 0x842c || cp == 0x3007 || cp == 0x96f6 ||
                                        cp == 0x4e24 || cp == 0x5169 || cp == 0x5eff || cp == 0x5345 ||
                                        cp == ' ' || cp == 0x3000;
                    if (!is_num)
                        break;
                    if (cp != ' ' && cp != 0x3000)
                        ++num_chars;
                    at = next_character(trimmed, at);
                }
                if (num_chars > 0 && at < trimmed.size())
                {
                    const unsigned unit = codepoint(trimmed, at);
                    // 章 話 话 回 節 节 巻 卷 部 幕 編 编 篇 集
                    if (unit == 0x7ae0 || unit == 0x8a71 || unit == 0x8bdd || unit == 0x56de ||
                        unit == 0x7bc0 || unit == 0x8282 || unit == 0x5dfb || unit == 0x5377 ||
                        unit == 0x90e8 || unit == 0x5e55 || unit == 0x7de8 || unit == 0x7f16 ||
                        unit == 0x7bc7 || unit == 0x96c6)
                        return true;
                }
            }

            // 2. CJK / Korean named sections
            static const char *const cjk_named[] = {
                "\xe3\x83\x97\xe3\x83\xad\xe3\x83\xad\xe3\x83\xbc\xe3\x82\xb0", // プロローグ
                "\xe3\x82\xa8\xe3\x83\x94\xe3\x83\xad\xe3\x83\xbc\xe3\x82\xb0", // エピローグ
                "\xe5\xba\x8f\xe7\xab\xa0",                                     // 序章
                "\xe7\xb5\x82\xe7\xab\xa0",                                     // 終章
                "\xe7\xbb\x88\xe7\xab\xa0",                                     // 终章
                "\xe5\xb9\x95\xe9\x96\x93",                                     // 幕間
                "\xe7\x95\xaa\xe5\xa4\x96\xe7\xb7\xa8",                         // 番外編
                "\xe7\x95\xaa\xe5\xa4\x96\xe7\xaf\x87",                         // 番外篇
                "\xe5\xba\x8f\xe5\xb9\x95",                                     // 序幕
                "\xe5\xb0\xbe\xe5\xa3\xb0",                                     // 尾声
                "\xe5\xb0\xbe\xe8\x81\xb2",                                     // 尾聲
                "\xe6\xa5\x94\xe5\xad\x90",                                     // 楔子
                "\xe5\xbc\x95\xe5\xad\x90",                                     // 引子
                "\xe5\xba\x8f\xe8\xa8\x80",                                     // 序言
                "\xe5\x89\x8d\xe8\xa8\x80",                                     // 前言
                "\xe5\x90\x8e\xe8\xae\xb0",                                     // 后记
                "\xe5\xbe\x8c\xe8\xa8\x98",                                     // 後記
                "\xe7\x95\xaa\xe5\xa4\x96",                                     // 番外
                "\xed\x94\x84\xeb\xa1\xa4\xeb\xa1\x9c\xea\xb7\xb8",             // 프롤로그
                "\xec\x97\x90\xed\x95\x84\xeb\xa1\x9c\xea\xb7\xb8"              // 에필로그
            };
            for (const char *prefix : cjk_named)
            {
                const std::size_t len = std::char_traits<char>::length(prefix);
                if (trimmed.compare(0, len, prefix) == 0)
                {
                    if (trimmed.size() == len)
                        return true;
                    const unsigned next_cp = codepoint(trimmed, len);
                    if (next_cp == ' ' || next_cp == 0x3000 || is_heading_separator(trimmed, len))
                        return true;
                }
            }

            // 3. Korean numbered headings: 제?[0-9]+[화장부권편막]
            {
                std::size_t at = 0;
                if (trimmed.compare(0, 3, "\xec\xa0\x9c") == 0) // 제
                    at = 3;
                while (at < trimmed.size() && trimmed[at] == ' ')
                    ++at;
                const std::size_t d_start = at;
                while (at < trimmed.size() && std::isdigit(static_cast<unsigned char>(trimmed[at])))
                    ++at;
                if (at > d_start)
                {
                    while (at < trimmed.size() && trimmed[at] == ' ')
                        ++at;
                    if (at < trimmed.size())
                    {
                        const unsigned unit = codepoint(trimmed, at);
                        // 화 장 부 권 편 막
                        if (unit == 0xd654 || unit == 0xc7a5 || unit == 0xbd80 ||
                            unit == 0xad8c || unit == 0xd3b8 || unit == 0xb9c9)
                            return true;
                    }
                }
            }

            // 4. English / Western numbered headings
            const std::string lower = ascii_lower(trimmed);
            static const char *const numbered_prefixes[] = {
                "chapter", "ch.", "ch", "part", "book", "volume", "vol.", "vol",
                "act", "section", "episode", "ep.", "ep"};
            for (const char *prefix : numbered_prefixes)
            {
                const std::size_t len = std::char_traits<char>::length(prefix);
                if (lower.compare(0, len, prefix) != 0)
                    continue;
                std::size_t pos = len;
                if (pos < lower.size() && lower[pos] == ' ')
                {
                    while (pos < lower.size() && lower[pos] == ' ')
                        ++pos;
                }
                else if (prefix[len - 1] == '.')
                {
                    while (pos < lower.size() && lower[pos] == ' ')
                        ++pos;
                }
                else
                    continue;
                if (pos >= lower.size())
                    continue;
                // Parse number token: digits, Roman numeral, or English number word.
                std::size_t tok_end = pos;
                while (tok_end < lower.size() &&
                       (std::isalnum(static_cast<unsigned char>(lower[tok_end])) || lower[tok_end] == '.'))
                {
                    if (lower[tok_end] == '.' && tok_end + 1 < lower.size() && lower[tok_end + 1] == ' ')
                        break;
                    ++tok_end;
                }
                const std::string token = lower.substr(pos, tok_end - pos);
                bool digits = !token.empty();
                for (char c : token)
                    if (!std::isdigit(static_cast<unsigned char>(c)) && c != '.')
                        digits = false;
                if (digits && token.find_first_of("0123456789") == std::string::npos)
                    digits = false;
                if (!digits && !is_roman_numeral(token) && !is_number_word(token))
                    continue;
                while (tok_end < trimmed.size() && trimmed[tok_end] == ' ')
                    ++tok_end;
                if (tok_end == trimmed.size() || is_heading_separator(trimmed, tok_end) ||
                    (tok_end < trimmed.size() && std::isupper(static_cast<unsigned char>(trimmed[tok_end]))))
                {
                    // Avoid matching full prose sentences ending with a period.
                    if (last == '.' && tok_end < trimmed.size() && trimmed.size() - tok_end > 24)
                        continue;
                    return true;
                }
            }

            // 5. English named structural sections
            static const char *const named_sections[] = {
                "prologue", "epilogue", "interlude", "prelude", "introduction",
                "foreword", "preface", "afterword", "appendix", "side story", "extra"};
            for (const char *section : named_sections)
            {
                const std::size_t len = std::char_traits<char>::length(section);
                if (lower.compare(0, len, section) != 0)
                    continue;
                if (lower.size() == len)
                    return true;
                std::size_t pos = len;
                while (pos < trimmed.size() && trimmed[pos] == ' ')
                    ++pos;
                if (pos == trimmed.size())
                    return true;
                if (is_heading_separator(trimmed, pos))
                    return last != '.' || trimmed.size() <= 64;
                if (std::isdigit(static_cast<unsigned char>(trimmed[pos])))
                    return true;
            }
            return false;
        }

        std::size_t non_whitespace_bytes(const std::string &text, std::size_t begin, std::size_t end)
        {
            std::size_t count = 0;
            for (std::size_t i = begin; i < end && count < 32;)
            {
                const char c = text[i];
                if (c == ' ' || c == '\n' || c == '\r' || c == '\t')
                {
                    ++i;
                    continue;
                }
                if (i + 3 <= end && text.compare(i, 3, "\xe3\x80\x80") == 0)
                {
                    i += 3;
                    continue;
                }
                ++count;
                ++i;
            }
            return count;
        }

        // Keep each TXT chapter safely below wrap_text/layout_book's 100,000-line cap
        // even for dense CJK books or files with many short lines.
        constexpr std::size_t max_txt_chunk_bytes = 512 * 1024;
        constexpr std::size_t max_txt_chunk_lines = 40000;

        bool txt_span_oversized(const std::string &text, std::size_t begin, std::size_t end)
        {
            if (end <= begin)
                return false;
            if (end - begin > max_txt_chunk_bytes)
                return true;
            std::size_t lines = 0;
            for (std::size_t i = begin; i < end; ++i)
            {
                if (text[i] == '\n' && ++lines > max_txt_chunk_lines)
                    return true;
            }
            return false;
        }

        std::vector<std::pair<std::size_t, std::size_t>> split_txt_span(const std::string &text, std::size_t begin, std::size_t end)
        {
            std::vector<std::pair<std::size_t, std::size_t>> parts;
            std::size_t pos = begin;
            while (pos < end)
            {
                const std::size_t limit = std::min(end, pos + max_txt_chunk_bytes);
                std::size_t lines = 0;
                std::size_t last_nl = 0;
                std::size_t last_para = 0;
                std::size_t scan = pos;
                bool exceeded = false;
                while (scan < limit)
                {
                    if (text[scan] == '\n')
                    {
                        ++lines;
                        const std::size_t after = scan + 1;
                        last_nl = after;
                        if (scan > pos && text[scan - 1] == '\n')
                            last_para = after;
                        if (lines >= max_txt_chunk_lines)
                        {
                            exceeded = true;
                            break;
                        }
                    }
                    ++scan;
                }
                if (!exceeded && limit == end)
                {
                    parts.push_back({pos, end});
                    break;
                }
                const std::size_t half = pos + (limit - pos) / 2;
                std::size_t split = 0;
                if (last_para > half)
                    split = last_para;
                else if (last_nl > pos)
                    split = last_nl;
                else
                {
                    split = limit;
                    while (split > pos && (static_cast<unsigned char>(text[split]) & 0xc0) == 0x80)
                        --split;
                    if (split <= pos)
                        split = next_character(text, pos);
                }
                if (split > end)
                    split = end;
                parts.push_back({pos, split});
                pos = split;
            }
            return parts;
        }

        void append_split_chapter(std::vector<Chapter> &out, const std::string &text, const std::string &path,
                                  const std::string &base_title, std::size_t begin, std::size_t end,
                                  bool heading_first_line, bool generic_parts = false)
        {
            if (end <= begin)
                return;
            if (!txt_span_oversized(text, begin, end))
            {
                out.push_back({base_title, path, begin, end, heading_first_line});
                return;
            }
            const auto parts = split_txt_span(text, begin, end);
            for (std::size_t p = 0; p < parts.size(); ++p)
            {
                const std::string title = generic_parts
                                              ? "Part " + std::to_string(p + 1)
                                              : (p == 0 ? base_title : base_title + " (Part " + std::to_string(p + 1) + ")");
                out.push_back({title, path, parts[p].first, parts[p].second, p == 0 && heading_first_line});
            }
        }
    } // namespace

    std::vector<Chapter> detect_txt_chapters(const std::string &text, const std::string &path)
    {
        if (text.empty())
            return {};
        struct Candidate
        {
            std::size_t line_start, line_end;
            std::string title;
        };
        std::vector<Candidate> raw;
        for (std::size_t pos = 0; pos < text.size();)
        {
            const std::size_t nl = text.find('\n', pos);
            const std::size_t end = nl == std::string::npos ? text.size() : nl;
            std::size_t first = pos, last = end;
            while (first < last)
            {
                if (text[first] == ' ' || text[first] == '\t')
                    ++first;
                else if (first + 3 <= last && text.compare(first, 3, "\xe3\x80\x80") == 0)
                    first += 3;
                else
                    break;
            }
            while (last > first)
            {
                if (text[last - 1] == ' ' || text[last - 1] == '\t')
                    --last;
                else if (last >= first + 3 && text.compare(last - 3, 3, "\xe3\x80\x80") == 0)
                    last -= 3;
                else
                    break;
            }
            if (last > first && last - first <= 120)
            {
                std::string trimmed = text.substr(first, last - first);
                if (is_txt_chapter_heading(trimmed))
                    raw.push_back({pos, nl == std::string::npos ? end : nl + 1, std::move(trimmed)});
            }
            pos = nl == std::string::npos ? text.size() : nl + 1;
        }

        // Filter out TOC-like clusters where consecutive headings have < 16 non-whitespace body bytes.
        std::vector<Candidate> valid;
        valid.reserve(raw.size());
        for (std::size_t i = 0; i < raw.size(); ++i)
        {
            const std::size_t body_end = i + 1 < raw.size() ? raw[i + 1].line_start : text.size();
            if (non_whitespace_bytes(text, raw[i].line_end, body_end) >= 16)
                valid.push_back(raw[i]);
        }

        std::vector<Chapter> chapters;
        if (!valid.empty())
        {
            const bool has_front_matter = non_whitespace_bytes(text, 0, valid.front().line_start) >= 16;
            if (has_front_matter)
                append_split_chapter(chapters, text, path, "Opening", 0, valid.front().line_start, false);
            for (std::size_t i = 0; i < valid.size(); ++i)
            {
                const std::size_t begin = (!has_front_matter && i == 0) ? 0 : valid[i].line_start;
                const std::size_t end = i + 1 < valid.size() ? valid[i + 1].line_start : text.size();
                append_split_chapter(chapters, text, path, valid[i].title, begin, end, begin == valid[i].line_start);
            }
        }
        else if (txt_span_oversized(text, 0, text.size()))
        {
            append_split_chapter(chapters, text, path, "", 0, text.size(), false, true);
        }

        // Cap at max_chapters while guaranteeing 100% coverage through text.size()
        // and keeping the merged tail safely within chunk limits.
        if (chapters.size() > max_chapters)
        {
            std::size_t cut = max_chapters - 1;
            std::vector<std::pair<std::size_t, std::size_t>> tail_parts;
            for (;;)
            {
                tail_parts = split_txt_span(text, chapters[cut].begin, text.size());
                if (cut + tail_parts.size() <= max_chapters || cut == 0)
                    break;
                const std::size_t overflow = (cut + tail_parts.size()) - max_chapters;
                cut = overflow < cut ? cut - overflow : 0;
            }
            const std::string base_title = chapters[cut].title;
            const bool first_heading = chapters[cut].heading_first_line;
            chapters.resize(cut);
            for (std::size_t p = 0; p < tail_parts.size() && chapters.size() < max_chapters; ++p)
            {
                const bool last_slot = chapters.size() + 1 == max_chapters;
                const std::size_t part_end = last_slot ? text.size() : tail_parts[p].second;
                const std::string title = p == 0 ? base_title : base_title + " (Part " + std::to_string(p + 1) + ")";
                chapters.push_back({title, path, tail_parts[p].first, part_end, p == 0 && first_heading});
            }
        }

        if (chapters.size() < 2)
            return {};
        return chapters;
    }

    bool migrate_txt_progress(const Publication &publication, Progress &progress)
    {
        if (publication.epub || publication.online || publication.chapters.size() < 2)
            return false;
        const auto &chapters = publication.chapters;
        const std::size_t total_size = chapters.back().end;
        if (!total_size)
            return false;
        const auto remap = [&](std::size_t &chap, std::size_t &off) -> bool
        {
            if (chap != 0 || off < chapters[0].end || off >= total_size)
                return false;
            for (std::size_t i = 1; i < chapters.size(); ++i)
            {
                if (off >= chapters[i].begin && off < chapters[i].end)
                {
                    chap = i;
                    off -= chapters[i].begin;
                    return true;
                }
            }
            return false;
        };
        bool changed = remap(progress.chapter, progress.offset);
        if (progress.has_bookmark)
            changed = remap(progress.bookmark_chapter, progress.bookmark) || changed;
        for (auto &mark : progress.other_bookmarks)
            changed = remap(mark.chapter, mark.offset) || changed;
        return changed;
    }

    std::uint64_t AnnotationStore::add(Annotation entry)
    {
        if (items.size() >= max_annotations || entry.end <= entry.begin)
            return 0;
        entry.color = std::max(0, std::min(highlight_color_count - 1, entry.color));
        if (entry.quote.size() > max_annotation_quote_bytes)
            entry.quote = extract_excerpt(entry.quote, 0, entry.quote.size(), max_annotation_quote_bytes);
        if (entry.note.size() > max_annotation_note_bytes)
            entry.note = extract_excerpt(entry.note, 0, entry.note.size(), max_annotation_note_bytes);
        if (!entry.id)
            entry.id = next_id++;
        else if (entry.id >= next_id)
            next_id = entry.id + 1;
        const std::uint64_t assigned = entry.id;
        items.push_back(std::move(entry));
        return assigned;
    }

    Annotation *AnnotationStore::find(std::uint64_t id)
    {
        for (auto &item : items)
            if (item.id == id)
                return &item;
        return nullptr;
    }

    const Annotation *AnnotationStore::find(std::uint64_t id) const
    {
        for (const auto &item : items)
            if (item.id == id)
                return &item;
        return nullptr;
    }

    bool AnnotationStore::remove(std::uint64_t id)
    {
        const auto before = items.size();
        items.erase(std::remove_if(items.begin(), items.end(), [&](const Annotation &a)
                                   { return a.id == id; }),
                    items.end());
        return items.size() != before;
    }

    std::string annotations_path(const std::string &directory, const std::string &filename)
    {
        std::string p = progress_path(directory, filename);
        if (p.size() >= 4 && p.compare(p.size() - 4, 4, ".pos") == 0)
            p.replace(p.size() - 4, 4, ".ann");
        else
            p += ".ann";
        return p;
    }

    AnnotationStore load_annotations(const std::string &path)
    {
        std::ifstream input(path);
        std::string magic;
        std::uint64_t next_id = 1;
        std::size_t count = 0;
        if (!(input >> magic >> next_id >> count) || magic != "NRA1" || count > max_annotations)
            return {};
        AnnotationStore store;
        store.next_id = std::max<std::uint64_t>(1, next_id);
        store.items.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            Annotation a;
            std::uint64_t chapter = 0, begin = 0, end = 0;
            if (!(input >> a.id >> chapter >> begin >> end >> a.color >> a.created_at >>
                  std::quoted(a.chapter_id) >> std::quoted(a.quote) >> std::quoted(a.note)))
                return {};
            if (a.id == 0 || chapter >= 20000 || begin > max_book_bytes * 4 || end > max_book_bytes * 4 ||
                end <= begin || a.chapter_id.size() > 1024 ||
                a.quote.size() > max_annotation_quote_bytes + 8 ||
                a.note.size() > max_annotation_note_bytes + 8 ||
                a.created_at > UINT64_C(32503680000))
                return {};
            a.chapter = static_cast<std::size_t>(chapter);
            a.begin = static_cast<std::size_t>(begin);
            a.end = static_cast<std::size_t>(end);
            a.color = std::max(0, std::min(highlight_color_count - 1, a.color));
            if (a.id >= store.next_id)
                store.next_id = a.id + 1;
            store.items.push_back(std::move(a));
        }
        return store;
    }

    bool save_annotations(const std::string &path, const AnnotationStore &store)
    {
        std::ostringstream output;
        const std::size_t count = std::min(store.items.size(), max_annotations);
        output << "NRA1\n"
               << std::max<std::uint64_t>(1, store.next_id) << ' ' << count << '\n';
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto &a = store.items[i];
            std::string clean_quote = a.quote;
            std::string clean_note = a.note;
            for (char &c : clean_quote)
                if (c == '\r' || c == '\n')
                    c = ' ';
            for (char &c : clean_note)
                if (c == '\r' || c == '\n')
                    c = ' ';
            output << a.id << ' ' << a.chapter << ' ' << a.begin << ' ' << a.end << ' '
                   << std::max(0, std::min(highlight_color_count - 1, a.color)) << ' '
                   << a.created_at << ' '
                   << std::quoted(a.chapter_id) << ' '
                   << std::quoted(clean_quote) << ' '
                   << std::quoted(clean_note) << '\n';
        }
        return detail::atomic_write(path, output.str());
    }

    void restore_annotations(const Publication &publication, AnnotationStore &store)
    {
        if (publication.chapters.empty())
            return;
        for (auto &a : store.items)
        {
            if (publication.online && !a.chapter_id.empty())
            {
                for (std::size_t i = 0; i < publication.chapters.size(); ++i)
                {
                    if (publication.chapters[i].path == a.chapter_id)
                    {
                        a.chapter = i;
                        break;
                    }
                }
            }
            if (a.chapter >= publication.chapters.size())
                a.chapter = publication.chapters.size() - 1;
        }
    }

    std::string extract_excerpt(const std::string &text, std::size_t begin, std::size_t end, std::size_t max_bytes)
    {
        if (begin >= text.size() || end <= begin)
            return {};
        end = std::min(end, text.size());
        std::string raw;
        raw.reserve(std::min(end - begin, max_bytes));
        bool prev_space = true;
        for (std::size_t i = begin; i < end;)
        {
            const unsigned char ch = static_cast<unsigned char>(text[i]);
            if (ch == '\n' || ch == '\r' || ch == '\t' || ch == ' ')
            {
                if (!prev_space && raw.size() + 1 <= max_bytes)
                    raw += ' ';
                prev_space = true;
                ++i;
                continue;
            }
            const std::size_t next = next_cluster(text, i);
            const std::size_t len = next - i;
            if (raw.size() + len > max_bytes)
            {
                if (raw.size() >= 3 && max_bytes >= 3)
                {
                    while (!raw.empty() && raw.size() + 3 > max_bytes)
                    {
                        raw.pop_back();
                        while (!raw.empty() && (static_cast<unsigned char>(raw.back()) & 0xc0) == 0x80)
                            raw.pop_back();
                    }
                    while (!raw.empty() && raw.back() == ' ')
                        raw.pop_back();
                    raw += "...";
                }
                break;
            }
            raw.append(text, i, len);
            prev_space = false;
            i = next;
        }
        while (!raw.empty() && raw.back() == ' ')
            raw.pop_back();
        return raw;
    }

    namespace
    {
        bool is_sentence_terminator(unsigned cp)
        {
            return cp == '.' || cp == '!' || cp == '?' || cp == 0x3002 || cp == 0xff01 || cp == 0xff1f;
        }

        std::size_t utf8_floor(const std::string &text, std::size_t pos)
        {
            if (pos >= text.size())
                return text.size();
            while (pos > 0 && (static_cast<unsigned char>(text[pos]) & 0xc0) == 0x80)
                --pos;
            return pos;
        }

        std::size_t prev_char(const std::string &text, std::size_t pos)
        {
            if (pos == 0)
                return 0;
            --pos;
            while (pos > 0 && (static_cast<unsigned char>(text[pos]) & 0xc0) == 0x80)
                --pos;
            return pos;
        }
    } // namespace

    std::pair<std::size_t, std::size_t> sentence_bounds_at(const std::string &text, std::size_t offset)
    {
        if (text.empty())
            return {0, 0};
        std::size_t pos = utf8_floor(text, std::min(offset, text.size() - 1));
        while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\n'))
            ++pos;
        if (pos >= text.size())
        {
            pos = utf8_floor(text, std::min(offset, text.size() - 1));
            while (pos > 0 && (text[pos] == ' ' || text[pos] == '\n'))
                pos = prev_char(text, pos);
        }
        // Scan backward for paragraph break or sentence terminator.
        std::size_t begin = pos;
        while (begin > 0)
        {
            const std::size_t p = prev_char(text, begin);
            const unsigned cp = codepoint(text, p);
            if (cp == '\n')
                break;
            if (is_sentence_terminator(cp) && begin < pos)
                break;
            begin = p;
        }
        while (begin < text.size() && (text[begin] == ' ' || text[begin] == '\n'))
            ++begin;
        // Scan forward for sentence terminator or newline (capped at 360 bytes).
        std::size_t end = std::max(begin, pos);
        const std::size_t limit = std::min(text.size(), begin + 360);
        while (end < limit)
        {
            const unsigned cp = codepoint(text, end);
            if (cp == '\n')
                break;
            const std::size_t next = next_cluster(text, end);
            end = next;
            if (is_sentence_terminator(cp))
                break;
        }
        while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\n'))
            --end;
        if (end <= begin && begin < text.size())
            end = next_cluster(text, begin);
        return {begin, end};
    }

    std::size_t step_word_boundary(const std::string &text, std::size_t offset, bool forward)
    {
        if (text.empty())
            return 0;
        offset = utf8_floor(text, std::min(offset, text.size()));
        if (forward)
        {
            if (offset >= text.size())
                return text.size();
            const unsigned first = codepoint(text, offset);
            if (east_asian(first))
                return next_cluster(text, offset);
            std::size_t p = offset;
            while (p < text.size() && (text[p] == ' ' || text[p] == '\n'))
                ++p;
            while (p < text.size() && text[p] != ' ' && text[p] != '\n')
            {
                const unsigned cp = codepoint(text, p);
                if (east_asian(cp))
                {
                    if (p == offset)
                        return next_cluster(text, p);
                    break;
                }
                p = next_cluster(text, p);
            }
            return p;
        }
        else
        {
            if (offset == 0)
                return 0;
            std::size_t p = prev_char(text, offset);
            while (p > 0 && (text[p] == ' ' || text[p] == '\n'))
                p = prev_char(text, p);
            const unsigned last = codepoint(text, p);
            if (east_asian(last))
                return p;
            while (p > 0)
            {
                const std::size_t prev = prev_char(text, p);
                const unsigned cp = codepoint(text, prev);
                if (cp == ' ' || cp == '\n' || east_asian(cp))
                    break;
                p = prev;
            }
            return p;
        }
    }

} // namespace reader
