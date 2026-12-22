#include "store.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "dds.h"
#include "decode.h"

namespace av {
namespace {

const int kSizes[] = {64, 128, 260, 440};
const char* const kNames[] = {
    "avatar64.dds",  "avatar128.dds",  "avatar260.dds",  "avatar440.dds",  "avatar440.png",
    "picture64.dds", "picture128.dds", "picture260.dds", "picture440.dds", "picture.png",
};
constexpr size_t kMaxAvatarFile = 8u << 20;
const char kDoneMark[] = "complete";
const char kOursMark[] = "applied";

bool exists(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}

uint64_t fingerprint(const std::vector<uint8_t>& d) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : d) h = (h ^ b) * 1099511628211ull;
    return h;
}

bool isHex(const char* s, size_t n) {
    if (strlen(s) != n) return false;
    for (size_t i = 0; i < n; i++)
        if (!strchr("0123456789abcdefABCDEF", s[i])) return false;
    return true;
}

void removeFolder(const std::string& p) {
    if (DIR* d = opendir(p.c_str())) {
        std::vector<std::string> names;
        while (dirent* e = readdir(d))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names.push_back(e->d_name);
        closedir(d);
        for (auto& n : names) unlink((p + "/" + n).c_str());
        rmdir(p.c_str());
    }
}

}  // namespace

bool makeFolders(const std::string& path) {
    for (size_t i = 1; i <= path.size(); i++)
        if (i == path.size() || path[i] == '/') {
            std::string part = path.substr(0, i);
            if (!exists(part) && mkdir(part.c_str(), 0777) != 0 && errno != EEXIST) return false;
        }
    return true;
}

const char* describe(StoreError e) {
    switch (e) {
        case StoreError::None: return "";
        case StoreError::CannotEncode: return "The avatar could not be made from this picture. Nothing was changed.";
        case StoreError::BackupFailed: return "Your current avatar could not be backed up, so nothing was changed. Free some space and try again.";
        case StoreError::NoSpace: return "The console's storage is full. Nothing was changed.";
        case StoreError::WriteFailed: return "The console refused the new files. Restart it, load GoldHEN and try again.";
        case StoreError::NoBackup: return "There is no backup for this profile yet.";
    }
    return "";
}

std::string Store::backupFolder(const Profile& p) const {
    char b[16];
    snprintf(b, sizeof b, "0x%08X", p.id);
    return paths_.backups + "/" + b;
}

std::vector<Profile> Store::profiles() const {
    std::vector<Profile> out;
    // Accounts on this console.
    if (DIR* d = opendir(paths_.homes.c_str())) {
        while (dirent* e = readdir(d)) {
            if (!isHex(e->d_name, 8)) continue;
            Profile p;
            p.id = uint32_t(strtoul(e->d_name, nullptr, 16));
            std::vector<uint8_t> raw;
            if (readFile(paths_.homes + "/" + e->d_name + "/username.dat", raw, 4096)) {
                raw.push_back(0);
                p.name = reinterpret_cast<const char*>(raw.data());
            }
            out.push_back(p);
        }
        closedir(d);
    }
    bool knowAccounts = !out.empty();
    // Their avatar folders, however the console spelled the name.
    if (DIR* d = opendir(paths_.profiles.c_str())) {
        while (dirent* e = readdir(d)) {
            if (strncmp(e->d_name, "0x", 2) || !isHex(e->d_name + 2, 8)) continue;
            uint32_t id = uint32_t(strtoul(e->d_name + 2, nullptr, 16));
            auto it = std::find_if(out.begin(), out.end(), [&](const Profile& p) { return p.id == id; });
            if (it == out.end()) {
                if (knowAccounts) continue;  // left over from a deleted account
                Profile p;
                p.id = id;
                out.push_back(p);
                it = out.end() - 1;
            }
            it->folder = paths_.profiles + "/" + e->d_name;
        }
        closedir(d);
    }
    for (Profile& p : out) {
        char b[24];
        snprintf(b, sizeof b, "0x%08X", p.id);
        if (p.folder.empty()) p.folder = paths_.profiles + "/" + b;
        if (p.name.empty()) p.name = std::string("Profile ") + b;
        p.canRestore = exists(backupFolder(p) + "/" + kDoneMark) && exists(backupFolder(p) + "/" + kOursMark);
    }
    std::sort(out.begin(), out.end(), [](const Profile& a, const Profile& b) { return a.id < b.id; });
    return out;
}

bool Store::currentAvatar(const Profile& p, Image& out) const {
    for (const char* n : {"avatar440.dds", "picture440.dds", "avatar260.dds", "avatar128.dds"}) {
        std::vector<uint8_t> f;
        if (readFile(p.folder + "/" + n, f, kMaxAvatarFile) && decodeDds(f, out)) return true;
    }
    for (const char* n : {"avatar440.png", "picture.png", "avatar.png"})
        if (decodeFile(p.folder + "/" + n, 440, out) == DecodeError::None) return true;
    return false;
}

bool Store::writeWhole(const std::string& path, const std::vector<uint8_t>& data) {
    if (failWriteAfter == 0) { errno = ENOSPC; return false; }
    if (failWriteAfter > 0) failWriteAfter--;
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0777);
    if (fd < 0) return false;
    size_t done = 0;
    while (done < data.size()) {
        ssize_t n = write(fd, data.data() + done, data.size() - done);
        if (n <= 0) { int e = errno; close(fd); errno = e; return false; }
        done += size_t(n);
    }
    bool ok = fsync(fd) == 0 || errno == EINVAL;
    int e = errno;
    ok = close(fd) == 0 && ok;
    if (!ok) { errno = e; return false; }
    chmod(path.c_str(), 0777);
    struct stat st;
    return stat(path.c_str(), &st) == 0 && size_t(st.st_size) == data.size();
}

