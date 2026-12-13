#pragma once
#include "ui.hpp"

// Small native drawing primitives shared by every screen. No font glyphs are
// used for icons, so controller and navigation symbols never need PGF fallback.
namespace reader
{
    namespace visual
    {
        constexpr unsigned color(unsigned r, unsigned g, unsigned b) { return r | (g << 8) | (b << 16) | 0xff000000u; }
        constexpr unsigned background = color(22, 20, 31), surface = color(31, 27, 43);
        constexpr unsigned border = color(76, 62, 99), accent = color(180, 125, 239);
        constexpr unsigned text = color(245, 242, 248), muted = color(192, 184, 205);

        struct ThemeColors
        {
            unsigned bg_top, bg_bottom, sidebar;
            unsigned chrome_top, chrome_bottom;
            unsigned surface, surface_raised;
            unsigned border, border_bright;
            unsigned accent, accent_soft;
            unsigned text, muted;
            unsigned shadow, badge_bg;
            unsigned success, warning;
        };
        const ThemeColors &theme_colors(UiTheme theme);
        const ThemeColors &active_theme();
        void set_active_theme(UiTheme theme);
        UiTheme current_theme_id();

        enum class CardStyle
        {
            Standard,
            Elevated,
            Glass,
            Recessed,
            Accent
        };

        enum class Icon
        {
            Book,
            Home,
            Library,
            Clock,
            Bookmark,
            Settings,
            Info,
            Search,
            Filter,
            Grid,
            Trash,
            Play,
            PlayCircle,
            Chevron,
            ChevronLeft,
            Check,
            Refresh,
            Document,
            Download,
            Downloaded,
            Lock,
            BookmarkFilled,
            Moon,
            Battery,
            Wifi,
            Gamepad,
            Touch,
            Sun,
            Warmth,
            AlignJustify,
            Indent,
            Tag,
            Upload,
            List,
            Palette,
            Folder,
            Plus,
            WifiOff,
            Bolt
        };
        bool init_icons(const char *atlas_path);
        void shutdown_icons();
        bool icons_loaded();
        unsigned mix(unsigned a, unsigned b, float amount);
        void gradient(int x, int y, int width, int height, unsigned top, unsigned bottom);
        void rounded(int x, int y, int width, int height, unsigned fill, int radius = 9);
        void panel(int x, int y, int width, int height, bool selected = false);
        void card(int x, int y, int width, int height, CardStyle style = CardStyle::Standard,
                  bool selected = false, int radius = 8);
        void cover_frame(int x, int y, int width, int height, int radius = 6, bool selected = false);
        void divider(int x, int y, int length, bool vertical = false, unsigned tint = 0);
        void pill(int x, int y, int width, int height, unsigned fill, unsigned border_color = 0,
                  bool active = false);
        void toggle_switch(int x, int y, bool on, bool focused = false);
        void color_swatch(int cx, int cy, int radius, unsigned fill, unsigned rim, bool selected);
        void focus_ring(float x, float y, float width, float height, float radius = 10.f, float alpha_scale = 1.f);
        void toast_box(int x, int y, int width, int height, float opacity = 1.f);
        void bookmark_ribbon(int x, int y, int width, int height, unsigned top_color, unsigned bottom_color);
        void procedural_cover_bg(int x, int y, int width, int height, std::uint32_t seed);
        enum class ButtonState
        {
            Normal,
            Focused,
            Pressed,
            Disabled
        };
        enum class ButtonStyle
        {
            Secondary,
            Primary
        };
        enum class ControllerButton
        {
            None,
            Cross,
            Circle,
            Square,
            Triangle,
            Start,
            Select,
            L,
            R
        };
        constexpr int hint_bar_top = 496, hint_bar_height = 48, hint_bar_center = 520;
        int controller_icon_width(ControllerButton button);
        void controller_icon(ControllerButton button, int x, int center_y, unsigned tint = text);
        void controller_icon_scaled(ControllerButton button, int x, int center_y, float scale, unsigned tint = text);
        void hint_bar(int width = 960, int height = 544, int y_offset = 0);
        void button(int x, int y, int width, int height, ButtonState state = ButtonState::Normal,
                    ButtonStyle style = ButtonStyle::Secondary);
        void button_focus(int x, int y, int width, int height);
        void popup(const ui::Rect &box);
        void reading_card(int x, int y, int width, int height);
        void icon(Icon kind, int x, int y, unsigned tint = text, float scale = 1);
        void battery_icon(int x, int center_y, int percent, bool charging, unsigned tint = text);
        void wifi_icon(int x, int center_y, bool connected, unsigned tint = text);
        void progress(int x, int y, int width, float fraction, int height = 5);
        void spinner(int cx, int cy, int radius, float phase, unsigned tint = accent);
        void draw_book_spread_bg(int page_theme, float book_progress, bool immersive);
        unsigned highlight_fill_color(HighlightColor color, int page_theme);
        unsigned highlight_accent_color(HighlightColor color);
        unsigned tts_highlight_fill_color(int page_theme);
        unsigned tts_highlight_accent_color(int page_theme);
    }
}