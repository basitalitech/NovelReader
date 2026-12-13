#include "app/app_state.hpp"

extern "C"
{
    unsigned int _newlib_heap_size_user = 64 * 1024 * 1024;
}

using namespace novelreader;

#ifndef NOVELREADER_FRONTEND_TESTS
namespace
{
    int power_callback(int /*notifyId*/, int /*notifyCount*/, int powerInfo, void *userData)
    {
        if (userData)
            static_cast<App *>(userData)->handle_power_event(static_cast<unsigned>(powerInfo));
        return 0;
    }
} // namespace

int main()
{
#ifdef NOVELREADER_PROFILE
    const auto launched_at = reader::perf::now();
#else
    constexpr std::uint64_t launched_at = 0;
#endif
    SceAppUtilInitParam app_init{};
    SceAppUtilBootParam app_boot{};
    sceAppUtilInit(&app_init, &app_boot);
    SceCommonDialogConfigParam dialog_config{};
    sceCommonDialogSetConfigParam(&dialog_config);
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(root.c_str(), 0777);
    sceIoMkdir(books_directory.c_str(), 0777);
    sceIoMkdir(progress_directory.c_str(), 0777);
    sceIoMkdir(thumbnails_directory.c_str(), 0777);
    sceIoMkdir((root + "/fonts").c_str(), 0777);
    sceIoMkdir(updates_directory.c_str(), 0777);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    const bool touch_enabled = sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START) >= 0;
    SceTouchPanelInfo panel{};
    if (sceTouchGetPanelInfo(SCE_TOUCH_PORT_FRONT, &panel) < 0 || panel.maxDispX <= panel.minDispX || panel.maxDispY <= panel.minDispY)
    {
        panel.minDispX = panel.minDispY = 0;
        panel.maxDispX = 1919;
        panel.maxDispY = 1087;
    }
    SceTouchPanelInfo back_panel{};
    if (sceTouchGetPanelInfo(SCE_TOUCH_PORT_BACK, &back_panel) < 0 || back_panel.maxDispX <= back_panel.minDispX || back_panel.maxDispY <= back_panel.minDispY)
    {
        back_panel.minDispX = 0;
        back_panel.maxDispX = 1919;
        back_panel.minDispY = 108;
        back_panel.maxDispY = 889;
    }
    bool back_touch_sampling = false;
    if (vita2d_init() < 0)
    {
        sceKernelExitProcess(1);
        return 1;
    }
    vita2d_set_vblank_wait(1);
    auto *font = vita2d_load_default_pgf();
    if (!font)
    {
        vita2d_fini();
        sceKernelExitProcess(1);
        return 1;
    }

    {
        App app(font, reader::speech::platform_audio, {}, launched_at);
        const SceUID power_cbid = sceKernelCreateCallback("NovelReaderPowerCb", 0, power_callback, &app);
        if (power_cbid >= 0)
            scePowerRegisterCallback(power_cbid);
        reader::controls::Repeat repeat;
        reader::controls::Stick left_stick, right_stick;
        reader::controls::Touch touch;
        reader::controls::RearTouch rear_touch;
        std::vector<reader::controls::Point> points, back_points;
        points.reserve(SCE_TOUCH_MAX_REPORT);
        back_points.reserve(SCE_TOUCH_MAX_REPORT);
        std::uint64_t previous_time = 0;
        bool running = true;
        while (running)
        {
            sceKernelCheckCallback();
            if (app.consume_power_resumed())
            {
                repeat.cancel_until_release(0xffffffffu);
                left_stick.cancel_until_neutral();
                right_stick.cancel_until_neutral();
                touch.cancel_until_release();
                rear_touch.cancel_until_release();
                previous_time = 0;
            }
            const bool want_back_touch = app.rear_touch_enabled();
            if (want_back_touch != back_touch_sampling)
            {
                if (want_back_touch)
                    back_touch_sampling = sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START) >= 0;
                else
                {
                    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_STOP);
                    back_touch_sampling = false;
                }
                rear_touch.cancel_until_release();
            }
            SceCtrlData pad{};
            pad.lx = pad.ly = pad.rx = pad.ry = 128;
            const bool pad_ready = sceCtrlPeekBufferPositive(0, &pad, 1) > 0;
            const auto now = sceKernelGetProcessTimeWide();
#ifdef NOVELREADER_PROFILE
            if (previous_time && now >= previous_time)
                reader::perf::record(reader::perf::Event::FrameInterval, now - previous_time);
