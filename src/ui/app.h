// The app: what is on screen and what the controller does to it.
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "../core/decode.h"
#include "../core/edit.h"
#include "../core/files.h"
#include "../core/store.h"
#include "draw.h"
#include "pool.h"

namespace av {

enum Button : uint32_t {
    kUp = 1, kDown = 2, kLeft = 4, kRight = 8,
    kCross = 16, kCircle = 32, kSquare = 64, kTriangle = 128,
    kL1 = 256, kR1 = 512, kOptions = 1024,
};

struct Pad {
    uint32_t held = 0;
    float lx = 0, ly = 0, rx = 0, ry = 0;  // -1..1, dead zone already removed
};

struct Services {
    Places places;
    StorePaths store;
    bool access = true;         // profile folders can be reached
    uint32_t user = 0;          // who started the app
    double (*millis)() = nullptr;             // a steady clock
    std::function<std::string()> address;     // this console's IP address, or empty
    std::function<std::string()> menuReport;  // writes the report; returns a sentence about it
};

// Moves towards a target without overshoot.
struct Glide {
    float at = 0, to = 0, speed = 0;
    void jump(float v) { at = to = v; speed = 0; }
    void step(float dt, float stiffness = 420);
    bool resting() const { return at == to; }
};

class App {
public:
    enum class Screen { Browse, Edit, Preview, Done, NoAccess };
    enum class Sheet { None, Profiles, Restore, More };

    App(Services s, Fonts& fonts, Pool& pool);
    void tick(float dt, const Pad& pad);
    void draw(Frame& f);

    // Above this many milliseconds, a moving picture is drawn at half detail
    // and sharpened once it stops.
    float draftAbove = 11;

    // For tests.
    const Image* view() const { return view_.get(); }
    bool viewDraft() const { return viewDraft_; }
    Screen screen() const { return screen_; }
    Sheet sheet() const { return sheet_; }
    bool idle() const { return jobs_.pending() == 0 && !loading_; }
    const Edit& edit() const { return edit_; }
    const std::vector<Entry>& entries() const { return list_.entries; }
    int selected() const { return selected_; }
    const std::string& toast() const { return toast_; }

private:
    // Input
    void browseInput(uint32_t press);
    void editInput(uint32_t press, const Pad& pad, float dt);
    void previewInput(uint32_t press);
    void sheetInput(uint32_t press);
    void adjustRow(int dir);

    // Browsing
    void go(Source s, const std::string& path);
    void goUp();
    bool canGoUp() const;
    void refresh();
    void gotListing(int visit, const Listing& l);
    void focusChanged();
    void openPicture(const Entry& e);
    void say(const std::string& s);
    void askAddress();
    void show(Screen s);

    // Pictures
    struct Thumb { ImagePtr image; bool failed = false, asked = false; uint64_t used = 0; };
    Thumb& thumb(const Entry& e);
    static std::string keyOf(const Entry& e);
    void askPortrait();
    void setPortrait(ImagePtr p);
    void loadProfiles();
    void gotProfiles(std::vector<Profile> list, uint32_t keep);
    void loadAvatar(const Profile& p);
    void openProfiles();
    const Entry* focused() const { return list_.entries.empty() ? nullptr : &list_.entries[size_t(selected_)]; }
    bool cannotOpen(const Entry& e) const;
    void renderView();
    void pushUndo(bool burst);
    void preparePreview();
    void applyAvatar();
    void restoreAvatar();
    const Profile* profile() const { return profiles_.empty() ? nullptr : &profiles_[size_t(profileIndex_)]; }

    // Drawing
    void drawBrowse(Frame& f);
    void drawGrid(Frame& f);
    void drawEmpty(Frame& f);
    void drawEdit(Frame& f);
    void drawPreview(Frame& f);
    void drawDone(Frame& f);
    void drawNoAccess(Frame& f);
    void drawSheet(Frame& f);
    void drawToast(Frame& f);
    void drawAvatar(Frame& f, const ImagePtr& img, const Rect& r, int radius);  // or a blank figure
    struct Hint { uint32_t button; const char* label; };
    void hints(Frame& f, int x, int y, const std::vector<Hint>& h);
    int paragraph(Frame& f, Face face, int size, int x, int y, int width, int leading, const std::string& s, Pixel c);

    Services svc_;
    Fonts& fonts_;
    Pool& pool_;
    Store store_;
    struct SharedLister { explicit SharedLister(const Places& p) : lister(p) {} Mutex mutex; Lister lister; };
    std::shared_ptr<SharedLister> lister_;  // remembers file sizes between looks
    ImagePtr room_;

    Screen screen_ = Screen::Browse;
    Sheet sheet_ = Sheet::None;
    float screenAge_ = 1, sheetAge_ = 1;
    float clock_ = 0;
    uint64_t frame_ = 0;

    // Input repeat
    uint32_t last_ = 0, repeating_ = 0;
    float repeatIn_ = 0, holdTime_ = 0;

    // Browse
    Source source_ = Source::Inbox;
    std::string path_[3];
    std::string soleDrive_;  // the only USB drive, entered without asking
    std::map<std::string, std::string> remembered_;  // folder -> last selected name
    Listing list_;
    bool listed_ = false, listing_ = false, loading_ = false;
    std::atomic<int> visit_{0};  // read by background jobs to drop stale work
    float sinceList_ = 0, focusAge_ = 0, sinceAddress_ = 99;
    int selected_ = 0;
    std::string address_;
    std::map<std::string, Thumb> thumbs_;
    std::map<std::string, ImagePtr> portraits_;
    std::string portraitWanted_;
    ImagePtr portrait_, portraitBefore_;
    float portraitAge_ = 1;
    Glide scroll_, ringX_, ringY_, tabX_, tabW_;

    // Profiles
    std::vector<Profile> profiles_;
    int profileIndex_ = 0, profileFocus_ = 0;
    struct Avatar { ImagePtr small, medium, large; };  // 80, 260 and 480 pixels
    std::map<uint32_t, Avatar> avatars_;
    ImagePtr avatarOf(const Profile* p, ImagePtr Avatar::*size) const;

    // Editing
    std::string pictureName_;
    std::shared_ptr<const Mips> picture_;
    Edit edit_, start_;
    std::vector<Edit> undo_;
    float sinceEdit_ = 9;
    bool gesture_ = false;
    int row_ = 0;
    std::shared_ptr<Image> views_[3];
    std::shared_ptr<Image> view_;
    std::vector<Pixel> half_;
    Edit viewOf_;
    bool viewStale_ = true, viewDraft_ = false;
    float fullCost_ = 0;  // milliseconds the last full-quality view took

    // Preview and result
    ImagePtr result_[4];
    bool applying_ = false, applied_ = false, reporting_ = false;
    std::string doneTitle_, doneText_, toast_, reportText_;
    float toastAge_ = 99;

    Jobs jobs_;  // last: its threads stop before anything they use goes away
};

}  // namespace av
