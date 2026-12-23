// Finding pictures on Wallhaven: what to ask it, and what its answers mean.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace av {

struct Found {
    std::string id;
    std::string small;  // where the copy for the grid is,
    std::string full;   // and the picture itself
};
using FoundPtr = std::shared_ptr<const Found>;

std::string searchUrl(const std::string& words, int page);  // pages count from 1
// False when it isn't an answer to a search. `more`: there is another page.
bool readAnswer(const std::string& body, int page, std::vector<Found>& out, bool& more);

std::string urlEncode(const std::string& s);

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
