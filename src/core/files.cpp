#include "files.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>

namespace av {
namespace {

bool isFolder(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// The console keeps empty /mnt/usbN folders around; a drive has its own device.
bool usbPresent(const std::string& p, const std::string& parent) {
    struct stat a, b;
    if (stat(p.c_str(), &a) != 0 || !S_ISDIR(a.st_mode)) return false;
    if (stat(parent.c_str(), &b) == 0 && a.st_dev != b.st_dev) return true;
    DIR* d = opendir(p.c_str());
    if (!d) return false;
    bool any = false;
    while (dirent* e = readdir(d))
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) { any = true; break; }
    closedir(d);
    return any;
}

// "img2" before "img10", ignoring case.
bool naturalLess(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        auto ca = static_cast<unsigned char>(a[i]), cb = static_cast<unsigned char>(b[j]);
        if (isdigit(ca) && isdigit(cb)) {
            while (i < a.size() && a[i] == '0') i++;
            while (j < b.size() && b[j] == '0') j++;
            size_t si = i, sj = j;
            while (i < a.size() && isdigit(static_cast<unsigned char>(a[i]))) i++;
            while (j < b.size() && isdigit(static_cast<unsigned char>(b[j]))) j++;
            if (i - si != j - sj) return i - si < j - sj;
            int c = a.compare(si, i - si, b, sj, j - sj);
            if (c) return c < 0;
        } else {
            int la = tolower(ca), lb = tolower(cb);
            if (la != lb) return la < lb;
            i++; j++;
        }
    }
    if ((a.size() - i) != (b.size() - j)) return a.size() - i < b.size() - j;
    return a < b;
}

}  // namespace

bool looksLikePicture(const std::string& name) {
    if (name.empty() || name[0] == '.') return false;  // includes macOS "._" companions
    size_t dot = name.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = name.substr(dot + 1);
    for (char& c : ext) c = char(tolower(static_cast<unsigned char>(c)));
    for (const char* ok : {"jpg", "jpeg", "jpe", "jfif", "png", "webp", "bmp", "gif"})
        if (ext == ok) return true;
    return false;
}

Listing Lister::listFolder(const std::string& path, bool newestFirst) {
    Listing out;
    DIR* d = opendir(path.c_str());
    if (!d) return out;
    out.readable = true;
    bool sameFolder = seenFolder_ == path;
    std::map<std::string, Seen> now;
    const int64_t clock = int64_t(time(nullptr));
    while (dirent* e = readdir(d)) {
        std::string name = e->d_name;
        if (name.empty() || name[0] == '.') continue;
        Entry x;
        x.name = name;
        x.path = path + (path.back() == '/' ? "" : "/") + name;
        struct stat st;
        if (stat(x.path.c_str(), &st) != 0) continue;
        x.folder = S_ISDIR(st.st_mode);
        x.size = x.folder ? 0 : int64_t(st.st_size);
        x.modified = int64_t(st.st_mtime);
        if (!x.folder) {
            if (!S_ISREG(st.st_mode) || !looksLikePicture(name)) continue;
            now[name] = {x.size, x.modified};
            auto old = seen_.find(name);
            bool steady = sameFolder && old != seen_.end() && old->second.size == x.size && old->second.modified == x.modified;
            // Written in the last few seconds and not yet seen at rest: probably still arriving.
            bool recent = x.modified > clock - 5 && x.modified < clock + 5;
            x.arriving = x.size == 0 || (!steady && (recent || (sameFolder && old != seen_.end())));
        }
        out.entries.push_back(std::move(x));
    }
    closedir(d);
    seen_.swap(now);
    seenFolder_ = path;
    std::sort(out.entries.begin(), out.entries.end(), [&](const Entry& a, const Entry& b) {
        if (a.folder != b.folder) return a.folder;
        if (newestFirst && !a.folder && a.modified != b.modified) return a.modified > b.modified;
        return naturalLess(a.name, b.name);
    });
    return out;
}

Listing Lister::list(Source s, const std::string& path) {
    if (!path.empty()) {
        Listing l = listFolder(path, path == places_.inbox);
        if (path == places_.inbox) {  // our own backups live here; they aren't pictures to pick
            l.entries.erase(std::remove_if(l.entries.begin(), l.entries.end(),
                                           [](const Entry& e) { return e.folder && e.name == "backup"; }),
                            l.entries.end());
        }
        return l;
    }
    Listing l;
    auto add = [&](const std::string& name, const std::string& p) {
        Entry e;
        e.name = name;
        e.path = p;
        e.folder = true;
        l.entries.push_back(e);
    };
    switch (s) {
        case Source::Inbox: return list(s, places_.inbox);
        case Source::Usb:
            l.readable = true;
            for (int i = 0; i < 8; i++) {
                std::string p = places_.usbPrefix + std::to_string(i);
                if (usbPresent(p, places_.usbParent)) add("USB drive " + std::to_string(i + 1), p);
            }
            break;
        case Source::Internal:
            l.readable = true;
            if (isFolder(places_.data)) add("Data folder", places_.data);
            if (isFolder(places_.screenshots)) add("Screenshots", places_.screenshots);
            break;
    }
    return l;
}

}  // namespace av