#endif
            const auto seconds = previous_time && now >= previous_time ? std::min<std::uint64_t>(now - previous_time, 50000) / 1000000.0f : 0;
            previous_time = now;
            const auto before = app.screen();
            const auto context_before = app.input_context();
            const auto left = left_stick.direction(pad.lx, pad.ly), right = right_stick.direction(pad.rx, pad.ry);
            const bool image_pan = app.can_pan_image();
            auto held = pad.buttons | app.navigation_sticks(left, right);
            if ((held & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) == (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))
                held &= ~(SCE_CTRL_LEFT | SCE_CTRL_RIGHT);
            if ((held & (SCE_CTRL_UP | SCE_CTRL_DOWN)) == (SCE_CTRL_UP | SCE_CTRL_DOWN))
                held &= ~(SCE_CTRL_UP | SCE_CTRL_DOWN);
            const unsigned shoulders = SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER;
            if ((held & shoulders) == shoulders)
                repeat.cancel_until_release(shoulders);
            const auto pressed = pad_ready ? repeat.sample(held, app.repeatable_buttons(), now) : 0;
            reader::controls::Gesture gesture;
            bool front_touch_active = false;
            if (touch_enabled)
            {
                SceTouchData data{};
                if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &data, 1) > 0 && !pad.buttons && !left && !right)
                {
                    points.clear();
                    for (unsigned i = 0; i < std::min<unsigned>(data.reportNum, SCE_TOUCH_MAX_REPORT); ++i)
                        points.push_back({data.report[i].id,
                                          reader::controls::display_coordinate(data.report[i].x, panel.minDispX, panel.maxDispX, 960),
                                          reader::controls::display_coordinate(data.report[i].y, panel.minDispY, panel.maxDispY, 544)});
                    front_touch_active = !points.empty();
                    gesture = touch.sample(points, now, before == Screen::Image || app.inspecting_image(),
                                           (before == Screen::Reader && !app.inspecting_image()) || app.can_drag_library());
                }
                else
                {
                    touch.cancel_until_release();
                    if (before == Screen::Reader || app.can_drag_library())
                        gesture.kind = reader::controls::GestureKind::Cancel;
                }
            }
            running = app.physical_input(pressed);
            if (!running)
                break;
            if (image_pan && app.can_pan_image() && pad_ready && !pad.buttons)
            {
                app.image_sticks(left ? reader::controls::axis(pad.lx) : 0,
                                 left ? reader::controls::axis(pad.ly) : 0,
                                 right ? -reader::controls::axis(pad.ry) : 0, seconds);
            }
            if (app.input_context() == context_before)
                running = app.gesture(gesture);
            if (back_touch_sampling)
            {
                const bool suppressed = !app.reader_surface_active() || pad.buttons || left || right ||
                                        front_touch_active || gesture.kind != reader::controls::GestureKind::None ||
                                        app.input_context() != context_before;
                SceTouchData back_data{};
                back_points.clear();
                if (!suppressed && sceTouchPeek(SCE_TOUCH_PORT_BACK, &back_data, 1) > 0)
                {
                    for (unsigned i = 0; i < std::min<unsigned>(back_data.reportNum, SCE_TOUCH_MAX_REPORT); ++i)
                        back_points.push_back({back_data.report[i].id,
                                               reader::controls::display_coordinate(back_data.report[i].x, back_panel.minDispX, back_panel.maxDispX, 960),
                                               reader::controls::display_coordinate(back_data.report[i].y, back_panel.minDispY, back_panel.maxDispY, 544)});
                }
                const auto rear_action = rear_touch.sample(back_points, now, suppressed, app.rear_touch_reversed(), app.portrait_orientation());
                if (rear_action != reader::controls::RearTouchAction::None && app.input_context() == context_before)
                    running = app.input(rear_action == reader::controls::RearTouchAction::Next ? SCE_CTRL_RIGHT : SCE_CTRL_LEFT);
            }
            if (app.input_context() != context_before)
            {
                repeat.cancel_until_release(held);
                left_stick.cancel_until_neutral();
                right_stick.cancel_until_neutral();
                touch.cancel_until_release();
                rear_touch.cancel_until_release();
            }
            app.step_frame();
        }
        if (power_cbid >= 0)
        {
            scePowerUnregisterCallback(power_cbid);
            sceKernelDeleteCallback(power_cbid);
        }
    }
    vita2d_free_pgf(font);
    vita2d_fini();
    sceAppUtilShutdown();
    if (back_touch_sampling)
        sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_STOP);
    if (touch_enabled)
        sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_STOP);
    sceKernelExitProcess(0);
    return 0;
}
#endif
