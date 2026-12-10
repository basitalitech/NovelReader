#include "vita_fonts.hpp"
#include "performance.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_ADVANCES_H
#include FT_SYNTHESIS_H
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <unordered_map>
#include <vector>
#ifdef __vita__
#include "firmware_fonts.hpp"
#include <psp2/io/dirent.h>
#else
#include <dirent.h>
#endif

namespace reader
{
    namespace
    {
        bool ends_with_icase(const std::string &name, const char *suffix)
        {
            const std::size_t slen = std::strlen(suffix);
            if (name.size() < slen)
                return false;
            for (std::size_t i = 0; i < slen; ++i)
                if (std::tolower(static_cast<unsigned char>(name[name.size() - slen + i])) !=
                    std::tolower(static_cast<unsigned char>(suffix[i])))
                    return false;
            return true;
        }

        bool is_fallback_filename(const std::string &name)
        {
            std::string lower = name;
            for (auto &c : lower)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return lower == "fallback.ttf" || lower == "fallback.otf";
        }

        std::string family_name_from_filename(const std::string &filename)
        {
            std::string stem = filename;
            if (stem.size() > 4)
                stem.resize(stem.size() - 4);
            std::replace(stem.begin(), stem.end(), '_', ' ');
            static const char *const suffixes[] = {
                "-BoldItalic", "-BoldOblique", " Bold Italic",
                "-Regular", "-Bold", "-Italic", "-Oblique",
                " Regular", " Bold", " Italic"};
            for (const char *sfx : suffixes)
            {
                if (ends_with_icase(stem, sfx) && stem.size() > std::strlen(sfx))
                {
                    stem.resize(stem.size() - std::strlen(sfx));
                    break;
                }
            }
            return stem.empty() ? "Custom" : stem;
        }

        std::vector<std::string> list_font_files(const std::string &directory)
        {
            std::vector<std::string> files;
            if (directory.empty())
                return files;
#ifdef __vita__
            const int dir = sceIoDopen(directory.c_str());
            if (dir < 0)
                return files;
            SceIoDirent entry{};
            while (files.size() < 32 && sceIoDread(dir, &entry) > 0)
            {
                const std::string name = entry.d_name;
                if (name.empty() || name[0] == '.' || is_fallback_filename(name))
                    continue;
                if (ends_with_icase(name, ".ttf") || ends_with_icase(name, ".otf"))
                    files.push_back(name);
            }
            sceIoDclose(dir);
#else
            DIR *dir = opendir(directory.c_str());
            if (!dir)
                return files;
            while (files.size() < 32)
            {
                const auto *entry = readdir(dir);
                if (!entry)
                    break;
                const std::string name = entry->d_name;
                if (name.empty() || name[0] == '.' || is_fallback_filename(name))
                    continue;
                if (ends_with_icase(name, ".ttf") || ends_with_icase(name, ".otf"))
                    files.push_back(name);
            }
            closedir(dir);
#endif
            std::sort(files.begin(), files.end());
            return files;
        }
    } // namespace

    struct VitaFonts::Impl
    {
        // Face slots:
        // 0: SourceSans3-Regular (UI), 1: SourceSans3-Semibold (Heading)
        // 2..5: Literata (Regular, Italic, Bold, BoldItalic)
        // 6..9: Atkinson (Regular, Italic, Bold, BoldItalic)
        // 10..13: Active Custom font (Regular, Italic, Bold, BoldItalic)
        // 14: Optional user fallback (fallback.ttf / fallback.otf)
        // 15..18: Lazy Vita firmware PVF (ltn0, jpn0, kr0, cn0)
        static constexpr unsigned ui_face = 0;
        static constexpr unsigned heading_face = 1;
        static constexpr unsigned serif_base = 2;
        static constexpr unsigned sans_base = 6;
        static constexpr unsigned custom_base = 10;
        static constexpr unsigned fallback_face = 14;
        static constexpr unsigned pvf_ltn = 15;
        static constexpr unsigned pvf_jpn = 16;
        static constexpr unsigned pvf_kr = 17;
        static constexpr unsigned pvf_cn = 18;
        static constexpr std::size_t face_count = 19;

        struct Face
        {
            mutable FT_Face coverage = nullptr;
            std::string path;
            std::string alt_path;
            bool lazy = false;
            mutable bool tried = false;
            mutable unsigned active_pixels = 0;
            mutable unsigned bmp_pixels = 0;
            mutable std::vector<std::int16_t> bmp_advances;
            mutable std::unordered_map<std::uint64_t, int> advances;

            void reset(const std::string &new_path = {}, const std::string &new_alt = {}, bool is_lazy = true)
            {
                if (coverage)
                {
                    FT_Done_Face(coverage);
                    coverage = nullptr;
                }
                path = new_path;
                alt_path = new_alt;
                lazy = is_lazy;
                tried = false;
                active_pixels = 0;
                bmp_pixels = 0;
                bmp_advances.clear();
                advances.clear();
            }

            bool ensure_open(FT_Library library) const
            {
                if (coverage)
                    return true;
                if (!library || tried || (path.empty() && alt_path.empty()))
                    return false;
                tried = true;
                const std::string *candidates[] = {&path, &alt_path};
                for (const std::string *candidate : candidates)
                {
                    if (!candidate || candidate->empty())
                        continue;
                    FT_Face opened = nullptr;
                    if (!FT_New_Face(library, candidate->c_str(), 0, &opened))
                    {
                        if (!FT_Select_Charmap(opened, FT_ENCODING_UNICODE))
                        {
                            coverage = opened;
                            return true;
                        }
                        FT_Done_Face(opened);
                    }
                }
                return false;
            }

