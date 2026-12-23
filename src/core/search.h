// Finding pictures online: what to ask each service, and what its answers mean.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace av {

struct Found {
    std::string id;      // unique across services
    std::string title;
    std::string small;   // addresses: for the grid,
    std::string medium;  // for a closer look,
    std::string full;    // and the picture itself
    std::string credit;  // who made it, under which licence, and where it is from
    bool rough = false;  // `medium` is too small to fill the portrait
    int w = 0, h = 0;
    int64_t bytes = 0;   // 0 when the service doesn't say
};
using FoundPtr = std::shared_ptr<const Found>;

enum class Service { Wallhaven, Commons, Openverse, PsnAvatars, Count };
const char* serviceName(Service s);
std::string searchUrl(Service s, const std::string& words, int page);  // pages count from 1
// False when it isn't an answer to a search. `more`: there is another page.
bool readAnswer(Service s, const std::string& body, int page, std::vector<Found>& out, bool& more);

std::string urlEncode(const std::string& s);
std::string plainText(const std::string& html);  // without tags and entities

// Fetching. The app only knows this much about the network.
struct Request {
    std::string url;
    size_t limit = 0;                           // give up on anything larger, in bytes
    std::shared_ptr<std::atomic<bool>> stop;    // set to give up early
    std::shared_ptr<std::atomic<int>> percent;  // how far it is, when that is known
};
struct Reply {
    int status = 0;  // the server's; 0 when there was no answer
    std::vector<uint8_t> body;
    std::string problem;  // a sentence for the person, when status is 0
};

using Fetch = std::function<Reply(const Request&)>;
// The same, but remembers the last answers, up to so many bytes of them.
Fetch remembering(Fetch fetch, size_t bytes);

}  // namespace av
