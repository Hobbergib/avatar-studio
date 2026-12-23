// An on-screen keyboard for the controller.
#pragma once
#include <string>
#include "motion.h"

namespace av {

class Keyboard {
public:
    enum class Result { Typing, Done, Cancelled };
    void open(const std::string& text);
    Result input(uint32_t press);
    void step(float dt);
    void draw(Frame& f, int x, int y, const char* hint);  // kWidth wide, kHeight high
    const std::string& text() const { return text_; }
    std::string trimmed() const;

    static constexpr int kKeyW = 88, kKeyH = 76, kKeyGap = 10;
    static constexpr int kWidth = 10 * (kKeyW + kKeyGap) - kKeyGap;
    static constexpr int kHeight = 84 + 26 + 5 * (kKeyH + kKeyGap) - kKeyGap;

private:
    Rect keyRect(int row, int col) const;
    void aim(bool jump);
    void type(char c);
    void erase();
    std::string text_;
    int row_ = 1, col_ = 0, from_ = 0;  // from_: the column to return to from the wide keys
    Glide x_, y_, w_;
    float blink_ = 0;
};

}  // namespace av
