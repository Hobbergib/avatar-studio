// How things move on screen. Nothing ever blinks: what leaves fades out
// while what arrives fades in, starting from wherever both happen to be.
#pragma once
#include <functional>
#include <string>
#include <vector>
#include "draw.h"

namespace av {

// Moves towards a target without overshoot.
struct Glide {
    float at = 0, to = 0, speed = 0;
    void jump(float v) { at = to = v; speed = 0; }
    void step(float dt, float stiffness = 420);
    bool resting() const { return at == to; }
    int px() const { return int(at < 0 ? at - 0.5f : at + 0.5f); }
};

// One value per row or tab, easing to 1 where the focus is and to 0 elsewhere.
class Heat {
public:
    void step(int focus, float dt);
    float of(int i) const { return i >= 0 && size_t(i) < v_.size() ? v_[size_t(i)] : 0; }
private:
    std::vector<float> v_;
};
Pixel blend(Pixel from, Pixel to, float t);
inline Pixel faint(Pixel c, float opacity) { return (c & 0xFFFFFF) | Pixel(float(c >> 24) * opacity + 0.5f) << 24; }

// A place on the screen whose contents change now and then.
class Stage {
public:
    // The contents are about to be replaced. The new ones arrive from (dx, dy)
    // and the old ones leave the opposite way. With `cover`, the old ones stay
    // put until the new ones hide them, for panels with a solid background.
    void change(double now, int dx = 0, int dy = 0, float seconds = 0.2f, bool cover = false);
    // The same, but only when `key` isn't what was named the last time and
    // the old contents are still to be seen.
    void show(double now, const std::string& key, float seconds = 0.18f, bool cover = false);
    void draw(Frame& f, double now, const std::function<void()>& content);
    void hold(Frame& f, double now);  // the new contents aren't ready: keep showing the old
    void forget() { ghosts_.clear(); last_ = {}; start_ = -9; }
private:
    struct Ghost { Frame::Strip strip; int dx, dy; double start; float seconds; bool cover; };
    void drawGhosts(Frame& f, double now);
    std::vector<Ghost> ghosts_;
    Frame::Strip last_;
    std::string key_;
    int dx_ = 0, dy_ = 0;
    double start_ = -9, seen_ = -9;
    float seconds_ = 0.2f;
};

// A line of text that cross-fades when it says something else. Counting
// numbers just count.
class Words {
public:
    int draw(Frame& f, double now, Face face, int size, int x, int y, const std::string& s, Pixel color);
private:
    Stage stage_;
    std::string shown_;
};

struct Hint { uint32_t button; std::string label; };

// The row of button hints. Whatever stays the same stands still.
class HintBar {
public:
    // Lays the hints out from x to the right, or, with `right`, ending at x.
    void draw(Frame& f, double now, int x, int y, const std::vector<Hint>& want, bool right = false);
    void clear() { items_.clear(); last_ = -9; }
private:
    struct Item { uint32_t button; float x, to, alpha; bool wanted; Words words; std::string label; };
    std::vector<Item> items_;
    double last_ = -9;
};

}  // namespace av