// Writes every file next to its destination first, and only swaps them in
// once all of them are safely on disk.
StoreError Store::replaceFiles(const std::string& folder, const std::vector<File>& files) {
    auto temp = [&](const File& f) { return folder + "/" + f.first + ".new"; };
    for (const File& f : files)
        if (!writeWhole(temp(f), f.second)) {
            StoreError e = errno == ENOSPC || errno == EDQUOT ? StoreError::NoSpace : StoreError::WriteFailed;
            for (const File& g : files) unlink(temp(g).c_str());
            return e;
        }
    bool ok = true;
    for (const File& f : files)
        if (rename(temp(f).c_str(), (folder + "/" + f.first).c_str()) != 0) {
            ok = false;
            unlink(temp(f).c_str());
        }
    return ok ? StoreError::None : StoreError::WriteFailed;
}

bool Store::backupIsCurrent(const Profile& p) const {
    std::string dir = backupFolder(p);
    if (!exists(dir + "/" + kDoneMark)) return false;
    // Still showing what we wrote last time? Then the backup holds the original.
    std::vector<uint8_t> marks, now;
    if (!readFile(dir + "/" + kOursMark, marks, 64)) return false;
    if (!readFile(p.folder + "/avatar440.dds", now, kMaxAvatarFile)) return false;
    uint64_t want = fingerprint(now), h = 0;
    for (size_t i = 0; i + 8 <= marks.size(); i += 8) {
        memcpy(&h, marks.data() + i, 8);
        if (h == want) return true;
    }
    return false;
}

bool Store::takeBackup(const Profile& p) {
    std::string dir = backupFolder(p), fresh = dir + ".new", old = dir + ".old";
    removeFolder(fresh);
    if (!makeFolders(fresh)) return false;
    for (const char* n : kNames) {
        std::string from = p.folder + "/" + n;
        if (!exists(from)) continue;
        std::vector<uint8_t> f;
        if (!readFile(from, f, kMaxAvatarFile) || !writeWhole(fresh + "/" + n, f)) {
            removeFolder(fresh);
            return false;
        }
    }
    if (!writeWhole(fresh + "/" + kDoneMark, {})) { removeFolder(fresh); return false; }
    removeFolder(old);
    bool had = exists(dir);
    if (had && rename(dir.c_str(), old.c_str()) != 0) { removeFolder(fresh); return false; }
    if (rename(fresh.c_str(), dir.c_str()) != 0) {
        if (had) rename(old.c_str(), dir.c_str());
        return false;
    }
    removeFolder(old);
    return true;
}

// Rewriting online.json with the very same bytes makes the console look at
// the profile again. Its contents never change.
void Store::nudge(const Profile& p) {
    std::string path = p.folder + "/online.json";
    std::vector<uint8_t> f;
    if (!readFile(path, f, 1u << 20) || f.empty()) return;
    int fd = open(path.c_str(), O_WRONLY);
    if (fd < 0) return;
    size_t done = 0;
    while (done < f.size()) {
        ssize_t n = write(fd, f.data() + done, f.size() - done);
        if (n <= 0) break;
        done += size_t(n);
    }
    close(fd);
}

StoreError Store::apply(const Profile& p, const Mips& picture, const Edit& edit) {
    std::vector<File> files;
    uint64_t mark = 0;
    for (int s : kSizes) {
        Image im = renderAvatar(picture, edit, s);
        std::vector<uint8_t> dds = encodeDds(im);
        if (s == 440) {
            std::vector<uint8_t> png = encodePng(im);
            if (png.empty()) return StoreError::CannotEncode;
            files.push_back({"avatar440.png", png});
            files.push_back({"picture.png", png});
            mark = fingerprint(dds);
        }
        std::string n = std::to_string(s) + ".dds";
        files.push_back({"avatar" + n, dds});
        files.push_back({"picture" + n, dds});
    }
    if (!makeFolders(p.folder)) return StoreError::WriteFailed;
    if (!backupIsCurrent(p) && !takeBackup(p)) return StoreError::BackupFailed;

    // Note what we are about to write, next to what is there now, before
    // touching the profile. Whether or not the swap below succeeds, the next
    // change then knows our own avatars apart from an original.
    std::vector<uint8_t> now, m(8);
    memcpy(m.data(), &mark, 8);
    if (exists(backupFolder(p) + "/" + kOursMark) && readFile(p.folder + "/avatar440.dds", now, kMaxAvatarFile)) {
        uint64_t before = fingerprint(now);
        m.resize(16);
        memcpy(m.data() + 8, &before, 8);
    }
    StoreError e = replaceFiles(backupFolder(p), {{kOursMark, m}});
    if (e != StoreError::None) return e;
    e = replaceFiles(p.folder, files);
    if (e != StoreError::None) return e;
    nudge(p);
    return StoreError::None;
}

StoreError Store::restore(const Profile& p) {
    std::string dir = backupFolder(p);
    if (!exists(dir + "/" + kDoneMark)) return StoreError::NoBackup;
    std::vector<File> files;
    std::vector<std::string> extra;
    for (const char* n : kNames) {
        std::vector<uint8_t> f;
        if (!exists(dir + "/" + n)) extra.push_back(n);
        else if (readFile(dir + "/" + n, f, kMaxAvatarFile)) files.push_back({n, std::move(f)});
        else return StoreError::WriteFailed;
    }
    StoreError e = replaceFiles(p.folder, files);
    if (e != StoreError::None) return e;
    for (const std::string& n : extra) unlink((p.folder + "/" + n).c_str());
    unlink((dir + "/" + kOursMark).c_str());  // the next change takes a fresh backup
    nudge(p);
    return StoreError::None;
}

}  // namespace av
