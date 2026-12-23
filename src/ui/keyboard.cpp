#include "keyboard.h"

#include <algorithm>
#include <cmath>
#include "app.h"
#include "layout.h"

namespace av {

static const char* const kRows[4] = {"1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm-&."};
enum { kSpace, kErase, kGo };  // the wide keys of the last row

void Keyboard::open(const std::string& text) {
    text_ = text;
    row_ = 1; col_ = 0; from_ = 0;
    blink_ = 0;
    aim(true);
}

std::string Keyboard::trimmed() const {
    const size_t a = text_.find_first_not_of(' '), b = text_.find_last_not_of(' ');
    return a == std::string::npos ? "" : text_.substr(a, b - a + 1);
}

Rect Keyboard::keyRect(int row, int col) const {
    const int pitch = kKeyW + kKeyGap, y = 84 + 26 + row * (kKeyH + kKeyGap);
    if (row < 4) return {col * pitch, y, kKeyW, kKeyH};
    static const int from[] = {0, 5, 7}, wide[] = {5, 2, 3};
    return {from[col] * pitch, y, wide[col] * pitch - kKeyGap, kKeyH};
}

void Keyboard::aim(bool jump) {
    const Rect r = keyRect(row_, col_);
    x_.to = float(r.x); y_.to = float(r.y); w_.to = float(r.w);
    if (jump) { x_.jump(x_.to); y_.jump(y_.to); w_.jump(w_.to); }
}

void Keyboard::step(float dt) {
    x_.step(dt, 900); y_.step(dt, 900); w_.step(dt, 900);
    blink_ = std::fmod(blink_ + dt, 1.0f);
}

void Keyboard::type(char c) {
    if (text_.size() < 60 && !(c == ' ' && (text_.empty() || text_.back() == ' '))) text_ += c;
    blink_ = 0;
}
void Keyboard::erase() {
    if (!text_.empty()) text_.pop_back();
    blink_ = 0;
}

Keyboard::Result Keyboard::input(uint32_t press) {
    if (press & kCircle) return Result::Cancelled;
    if (press & (kOptions | kR2)) return Result::Done;
    const int count = row_ == 4 ? 3 : 10;
    if (press & kLeft) col_ = (col_ + count - 1) % count;
    if (press & kRight) col_ = (col_ + 1) % count;
    if (press & (kLeft | kRight)) from_ = row_ == 4 ? (col_ == kSpace ? 2 : col_ == kErase ? 5 : 8) : col_;
    if (press & (kUp | kDown)) {
        row_ = (row_ + (press & kUp ? 4 : 1)) % 5;
        col_ = row_ < 4 ? from_ : from_ < 5 ? kSpace : from_ < 7 ? kErase : kGo;
    }
    aim(false);
    if (press & kSquare) erase();
    if (press & kTriangle) type(' ');
    if (press & kCross) {
        if (row_ < 4) type(kRows[row_][col_]);
        else if (col_ == kSpace) type(' ');
        else if (col_ == kErase) erase();
        else return Result::Done;
    }
    return Result::Typing;
}

void Keyboard::draw(Frame& f, int x, int y) {
    // What has been typed; the end stays in sight.
    f.fill({x, y, kWidth, 84}, kWell, 14);
    f.pushClip({x + 24, y, kWidth - 48, 84});
    const int w = f.fonts.width(Face::Text, 38, text_), room = kWidth - 64, shift = std::max(0, w - room);
    if (text_.empty()) f.text(Face::Text, 38, x + 40, y + 56, "Search", (kMuted & 0xFFFFFF) | 0x90000000u);
    else f.text(Face::Text, 38, x + 28 - shift, y + 56, text_, kPaper);
    f.popClip();
    f.setOpacity(0.65f + 0.35f * std::cos(blink_ * 6.2831853f));
    f.fill({x + 30 + w - shift, y + 20, 3, 44}, kTungsten);
    f.setOpacity(1);

    for (int r = 0; r < 5; r++)
        for (int c = 0; c < (r == 4 ? 3 : 10); c++) {
            const Rect k = keyRect(r, c);
            f.fill({x + k.x, y + k.y, k.w, k.h}, r == 4 && c == kGo ? 0xFF3F6A66 : 0xFF2F4C53, 12);
            if (r < 4) {
                const std::string s(1, kRows[r][c]);
                f.text(Face::Text, 36, x + k.x + (k.w - f.fonts.width(Face::Text, 36, s)) / 2, y + k.y + 51, s, kPaper);
                continue;
            }
            // These have a button of their own as well.
            static const struct { uint32_t button; const char* label; } wide[] = {{kTriangle, "Space"}, {kSquare, "Delete"}, {kOptions, "Search"}};
            const int bw = buttonWidth(f, wide[c].button), left = x + k.x + (k.w - bw - 14 - f.fonts.width(Face::Text, 28, wide[c].label)) / 2;
            drawButton(f, wide[c].button, left + bw / 2, y + k.y + kKeyH / 2, kMuted);
            f.text(Face::Text, 28, left + bw + 14, y + k.y + 48, wide[c].label, kPaper);
        }
    f.stroke({x + x_.px() - 5, y + y_.px() - 5, w_.px() + 10, kKeyH + 10}, kTungsten, 16, 4);
}

}  // namespace av
