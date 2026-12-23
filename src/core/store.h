// Reads and replaces the avatar files of the profiles on this console.
#pragma once
#include <string>
#include <vector>
#include "edit.h"

namespace av {

struct StorePaths {
    std::string profiles = "/system_data/priv/cache/profile";
    std::string homes = "/user/home";
    std::string backups = "/data/avatars/backup";
};

struct Profile {
    uint32_t id = 0;
    std::string name;
    std::string folder;  // full path of its avatar folder
    bool canRestore = false;  // shows an avatar of ours, and the original is kept
};

enum class StoreError { None, CannotEncode, BackupFailed, NoSpace, WriteFailed, NoBackup };
const char* describe(StoreError e);

class Store {
public:
    explicit Store(StorePaths p) : paths_(std::move(p)) {}

    std::vector<Profile> profiles() const;
    bool currentAvatar(const Profile& p, Image& out) const;

    // Backs up whatever is there that isn't ours, then replaces it.
    // On failure the old files are left as they were.
    StoreError apply(const Profile& p, const Mips& picture, const Edit& edit);
    StoreError restore(const Profile& p);

    // Tests set this to make the nth file write fail.
    int failWriteAfter = -1;

private:
    using File = std::pair<std::string, std::vector<uint8_t>>;
    struct Look;
    bool look(const Profile& p, Look& out) const;
    bool backupIsCurrent(const Look& l) const;
    bool takeBackup(const Profile& p, const Look& l);
    StoreError replaceFiles(const std::string& folder, const std::vector<File>& files);
    bool writeWhole(const std::string& path, const std::vector<uint8_t>& data);
    void nudge(const Profile& p);
    std::string backupFolder(const Profile& p) const;
    void recoverBackup(const Profile& p) const;
    StorePaths paths_;
};

bool makeFolders(const std::string& path);

}  // namespace av