            bool set_pixel_size(unsigned pixels) const
            {
                if (!coverage || !pixels)
                    return false;
                if (active_pixels == pixels)
                    return true;
                if (FT_Set_Pixel_Sizes(coverage, 0, pixels))
                    return false;
                active_pixels = pixels;
                return true;
            }

            int advance(unsigned pixels, std::uint32_t code, unsigned glyph = 0, unsigned synth = 0) const
            {
                const int bold_extra = (synth & 1u) ? 1 : 0;
                if (code <= 0xffff && pixels)
                {
                    if (bmp_pixels == pixels && !bmp_advances.empty())
                    {
                        const auto cached = bmp_advances[code];
                        if (cached >= 0)
                            return cached + bold_extra;
                    }
                    else if (!bmp_pixels)
                    {
                        bmp_pixels = pixels;
                        bmp_advances.assign(65536, -1);
                    }
                }
                const std::uint64_t key = (static_cast<std::uint64_t>(pixels) << 32) | code;
                const bool use_bmp = code <= 0xffff && bmp_pixels == pixels && !bmp_advances.empty();
                if (!use_bmp)
                {
                    const auto found = advances.find(key);
                    if (found != advances.end())
                        return found->second + bold_extra;
                }
                int result = 0;
                if (set_pixel_size(pixels))
                {
                    const unsigned index = glyph ? glyph : FT_Get_Char_Index(coverage, code);
                    FT_Fixed fixed_advance = 0;
                    if (!FT_Get_Advance(coverage, index, FT_LOAD_NO_HINTING, &fixed_advance))
                        result = fixed_advance > 0 ? static_cast<int>((fixed_advance + 0x8000) >> 16) : 0;
                    else if (!FT_Load_Glyph(coverage, index, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT))
                        result = coverage->glyph->advance.x > 0 ? static_cast<int>((coverage->glyph->advance.x + 32) >> 6) : 0;
                }
                if (use_bmp)
                {
                    if (result <= 32767)
                        bmp_advances[code] = static_cast<std::int16_t>(result);
                }
                else
                {
                    if (advances.size() >= 8192)
                    {
                        advances.clear();
                        if (code <= 0xffff && pixels)
                        {
                            bmp_pixels = pixels;
                            bmp_advances.assign(65536, -1);
                            if (result <= 32767)
                                bmp_advances[code] = static_cast<std::int16_t>(result);
                            return result + bold_extra;
                        }
                    }
                    advances.emplace(key, result);
                }
                return result + bold_extra;
            }
        };

        FT_Library library = nullptr;
        vita2d_pgf *system;
#ifdef __vita__
        FirmwareFonts firmware;
#endif
        std::array<Face, face_count> faces{};
        std::vector<CustomFontFamily> custom_families;
        std::string active_custom;

        struct TextureDeleter
        {
            void operator()(vita2d_texture *texture) const { vita2d_free_texture(texture); }
        };
        using Texture = std::unique_ptr<vita2d_texture, TextureDeleter>;

        struct Title
        {
            std::string text;
            unsigned pixels;
            int left, top;
            Texture texture;
            unsigned face = heading_face;
        };

        struct AtlasPage
        {
            Texture texture;
            unsigned id = 0, x = 0, y = 0, row_height = 0;
        };
        struct AtlasGlyph
        {
            unsigned page = 0;
            unsigned short x = 0, y = 0, width = 0, height = 0;
            short left = 0, top = 0;
            bool empty = true;
        };
        static constexpr unsigned atlas_size = 512;
        static constexpr unsigned atlas_pad = 1;
        static constexpr std::size_t atlas_max_pages = 6;

        mutable std::deque<Title> titles;
        mutable std::vector<AtlasPage> atlas_pages;
        mutable std::unordered_map<std::uint64_t, AtlasGlyph> atlas_glyphs;
        mutable unsigned next_atlas_page = 0;
        mutable std::vector<Texture> retired;
        mutable std::map<std::pair<unsigned, std::string>, int> title_widths;
        mutable std::map<std::pair<unsigned, std::string>, int> system_widths;
        // 6 roles x 4 styles = 24 lazy-allocated BMP route tables.
        // Entry: -2 uncached, -1 legacy PGF, >= 0 encodes (synth << 8) | face_index.
        mutable std::array<std::vector<std::int16_t>, 24> bmp_routes;
        mutable std::unordered_map<std::uint64_t, int> extra_routes;

        static std::array<unsigned, 4> pvf_order(std::uint32_t code)
        {
            if ((code >= 0xac00 && code <= 0xd7af) || (code >= 0x1100 && code <= 0x11ff) ||
                (code >= 0x3130 && code <= 0x318f))
                return {{pvf_kr, pvf_cn, pvf_jpn, pvf_ltn}};
            if ((code >= 0x3040 && code <= 0x30ff) || (code >= 0x31f0 && code <= 0x31ff))
                return {{pvf_jpn, pvf_cn, pvf_kr, pvf_ltn}};
            if ((code >= 0x2e80 && code <= 0x303f) || (code >= 0x3100 && code <= 0x9fff) ||
                (code >= 0xf900 && code <= 0xfaff) || (code >= 0xfe30 && code <= 0xfe4f) ||
                (code >= 0xff00 && code <= 0xffef) || (code >= 0x20000 && code <= 0x323af))
                return {{pvf_cn, pvf_jpn, pvf_kr, pvf_ltn}};
            return {{pvf_ltn, pvf_cn, pvf_jpn, pvf_kr}};
        }

