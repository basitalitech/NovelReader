#pragma once
#include <cstddef>
#include <vector>
struct TestDrawnRect
{
    float x, y, w, h;
    unsigned color;
};
inline bool &test_capture_rects()
{
    static bool value = false;
    return value;
}
inline std::vector<TestDrawnRect> &test_drawn_rects()
{
    static std::vector<TestDrawnRect> value;
    return value;
}
struct vita2d_color_vertex
{
    float x, y, z;
    unsigned color;
};
struct vita2d_texture_vertex
{
    float x, y, z, u, v;
};
enum SceGxmPrimitiveType
{
    SCE_GXM_PRIMITIVE_TRIANGLES
};
inline bool &test_pool_failure()
{
    static bool value = false;
    return value;
}
inline unsigned &test_pool_bytes()
{
    static unsigned value = 0;
    return value;
}
inline void *vita2d_pool_memalign(unsigned size, unsigned)
{
    test_pool_bytes() = size;
    alignas(16) static unsigned char storage[524288];
    return !test_pool_failure() && size <= sizeof(storage) ? storage : nullptr;
}
using DrawArrayObserver = void (*)(const vita2d_color_vertex *, std::size_t);
inline DrawArrayObserver &draw_array_observer()
{
    static DrawArrayObserver observer = nullptr;
    return observer;
}
inline void vita2d_draw_array(SceGxmPrimitiveType, const vita2d_color_vertex *vertices, std::size_t count)
{
    if (draw_array_observer())
        draw_array_observer()(vertices, count);
}
struct vita2d_font
{
};
struct vita2d_pgf
{
};
struct vita2d_texture
{
};
constexpr int SCE_GXM_TEXTURE_FORMAT_A8B8G8R8 = 0;
constexpr int SCE_GXM_TEXTURE_FILTER_LINEAR = 0;
template <class... T>
void vita2d_texture_set_filters(T...) {}
inline bool &test_render_target_failure()
{
    static bool value = false;
    return value;
}
inline unsigned &test_texture_parts()
{
    static unsigned value = 0;
    return value;
}
inline unsigned &test_fullscreen_clips()
{
    static unsigned value = 0;
    return value;
}
inline unsigned &test_textured_batches()
{
    static unsigned value = 0;
    return value;
}
inline void vita2d_draw_array_textured(const vita2d_texture *, SceGxmPrimitiveType, const vita2d_texture_vertex *, std::size_t, unsigned)
{
    ++test_texture_parts();
    ++test_textured_batches();
}
inline vita2d_texture *vita2d_create_empty_texture_rendertarget(unsigned, unsigned, int)
{
    static vita2d_texture texture;
    return test_render_target_failure() ? nullptr : &texture;
}
inline bool &test_offscreen_drawing()
{
    static bool value = false;
    return value;
}
inline unsigned &test_offscreen_presents()
{
    static unsigned value = 0;
    return value;
}
inline unsigned &test_swap_count()
{
    static unsigned value = 0;
    return value;
}
template <class... T>
void vita2d_start_drawing_advanced(T...) { test_offscreen_drawing() = true; }
template <class... T>
void vita2d_draw_texture_part(T...) { ++test_texture_parts(); }
inline bool &test_stub_png_load()
{
    static bool value = false;
    return value;
}
inline int &test_stub_png_width()
{
    static int value = 100;
    return value;
}
inline int &test_stub_png_height()
{
    static int value = 160;
    return value;
}
struct TestIconDraw
{
    float x, y, u, v, w, h, sx, sy;
    unsigned color;
};
inline std::vector<TestIconDraw> &test_icon_draws()
{
    static std::vector<TestIconDraw> value;
    return value;
}
inline void vita2d_draw_texture_tint_part_scale(const vita2d_texture *, float x, float y, float tx, float ty, float tw, float th, float sx, float sy, unsigned color)
{
    ++test_texture_parts();
    test_icon_draws().push_back({x, y, tx, ty, tw, th, sx, sy, color});
}
inline vita2d_texture *vita2d_load_PNG_file(const char *)
{
    static vita2d_texture stub_tex;
    return test_stub_png_load() ? &stub_tex : nullptr;
}
inline void vita2d_free_texture(vita2d_texture *) {}
inline int vita2d_texture_get_width(const vita2d_texture *) { return test_stub_png_width(); }
inline int vita2d_texture_get_height(const vita2d_texture *) { return test_stub_png_height(); }
template <class... T>
void vita2d_set_clear_color(T...) {}
template <class... T>
void vita2d_start_drawing(T...) { test_offscreen_drawing() = false; }
template <class... T>
void vita2d_clear_screen(T...) {}
template <class... T>
void vita2d_end_drawing(T...) {}
template <class... T>
void vita2d_common_dialog_update(T...) {}
template <class... T>
void vita2d_swap_buffers(T...)
{
    ++test_swap_count();
    if (test_offscreen_drawing())
        ++test_offscreen_presents();
}
template <class... T>
void vita2d_wait_rendering_done(T...) {}
inline void vita2d_draw_rectangle(float x, float y, float w, float h, unsigned color)
{
    if (test_capture_rects())
        test_drawn_rects().push_back({x, y, w, h, color});
}
template <class... T>
void vita2d_draw_line(T...) {}
template <class... T>
void vita2d_draw_fill_circle(T...) {}
template <class... T>
void vita2d_draw_texture_scale(T...) {}
template <class... T>
void vita2d_draw_texture_tint(T...) {}
template <class... T>
void vita2d_draw_texture_tint_scale(T...) {}
template <class... T>
void vita2d_enable_clipping(T...) {}
template <class... T>
void vita2d_disable_clipping(T...) {}
inline void vita2d_set_clip_rectangle(int left, int top, int right, int bottom)
{
    if (left == 0 && top == 0 && right == 960 && bottom == 544)
        ++test_fullscreen_clips();
}