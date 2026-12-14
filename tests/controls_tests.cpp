#include "controls.hpp"
#include "ui.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace
{
    void check(bool value, const char *message)
    {
        if (!value)
            throw std::runtime_error(message);
    }
    bool near(float a, float b) { return std::abs(a - b) < 0.001f; }
}

int main()
{
    using namespace reader::controls;
    try
    {
        Stick stick;
        check(stick.direction(128, 128) == None && stick.direction(160, 128) == None, "Stick drift triggered movement");
        check(stick.direction(200, 128) == Right, "Horizontal stick direction");
        check(stick.direction(163, 128) == Right, "Stick hysteresis lost hold near threshold");
        check(stick.direction(155, 128) == None, "Stick did not release inside dead zone");
        check(stick.direction(128, 0) == Up, "Vertical stick direction");
        check(stick.direction(230, 25) == Up, "Diagonal stick changed axis from small jitter");
        check(stick.direction(255, 100) == Right, "Dominant stick axis did not change");
        stick.cancel_until_neutral();
        check(stick.direction(255, 128) == None, "Held stick carried into another screen");
        check(stick.direction(128, 128) == None && stick.direction(0, 128) == Left, "Stick did not rearm after neutral");
        check(near(axis(128), 0) && near(axis(168), 0), "Continuous stick dead zone");
        check(near(axis(0), -1) && near(axis(255), 1) && axis(200) > 0 && axis(200) < 1, "Continuous stick range");

        Repeat repeat;
        constexpr unsigned confirm = 16;
        check(repeat.sample(Right, Right, 1000) == Right, "Initial direction not immediate");
        check(repeat.sample(Right, Right, 350999) == 0, "Repeat started before delay");
        check(repeat.sample(Right, Right, 351000) == Right, "First repeat missing");
        check(repeat.sample(Right | confirm, Right, 360000) == confirm, "Confirm edge lost or direction repeated early");
        check(repeat.sample(Right | confirm, Right, 491000) == Right, "Held confirm repeated or direction stalled");
        check(repeat.sample(0, Right, 500000) == 0 && repeat.sample(Right, Right, 510000) == Right, "Repress not immediate");
        check(repeat.held() == Right && repeat.released() == 0, "Held state does not match the sample");
        repeat.sample(0, Right, 520000);
        check(repeat.held() == 0 && repeat.released() == Right, "Direction release was lost");
        repeat.sample(Right | confirm, Right, 530000);
        repeat.cancel_until_release(Right | confirm);
        check(repeat.sample(Right | confirm, Right, 1000000) == 0, "Held inputs leaked across a transition");
        check(repeat.sample(Right, Right, 1100000) == 0, "Releasing confirm rearmed a held direction");
        check(repeat.sample(Right | confirm, Right, 1200000) == confirm, "A fresh confirm was blocked by another held key");
        repeat.sample(0, Right, 1210000);
        check(repeat.sample(Right, Right, 1220000) == Right, "Transition suppression imposed a cooldown after release");
        Repeat shoulders;
        check(shoulders.sample(confirm, 0, 1000) == confirm && shoulders.sample(confirm, 0, 900000) == 0,
              "A nonrepeatable shortcut repeats when held");
        shoulders.cancel_until_release(Left | Right);
        check(shoulders.sample(confirm | Left | Right, Left | Right, 1000000) == 0 &&
                  shoulders.sample(confirm | Right, Left | Right, 1100000) == 0,
              "Opposing-shoulder cancellation rearmed a held confirm or shoulder");

        check(display_coordinate(0, 0, 1919, 960) == 0 && display_coordinate(1919, 0, 1919, 960) == 959 &&
                  display_coordinate(960, 0, 1919, 960) == 480,
              "Touch display scaling");
        check(display_coordinate(50, 100, 2019, 960) == 0 && display_coordinate(3000, 100, 2019, 960) == 959,
              "Touch coordinate clamping");
        {
            Touch live;
            check(live.sample({{1, 750, 240}}, 1000, false, true).kind == GestureKind::None, "Reader touch starts as a drag");
            auto drag = live.sample({{1, 650, 260}}, 101000, false, true);
            check(drag.kind == GestureKind::Drag && drag.dx == -100 && drag.dy == 20 && drag.start_x == 750,
                  "Reader drag does not preserve total displacement");
            check(live.sample({{1, 650, 260}}, 201000, false, true).kind == GestureKind::None, "Stationary finger emits new motion");
            check(live.sample({}, 3001000, false, true).kind == GestureKind::Release, "Slow reader drag is lost on release");
            check(live.sample({}, 3101000, false, true).kind == GestureKind::None, "Reader release repeats");
            live.sample({{1, 750, 240}}, 3201000, false, true);
            live.sample({{1, 650, 240}}, 3301000, false, true);
            check(live.sample({{1, 650, 240}, {2, 700, 240}}, 3401000, false, true).kind == GestureKind::Cancel,
                  "Multitouch does not cancel reader tracking");
            check(live.sample({}, 3501000, false, true).kind == GestureKind::None, "Canceled reader gesture leaks a release");
        }
        check(toolbar_hit(28, 500, 4) == 0 && toolbar_hit(931, 539, 4) == 3, "Native toolbar boundary hit");
        check(toolbar_hit(180, 500, 6) == 1 && toolbar_hit(176, 500, 6) == -1, "Toolbar gap activated an action");
        check(toolbar_hit(936, 500, 4) == -1 && toolbar_hit(100, 483, 4) == -1 && toolbar_hit(100, 544, 4) == -1,
              "Toolbar hit outside bounds");
        check(list_row_hit(100, 96, 40, 610, 96, 57, 53) == 0 &&
                  list_row_hit(100, 153, 40, 610, 96, 57, 53) == 1,
              "Library row selection");
        check(list_row_hit(100, 150, 40, 610, 96, 57, 53) == -1 &&
                  list_row_hit(700, 100, 40, 610, 96, 57, 53) == -1 &&
                  list_row_hit(100, 440, 40, 610, 96, 57, 53) == -1,
              "Row gap or blank area selected a book");

        for (int row = 0; row < reader::ui::page_size; ++row)
        {
            const int y = reader::ui::library_top + row * reader::ui::library_pitch;
            check(list_row_hit(100, y, 40, 610, reader::ui::library_top, reader::ui::library_pitch,
                               reader::ui::library_row_height) == row,
                  "Modern library row is not touchable");
        }
        for (int count = 1; count <= 20; ++count)
        {
            const reader::ui::Popup popup(count, count - 1);
            check(popup.box.x > 480 && popup.box.y >= 24 && popup.box.x + popup.box.width == 936 &&
                      popup.box.y + popup.box.height == 484,
                  "Popup escaped display margins");
            check(popup.visible == std::min(count, 11), "Popup height does not follow its options");
            for (int i = popup.first; i < popup.first + popup.visible; ++i)
            {
                const auto row = popup.row(i);
                check(row.contains(row.x + 20, row.y + 17) && !row.contains(row.x + row.width, row.y + 17), "Popup hit target includes its gutter");
                check(row.y + row.height < 496, "Popup row overlaps bottom bar");
            }
        }
        for (int count = 2; count <= 6; ++count)
        {
            const auto options = reader::ui::action_toolbar_button(count - 1, count);
            check(options.x == 776 && options.x + options.width == 932, "Options must stay at the right edge");
            for (int item = 0; item < count - 1; ++item)
            {
                const auto target = reader::ui::action_toolbar_button(item, count);
                const auto next = reader::ui::action_toolbar_button(item + 1, count);
                check(target.width >= 140 && target.x + target.width < next.x, "Footer actions overlap or are too small");
                check(!target.contains(target.x + target.width, 522), "Footer gap activates an action");
            }
        }
        const auto resume = reader::ui::home_continue();
        check(resume.x >= reader::ui::sidebar_width && resume.y + resume.height < reader::ui::toolbar_top,
              "Home action overlaps navigation or footer");
        using reader::ui::Direction;
        using reader::ui::FocusTarget;
        const auto verify_focus = [](const std::vector<FocusTarget> &targets)
        {
            for (const auto &start : targets)
            {
                if (!start.enabled)
                    continue;
                std::vector<int> reached{start.id};
                for (std::size_t at = 0; at < reached.size(); ++at)
                {
                    const auto neighbors = reader::ui::focus_neighbors(targets, reached[at]);
                    for (const auto next : neighbors)
                    {
                        bool seen = false;
                        for (const auto known : reached)
                            if (known == next)
                                seen = true;
                        if (!seen)
                            reached.push_back(next);
                    }
                }
                for (const auto &target : targets)
                    if (target.enabled)
                    {
                        bool seen = false;
                        for (const auto known : reached)
                            if (known == target.id)
                                seen = true;
                        check(seen, "A visible enabled control is unreachable by D-pad");
                    }
            }
            for (const auto &target : targets)
            {
                check(target.box.height >= (target.id >= 2000 && target.id < 3000 ? 34 : 44), "Interactive control is below minimum height");
                check(target.box.x >= 0 && target.box.y >= 20 && target.box.x + target.box.width <= 960 &&
                          target.box.y + target.box.height <= 544,
                      "Control extends outside the screen");
            }
        };
        // The Library registry contains its header and visible cards. Sidebar
        // and footer are hints/navigation shortcuts, not focusable widgets.
        for (int books = 0; books <= 4; ++books)
        {
            std::vector<FocusTarget> targets;
            targets.push_back({200, reader::ui::library_action(0), true});
            for (int i = 0; i < books; ++i)
                targets.push_back({1000 + i, reader::ui::grid_book(i), true});
            verify_focus(targets);
            check(reader::ui::focus_neighbor(targets, 200, Direction::Right) == 200, "Add Book exposes a removed Search target");
            if (books)
            {
                check(reader::ui::focus_neighbor(targets, 200, Direction::Down) >= 1000,
                      "Sparse Library pulls Add Book focus into the sidebar");
                check(reader::ui::focus_neighbor(targets, 1000, Direction::Up) == 200, "Cover cannot reach action row");
                const auto down = reader::ui::focus_neighbor(targets, 1000, Direction::Down);
                check(down == 1000, "Last grid row moved focus into a non-content region");
            }
        }
        for (int rows = 1; rows <= 5; ++rows)
        {
            std::vector<FocusTarget> targets;
            for (int i = 0; i < rows; ++i)
                targets.push_back({1000 + i, reader::ui::contents_row(i), true});
            for (int i = 0; i < 5; ++i)
                targets.push_back({300 + i, reader::ui::action_toolbar_button(i, 5), i != 2});
            verify_focus(targets);
            check(reader::ui::focus_neighbor(targets, 1000, Direction::Left) == 1000,
                  "Left from a chapter row jumps diagonally to the footer");
        }
        // A modal graph contains only its own controls. Disabled menu entries
        // and partial pages are skipped; Close and paging remain reachable.
        for (int entries = 1; entries <= 6; ++entries)
        {
            std::vector<FocusTarget> targets;
            for (int i = 0; i < entries; ++i)
                targets.push_back({2000 + i, reader::ui::Popup(entries).row(i), i != 1});
            verify_focus(targets);
        }
        std::vector<FocusTarget> single{{7, {24, 124, 200, 56}, true}, {8, {240, 124, 200, 56}, false}};
        for (const auto neighbor : reader::ui::focus_neighbors(single, 7))
            check(neighbor == 7, "Focus wraps or selects a disabled control");
        single[0].enabled = false;
        check(reader::ui::focus_neighbor(single, 7, Direction::Right) == -1, "All-disabled graph exposes a target");
        std::vector<FocusTarget> settings;
        for (int i = 0; i < 5; ++i)
            settings.push_back({1000 + i, reader::ui::settings_row(i), true});
        for (int i = 0; i < 4; ++i)
            settings.push_back({300 + i, reader::ui::action_toolbar_button(i, 4), true});
        verify_focus(settings);
        for (int count = 1; count <= 6; ++count)
            for (int item = 0; item < count; ++item)
            {
                const auto target = reader::ui::toolbar_button(item, count);
                check(target.height >= 44 && target.width >= 140, "Toolbar target is too small");
                check(toolbar_hit(target.x, target.y, count) == item &&
                          toolbar_hit(target.x + target.width - 1, target.y + target.height - 1, count) == item,
                      "Visible toolbar and hit regions disagree");
            }
        check(reader::ui::page_first(0) == 0 && reader::ui::page_first(3) == 0 && reader::ui::page_first(4) == 4,
              "Four-row list boundaries are wrong");
        check(reader::ui::library_top + reader::ui::page_size * reader::ui::library_pitch < reader::ui::toolbar_top,
              "Book rows overlap toolbar");
        for (int i = 0; i < reader::ui::grid_page_size; ++i)
        {
            const auto cover = reader::ui::grid_book(i);
            check(reader::ui::grid_hit(cover.x + cover.width / 2, cover.y + cover.height / 2, 8) == i,
                  "Cover grid selects the wrong book");
            check(cover.x > reader::ui::sidebar_width && cover.y + cover.height < reader::ui::toolbar_top,
                  "Cover overlaps navigation or footer");
            check(reader::ui::grid_hit(cover.x + cover.width, cover.y, 8) == -1, "Cover gutter opens a book");
        }
        check(reader::ui::grid_hit(412, 142, 1) == -1 && reader::ui::grid_hit(100, 200, 8) == -1,
              "Empty grid cells or sidebar open a book");
        // v0.9.5 LibraryLayout presets: exact 232..936 horizontal span, non-overlapping cards, hit-testing, and scroll bounds.
        {
            const struct
            {
                reader::LibraryViewMode view;
                reader::LibraryGridSize size;
                bool titles;
                int expected_cols;
            } cases[] = {
                {reader::LibraryViewMode::List, reader::LibraryGridSize::Normal, true, 1},
                {reader::LibraryViewMode::Grid, reader::LibraryGridSize::Large, true, 3},
                {reader::LibraryViewMode::Grid, reader::LibraryGridSize::Large, false, 3},
                {reader::LibraryViewMode::Grid, reader::LibraryGridSize::Normal, true, 4},
                {reader::LibraryViewMode::Grid, reader::LibraryGridSize::Normal, false, 4},
                {reader::LibraryViewMode::Grid, reader::LibraryGridSize::Compact, true, 5},
                {reader::LibraryViewMode::Grid, reader::LibraryGridSize::Compact, false, 5},
            };
            for (const auto &c : cases)
            {
                const auto layout = reader::ui::library_layout(c.view, c.size, c.titles);
                check(layout.columns == c.expected_cols, "LibraryLayout column count mismatch");
                const auto first_cell = layout.item_rect(0, 0);
                const auto last_in_row = layout.item_rect(layout.columns - 1, 0);
                check(first_cell.x == 220 && last_in_row.x + last_in_row.width == 936,
                      "LibraryLayout row does not align cleanly across 220..936");
                for (int col = 0; col + 1 < layout.columns; ++col)
                {
                    const auto a = layout.item_rect(col, 0), b = layout.item_rect(col + 1, 0);
                    check(a.x + a.width < b.x, "Adjacent LibraryLayout cards overlap horizontally");
                }
                check(reader::ui::library_hit(layout, first_cell.x + first_cell.width / 2,
                                              first_cell.y + first_cell.height / 2, 20, 0) == 0,
                      "LibraryLayout hit-test missed item 0");
                check(reader::ui::library_hit(layout, 100, 200, 20, 0) == -1,
                      "LibraryLayout hit-test accepted sidebar coordinates");
                const int max_scroll = layout.max_scroll(20);
                check(max_scroll > 0, "20 books should require vertical scrolling");
                check(layout.first_visible(layout.item_height - 1) == 0 &&
                          layout.first_visible(layout.item_height) == static_cast<std::size_t>(layout.columns),
                      "LibraryLayout first_visible boundary off by one");
            }
            const auto compact_no_titles = reader::ui::library_layout(
                reader::LibraryViewMode::Grid, reader::LibraryGridSize::Compact, false);
            check(compact_no_titles.end_visible(20, 0) == 10,
                  "Compact cover-only grid should display 2 full rows (10 covers) at scroll=0");
            const auto list_layout = reader::ui::library_layout(
                reader::LibraryViewMode::List, reader::LibraryGridSize::Normal, true);
            check(list_layout.end_visible(20, 0) == 4 && list_layout.item_rect(3, 0).y + list_layout.item_height <= reader::ui::grid_bottom,
                  "List layout should fit 4 complete rows inside the viewport");
            check(reader::ui::marquee_offset(0, 2000000) == 0 &&
                      reader::ui::marquee_offset(96, 500000) == 0 &&
                      reader::ui::marquee_offset(96, 2000000) == 48 &&
                      reader::ui::marquee_offset(96, 3500000) == 96,
                  "List marquee offset timing is wrong");
        }
        for (int i = 0; i < 6; ++i)
        {
            const auto nav = reader::ui::sidebar_item(i);
            check(nav.x >= 0 && nav.x + nav.width < reader::ui::sidebar_width && nav.y + nav.height < reader::ui::toolbar_top,
                  "Sidebar navigation overlaps content");
        }
        for (std::size_t lines = 1; lines <= 5; ++lines)
            check(reader::ui::feedback_height(lines, false, true) - 16 >= 64, "A short error makes Retry too small to tap");
        std::size_t chapter = 99;
        check(reader::ui::chapter_number("1", 20000, chapter) && chapter == 0, "Jump to first chapter");
        check(reader::ui::chapter_number("20000", 20000, chapter) && chapter == 19999, "Jump to last online chapter");
        for (const auto &invalid : {"", "0", "20001", "-1", "1.5", "1x", "999999999999999999999"})
            check(!reader::ui::chapter_number(invalid, 20000, chapter), "Invalid chapter number accepted");
        check(!reader::ui::chapter_number("1", 0, chapter), "Jump accepted an empty contents list");
        std::vector<reader::LibraryItem> collection(4);
        check(reader::ui::recent_book(collection) == collection.size(), "New library has a resume target");
        collection[0].progress.last_read = 10;
        collection[1].guide = true;
        collection[1].progress.last_read = 40;
        collection[2].error = "Missing file";
        collection[2].progress.last_read = 50;
        collection[3].progress.last_read = 30;
        check(reader::ui::recent_book(collection) == 1, "Resume excluded the most recently read welcome TXT");
        collection[1].progress = {};
        check(reader::ui::recent_book(collection) == 3, "Resume did not select the latest readable book");
        collection[3].directory = true;
        check(reader::ui::recent_book(collection) == 0, "Resume selected a directory");
        collection[0].progress.last_read = 0;
        collection[0].progress.offset = 120;
        check(reader::ui::recent_book(collection) == 0, "Resume ignored legacy TXT progress without a timestamp");

        Touch touch;
        check(touch.sample({{1, 100, 100}}, 1000, false).kind == GestureKind::None, "Touch activated before release");
        auto gesture = touch.sample({}, 101000, false);
        check(gesture.kind == GestureKind::Tap && near(gesture.x, 100), "Tap recognition");
        check(touch.sample({}, 102000, false).kind == GestureKind::None, "Tap repeated while idle");
        touch.sample({{1, 100, 100}}, 200000, false);
        check(touch.sample({}, 850000, false).kind == GestureKind::Hold, "Long press recognition");
        touch.sample({{1, 700, 220}}, 1000000, false);
        touch.sample({{1, 400, 225}}, 1100000, false);
        gesture = touch.sample({}, 1200000, false);
        check(gesture.kind == GestureKind::Swipe && near(gesture.dx, -300) && near(gesture.dy, 5), "Page swipe recognition");
        check(near(gesture.start_x, 700) && near(gesture.start_y, 220), "Swipe lost its touch-down position");
        touch.sample({{1, 100, 100}}, 1300000, false);
        touch.sample({{1, 180, 100}}, 1400000, false);
        touch.sample({{1, 100, 100}}, 1500000, false);
        check(touch.sample({}, 1600000, false).kind == GestureKind::None, "Drag returning to start became an accidental tap");
        touch.sample({{1, 100, 100}}, 1700000, false);
        touch.cancel_until_release();
        check(touch.sample({{1, 100, 100}}, 1800000, false).kind == GestureKind::None &&
                  touch.sample({}, 1900000, false).kind == GestureKind::None,
              "Screen transition generated a tap");
        touch.sample({{1, 100, 100}}, 2000000, false);
        check(touch.sample({{2, 100, 100}}, 2100000, false).kind == GestureKind::None &&
                  touch.sample({}, 2200000, false).kind == GestureKind::None,
              "Replaced finger generated a tap");

        touch.sample({{1, 200, 200}, {2, 400, 200}}, 2300000, true);
        gesture = touch.sample({{2, 500, 200}, {1, 100, 200}}, 2400000, true);
        check(gesture.kind == GestureKind::Transform && near(gesture.scale, 2) && near(gesture.x, 300) && near(gesture.dx, 0),
              "Pinch scale changed with report order");
        check(touch.sample({{1, 100, 200}}, 2500000, true).kind == GestureKind::None, "Pinch-to-drag jumped");
        gesture = touch.sample({{1, 120, 210}}, 2600000, true);
        check(gesture.kind == GestureKind::Transform && near(gesture.dx, 20) && near(gesture.dy, 10), "Live image drag");
        check(touch.sample({}, 2700000, true).kind == GestureKind::None, "Pinch release generated a tap");
        touch.sample({{1, 100, 100}, {2, 200, 100}}, 2800000, false);
        check(touch.sample({}, 2900000, false).kind == GestureKind::None, "Two fingers activated a menu row");
        touch.sample({{1, 100, 100}}, 3000000, true);
        touch.sample({{1, 140, 100}}, 3100000, true);
        check(touch.sample({}, 3200000, true).kind == GestureKind::None, "Image drag generated a page swipe");
        touch.sample({{1, 319, 200}}, 3300000, false);
        touch.sample({{1, 322, 200}}, 3350000, false);
        gesture = touch.sample({}, 3400000, false);
        check(gesture.kind == GestureKind::Tap && near(gesture.start_x, 319) && near(gesture.x, 322),
              "Tap cannot validate its original hit target");

        // Confirm/Cancel button swap helper preserves unrelated bits.
        check(swap_buttons(16u | 128u, 16u, 32u) == (32u | 128u), "Cross did not swap to Circle");
        check(swap_buttons(32u | 256u, 16u, 32u) == (16u | 256u), "Circle did not swap to Cross");
        check(swap_buttons(16u | 32u, 16u, 32u) == (16u | 32u), "Simultaneous Cross/Circle changed");
        check(swap_buttons(64u | 128u, 16u, 32u) == (64u | 128u), "Unrelated buttons changed during swap");

        // Rear touchpad accidental-touch guard tests.
        RearTouch rear;
        // Valid right-zone tap -> Next; valid left-zone tap -> Previous (after 300ms cooldown).
        check(rear.sample({{1, 740, 220}}, 1000000, false) == RearTouchAction::None, "Touch down triggered early");
        check(rear.sample({}, 1120000, false) == RearTouchAction::Next, "Valid right rear tap did not turn forward");
        // Bounce inside 300ms cooldown is ignored.
        check(rear.sample({{2, 740, 220}}, 1200000, false) == RearTouchAction::None, "Bounce started during cooldown");
        check(rear.sample({}, 1300000, false) == RearTouchAction::None, "Bounce triggered a double page turn");
        // Left-zone tap after cooldown -> Previous.
        check(rear.sample({{3, 200, 220}}, 1500000, false) == RearTouchAction::None, "Left touch down triggered early");
        check(rear.sample({}, 1600000, false) == RearTouchAction::Previous, "Valid left rear tap did not turn back");
        // Reversed mode swaps left/right meaning.
        check(rear.sample({{4, 200, 220}}, 2000000, false, true) == RearTouchAction::None, "Reversed touch down triggered early");
        check(rear.sample({}, 2100000, false, true) == RearTouchAction::Next, "Reversed left rear tap did not turn forward");
        // Dead zones: center (480), outer grip edge (40), bottom palm rest (480).
        for (const Point p : {Point{5, 480, 220}, Point{6, 40, 220}, Point{7, 920, 220}, Point{8, 740, 480}, Point{9, 740, 20}})
        {
            rear.sample({p}, 2500000, false);
            check(rear.sample({}, 2600000, false) == RearTouchAction::None, "Dead-zone rear touch triggered a turn");
        }
        // Too-short micro-glitch (< 40ms) and resting finger (> 350ms) are rejected.
        rear.sample({{10, 740, 220}}, 3000000, false);
        check(rear.sample({}, 3020000, false) == RearTouchAction::None, "Micro-glitch rear touch triggered a turn");
        rear.sample({{11, 740, 220}}, 3100000, false);
        check(rear.sample({}, 3600000, false) == RearTouchAction::None, "Resting finger triggered a turn");
        // Multi-touch cancels until all fingers lift.
        rear.sample({{12, 740, 220}}, 4000000, false);
        rear.sample({{12, 740, 220}, {13, 200, 220}}, 4050000, false);
        check(rear.sample({}, 4120000, false) == RearTouchAction::None, "Multi-touch rear grip triggered a turn");
        // Excessive drift (> 36px) is rejected.
        rear.sample({{14, 740, 220}}, 4500000, false);
        rear.sample({{14, 800, 220}}, 4560000, false);
        check(rear.sample({}, 4620000, false) == RearTouchAction::None, "Drifting rear touch triggered a turn");
        // Suppression cancels active touch and enforces 250ms cooldown.
        rear.sample({{15, 740, 220}}, 5000000, false);
        check(rear.sample({{15, 740, 220}}, 5050000, true) == RearTouchAction::None, "Suppressed touch triggered");
        check(rear.sample({}, 5100000, false) == RearTouchAction::None, "Suppressed touch leaked on release");
        rear.sample({{16, 740, 220}}, 5200000, false);
        check(rear.sample({}, 5280000, false) == RearTouchAction::None, "Rear touch triggered inside suppression cooldown");
        rear.sample({{17, 740, 220}}, 5400000, false);
        check(rear.sample({}, 5500000, false) == RearTouchAction::Next, "Rear touch did not rearm after suppression cooldown");

        // v0.9.7: Portrait 90° CCW & CW directional, touch point, gesture, and rear-touch remapping.
        constexpr unsigned U = 1u, D = 2u, L = 4u, R = 8u, X = 16u;
        check(remap_directions(U | X, U, D, L, R, 1) == (L | X), "PortraitCCW Up did not map to Left");
        check(remap_directions(D, U, D, L, R, 1) == R, "PortraitCCW Down did not map to Right");
        check(remap_directions(L, U, D, L, R, 1) == D, "PortraitCCW Left did not map to Down");
        check(remap_directions(R, U, D, L, R, 1) == U, "PortraitCCW Right did not map to Up");
        check(remap_directions(U | X, U, D, L, R, 2) == (R | X), "PortraitCW Up did not map to Right");
        check(remap_directions(D, U, D, L, R, 2) == L, "PortraitCW Down did not map to Left");
        check(remap_directions(L, U, D, L, R, 2) == U, "PortraitCW Left did not map to Up");
        check(remap_directions(R, U, D, L, R, 2) == D, "PortraitCW Right did not map to Down");

        const auto p_ccw = map_point_to_portrait({1, 959, 0}, 1);
        check(p_ccw.x == 0 && p_ccw.y == 0, "PortraitCCW top-left point mapping mismatch");
        const auto p_cw = map_point_to_portrait({1, 0, 543}, 2);
        check(p_cw.x == 0 && p_cw.y == 0, "PortraitCW top-left point mapping mismatch");

        const Gesture g_phys{GestureKind::Drag, 400.f, 100.f, 20.f, -30.f, 1.f, 380.f, 130.f};
        const auto g_ccw = map_gesture_to_portrait(g_phys, 1);
        check(near(g_ccw.x, 100.f) && near(g_ccw.y, 560.f) && near(g_ccw.dx, -30.f) && near(g_ccw.dy, -20.f),
              "PortraitCCW gesture mapping mismatch");
        const auto g_cw = map_gesture_to_portrait(g_phys, 2);
        check(near(g_cw.x, 444.f) && near(g_cw.y, 400.f) && near(g_cw.dx, 30.f) && near(g_cw.dy, 20.f),
              "PortraitCW gesture mapping mismatch");

        // Portrait rear touch: in PortraitCCW, physical y=330 -> px=330 (right portrait zone -> Next).
        RearTouch portrait_rear;
        portrait_rear.sample({{20, 480, 330}}, 1000000, false, false, 1);
        check(portrait_rear.sample({}, 1120000, false, false, 1) == RearTouchAction::Next,
              "PortraitCCW rear right-zone tap did not turn forward");
        portrait_rear.sample({{21, 880, 210}}, 1600000, false, false, 1);
        check(portrait_rear.sample({}, 1720000, false, false, 1) == RearTouchAction::Previous,
              "PortraitCCW rear left-zone tap did not turn back");
        std::cout << "Analog and touch control tests passed\n";
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}