        struct Spec
        {
            const char *path;
            const char *alt_path;
            bool lazy;
        };
        static const std::array<Spec, face_count> &default_specs()
        {
            static const std::array<Spec, face_count> specs = {{
                {"app0:/fonts/SourceSans3-Regular.ttf", nullptr, false},
                {"app0:/fonts/SourceSans3-Semibold.ttf", nullptr, false},
                {"app0:/fonts/Literata-Regular.ttf", nullptr, false},
                {"app0:/fonts/Literata-Italic.ttf", nullptr, true},
                {"app0:/fonts/Literata-Bold.ttf", nullptr, true},
                {"app0:/fonts/Literata-BoldItalic.ttf", nullptr, true},
                {"app0:/fonts/AtkinsonHyperlegibleNext-Regular.ttf", nullptr, false},
                {"app0:/fonts/AtkinsonHyperlegibleNext-Italic.ttf", nullptr, true},
                {"app0:/fonts/AtkinsonHyperlegibleNext-Bold.ttf", nullptr, true},
                {"app0:/fonts/AtkinsonHyperlegibleNext-BoldItalic.ttf", nullptr, true},
                {nullptr, nullptr, true},
                {nullptr, nullptr, true},
                {nullptr, nullptr, true},
                {nullptr, nullptr, true},
                {"ux0:data/NovelReader/fonts/fallback.ttf", "ux0:data/NovelReader/fonts/fallback.otf", false},
                {"sa0:data/font/pvf/ltn0.pvf", nullptr, true},
                {"sa0:data/font/pvf/jpn0.pvf", nullptr, true},
                {"sa0:data/font/pvf/kr0.pvf", nullptr, true},
                {"sa0:data/font/pvf/cn0.pvf", nullptr, true}}};
            return specs;
        }

        static int route_face_in(FT_Library lib, const std::array<Face, face_count> &face_set,
                                 std::array<std::vector<std::int16_t>, 24> &routes,
                                 std::unordered_map<std::uint64_t, int> &extra,
                                 FontRole role, FontStyle style, std::uint32_t code, unsigned &glyph_out)
        {
            glyph_out = 0;
            const unsigned style_bits = static_cast<unsigned>(style) & 3u;
            const std::size_t slot = static_cast<std::size_t>(role) * 4u + style_bits;
            if (code <= 0xffff)
            {
                auto &table = routes[slot];
                if (!table.empty() && table[code] != -2)
                    return table[code];
            }
            else
            {
                const std::uint64_t key = (static_cast<std::uint64_t>(slot) << 32) | code;
                const auto found = extra.find(key);
                if (found != extra.end())
                    return found->second;
            }

            const unsigned want_synth = ((style_bits & 2u) ? 1u : 0u) | ((style_bits & 1u) ? 2u : 0u);
            int selected = -1;
            const auto try_face = [&](unsigned idx, unsigned synth) -> bool
            {
                if (face_set[idx].ensure_open(lib))
                {
                    const unsigned g = FT_Get_Char_Index(face_set[idx].coverage, code);
                    if (g)
                    {
                        selected = static_cast<int>((synth << 8) | idx);
                        glyph_out = g;
                        return true;
                    }
                }
                return false;
            };
            const auto try_family = [&](unsigned base) -> bool
            {
                if (style_bits == 0)
                    return try_face(base, 0);
                if (style_bits == 1) // Italic
                    return try_face(base + 1, 0) || try_face(base, 2u);
                if (style_bits == 2) // Bold
                    return try_face(base + 2, 0) || try_face(base, 1u);
                // BoldItalic (3): prefer true BoldItalic, then Bold+Oblique, Italic+Embolden, Regular+Both.
                return try_face(base + 3, 0) || try_face(base + 2, 2u) ||
                       try_face(base + 1, 1u) || try_face(base, 3u);
            };

            const auto pvf = pvf_order(code);
            if (role == FontRole::System)
            {
                const unsigned candidates[] = {pvf[0], pvf[1], pvf[2], pvf[3], fallback_face};
                for (const auto candidate : candidates)
                    if (try_face(candidate, want_synth))
                        break;
            }
            else
            {
                bool matched = false;
                if (role == FontRole::Custom)
                    matched = try_family(custom_base);
                else if (role == FontRole::Serif)
                    matched = try_family(serif_base);
                else if (role == FontRole::Sans)
                    matched = try_family(sans_base);
                else if (role == FontRole::Heading)
                    matched = try_face(heading_face, (style_bits & 1u) ? 2u : 0u);
                else
                    matched = try_face(ui_face, want_synth);

                if (!matched)
                {
                    const unsigned fallbacks[] = {ui_face, serif_base, sans_base, heading_face,
                                                  fallback_face, pvf[0], pvf[1], pvf[2], pvf[3]};
                    for (const auto candidate : fallbacks)
                    {
                        if (try_face(candidate, want_synth))
                            break;
                    }
                }
            }

            if (code <= 0xffff)
            {
                auto &table = routes[slot];
                if (table.empty())
                    table.assign(65536, -2);
                table[code] = static_cast<std::int16_t>(selected);
            }
            else
            {
                const std::uint64_t key = (static_cast<std::uint64_t>(slot) << 32) | code;
                if (extra.size() >= 2048)
                    extra.clear();
                extra.emplace(key, selected);
            }
            return selected;
        }

        // Returns encoded (synth << 8) | face_index, or -1 for firmware/PGF fallback.
        // synth bits: bit 0 = embolden (Bold), bit 1 = oblique (Italic).
        int route_face(FontRole role, FontStyle style, std::uint32_t code, unsigned &glyph_out) const
        {
            return route_face_in(library, faces, bmp_routes, extra_routes, role, style, code, glyph_out);
        }

