// The TV: two screen-sized buffers that take turns being shown.
#pragma once
#include <atomic>
#include <string>
#include <vector>
#include "../ui/draw.h"

namespace av {

class Video {
public:
    // On failure, problem says which call it was and what the console answered.
    // say, if given, hears about each step before the next one starts.
    bool open(std::string* problem = nullptr, void (*say)(const std::string& step) = nullptr);
    // Brings the hidden buffer up to date with the canvas, then shows it at
    // the next refresh. Waits while the previous frame hasn't been shown.
    void show(const Pixel* canvas, const std::vector<int>& changed, Pool& pool);

    // Plain text on a dark background. Uses no fonts, threads or new memory,
    // so it works before the app is up and after a crash.
    void showText(const char* text);  // as the next frame
    void drawOver(const char* text);  // at once on both buffers, and nothing replaces it
private:
    bool shown();  // whether the last frame has reached the TV
    void waitForTurn();
    void flip();
    int handle_ = -1, next_ = 0;
    int64_t frame_ = 0;
    uint64_t events_ = 0;
    Pixel* buffers_[2] = {};
    std::vector<bool> stale_[2];
    std::vector<int> work_;
    std::atomic<bool> frozen_{false};
};

}  // namespace av
