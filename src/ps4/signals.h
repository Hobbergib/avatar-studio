// Signal handling as the PS4 (FreeBSD) lays it out. The structure and numbers
// in the toolchain's signal.h are Linux's.
#pragma once
#include <cstdint>

namespace av {
struct BsdSigaction { void* handler; int flags; uint32_t mask[4]; };
extern "C" int bsdSigaction(int, const BsdSigaction*, BsdSigaction*) __asm__("sigaction");
constexpr int kSigsys = 12;                              // an unknown system call
constexpr int kSaSiginfo = 0x40, kSaNodefer = 0x10;
}  // namespace av
