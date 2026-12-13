#include "vita_ui.hpp"
#include <vita2d.h>
#include <algorithm>
#include <cmath>
#include <array>
#include <cstring>

namespace reader
{
    namespace visual
    {
        namespace
        {
            const ThemeColors k_themes[ui_theme_count] = {
                // 0: MidnightViolet (flat dark violet — signature default)
                {color(18, 16, 26), color(18, 16, 26), color(23, 20, 34),
                 color(23, 20, 34), color(23, 20, 34),
                 color(29, 26, 43), color(39, 35, 58),
                 color(53, 46, 77), color(85, 73, 122),
                 color(184, 131, 244), color(56, 39, 86),
                 color(246, 243, 250), color(172, 164, 192),
                 color(8, 6, 14), color(64, 70, 96),
                 color(126, 222, 154), color(240, 122, 108)},
                // 1: TrueOled (pure pixel-off #000000 black for PCH-1000 OLED)
                {color(0, 0, 0), color(0, 0, 0), color(8, 8, 12),
                 color(8, 8, 12), color(8, 8, 12),
                 color(16, 16, 22), color(26, 26, 36),
                 color(42, 42, 58), color(77, 72, 107),
                 color(180, 132, 250), color(45, 32, 71),
                 color(246, 246, 250), color(156, 156, 174),
                 color(0, 0, 0), color(46, 48, 64),
                 color(126, 224, 150), color(242, 118, 104)},
                // 2: SlateIndigo (cool midnight navy-slate with sky-blue accent)
                {color(14, 20, 31), color(14, 20, 31), color(18, 26, 40),
                 color(18, 26, 40), color(18, 26, 40),
                 color(24, 34, 52), color(33, 48, 72),
                 color(47, 66, 96), color(78, 110, 158),
                 color(110, 178, 252), color(30, 58, 95),
                 color(240, 245, 252), color(158, 176, 202),
                 color(7, 11, 18), color(48, 66, 94),
                 color(122, 220, 164), color(242, 134, 110)},
                // 3: WarmSepia (cozy espresso-umber dark with warm amber-gold accent)
                {color(24, 19, 15), color(24, 19, 15), color(31, 24, 19),
                 color(31, 24, 19), color(31, 24, 19),
                 color(39, 31, 25), color(52, 42, 33),
                 color(75, 60, 48), color(120, 95, 75),
                 color(234, 172, 98), color(78, 55, 30),
                 color(246, 238, 226), color(186, 168, 148),
                 color(12, 9, 7), color(76, 62, 50),
                 color(148, 214, 138), color(238, 126, 96)},
                // 4: Graphite (classic neutral dark grey with cool silver-blue accent)
                {color(22, 22, 24), color(22, 22, 24), color(28, 28, 31),
                 color(28, 28, 31), color(28, 28, 31),
                 color(35, 35, 39), color(47, 47, 53),
                 color(64, 64, 72), color(104, 104, 116),
                 color(166, 196, 238), color(50, 58, 70),
                 color(244, 244, 246), color(164, 164, 174),
                 color(10, 10, 12), color(60, 60, 68),
                 color(132, 218, 158), color(240, 126, 112)},
                // 5: ForestSage (calm deep pine-charcoal with soft sage-mint accent)
                {color(16, 25, 22), color(16, 25, 22), color(20, 32, 28),
                 color(20, 32, 28), color(20, 32, 28),
                 color(26, 40, 35), color(36, 54, 48),
                 color(52, 77, 68), color(82, 122, 108),
                 color(124, 212, 164), color(32, 68, 52),
                 color(240, 247, 243), color(158, 182, 170),
                 color(8, 13, 11), color(44, 66, 58),
                 color(136, 226, 166), color(242, 134, 112)}};
            UiTheme g_active_theme = UiTheme::MidnightViolet;
            vita2d_texture *g_icon_atlas = nullptr;
            constexpr int k_icon_cols = 8;
            constexpr int k_icon_rows = 5;
            constexpr int k_icon_cell = 48;
            constexpr int k_icon_count = 39;
        }
        bool init_icons(const char *atlas_path)
        {
            shutdown_icons();
            if (!atlas_path || !*atlas_path)
                return false;
            vita2d_texture *tex = vita2d_load_PNG_file(atlas_path);
            if (!tex)
                return false;
            if (vita2d_texture_get_width(tex) < k_icon_cols * k_icon_cell ||
                vita2d_texture_get_height(tex) < k_icon_rows * k_icon_cell)
            {
                vita2d_free_texture(tex);
                return false;
            }
            vita2d_texture_set_filters(tex, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
            g_icon_atlas = tex;
            return true;
        }
        void shutdown_icons()
        {
            if (g_icon_atlas)
            {
                vita2d_free_texture(g_icon_atlas);
                g_icon_atlas = nullptr;
            }
        }
        bool icons_loaded() { return g_icon_atlas != nullptr; }
        const ThemeColors &theme_colors(UiTheme theme)
        {
            const int idx = std::max(0, std::min(ui_theme_count - 1, static_cast<int>(theme)));
            return k_themes[idx];
        }
        const ThemeColors &active_theme() { return theme_colors(g_active_theme); }
        void set_active_theme(UiTheme theme)
        {
            const int idx = std::max(0, std::min(ui_theme_count - 1, static_cast<int>(theme)));
            g_active_theme = static_cast<UiTheme>(idx);
        }
        UiTheme current_theme_id() { return g_active_theme; }

        unsigned mix(unsigned a, unsigned b, float amount)
        {
            unsigned result = 0xff000000u;
            for (unsigned shift = 0; shift < 24; shift += 8)
                result |= static_cast<unsigned>(((a >> shift) & 255) * (1 - amount) + ((b >> shift) & 255) * amount) << shift;
            return result;
        }
        void gradient(int x, int y, int width, int height, unsigned top, unsigned bottom)
        {
            if (width <= 0 || height <= 0)
                return;
            // Preserve every original scanline color (including mix's rounding), but
            // submit all rows together instead of up to 500 individual GPU commands.
            auto *vertices = static_cast<vita2d_color_vertex *>(vita2d_pool_memalign(height * 6 * sizeof(vita2d_color_vertex), 8));
            if (!vertices)
            {
                for (int i = 0; i < height; ++i)
                    vita2d_draw_rectangle(x, y + i, width, 1, mix(top, bottom, float(i) / std::max(1, height - 1)));
                return;
            }
            for (int i = 0; i < height; ++i)
            {
                const auto color = mix(top, bottom, float(i) / std::max(1, height - 1));
                const vita2d_color_vertex a{float(x), float(y + i), 0.5f, color}, b{float(x + width), float(y + i), 0.5f, color};
                const vita2d_color_vertex c{float(x), float(y + i + 1), 0.5f, color}, d{float(x + width), float(y + i + 1), 0.5f, color};
                auto *row = vertices + i * 6;
                row[0] = a;
                row[1] = b;
                row[2] = c;
                row[3] = b;
                row[4] = d;
                row[5] = c;
            }
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, vertices, height * 6);
        }
        void rounded(int x, int y, int width, int height, unsigned fill, int radius)
        {
            radius = std::min(radius, std::min(width, height) / 2);
            vita2d_draw_rectangle(x + radius, y, width - 2 * radius, height, fill);
            vita2d_draw_rectangle(x, y + radius, width, height - 2 * radius, fill);
            for (const auto cx : {x + radius, x + width - radius})
                for (const auto cy : {y + radius, y + height - radius})
                    vita2d_draw_fill_circle(cx, cy, radius, fill);
        }
        void panel(int x, int y, int width, int height, bool selected)
        {
            card(x, y, width, height, selected ? CardStyle::Accent : CardStyle::Standard, selected, 9);
        }
        namespace
        {
            unsigned alpha(unsigned tint, unsigned opacity) { return (tint & 0xffffffu) | (opacity << 24); }
            unsigned blend(unsigned a, unsigned b, float t)
            {
                unsigned result = 0;
                for (unsigned shift = 0; shift < 32; shift += 8)
                    result |= static_cast<unsigned>(((a >> shift) & 255) * (1 - t) + ((b >> shift) & 255) * t) << shift;
                return result;
            }
            // Non-overlapping horizontal triangles give exact vertical color interpolation,
            // including alpha. Eight segments per quarter keep nine-pixel corners smooth.
            struct ButtonMesh
            {
                std::array<vita2d_color_vertex, 1024> vertices;
                std::size_t count = 0;
                void shape(float x, float y, float w, float h, float radius, unsigned top, unsigned bottom)
                {
                    if (w <= 0 || h <= 0)
                        return;
                    const float r = std::min(radius, std::min(w, h) / 2);
                    static const auto inset = []
                    {
                        std::array<float, 9> values{};
                        for (int i = 0; i <= 8; ++i)
                        {
                            const float t = i / 8.f;
                            values[i] = 1 - std::sqrt(1 - (1 - t) * (1 - t));
                        }
                        return values;
                    }();
                    const auto edge = [&](int i)
                    {
                        if (i <= 8)
                            return std::array<float, 2>{{r * i / 8.f, r * inset[i]}};
                        const int j = 17 - i;
                        return std::array<float, 2>{{h - r * j / 8.f, r * inset[j]}};
                    };
                    for (int i = 0; i < 17; ++i)
                    {
                        if (count + 6 > vertices.size())
                            return;
                        const auto a = edge(i), b = edge(i + 1);
                        const unsigned ca = top == bottom ? top : blend(top, bottom, a[0] / h);
                        const unsigned cb = top == bottom ? bottom : blend(top, bottom, b[0] / h);
                        const vita2d_color_vertex tl{x + a[1], y + a[0], 0.5f, ca}, tr{x + w - a[1], y + a[0], 0.5f, ca};
                        const vita2d_color_vertex bl{x + b[1], y + b[0], 0.5f, cb}, br{x + w - b[1], y + b[0], 0.5f, cb};
                        for (const auto &v : {tl, tr, bl, tr, br, bl})
                            vertices[count++] = v;
                    }
                }
                void draw() const
                {
                    if (!count)
                        return;
                    const auto bytes = count * sizeof(vita2d_color_vertex);
                    auto *data = static_cast<vita2d_color_vertex *>(vita2d_pool_memalign(bytes, 8));
                    if (!data)
                        return;
                    std::memcpy(data, vertices.data(), bytes);
                    vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, data, count);
                }
            };
        }
        void card(int x, int y, int width, int height, CardStyle style, bool selected, int radius)
        {
            if (width < 4 || height < 4)
                return;
            const auto &t = active_theme();
            const float r = static_cast<float>(std::min(radius, std::min(width, height) / 2));
            ButtonMesh mesh;
            unsigned rim = selected ? t.accent : t.border;
            unsigned face = t.surface;
            if (style == CardStyle::Standard)
            {
                rim = selected ? t.accent : t.border;
                face = selected ? t.surface_raised : t.surface;
            }
            else if (style == CardStyle::Elevated)
            {
                rim = selected ? t.accent : t.border_bright;
                face = selected ? mix(t.surface_raised, t.accent_soft, 0.35f) : t.surface_raised;
            }
            else if (style == CardStyle::Glass)
            {
                rim = selected ? t.accent : t.border;
                face = alpha(t.surface, 232);
            }
            else if (style == CardStyle::Recessed)
            {
                rim = alpha(t.border, 170);
                face = mix(t.bg_top, t.surface, 0.45f);
            }
            else if (style == CardStyle::Accent)
            {
                rim = t.accent;
                face = selected ? mix(t.accent_soft, t.accent, 0.28f) : t.accent_soft;
            }
            mesh.shape(x, y, width, height, r, rim, rim);
            mesh.shape(x + 1, y + 1, width - 2, height - 2, std::max(0.f, r - 1.f), face, face);
            mesh.draw();
        }
        void cover_frame(int x, int y, int width, int height, int radius, bool selected)
        {
            if (width < 4 || height < 4)
                return;
            const auto &t = active_theme();
            const float r = static_cast<float>(std::min(radius, std::min(width, height) / 2));
            ButtonMesh mesh;
            const unsigned rim = selected ? t.accent : t.border;
            mesh.shape(x, y, width, height, r, rim, rim);
            mesh.shape(x + 1, y + 1, width - 2, height - 2, std::max(0.f, r - 1.f), t.surface, t.surface);
            mesh.draw();
        }
        void divider(int x, int y, int length, bool vertical, unsigned tint)
        {
            if (length <= 0)
                return;
            const unsigned col = tint ? tint : active_theme().border;
            if (vertical)
                vita2d_draw_rectangle(x, y, 1, length, col);
            else
                vita2d_draw_rectangle(x, y, length, 1, col);
        }
        void pill(int x, int y, int width, int height, unsigned fill, unsigned border_color, bool active)
        {
            if (width < 4 || height < 4)
                return;
            const float r = height * 0.5f;
            ButtonMesh mesh;
            const unsigned face = active ? mix(fill, active_theme().accent, 0.12f) : fill;
            if (border_color)
            {
                mesh.shape(x, y, width, height, r, border_color, border_color);
                mesh.shape(x + 1, y + 1, width - 2, height - 2, std::max(0.f, r - 1.f), face, face);
            }
            else
            {
                mesh.shape(x, y, width, height, r, face, face);
            }
            mesh.draw();
        }
        void toggle_switch(int x, int y, bool on, bool focused)
        {
            const auto &t = active_theme();
            const int w = 44, h = 24;
            ButtonMesh mesh;
            const unsigned rim = on ? t.accent : (focused ? t.border_bright : t.border);
            const unsigned track = on ? t.accent : mix(t.bg_top, t.surface, 0.55f);
            mesh.shape(x, y, w, h, h * 0.5f, rim, rim);
            mesh.shape(x + 1, y + 1, w - 2, h - 2, (h - 2) * 0.5f, track, track);
            const float kx = on ? static_cast<float>(x + w - 12) : static_cast<float>(x + 12);
            const float ky = static_cast<float>(y + h / 2);
            const unsigned knob = on ? color(255, 255, 255) : mix(t.muted, t.text, 0.40f);
            mesh.shape(kx - 8.f, ky - 8.f, 16.f, 16.f, 8.f, knob, knob);
            mesh.draw();
        }
        void color_swatch(int cx, int cy, int radius, unsigned fill, unsigned rim, bool selected)
        {
            if (radius < 3)
                return;
            const auto &t = active_theme();
            ButtonMesh mesh;
            const float r = static_cast<float>(radius);
            if (selected)
                mesh.shape(cx - r - 3.f, cy - r - 3.f, 2 * (r + 3.f), 2 * (r + 3.f), r + 3.f, t.accent, t.accent);
            mesh.shape(cx - r - 1.f, cy - r - 1.f, 2 * (r + 1.f), 2 * (r + 1.f), r + 1.f, rim, rim);
            mesh.shape(cx - r, cy - r, 2 * r, 2 * r, r, fill, fill);
            mesh.draw();
        }
        void focus_ring(float x, float y, float width, float height, float radius, float alpha_scale)
        {
            if (width < 4.f || height < 4.f || alpha_scale <= 0.01f)
                return;
            const auto &t = active_theme();
            ButtonMesh mesh;
            static const auto directions = []
            {
                std::array<std::array<float, 2>, 36> points{};
                for (int corner = 0; corner < 4; ++corner)
                    for (int i = 0; i <= 8; ++i)
                    {
                        const float angle = (corner * 8 + i) * 3.14159265f / 16;
                        points[corner * 9 + i] = {{std::cos(angle), std::sin(angle)}};
                    }
                return points;
            }();
            const float r = std::min(radius, std::min(width, height) * 0.5f);
            const auto emit_band = [&](float inner, float outer, unsigned inner_col, unsigned outer_col)
            {
                const auto vertex = [&](int index, float rad, unsigned col)
                {
                    const int corner = index / 9;
                    const float cx = x + (corner == 0 || corner == 3 ? width - r : r);
                    const float cy = y + (corner < 2 ? height - r : r);
                    return vita2d_color_vertex{cx + directions[index][0] * rad, cy + directions[index][1] * rad, 0.5f, col};
                };
                for (int i = 0; i < 36; ++i)
                {
                    if (mesh.count + 6 > mesh.vertices.size())
                        return;
                    const int j = (i + 1) % 36;
                    const auto a = vertex(i, outer, outer_col), b = vertex(j, outer, outer_col);
                    const auto c = vertex(i, inner, inner_col), d = vertex(j, inner, inner_col);
                    for (const auto &v : {a, b, c, b, d, c})
                        mesh.vertices[mesh.count++] = v;
                }
            };
            const float s = std::max(0.f, std::min(1.f, alpha_scale));
            // Crisp Flat 2.0 solid accent ring — unmistakable on OLED and LCD without soft haze.
            const unsigned ring_col = alpha(t.accent, static_cast<unsigned>(255 * s));
            emit_band(r, r + 2.4f, ring_col, ring_col);
            mesh.draw();
        }
        void toast_box(int x, int y, int width, int height, float opacity)
        {
            if (width < 12 || height < 8 || opacity <= 0.01f)
                return;
            const auto &t = active_theme();
            const float op = std::max(0.f, std::min(1.f, opacity));
            const float r = height * 0.5f;
            ButtonMesh mesh;
            // Subtle floating offset shadow reserved for overlays.
            mesh.shape(x, y + 4, width, height, r,
                       alpha(t.shadow, static_cast<unsigned>(115 * op)), alpha(t.shadow, static_cast<unsigned>(115 * op)));
            mesh.shape(x, y, width, height, r,
                       alpha(t.border_bright, static_cast<unsigned>(235 * op)), alpha(t.border_bright, static_cast<unsigned>(235 * op)));
            mesh.shape(x + 1, y + 1, width - 2, height - 2, std::max(0.f, r - 1.f),
                       alpha(t.surface_raised, static_cast<unsigned>(250 * op)), alpha(t.surface_raised, static_cast<unsigned>(250 * op)));
            mesh.draw();
        }
        void bookmark_ribbon(int x, int y, int width, int height, unsigned top_color, unsigned bottom_color)
        {
            if (width < 6 || height < 10)
                return;
            (void)bottom_color;
            const int notch = std::min(width / 2, height / 3);
            const int body_h = height - notch;
            const float fx = static_cast<float>(x), fy = static_cast<float>(y);
            const float fw = static_cast<float>(width), fb = static_cast<float>(body_h), fh = static_cast<float>(height);
            const float mx = fx + fw * 0.5f;
            ButtonMesh mesh;
            const auto push = [&](float ax, float ay, float bx, float by, float cx, float cy)
            {
                if (mesh.count + 3 > mesh.vertices.size())
                    return;
                mesh.vertices[mesh.count++] = {ax, ay, 0.5f, top_color};
                mesh.vertices[mesh.count++] = {bx, by, 0.5f, top_color};
                mesh.vertices[mesh.count++] = {cx, cy, 0.5f, top_color};
            };
            // Crisp flat swallowtail ribbon in a single draw call.
            push(fx, fy, fx + fw, fy, fx, fy + fb);
            push(fx + fw, fy, fx + fw, fy + fb, fx, fy + fb);
            push(fx, fy + fb, mx, fy + fb, fx, fy + fh);
            push(mx, fy + fb, fx + fw, fy + fb, fx + fw, fy + fh);
            mesh.draw();
        }
        void procedural_cover_bg(int x, int y, int width, int height, std::uint32_t seed)
        {
            if (width < 8 || height < 8)
                return;
            struct CoverTone
            {
                unsigned base, spine, accent;
            };
            // Flat minimal editorial book-jacket palettes.
            static const CoverTone k_tones[8] = {
                {color(46, 36, 72), color(31, 24, 50), color(188, 142, 246)},  // Matte plum
                {color(24, 54, 66), color(16, 38, 48), color(118, 206, 224)},  // Slate teal
                {color(72, 30, 42), color(50, 20, 29), color(236, 144, 160)},  // Oxblood rose
                {color(28, 54, 44), color(18, 38, 30), color(136, 212, 168)},  // Forest sage
                {color(30, 42, 72), color(20, 29, 52), color(130, 178, 248)},  // Editorial indigo
                {color(76, 44, 28), color(54, 30, 18), color(236, 176, 114)},  // Terracotta
                {color(44, 48, 58), color(30, 33, 40), color(178, 192, 214)},  // Graphite slate
                {color(66, 54, 32), color(46, 37, 21), color(226, 198, 128)}}; // Ochre bronze
            const auto &tone = k_tones[seed % 8u];
            ButtonMesh mesh;
            mesh.shape(x, y, width, height, 5.f, tone.base, tone.base);
            // Crisp flat left color-block spine strip (no shadow/gloss).
            const int spine_w = std::max(5, std::min(10, width / 14));
            mesh.shape(x, y, spine_w, height, 3.f, tone.spine, tone.spine);
            // Minimal geometric editorial accent rules.
            if (height >= 80)
            {
                const int pad = spine_w + 10;
                const int bw = std::max(8, width - pad - 10);
                mesh.shape(x + pad, y + 14, bw, 3, 1.f, tone.accent, tone.accent);
                mesh.shape(x + pad, y + height - 24, bw, 1, 0.f, alpha(tone.accent, 130), alpha(tone.accent, 130));
            }
            mesh.draw();
        }
        void button(int x, int y, int width, int height, ButtonState state, ButtonStyle style)
        {
            if (width < 4 || height < 4)
                return;
            const auto &t = active_theme();
            const bool focused = state == ButtonState::Focused, pressed = state == ButtonState::Pressed;
            const bool disabled = state == ButtonState::Disabled;
            const bool primary = style == ButtonStyle::Primary;
            const float r = height * 0.5f;
            ButtonMesh mesh;
            const unsigned opacity = disabled ? 140u : 255u;
            unsigned rim = primary ? t.accent : t.border_bright;
            unsigned face = primary ? t.accent_soft : t.surface_raised;
            if (disabled)
            {
                rim = alpha(t.border, 110);
                face = alpha(t.surface, opacity);
            }
            else if (pressed)
            {
                rim = t.accent;
                face = primary ? mix(t.accent_soft, t.bg_top, 0.35f) : mix(t.surface, t.bg_top, 0.35f);
            }
            else if (focused)
            {
                rim = t.accent;
                face = primary ? mix(t.accent_soft, t.accent, 0.32f) : mix(t.surface_raised, t.accent_soft, 0.55f);
            }
            mesh.shape(x, y, width, height, r, rim, rim);
            mesh.shape(x + 1, y + 1, width - 2, height - 2, std::max(0.f, r - 1.f), face, face);
            mesh.draw();
        }
        void popup(const ui::Rect &box)
        {
            const auto &t = active_theme();
            ButtonMesh mesh;
            // Clean Flat 2.0 elevation shadow reserved for floating sheets.
            mesh.shape(box.x, box.y + 5, box.width, box.height, 10.f, alpha(t.shadow, 135), alpha(t.shadow, 135));
            mesh.shape(box.x, box.y, box.width, box.height, 10.f, t.border_bright, t.border_bright);
            mesh.shape(box.x + 1, box.y + 1, box.width - 2, box.height - 2, 9.f, t.surface_raised, t.surface_raised);
            mesh.draw();
        }
        void reading_card(int x, int y, int width, int height)
        {
            card(x, y, width, height, CardStyle::Glass, false, 10);
        }
        void button_focus(int x, int y, int width, int height)
        {
            if (width < 4 || height < 4)
                return;
            const auto &t = active_theme();
            ButtonMesh mesh;
            static const auto directions = []
            {
                std::array<std::array<float, 2>, 36> points{};
                for (int corner = 0; corner < 4; ++corner)
                    for (int i = 0; i <= 8; ++i)
                    {
                        const float angle = (corner * 8 + i) * 3.14159265f / 16;
                        points[corner * 9 + i] = {{std::cos(angle), std::sin(angle)}};
                    }
                return points;
            }();
            const float r = std::min(9, std::min(width, height) / 2);
            const auto vertex = [&](int index, float radius)
            {
                const int corner = index / 9;
                const float cx = x + (corner == 0 || corner == 3 ? width - r : r);
                const float cy = y + (corner < 2 ? height - r : r);
                return vita2d_color_vertex{cx + directions[index][0] * radius, cy + directions[index][1] * radius, 0.5f,
                                           alpha(t.accent, radius > r ? 170 : 230)};
            };
            for (int i = 0; i < 36; ++i)
            {
                const int j = (i + 1) % 36;
                const auto a = vertex(i, r + 2), b = vertex(j, r + 2), c = vertex(i, r), d = vertex(j, r);
                for (const auto &v : {a, b, c, b, d, c})
                    mesh.vertices[mesh.count++] = v;
            }
            mesh.draw();
        }
        int controller_icon_width(ControllerButton key)
        {
            return key == ControllerButton::None ? 0 : key == ControllerButton::Start ? 70
                                                   : key == ControllerButton::Select  ? 78
                                                                                      : 30;
        }
        void hint_bar(int width, int height, int y_offset)
        {
            const auto &t = active_theme();
            const unsigned fill = alpha(t.chrome_bottom, 248);
            const float top = static_cast<float>(height - hint_bar_height + y_offset);
            const float w = static_cast<float>(width);
            const float h = static_cast<float>(height + y_offset);
            const vita2d_color_vertex vertices[] = {
                {0, top, 0.5f, fill}, {w, top, 0.5f, fill}, {0, h, 0.5f, fill}, {w, top, 0.5f, fill}, {w, h, 0.5f, fill}, {0, h, 0.5f, fill}};
            auto *data = static_cast<vita2d_color_vertex *>(vita2d_pool_memalign(sizeof(vertices), 8));
            if (!data)
                return;
            std::memcpy(data, vertices, sizeof(vertices));
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, data, 6);
            vita2d_draw_rectangle(0, top, w, 1, t.border);
        }
        void controller_icon_scaled(ControllerButton key, int x, int center_y, float scale, unsigned tint)
        {
            if (key == ControllerButton::None || scale <= 0.1f)
                return;
            const auto &t = active_theme();
            ButtonMesh mesh;
            const auto triangle = [&](vita2d_color_vertex a, vita2d_color_vertex b, vita2d_color_vertex c)
            {
                if (mesh.count + 3 > mesh.vertices.size())
                    return;
                mesh.vertices[mesh.count++] = a;
                mesh.vertices[mesh.count++] = b;
                mesh.vertices[mesh.count++] = c;
            };
            const auto foreground = tint == text ? color(255, 255, 255) : tint;
            const auto disc_bg = t.badge_bg;
            const auto disc = [&](float cx, float cy, float radius, unsigned fill)
            {
                mesh.shape(cx - radius, cy - radius, 2 * radius, 2 * radius, radius, fill, fill);
            };
            const auto stroke = [&](float ax, float ay, float bx, float by, float width)
            {
                const float dx = bx - ax, dy = by - ay, length = std::sqrt(dx * dx + dy * dy);
                if (length == 0)
                    return;
                const float ox = -dy * width / (2 * length), oy = dx * width / (2 * length);
                const vita2d_color_vertex a{ax + ox, ay + oy, 0.5f, foreground}, b{bx + ox, by + oy, 0.5f, foreground};
                const vita2d_color_vertex c{ax - ox, ay - oy, 0.5f, foreground}, d{bx - ox, by - oy, 0.5f, foreground};
                triangle(a, b, c);
                triangle(b, d, c);
                disc(ax, ay, width / 2, foreground);
                disc(bx, by, width / 2, foreground);
            };
            static const auto circle = []
            {
                std::array<std::array<float, 2>, 49> points{};
                for (int i = 0; i <= 48; ++i)
                    points[i] = {{std::cos(i * 6.2831853f / 48), std::sin(i * 6.2831853f / 48)}};
                return points;
            }();
            const float w = controller_icon_width(key) * scale;
            const float h = 30.f * scale;
            const float cx = x + w * 0.5f, cy = static_cast<float>(center_y);
            const auto ring = [&](float radius, float width)
            {
                for (int i = 0; i < 48; ++i)
                {
                    const auto point = [&](int j, float r, unsigned col)
                    {
                        return vita2d_color_vertex{cx + circle[j][0] * r, cy + circle[j][1] * r, 0.5f, col};
                    };
                    const auto a = point(i, radius, foreground), b = point(i + 1, radius, foreground);
                    const auto c = point(i, radius - width, foreground), d = point(i + 1, radius - width, foreground);
                    triangle(a, b, c);
                    triangle(b, d, c);
                }
            };
            if (key == ControllerButton::Start || key == ControllerButton::Select || key == ControllerButton::L || key == ControllerButton::R)
            {
                const float radius = (key == ControllerButton::L || key == ControllerButton::R ? 6.f : 15.f) * scale;
                mesh.shape(x, cy - h * 0.5f, w, h, radius, disc_bg, disc_bg);
            }
            else
            {
                disc(cx, cy, 15.f * scale, disc_bg);
                if (key == ControllerButton::Cross)
                {
                    stroke(cx - 5.7f * scale, cy - 5.7f * scale, cx + 5.7f * scale, cy + 5.7f * scale, 2.9f * scale);
                    stroke(cx - 5.7f * scale, cy + 5.7f * scale, cx + 5.7f * scale, cy - 5.7f * scale, 2.9f * scale);
                }
                else if (key == ControllerButton::Circle)
                    ring(7.6f * scale, 2.9f * scale);
                else if (key == ControllerButton::Square)
                {
                    mesh.shape(cx - 7.f * scale, cy - 7.f * scale, 14.f * scale, 14.f * scale, 1.6f * scale, foreground, foreground);
                    mesh.shape(cx - 4.1f * scale, cy - 4.1f * scale, 8.2f * scale, 8.2f * scale, 0, disc_bg, disc_bg);
                }
                else if (key == ControllerButton::Triangle)
                {
                    const float top = cy + 0.5f * scale - 13.2f * 0.58f * scale;
                    const float bottom = cy + 0.5f * scale + 13.2f * 0.42f * scale;
                    stroke(cx, top, cx + 7.5f * scale, bottom, 2.9f * scale);
                    stroke(cx + 7.5f * scale, bottom, cx - 7.5f * scale, bottom, 2.9f * scale);
                    stroke(cx - 7.5f * scale, bottom, cx, top, 2.9f * scale);
                }
            }
            mesh.draw();
        }
        void controller_icon(ControllerButton key, int x, int center_y, unsigned tint)
        {
            controller_icon_scaled(key, x, center_y, 1.0f, tint);
        }
        void progress(int x, int y, int width, float fraction, int height)
        {
            const auto &t = active_theme();
            rounded(x, y, width, height, mix(t.bg_top, t.border, 0.65f), height / 2);
            const int filled = static_cast<int>(width * std::max(0.f, std::min(1.f, fraction)));
            if (filled > 0)
                rounded(x, y, std::max(height, filled), height, t.accent, height / 2);
        }
        void icon(Icon kind, int x, int y, unsigned tint, float scale)
        {
            if (scale <= 0.05f)
                return;
            if (g_icon_atlas)
            {
                const int idx = static_cast<int>(kind);
                if (idx >= 0 && idx < k_icon_count)
                {
                    const float u = static_cast<float>((idx % k_icon_cols) * k_icon_cell);
                    const float v = static_cast<float>((idx / k_icon_cols) * k_icon_cell);
                    const float draw_size = 24.f * scale;
                    const float draw_scale = draw_size / static_cast<float>(k_icon_cell);
                    const float dx = std::floor(static_cast<float>(x) - draw_size * 0.5f + 0.5f);
                    const float dy = std::floor(static_cast<float>(y) - draw_size * 0.5f + 0.5f);
                    vita2d_draw_texture_tint_part_scale(g_icon_atlas, dx, dy, u, v,
                                                        static_cast<float>(k_icon_cell), static_cast<float>(k_icon_cell),
                                                        draw_scale, draw_scale, tint);
                    return;
                }
            }
            // Lightweight fallback when the icon atlas is unavailable (e.g., host unit tests).
            const auto line = [&](float a, float b, float c, float d)
            {
                const float x1 = x + a * scale, y1 = y + b * scale, x2 = x + c * scale, y2 = y + d * scale;
                const float dx = x2 - x1, dy = y2 - y1, length = std::sqrt(dx * dx + dy * dy);
                const float stroke = std::max(0.55f, 0.65f * scale);
                const float ox = length > 0.01f ? -dy / length * stroke : 0, oy = length > 0.01f ? dx / length * stroke : 0;
                vita2d_draw_line(x1, y1, x2, y2, tint);
                vita2d_draw_line(x1 + ox, y1 + oy, x2 + ox, y2 + oy, tint);
                vita2d_draw_line(x1 - ox, y1 - oy, x2 - ox, y2 - oy, tint);
            };
            const auto circle = [&](float a, float b, float radius)
            {
                for (int i = 0; i < 40; ++i)
                {
                    const float t = i * 6.2831853f / 40, u = (i + 1) * 6.2831853f / 40;
                    line(a + radius * std::cos(t), b + radius * std::sin(t), a + radius * std::cos(u), b + radius * std::sin(u));
                }
            };
            if (kind == Icon::Book)
            {
                line(-13, -10, -2, -8);
                line(-2, -8, 0, -5);
                line(0, -5, 2, -8);
                line(2, -8, 13, -10);
                line(-13, -10, -13, 10);
                line(13, -10, 13, 10);
                line(-13, 10, -2, 11);
                line(-2, 11, 0, 13);
                line(0, 13, 2, 11);
                line(2, 11, 13, 10);
                line(0, -5, 0, 13);
                for (int i = 0; i < 3; ++i)
                {
                    line(-10, -4 + i * 4, -4, -3 + i * 4);
                    line(4, -3 + i * 4, 10, -4 + i * 4);
                }
            }
            else if (kind == Icon::Home)
            {
                line(-13, 0, 0, -12);
                line(0, -12, 13, 0);
                line(-9, -3, -9, 12);
                line(9, -3, 9, 12);
                line(-9, 12, -3, 12);
                line(3, 12, 9, 12);
                line(-3, 12, -3, 3);
                line(-3, 3, 3, 3);
                line(3, 3, 3, 12);
            }
            else if (kind == Icon::Library)
            {
                for (int i = 0; i < 2; ++i)
                {
                    int a = -12 + i * 8;
                    line(a, -11, a, 11);
                    line(a, -11, a + 5, -11);
                    line(a + 5, -11, a + 5, 11);
                    line(a, 11, a + 5, 11);
                    line(a, -6, a + 5, -6);
                }
                line(4, -10, 9, -11);
                line(9, -11, 14, 10);
                line(14, 10, 9, 11);
                line(9, 11, 4, -10);
            }
            else if (kind == Icon::Clock)
            {
                circle(0, 0, 12);
                line(0, -8, 0, 0);
                line(0, 0, 6, 3);
            }
            else if (kind == Icon::BookmarkFilled)
            {
                ButtonMesh mesh;
                mesh.shape(x - 8 * scale, y - 12 * scale, 16 * scale, 18 * scale, 0, tint, tint);
                const auto point = [&](float a, float b)
                { return vita2d_color_vertex{x + a * scale, y + b * scale, 0.5f, tint}; };
                for (const auto &vertex : {point(-8, 6), point(0, 6), point(-8, 12), point(0, 6), point(8, 6), point(8, 12)})
                    mesh.vertices[mesh.count++] = vertex;
                mesh.draw();
            }
            else if (kind == Icon::Bookmark)
            {
                line(-8, -12, 8, -12);
                line(-8, -12, -8, 12);
                line(8, -12, 8, 12);
                line(-8, 12, 0, 6);
                line(0, 6, 8, 12);
            }
            else if (kind == Icon::Moon)
            {
                // Crescent outline: a circular outer edge and an inward quadratic arc.
                for (int i = 0; i < 32; ++i)
                {
                    const float a = 1.04719755f + i * 4.1887902f / 32, b = 1.04719755f + (i + 1) * 4.1887902f / 32;
                    line(12 * std::cos(a), 12 * std::sin(a), 12 * std::cos(b), 12 * std::sin(b));
                    const float t = i / 32.f, u = (i + 1) / 32.f;
                    line(6 - 32 * t * (1 - t), -10.392305f + 20.78461f * t,
                         6 - 32 * u * (1 - u), -10.392305f + 20.78461f * u);
                }
            }
            else if (kind == Icon::Settings)
            {
                circle(0, 0, 10);
                circle(0, 0, 4);
                for (int i = 0; i < 8; ++i)
                {
                    const float a = i * 6.2831853f / 8;
                    line(10 * std::cos(a), 10 * std::sin(a), 14 * std::cos(a), 14 * std::sin(a));
                }
            }
            else if (kind == Icon::Info)
            {
                circle(0, 0, 12);
                line(0, -2, 0, 7);
                line(-3, 7, 3, 7);
                vita2d_draw_fill_circle(x, y - 7 * scale, std::max(1.f, 1.6f * scale), tint);
            }
            else if (kind == Icon::Search)
            {
                circle(-2, -2, 8);
                line(4, 4, 12, 12);
            }
            else if (kind == Icon::Filter)
            {
                line(-12, -9, 12, -9);
                line(12, -9, 4, 0);
                line(4, 0, 4, 8);
                line(4, 8, -3, 12);
                line(-3, 12, -3, 0);
                line(-3, 0, -12, -9);
            }
            else if (kind == Icon::Grid)
            {
                for (int a : {-10, 2})
                    for (int b : {-10, 2})
                    {
                        line(a, b, a + 8, b);
                        line(a + 8, b, a + 8, b + 8);
                        line(a + 8, b + 8, a, b + 8);
                        line(a, b + 8, a, b);
                    }
            }
            else if (kind == Icon::List)
            {
                for (int row = 0; row < 3; ++row)
                {
                    const float ry = -8.f + row * 8.f;
                    vita2d_draw_fill_circle(x - 9 * scale, y + ry * scale, std::max(1.2f, 1.8f * scale), tint);
                    line(-4, ry, 11, ry);
                }
            }
            else if (kind == Icon::Play || kind == Icon::PlayCircle)
            {
                if (kind == Icon::PlayCircle)
                {
                    circle(0, 0, 13);
                    line(-3, -6, 6, 0);
                    line(6, 0, -3, 6);
                    line(-3, 6, -3, -6);
                }
                else
                {
                    line(-5, -9, 8, 0);
                    line(8, 0, -5, 9);
                    line(-5, 9, -5, -9);
                }
            }
            else if (kind == Icon::Chevron)
            {
                line(-3, -6, 3, 0);
                line(3, 0, -3, 6);
            }
            else if (kind == Icon::ChevronLeft)
            {
                line(3, -6, -3, 0);
                line(-3, 0, 3, 6);
            }
            else if (kind == Icon::Palette)
            {
                circle(0, 0, 11);
                vita2d_draw_fill_circle(x - 4 * scale, y - 4 * scale, std::max(1.2f, 1.8f * scale), tint);
                vita2d_draw_fill_circle(x + 4 * scale, y - 4 * scale, std::max(1.2f, 1.8f * scale), tint);
                vita2d_draw_fill_circle(x - 5 * scale, y + 3 * scale, std::max(1.2f, 1.8f * scale), tint);
                vita2d_draw_fill_circle(x + 3 * scale, y + 4 * scale, std::max(1.5f, 2.2f * scale), tint);
            }
            else if (kind == Icon::Folder)
            {
                line(-12, -9, -4, -9);
                line(-4, -9, -1, -6);
                line(-1, -6, 12, -6);
                line(12, -6, 12, 9);
                line(12, 9, -12, 9);
                line(-12, 9, -12, -9);
            }
            else if (kind == Icon::Check)
            {
                line(-8, 0, -2, 6);
                line(-2, 6, 9, -7);
            }
            else if (kind == Icon::Trash)
            {
                line(-10, -8, 10, -8);
                line(-4, -12, 4, -12);
                line(-7, -8, -6, 12);
                line(-6, 12, 6, 12);
                line(6, 12, 7, -8);
                line(-2, -4, -2, 8);
                line(2, -4, 2, 8);
            }
            else if (kind == Icon::Refresh)
            {
                circle(0, 0, 10);
                line(9, -9, 9, -2);
                line(9, -2, 2, -2);
            }
            else if (kind == Icon::Download)
            {
                line(0, -11, 0, 4);
                line(-6, -2, 0, 4);
                line(0, 4, 6, -2);
                line(-10, 5, -10, 11);
                line(-10, 11, 10, 11);
                line(10, 11, 10, 5);
            }
            else if (kind == Icon::Downloaded)
            {
                line(-8, -12, 4, -12);
                line(4, -12, 10, -6);
                line(10, -6, 10, 12);
                line(10, 12, -8, 12);
                line(-8, 12, -8, -12);
                line(-4, 2, 0, 6);
                line(0, 6, 7, -2);
            }
            else if (kind == Icon::Lock)
            {
                line(-6, -2, -6, -9);
                line(-6, -9, 6, -9);
                line(6, -9, 6, -2);
                line(-10, -2, 10, -2);
                line(10, -2, 10, 12);
                line(10, 12, -10, 12);
                line(-10, 12, -10, -2);
                line(0, 3, 0, 7);
            }
            else if (kind == Icon::Battery)
            {
                line(-11, -6, 9, -6);
                line(9, -6, 9, 6);
                line(9, 6, -11, 6);
                line(-11, 6, -11, -6);
                line(11, -3, 11, 3);
                line(-7, -2, 3, -2);
                line(-7, 2, 3, 2);
            }
            else if (kind == Icon::Wifi)
            {
                const auto arc = [&](float radius)
                {
                    for (int i = 0; i < 12; ++i)
                    {
                        const float a = -2.3561945f + i * 1.5707963f / 12;
                        const float b = -2.3561945f + (i + 1) * 1.5707963f / 12;
                        line(radius * std::cos(a), 7 + radius * std::sin(a),
                             radius * std::cos(b), 7 + radius * std::sin(b));
                    }
                };
                arc(13);
                arc(8);
                vita2d_draw_fill_circle(x, y + 7 * scale, std::max(1.2f, 2.0f * scale), tint);
            }
            else if (kind == Icon::Gamepad)
            {
                line(-11, -5, 11, -5);
                line(11, -5, 13, 5);
                line(13, 5, 6, 8);
                line(6, 8, 3, 3);
                line(3, 3, -3, 3);
                line(-3, 3, -6, 8);
                line(-6, 8, -13, 5);
                line(-13, 5, -11, -5);
                line(-7, -2, -7, 2);
                line(-9, 0, -5, 0);
                vita2d_draw_fill_circle(x + 6 * scale, y - 1 * scale, std::max(1.0f, 1.3f * scale), tint);
                vita2d_draw_fill_circle(x + 8 * scale, y + 1 * scale, std::max(1.0f, 1.3f * scale), tint);
            }
            else if (kind == Icon::Touch)
            {
                line(-10, -8, 10, -8);
                line(10, -8, 10, 8);
                line(10, 8, -10, 8);
                line(-10, 8, -10, -8);
                line(-5, -3, -5, 3);
                line(5, -3, 5, 3);
                vita2d_draw_fill_circle(x - 5 * scale, y, std::max(1.0f, 1.5f * scale), tint);
                vita2d_draw_fill_circle(x + 5 * scale, y, std::max(1.0f, 1.5f * scale), tint);
            }
            else if (kind == Icon::Sun)
            {
                circle(0, 0, 6);
                for (int i = 0; i < 8; ++i)
                {
                    const float a = i * 6.2831853f / 8;
                    line(9 * std::cos(a), 9 * std::sin(a), 13 * std::cos(a), 13 * std::sin(a));
                }
            }
            else if (kind == Icon::Warmth)
            {
                // Soft flame / warm-light contour.
                line(0, -12, 7, -2);
                line(7, -2, 8, 5);
                line(8, 5, 4, 11);
                line(4, 11, -4, 11);
                line(-4, 11, -8, 5);
                line(-8, 5, -7, -2);
                line(-7, -2, 0, -12);
                line(0, -3, 3, 4);
                line(3, 4, 0, 8);
                line(0, 8, -3, 4);
                line(-3, 4, 0, -3);
            }
            else if (kind == Icon::AlignJustify)
            {
                for (int i = 0; i < 4; ++i)
                    line(-11, -8 + i * 5.5f, 11, -8 + i * 5.5f);
            }
            else if (kind == Icon::Indent)
            {
                line(-11, -8, -6, -8);
                line(-3, -8, 11, -8);
                line(-11, -2.5f, 11, -2.5f);
                line(-11, 3, 11, 3);
                line(-11, 8.5f, 4, 8.5f);
            }
            else if (kind == Icon::Tag)
            {
                line(-10, -10, -1, -10);
                line(-1, -10, 10, 1);
                line(10, 1, 1, 10);
                line(1, 10, -10, -1);
                line(-10, -1, -10, -10);
                vita2d_draw_fill_circle(x - 5.5f * scale, y - 5.5f * scale, 1.8f * scale, tint);
            }
            else if (kind == Icon::Upload)
            {
                line(0, -10, 0, 5);
                line(0, -10, -6, -4);
                line(0, -10, 6, -4);
                line(-10, 6, -10, 10);
                line(-10, 10, 10, 10);
                line(10, 10, 10, 6);
            }
            else if (kind == Icon::Plus)
            {
                line(-7, 0, 7, 0);
                line(0, -7, 0, 7);
            }
            else if (kind == Icon::WifiOff)
            {
                line(-9, -9, 9, 9);
            }
            else if (kind == Icon::Bolt)
            {
                line(2, -9, -4, 1);
                line(-4, 1, 3, 1);
                line(3, 1, -2, 9);
            }
            else
            {
                line(-8, -12, 4, -12);
                line(4, -12, 10, -6);
                line(10, -6, 10, 12);
                line(10, 12, -8, 12);
                line(-8, 12, -8, -12);
                for (int i = 0; i < 3; ++i)
                    line(-4, -3 + i * 5, 6, -3 + i * 5);
            }
        }
        void battery_icon(int x, int center_y, int percent, bool charging, unsigned tint)
        {
            const int clamped = std::max(0, std::min(100, percent));
            const float fx = static_cast<float>(x);
            const float top = static_cast<float>(center_y - 6);
            const float width = 22.f, height = 12.f;
            const auto &t = active_theme();
            const unsigned fill_color = charging ? t.success : clamped <= 15 ? t.warning
                                                                             : tint;
            ButtonMesh mesh;
            // Crisp Flat 2.0 rounded battery shell + right terminal nub in one draw call.
            mesh.shape(fx, top, width, height, 3.f, tint, tint);
            mesh.shape(fx + 1.5f, top + 1.5f, width - 3.f, height - 3.f, 1.8f, t.bg_top, t.bg_top);
            mesh.shape(fx + width + 0.5f, static_cast<float>(center_y - 3), 2.f, 6.f, 1.f, tint, tint);
            const float inner_width = width - 5.f;
            const float fill_width = clamped > 0 ? std::max(1.5f, inner_width * clamped / 100.f) : 0.f;
            if (fill_width > 0.f)
                mesh.shape(fx + 2.5f, top + 2.5f, fill_width, height - 5.f, 1.f, fill_color, fill_color);
            mesh.draw();
            if (charging)
                icon(Icon::Bolt, x + 11, center_y, color(255, 245, 160), 0.65f);
        }
        void wifi_icon(int x, int center_y, bool connected, unsigned tint)
        {
            const auto &t = active_theme();
            if (g_icon_atlas)
            {
                const unsigned tone = connected ? tint : mix(tint, t.bg_top, 0.45f);
                icon(connected ? Icon::Wifi : Icon::WifiOff, x + 9, center_y, tone, 0.92f);
                return;
            }
            const int cx = x + 9, cy = center_y + 5;
            const unsigned tone = connected ? tint : mix(tint, t.bg_top, 0.5f);
            for (const float radius : {11.0f, 7.0f, 3.5f})
            {
                for (int i = 0; i < 10; ++i)
                {
                    const float a = -2.3561945f + i * 1.5707963f / 10;
                    const float b = -2.3561945f + (i + 1) * 1.5707963f / 10;
                    vita2d_draw_line(cx + radius * std::cos(a), cy + radius * std::sin(a),
                                     cx + radius * std::cos(b), cy + radius * std::sin(b), tone);
                }
            }
            vita2d_draw_fill_circle(cx, cy, 1.5f, tone);
            if (!connected)
                vita2d_draw_line(x + 2, center_y + 6, x + 16, center_y - 6, t.warning);
        }
        void spinner(int cx, int cy, int radius, float phase, unsigned tint)
        {
            constexpr int dots = 12;
            constexpr float two_pi = 6.2831853f;
            const float wrapped = phase - std::floor(phase);
            for (int i = 0; i < dots; ++i)
            {
                const float frac = static_cast<float>(i) / dots;
                const float angle = (wrapped + frac) * two_pi - 1.5707963f;
                // Smoothly taper opacity and dot size around the ring.
                const float strength = static_cast<float>(i + 1) / dots;
                const unsigned opacity = static_cast<unsigned>(32 + 223 * strength * strength);
                const float dot_r = 1.8f + 2.4f * strength;
                const float dx = cx + radius * std::cos(angle);
                const float dy = cy + radius * std::sin(angle);
                vita2d_draw_fill_circle(dx, dy, dot_r, alpha(tint, opacity));
            }
        }

        unsigned highlight_accent_color(HighlightColor c)
        {
            switch (c)
            {
            case HighlightColor::Green:
                return color(78, 198, 134);
            case HighlightColor::Blue:
                return color(86, 168, 245);
            case HighlightColor::Pink:
                return color(236, 114, 156);
            case HighlightColor::Yellow:
            default:
                return color(238, 192, 68);
            }
        }

        unsigned highlight_fill_color(HighlightColor c, int page_theme)
        {
            const bool light_paper = (page_theme == 1 || page_theme == 2);
            const unsigned base = highlight_accent_color(c);
            return alpha(base, light_paper ? 102 : 76);
        }

        void draw_book_spread_bg(int page_theme, float book_progress, bool immersive)
        {
            const float progress = std::max(0.f, std::min(1.f, book_progress));
            const auto g = ui::book_spread_geometry(immersive, 1);

            // Theme-calibrated 3D book palette: desk, hardcover board, paper, page-edge, spine shadow.
            unsigned desk, board, board_rim, paper, paper_hi, spine_dark, edge_light, edge_dark;
            switch (page_theme)
            {
            case 1: // Paper
                desk = color(206, 209, 204);
                board = color(88, 72, 62);
                board_rim = color(122, 102, 88);
                paper = color(245, 245, 241);
                paper_hi = color(252, 252, 249);
                spine_dark = color(178, 176, 168);
                edge_light = color(232, 231, 224);
                edge_dark = color(186, 184, 176);
                break;
            case 2: // Sepia
                desk = color(198, 180, 148);
                board = color(92, 62, 38);
                board_rim = color(132, 94, 58);
                paper = color(239, 226, 199);
                paper_hi = color(247, 237, 214);
                spine_dark = color(174, 152, 118);
                edge_light = color(224, 208, 178);
                edge_dark = color(178, 158, 126);
                break;
            case 3: // OLED
                desk = color(0, 0, 0);
                board = color(24, 22, 32);
                board_rim = color(52, 48, 66);
                paper = color(8, 8, 11);
                paper_hi = color(14, 14, 18);
                spine_dark = color(0, 0, 0);
                edge_light = color(32, 32, 40);
                edge_dark = color(12, 12, 16);
                break;
            case 4: // OLED Night
                desk = color(0, 0, 0);
                board = color(26, 20, 15);
                board_rim = color(56, 44, 32);
                paper = color(9, 7, 5);
                paper_hi = color(16, 13, 10);
                spine_dark = color(0, 0, 0);
                edge_light = color(38, 30, 22);
                edge_dark = color(14, 10, 8);
                break;
            default: // Night (0)
                desk = color(14, 13, 19);
                board = color(46, 40, 58);
                board_rim = color(76, 66, 94);
                paper = color(25, 24, 30);
                paper_hi = color(32, 30, 38);
                spine_dark = color(10, 9, 14);
                edge_light = color(54, 50, 62);
                edge_dark = color(20, 18, 26);
                break;
            }

            // 1. Ambient desk backdrop.
            const int bg_top = immersive ? 0 : 44;
            vita2d_draw_rectangle(0, bg_top, 960, 544 - bg_top, desk);

            // 2. Soft drop shadow beneath the open book.
            const auto &b = g.book;
            rounded(b.x + 3, b.y + 5, b.width, b.height, alpha(color(0, 0, 0), page_theme >= 3 ? 40 : 72), 10);

            // 3. Hardcover boards peeking around edges.
            rounded(b.x, b.y, b.width, b.height, board_rim, 8);
            rounded(b.x + 2, b.y + 2, b.width - 4, b.height - 4, board, 7);

            // 4. Progress-weighted fore-edge stacked page thickness (left grows as you read, right shrinks).
            const int left_stack = 3 + static_cast<int>(std::lround(progress * 7.0f));
            const int right_stack = 3 + static_cast<int>(std::lround((1.0f - progress) * 7.0f));
            const int sheet_top = b.y + 6;
            const int sheet_h = b.height - 12;
            for (int i = 0; i < left_stack; ++i)
                vita2d_draw_rectangle(b.x + 5 + i, sheet_top + (left_stack - i) / 2, 1,
                                      sheet_h - (left_stack - i), (i & 1) ? edge_light : edge_dark);
            for (int i = 0; i < right_stack; ++i)
                vita2d_draw_rectangle(b.x + b.width - 6 - i, sheet_top + (right_stack - i) / 2, 1,
                                      sheet_h - (right_stack - i), (i & 1) ? edge_light : edge_dark);

            // 5. Left & right curved paper sheets via batched horizontal vertex gradient.
            const int lx0 = b.x + 5 + left_stack;
            const int rx1 = b.x + b.width - 5 - right_stack;
            const int sx = g.spine_x;
            const int stops_x[] = {lx0, lx0 + 28, (lx0 + sx) / 2, sx - 32, sx - 10, sx,
                                   sx + 10, sx + 32, (sx + rx1) / 2, rx1 - 28, rx1};
            const unsigned stops_c[] = {
                mix(paper, edge_dark, 0.22f), paper, paper_hi, paper,
                mix(paper, spine_dark, 0.45f), spine_dark,
                mix(paper, spine_dark, 0.45f), paper, paper_hi, paper, mix(paper, edge_dark, 0.22f)};
            constexpr int segments = 10;
            vita2d_color_vertex verts[segments * 6];
            const float y0 = static_cast<float>(sheet_top);
            const float y1 = static_cast<float>(sheet_top + sheet_h);
            for (int s = 0; s < segments; ++s)
            {
                const float x0 = static_cast<float>(stops_x[s]);
                const float x1 = static_cast<float>(stops_x[s + 1]);
                const unsigned c0 = stops_c[s];
                const unsigned c1 = stops_c[s + 1];
                verts[s * 6 + 0] = {x0, y0, 0.5f, c0};
                verts[s * 6 + 1] = {x1, y0, 0.5f, c1};
                verts[s * 6 + 2] = {x0, y1, 0.5f, c0};
                verts[s * 6 + 3] = {x1, y0, 0.5f, c1};
                verts[s * 6 + 4] = {x1, y1, 0.5f, c1};
                verts[s * 6 + 5] = {x0, y1, 0.5f, c0};
            }
            if (auto *data = static_cast<vita2d_color_vertex *>(vita2d_pool_memalign(sizeof(verts), 8)))
            {
                std::memcpy(data, verts, sizeof(verts));
                vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, data, segments * 6);
            }
            else
            {
                vita2d_draw_rectangle(lx0, sheet_top, rx1 - lx0, sheet_h, paper);
            }

            // 6. Crisp center binding crease line + top/bottom page-edge hairline.
            vita2d_draw_rectangle(sx - 1, sheet_top, 2, sheet_h, alpha(color(0, 0, 0), page_theme >= 3 ? 180 : 95));
            vita2d_draw_rectangle(lx0, sheet_top, rx1 - lx0, 1, edge_dark);
            vita2d_draw_rectangle(lx0, sheet_top + sheet_h - 1, rx1 - lx0, 1, edge_dark);
        }

        unsigned tts_highlight_fill_color(int page_theme)
        {
            const bool light = (page_theme == 1 || page_theme == 2);
            const unsigned base = light ? color(120, 74, 214) : active_theme().accent;
            return (base & 0x00ffffffu) | (light ? 0x38000000u : 0x44000000u);
        }

        unsigned tts_highlight_accent_color(int page_theme)
        {
            const bool light = (page_theme == 1 || page_theme == 2);
            return light ? color(112, 64, 208) : active_theme().accent;
        }
    }
}