        void draw_glyph(unsigned face_index, unsigned synth, unsigned pixels, std::uint32_t code, unsigned glyph_index,
                        int x, int y, unsigned color) const
        {
            const auto &face = faces[face_index];
            if (!face.coverage || !pixels)
                return;
            if (!glyph_index)
                glyph_index = FT_Get_Char_Index(face.coverage, code);
            if (!glyph_index)
                return;
            const std::uint64_t key = (static_cast<std::uint64_t>(face_index) << 50) |
                                      (static_cast<std::uint64_t>(synth & 3u) << 48) |
                                      (static_cast<std::uint64_t>(pixels & 0xffffu) << 32) | glyph_index;
            auto found = atlas_glyphs.find(key);
            if (found == atlas_glyphs.end())
            {
                if (!face.set_pixel_size(pixels))
                    return;
                if (synth)
                {
                    if (FT_Load_Glyph(face.coverage, glyph_index, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT))
                        return;
                    if (synth & 2u)
                        FT_GlyphSlot_Oblique(face.coverage->glyph);
                    if (synth & 1u)
                        FT_GlyphSlot_Embolden(face.coverage->glyph);
                    if (FT_Render_Glyph(face.coverage->glyph, FT_RENDER_MODE_LIGHT))
                        return;
                }
                else
                {
                    if (FT_Load_Glyph(face.coverage, glyph_index, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT))
                        return;
                }
                const auto slot = face.coverage->glyph;
                const auto &bitmap = slot->bitmap;
                if (!bitmap.width || !bitmap.rows)
                {
                    atlas_glyphs.emplace(key, AtlasGlyph{});
                    return;
                }
                if ((bitmap.pixel_mode != FT_PIXEL_MODE_GRAY && bitmap.pixel_mode != FT_PIXEL_MODE_MONO) ||
                    bitmap.width > 128 || bitmap.rows > 128)
                    return;
                const unsigned cell_w = bitmap.width + atlas_pad * 2;
                const unsigned cell_h = bitmap.rows + atlas_pad * 2;
                if (!atlas_pages.empty() && atlas_pages.back().x + cell_w > atlas_size)
                {
                    auto &page = atlas_pages.back();
                    page.x = 0;
                    page.y += page.row_height;
                    page.row_height = 0;
                }
                if (atlas_pages.empty() || atlas_pages.back().y + cell_h > atlas_size)
                {
                    Texture texture(vita2d_create_empty_texture_format(atlas_size, atlas_size, SCE_GXM_TEXTURE_FORMAT_U8_R111));
                    if (!texture)
                        return;
                    const auto stride = vita2d_texture_get_stride(texture.get());
                    std::memset(vita2d_texture_get_datap(texture.get()), 0, stride * atlas_size);
                    vita2d_texture_set_filters(texture.get(), SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
                    if (atlas_pages.size() >= atlas_max_pages)
                    {
                        const auto old_id = atlas_pages.front().id;
                        retired.push_back(std::move(atlas_pages.front().texture));
                        atlas_pages.erase(atlas_pages.begin());
                        for (auto it = atlas_glyphs.begin(); it != atlas_glyphs.end();)
                            if (!it->second.empty && it->second.page == old_id)
                                it = atlas_glyphs.erase(it);
                            else
                                ++it;
                    }
                    atlas_pages.push_back({std::move(texture), next_atlas_page++, 0, 0, 0});
                }
                auto &page = atlas_pages.back();
                const auto stride = vita2d_texture_get_stride(page.texture.get());
                auto *data = static_cast<unsigned char *>(vita2d_texture_get_datap(page.texture.get()));
                for (unsigned row = 0; row < bitmap.rows; ++row)
                {
                    const auto *source = bitmap.buffer + static_cast<int>(row) * bitmap.pitch;
                    auto *destination = data + (page.y + atlas_pad + row) * stride + page.x + atlas_pad;
                    if (bitmap.pixel_mode == FT_PIXEL_MODE_MONO)
                    {
                        for (unsigned col = 0; col < bitmap.width; ++col)
                            destination[col] = (source[col / 8] & (0x80 >> (col % 8))) ? 255 : 0;
                    }
                    else
                    {
                        std::memcpy(destination, source, bitmap.width);
                    }
                }
                AtlasGlyph entry;
                entry.page = page.id;
                entry.x = static_cast<unsigned short>(page.x);
                entry.y = static_cast<unsigned short>(page.y);
                entry.width = static_cast<unsigned short>(cell_w);
                entry.height = static_cast<unsigned short>(cell_h);
                entry.left = static_cast<short>(slot->bitmap_left - static_cast<int>(atlas_pad));
                entry.top = static_cast<short>(slot->bitmap_top + static_cast<int>(atlas_pad));
                entry.empty = false;
                page.x += cell_w;
                page.row_height = std::max(page.row_height, cell_h);
                found = atlas_glyphs.emplace(key, entry).first;
            }
            const auto &entry = found->second;
            if (entry.empty)
                return;
            const auto page = std::find_if(atlas_pages.begin(), atlas_pages.end(), [&](const AtlasPage &p)
                                           { return p.id == entry.page; });
            if (page == atlas_pages.end())
                return;
            vita2d_draw_texture_tint_part_scale(page->texture.get(),
                                                static_cast<float>(x + entry.left),
                                                static_cast<float>(y - entry.top),
                                                entry.x, entry.y, entry.width, entry.height, 1.0f, 1.0f, color);
        }

        template <class Visit>
        bool title_glyphs(unsigned pixels, const std::string &text, bool raster, Visit visit, int &advance,
                          unsigned face_index = heading_face, bool kerning = true) const
        {
            const auto &entry = faces[face_index];
            const auto face = entry.coverage;
            if (!face || !pixels || !entry.set_pixel_size(pixels))
                return false;
            advance = 0;
            unsigned previous = 0;
            for (std::size_t at = 0; at < text.size();)
            {
                const auto lead = static_cast<unsigned char>(text[at++]);
                unsigned code = lead, extra = 0;
                if (lead >= 0xc2 && lead <= 0xdf)
                {
                    code &= 0x1f;
                    extra = 1;
                }
                else if (lead >= 0xe0 && lead <= 0xef)
                {
                    code &= 0x0f;
                    extra = 2;
                }
                else if (lead >= 0xf0 && lead <= 0xf4)
                {
                    code &= 7;
                    extra = 3;
                }
                else if (lead >= 0x80)
                    return false;
                for (unsigned i = 0; i < extra; ++i)
                {
                    if (at == text.size() || (static_cast<unsigned char>(text[at]) & 0xc0) != 0x80)
                        return false;
                    code = (code << 6) | (static_cast<unsigned char>(text[at++]) & 0x3f);
                }
                if (code < 32)
                    return false;
                const auto glyph = FT_Get_Char_Index(face, code);
                if (!glyph)
                    return false;
                if (kerning && previous && FT_HAS_KERNING(face))
                {
                    FT_Vector delta{};
                    if (!FT_Get_Kerning(face, previous, glyph, FT_KERNING_DEFAULT, &delta))
                        advance += delta.x >> 6;
                }
                if (FT_Load_Glyph(face, glyph, (raster ? FT_LOAD_RENDER : FT_LOAD_DEFAULT) | FT_LOAD_TARGET_NORMAL))
                    return false;
                visit(advance, face->glyph);
                advance += face->glyph->advance.x >> 6;
                previous = glyph;
            }
            return true;
        }

        int title_width(unsigned pixels, const std::string &text) const
        {
            const auto key = std::make_pair(pixels, text);
            const auto found = title_widths.find(key);
            if (found != title_widths.end())
                return found->second;
            int advance = 0;
            if (!title_glyphs(pixels, text, false, [](int, FT_GlyphSlot) {}, advance))
                advance = render(FontRole::Heading, FontStyle::Regular, pixels, 0, 0, 0, text.data(), text.size(), false);
            if (title_widths.size() >= 512)
                title_widths.clear();
            title_widths.emplace(key, advance);
            return advance;
        }

        bool draw_run(unsigned face_index, unsigned pixels, int x, int y, unsigned color,
                      const std::string &text, bool heading = false) const
        {
            auto &cache = titles;
            for (const auto &title : cache)
                if (title.face == face_index && title.pixels == pixels && title.text == text)
                {
                    vita2d_draw_texture_tint(title.texture.get(), x + title.left, y + title.top, color);
                    return true;
                }
            int left = 0, top = 0, right = 0, bottom = 0, advance = 0;
            bool supported = true;
            if (!title_glyphs(pixels, text, true, [&](int pen, FT_GlyphSlot glyph)
                              {
                                  const auto &bitmap = glyph->bitmap;
                                  if (bitmap.pixel_mode != FT_PIXEL_MODE_GRAY && bitmap.pixel_mode != FT_PIXEL_MODE_MONO && bitmap.width && bitmap.rows)
                                      supported = false;
                                  left = std::min(left, pen + glyph->bitmap_left);
                                  top = std::min(top, -glyph->bitmap_top);
                                  right = std::max(right, pen + glyph->bitmap_left + static_cast<int>(bitmap.width));
                                  bottom = std::max(bottom, -glyph->bitmap_top + static_cast<int>(bitmap.rows)); }, advance, face_index, heading) ||
                !supported)
                return false;
            const int width = right - left + 4, height = bottom - top + 4;
            if (width > 4096 || height > 4096 || static_cast<std::size_t>(width) * height > 2 * 1024 * 1024)
                return false;
            Texture texture(vita2d_create_empty_texture_format(width, height, SCE_GXM_TEXTURE_FORMAT_U8_R111));
            if (!texture)
                return false;
            const auto stride = vita2d_texture_get_stride(texture.get());
            auto *data = static_cast<unsigned char *>(vita2d_texture_get_datap(texture.get()));
            std::memset(data, 0, stride * height);
            if (!title_glyphs(pixels, text, true, [&](int pen, FT_GlyphSlot glyph)
                              {
                                  const auto &bitmap = glyph->bitmap;
                                  for (unsigned row = 0; row < bitmap.rows; ++row)
                                  {
                                      const auto *source = bitmap.buffer + static_cast<int>(row) * bitmap.pitch;
                                      auto *destination = data + (-glyph->bitmap_top - top + 2 + row) * stride + pen + glyph->bitmap_left - left + 2;
                                      for (unsigned col = 0; col < bitmap.width; ++col)
                                      {
                                          const unsigned alpha = bitmap.pixel_mode == FT_PIXEL_MODE_MONO
                                                                     ? ((source[col / 8] & (0x80 >> (col % 8))) ? 255 : 0)
                                                                     : source[col];
                                          destination[col] = alpha + (destination[col] * (255 - alpha) + 127) / 255;
                                      }
                                  } }, advance, face_index, heading))
                return false;
            vita2d_texture_set_filters(texture.get(), SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
            const auto bytes = [](const Title &entry)
            { return vita2d_texture_get_stride(entry.texture.get()) * vita2d_texture_get_height(entry.texture.get()); };
            std::size_t used = stride * height;
            for (const auto &entry : cache)
                used += bytes(entry);
            while (!cache.empty() && (cache.size() >= 8u || used > 2 * 1024 * 1024))
            {
                used -= bytes(cache.front());
                retired.push_back(std::move(cache.front().texture));
                cache.pop_front();
            }
            cache.push_back({text, pixels, left - 2, top - 2, std::move(texture), face_index});
            const auto &title = cache.back();
            vita2d_draw_texture_tint(title.texture.get(), x + title.left, y + title.top, color);
            return true;
        }

        void scan_custom_fonts(const std::string &directory)
        {
            custom_families.clear();
            if (!library || directory.empty())
                return;
            std::map<std::string, CustomFontFamily> grouped;
            const auto files = list_font_files(directory);
            for (const auto &name : files)
            {
                const std::string full = directory + "/" + name;
                FT_Face probe = nullptr;
                if (FT_New_Face(library, full.c_str(), 0, &probe))
                    continue;
                if (FT_Select_Charmap(probe, FT_ENCODING_UNICODE))
                {
                    FT_Done_Face(probe);
                    continue;
                }
                const std::string family = (probe->family_name && probe->family_name[0])
                                               ? std::string(probe->family_name)
                                               : family_name_from_filename(name);
                const bool is_bold = (probe->style_flags & FT_STYLE_FLAG_BOLD) != 0;
                const bool is_italic = (probe->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
                FT_Done_Face(probe);
                if (grouped.find(family) == grouped.end() && grouped.size() >= 16)
                    continue;
                auto &entry = grouped[family];
                entry.name = family;
                if (is_bold && is_italic)
                {
                    if (entry.bold_italic.empty())
                        entry.bold_italic = full;
                }
                else if (is_bold)
                {
                    if (entry.bold.empty())
                        entry.bold = full;
                }
                else if (is_italic)
                {
                    if (entry.italic.empty())
                        entry.italic = full;
                }
                else
                {
                    if (entry.regular.empty())
                        entry.regular = full;
                }
            }
            for (auto &pair : grouped)
            {
                auto &fam = pair.second;
                // Ensure Regular slot always has a fallback path if user only supplied Italic/Bold.
                if (fam.regular.empty())
                    fam.regular = !fam.bold.empty() ? fam.bold : !fam.italic.empty() ? fam.italic
                                                                                     : fam.bold_italic;
                if (!fam.regular.empty())
                    custom_families.push_back(std::move(fam));
            }
        }

        bool select_custom_font(const std::string &name)
        {
            if (name == active_custom && !name.empty() && faces[custom_base].coverage)
                return true;
            for (unsigned i = 0; i < 4; ++i)
                faces[custom_base + i].reset();
            for (unsigned s = 0; s < 4; ++s)
                bmp_routes[static_cast<std::size_t>(FontRole::Custom) * 4u + s].clear();
            extra_routes.clear();
            for (auto it = atlas_glyphs.begin(); it != atlas_glyphs.end();)
            {
                const unsigned fidx = static_cast<unsigned>(it->first >> 50);
                if (fidx >= custom_base && fidx < custom_base + 4)
                    it = atlas_glyphs.erase(it);
                else
                    ++it;
            }
            active_custom.clear();
            if (name.empty())
                return false;
            const auto found = std::find_if(custom_families.begin(), custom_families.end(),
                                            [&](const CustomFontFamily &f)
                                            { return f.name == name; });
            if (found == custom_families.end())
                return false;
            faces[custom_base + 0].reset(found->regular, {}, false);
            faces[custom_base + 1].reset(found->italic, {}, true);
            faces[custom_base + 2].reset(found->bold, {}, true);
            faces[custom_base + 3].reset(found->bold_italic, {}, true);
            if (!faces[custom_base + 0].ensure_open(library))
            {
                for (unsigned i = 0; i < 4; ++i)
                    faces[custom_base + i].reset();
                return false;
            }
            active_custom = found->name;
            return true;
        }

        explicit Impl(vita2d_pgf *pgf, const std::string &custom_fonts_dir) : system(pgf)
        {
            const perf::Scope timing(perf::Event::FontInit);
            const auto &specs = default_specs();
            if (FT_Init_FreeType(&library))
                return;
            for (std::size_t i = 0; i < faces.size(); ++i)
            {
                faces[i].reset(specs[i].path ? specs[i].path : "",
                               specs[i].alt_path ? specs[i].alt_path : "",
                               specs[i].lazy);
                if (!specs[i].lazy)
                    faces[i].ensure_open(library);
            }
            scan_custom_fonts(custom_fonts_dir);
        }
        ~Impl()
        {
            for (auto &face : faces)
                if (face.coverage)
                    FT_Done_Face(face.coverage);
            if (library)
                FT_Done_FreeType(library);
        }

        int render(FontRole role, FontStyle style, unsigned pixels, int x, int y, unsigned color,
                   const char *data, std::size_t size, bool drawing, std::vector<int> *prefixes = nullptr) const
        {
            int advance = prefixes ? prefixes->back() : 0;
            std::string fallback_run;
            const auto system_width = [&](const std::string &value)
            {
                const auto key = std::make_pair(pixels, value);
                const auto found = system_widths.find(key);
                if (found != system_widths.end())
                    return found->second;
                const auto result = vita2d_pgf_text_width(system, pixels / 20.0f, value.c_str());
                if (system_widths.size() >= 4096)
                    system_widths.clear();
                system_widths.emplace(key, result);
                return result;
            };
            const auto flush_legacy = [&]()
            {
                if (fallback_run.empty())
                    return;
                const float scale = pixels / 20.0f;
                if (drawing)
                    vita2d_pgf_draw_text(system, x + advance, y, color, scale, fallback_run.c_str());
                advance += system_width(fallback_run);
                fallback_run.clear();
            };
            for (std::size_t at = 0; at < size;)
            {
                const auto start = at;
                const auto lead = static_cast<unsigned char>(data[at++]);
                std::uint32_t code = lead;
                unsigned extra = 0;
                if (lead >= 0xc2 && lead <= 0xdf)
                {
                    code &= 0x1f;
                    extra = 1;
                }
                else if (lead >= 0xe0 && lead <= 0xef)
                {
                    code &= 0x0f;
                    extra = 2;
                }
                else if (lead >= 0xf0 && lead <= 0xf4)
                {
                    code &= 7;
                    extra = 3;
                }
                bool valid = lead < 0x80 || extra;
                for (unsigned i = 0; i < extra; ++i)
                {
                    if (at >= size || (static_cast<unsigned char>(data[at]) & 0xc0) != 0x80)
                    {
                        valid = false;
                        break;
                    }
                    code = (code << 6) | (static_cast<unsigned char>(data[at++]) & 0x3f);
                }
                unsigned glyph = 0;
                const int routed = valid ? route_face(role, style, code, glyph) : -1;
                if (prefixes)
                {
                    if (routed >= 0)
                    {
                        const unsigned fidx = static_cast<unsigned>(routed) & 0xffu;
                        const unsigned synth = (static_cast<unsigned>(routed) >> 8) & 3u;
                        advance += faces[fidx].advance(pixels, code, glyph, synth);
                    }
#ifdef __vita__
                    else if (firmware.available())
                        advance += firmware.advance(pixels, code);
#endif
                    else
                        return -1;
                    prefixes->resize(prefixes->size() + at - start, advance);
                    continue;
                }
                if (routed >= 0)
                {
                    flush_legacy();
                    const unsigned fidx = static_cast<unsigned>(routed) & 0xffu;
                    const unsigned synth = (static_cast<unsigned>(routed) >> 8) & 3u;
                    if (drawing)
                        draw_glyph(fidx, synth, pixels, code, glyph, x + advance, y, color);
                    advance += faces[fidx].advance(pixels, code, glyph, synth);
                    continue;
                }
#ifdef __vita__
                if (firmware.available())
                {
                    flush_legacy();
                    if (drawing)
                        firmware.draw(pixels, code, x + advance, y, color);
                    advance += firmware.advance(pixels, code);
                    continue;
                }
#endif
                fallback_run.append(data + start, at - start);
            }
            flush_legacy();
            return advance;
        }
    };

    VitaFonts::VitaFonts(vita2d_pgf *system, std::string custom_fonts_dir)
        : impl_(new Impl(system, custom_fonts_dir)) {}
    VitaFonts::~VitaFonts() = default;
    void VitaFonts::finish_frame() const
    {
        impl_->retired.clear();
#ifdef __vita__
        impl_->firmware.finish_frame();
#endif
    }
    int VitaFonts::width(FontRole role, unsigned pixels, const std::string &text, FontStyle style) const
    {
        return impl_->render(role, style, pixels, 0, 0, 0, text.data(), text.size(), false);
    }
    LineMeasure VitaFonts::line_measure(FontRole role, unsigned pixels, FontStyle style) const
    {
        return [this, role, style, pixels, prefixes = std::vector<int>{}, additive = true](const std::string &source, std::size_t begin, std::size_t end, bool first) mutable
        {
            if (first || prefixes.empty())
            {
                prefixes.assign(1, 0);
                additive = true;
            }
            const auto length = end - begin;
            if (additive && length >= prefixes.size() && length < 4096)
            {
                const auto known = prefixes.size() - 1;
                additive = impl_->render(role, style, pixels, 0, 0, 0, source.data() + begin + known, length - known, false, &prefixes) >= 0;
            }
            return length < prefixes.size() ? prefixes[length] : impl_->render(role, style, pixels, 0, 0, 0, source.data() + begin, length, false);
        };
    }
    void VitaFonts::draw(FontRole role, unsigned pixels, int x, int y, unsigned color,
                         const std::string &text, FontStyle style) const
    {
        impl_->render(role, style, pixels, x, y, color, text.data(), text.size(), true);
    }
    bool VitaFonts::complete() const
    {
        return impl_->faces[Impl::ui_face].coverage &&
               impl_->faces[Impl::heading_face].coverage &&
               impl_->faces[Impl::serif_base].coverage &&
               impl_->faces[Impl::sans_base].coverage;
    }
    int VitaFonts::title_width(unsigned pixels, const std::string &text) const
    {
        return impl_->title_width(pixels, text);
    }
    void VitaFonts::draw_title(unsigned pixels, int x, int y, unsigned color, const std::string &text) const
    {
        if (!impl_->draw_run(Impl::heading_face, pixels, x, y, color, text, true))
            impl_->render(FontRole::Heading, FontStyle::Regular, pixels, x, y, color, text.data(), text.size(), true);
    }
    const std::vector<CustomFontFamily> &VitaFonts::custom_fonts() const
    {
        return impl_->custom_families;
    }
    bool VitaFonts::select_custom_font(const std::string &name)
    {
        return impl_->select_custom_font(name);
    }
    std::string VitaFonts::active_custom_font() const
    {
        return impl_->active_custom;
    }
    FontMeasureSpec VitaFonts::measure_spec(FontRole role, unsigned pixels, FontStyle style) const
    {
        FontMeasureSpec spec;
        spec.role = role;
        spec.style = style;
        spec.pixels = pixels;
        if (role == FontRole::Custom && !impl_->active_custom.empty())
        {
            for (const auto &family : impl_->custom_families)
                if (family.name == impl_->active_custom)
                {
                    spec.custom_family = family;
                    break;
                }
        }
        return spec;
    }

    struct FontMeasurer::Impl
    {
        FT_Library library = nullptr;
#ifdef __vita__
        const FirmwareFonts *firmware = nullptr;
#endif
        std::array<VitaFonts::Impl::Face, VitaFonts::Impl::face_count> faces{};
        std::array<std::vector<std::int16_t>, 24> bmp_routes;
        std::unordered_map<std::uint64_t, int> extra_routes;
        CustomFontFamily active_custom;

#ifdef __vita__
        explicit Impl(const FirmwareFonts *fw) : firmware(fw)
#else
        Impl()
#endif
        {
            if (FT_Init_FreeType(&library))
                return;
            const auto &specs = VitaFonts::Impl::default_specs();
            for (std::size_t i = 0; i < faces.size(); ++i)
            {
                faces[i].reset(specs[i].path ? specs[i].path : "",
                               specs[i].alt_path ? specs[i].alt_path : "",
                               true);
            }
        }
        ~Impl()
        {
            for (auto &face : faces)
                if (face.coverage)
                    FT_Done_Face(face.coverage);
            if (library)
                FT_Done_FreeType(library);
        }

        void sync_custom(const CustomFontFamily &family)
        {
            if (family == active_custom)
                return;
            for (unsigned i = 0; i < 4; ++i)
                faces[VitaFonts::Impl::custom_base + i].reset();
            for (unsigned s = 0; s < 4; ++s)
                bmp_routes[static_cast<std::size_t>(FontRole::Custom) * 4u + s].clear();
            extra_routes.clear();
            active_custom = family;
            if (!family.regular.empty())
            {
                faces[VitaFonts::Impl::custom_base + 0].reset(family.regular, {}, true);
                faces[VitaFonts::Impl::custom_base + 1].reset(family.italic, {}, true);
                faces[VitaFonts::Impl::custom_base + 2].reset(family.bold, {}, true);
                faces[VitaFonts::Impl::custom_base + 3].reset(family.bold_italic, {}, true);
            }
        }

        int measure_span(FontRole role, FontStyle style, unsigned pixels,
                         const char *data, std::size_t size, std::vector<int> *prefixes)
        {
            int advance = prefixes ? prefixes->back() : 0;
            for (std::size_t at = 0; at < size;)
            {
                const auto start = at;
                const auto lead = static_cast<unsigned char>(data[at++]);
                std::uint32_t code = lead;
                unsigned extra = 0;
                if (lead >= 0xc2 && lead <= 0xdf)
                {
                    code &= 0x1f;
                    extra = 1;
                }
                else if (lead >= 0xe0 && lead <= 0xef)
                {
                    code &= 0x0f;
                    extra = 2;
                }
                else if (lead >= 0xf0 && lead <= 0xf4)
                {
                    code &= 7;
                    extra = 3;
                }
                bool valid = lead < 0x80 || extra;
                for (unsigned i = 0; i < extra; ++i)
                {
                    if (at >= size || (static_cast<unsigned char>(data[at]) & 0xc0) != 0x80)
                    {
                        valid = false;
                        break;
                    }
                    code = (code << 6) | (static_cast<unsigned char>(data[at++]) & 0x3f);
                }
                unsigned glyph = 0;
                const int routed = valid ? VitaFonts::Impl::route_face_in(library, faces, bmp_routes, extra_routes, role, style, code, glyph) : -1;
                if (routed >= 0)
                {
                    const unsigned fidx = static_cast<unsigned>(routed) & 0xffu;
                    const unsigned synth = (static_cast<unsigned>(routed) >> 8) & 3u;
                    advance += faces[fidx].advance(pixels, code, glyph, synth);
                }
#ifdef __vita__
                else if (firmware && firmware->available())
                {
                    advance += firmware->advance(pixels, code);
                }
#endif
                else
                {
                    // Last-resort deterministic fallback without touching vita2d_pgf off-thread.
                    advance += static_cast<int>(pixels / 2);
                }
                if (prefixes)
                    prefixes->resize(prefixes->size() + at - start, advance);
            }
            return advance;
        }
    };

    FontMeasurer::FontMeasurer() : impl_(new Impl(
#ifdef __vita__
                                       nullptr
#endif
                                       )) {}
    FontMeasurer::FontMeasurer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
    FontMeasurer::~FontMeasurer() = default;

    LineMeasure FontMeasurer::line_measure(const FontMeasureSpec &spec)
    {
        if (spec.role == FontRole::Custom)
            impl_->sync_custom(spec.custom_family);
        const FontRole role = spec.role;
        const FontStyle style = spec.style;
        const unsigned pixels = spec.pixels;
        Impl *impl = impl_.get();
        return [impl, role, style, pixels, prefixes = std::vector<int>{}](const std::string &source, std::size_t begin, std::size_t end, bool first) mutable
        {
            if (first || prefixes.empty())
                prefixes.assign(1, 0);
            const auto length = end - begin;
            if (length >= prefixes.size() && length < 4096)
            {
                const auto known = prefixes.size() - 1;
                impl->measure_span(role, style, pixels, source.data() + begin + known, length - known, &prefixes);
            }
            return length < prefixes.size()
                       ? prefixes[length]
                       : impl->measure_span(role, style, pixels, source.data() + begin, length, nullptr);
        };
    }

    std::unique_ptr<FontMeasurer> VitaFonts::create_measurer() const
    {
#ifdef __vita__
        std::unique_ptr<FontMeasurer::Impl> mimpl(new FontMeasurer::Impl(&impl_->firmware));
#else
        std::unique_ptr<FontMeasurer::Impl> mimpl(new FontMeasurer::Impl());
#endif
        return std::unique_ptr<FontMeasurer>(new FontMeasurer(std::move(mimpl)));
    }
} // namespace reader
