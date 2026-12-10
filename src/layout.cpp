#include "reader.hpp"
#include "performance.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace reader
{
    std::size_t layout_page_end(const std::vector<LayoutBlock> &blocks, std::size_t start, int page_height)
    {
        int height = 0;
        auto end = start;
        while (end < blocks.size())
        {
            const auto &block = blocks[end];
            if (end > start && (block.standalone || height + block.height > page_height))
                break;
            height += block.height;
            ++end;
            if (block.standalone)
                break;
        }
        return end;
    }

    std::size_t block_at_offset(const std::vector<LayoutBlock> &blocks, std::size_t offset)
    {
        const auto found = std::upper_bound(blocks.begin(), blocks.end(), offset,
                                            [](std::size_t position, const LayoutBlock &block)
                                            { return position < block.offset; });
        return found == blocks.begin() ? 0 : static_cast<std::size_t>(found - blocks.begin() - 1);
    }

    std::size_t previous_page_start(const std::vector<std::size_t> &pages, std::size_t start)
    {
        const auto found = std::lower_bound(pages.begin(), pages.end(), start);
        return found == pages.begin() ? 0 : *(found - 1);
    }

    ChapterLayout layout_book(const Book &book, int width, int page_height, int line_height, const Measure &measure,
                              perf::LayoutWork *work, const LayoutOptions &options,
                              const std::atomic<bool> *cancel)
    {
        return layout_book(book, width, page_height, line_height,
                           [&](const std::string &source, std::size_t begin, std::size_t end, bool)
                           { return measure(source.substr(begin, end - begin)); }, work, options, cancel);
    }

    ChapterLayout layout_book(const Book &book, int width, int page_height, int line_height, const LineMeasure &measure,
                              perf::LayoutWork *work, const LayoutOptions &options,
                              const std::atomic<bool> *cancel)
    {
        const perf::Scope timing(perf::Event::Layout);
#ifdef NOVELREADER_PROFILE
        const perf::Duration layout_time(work ? &work->total_us : nullptr);
        LineMeasure timed_measure;
        if (work)
            timed_measure = [&](const std::string &value, std::size_t begin, std::size_t end, bool first)
            {
                ++work->measure_calls;
                work->measured_bytes += end - begin;
                const perf::Duration duration(&work->measure_us);
                return measure(value, begin, end, first);
            };
        const LineMeasure &measure_width = work ? timed_measure : measure;
#else
        (void)work;
        const LineMeasure &measure_width = measure;
#endif
        if (width <= 0 || width > 4096 || page_height < 24 || page_height > 4096 || line_height <= 0 || line_height > page_height)
            throw std::invalid_argument("Invalid reader layout dimensions");
        ChapterLayout result;
        auto &blocks = result.blocks;
        const auto append = [&](LayoutBlock block)
        {
            if (blocks.size() >= 100000)
                throw std::length_error("Too many display blocks");
            blocks.push_back(std::move(block));
        };
        const auto text = [&](std::size_t begin, std::size_t end, bool after_image)
        {
            // Images are paragraph blocks. Ignore only whitespace separating them
            // from text, keeping all original byte positions for save compatibility.
            if (after_image)
                while (begin < end && (book.text[begin] == '\n' || book.text[begin] == ' '))
                    ++begin;
            if (begin == end)
                return;
            const auto lines = [&]
            {
                const perf::Duration wrap_time(work ? &work->wrap_us : nullptr);
                return wrap_text(book.text.substr(begin, end - begin), width, measure_width, options, &book.styles, begin, cancel);
            }();
            const int blank_height = options.paragraph_spacing == 0 ? std::max(4, line_height / 3)
                                     : options.paragraph_spacing == 2 ? std::min(page_height, line_height * 3 / 2)
                                                                      : line_height;
            const int single_nl_extra = options.paragraph_spacing == 2 ? std::max(2, line_height * 2 / 5) : 0;
            for (std::size_t li = 0; li < lines.size(); ++li)
            {
                const auto &line = lines[li];
                int h = line.text.empty() ? blank_height : line_height;
                if (!line.text.empty() && line.paragraph_end && single_nl_extra > 0 &&
                    li + 1 < lines.size() && !lines[li + 1].text.empty())
                    h = std::min(page_height, h + single_nl_extra);
                LayoutBlock block{begin + line.offset, line.text, h};
                block.indent = line.indent;
                block.justify = line.justify;
                append(std::move(block));
            }
        };
        std::size_t cursor = 0;
        bool after_image = false;
        for (std::size_t i = 0; i < book.illustrations.size(); ++i)
        {
            if (cancel && cancel->load(std::memory_order_relaxed))
                throw LayoutCanceled{};
            const auto &image = book.illustrations[i];
            if (image.offset < cursor || image.end <= image.offset || image.end > book.text.size())
                throw std::invalid_argument("Invalid illustration anchor");
            text(cursor, image.offset, after_image);
            // Trailing blank lines need not occupy an otherwise empty image page.
            while (!blocks.empty() && blocks.back().illustration == no_illustration && blocks.back().text.empty())
                blocks.pop_back();
            LayoutBlock block{image.offset, "", std::min(page_height, line_height * 2), i};
            if (image.width && image.height)
            {
                const auto scale = std::min(1.0, std::min(static_cast<double>(width) / image.width,
                                                          static_cast<double>(page_height - 12) / image.height));
                block.image_width = std::max(1, static_cast<int>(std::floor(image.width * scale)));
                block.image_height = std::max(1, static_cast<int>(std::floor(image.height * scale)));
                block.height = block.image_height + 12;
                block.standalone = block.height > page_height * 2 / 3;
                if (block.standalone)
                    block.height = page_height;
            }
            append(std::move(block));
            cursor = image.end;
            after_image = true;
        }
        text(cursor, book.text.size(), after_image);
        if (blocks.empty())
            append({0, "", line_height});
        for (std::size_t at = 0; at < blocks.size();)
        {
            if (cancel && (result.pages.size() & 63u) == 0 && cancel->load(std::memory_order_relaxed))
                throw LayoutCanceled{};
            result.pages.push_back(at);
            at = layout_page_end(blocks, at, page_height);
        }
        return result;
    }
} // namespace reader
