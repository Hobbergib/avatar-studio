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
#include "../core/pool.h"
#include "../core/search.h"
#include "../core/store.h"
#include "draw.h"
#include "keyboard.h"
#include "layout.h"
#include "motion.h"

namespace av {

enum Button : uint32_t {
    kUp = 1, kDown = 2, kLeft = 4, kRight = 8,
    kCross = 16, kCircle = 32, kSquare = 64, kTriangle = 128,
    kL1 = 256, kR1 = 512, kOptions = 1024, kR2 = 2048,
    kTouch = 4096,  // the touchpad pressed down
    kStickL = 1 << 20, kStickR = 1 << 21, kPadAll = 1 << 22,  // only in hints
};

struct Pad {
    uint32_t held = 0;
    float lx = 0, ly = 0, rx = 0, ry = 0;  // -1..1, dead zone already removed
    bool touching = false;                 // a finger on the touchpad,
    float tx = 0, ty = 0;                  // and where, 0..1
};

struct Services {
    Places places;
    StorePaths store;
    bool access = true;         // profile folders can be reached
    uint32_t user = 0;          // who started the app
    double (*millis)() = nullptr;             // a steady clock
    std::function<std::string()> address;     // this console's IP address, or empty
    std::function<std::string()> menuReport;  // writes the report; returns a sentence about it
    Fetch fetch;  // gets something from the internet; called from several threads
};

class App {
public:
    enum class Screen { Browse, Edit, Preview, Done, NoAccess };
    enum class Sheet { None, Profiles, Restore, More, Keyboard };
    enum class Panel { Main, Backdrops, Draw, Layers, Layer };

    App(Services s, Fonts& fonts, Pool& pool);
    ~App();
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
    Panel panel() const { return panel_; }
    bool idle() const { return jobs_.pending() == 0 && net_.pending() == 0 && !loading_ && !cutting_; }
    const Edit& edit() const { return edit_; }
    const std::vector<Entry>& entries() const { return list_.entries; }
    int selected() const { return selected_; }
    int row() const { return row_; }
    const std::string& toast() const { return toast_; }
    bool picking() const { return picking_; }
    int searchIn() const { return searchIn_; }
    const std::string& typed() const { return keys_.text(); }

private:
    // Input
    void browseInput(uint32_t press);
    void previewInput(uint32_t press);
    void sheetInput(uint32_t press);

    // Browsing
    void go(Source s, const std::string& path);
    void goUp();
    bool canGoUp() const;
    void refresh();
    void gotListing(int visit, const Listing& l);
    void showList(bool first);
    void focusChanged();
    void aimGrid();
    void openPicture(const Entry& e);
    void gotPicture(const Entry& e, const std::shared_ptr<Mips>& m);
    void stopOpening();
    void say(const std::string& s);
    void askAddress();
    void show(Screen s);
    void openSheet(Sheet s);
    void closeSheet();

    // Searching online
    void search(const std::string& words);
    void askMore();
    void gotAnswer(int ticket, Service s, const std::shared_ptr<Reply>& r);
    void onlineChanged();
    std::string whereText() const;

    // Pictures
    struct Thumb { ImagePtr image; bool failed = false, asked = false; uint64_t used = 0; double born = 0; };
    Thumb& thumb(const Entry& e);
    static std::string keyOf(const Entry& e);
    void askPortrait();
    void sharpenPortrait();
    void loadProfiles();
    void gotProfiles(std::vector<Profile> list, uint32_t keep);
    void loadAvatar(const Profile& p);
    void openProfiles();
    void aimProfiles(bool jump);
    const Entry* focused() const { return list_.entries.empty() ? nullptr : &list_.entries[size_t(selected_)]; }
    bool cannotOpen(const Entry& e) const;
    void preparePreview();
    void applyAvatar();
    void restoreAvatar();
    const Profile* profile() const { return profiles_.empty() ? nullptr : &profiles_[size_t(profileIndex_)]; }

