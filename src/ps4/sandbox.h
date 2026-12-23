#pragma once

namespace av {
// PS4 apps run in a sandbox that hides the profile folders. Asks GoldHEN to
// lift it for this app. Returns whether the profile folders can be reached.
// Afterwards the app's own /app0 folder is out of reach, so everything the
// app needs is inside its program file.
bool leaveSandbox();
}  // namespace av
