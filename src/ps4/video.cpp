#include "video.h"

#include <emmintrin.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>

namespace av {

constexpr size_t kAlign = 2 << 20;
constexpr size_t kFrame = (size_t(kScreenW) * kScreenH * 4 + kAlign - 1) & ~(kAlign - 1);

bool Video::open() {
    handle_ = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, nullptr);
    if (handle_ < 0) return false;
    OrbisKernelEqueue q;
    if (sceKernelCreateEqueue(&q, "avatar studio") < 0) return false;
    events_ = q;
    sceVideoOutAddFlipEvent(q, handle_, nullptr);

    off_t physical = 0;
    void* at = nullptr;
    if (sceKernelAllocateDirectMemory(0, off_t(sceKernelGetDirectMemorySize()), kFrame * 2, kAlign, 3 /* write-combined */, &physical) != 0) return false;
    if (sceKernelMapDirectMemory(&at, kFrame * 2, 0x33 /* CPU and GPU, read and write */, 0, physical, kAlign) != 0) return false;
    for (int i = 0; i < 2; i++) {
        buffers_[i] = reinterpret_cast<Pixel*>(static_cast<char*>(at) + kFrame * size_t(i));
        stale_[i].assign(size_t(Renderer::kCols * Renderer::kRows), true);
    }
    OrbisVideoOutBufferAttribute attr = {};
    sceVideoOutSetBufferAttribute(&attr, 0x80000000 /* 8-bit sRGB */, 1 /* linear */, 0 /* 16:9 */, kScreenW, kScreenH, kScreenW);
    void* list[2] = {buffers_[0], buffers_[1]};
    if (sceVideoOutRegisterBuffers(handle_, 0, list, 2, &attr) != 0) return false;
    sceVideoOutSetFlipRate(handle_, 0);  // every refresh
    return true;
}

void Video::waitForTurn() {
    if (!frame_) return;
    for (;;) {
        OrbisVideoOutFlipStatus s;
        sceVideoOutGetFlipStatus(handle_, &s);
        if (s.flipArg >= frame_) return;
        OrbisKernelEvent e;
        int n = 0;
        OrbisKernelUseconds limit = 100000;  // look again now and then, in case an event was missed
        sceKernelWaitEqueue(events_, &e, 1, &n, &limit);
    }
}

void Video::show(const Pixel* canvas, const std::vector<int>& changed, Pool& pool) {
    for (int t : changed) stale_[0][size_t(t)] = stale_[1][size_t(t)] = true;
    waitForTurn();
    work_.clear();
    for (size_t t = 0; t < stale_[next_].size(); t++)
        if (stale_[next_][t]) { work_.push_back(int(t)); stale_[next_][t] = false; }
    Pixel* out = buffers_[next_];
    pool.run(int(work_.size()), [&](int i) {
        // Tiles are 512 bytes wide, so every row starts on a 16-byte boundary.
        const Rect r = Renderer::tileRect(work_[size_t(i)]);
        for (int y = r.y; y < r.bottom(); y++) {
            const size_t at = size_t(y) * kScreenW + size_t(r.x);
            for (int x = 0; x < r.w; x += 4)
                _mm_stream_si128(reinterpret_cast<__m128i*>(out + at + x), _mm_loadu_si128(reinterpret_cast<const __m128i*>(canvas + at + x)));
        }
        _mm_sfence();
    });
    frame_++;
    sceVideoOutSubmitFlip(handle_, next_, ORBIS_VIDEO_OUT_FLIP_VSYNC, frame_);
    next_ ^= 1;
}

}  // namespace av
