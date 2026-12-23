// Tells the subject of a picture from its background, and removes the latter.
#pragma once
#include <functional>
#include "image.h"
#include "pool.h"

namespace av {

enum class CutError { None, Stopped, NothingFound, BadModel };

// `picture` has premultiplied alpha and may already be see-through in places.
// The result has straight alpha and the same size. `progress` gets 0..1 and
// returns false to stop.
CutError removeBackground(const uint8_t* model, size_t modelSize, const Image& picture, Pool& pool,
                          const std::function<bool(float)>& progress, Image& out);

// The network alone: how likely each point of a 320 x 320 copy belongs to the
// subject, 0..1. `rgb` is 320 x 320 x 3, normalised (for tests).
constexpr int kNetSide = 320;
bool runNetwork(const uint8_t* model, size_t modelSize, const std::vector<float>& rgb, Pool& pool,
                const std::function<bool(float)>& progress, std::vector<float>& mask);

}  // namespace av
