#include "vita_fonts.hpp"
#include "performance.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_ADVANCES_H
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <unordered_map>
#include <vector>
#ifdef __vita__
#include "firmware_fonts.hpp"
#endif

namespace reader
{
    struct VitaFonts::Impl
    {
        struct Face
        {
            mutable FT_Face coverage = nullptr;
            const char *path = nullptr;
            const char *alt_path = nullptr;
            bool lazy = false;
            mutable bool tried = false;
            mutable unsigned active_pixels = 0;
            mutable unsigned bmp_pixels = 0;
            mutable std::vector<std::int16_t> bmp_advances;
            mutable std::unordered_map<std::uint64_t, int> advances;

            bool ensure_open(FT_Library library) const
            {
                if (coverage)
                    return true;
                if (!library || tried)
                    return false;
                tried = true;
                const char *candidates[] = {path, alt_path};
                for (const char *candidate : candidates)
                {
                    if (!candidate)
                        continue;
                    FT_Face opened = nullptr;
                    if (!FT_New_Face(library, candidate, 0, &opened))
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

            int advance(unsigned pixels, std::uint32_t code, unsigned glyph = 0) const
            {
                if (code <= 0xffff && pixels)
                {
                    if (bmp_pixels == pixels && !bmp_advances.empty())
                    {
                        const auto cached = bmp_advances[code];
                        if (cached >= 0)
                            return cached;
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
                        return found->second;
                }
                int result = 0;
                // Read horizontal metrics directly from hmtx without loading or hinting glyph outlines.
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
                            return result;
                        }
                    }
                    advances.emplace(key, result);
                }
                return result;
            }
        };

        FT_Library library = nullptr;
        vita2d_pgf *system;
#ifdef __vita__
        FirmwareFonts firmware;
#endif
        // 0..3: bundled faces, 4: optional user fallback, 5..8: lazy Vita firmware PVF faces.
        std::array<Face, 9> faces{};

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
            unsigned face = 1;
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
        mutable std::array<std::vector<std::int8_t>, 5> bmp_routes;
        mutable std::unordered_map<std::uint64_t, int> extra_routes;

        static std::array<unsigned, 4> pvf_order(std::uint32_t code)
        {
            if ((code >= 0xac00 && code <= 0xd7af) || (code >= 0x1100 && code <= 0x11ff) ||
                (code >= 0x3130 && code <= 0x318f))
                return {{7, 8, 6, 5}}; // Korean -> Chinese -> Japanese -> Latin
            if ((code >= 0x3040 && code <= 0x30ff) || (code >= 0x31f0 && code <= 0x31ff))
                return {{6, 8, 7, 5}}; // Japanese kana -> Chinese -> Korean -> Latin
            if ((code >= 0x2e80 && code <= 0x303f) || (code >= 0x3100 && code <= 0x9fff) ||
                (code >= 0xf900 && code <= 0xfaff) || (code >= 0xfe30 && code <= 0xfe4f) ||
                (code >= 0xff00 && code <= 0xffef) || (code >= 0x20000 && code <= 0x323af))
                return {{8, 6, 7, 5}}; // Chinese / CJK punctuation / fullwidth -> Japanese -> Korean -> Latin
            return {{5, 8, 6, 7}};     // Latin -> Chinese -> Japanese -> Korean
        }

        int route_face(FontRole role, std::uint32_t code, unsigned &glyph_out) const
        {
            glyph_out = 0;
            const auto role_index = static_cast<std::size_t>(role);
            if (code <= 0xffff)
            {
                auto &table = bmp_routes[role_index];
                if (!table.empty() && table[code] != -2)
                    return table[code];
            }
            else
            {
                const std::uint64_t key = (static_cast<std::uint64_t>(role_index) << 32) | code;
                const auto found = extra_routes.find(key);
                if (found != extra_routes.end())
                    return found->second;
            }

            int selected = -1;
            const auto pvf = pvf_order(code);
            if (role == FontRole::System)
            {
                const unsigned candidates[] = {pvf[0], pvf[1], pvf[2], pvf[3], 4};
                for (const auto candidate : candidates)
                    if (faces[candidate].ensure_open(library))
                    {
                        const unsigned g = FT_Get_Char_Index(faces[candidate].coverage, code);
                        if (g)
                        {
                            selected = static_cast<int>(candidate);
                            glyph_out = g;
                            break;
                        }
                    }
            }
            else
            {
                const unsigned primary = role == FontRole::Heading ? 1u : role == FontRole::Serif ? 2u
                                                                      : role == FontRole::Sans    ? 3u
                                                                                                  : 0u;
                const unsigned candidates[] = {primary, 0, 2, 3, 1, 4, pvf[0], pvf[1], pvf[2], pvf[3]};
                for (std::size_t i = 0; i < sizeof(candidates) / sizeof(*candidates); ++i)
                {
                    const auto candidate = candidates[i];
                    if (i > 0 && candidate == primary)
                        continue;
                    if (faces[candidate].ensure_open(library))
                    {
                        const unsigned g = FT_Get_Char_Index(faces[candidate].coverage, code);
                        if (g)
                        {
                            selected = static_cast<int>(candidate);
                            glyph_out = g;
                            break;
                        }
                    }
                }
            }

            if (code <= 0xffff)
            {
                auto &table = bmp_routes[role_index];
                if (table.empty())
                    table.assign(65536, -2);
                table[code] = static_cast<std::int8_t>(selected);
            }
            else
            {
                const std::uint64_t key = (static_cast<std::uint64_t>(role_index) << 32) | code;
                if (extra_routes.size() >= 2048)
                    extra_routes.clear();
                extra_routes.emplace(key, selected);
            }
            return selected;
        }

