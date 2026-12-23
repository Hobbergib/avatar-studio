#include "sandbox.h"

#include <cstdint>
#include <cstring>
#include <dirent.h>

#include "libjbc.h"
#include "signals.h"

namespace av {
namespace {

bool outside() {
    DIR* d = opendir("/system_data/priv/cache/profile");
    if (d) closedir(d);
    return d != nullptr;
}

// Without GoldHEN its system calls don't exist, and the PS4 answers unknown
// calls with SIGSYS, which would close the app. Ignoring the signal turns
// that into an ordinary error.
void* const kIgnore = reinterpret_cast<void*>(1);

// GoldHEN's own interface (GoldHEN Plugins SDK).
int64_t goldhen(uint64_t cmd, void* data) {
    int64_t result = 500;
    uint8_t failed = 0;
    __asm__ volatile("syscall; setc %1" : "+a"(result), "=r"(failed) : "D"(cmd), "S"(data) : "rcx", "r11", "rdx", "r8", "r9", "r10", "memory", "cc");
    return failed ? -1 : result;
}
constexpr uint64_t kVersion = 0, kJailbreak = 2;
struct Before {  // what the app was, filled in by GoldHEN
    uint32_t uid, ruid, rgid, groups;
    uint64_t paid, caps[2];
    void *prison, *cdir, *jdir, *rdir;
};

}  // namespace

bool leaveSandbox() {
    if (outside()) return true;
    BsdSigaction ignore = {kIgnore, 0, {}}, old = {};
    const bool changed = bsdSigaction(kSigsys, &ignore, &old) == 0;
    if (goldhen(kVersion, nullptr) > 0) {
        static Before before;
        goldhen(kJailbreak, &before);
    }
    if (!outside() && (jbc_krw_get_td() >> 47) == 0x1FFFF) {  // a kernel address: other loaders allow this
        jbc_cred c;
        memset(&c, 0, sizeof c);
        if (jbc_get_cred(&c) == 0 && jbc_jailbreak_cred(&c) == 0) jbc_set_cred(&c);
    }
    if (changed) bsdSigaction(kSigsys, &old, nullptr);
    return outside();
}

}  // namespace av
