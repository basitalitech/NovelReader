#include "vita_fonts.hpp"
#include "font_backend.hpp"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace
{
    void check(bool value, const char *message)
    {
        if (!value)
            throw std::runtime_error(message);
    }

    int failed_face = -1;
    bool enable_pvf = false;
    bool enable_fallback_ttf = true;
    bool enable_fallback_otf = false;
    bool allocation_failure = false;

    struct Draw
    {
        int face, x, y, width;
        std::string text;
    };
    std::vector<Draw> draws;
    int font_loads = 0, font_frees = 0;
    int advance_loads = 0, metrics_loads = 0, raster_loads = 0, active_face = -1;
    int embolden_calls = 0, oblique_calls = 0;
    bool enable_literata_variants = true;
    int set_size_calls = 0;
    std::vector<int> rendered_faces;
    std::set<int> opened_faces;
    int texture_loads = 0, texture_frees = 0;

    struct TextureDraw
    {
        const vita2d_texture *texture;
        int x, y;
    };
    std::vector<TextureDraw> texture_draws;

    struct PartDraw
    {
        const vita2d_texture *texture;
        float x, y, tx, ty, w, h, sx, sy;
        int face;
    };
    std::vector<PartDraw> part_draws;

    int face_id(const char *path)
    {
        const std::string name = path;
        if (name.find("Semibold") != std::string::npos)
            return 1;
        if (name.find("Literata-BoldItalic") != std::string::npos)
            return 23;
        if (name.find("Literata-Bold") != std::string::npos)
            return 22;
        if (name.find("Literata-Italic") != std::string::npos)
            return 21;
        if (name.find("Literata") != std::string::npos)
            return 2;
        if (name.find("AtkinsonHyperlegibleNext-BoldItalic") != std::string::npos)
            return 33;
        if (name.find("AtkinsonHyperlegibleNext-Bold") != std::string::npos)
            return 32;
        if (name.find("AtkinsonHyperlegibleNext-Italic") != std::string::npos)
            return 31;
        if (name.find("Atkinson") != std::string::npos)
            return 3;
        if (name.find("Bookerly-Bold.ttf") != std::string::npos)
            return 41;
        if (name.find("Bookerly-Italic.ttf") != std::string::npos)
            return 42;
        if (name.find("Bookerly-Regular.ttf") != std::string::npos)
            return 40;
        if (name.find("SoloFont.otf") != std::string::npos)
            return 45;
        if (name.find("fallback.ttf") != std::string::npos)
            return 5;
        if (name.find("fallback.otf") != std::string::npos)
            return 6;
        if (name.find("ltn0.pvf") != std::string::npos)
            return 10;
        if (name.find("jpn0.pvf") != std::string::npos)
            return 11;
        if (name.find("kr0.pvf") != std::string::npos)
            return 12;
        if (name.find("cn0.pvf") != std::string::npos)
            return 13;
        return 0;
    }

    std::string encode_utf8(unsigned code)
    {
        std::string out;
        if (code < 0x80)
            out += static_cast<char>(code);
        else if (code < 0x800)
        {
            out += static_cast<char>(0xc0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3f));
        }
        else if (code < 0x10000)
        {
            out += static_cast<char>(0xe0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
            out += static_cast<char>(0x80 | (code & 0x3f));
        }
        else
        {
            out += static_cast<char>(0xf0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
            out += static_cast<char>(0x80 | (code & 0x3f));
        }
        return out;
    }

    int mock_advance(int id, unsigned pixels)
    {
        if (id >= 20)
            return static_cast<int>(pixels / 2) + 2;
        return static_cast<int>(pixels / 2) + (id == 1 ? 0 : (id >= 10 ? 1 : id));
    }
}

int FT_Init_FreeType(FT_Library *library)
{
    *library = new int(0);
    return 0;
}

int FT_New_Face(FT_Library, const char *path, long, FT_Face *face)
{
    const int id = face_id(path);
    if (id == failed_face)
        return 1;
    if ((id == 21 || id == 22 || id == 23) && !enable_literata_variants)
        return 1;
    if (id == 31 || id == 32 || id == 33)
        return 1; // Exercise synthesis fallback on Atkinson in tests.
    if (id == 5 && !enable_fallback_ttf)
        return 1;
    if (id == 6 && !enable_fallback_otf)
        return 1;
    if (id >= 10 && id <= 13 && !enable_pvf)
        return 1;
    opened_faces.insert(id);
    auto *created = new MockFace{};
    created->id = id;
    if (id == 40)
        created->family_name = "Bookerly";
    else if (id == 41)
    {
        created->family_name = "Bookerly";
        created->style_flags = FT_STYLE_FLAG_BOLD;
    }
    else if (id == 42)
    {
        created->family_name = "Bookerly";
        created->style_flags = FT_STYLE_FLAG_ITALIC;
    }
    else if (id == 45)
        created->family_name = "SoloFont";
    *face = created;
    return 0;
}

int FT_Select_Charmap(FT_Face, int) { return 0; }

unsigned FT_Get_Char_Index(FT_Face face, unsigned long code)
{
    if (face->id >= 20)
        return code < 128 ? static_cast<unsigned>(code) : 0;
    if (face->id < 4)
        return code < 128 || (face->id == 0 && code == 0x416) ||
                       (face->id == 3 && code >= 0x400 && code <= 0x4ff)
                   ? static_cast<unsigned>(code)
                   : 0;
    if (face->id == 5) // fallback.ttf
        return (code == 0x4e2d || (code >= 0x5000 && code < 0x6500)) ? static_cast<unsigned>(code) : 0;
    if (face->id == 6) // fallback.otf
        return (code == 0x6587) ? static_cast<unsigned>(code) : 0;
    if (face->id == 10) // ltn0.pvf
        return code < 128 ? static_cast<unsigned>(code) : 0;
    if (face->id == 11) // jpn0.pvf
        return (code >= 0x3040 && code <= 0x30ff) ? static_cast<unsigned>(code) : 0;
    if (face->id == 12) // kr0.pvf
        return (code >= 0xac00 && code <= 0xd7af) ? static_cast<unsigned>(code) : 0;
    if (face->id == 13) // cn0.pvf
        return ((code >= 0x3000 && code <= 0x303f) || (code >= 0x3400 && code <= 0x9fff) ||
                (code >= 0xff00 && code <= 0xffef))
                   ? static_cast<unsigned>(code)
                   : 0;
    return 0;
}

int FT_Set_Pixel_Sizes(FT_Face face, unsigned, unsigned pixels)
{
    ++set_size_calls;
    face->pixels = pixels;
    return 0;
}

int FT_Render_Glyph(FT_GlyphSlot slot, int)
{
    ++raster_loads;
    if (slot)
    {
        static unsigned char pixels_buf[4] = {255, 128, 64, 32};
        slot->bitmap.width = 2;
        slot->bitmap.rows = 2;
        slot->bitmap.pitch = 2;
        slot->bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
        slot->bitmap.buffer = pixels_buf;
    }
    return 0;
}

void FT_GlyphSlot_Embolden(FT_GlyphSlot)
{
    ++embolden_calls;
}

void FT_GlyphSlot_Oblique(FT_GlyphSlot)
{
    ++oblique_calls;
}

int FT_Get_Advance(FT_Face face, unsigned, int, FT_Fixed *advance)
{
    ++advance_loads;
    *advance = static_cast<FT_Fixed>(mock_advance(face->id, face->pixels)) << 16;
    return 0;
}

int FT_Load_Glyph(FT_Face face, unsigned glyph, int flags)
{
    if (flags & FT_LOAD_RENDER)
        ++raster_loads;
    else
        ++metrics_loads;
    active_face = face->id;
    static unsigned char bitmap[] = {255, 128, 0, 0, 64, 32, 0, 0, 16, 8, 0, 0};
    face->storage.advance.x = mock_advance(face->id, face->pixels) * 64;
    face->storage.bitmap_left = glyph == 'A' ? -1 : 0;
    face->storage.bitmap_top = glyph == 'g' ? -1 : static_cast<int>(face->pixels) - 5;
    if (glyph == ' ')
        face->storage.bitmap = {0, 0, 0, nullptr, FT_PIXEL_MODE_GRAY};
    else if (glyph >= 0x5000 && glyph < 0x6500)
    {
        // Realistic 24x24 CJK bitmap to exercise multi-page atlas packing and eviction.
        static std::vector<unsigned char> cjk(24 * 24, 200);
        face->storage.bitmap = {24, 24, 24, cjk.data(), FT_PIXEL_MODE_GRAY};
    }
    else
        face->storage.bitmap = {3, 2, glyph == 'N' ? -4 : 4, bitmap + (glyph == 'N' ? 8 : 0), FT_PIXEL_MODE_GRAY};
    return 0;
}

int FT_Get_Kerning(FT_Face, unsigned left, unsigned right, unsigned, FT_Vector *delta)
{
    delta->x = left == 'A' && right == 'V' ? -64 : 0;
    return 0;
}

vita2d_texture *vita2d_create_empty_texture_format(unsigned w, unsigned h, int)
{
    if (allocation_failure)
        return nullptr;
    ++texture_loads;
    const auto stride = (w + 7) & ~7u;
    return new vita2d_texture{w, h, stride, false, std::vector<unsigned char>(stride * h, 0xcc), active_face};
}

void vita2d_free_texture(vita2d_texture *texture)
{
    ++texture_frees;
    delete texture;
}

unsigned vita2d_texture_get_stride(const vita2d_texture *texture) { return texture->stride; }
unsigned vita2d_texture_get_height(const vita2d_texture *texture) { return texture->height; }
void *vita2d_texture_get_datap(const vita2d_texture *texture) { return const_cast<unsigned char *>(texture->data.data()); }
void vita2d_texture_set_filters(vita2d_texture *texture, int, int) { texture->point = true; }

void vita2d_draw_texture_tint(const vita2d_texture *texture, float x, float y, unsigned)
{
    texture_draws.push_back({texture, static_cast<int>(x), static_cast<int>(y)});
    rendered_faces.push_back(texture->face);
}

void vita2d_draw_texture_tint_part_scale(const vita2d_texture *texture, float x, float y,
                                         float tx, float ty, float width, float height, float sx, float sy, unsigned)
{
    check(sx == 1.0f && sy == 1.0f, "FreeType atlas glyph drawn with unexpected scale");
    check(tx >= 0 && ty >= 0 && tx + width <= texture->width && ty + height <= texture->height,
          "FreeType atlas sampling exceeds texture bounds");
    part_draws.push_back({texture, x, y, tx, ty, width, height, sx, sy, active_face});
    rendered_faces.push_back(active_face);
}

void FT_Done_Face(FT_Face face) { delete face; }
void FT_Done_FreeType(FT_Library library) { delete library; }

vita2d_font *vita2d_load_font_file(const char *path)
{
    ++font_loads;
    return new vita2d_font{face_id(path)};
}
void vita2d_free_font(vita2d_font *font)
{
    ++font_frees;
    delete font;
}
int vita2d_font_text_width(vita2d_font *, unsigned, const char *) { return 0; }
void vita2d_font_draw_text(vita2d_font *, int, int, unsigned, unsigned, const char *) {}

int vita2d_pgf_text_width(vita2d_pgf *, float scale, const char *text) { return static_cast<int>(7 * scale * std::strlen(text)); }
void vita2d_pgf_draw_text(vita2d_pgf *font, int x, int y, unsigned, float scale, const char *text)
{
    draws.push_back({4, x, y, vita2d_pgf_text_width(font, scale, text), text});
    rendered_faces.push_back(4);
}

int main()
{
    try
    {
        vita2d_pgf pgf;
        opened_faces.clear();
        reader::VitaFonts fonts(&pgf);
        check(fonts.complete(), "Bundled reading fonts are not loaded");
        check(!opened_faces.count(10) && !opened_faces.count(11) && !opened_faces.count(12) && !opened_faces.count(13),
              "Firmware PVF faces were eagerly opened at startup");

        const reader::FontRole roles[] = {reader::FontRole::Interface, reader::FontRole::Heading,
                                          reader::FontRole::Serif, reader::FontRole::Sans, reader::FontRole::System};
        const int widths[] = {30, 30, 36, 39, 21};
        for (const auto role : roles)
        {
            auto probe = fonts.line_measure(role, 26);
            const std::string text = "AΩB中文 Café";
            const std::size_t first_line[] = {1, 3, 10, 4, 3, text.size()};
            const auto rasterized = raster_loads;
            const auto outlined = metrics_loads;
            for (std::size_t i = 0; i < sizeof(first_line) / sizeof(*first_line); ++i)
            {
                const auto end = first_line[i];
                check(probe(text, 0, end, i == 0) == fonts.width(role, 26, text.substr(0, end)),
                      "Line probes changed widths when extending or revisiting a prefix");
            }
            check(probe(text, 3, 7, true) == fonts.width(role, 26, text.substr(3, 4)),
                  "A new line reused the previous line's measurements");
            const std::string long_line(5000, 'A');
            check(probe(long_line, 0, long_line.size(), true) == fonts.width(role, 26, long_line) &&
                  probe(long_line, 0, 32, false) == fonts.width(role, 26, long_line.substr(0, 32)),
                  "A line over the cache limit changed widths when bisected");
            check(raster_loads == rasterized && metrics_loads == outlined,
                  "Line probes rasterized glyphs or loaded full outlines instead of using FT_Get_Advance");
        }

        for (int i = 0; i < 5; ++i)
        {
            const int before_fonts = font_loads, before_textures = texture_loads, before_rasters = raster_loads;
            check(fonts.width(roles[i], 20, "ABC") == widths[i], "Font role uses the wrong face");
            if (i < 4)
                check(font_loads == before_fonts && texture_loads == before_textures && raster_loads == before_rasters,
                      "Measurement allocated a glyph atlas or rasterized text");
            draws.clear();
            part_draws.clear();
            rendered_faces.clear();
            fonts.draw(roles[i], 20, 42, 80, 0, "ABC");
            if (i < 4)
            {
                check(part_draws.size() == 3, "FreeType drawing did not emit glyph quads from shared atlas");
                check(static_cast<int>(part_draws[0].x) == 40, "Glyph horizontal bearing/padding mismatch");
                check(part_draws[0].texture->point, "FreeType glyph atlas did not use point filtering");
            }
            else
                check(draws.size() == 1 && draws[0].width == widths[i], "System fallback drawing disagreed with measurement");

            draws.clear();
            part_draws.clear();
            rendered_faces.clear();
            const std::string mixed = "AΩB";
            const auto width = fonts.width(roles[i], 26, mixed);
            fonts.draw(roles[i], 26, 19, 80, 0, mixed);
            if (i < 4)
            {
                check(draws.size() == 1 && part_draws.size() == 2, "Missing glyph did not use PGF fallback");
                const auto a = fonts.width(roles[i], 26, "A");
                const auto omega = fonts.width(roles[i], 26, "Ω");
                check(draws[0].x == 19 + a && static_cast<int>(part_draws[1].x) == 19 + a + omega - 1,
                      "Mixed glyph fallback has inconsistent positions");
                check(width == a + omega + fonts.width(roles[i], 26, "B"), "Fallback width differs from glyph advances");
            }
            fonts.finish_frame();
        }
        check(font_loads == 0 && font_frees == 0, "vita2d_load_font_file should no longer be called");

        // Verify repeated measurements reuse cached metrics and never call FT_Load_Glyph.
        const int measured_adv = advance_loads, measured_out = metrics_loads, rasterized = raster_loads;
        for (int i = 0; i < 100; ++i)
            fonts.width(reader::FontRole::Serif, 26, "ABCABCABCABC");
        check(advance_loads == measured_adv && metrics_loads == measured_out && raster_loads == rasterized,
              "Repeated text does not reuse cached glyph metrics");

        // Verify bundled + user fallback routing.
        rendered_faces.clear();
        part_draws.clear();
        fonts.draw(reader::FontRole::Serif, 26, 0, 80, 0, "Ж中");
        check(rendered_faces == std::vector<int>({0, 5}), "Bundled and user fallback coverage is ignored");

        // Verify empty glyph (space) does not consume atlas draws or re-rasterize.
        {
            part_draws.clear();
            const int before_r = raster_loads;
            fonts.draw(reader::FontRole::Serif, 26, 0, 80, 0, "   ");
            check(part_draws.empty(), "Space emitted a texture quad");
            check(raster_loads - before_r <= 1, "Empty glyph was re-rasterized on repeated spaces");
        }

        // Verify large CJK vocabulary (> 4,096 distinct characters) does NOT wipe metric cache
        // and uses FT_Get_Advance without outline loading.
        {
            reader::VitaFonts cjk_book(&pgf);
            std::string vocab;
            for (unsigned code = 0x5000; code < 0x6400; ++code) // 5,120 distinct CJK characters
                vocab += encode_utf8(code);
            const int before_out = metrics_loads, before_ras = raster_loads;
            const int w1 = cjk_book.width(reader::FontRole::Serif, 26, vocab);
            check(w1 == 5120 * mock_advance(5, 26), "Large CJK vocabulary width mismatch");
            check(metrics_loads == before_out && raster_loads == before_ras,
                  "Large CJK measurement loaded outlines or rasterized glyphs");
            const int after_first = advance_loads;
            const int w2 = cjk_book.width(reader::FontRole::Serif, 26, vocab);
            check(w2 == w1 && advance_loads == after_first,
                  "Metric cache wiped mid-book for >4096 distinct CJK characters");
        }

        // Verify sustained CJK page turns (300 distinct CJK glyphs per page) reuse shared atlas
        // with zero font reloads, zero re-rasterization on redraw, and bounded GPU texture count.
        {
            const int retained = texture_loads - texture_frees;
            reader::VitaFonts pages(&pgf);
            std::string page_text;
            for (unsigned code = 0x5000; code < 0x512c; ++code) // 300 distinct CJK chars on one page
                page_text += encode_utf8(code);
            pages.draw(reader::FontRole::Serif, 26, 48, 80, 0, page_text);
            pages.finish_frame();
            const int rasters_after_first = raster_loads;
            const int textures_after_first = texture_loads;
            for (int frame = 0; frame < 30; ++frame)
            {
                pages.draw(reader::FontRole::Serif, 26, 48, 80, 0, page_text);
                pages.finish_frame();
            }
            check(raster_loads == rasters_after_first && texture_loads == textures_after_first,
                  "Redrawing a 300-character CJK page re-rasterized glyphs or allocated textures");
            check(font_loads == 0, "CJK page turns reloaded font files via vita2d_load_font_file");

            // Now draw 2,500 distinct 24x24 CJK glyphs to force multi-page packing and eviction.
            const int frees_before = texture_frees;
            std::string huge;
            for (unsigned code = 0x5000; code < 0x59c4; ++code)
                huge += encode_utf8(code);
            pages.draw(reader::FontRole::Serif, 26, 48, 80, 0, huge);
            check(texture_frees == frees_before, "An atlas texture was freed while its GPU draw was in flight");
            pages.finish_frame();
            check(texture_loads - texture_frees <= retained + 6, "FreeType glyph atlas exceeded 6-page VRAM bound");
        }

        // Verify allocation failure during draw does not crash or change metrics.
        {
            reader::VitaFonts oom(&pgf);
            const int expected = oom.width(reader::FontRole::Serif, 26, "ABC");
            allocation_failure = true;
            oom.draw(reader::FontRole::Serif, 26, 0, 80, 0, "ABC");
            allocation_failure = false;
            check(oom.width(reader::FontRole::Serif, 26, "ABC") == expected,
                  "Atlas allocation failure altered text metrics");
        }

        // Verify lazy firmware PVF routing (cn0, jpn0, kr0, ltn0) and fallback.otf priority.
        {
            enable_pvf = true;
            enable_fallback_ttf = false;
            enable_fallback_otf = true;
            opened_faces.clear();
            reader::VitaFonts pvf_fonts(&pgf);
            check(opened_faces.count(6) && !opened_faces.count(10) && !opened_faces.count(11) &&
                      !opened_faces.count(12) && !opened_faces.count(13),
                  "PVF faces were opened eagerly or fallback.otf was ignored");

            // fallback.otf (id 6) takes priority over cn0.pvf (id 13) for '文' (0x6587) on Serif.
            rendered_faces.clear();
            pvf_fonts.draw(reader::FontRole::Serif, 26, 0, 80, 0, encode_utf8(0x6587) + encode_utf8(0x4e2d) + encode_utf8(0xff0c));
            check(rendered_faces == std::vector<int>({6, 13, 13}),
                  "fallback.otf priority or cn0.pvf Chinese/fullwidth fallback failed");
            check(opened_faces.count(13) && !opened_faces.count(11) && !opened_faces.count(12),
                  "Chinese lookup eagerly opened unrelated Japanese/Korean PVF faces");

            // System role reuses already-cached cn0.pvf glyph (0x4e2d) with 0 rasters,
            // and lazily routes fresh Latin/Chinese/Japanese/Korean scripts to ltn0/cn0/jpn0/kr0.
            const int rasters_before_shared = raster_loads;
            pvf_fonts.draw(reader::FontRole::System, 26, 0, 80, 0, encode_utf8(0x4e2d));
            check(raster_loads == rasters_before_shared,
                  "System role re-rasterized a cn0.pvf glyph already cached in the shared atlas");

            rendered_faces.clear();
            pvf_fonts.draw(reader::FontRole::System, 26, 0, 80, 0,
                           "A" + encode_utf8(0x4e00) + encode_utf8(0x3042) + encode_utf8(0xd55c));
            check(rendered_faces == std::vector<int>({10, 13, 11, 12}),
                  "System font role did not route scripts to the expected PVF faces");
            pvf_fonts.finish_frame();

            enable_pvf = false;
            enable_fallback_ttf = true;
            enable_fallback_otf = false;
        }

        // Verify Home title rendering, kerning, bearing, padding, negative pitch, and cache bound.
        {
            const auto retained = texture_loads - texture_frees;
            reader::VitaFonts title_fonts(&pgf);
            check(title_fonts.title_width(25, "AV") == 23, "Title measurement ignored native-size kerning");
            draws.clear();
            texture_draws.clear();
            title_fonts.draw_title(25, 42, 80, 0, "AVg");
            check(draws.empty() && texture_draws.size() == 1, "Title did not use whole-line texture cache");
            const auto texture = texture_draws.back().texture;
            check(texture->point && texture_draws.back().x == 39 && texture_draws.back().y == 58,
                  "Title bearing or baseline changed");
            check(texture->height == 28, "Title texture clipped the descender");
            for (unsigned row = 0; row < texture->height; ++row)
                for (unsigned col = 0; col < texture->stride; ++col)
                    if (row < 2 || row >= texture->height - 2 || col < 2 || col >= texture->width - 2)
                        check(texture->data[row * texture->stride + col] == 0,
                              "Title texture has uninitialized edge padding");
            check(texture->data[2 * texture->stride + 2] == 255 && texture->data[2 * texture->stride + 3] == 128,
                  "Glyph alpha or source stride was copied incorrectly");
            const auto cached_textures = texture_loads;
            for (int i = 0; i < 10; ++i)
                title_fonts.draw_title(25, 42, 80, 0, "AVg");
            check(texture_loads == cached_textures, "Stable title is rerasterized every frame");
            title_fonts.draw_title(25, 42, 80, 0, "N");
            check(texture_draws.back().texture->data[2 * texture_draws.back().texture->stride + 2] == 16,
                  "Negative bitmap pitch is mishandled");
            draws.clear();
            part_draws.clear();
            rendered_faces.clear();
            title_fonts.draw_title(25, 42, 80, 0, "AΩB");
            check(draws.size() == 1 && part_draws.size() == 2, "Title path broke missing-glyph fallback");
            for (int i = 0; i < 20; ++i)
                title_fonts.draw_title(25, 42, 80, 0, "Title " + std::to_string(i));
            title_fonts.finish_frame();
            check(texture_loads - texture_frees == retained + 9,
                  "Title texture cache (8) + shared glyph atlas (1) is not bounded");
        }

        fonts.finish_frame();

        // Verify true Bold/Italic/BoldItalic routing, FreeType synthesis fallback,
        // and custom font directory scanning & family grouping.
        {
            char tmpl[] = "/tmp/nr-fonts-XXXXXX";
            char *dir_ptr = mkdtemp(tmpl);
            check(dir_ptr != nullptr, "Could not create temp font directory");
            const std::string font_dir = dir_ptr;
            const auto touch = [&](const std::string &name)
            {
                std::ofstream out(font_dir + "/" + name);
                out << "mock";
            };
            touch("Bookerly-Regular.ttf");
            touch("Bookerly-Bold.ttf");
            touch("Bookerly-Italic.ttf");
            touch("SoloFont.otf");
            touch("fallback.ttf"); // Must be excluded from selectable custom families.
            touch("README.txt");

            enable_literata_variants = true;
            reader::VitaFonts styled(&pgf, font_dir);
            const auto &custom = styled.custom_fonts();
            check(custom.size() == 2 && custom[0].name == "Bookerly" && custom[1].name == "SoloFont",
                  "Custom font scanning did not group families or exclude fallback.ttf");
            check(!custom[0].regular.empty() && !custom[0].bold.empty() && !custom[0].italic.empty(),
                  "Custom font family did not group Bold and Italic variants");

            // Literata has true Bold/Italic/BoldItalic faces -> zero synthesis calls!
            embolden_calls = oblique_calls = 0;
            rendered_faces.clear();
            styled.draw(reader::FontRole::Serif, 20, 0, 20, 0, "A", reader::FontStyle::Italic);
            styled.draw(reader::FontRole::Serif, 20, 0, 20, 0, "A", reader::FontStyle::Bold);
            styled.draw(reader::FontRole::Serif, 20, 0, 20, 0, "A", reader::FontStyle::BoldItalic);
            check(embolden_calls == 0 && oblique_calls == 0, "True Literata Bold/Italic triggered synthesis");
            check(rendered_faces.size() == 3 && rendered_faces[0] == 21 && rendered_faces[1] == 22 && rendered_faces[2] == 23,
                  "True Literata variants did not route to dedicated faces");

            // Atkinson mock omits variant files -> exercises FreeType outline synthesis!
            embolden_calls = oblique_calls = 0;
            styled.draw(reader::FontRole::Sans, 20, 0, 20, 0, "A", reader::FontStyle::Italic);
            styled.draw(reader::FontRole::Sans, 20, 0, 20, 0, "A", reader::FontStyle::Bold);
            styled.draw(reader::FontRole::Sans, 20, 0, 20, 0, "A", reader::FontStyle::BoldItalic);
            check(oblique_calls == 2 && embolden_calls == 2,
                  "Missing Bold/Italic variants did not invoke FreeType outline synthesis");

            // Custom family selection routes true Bold/Italic and synthesizes missing BoldItalic.
            check(styled.select_custom_font("Bookerly") && styled.active_custom_font() == "Bookerly",
                  "Could not select Bookerly custom family");
            // Off-thread FontMeasurer parity with VitaFonts::line_measure across Serif, Sans, and Custom.
            {
                auto measurer = styled.create_measurer();
                const std::string sample = "Hello, world! Typography & CJK check.";
                for (const auto role : {reader::FontRole::Serif, reader::FontRole::Sans, reader::FontRole::Custom})
                {
                    auto main_m = styled.line_measure(role, 26);
                    auto worker_m = measurer->line_measure(styled.measure_spec(role, 26));
                    const int w_main = main_m(sample, 0, sample.size(), true);
                    const int w_work = worker_m(sample, 0, sample.size(), true);
                    check(w_main > 0 && w_main == w_work, "FontMeasurer width diverged from VitaFonts::line_measure");
                }
            }
            embolden_calls = oblique_calls = 0;
            rendered_faces.clear();
            styled.draw(reader::FontRole::Custom, 20, 0, 20, 0, "A", reader::FontStyle::Regular);
            styled.draw(reader::FontRole::Custom, 20, 0, 20, 0, "A", reader::FontStyle::Bold);
            styled.draw(reader::FontRole::Custom, 20, 0, 20, 0, "A", reader::FontStyle::Italic);
            styled.draw(reader::FontRole::Custom, 20, 0, 20, 0, "A", reader::FontStyle::BoldItalic);
            check(rendered_faces.size() == 4 && rendered_faces[0] == 40 && rendered_faces[1] == 41 &&
                      rendered_faces[2] == 42 && rendered_faces[3] == 41 && oblique_calls == 1 && embolden_calls == 0,
                  "Bookerly custom family did not route Regular/Bold/Italic and synthesize Bold+Oblique");

            check(styled.select_custom_font("SoloFont") && styled.active_custom_font() == "SoloFont",
                  "Could not switch custom family to SoloFont");
            check(!styled.select_custom_font("DeletedFont") && styled.active_custom_font().empty(),
                  "Missing custom font did not clear active selection");
            styled.finish_frame();

            for (const char *f : {"Bookerly-Regular.ttf", "Bookerly-Bold.ttf", "Bookerly-Italic.ttf",
                                  "SoloFont.otf", "fallback.ttf", "README.txt"})
                std::remove((font_dir + "/" + f).c_str());
            rmdir(font_dir.c_str());
        }

        failed_face = 2;
        reader::VitaFonts missing(&pgf);
        check(!missing.complete(), "Missing reader font is not reported");
        check(missing.width(reader::FontRole::Serif, 20, "ABC") == 30, "Missing reader font does not fall back safely");
        check(missing.width(reader::FontRole::Sans, 20, "ABC") == 39, "A missing font breaks other reading faces");
        std::cout << "Vita font routing, atlas, PVF, and CJK performance tests passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
