#include "sandbox.h"

#include <cstdint>
#include <cstring>
#include <dirent.h>

#include "libjbc.h"

namespace av {
namespace {

bool outside() {
    DIR* d = opendir("/system_data/priv/cache/profile");
    if (d) closedir(d);
    return d != nullptr;
}

// Without GoldHEN its system calls don't exist, and the PS4 answers unknown
// calls with SIGSYS, which would close the app. Ignoring the signal turns
// that into an ordinary error. The constants are the PS4's (FreeBSD's); the
// ones in the toolchain's signal.h are Linux's.
struct BsdSigaction { void* handler; int flags; uint32_t mask[4]; };
extern "C" int bsdSigaction(int, const BsdSigaction*, BsdSigaction*) __asm__("sigaction");
constexpr int kSigsys = 12;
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

bool leaveSandbox(const std::function<void(const std::string&)>& log) {
    auto say = [&](const std::string& m) { if (log) log(m); };
    if (outside()) { say("already outside the sandbox"); return true; }
    say("inside the sandbox, asking for access");

    BsdSigaction ignore = {kIgnore, 0, {}}, old = {};
    const bool changed = bsdSigaction(kSigsys, &ignore, &old) == 0;
    say(changed ? "SIGSYS set aside" : "could not set SIGSYS aside");

    const int64_t version = goldhen(kVersion, nullptr);
    say("GoldHEN version call returned " + std::to_string(version));
    if (version > 0) {
        static Before before;
        const int64_t r = goldhen(kJailbreak, &before);
        say("GoldHEN jailbreak returned " + std::to_string(r));
    }
    say(outside() ? "GoldHEN gave access" : "no access yet, trying the kernel route");

    if (!outside()) {
        const uintptr_t td = jbc_krw_get_td();
        say("kernel thread pointer " + (((td >> 47) == 0x1FFFF) ? std::string("looks right") : std::string("is not usable")));
        if ((td >> 47) == 0x1FFFF) {
            jbc_cred c;
            memset(&c, 0, sizeof c);
            const int got = jbc_get_cred(&c);
            say("read credentials returned " + std::to_string(got));
            if (got == 0 && jbc_jailbreak_cred(&c) == 0) {
                const int set = jbc_set_cred(&c);
                say("set credentials returned " + std::to_string(set));
            }
        }
    }

    if (changed) bsdSigaction(kSigsys, &old, nullptr);
    const bool ok = outside();
    say(ok ? "access granted" : "no access");
    return ok;
}

}  // namespace av
