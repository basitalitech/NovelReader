#pragma once

#include "reader.hpp"
#include <memory>
#include <string>
#include <vector>
#include <vita2d.h>

namespace reader
{
    enum class FontRole
    {
        Interface,
        Heading,
        Serif,
        Sans,
        System,
        Custom
    };

    enum class FontStyle : unsigned
    {
        Regular = 0,
        Italic = 1,
        Bold = 2,
        BoldItalic = 3
    };

    struct CustomFontFamily
    {
        std::string name;
        std::string regular, bold, italic, bold_italic;
        bool operator==(const CustomFontFamily &other) const
        {
            return name == other.name && regular == other.regular && bold == other.bold &&
                   italic == other.italic && bold_italic == other.bold_italic;
        }
        bool operator!=(const CustomFontFamily &other) const { return !(*this == other); }
    };

    struct FontMeasureSpec
    {
        FontRole role = FontRole::Serif;
        FontStyle style = FontStyle::Regular;
        unsigned pixels = 26;
        CustomFontFamily custom_family;
    };

    // Independent CPU-only font measurer owning its own FreeType library so
    // off-thread chapter layout/reflow never contends with main-thread drawing.
    class FontMeasurer
    {
    public:
        FontMeasurer();
        ~FontMeasurer();
        FontMeasurer(const FontMeasurer &) = delete;
        FontMeasurer &operator=(const FontMeasurer &) = delete;
        LineMeasure line_measure(const FontMeasureSpec &spec);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
        friend class VitaFonts;
        explicit FontMeasurer(std::unique_ptr<Impl> impl);
    };

    // All measurement and drawing share the same glyph fallback and pixel sizes.
    class VitaFonts
    {
    public:
        explicit VitaFonts(vita2d_pgf *system,
                           std::string custom_fonts_dir = "ux0:data/NovelReader/fonts");
        ~VitaFonts();
        // Release evicted textures after vita2d_wait_rendering_done().
        void finish_frame() const;
        int width(FontRole role, unsigned pixels, const std::string &text,
                  FontStyle style = FontStyle::Regular) const;
        LineMeasure line_measure(FontRole role, unsigned pixels,
                                 FontStyle style = FontStyle::Regular) const;
        void draw(FontRole role, unsigned pixels, int x, int y, unsigned color,
                  const std::string &text, FontStyle style = FontStyle::Regular) const;
        // Heading labels additionally use native FreeType kerning.
        int title_width(unsigned pixels, const std::string &text) const;
        void draw_title(unsigned pixels, int x, int y, unsigned color,
                        const std::string &text) const;
        bool complete() const;
        const std::vector<CustomFontFamily> &custom_fonts() const;
        bool select_custom_font(const std::string &name);
        std::string active_custom_font() const;
        FontMeasureSpec measure_spec(FontRole role, unsigned pixels,
                                     FontStyle style = FontStyle::Regular) const;
        std::unique_ptr<FontMeasurer> create_measurer() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
        friend class FontMeasurer;
    };
} // namespace reader
