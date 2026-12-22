// Finds the names a .NET program uses for a feature. The PS4's own menus are
// .NET, and the menu report lists what they call their avatar pages.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace av {

// Searches a memory image for .NET code and text that mentions any of the
// (lower-case) words, and appends readable lines to out. Reads only.
void listMenuNames(const uint8_t* data, size_t size, const std::vector<std::string>& words, std::string& out);

}  // namespace av
