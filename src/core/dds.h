// The texture format the PS4 stores avatars in: DDS, DXT5, no mipmaps.
#pragma once
#include "image.h"

namespace av {
std::vector<uint8_t> encodeDds(const Image& img);  // sides are padded to a multiple of 4
bool decodeDds(const std::vector<uint8_t>& file, Image& out);  // DXT1, DXT5, 32-bit
std::vector<uint8_t> encodePng(const Image& img);
}  // namespace av
