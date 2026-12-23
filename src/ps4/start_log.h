// What the app is doing while it opens, in case it stops on someone's console.
// Each step goes on the TV, to the system log and to a text file on every USB
// drive, so a phone photo or the drive is enough to see where it stopped.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include "../core/files.h"

namespace av {
class Video;

void startLog(const Places& places);  // where the drives and the inbox are
void showStartLogOn(Video* tv);
void startLogDone();  // the app's own screens take over; a crash still shows
void reached(const std::string& step);
void popUp(const std::string& message);  // a notification: needs no display and no files

// From here on a crash is written to the log and stays on the TV, instead of
// the console closing the app with only an error code.
void watchForCrashes();

// The parts of a crash report. info and context are what the console hands a
// signal handler; the program's own code lies from begin to end. Both return
// the length written.
size_t describeCrash(char* out, size_t room, int signal, const void* info, const void* context, uintptr_t begin, uintptr_t end);
size_t describeCallers(char* out, size_t room, const void* context, uintptr_t begin, uintptr_t end);
}  // namespace av
