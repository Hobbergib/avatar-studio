// What the app is doing while it opens, in case it stops on someone's console.
// Each step gets a number and goes out as a notification, on the TV, to the
// system log and to a text file on every USB drive. Notifications come first:
// they need no display and no files, and stay up when the app is gone.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include "../core/files.h"

namespace av {
class Video;

void reached(const std::string& step);
// From here on the log is also saved on the drives and in the inbox. Returns
// in how many places that worked.
int saveStartLogIn(const Places& places);
void showStartLogOn(Video* tv);
void startLogDone();  // the app's own screens take over; a crash still shows

// From here on a crash is written to the log and stays on the TV, instead of
// the console closing the app with only an error code.
void watchForCrashes();

// The parts of a crash report. info and context are what the console hands a
// signal handler; the program's own code lies from begin to end. Both return
// the length written.
size_t describeCrash(char* out, size_t room, int signal, const void* info, const void* context, uintptr_t begin, uintptr_t end);
size_t describeCallers(char* out, size_t room, const void* context, uintptr_t begin, uintptr_t end);
}  // namespace av