    // Editing (editor.cpp)
    void editInput(uint32_t press, const Pad& pad, float dt);
    void mainInput(uint32_t press);
    void backdropInput(uint32_t press);
    void penInput(uint32_t press, const Pad& pad, float dt);
    void layersInput(uint32_t press);
    void layerInput(uint32_t press);
    void sticks(const Pad& pad, float dt);
    void openPanel(Panel p, int direction);
    void leaveEditor();
    void adjustRow(int dir);
    void adjustLayer(int dir);
    int rowCount() const;
    std::vector<LayerRow> layerRows() const;
    void setBackdrop(int i);
    void wantScenes();
    void setAdvanced(bool on);
    void toggleCut(int layer);  // 0: the main picture
    void useCut(int layer, const MipsPtr& whole, const MipsPtr& cut);
    void saveCut(const std::string& name, const std::shared_ptr<Image>& image);
    void stopCutting();
    void addSticker(const std::string& name, const MipsPtr& m);
    Layer* chosenLayer();       // null: the main picture
    int stackSize() const { return int(edit_.layers.size()) + 1; }
    int placeOf(int id) const;  // in the stack, from the back
    int idAt(int place) const;
    void moveInStack(int id, int by);
    void removeLayer(int id);
    void stepList(float dt);
    void penUp();
    void renderView();
    void pushUndo(bool burst);
    void undo();
    template <class F> void alter(bool burst, F&& f) {
        Edit before = edit_;
        f();
        if (edit_ == before) return;
        std::swap(edit_, before);
        pushUndo(burst);
        std::swap(edit_, before);
    }

    // Drawing (screens.cpp, editor_screen.cpp)
    std::vector<Hint> hints() const;
    std::vector<Hint> editHints() const;
    std::vector<Hint> stickHints() const;
    void describeFocus();
    void drawBrowse(Frame& f);
    void drawGrid(Frame& f);
    void drawEmpty(Frame& f);
    void drawEdit(Frame& f);
    void drawOutline(Frame& f);
    void drawCursor(Frame& f);
    void drawMainPanel(Frame& f);
    void drawBackdropPanel(Frame& f);
    void drawPenPanel(Frame& f);
    void drawLayersPanel(Frame& f);
    void drawLayerPanel(Frame& f);
    void drawFocus(Frame& f, int y);
    void drawRow(Frame& f, int y, float heat, const char* label);
    void drawArrows(Frame& f, int y, float heat, const std::string& s, bool less, bool more, const std::function<void(int right)>& beside = {});
    void drawSlider(Frame& f, int y, float heat, float at, float zero, const std::string& s);
    void drawOpen(Frame& f, int y, float heat, const std::string& s);
    void drawCutRow(Frame& f, int y, float heat, int layer, bool cut);
    ImagePtr smallScene(int i);
    void makePenThumbs();
    ImagePtr layerThumbOf(const Layer& l);
    bool backdropHidden() const;  // the picture covers it
    void drawPreview(Frame& f);
    void drawDone(Frame& f);
    void drawNoAccess(Frame& f);
    void drawSheets(Frame& f);
    void drawSheet(Frame& f);
    void drawToast(Frame& f);
    void drawAvatar(Frame& f, const ImagePtr& img, const Rect& r, int radius);  // or a blank figure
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
    float screenAge_ = 1;
    double clock_ = 0;
    uint64_t frame_ = 0;

    // Motion
    Stage screens_, sheets_, toasts_, who_, face_, credit_, grid_, now_, panels_, views_, moreText_, penSamples_;
    std::map<int, Stage> values_;  // the words at the end of a row
    Words title_, detail_, where_, heading_, sheetTitle_, dropName_, dropNote_, listNote_;
    HintBar footer_, stickBar_, sheetBar_;
    std::vector<Hint> hintsShown_;
    std::string whereShown_;
    Heat tabHeat_, tileHeat_, rowHeat_, layerHeat_, optionHeat_, profileHeat_, penHeat_, colorHeat_, searchHeat_;
    float sizeHeat_ = 0, cursorIn_ = 0;
    float shade_ = 0;    // how dark it is behind a sheet
    float busyFor_ = 0;  // how long the person has been waiting for something

    // Input repeat
    uint32_t last_ = 0, repeating_ = 0, held_ = 0;
    float repeatIn_ = 0, holdTime_ = 0;

    // Browse
    Source source_ = Source::Inbox;
    std::string path_[int(Source::Count)];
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
    ImagePtr portrait_;
    bool portraitBlank_ = false;  // a picture that can't be shown, instead of a person without an avatar
    std::string aboutTitle_, aboutDetail_, aboutCredit_;
    Glide scroll_, ringX_, ringY_, tabX_, tabW_, searchX_, searchW_;
    int gridFrom_ = 0;        // which side the next listing comes in from
    bool gridHeld_ = false;   // the old listing stays until the new one is there
    double gridSince_ = 0;
    int opening_ = 0;         // drops a picture that isn't wanted any more
    std::shared_ptr<std::atomic<bool>> openStop_;
    std::shared_ptr<std::atomic<int>> openPercent_;

