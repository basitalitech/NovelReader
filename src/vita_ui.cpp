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
                // 0: MidnightViolet (elevated signature moonlit violet)
                {color(18, 16, 27), color(30, 25, 45), color(20, 17, 30),
                 color(36, 31, 49), color(25, 22, 35),
                 color(31, 27, 45), color(43, 37, 63),
                 color(74, 61, 99), color(120, 98, 160),
                 color(184, 131, 244), color(86, 58, 126),
                 color(246, 243, 250), color(182, 173, 200),
                 color(10, 8, 16), color(64, 70, 96),
                 color(130, 222, 154), color(238, 122, 108)},
                // 1: TrueOled (pure pixel-off black for PCH-1000 OLED)
                {color(0, 0, 0), color(0, 0, 0), color(6, 6, 9),
                 color(14, 14, 18), color(6, 6, 9),
                 color(14, 14, 19), color(25, 25, 34),
                 color(50, 50, 66), color(94, 86, 128),
                 color(178, 132, 250), color(68, 48, 106),
                 color(244, 244, 248), color(158, 158, 176),
                 color(0, 0, 0), color(46, 48, 64),
                 color(126, 224, 150), color(240, 118, 104)},
                // 2: SlateIndigo (cool midnight navy-slate with sky-indigo accent)
                {color(14, 20, 31), color(22, 31, 48), color(15, 22, 34),
                 color(26, 37, 56), color(18, 26, 40),
                 color(24, 34, 52), color(35, 49, 73),
                 color(56, 76, 108), color(92, 124, 174),
                 color(110, 178, 252), color(46, 86, 138),
                 color(240, 245, 252), color(160, 178, 204),
                 color(7, 11, 18), color(48, 66, 94),
                 color(122, 220, 164), color(242, 134, 110)},
                // 3: WarmSepia (cozy espresso-umber dark with warm amber-gold accent)
                {color(26, 21, 17), color(39, 31, 24), color(28, 22, 18),
                 color(46, 37, 29), color(33, 26, 20),
                 color(42, 34, 27), color(57, 46, 36),
                 color(90, 73, 58), color(138, 111, 86),
                 color(234, 172, 98), color(118, 82, 44),
                 color(246, 238, 226), color(188, 170, 150),
                 color(14, 10, 8), color(76, 62, 50),
                 color(148, 214, 138), color(238, 126, 96)}};
            UiTheme g_active_theme = UiTheme::MidnightViolet;
        }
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
            if (style == CardStyle::Elevated || style == CardStyle::Standard || style == CardStyle::Accent)
            {
                const unsigned sh_top = style == CardStyle::Elevated ? 24u : 12u;
                const unsigned sh_bot = style == CardStyle::Elevated ? 84u : 46u;
                mesh.shape(x - 1, y + 2, width + 2, height + 2, r + 1.f, alpha(t.shadow, sh_top), alpha(t.shadow, sh_bot));
            }
            if (selected)
                mesh.shape(x - 2, y - 2, width + 4, height + 4, r + 2.f, alpha(t.accent, 64), alpha(t.accent, 22));
            unsigned rim_top = selected ? t.accent : t.border_bright;
            unsigned rim_bot = selected ? mix(t.accent, t.border, 0.4f) : t.border;
            unsigned face_top = t.surface_raised;
            unsigned face_bot = t.surface;
            if (style == CardStyle::Standard)
            {
                rim_top = alpha(selected ? t.accent : mix(t.border, t.border_bright, 0.35f), selected ? 235 : 175);
                rim_bot = alpha(selected ? t.accent : t.border, selected ? 180 : 120);
                face_top = selected ? mix(t.surface_raised, t.accent_soft, 0.55f) : mix(t.surface, t.surface_raised, 0.45f);
                face_bot = selected ? mix(t.surface, t.accent_soft, 0.35f) : mix(t.surface, t.bg_top, 0.22f);
            }
            else if (style == CardStyle::Elevated)
            {
                rim_top = alpha(selected ? t.accent : t.border_bright, 210);
                rim_bot = alpha(t.border, 130);
                face_top = mix(t.surface_raised, t.accent, selected ? 0.22f : 0.06f);
                face_bot = t.surface;
            }
            else if (style == CardStyle::Glass)
            {
                rim_top = alpha(selected ? t.accent : t.border_bright, selected ? 210 : 108);
                rim_bot = alpha(t.border, 64);
                face_top = alpha(mix(t.surface_raised, t.bg_top, 0.25f), 204);
                face_bot = alpha(mix(t.bg_top, t.surface, 0.35f), 224);
            }
            else if (style == CardStyle::Recessed)
            {
                rim_top = alpha(t.border, 110);
                rim_bot = alpha(t.border, 70);
                face_top = mix(t.bg_top, t.surface, 0.42f);
                face_bot = mix(t.bg_top, t.surface, 0.65f);
            }
            else if (style == CardStyle::Accent)
            {
                rim_top = alpha(t.accent, 235);
                rim_bot = alpha(mix(t.accent, t.border, 0.35f), 165);
                face_top = mix(t.accent_soft, t.accent, selected ? 0.40f : 0.26f);
                face_bot = mix(t.surface, t.accent_soft, 0.68f);
            }
            mesh.shape(x, y, width, height, r, rim_top, rim_bot);
            mesh.shape(x + 1, y + 1, width - 2, height - 2, std::max(0.f, r - 1.f), face_top, face_bot);
            if (style != CardStyle::Recessed && height >= 20)
                mesh.shape(x + 2, y + 2, width - 4, std::min(10, height / 4), std::max(0.f, r - 2.f),
                           alpha(t.text, style == CardStyle::Glass ? 18 : 14), alpha(t.text, 0));
            mesh.draw();
        }
        void pill(int x, int y, int width, int height, unsigned fill, unsigned border_color, bool active)
        {
            if (width < 4 || height < 4)
                return;
            const float r = height * 0.5f;
            ButtonMesh mesh;
            if (border_color)
            {
                mesh.shape(x, y, width, height, r, border_color, border_color);
                mesh.shape(x + 1, y + 1, width - 2, height - 2, std::max(0.f, r - 1.f),
                           active ? mix(fill, active_theme().text, 0.08f) : fill, fill);
            }
            else
            {
                mesh.shape(x, y, width, height, r, fill, fill);
            }
            mesh.draw();
        }
        void toggle_switch(int x, int y, bool on, bool focused)
        {
            const auto &t = active_theme();
            const int w = 44, h = 24;
            ButtonMesh mesh;
            const unsigned rim = on ? t.accent : (focused ? t.border_bright : t.border);
            const unsigned track_top = on ? mix(t.accent_soft, t.accent, 0.55f) : mix(t.bg_top, t.surface, 0.65f);
            const unsigned track_bot = on ? mix(t.accent_soft, t.accent, 0.35f) : mix(t.bg_top, t.surface, 0.45f);
            mesh.shape(x, y, w, h, h * 0.5f, rim, rim);
            mesh.shape(x + 1, y + 1, w - 2, h - 2, (h - 2) * 0.5f, track_top, track_bot);
            const float kx = on ? static_cast<float>(x + w - 12) : static_cast<float>(x + 12);
            const float ky = static_cast<float>(y + h / 2);
            mesh.shape(kx - 9.f, ky - 8.f, 18.f, 18.f, 9.f, alpha(t.shadow, 55), alpha(t.shadow, 110));
            const unsigned knob = on ? color(255, 255, 255) : mix(t.muted, t.text, 0.35f);
            mesh.shape(kx - 8.5f, ky - 8.5f, 17.f, 17.f, 8.5f, knob, mix(knob, t.surface, 0.12f));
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
            // Outer soft glow + crisp inner rim.
            emit_band(r + 2.f, r + 4.5f, alpha(t.accent, static_cast<unsigned>(84 * s)), alpha(t.accent, 0));
            emit_band(r, r + 2.2f, alpha(t.accent, static_cast<unsigned>(242 * s)), alpha(t.accent, static_cast<unsigned>(185 * s)));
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
            mesh.shape(x - 2, y + 3, width + 4, height + 3, r + 2.f,
                       alpha(t.shadow, static_cast<unsigned>(50 * op)), alpha(t.shadow, static_cast<unsigned>(135 * op)));
            mesh.shape(x, y, width, height, r,
                       alpha(t.border_bright, static_cast<unsigned>(200 * op)), alpha(t.border, static_cast<unsigned>(160 * op)));
            mesh.shape(x + 1, y + 1, width - 2, height - 2, std::max(0.f, r - 1.f),
                       alpha(t.surface_raised, static_cast<unsigned>(242 * op)), alpha(t.surface, static_cast<unsigned>(248 * op)));
            mesh.shape(x + 10, y + 8, 4, height - 16, 2.f,
                       alpha(t.accent, static_cast<unsigned>(255 * op)), alpha(t.accent, static_cast<unsigned>(220 * op)));
            mesh.draw();
        }
        void bookmark_ribbon(int x, int y, int width, int height, unsigned top_color, unsigned bottom_color)
        {
            if (width < 6 || height < 10)
                return;
            const int notch = std::min(width / 2, height / 3);
            const int body_h = height - notch;
            const float fx = static_cast<float>(x), fy = static_cast<float>(y);
            const float fw = static_cast<float>(width), fb = static_cast<float>(body_h), fh = static_cast<float>(height);
            const float mx = fx + fw * 0.5f;
            const unsigned mid_col = mix(top_color, bottom_color, 0.78f);
            ButtonMesh mesh;
            // Subtle shadow + notched ribbon body in a single draw call.
            const auto push = [&](float ax, float ay, unsigned ca, float bx, float by, unsigned cb, float cx, float cy, unsigned cc)
            {
                if (mesh.count + 3 > mesh.vertices.size())
                    return;
                mesh.vertices[mesh.count++] = {ax, ay, 0.5f, ca};
                mesh.vertices[mesh.count++] = {bx, by, 0.5f, cb};
                mesh.vertices[mesh.count++] = {cx, cy, 0.5f, cc};
            };
            const unsigned sh = alpha(active_theme().shadow, 96);
            push(fx + 2, fy + 2, sh, fx + fw + 2, fy + 2, sh, fx + 2, fy + fh + 2, sh);
            push(fx + fw + 2, fy + 2, sh, fx + fw + 2, fy + fh + 2, sh, mx + 2, fy + fb + 2, sh);
            // Main body rectangle
            push(fx, fy, top_color, fx + fw, fy, top_color, fx, fy + fb, mid_col);
            push(fx + fw, fy, top_color, fx + fw, fy + fb, mid_col, fx, fy + fb, mid_col);
            // Left and right swallowtail wings
            push(fx, fy + fb, mid_col, mx, fy + fb, mid_col, fx, fy + fh, bottom_color);
            push(mx, fy + fb, mid_col, fx + fw, fy + fb, mid_col, fx + fw, fy + fh, bottom_color);
            mesh.draw();
        }
        void procedural_cover_bg(int x, int y, int width, int height, std::uint32_t seed)
        {
            if (width < 8 || height < 8)
                return;
            struct CoverTone
            {
                unsigned top, bottom, accent;
            };
            static const CoverTone k_tones[8] = {
                {color(48, 36, 76), color(26, 20, 44), color(184, 134, 246)},  // Royal plum
                {color(24, 58, 72), color(14, 34, 46), color(114, 204, 224)},  // Deep teal
                {color(78, 30, 44), color(44, 16, 26), color(236, 138, 156)},  // Literary burgundy
                {color(28, 58, 46), color(16, 36, 28), color(136, 212, 168)},  // Forest sage
                {color(32, 44, 78), color(18, 25, 48), color(128, 174, 248)},  // Midnight indigo
                {color(82, 46, 28), color(46, 26, 16), color(236, 176, 114)},  // Burnt sienna
                {color(46, 52, 66), color(26, 30, 40), color(174, 190, 216)},  // Slate charcoal
                {color(70, 56, 32), color(40, 32, 18), color(226, 198, 128)}}; // Antique bronze
            const auto &tone = k_tones[seed % 8u];
            ButtonMesh mesh;
            mesh.shape(x, y, width, height, 6.f, tone.top, tone.bottom);
            // Left spine shadow & subtle crease highlight
            const int spine_w = std::max(4, std::min(12, width / 12));
            mesh.shape(x, y, spine_w, height, 4.f, alpha(color(0, 0, 0), 74), alpha(color(0, 0, 0), 96));
            mesh.shape(x + spine_w, y + 2, 1, height - 4, 0.f, alpha(color(255, 255, 255), 34), alpha(color(255, 255, 255), 14));
            // Decorative accent bands near top and bottom
            if (height >= 90)
            {
                const int pad = spine_w + 8;
                const int bw = std::max(8, width - pad - 10);
                mesh.shape(x + pad, y + 14, bw, 2, 1.f, alpha(tone.accent, 140), alpha(tone.accent, 140));
                mesh.shape(x + pad, y + height - 22, bw, 1, 0.f, alpha(tone.accent, 90), alpha(tone.accent, 90));
            }
            mesh.draw();
        }
        void button(int x, int y, int width, int height, ButtonState state)
        {
            if (width < 4 || height < 4)
                return;
            const auto &t = active_theme();
            const bool focused = state == ButtonState::Focused, pressed = state == ButtonState::Pressed;
            const bool disabled = state == ButtonState::Disabled;
            ButtonMesh mesh;
            if (!disabled)
            {
                // Layered translucent silhouettes form a small, rounded shadow.
                mesh.shape(x - 2, y + (pressed ? 0 : 2), width + 4, height + 3, 11, alpha(t.shadow, 0), alpha(t.shadow, 48));
                mesh.shape(x - 1, y + (pressed ? 1 : 3), width + 2, height, 10, alpha(t.shadow, 22), alpha(t.shadow, 78));
            }
            if (focused)
                mesh.shape(x - 3, y - 3, width + 6, height + 6, 12, alpha(t.accent, 44), alpha(t.accent, 14));
            const auto base = mix(t.surface, t.accent, disabled ? 0.08f : pressed ? 0.16f
                                                                        : focused ? 0.36f
                                                                                  : 0.20f);
            const auto rim = focused ? t.accent : mix(t.border, t.accent, 0.32f);
            mesh.shape(x, y, width, height, 9, alpha(rim, disabled ? 80 : pressed ? 130
                                                                                  : 215),
                       alpha(rim, disabled ? 48 : 115));
            const unsigned opacity = disabled ? 145 : 255;
            // The lighter top is the soft reflection; the face stays in the same palette.
            mesh.shape(x + 1, y + 1, width - 2, height - 2, 8,
                       alpha(mix(base, t.accent, pressed ? 0.02f : disabled ? 0.05f
                                                                            : 0.16f),
                             opacity),
                       alpha(mix(base, t.bg_top, pressed ? 0.32f : 0.20f), opacity));
            // A fine upper bevel fades out into the face, following the same rounded edge.
            if (!disabled && !pressed)
                mesh.shape(x + 2, y + 2, width - 4, std::min(14, height - 4), 7, alpha(t.accent, focused ? 38 : 24), alpha(t.accent, 0));
            mesh.draw();
        }
        void popup(const ui::Rect &box)
        {
            const auto &t = active_theme();
            ButtonMesh mesh;
            mesh.shape(box.x + 3, box.y + 4, box.width, box.height, 10, alpha(t.shadow, 110), alpha(t.shadow, 175));
            mesh.shape(box.x, box.y, box.width, box.height, 9, t.border_bright, mix(t.border, t.accent, 0.18f));
            mesh.shape(box.x + 1, box.y + 1, box.width - 2, box.height - 2, 8,
                       mix(t.surface_raised, t.accent, 0.08f), mix(t.surface, t.bg_top, 0.3f));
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
            return key == ControllerButton::None ? 0 : key == ControllerButton::Start ? 58
                                                   : key == ControllerButton::Select  ? 64
                                                                                      : 30;
        }
        void hint_bar()
        {
            const auto &t = active_theme();
            const unsigned top = alpha(t.chrome_top, 238), bottom = alpha(t.chrome_bottom, 250);
            const vita2d_color_vertex vertices[] = {
                {0, 496, 0.5f, top}, {960, 496, 0.5f, top}, {0, 544, 0.5f, bottom}, {960, 496, 0.5f, top}, {960, 544, 0.5f, bottom}, {0, 544, 0.5f, bottom}};
            auto *data = static_cast<vita2d_color_vertex *>(vita2d_pool_memalign(sizeof(vertices), 8));
            if (!data)
                return;
            std::memcpy(data, vertices, sizeof(vertices));
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, data, 6);
            vita2d_draw_rectangle(0, hint_bar_top, 960, 1, alpha(t.border_bright, 128));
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
            rounded(x, y, width, height, mix(t.surface, t.border, 0.52f), height / 2);
            const int filled = static_cast<int>(width * std::max(0.f, std::min(1.f, fraction)));
            if (filled > 0)
            {
                rounded(x, y, std::max(height, filled), height, t.accent, height / 2);
                if (filled > height)
                    vita2d_draw_line(x + height / 2, y + 1, x + filled - height / 2, y + 1, mix(t.accent, t.text, 0.35f));
            }
        }
        void icon(Icon kind, int x, int y, unsigned tint, float scale)
        {
            // A consistent two-pixel optical stroke keeps small icons legible on the
            // Vita's 960 x 544 display without relying on font glyphs.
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
            const int top = center_y - 6;
            const int width = 22, height = 12;
            // Battery outline (22 x 12) + right terminal nub (2 x 6).
            vita2d_draw_rectangle(x, top, width, 1, tint);
            vita2d_draw_rectangle(x, top + height - 1, width, 1, tint);
            vita2d_draw_rectangle(x, top, 1, height, tint);
            vita2d_draw_rectangle(x + width - 1, top, 1, height, tint);
            vita2d_draw_rectangle(x + width, center_y - 3, 2, 6, tint);
            const auto &t = active_theme();
            const unsigned fill_color = charging ? t.success : clamped <= 15 ? t.warning
                                                                             : tint;
            const int inner_width = width - 4;
            const int fill_width = clamped > 0 ? std::max(1, inner_width * clamped / 100) : 0;
            if (fill_width > 0)
                vita2d_draw_rectangle(x + 2, top + 2, fill_width, height - 4, fill_color);
            if (charging)
            {
                const unsigned bolt = color(255, 245, 160);
                vita2d_draw_line(x + 12, top - 1, x + 8, center_y, bolt);
                vita2d_draw_line(x + 8, center_y, x + 13, center_y, bolt);
                vita2d_draw_line(x + 13, center_y, x + 9, top + height + 1, bolt);
            }
        }
        void wifi_icon(int x, int center_y, bool connected, unsigned tint)
        {
            const auto &t = active_theme();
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
    }
}