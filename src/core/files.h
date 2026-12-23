// Where pictures come from: the FTP inbox, USB drives, internal storage and
// Wallhaven.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "search.h"

namespace av {

struct Places {  // overridable so tests can run on a normal computer
    std::string inbox = "/data/avatars";
    std::string usbPrefix = "/mnt/usb";  // followed by 0..7
    std::string usbParent = "/mnt";
    std::string data = "/data";
    std::string screenshots = "/user/av_contents/photo";
};

enum class Source { Inbox, Usb, Internal, Wallhaven, Count };

struct Entry {
    std::string name, path;
    bool folder = false;
    bool arriving = false;  // still being copied
    int64_t size = 0, modified = 0;  // only in the inbox, where files arrive
    FoundPtr online;  // set for a picture that isn't on this console
    bool operator==(const Entry& o) const {
        return path == o.path && folder == o.folder && arriving == o.arriving && size == o.size && modified == o.modified;
    }
};

struct Listing {
    std::vector<Entry> entries;
    bool readable = false;
    int drives = 0;  // USB drives plugged in, when looking at USB
};

bool looksLikePicture(const std::string& name);
std::string folderName(const Places& p, const std::string& path);  // as people know it

// Remembers sizes between looks at a folder, to tell finished files from
// files that are still being uploaded.
class Lister {
public:
    explicit Lister(Places p) : places_(std::move(p)) {}
    // An empty path means the top of that source. A folder is read once, and
    // outside the inbox its files are left alone: some hold thousands.
    Listing list(Source s, const std::string& path);
    // Only which drives there are, and whether this folder's is one of them.
    Listing drivesFor(const std::string& path);
    const Places& places() const { return places_; }

private:
    Listing listFolder(const std::string& path, bool watched, bool newestFirst);
    struct Seen { int64_t size, modified; };
    Places places_;
    std::map<std::string, Seen> seen_;
    std::string seenFolder_;
};

}  // namespace av