    // Searching online
    std::string words_, searchProblem_;
    std::vector<Entry> found_;
    int searchIn_ = 0;         // on the keyboard: 0 pictures, 1 PSN avatars
    int foundIn_ = 0;          // the same, for what is shown now
    bool searched_ = false;
    int ticket_ = 0, askService_ = 0, askPage_ = 1;
    bool asking_ = false;
    std::string sharpWanted_;  // the picture being fetched in full for the portrait
    std::shared_ptr<std::atomic<bool>> sharpStop_;
    Keyboard keys_;

    // Profiles
    std::vector<Profile> profiles_;
    int profileIndex_ = 0, profileFocus_ = 0;
    struct Avatar { ImagePtr small, medium, large; };  // 80, 260 and 480 pixels
    std::map<uint32_t, Avatar> avatars_;
    ImagePtr avatarOf(const Profile* p, ImagePtr Avatar::*size) const;
    Glide profileY_, profileScroll_;

    // Editing
    std::string pictureKey_, pictureName_;
    MipsPtr picture_;
    Edit edit_, start_;
    std::vector<Edit> undo_;
    float sinceEdit_ = 9;
    bool gesture_ = false;
    Panel panel_ = Panel::Main;
    int row_ = 0;
    Glide rowY_, layerY_, listY_, listScroll_;
    bool advanced_ = false;
    float advancedIn_ = 0;
    std::shared_ptr<Image> buffers_[3];
    std::shared_ptr<Image> view_;
    std::vector<Pixel> half_;
    Edit viewOf_;
    Rect viewPart_;    // when only a drawing grew: the part to repaint
    bool viewStale_ = true, viewDraft_ = false;
    float fullCost_ = 0;  // milliseconds the last full-quality view took

    // Backgrounds
    Edit beforePanel_;
    int dropFocus_ = 0;
    int sceneWanted_ = -1;
    std::map<int, MipsPtr> scenes_;
    std::vector<int> sceneOrder_;  // most recently used last
    std::vector<ImagePtr> sceneThumbs_;
    std::map<int, ImagePtr> sceneDots_;  // even smaller
    bool sceneThumbsAsked_ = false;
    double sceneThumbsBorn_ = 0;
    Glide dropX_, dropY_, dropW_, dropH_;

    // Removing the background
    bool cutting_ = false;
    int cutLayer_ = 0, cutTicket_ = 0;
    std::shared_ptr<std::atomic<bool>> cutStop_;
    std::shared_ptr<std::atomic<int>> cutPercent_;
    std::vector<std::pair<MipsPtr, MipsPtr>> cuts_;  // whole -> without background

    // Layers
    int nextId_ = 1, chosen_ = 0, layerRow_ = 0;
    Panel layerFrom_ = Panel::Main;  // where Back leads from a layer
    bool picking_ = false;           // choosing a sticker in the browser
    float outline_ = 0;
    std::vector<std::pair<std::shared_ptr<const void>, ImagePtr>> layerThumbs_;
    struct Spot { Glide y; float in = 0; bool there = false; Layer look; };
    std::map<int, Spot> layerSpots_;  // the rows of the list, as they come, trade places and go

    // Drawing by hand
    int pen_ = 0, penColor_ = 6, penSize_ = 3, penRow_ = 0;
    float cursorX_ = 0.5f, cursorY_ = 0.5f, touchX_ = 0, touchY_ = 0;
    bool touched_ = false, penReady_ = false;
    std::unique_ptr<Stroke> stroke_;
    int strokeLayer_ = 0;
    Glide penY_, penX_, penW_, penH_;
    std::vector<ImagePtr> penThumbs_;
    int penThumbColor_ = -1;

    // Preview and result
    ImagePtr result_[4];
    Edit previewed_;  // what the preview shows is what gets applied
    bool applying_ = false, applied_ = false, reporting_ = false;
    std::string doneTitle_, doneText_, toast_, reportText_;
    float toastAge_ = 99;

    // Last: their threads stop before anything they use goes away.
    std::unique_ptr<Pool> cutPool_;
    Jobs net_, jobs_;
};

}  // namespace av
