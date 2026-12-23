// The PS4's side of the internet connection.
#pragma once
#include <string>
#include "../net/web.h"

namespace av {

std::string consoleAddress();  // this PS4 on its network; empty when it isn't on one

class ConsoleSockets : public Sockets {
public:
    int open(const std::string& host, int port, const std::atomic<bool>* stop, std::string& problem) override;
    int send(int s, const uint8_t* p, size_t n) override;
    int receive(int s, uint8_t* p, size_t n) override;
    void close(int s) override;
    bool random(uint8_t* p, size_t n) override;
    int64_t clock() override;
    double millis() override;
private:
    int32_t pool_ = -1;  // memory for looking up names
    Mutex mutex_;
};

// Trusts the servers that a web browser would. From any thread.
Reply fetchOnline(const Request& q);

}  // namespace av
