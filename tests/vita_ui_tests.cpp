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
        unsigned normal_top = 0, pressed_top = 0;
        for (const auto state : {ButtonState::Normal, ButtonState::Focused, ButtonState::Pressed, ButtonState::Disabled})
        {
            draws = 0;
            button(100, 100, 180, 56, state);
            check(draws == 1, "A button must submit one batched draw");
            check(captured.size() % 3 == 0 && captured.size() <= 768, "Invalid triangle count");
            for (const auto &v : captured)
            {
                check(std::isfinite(v.x) && std::isfinite(v.y), "Invalid geometry");
                check(v.x >= 97 && v.x <= 283 && v.y >= 97 && v.y <= 162, "Effects exceed button bounds");
                // Rounded silhouettes must never fill the square top-left corner.
                check(!(v.x < 101 && v.y < 101), "Square corner artifact");
            }
            // The face is the last layer for pressed/disabled, penultimate for lit states.
            const std::size_t face = captured.size() - (state == ButtonState::Normal || state == ButtonState::Focused ? 204 : 102);
            const auto top = captured[face].color, bottom = captured[face + 101].color;
            check(brightness(top) > brightness(bottom), "Face gradient must darken downward");
            if (state == ButtonState::Normal)
                normal_top = brightness(top);
            if (state == ButtonState::Pressed)
                pressed_top = brightness(top);
            if (state == ButtonState::Disabled)
                check((top >> 24) < 255, "Disabled face must be translucent");
        }
        check(pressed_top < normal_top, "Pressed face must darken");
        const reader::ui::Popup popup_layout(11);
        draws = 0;
        popup(popup_layout.box);
        check(draws == 1 && captured.size() == 306, "Popup surface must use one bounded geometry submission");
        for (const auto &v : captured)
            check(std::isfinite(v.x) && std::isfinite(v.y) && v.x >= popup_layout.box.x && v.x <= 939 &&
                      v.y >= 44 && v.y <= 488,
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
        check(draws == 1, "Bar gradient must use one geometry submission");
        check((captured.front().color >> 24) < 255, "Bar should retain slight translucency");
        check(brightness(captured.front().color) > brightness(captured.back().color), "Bar must darken downward");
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
        for (const auto kind : {Icon::Battery, Icon::Wifi, Icon::Gamepad, Icon::Touch})
            icon(kind, 256, 200, text, 0.72f);

        // v0.9.3: Spinner primitive across full phase range & Home dashboard geometry/helpers.
        for (float phase : {0.0f, 0.25f, 0.5f, 0.75f, 1.3f})
            spinner(480, 236, 22, phase, accent);

        const auto hero = reader::ui::home_continue();
        const auto stats = reader::ui::home_stats_card();
        const auto qmark = reader::ui::home_bookmark_card();
        const auto inside_content = [](const reader::ui::Rect &r)
        {
            return r.x >= 232 && r.y >= 48 && r.x + r.width <= 936 && r.y + r.height < hint_bar_top;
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

        // v0.9.6: App UI Themes, batched card/pill/toggle/swatch/focus_ring/toast/ribbon/cover primitives & Settings geometry.
        for (int ti = 0; ti < reader::ui_theme_count; ++ti)
        {
            const auto theme_id = static_cast<reader::UiTheme>(ti);
            set_active_theme(theme_id);
            check(current_theme_id() == theme_id, "set_active_theme did not update current_theme_id");
            const auto &tc = active_theme();
            check(brightness(tc.text) > brightness(tc.surface), "Theme text must have higher brightness than surface");
            if (theme_id == reader::UiTheme::TrueOled)
                check(tc.bg_top == color(0, 0, 0) && tc.bg_bottom == color(0, 0, 0), "TrueOled theme must use pure black background");
        }
        set_active_theme(reader::UiTheme::MidnightViolet);

        for (const auto style : {CardStyle::Standard, CardStyle::Elevated, CardStyle::Glass, CardStyle::Recessed, CardStyle::Accent})
        {
            draws = 0;
            card(100, 100, 200, 120, style, style == CardStyle::Accent, 10);
            check(draws == 1 && !captured.empty() && captured.size() % 3 == 0, "Card must submit one valid batched draw");
            for (const auto &v : captured)
                check(std::isfinite(v.x) && std::isfinite(v.y), "Card vertex is non-finite");
        }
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

        std::cout << "Button geometry passed\n";
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}