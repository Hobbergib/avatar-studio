// The TV: two screen-sized buffers that take turns being shown.
#pragma once
#include <vector>
#include "../ui/draw.h"

namespace av {

class Video {
public:
    bool open();
    // Brings the hidden buffer up to date with the canvas, then shows it at
    // the next refresh. Waits while the previous frame hasn't been shown.
    void show(const Pixel* canvas, const std::vector<int>& changed, Pool& pool);
private:
    void waitForTurn();
    int handle_ = -1, next_ = 0;
    int64_t frame_ = 0;
    uint64_t events_ = 0;
    Pixel* buffers_[2] = {};
    std::vector<bool> stale_[2];
    std::vector<int> work_;
};

}  // namespace av
