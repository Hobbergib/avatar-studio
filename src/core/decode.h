// Turns JPG, PNG, WebP, BMP and GIF files into Images.
#pragma once
#include <string>
#include "image.h"

namespace av {

enum class DecodeError { None, CannotRead, NotAnImage, Damaged, TooLarge, OutOfMemory };

// Decodes to at most maxSide pixels on the longer side, upright.
// Large JPEG and WebP files are reduced while decoding, so they stay quick.
DecodeError decodeMemory(const uint8_t* data, size_t size, int maxSide, Image& out);
DecodeError decodeFile(const std::string& path, int maxSide, Image& out);
// A sentence for the person using the app.
const char* describe(DecodeError e);

bool readFile(const std::string& path, std::vector<uint8_t>& out, size_t maxBytes, bool* tooLarge = nullptr);

}  // namespace av
