#include "motion.h"

#include <algorithm>
#include <cmath>
#include "layout.h"

namespace av {

void Glide::step(float dt, float k) {
    // Critically damped spring, in small steps so a slow frame can't upset it.
    for (int i = 0; i < 4; i++) {
        float h = dt / 4;
        speed += (-k * (at - to) - 2 * std::sqrt(k) * speed) * h;
        at += speed * h;
    }
    if (std::fabs(at - to) < 0.4f && std::fabs(speed) < 8) { at = to; speed = 0; }
}

void Heat::step(int focus, float dt) {
    if (focus >= int(v_.size())) v_.resize(size_t(focus) + 1, 0);
    for (int i = 0; i < int(v_.size()); i++) {
        float& v = v_[size_t(i)];
        v = i == focus ? std::min(1.0f, v + dt / 0.12f) : std::max(0.0f, v - dt / 0.16f);
    }
}

Pixel blend(Pixel a, Pixel b, float t) {
    const int k = std::clamp(int(t * 256 + 0.5f), 0, 256);
    Pixel out = 0;
    for (int s = 0; s < 32; s += 8) out |= Pixel(int((a >> s) & 255) + ((int((b >> s) & 255) - int((a >> s) & 255)) * k + 128) / 256) << s;
    return out;
}

static float part(double now, double start, float seconds) { return std::clamp(float(now - start) / seconds, 0.0f, 1.0f); }
static float eased(float t) { return 1 - (1 - t) * (1 - t) * (1 - t); }
static float faded(float t) { return t * t * (3 - 2 * t); }

void Stage::change(double now, int dx, int dy, float seconds, bool cover) {
    if (!last_.cmds.empty()) ghosts_.push_back({std::move(last_), dx, dy, now, seconds, cover});
    if (ghosts_.size() > 6) ghosts_.erase(ghosts_.begin());
    last_ = {};
    dx_ = dx;
    dy_ = dy;
    start_ = now;
    seconds_ = seconds;
}

void Stage::show(double now, const std::string& key, float seconds, bool cover) {
    if (key == key_) return;
    if (now - seen_ < 0.1) change(now, 0, 0, seconds, cover);
    key_ = key;
}

void Stage::drawGhosts(Frame& f, double now) {
    ghosts_.erase(std::remove_if(ghosts_.begin(), ghosts_.end(), [&](const Ghost& g) { return now - g.start >= g.seconds; }), ghosts_.end());
    for (const Ghost& g : ghosts_) {
        const float t = part(now, g.start, g.seconds), e = eased(t);
        f.replay(g.strip, -int(std::lround(float(g.dx) * e)), -int(std::lround(float(g.dy) * e)), g.cover ? 1 : 1 - faded(t));
    }
}

void Stage::draw(Frame& f, double now, const std::function<void()>& content) {
    drawGhosts(f, now);
    const float t = part(now, start_, seconds_), away = 1 - eased(t);
    const size_t from = f.mark();
    f.push(int(std::lround(float(dx_) * away)), int(std::lround(float(dy_) * away)), faded(t));
    content();
    f.pop();
    last_ = f.since(from);
    seen_ = now;
}

void Stage::hold(Frame& f, double now) {
    drawGhosts(f, now);
    f.replay(last_, 0, 0, 1);
    seen_ = now;
}

int Words::draw(Frame& f, double now, Face face, int size, int x, int y, const std::string& s, Pixel c) {
    if (s != shown_) {
        const auto wording = [](std::string t) {
            t.erase(std::remove_if(t.begin(), t.end(), [](char ch) { return ch >= '0' && ch <= '9'; }), t.end());
            return t;
        };
        if (wording(s) != wording(shown_)) stage_.change(now, 0, 0, 0.14f);
        shown_ = s;
    }
    int w = 0;
    stage_.draw(f, now, [&] { w = f.text(face, size, x, y, s, c); });
    return w;
}

void HintBar::draw(Frame& f, double now, int x, int y, const std::vector<Hint>& want, bool right) {
    const float dt = std::clamp(float(now - last_), 0.0f, 0.05f);
    const bool fresh = now - last_ > 1;
    last_ = now;
    const auto width = [&](const Hint& h) { return buttonWidth(f, h.button) + 14 + f.fonts.width(Face::Text, 28, h.label); };
    constexpr int kApart = 44;
    if (right) {
        for (const Hint& h : want) x -= width(h) + kApart;
        x += kApart;
    }
    for (Item& i : items_) i.wanted = false;
    for (const Hint& h : want) {
        auto it = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.button == h.button && !i.wanted; });
        if (it == items_.end()) {
            items_.push_back({h.button, float(x), float(x), fresh ? 1.0f : 0.0f, true, Words(), h.label});
        } else {
            if (it->alpha <= 0) it->x = float(x);
            it->to = float(x);
            it->label = h.label;
            it->wanted = true;
        }
        x += width(h) + kApart;
    }
    const float pull = 1 - std::exp(-dt * 20);
    for (Item& i : items_) {
        i.alpha = i.wanted ? std::min(1.0f, i.alpha + dt / 0.16f) : std::max(0.0f, i.alpha - dt / 0.16f);
        i.x += (i.to - i.x) * pull;
        if (std::fabs(i.to - i.x) < 0.5f) i.x = i.to;
        const int at = int(std::lround(i.x)), w = buttonWidth(f, i.button);
        f.push(0, 0, faded(i.alpha));
        drawButton(f, i.button, at + w / 2, y, kPaper);
        i.words.draw(f, now, Face::Text, 28, at + w + 14, y + 10, i.label, kPaper);
        f.pop();
    }
    items_.erase(std::remove_if(items_.begin(), items_.end(), [](const Item& i) { return !i.wanted && i.alpha <= 0; }), items_.end());
}

}  // namespace av
