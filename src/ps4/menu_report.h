#pragma once
#include <string>
namespace av {
// Reads the PS4's menu program and writes what it calls its avatar pages to
// a text file. Changes nothing else. Returns a sentence for the person.
std::string writeMenuReport(const std::string& file);
}  // namespace av
