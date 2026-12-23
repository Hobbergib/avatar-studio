// The painted backgrounds built into the app (tools/make_scenes.py).
#pragma once
#include "../core/edit.h"

namespace av {

constexpr int kSceneCount = 24, kLandscapes = 12;  // then the patterns
const char* backdropName(int i);  // colours first, then the scenes
bool decodeScene(int i, Image& out);
constexpr int kSceneThumb = 128;
std::vector<ImagePtr> decodeSceneThumbs();

}  // namespace av
