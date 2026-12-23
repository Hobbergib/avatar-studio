#include "files.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <ctime>
#include <dirent.h>

#include "file_info.h"

namespace av {
namespace {

bool isFolder(const std::string& p) {
    FileInfo st;
    return fileInfo(p, st) && S_ISDIR(st.st_mode);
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

// The console keeps empty /mnt/usbN folders around; a drive has its own device.
bool usbPresent(const std::string& p, const std::string& parent) {
    FileInfo a, b;
    if (!fileInfo(p, a) || !S_ISDIR(a.st_mode)) return false;
    if (fileInfo(parent, b) && a.st_dev != b.st_dev) return true;
    DIR* d = opendir(p.c_str());
    if (!d) return false;
    bool any = false;
    while (dirent* e = readdir(d))
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) { any = true; break; }
    closedir(d);
    return any;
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

std::string folderName(const Places& p, const std::string& path) {
    if (path == p.data) return "Data folder";
    if (path == p.screenshots) return "Screenshots";
    const size_t n = p.usbPrefix.size();
    if (path.size() == n + 1 && path.compare(0, n, p.usbPrefix) == 0) return "USB drive " + std::to_string(path[n] - '0' + 1);
    return path.substr(path.rfind('/') + 1);
}

Listing Lister::listFolder(const std::string& path, bool watched, bool newestFirst) {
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
        if (!watched && (e->d_type == DT_DIR || e->d_type == DT_REG)) {
            x.folder = e->d_type == DT_DIR;
            if (x.folder || looksLikePicture(name)) out.entries.push_back(std::move(x));
            continue;
        }
        FileInfo st;
        if (!fileInfo(x.path, st)) continue;
        x.folder = S_ISDIR(st.st_mode);
        if (!x.folder && (!S_ISREG(st.st_mode) || !looksLikePicture(name))) continue;
        if (watched) {
            x.size = x.folder ? 0 : int64_t(st.st_size);
            x.modified = int64_t(st.st_mtime);
        }
        if (watched && !x.folder) {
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

Listing Lister::drivesFor(const std::string& path) {
    Listing l;
    for (int i = 0; i < 8; i++) {
        const std::string drive = places_.usbPrefix + std::to_string(i);
        if (!usbPresent(drive, places_.usbParent)) continue;
        l.drives++;
        if (path.compare(0, drive.size(), drive) == 0) l.readable = true;
        Entry e;
        e.name = folderName(places_, drive);
        e.path = drive;
        e.folder = true;
        l.entries.push_back(e);
    }
    return l;
}

Listing Lister::list(Source s, const std::string& path) {
    if (!path.empty()) {
        Listing l;
        if (s == Source::Usb) {
            l = drivesFor(path);
            l.entries.clear();
            if (!l.readable) return l;  // pulled out, though its empty folder may still be there
        }
        const int drives = l.drives;
        l = listFolder(path, s == Source::Inbox, path == places_.inbox);
        l.drives = drives;
        if (path == places_.inbox) {  // our own backups live here; they aren't pictures to pick
            l.entries.erase(std::remove_if(l.entries.begin(), l.entries.end(),
                                           [](const Entry& e) { return e.folder && e.name == "backup"; }),
                            l.entries.end());
        }
        return l;
    }
    Listing l;
    auto add = [&](const std::string& p) {
        if (!isFolder(p)) return;
        Entry e;
        e.name = folderName(places_, p);
        e.path = p;
        e.folder = true;
        l.entries.push_back(e);
    };
    switch (s) {
        case Source::Inbox: return list(s, places_.inbox);
        case Source::Usb:
            l = drivesFor("");
            l.readable = true;
            break;
        case Source::Internal:
            l.readable = true;
            add(places_.data);
            add(places_.screenshots);
            break;
        case Source::Wallhaven: case Source::Count: break;  // not files
    }
    return l;
}

}  // namespace av
