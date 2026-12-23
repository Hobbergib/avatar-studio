#pragma once

#include <functional>
#include <string>

namespace av {
// PS4 apps run in a sandbox that hides the profile folders. Asks GoldHEN to
// lift it for this app. Returns whether the profile folders can be reached.
// Afterwards the app's own /app0 folder is out of reach, so everything the
// app needs is inside its program file.
//
// log, if given, is called with each step, so a console that stops here says
// where. It runs only on the real PS4, so this is the one way to see inside it.
bool leaveSandbox(const std::function<void(const std::string&)>& log = {});
}  // namespace av
