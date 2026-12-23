// Getting things from the internet over HTTPS.
#pragma once
#include "../core/pool.h"
#include "../core/search.h"

namespace av {

// What the console, or the computer that runs the tests, brings along.
class Sockets {
public:
    virtual ~Sockets() = default;
    // A connection to a server, or -1 and a sentence for the person.
    virtual int open(const std::string& host, int port, const std::atomic<bool>* stop, std::string& problem) = 0;
    // How many bytes went through; 0 if nothing did within a moment (these
    // wait up to a tenth of a second or so); -1 when the connection has ended.
    virtual int send(int s, const uint8_t* p, size_t n) = 0;
    virtual int receive(int s, uint8_t* p, size_t n) = 0;
    virtual void close(int s) = 0;
    virtual bool random(uint8_t* p, size_t n) = 0;  // numbers that nobody can predict
    virtual int64_t clock() = 0;                    // seconds since 1970
    virtual double millis() = 0;                    // since whenever, for measuring
};

class Web {
public:
    // `roots` comes from tools/make_roots.py: who may vouch for a server.
    Web(Sockets& sockets, const uint8_t* roots, size_t rootsSize);
    ~Web();
    Web(const Web&) = delete;

    Reply get(const Request& q);  // from any thread
    int trusted() const;          // how many certificates are in the list
    double patience = 12000;      // milliseconds without a sign of life

private:
    struct Shared;
    struct Line;
    enum class End { Fine, Finished, Stopped, Gone, Silent, Insecure, WrongDate, TooLarge, Nonsense };
    struct Address { std::string host, path; int port = 443; };
    static bool parse(const std::string& url, Address& a);
    static std::string sentence(End end, const std::string& host);

    std::unique_ptr<Line> idleLine(const Address& a);
    End greet(Line& l, const Request& q);
    End ask(Line& l, const Address& a, const Request& q);
    End hear(Line& l, const Request& q);  // some more bytes
    End text(Line& l, const Request& q, std::string& s, size_t& room);
    End body(Line& l, const Request& q, int64_t length, std::vector<uint8_t>& to);
    End answer(Line& l, const Request& q, Reply& r, std::string& moved, bool& keep, bool& begun);

    Sockets& sockets_;
    std::unique_ptr<Shared> shared_;
    Mutex mutex_;
    std::vector<std::unique_ptr<Line>> idle_;
};

}  // namespace av