        void draw_glyph(unsigned face_index, unsigned pixels, std::uint32_t code, unsigned glyph_index,
                        int x, int y, unsigned color) const
        {
            const auto &face = faces[face_index];
            if (!face.coverage || !pixels)
                return;
            if (!glyph_index)
                glyph_index = FT_Get_Char_Index(face.coverage, code);
            if (!glyph_index)
                return;
            const std::uint64_t key = (static_cast<std::uint64_t>(face_index) << 48) |
                                      (static_cast<std::uint64_t>(pixels & 0xffffu) << 32) | glyph_index;
            auto found = atlas_glyphs.find(key);
            if (found == atlas_glyphs.end())
            {
                if (!face.set_pixel_size(pixels))
                    return;
                if (FT_Load_Glyph(face.coverage, glyph_index, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT))
                    return;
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
                          unsigned face_index = 1, bool kerning = true) const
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
                advance = render(FontRole::Heading, pixels, 0, 0, 0, text.data(), text.size(), false);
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
            // Two transparent pixels on all edges prevent filtering into neighbors.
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
            // Only the small Home heading cache uses whole-line textures.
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

        explicit Impl(vita2d_pgf *pgf) : system(pgf)
        {
            const perf::Scope timing(perf::Event::FontInit);
            struct Spec
            {
                const char *path;
                const char *alt_path;
                bool lazy;
            };
            const Spec specs[9] = {
                {"app0:/fonts/SourceSans3-Regular.ttf", nullptr, false},
                {"app0:/fonts/SourceSans3-Semibold.ttf", nullptr, false},
                {"app0:/fonts/Literata-Regular.ttf", nullptr, false},
                {"app0:/fonts/AtkinsonHyperlegibleNext-Regular.ttf", nullptr, false},
                {"ux0:data/NovelReader/fonts/fallback.ttf", "ux0:data/NovelReader/fonts/fallback.otf", false},
                {"sa0:data/font/pvf/ltn0.pvf", nullptr, true},
                {"sa0:data/font/pvf/jpn0.pvf", nullptr, true},
                {"sa0:data/font/pvf/kr0.pvf", nullptr, true},
                {"sa0:data/font/pvf/cn0.pvf", nullptr, true}};
            if (FT_Init_FreeType(&library))
                return;
            for (std::size_t i = 0; i < faces.size(); ++i)
            {
                faces[i].path = specs[i].path;
                faces[i].alt_path = specs[i].alt_path;
                faces[i].lazy = specs[i].lazy;
                if (!specs[i].lazy)
                    faces[i].ensure_open(library);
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

        int render(FontRole role, unsigned pixels, int x, int y, unsigned color,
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
            // Input is normalized UTF-8. Invalid/truncated sequences fall back safely.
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
                const int selected = valid ? route_face(role, code, glyph) : -1;
                if (prefixes)
                {
                    if (selected >= 0)
                        advance += faces[selected].advance(pixels, code, glyph);
#ifdef __vita__
                    else if (firmware.available())
                        advance += firmware.advance(pixels, code);
#endif
                    else
                        return -1; // Legacy PGF measures a whole run with its own rounding.
                    prefixes->resize(prefixes->size() + at - start, advance);
                    continue;
                }
                if (selected >= 0)
                {
                    flush_legacy();
                    if (drawing)
                        draw_glyph(static_cast<unsigned>(selected), pixels, code, glyph, x + advance, y, color);
                    advance += faces[selected].advance(pixels, code, glyph);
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

    VitaFonts::VitaFonts(vita2d_pgf *system) : impl_(new Impl(system)) {}
    VitaFonts::~VitaFonts() = default;
    void VitaFonts::finish_frame() const
    {
        impl_->retired.clear();
#ifdef __vita__
        impl_->firmware.finish_frame();
#endif
    }
    int VitaFonts::width(FontRole role, unsigned pixels, const std::string &text) const
    {
        return impl_->render(role, pixels, 0, 0, 0, text.data(), text.size(), false);
    }
    LineMeasure VitaFonts::line_measure(FontRole role, unsigned pixels) const
    {
        return [this, role, pixels, prefixes = std::vector<int>{}, additive = true]
               (const std::string &source, std::size_t begin, std::size_t end, bool first) mutable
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
                additive = impl_->render(role, pixels, 0, 0, 0, source.data() + begin + known, length - known, false, &prefixes) >= 0;
            }
            return length < prefixes.size() ? prefixes[length] : impl_->render(role, pixels, 0, 0, 0, source.data() + begin, length, false);
        };
    }
    void VitaFonts::draw(FontRole role, unsigned pixels, int x, int y, unsigned color, const std::string &text) const
    {
        impl_->render(role, pixels, x, y, color, text.data(), text.size(), true);
    }
    bool VitaFonts::complete() const
    {
        for (std::size_t i = 0; i < 4; ++i)
            if (!impl_->faces[i].coverage)
                return false;
        return true;
    }
    int VitaFonts::title_width(unsigned pixels, const std::string &text) const
    {
        return impl_->title_width(pixels, text);
    }
    void VitaFonts::draw_title(unsigned pixels, int x, int y, unsigned color, const std::string &text) const
    {
        if (!impl_->draw_run(1, pixels, x, y, color, text, true))
            impl_->render(FontRole::Heading, pixels, x, y, color, text.data(), text.size(), true);
    }
}
