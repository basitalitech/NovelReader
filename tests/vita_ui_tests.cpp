#include "vita_ui.hpp"
#include <vita2d.h>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace
{
    std::vector<vita2d_color_vertex> captured;
    int draws = 0;
    void capture(const vita2d_color_vertex *vertices, std::size_t count)
    {
        ++draws;
        captured.assign(vertices, vertices + count);
    }
    void check(bool value, const char *message)
    {
        if (!value)
            throw std::runtime_error(message);
    }
    unsigned brightness(unsigned c) { return (c & 255) + ((c >> 8) & 255) + ((c >> 16) & 255); }
}
int main()
{
    try
    {
        using namespace reader::visual;
        draw_array_observer() = capture;
        draws = 0;
        gradient(0, 44, 960, 500, color(22, 20, 31), color(32, 27, 46));
        check(draws == 1 && captured.size() == 3000, "Background gradient is not batched");
        for (int row = 0; row < 500; ++row)
        {
            const auto expected = mix(color(22, 20, 31), color(32, 27, 46), row / 499.f);
            for (int col = 0; col < 6; ++col)
                check(captured[row * 6 + col].color == expected, "Gradient scanline colors changed");
            check(captured[row * 6].y == 44 + row && captured[row * 6 + 5].y == 45 + row, "Gradient scanline geometry changed");
        }
        unsigned normal_face = 0, pressed_face = 0;
        for (const auto style : {ButtonStyle::Secondary, ButtonStyle::Primary})
            for (const auto state : {ButtonState::Normal, ButtonState::Focused, ButtonState::Pressed, ButtonState::Disabled})
            {
                draws = 0;
                button(100, 100, 180, 56, state, style);
                check(draws == 1, "A button must submit one batched draw");
                check(captured.size() % 3 == 0 && captured.size() <= 768, "Invalid triangle count");
                for (const auto &v : captured)
                {
                    check(std::isfinite(v.x) && std::isfinite(v.y), "Invalid geometry");
                    check(v.x >= 99 && v.x <= 281 && v.y >= 99 && v.y <= 157, "Flat pill button exceeds bounds");
                    // Pill silhouettes must never fill the square top-left corner.
                    check(!(v.x < 106 && v.y < 106), "Square corner artifact on pill button");
                }
                const std::size_t face = captured.size() - 102;
                const auto top = captured[face].color, bottom = captured[face + 101].color;
                check(top == bottom, "Flat 2.0 button face must be uniform color");
                if (style == ButtonStyle::Secondary && state == ButtonState::Normal)
                    normal_face = brightness(top);
                if (style == ButtonStyle::Secondary && state == ButtonState::Pressed)
                    pressed_face = brightness(top);
                if (state == ButtonState::Disabled)
                    check((top >> 24) < 255, "Disabled face must be translucent");
            }
        check(pressed_face < normal_face, "Pressed face must darken");
        const reader::ui::Popup popup_layout(11);
        draws = 0;
        popup(popup_layout.box);
        check(draws == 1 && captured.size() == 306, "Popup surface must use one bounded geometry submission");
        for (const auto &v : captured)
            check(std::isfinite(v.x) && std::isfinite(v.y) && v.x >= popup_layout.box.x && v.x <= 936 &&
                      v.y >= 44 && v.y <= 489,
                  "Popup or shadow escapes display margins");
        for (const int size : {4, 8, 16, 56})
        {
            button(100, 100, size, size, ButtonState::Focused);
            for (const auto &v : captured)
                check(std::isfinite(v.x) && std::isfinite(v.y), "Small button geometry is invalid");
        }
        draws = 0;
        button(100, 100, 0, 56);
        check(draws == 0, "Empty button must not draw");
        button_focus(100, 100, 180, 56);
        check(captured.size() == 216, "Focus ring must use a bounded mesh");
        for (const auto key : {ControllerButton::Cross, ControllerButton::Circle, ControllerButton::Square,
                               ControllerButton::Triangle, ControllerButton::Start, ControllerButton::Select,
                               ControllerButton::L, ControllerButton::R})
        {
            draws = 0;
            controller_icon(key, 44, hint_bar_center);
            check(draws == 1, "Controller icon must use one geometry submission");
            check(!captured.empty() && captured.size() <= 768 && captured.size() % 3 == 0, "Invalid icon mesh");
            for (const auto &v : captured)
            {
                check(std::isfinite(v.x) && std::isfinite(v.y), "Invalid controller icon vertex");
                check(v.x >= 43.99f && v.x <= 44 + controller_icon_width(key) + 0.01f, "Icon escapes its horizontal bounds");
                check(v.y >= hint_bar_top + 1 && v.y <= 543, "Icon escapes the footer safe area");
            }
            const bool lettered = key == ControllerButton::Start || key == ControllerButton::Select ||
                                  key == ControllerButton::L || key == ControllerButton::R;
            if (lettered)
            {
                for (const auto &v : captured)
                    check(v.color == color(64, 70, 96), "Lettered buttons must match the dark face-button backgrounds");
                float top = hint_bar_center, bottom = hint_bar_center;
                for (const auto &v : captured)
                {
                    top = std::min(top, v.y);
                    bottom = std::max(bottom, v.y);
                }
                check(bottom - top == 30, "Lettered buttons must match the face-button height");
            }
            else
            {
                check(controller_icon_width(key) == 30, "Face buttons must use reference dimensions");
                bool white = false, dark = false;
                for (const auto &v : captured)
                {
                    white = white || v.color == color(255, 255, 255);
                    dark = dark || v.color == color(64, 70, 96);
                    check(v.color == color(255, 255, 255) || v.color == color(64, 70, 96),
                          "Face button contains an unexpected color");
                }
                check(white && dark, "Face buttons need white symbols and dark discs");
            }
        }
        draws = 0;
        controller_icon(ControllerButton::None, 44, hint_bar_center);
        check(draws == 0, "Text-only hints must not draw an icon");
        draws = 0;
        hint_bar();
        check(draws == 1, "Flat hint bar must use one geometry submission");
        check((captured.front().color >> 24) < 255, "Bar should retain slight translucency");
        check(captured.front().color == captured.back().color, "Flat 2.0 hint bar must be uniform color");
        for (const auto &v : captured)
            check(v.y >= 496 && v.y <= 544 && v.x >= 0 && v.x <= 960, "Bar must span only the bottom 48 pixels");
        // Exercise procedural hardware/status icons across states without crashing or NaN coordinates.
        for (const int pct : {-5, 0, 15, 50, 100, 120})
        {
            battery_icon(800, 22, pct, false);
            battery_icon(800, 22, pct, true);
        }
        wifi_icon(770, 22, true);
        wifi_icon(770, 22, false);
        for (const auto kind : {Icon::Battery, Icon::Wifi, Icon::WifiOff, Icon::Plus, Icon::Bolt, Icon::Gamepad, Icon::Touch})
            icon(kind, 256, 200, text, 0.72f);

        // Verify crisp PNG icon atlas loading, cell UV bounds, and 1-draw-call dispatch for all 39 icons.
        check(!icons_loaded(), "Icon atlas should start unloaded");
        test_stub_png_load() = true;
        test_stub_png_width() = 384;
        test_stub_png_height() = 240;
        check(init_icons("app0:/ui/icons.png") && icons_loaded(), "init_icons did not load valid 384x240 atlas");
        test_icon_draws().clear();
        for (int k = 0; k <= static_cast<int>(Icon::Bolt); ++k)
        {
            icon(static_cast<Icon>(k), 120, 80, active_theme().accent, 0.8f);
        }
        check(test_icon_draws().size() == 39, "All 39 icons must each emit one atlas quad");
        for (const auto &d : test_icon_draws())
        {
            check(d.w == 48.f && d.h == 48.f, "Atlas icon cell must be 48x48");
            check(d.u >= 0.f && d.u + d.w <= 384.f && d.v >= 0.f && d.v + d.h <= 240.f, "Atlas icon UV out of bounds");
            check(d.color == active_theme().accent, "Atlas icon tint mismatch");
        }
        test_icon_draws().clear();
        wifi_icon(770, 22, true, text);
        wifi_icon(770, 22, false, text);
        battery_icon(800, 22, 80, true, text);
        check(test_icon_draws().size() == 3, "Atlas wifi_icon (on/off) and charging battery bolt must use atlas quads");
        shutdown_icons();
        check(!icons_loaded(), "shutdown_icons did not clear atlas");
        test_stub_png_load() = false;
        test_stub_png_width() = 100;
        test_stub_png_height() = 160;

        // v0.9.3: Spinner primitive across full phase range & Home dashboard geometry/helpers.
        for (float phase : {0.0f, 0.25f, 0.5f, 0.75f, 1.3f})
            spinner(480, 236, 22, phase, accent);

        const auto hero = reader::ui::home_continue();
        const auto stats = reader::ui::home_stats_card();
        const auto qmark = reader::ui::home_bookmark_card();
        const auto inside_content = [](const reader::ui::Rect &r)
        {
            return r.x >= 220 && r.y >= 48 && r.x + r.width <= 936 && r.y + r.height < hint_bar_top;
        };
        const auto overlaps = [](const reader::ui::Rect &a, const reader::ui::Rect &b)
        {
            return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
        };
        check(inside_content(hero) && inside_content(stats) && inside_content(qmark), "Home cards exceed content bounds");
        check(!overlaps(hero, stats) && !overlaps(hero, qmark) && !overlaps(stats, qmark), "Home cards overlap");
        for (int i = 0; i < reader::ui::home_shelf_max; ++i)
        {
            const auto shelf = reader::ui::home_shelf_item(i);
            check(inside_content(shelf) && !overlaps(shelf, hero) && !overlaps(shelf, stats) && !overlaps(shelf, qmark),
                  "Home shelf card overlaps or exceeds bounds");
            if (i > 0)
                check(!overlaps(shelf, reader::ui::home_shelf_item(i - 1)), "Adjacent Home shelf cards overlap");
        }

        // Flat 2.0: 6 App UI Themes (including Graphite & Forest Sage), flat uniform surfaces & primitives.
        check(reader::ui_theme_count == 6, "Expected 6 App UI themes");
        for (int ti = 0; ti < reader::ui_theme_count; ++ti)
        {
            const auto theme_id = static_cast<reader::UiTheme>(ti);
            set_active_theme(theme_id);
            check(current_theme_id() == theme_id, "set_active_theme did not update current_theme_id");
            const auto &tc = active_theme();
            check(tc.bg_top == tc.bg_bottom, "Flat 2.0 theme canvas must be uniform");
            check(brightness(tc.text) > brightness(tc.surface), "Theme text must have higher brightness than surface");
            if (theme_id == reader::UiTheme::TrueOled)
                check(tc.bg_top == color(0, 0, 0) && tc.bg_bottom == color(0, 0, 0), "TrueOled theme must use pure black background");
        }
        set_active_theme(reader::UiTheme::MidnightViolet);

        for (const auto style : {CardStyle::Standard, CardStyle::Elevated, CardStyle::Glass, CardStyle::Recessed, CardStyle::Accent})
        {
            draws = 0;
            card(100, 100, 200, 120, style, style == CardStyle::Accent, 8);
            check(draws == 1 && !captured.empty() && captured.size() % 3 == 0, "Card must submit one valid batched draw");
            const std::size_t face = captured.size() - 102;
            check(captured[face].color == captured[face + 101].color, "Flat 2.0 card face must be uniform color");
            for (const auto &v : captured)
                check(std::isfinite(v.x) && std::isfinite(v.y), "Card vertex is non-finite");
        }
        draws = 0;
        cover_frame(24, 72, 160, 210, 6, true);
        check(draws == 1 && !captured.empty() && captured.size() % 3 == 0, "Cover frame must submit one batched draw");
        draws = 0;
        pill(100, 100, 88, 24, active_theme().accent_soft, active_theme().accent, true);
        check(draws == 1 && !captured.empty() && captured.size() % 3 == 0, "Pill must submit one batched draw");

        for (const bool on : {false, true})
        {
            draws = 0;
            toggle_switch(564, 140, on, on);
            check(draws == 1 && !captured.empty() && captured.size() % 3 == 0, "Toggle switch must submit one batched draw");
        }
        draws = 0;
        color_swatch(300, 160, 7, color(20, 20, 30), active_theme().accent, true);
        check(draws == 1 && !captured.empty() && captured.size() % 3 == 0, "Color swatch must submit one batched draw");

        draws = 0;
        focus_ring(100.5f, 120.5f, 200.f, 56.f, 10.f, 1.f);
        check(draws == 1 && !captured.empty() && captured.size() % 3 == 0, "Focus ring must submit one batched draw");

        draws = 0;
        toast_box(320, 444, 320, 38, 0.8f);
        check(draws == 1 && !captured.empty() && captured.size() % 3 == 0, "Toast box must submit one batched draw");

        draws = 0;
        bookmark_ribbon(910, 72, 24, 38, active_theme().accent, active_theme().accent_soft);
        check(draws == 1 && !captured.empty() && captured.size() % 3 == 0, "Bookmark ribbon must submit one batched draw");

        for (std::uint32_t seed = 0; seed < 8; ++seed)
        {
            draws = 0;
            procedural_cover_bg(24, 72, 160, 210, seed);
            check(draws == 1 && !captured.empty() && captured.size() % 3 == 0, "Procedural cover must submit one batched draw");
        }
        draws = 0;
        controller_icon_scaled(ControllerButton::Cross, 40, 200, 0.8f);
        check(draws == 1 && !captured.empty() && captured.size() % 3 == 0, "Scaled controller icon must submit one batched draw");

        // Verify categorized Settings tab bar, preview box, and toast bounds.
        const auto preview_box = reader::ui::settings_preview_box();
        check(inside_content(preview_box), "Settings preview box exceeds content bounds");
        int total_settings_mapped = 0;
        for (int tab = 0; tab < reader::ui::settings_tab_count; ++tab)
        {
            const auto tb = reader::ui::settings_tab_rect(tab);
            check(inside_content(tb) && !overlaps(tb, preview_box), "Settings tab rect overlaps preview or exceeds bounds");
            if (tab > 0)
                check(!overlaps(tb, reader::ui::settings_tab_rect(tab - 1)), "Adjacent Settings tabs overlap");
            const auto items = reader::ui::settings_tab_items(static_cast<reader::ui::SettingsTab>(tab));
            check(!items.empty(), "Settings tab must not be empty");
            total_settings_mapped += static_cast<int>(items.size());
        }
        check(total_settings_mapped == reader::ui::settings_count, "All settings must be mapped to exactly one tab");
        const auto tbox = reader::ui::toast_rect(260);
        check(tbox.x >= 0 && tbox.x + tbox.width <= 960 && tbox.y >= 420 && tbox.y + tbox.height < hint_bar_top,
              "Toast rect escapes bottom floating safe area");

        // v0.9.7: Two-column BookSpreadGeometry, 3D spread draw, highlight colors, and Portrait QuickHud bounds.
        for (bool imm : {false, true})
            for (int margin = 0; margin <= 2; ++margin)
            {
                const auto g = reader::ui::book_spread_geometry(imm, margin);
                check(g.left_text.x + g.left_text.width < g.spine_x && g.right_text.x > g.spine_x,
                      "Book spread columns overlap spine gutter");
                check(g.left_text.width == g.right_text.width && g.left_text.width >= 360,
                      "Book spread column widths are unequal or too narrow");
            }
        for (int pt = 0; pt < reader::page_theme_count; ++pt)
        {
            draws = 0;
            draw_book_spread_bg(pt, 0.45f, false);
            check(draws >= 1, "3D book spread background did not submit vertex draws");
        }
        for (int hc = 0; hc < reader::highlight_color_count; ++hc)
        {
            const auto fill = highlight_fill_color(static_cast<reader::HighlightColor>(hc), 0);
            check((fill >> 24) > 0 && (fill >> 24) < 200, "Highlight fill alpha out of translucent range");
        }
        for (bool portrait : {false, true})
        {
            const int cw = portrait ? 544 : 960;
            const int ch = portrait ? 960 : 544;
            const auto qbox = reader::ui::QuickHud::box(portrait);
            check(qbox.x >= 0 && qbox.x + qbox.width <= cw && qbox.y >= 0 && qbox.y + qbox.height <= ch - hint_bar_height,
                  "QuickHud box exceeds canvas bounds");
            for (int a = 0; a < reader::ui::QuickHud::action_count; ++a)
            {
                const auto pill = reader::ui::QuickHud::action_pill(a, portrait);
                check(pill.x >= qbox.x && pill.x + pill.width <= qbox.x + qbox.width &&
                          pill.y >= qbox.y && pill.y + pill.height <= qbox.y + qbox.height,
                      "QuickHud action pill escapes QuickHud box");
            }
            // v0.9.9: TtsMiniPlayer & DictionaryCard geometry + TTS highlight colors
            for (bool imm : {false, true})
                for (bool bot : {false, true})
                {
                    const auto mbox = reader::ui::TtsMiniPlayer::box(portrait, imm, bot);
                    check(mbox.x >= 0 && mbox.x + mbox.width <= cw && mbox.y >= 0 && mbox.y + mbox.height <= ch,
                          "TtsMiniPlayer box exceeds canvas bounds");
                    for (int b = 0; b < reader::ui::TtsMiniPlayer::button_count; ++b)
                    {
                        const auto br = reader::ui::TtsMiniPlayer::button(b, portrait, imm, bot);
                        check(br.x >= mbox.x && br.x + br.width <= mbox.x + mbox.width &&
                                  br.y >= mbox.y && br.y + br.height <= mbox.y + mbox.height,
                              "TtsMiniPlayer button escapes box");
                        if (b > 0)
                            check(!overlaps(br, reader::ui::TtsMiniPlayer::button(b - 1, portrait, imm, bot)),
                                  "Adjacent TtsMiniPlayer buttons overlap");
                    }
                }
            for (bool dock_top : {false, true})
            {
                const auto dbox = reader::ui::DictionaryCard::box(portrait, dock_top);
                check(dbox.x >= 0 && dbox.x + dbox.width <= cw && dbox.y >= 0 && dbox.y + dbox.height <= ch,
                      "DictionaryCard box exceeds canvas bounds");
                if (dock_top)
                    check(dbox.y + dbox.height <= ch / 2, "Top-docked DictionaryCard encroaches on lower half");
                else
                    check(dbox.y >= ch / 2, "Bottom-docked DictionaryCard encroaches on upper half");
                for (int a = 0; a < reader::ui::DictionaryCard::action_count; ++a)
                {
                    const auto ar = reader::ui::DictionaryCard::action(a, portrait, dock_top);
                    check(ar.x >= dbox.x && ar.x + ar.width <= dbox.x + dbox.width &&
                              ar.y >= dbox.y && ar.y + ar.height <= dbox.y + dbox.height,
                          "DictionaryCard action button escapes box");
                }
            }
        }
        for (int pt = 0; pt < reader::page_theme_count; ++pt)
        {
            const auto tf = tts_highlight_fill_color(pt);
            check((tf >> 24) > 0 && (tf >> 24) < 200, "TTS highlight fill alpha out of translucent range");
            check((tts_highlight_accent_color(pt) >> 24) == 0xff, "TTS highlight accent must be opaque");
        }

        std::cout << "Button geometry passed\n";
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}