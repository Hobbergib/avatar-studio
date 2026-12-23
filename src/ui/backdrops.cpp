#include "backdrops.h"

#include <cstring>
#include "../core/decode.h"

extern "C" const unsigned char scenes_pack[], scenes_pack_end[];

namespace av {

// In the order of tools/make_scenes.py.
static const char* const kNames[kSceneCount] = {
    "Mountains at dawn", "Misty forest", "Sunset at sea", "Dunes", "Starry night", "Northern lights",
    "Snowy peaks", "City at night", "Green hills", "Beach", "Space", "Cherry blossom",
    "Dots", "Stripes", "Waves", "Crystal", "Confetti", "Sunburst",
    "Contours", "Lights", "Marble", "Comic dots", "Honeycomb", "Buttons",
};

const char* backdropName(int i) {
    if (i < kBackdropCount) return kBackdrops[i < 0 ? 0 : i].name;
    return i - kBackdropCount < kSceneCount ? kNames[i - kBackdropCount] : "";
}

static bool unpack(int i, int side, Image& out) {
    uint32_t v[2];
    memcpy(v, scenes_pack + 4 + size_t(i) * 8, sizeof v);
    if (size_t(v[0]) + v[1] > size_t(scenes_pack_end - scenes_pack)) return false;
    return decodeMemory(scenes_pack + v[0], v[1], side, out) == DecodeError::None;
}

bool decodeScene(int i, Image& out) { return i >= 0 && i < kSceneCount && unpack(i, 2048, out); }

std::vector<ImagePtr> decodeSceneThumbs() {
    std::vector<ImagePtr> out;
    Image sheet;
    if (!unpack(kSceneCount, 2048, sheet) || sheet.w < 6 * kSceneThumb || sheet.h < kSceneCount / 6 * kSceneThumb) return out;
    for (int i = 0; i < kSceneCount; i++) {
        auto t = std::make_shared<Image>(kSceneThumb, kSceneThumb);
        for (int y = 0; y < kSceneThumb; y++)
            memcpy(t->row(y), sheet.row(i / 6 * kSceneThumb + y) + i % 6 * kSceneThumb, kSceneThumb * sizeof(Pixel));
        out.push_back(t);
    }
    return out;
}

}  // namespace av
