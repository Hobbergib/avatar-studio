#include "network.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include <orbis/libkernel.h>

extern "C" {
int sysctl(const int* name, unsigned words, void* old, size_t* oldSize, const void* set, size_t setSize);
extern const uint8_t web_roots[], web_roots_end[];  // assets.S
}

namespace av {
namespace {

// Missing from the toolchain's headers.
constexpr int kSocketLevel = 0xFFFF, kConnectTime = 0x1109, kTcp = 6, kNoDelay = 1;
constexpr int kDontWait = 0x80;
constexpr int32_t kNothingYet = int32_t(0x80410123), kResolverFirst = int32_t(0x804101DC), kResolverLast = int32_t(0x804101EC);
struct Address {
    uint8_t size, family;
    uint16_t port;
    uint32_t host;
    uint16_t virtualPort;
    char zero[6];
};
static_assert(sizeof(Address) == sizeof(OrbisNetSockaddr), "the console's address");

std::string code(int32_t rc) {
    char s[32];
    snprintf(s, sizeof s, " (0x%08X)", unsigned(rc));
    return s;
}

// Waits up to a tenth of a second for bytes to go through.
template <class Call> int moment(Call call) {
    for (int i = 0; i < 25; i++) {
        const int32_t n = call();
        if (n != kNothingYet) return n > 0 ? n : -1;
        sceKernelUsleep(4000);
    }
    return 0;
}

Mutex g_mutex;
Web* g_web = nullptr;

}  // namespace

std::string consoleAddress() {
    OrbisNetCtlInfo info;
    memset(&info, 0, sizeof info);
    if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info) != 0) return "";
    return std::string(info.ip_address, strnlen(info.ip_address, sizeof info.ip_address));
}

int ConsoleSockets::open(const std::string& host, int port, const std::atomic<bool>* stop, std::string& problem) {
    if (consoleAddress().empty()) { problem = "This PS4 isn't connected to the internet."; return -1; }
    int32_t pool;
    {
        Lock l(mutex_);
        if (pool_ < 0) pool_ = sceNetPoolCreate("avatar", 65536, 0);
        pool = pool_;
    }
    OrbisNetInAddr found{};
    const OrbisNetId resolver = sceNetResolverCreate("avatar", pool, 0);
    int32_t rc = resolver;
    if (resolver >= 0) {
        rc = sceNetResolverStartNtoa(resolver, host.c_str(), &found, 0, 0, 0);
        sceNetResolverDestroy(resolver);
    }
    // Some people block Sony's servers by giving this PS4 a DNS server that
    // answers for them with nothing, or with an address of the PS4 itself.
    const bool blocked = rc >= 0 && (found.s_addr == 0 || (found.s_addr & 255) == 127);
    if (blocked || (rc >= kResolverFirst && rc <= kResolverLast)) {
        problem = host + " can't be found. This PS4's DNS settings may be blocking it.";
        return -1;
    }
    if (rc < 0) { problem = "Looking up " + host + " didn't work" + code(rc) + "."; return -1; }
    if (stop && *stop) { problem = "Stopped."; return -1; }

    const OrbisNetId s = sceNetSocket("avatar", ORBIS_NET_AF_INET, ORBIS_NET_SOCK_STREAM, 0);
    if (s < 0) { problem = "This PS4 can't open a connection" + code(s) + "."; return -1; }
    const int patience = 8000000 /* microseconds */, on = 1;
    sceNetSetsockopt(s, kSocketLevel, kConnectTime, &patience, sizeof patience);
    sceNetSetsockopt(s, kTcp, kNoDelay, &on, sizeof on);
    const Address to = {sizeof to, ORBIS_NET_AF_INET, uint16_t(port >> 8 | port << 8), found.s_addr, 0, {}};
    rc = sceNetConnect(s, reinterpret_cast<const OrbisNetSockaddr*>(&to), sizeof to);
    if (rc >= 0) return s;
    sceNetSocketClose(s);
    problem = host + " can't be reached" + code(rc) + ".";
    return -1;
}

int ConsoleSockets::send(int s, const uint8_t* p, size_t n) {
    return moment([&] { return sceNetSend(s, p, n, kDontWait); });
}
int ConsoleSockets::receive(int s, uint8_t* p, size_t n) {
    return moment([&] { return sceNetRecv(s, p, n, kDontWait); });
}
void ConsoleSockets::close(int s) { sceNetSocketClose(s); }

bool ConsoleSockets::random(uint8_t* p, size_t n) {
    // The system's own numbers, asked for in two ways in case one is missing.
    // All zeros means that nothing came, whatever the call says.
    static const int kArandom[2] = {1, 37};  // kern.arandom
    const auto any = [](const std::vector<uint8_t>& v) { return std::any_of(v.begin(), v.end(), [](uint8_t b) { return b != 0; }); };
    std::vector<uint8_t> first(n), second(n);
    size_t got = n;
    const bool one = sysctl(kArandom, 2, first.data(), &got, nullptr, 0) == 0 && got == n && any(first);
    const int32_t f = sceKernelOpen("/dev/urandom", 0, 0);
    const bool two = f >= 0 && sceKernelRead(f, second.data(), n) == n && any(second);
    if (f >= 0) sceKernelClose(f);
    for (size_t i = 0; i < n; i++) p[i] = first[i] ^ second[i];
    return one || two;
}

int64_t ConsoleSockets::clock() {
    OrbisKernelTimespec t{};
    reinterpret_cast<int32_t (*)(int32_t, OrbisKernelTimespec*)>(sceKernelClockGettime)(0 /* time of day */, &t);
    return t.tv_sec;
}
double ConsoleSockets::millis() { return double(sceKernelGetProcessTime()) / 1000; }

Reply fetchOnline(const Request& q) {
    {
        Lock l(g_mutex);
        if (!g_web) g_web = new Web(*new ConsoleSockets, web_roots, size_t(web_roots_end - web_roots));
    }
    return g_web->get(q);
}

}  // namespace av
