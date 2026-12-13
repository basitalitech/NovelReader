#include "controls.hpp"
#include "ui.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace reader
{
    namespace controls
    {
        unsigned Stick::direction(int x, int y)
        {
            x = std::max(0, std::min(255, x)) - 128;
            y = std::max(0, std::min(255, y)) - 128;
            const auto ax = std::abs(x), ay = std::abs(y);
            if (blocked_)
            {
                if (ax <= 32 && ay <= 32)
                    blocked_ = false;
                return None;
            }
            const auto threshold = direction_ == None ? 48 : 32;
            if (ax < threshold && ay < threshold)
                return direction_ = None;
            // Prefer the current axis near diagonals to avoid alternating page/line moves.
            bool horizontal = ax > ay;
            if ((direction_ == Left || direction_ == Right) && ax >= threshold && ay < ax + 16)
                horizontal = true;
            if ((direction_ == Up || direction_ == Down) && ay >= threshold && ax < ay + 16)
                horizontal = false;
            direction_ = horizontal ? (x < 0 ? Left : Right) : (y < 0 ? Up : Down);
            return direction_;
        }

        float axis(int value)
        {
            const auto delta = std::max(0, std::min(255, value)) - 128;
            const auto amount = std::abs(delta);
            if (amount <= 40)
                return 0;
            return (delta < 0 ? -1.0f : 1.0f) * std::min(1.0f, (amount - 40) / 87.0f);
        }

        unsigned Repeat::sample(unsigned held, unsigned repeatable, std::uint64_t now)
        {
            blocked_ &= held;
            held &= ~blocked_;
            held_ = held;
            released_ = previous_ & ~held;
            auto pressed = held & ~previous_;
            const auto directions = held & repeatable;
            if (directions != (previous_ & repeatable))
                repeat_at_ = now + 350000;
            else if (directions && now >= repeat_at_)
            {
                pressed |= directions;
                repeat_at_ = now + 140000;
            }
            previous_ = held;
            return pressed;
        }

        void Repeat::cancel_until_release(unsigned held)
        {
            blocked_ |= held;
            previous_ &= ~held;
            held_ &= ~held;
            released_ = 0;
        }

        void Touch::cancel_until_release()
        {
            active_ = false;
            blocked_ = true;
            multi_ = false;
            second_id_ = -1;
            distance_ = 0;
        }

        Gesture Touch::sample(const std::vector<Point> &points, std::uint64_t now, bool live_transform, bool live_reader)
        {
            if (blocked_)
            {
                if (points.empty())
                    blocked_ = false;
                return {};
            }
            if (points.empty())
            {
                Gesture result;
                if (active_ && !multi_ && now >= started_at_)
                {
                    const auto duration = now - started_at_;
                    const float dx = last_.x - start_.x, dy = last_.y - start_.y;
                    if (!moved_ && duration <= 500000)
                        result = {GestureKind::Tap, float(last_.x), float(last_.y), 0, 0, 1};
                    else if (!moved_ && duration >= 600000)
                        result = {GestureKind::Hold, float(last_.x), float(last_.y), 0, 0, 1};
                    else if (live_reader && moved_)
                        result = {GestureKind::Release, float(last_.x), float(last_.y), dx, dy, 1};
                    else if (!live_transform && duration <= 1500000 && std::max(std::abs(dx), std::abs(dy)) >= 48)
                        result = {GestureKind::Swipe, float(last_.x), float(last_.y), dx, dy, 1};
                }
                result.start_x = start_.x;
                result.start_y = start_.y;
                active_ = false;
                multi_ = false;
                second_id_ = -1;
                distance_ = 0;
                return result;
            }
            if (!active_)
            {
                start_ = last_ = points.front();
                started_at_ = now;
                active_ = true;
                multi_ = false;
                moved_ = false;
                second_id_ = -1;
                distance_ = 0;
            }
            const auto primary = std::find_if(points.begin(), points.end(), [&](const Point &point)
                                              { return point.id == last_.id; });
            if (live_reader && (primary == points.end() || points.size() > 1))
            {
                const Gesture canceled{GestureKind::Cancel, float(last_.x), float(last_.y), 0, 0, 1, float(start_.x), float(start_.y)};
                cancel_until_release();
                return canceled;
            }
            if (primary == points.end())
            {
                cancel_until_release();
                return {};
            }
            if (points.size() > 2)
            {
                cancel_until_release();
                return {};
            }
            if (points.size() == 2)
            {
                multi_ = true;
                if (!live_transform)
                    return {};
                const auto &second = points[0].id == primary->id ? points[1] : points[0];
                const float dx = second.x - primary->x, dy = second.y - primary->y;
                const auto distance = std::sqrt(dx * dx + dy * dy);
                const auto middle_x = (primary->x + second.x) / 2.0f, middle_y = (primary->y + second.y) / 2.0f;
                Gesture result;
                if (second_id_ == second.id && distance_ >= 12 && distance >= 12)
                    result = {GestureKind::Transform, middle_x, middle_y, middle_x - middle_x_, middle_y - middle_y_, distance / distance_};
                second_id_ = second.id;
                distance_ = distance;
                middle_x_ = middle_x;
                middle_y_ = middle_y;
                result.start_x = start_.x;
                result.start_y = start_.y;
                last_ = *primary;
                return result;
            }
            if (second_id_ != -1)
            {
                last_ = *primary;
                second_id_ = -1;
                distance_ = 0;
                return {};
            }
            const auto dx = primary->x - last_.x, dy = primary->y - last_.y;
            if (std::max(std::abs(primary->x - start_.x), std::abs(primary->y - start_.y)) > 12)
                moved_ = true;
            last_ = *primary;
            if (live_reader && moved_ && (dx || dy))
                return {GestureKind::Drag, float(last_.x), float(last_.y), float(last_.x - start_.x), float(last_.y - start_.y), 1, float(start_.x), float(start_.y)};
            if (live_transform && moved_ && (dx || dy))
                return {GestureKind::Transform, float(last_.x), float(last_.y), float(dx), float(dy), 1, float(start_.x), float(start_.y)};
            return {};
        }

        unsigned swap_buttons(unsigned mask, unsigned a, unsigned b)
        {
            const bool has_a = (mask & a) != 0, has_b = (mask & b) != 0;
            if (has_a == has_b)
                return mask;
            return mask ^ (a | b);
        }

        unsigned remap_directions(unsigned mask, unsigned up, unsigned down, unsigned left, unsigned right, int orientation)
        {
            if (orientation != 1 && orientation != 2)
                return mask;
            const unsigned dir_bits = up | down | left | right;
            unsigned result = mask & ~dir_bits;
            if (orientation == 1)
            {
                // 90° CCW (D-pad at bottom): phys Up->Left, Down->Right, Left->Down, Right->Up
                if (mask & up)
                    result |= left;
                if (mask & down)
                    result |= right;
                if (mask & left)
                    result |= down;
                if (mask & right)
                    result |= up;
            }
            else
            {
                // 90° CW (D-pad at top): phys Up->Right, Down->Left, Left->Up, Right->Down
                if (mask & up)
                    result |= right;
                if (mask & down)
                    result |= left;
                if (mask & left)
                    result |= up;
                if (mask & right)
                    result |= down;
            }
            return result;
        }

        Point map_point_to_portrait(Point physical, int orientation)
        {
            if (orientation == 1)
            {
                const int px = std::max(0, std::min(543, physical.y));
                const int py = std::max(0, std::min(959, 959 - physical.x));
                return {physical.id, px, py};
            }
            if (orientation == 2)
            {
                const int px = std::max(0, std::min(543, 543 - physical.y));
                const int py = std::max(0, std::min(959, physical.x));
                return {physical.id, px, py};
            }
            return physical;
        }

        Gesture map_gesture_to_portrait(const Gesture &physical, int orientation)
        {
            if (orientation != 1 && orientation != 2)
                return physical;
            Gesture out = physical;
            if (orientation == 1)
            {
                out.x = physical.y;
                out.y = 960.f - physical.x;
                out.dx = physical.dy;
                out.dy = -physical.dx;
                if (physical.start_x >= 0)
                {
                    out.start_x = physical.start_y;
                    out.start_y = 960.f - physical.start_x;
                }
            }
            else
            {
                out.x = 544.f - physical.y;
                out.y = physical.x;
                out.dx = -physical.dy;
                out.dy = physical.dx;
                if (physical.start_x >= 0)
                {
                    out.start_x = 544.f - physical.start_y;
                    out.start_y = physical.start_x;
                }
            }
            return out;
        }

        namespace
        {
            int rear_touch_zone(const Point &point, int portrait_orientation = 0)
            {
                if (portrait_orientation != 0)
                {
                    const auto p = map_point_to_portrait(point, portrait_orientation);
                    if (p.y < 60 || p.y >= 900)
                        return 0;
                    if (p.x >= 16 && p.x < 240)
                        return -1;
                    if (p.x >= 304 && p.x < 528)
                        return 1;
                    return 0;
                }
                if (point.y < 54 || point.y >= 435)
                    return 0;
                if (point.x >= 96 && point.x < 336)
                    return -1;
                if (point.x >= 624 && point.x < 864)
                    return 1;
                return 0;
            }
        }

        void RearTouch::suppress_until(std::uint64_t until)
        {
            if (until > suppressed_until_)
                suppressed_until_ = until;
        }

        void RearTouch::cancel_until_release()
        {
            active_ = false;
            blocked_ = true;
            moved_ = false;
            zone_ = 0;
        }

        RearTouchAction RearTouch::sample(const std::vector<Point> &points, std::uint64_t now,
                                          bool suppressed, bool reversed, int portrait_orientation)
        {
            if (suppressed)
            {
                suppress_until(now + 250000);
                if (!points.empty())
                    cancel_until_release();
                else
                {
                    active_ = false;
                    moved_ = false;
                    zone_ = 0;
                }
                return RearTouchAction::None;
            }
            if (blocked_)
            {
                if (points.empty())
                    blocked_ = false;
                return RearTouchAction::None;
            }
            if (points.empty())
            {
                RearTouchAction action = RearTouchAction::None;
                if (active_ && !moved_ && zone_ != 0 && now >= started_at_ &&
                    now >= suppressed_until_ && now >= cooldown_until_)
                {
                    const auto duration = now - started_at_;
                    if (duration >= 40000 && duration <= 350000 && rear_touch_zone(last_, portrait_orientation) == zone_)
                    {
                        cooldown_until_ = now + 300000;
                        action = ((zone_ > 0) != reversed) ? RearTouchAction::Next : RearTouchAction::Previous;
                    }
                }
                active_ = false;
                moved_ = false;
                zone_ = 0;
                return action;
            }
            if (points.size() > 1)
            {
                cancel_until_release();
                return RearTouchAction::None;
            }
            const auto &point = points.front();
            if (!active_)
            {
                if (now < suppressed_until_ || now < cooldown_until_)
                {
                    blocked_ = true;
                    return RearTouchAction::None;
                }
                const int zone = rear_touch_zone(point, portrait_orientation);
                if (zone == 0)
                {
                    blocked_ = true;
                    return RearTouchAction::None;
                }
                start_ = last_ = point;
                started_at_ = now;
                active_ = true;
                moved_ = false;
                zone_ = zone;
                return RearTouchAction::None;
            }
            if (point.id != start_.id)
            {
                cancel_until_release();
                return RearTouchAction::None;
            }
            if (std::abs(point.x - start_.x) > 36 || std::abs(point.y - start_.y) > 36 ||
                rear_touch_zone(point, portrait_orientation) != zone_)
                moved_ = true;
            last_ = point;
            return RearTouchAction::None;
        }

        int display_coordinate(int raw, int minimum, int maximum, int extent)
        {
            if (maximum <= minimum || extent <= 0)
                return 0;
            const auto scaled = static_cast<std::int64_t>(raw - minimum) * extent / (maximum - minimum + 1);
            return static_cast<int>(std::max<std::int64_t>(0, std::min<std::int64_t>(extent - 1, scaled)));
        }
        int toolbar_hit(int x, int y, int buttons)
        {
            if (buttons <= 0)
                return -1;
            for (int i = 0; i < buttons; ++i)
                if (ui::toolbar_button(i, buttons).contains(x, y))
                    return i;
            return -1;
        }
        int list_row_hit(int x, int y, int left, int right, int top, int pitch, int row_height, int rows)
        {
            if (pitch <= 0 || x < left || x >= right || y < top)
                return -1;
            const auto row = (y - top) / pitch;
            return row < rows && (y - top) % pitch < row_height ? row : -1;
        }
    }
} // namespace reader::controls