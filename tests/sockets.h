// The network of the computer that the tests run on, and a server to talk to.
#pragma once
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "../src/net/web.h"

inline double nowMs() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return double(t.tv_sec) * 1e3 + double(t.tv_nsec) / 1e6; }

// tests/web_server.py, its ports, and the authority that vouches for it.
struct TestServer {
    int port = 0, old = 0, modern = 0, mute = 0;
    std::vector<uint8_t> roots;

    TestServer(const char* script, const std::string& folder) {
        int out[2];
        if (pipe(out)) return;
        child_ = fork();
        if (child_ == 0) {
            prctl(PR_SET_PDEATHSIG, SIGKILL);  // it never outlives the test
            dup2(out[1], 1);
            execlp("python3", "python3", script, folder.c_str(), nullptr);
            _exit(1);
        }
        ::close(out[1]);
        FILE* f = fdopen(out[0], "r");
        if (fscanf(f, "%d %d %d %d", &port, &old, &modern, &mute) != 4) { printf("the test server didn't start\n"); exit(1); }
        std::ifstream root(folder + "/root.der", std::ios::binary);
        const std::string der((std::istreambuf_iterator<char>(root)), {});
        const uint32_t n = uint32_t(der.size());
        roots.resize(4);
        memcpy(roots.data(), &n, 4);
        roots.insert(roots.end(), der.begin(), der.end());
    }
    ~TestServer() { kill(child_, SIGKILL); }

private:
    pid_t child_ = 0;
};

class HostSockets : public av::Sockets {
public:
    int64_t offset = 0;  // seconds that this clock is wrong by
    bool noRandom = false;

    int open(const std::string& host, int port, const std::atomic<bool>*, std::string& problem) override { return dial(host, port, problem); }
    int send(int s, const uint8_t* p, size_t n) override {
        const ssize_t k = ::send(s, p, n, MSG_NOSIGNAL);
        return k > 0 ? int(k) : k < 0 && (errno == EAGAIN || errno == EINTR) ? 0 : -1;
    }
    int receive(int s, uint8_t* p, size_t n) override {
        const ssize_t k = ::recv(s, p, n, 0);
        return k > 0 ? int(k) : k < 0 && (errno == EAGAIN || errno == EINTR) ? 0 : -1;
    }
    void close(int s) override { ::close(s); }
    bool random(uint8_t* p, size_t n) override {
        FILE* f = fopen("/dev/urandom", "rb");
        const bool ok = !noRandom && f && fread(p, 1, n, f) == n;
        fclose(f);
        return ok;
    }
    int64_t clock() override { return time(nullptr) + offset; }
    double millis() override { return nowMs(); }

protected:
    static int dial(const std::string& host, int port, std::string& problem) {
        addrinfo want{}, *list = nullptr;
        want.ai_family = AF_INET;
        want.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &want, &list) != 0) { problem = "No address for " + host + "."; return -1; }
        const int s = socket(AF_INET, SOCK_STREAM, 0);
        const timeval wait{0, 50000};
        const int on = 1;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
        const int rc = connect(s, list->ai_addr, list->ai_addrlen);
        freeaddrinfo(list);
        if (rc == 0) return s;
        ::close(s);
        problem = host + " can't be reached.";
        return -1;
    }
};
