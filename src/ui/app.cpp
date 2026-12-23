#include "app.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <unistd.h>
#include "../core/file_info.h"
#include "layout.h"

namespace av {

App::App(Services s, Fonts& fonts, Pool& pool)
    : svc_(std::move(s)), fonts_(fonts), pool_(pool), store_(svc_.store), lister_(std::make_shared<SharedLister>(svc_.places)),
      net_(svc_.fetch ? 4 : 0), jobs_(2) {
    room_ = paintRoom(pool_);
    if (svc_.fetch) svc_.fetch = remembering(svc_.fetch, 48u << 20);
    if (!svc_.access) { screen_ = Screen::NoAccess; return; }
    makeFolders(svc_.places.inbox);
    FileInfo i;
    advanced_ = fileInfo(svc_.places.inbox + "/.advanced", i);
    advancedIn_ = advanced_ ? 1 : 0;
    gotProfiles(store_.profiles(), svc_.user);
    go(Source::Inbox, "");
}
App::~App() {
    if (cutStop_) *cutStop_ = true;
    if (openStop_) *openStop_ = true;
}

void App::say(const std::string& s) {
    // A message that is already up changes its words; it doesn't come in again.
    if (toastAge_ < 3.75f && s != toast_) toasts_.change(clock_, 0, 0, 0.16f, true);
    toastAge_ = toastAge_ < 3.75f ? std::min(toastAge_, 0.14f) : 0;
    toast_ = s;
}
void App::show(Screen s) {
    const int way = int(s) > int(screen_) ? 1 : -1;
    if (s != screen_) { screens_.change(clock_, way * 56, 0, 0.24f); choice_ = Words(); }
    if (s == Screen::Browse) sinceList_ = 2;  // read the folder again now: there may be a new cutout in it
    screen_ = s;
    screenAge_ = 0;
}
void App::openSheet(Sheet s) {
    sheets_.change(clock_, 0, 26, 0.2f);
    sheetBar_.clear();
    reportRow_ = Words();
    sheet_ = s;
}
void App::closeSheet() {
    sheets_.change(clock_, 0, -26, 0.18f);
    sheet_ = Sheet::None;
}

// ---- Every frame -----------------------------------------------------------

void App::tick(float dt, const Pad& pad) {
    dt = std::min(dt, 0.05f);
    clock_ += double(dt);
    frame_++;
    screenAge_ += dt; toastAge_ += dt; sinceEdit_ += dt;
    jobs_.collect();
    net_.collect();

    uint32_t held = pad.held;
    if (screen_ != Screen::Edit || sheet_ != Sheet::None || panel_ == Panel::Backdrops) {  // the left stick also moves the focus
        if (pad.lx < -0.55f) held |= kLeft;
        if (pad.lx > 0.55f) held |= kRight;
        if (pad.ly < -0.55f) held |= kUp;
        if (pad.ly > 0.55f) held |= kDown;
    }
    uint32_t press = held & ~last_;
    const uint32_t again = kUp | kDown | kLeft | kRight | (sheet_ == Sheet::Keyboard ? uint32_t(kSquare) : 0) | (screen_ == Screen::Edit && panel_ == Panel::Draw ? uint32_t(kL1 | kR1) : 0);
    if (press & again) {
        repeating_ = press & again;
        repeatIn_ = 0.36f;
        holdTime_ = 0;
    } else if (repeating_ & again & held) {
        holdTime_ += dt;
        repeatIn_ -= dt;
        if (repeatIn_ <= 0) {
            press |= repeating_ & held;
            repeatIn_ += holdTime_ > 1.2f ? 0.055f : 0.095f;
        }
    } else {
        repeating_ = 0;
        holdTime_ = 0;
    }
    last_ = held_ = held;

    if (sheet_ != Sheet::None) sheetInput(press);
    else switch (screen_) {
        case Screen::Browse: browseInput(press); break;
        case Screen::Edit: editInput(press, pad, dt); break;
        case Screen::Preview: previewInput(press); break;
        case Screen::Done:
            if (press & (kCross | kCircle)) show(applied_ ? Screen::Browse : Screen::Preview);
            break;
        case Screen::NoAccess: break;
    }

    if (screen_ == Screen::Browse) {
        sinceList_ += dt;
        // Files arrive in the inbox, and drives come and go. Other folders are only read once.
        if ((source_ == Source::Inbox || source_ == Source::Usb) && sinceList_ > 1.0f && !listing_) refresh();
        if (gridHeld_ && clock_ - gridSince_ > 0.4) {  // slow to answer: don't show the last folder for long
            grid_.change(clock_, 0, 0, 0.2f);
            gridHeld_ = false;
        }
        if (source_ == Source::Wallhaven && listed_ && selected_ / kCols + 3 > (int(list_.entries.size()) - 1) / kCols) askMore();
    }
    if (screen_ == Screen::Edit) renderView();

    const auto towards = [dt](float& v, bool on, float seconds) { v = std::clamp(v + (on ? dt : -dt) / seconds, 0.0f, 1.0f); };
    towards(shade_, sheet_ != Sheet::None, 0.18f);
    towards(advancedIn_, advanced_, 0.2f);
    towards(outline_, (panel_ == Panel::Layers || panel_ == Panel::Layer) && chosenLayer(), 0.15f);
    towards(cursorIn_, panel_ == Panel::Draw, 0.15f);
    towards(sizeHeat_, penRow_ == 3, 0.14f);
    busyFor_ = loading_ || applying_ || reporting_ ? busyFor_ + dt : 0;
    towards(openingIn_, screen_ == Screen::Browse && loading_ && busyFor_ > 0.25f, 0.15f);
    tabHeat_.step(int(source_), dt);
    tileHeat_.step(listed_ ? selected_ : -1, dt);
    rowHeat_.step(row_, dt);
    layerHeat_.step(chosen_, dt);
    optionHeat_.step(layerRow_, dt);
    penHeat_.step(pen_, dt);
    colorHeat_.step(penColor_, dt);
    profileHeat_.step(profileFocus_, dt);
    moreHeat_.step(moreRow_, dt);
    scroll_.step(dt, 260);
    ringX_.step(dt, 700); ringY_.step(dt, 700);
    tabX_.step(dt, 600); tabW_.step(dt, 600);
    profileY_.step(dt, 700); profileScroll_.step(dt, 400);
    moreY_.to = float(moreRow_ * kMoreRowH); moreY_.step(dt, 700);
    rowY_.to = float(row_ * kRowH); rowY_.step(dt, 800);
    layerY_.to = float(layerRow_ * kRowH); layerY_.step(dt, 800);
    if (panel_ == Panel::Layers) stepList(dt);
    dropX_.step(dt, 800); dropY_.step(dt, 800); dropW_.step(dt, 800); dropH_.step(dt, 800);
    penX_.step(dt, 800); penY_.step(dt, 800); penW_.step(dt, 800); penH_.step(dt, 800);
    if (sheet_ == Sheet::Keyboard) keys_.step(dt);

    if (thumbs_.size() > 220) {  // forget the pictures not seen for longest, but none on screen
        std::vector<std::pair<uint64_t, std::string>> age;
        for (auto& t : thumbs_)
            if (*t.second.seen + 1 < frame_) age.push_back({*t.second.seen, t.first});
        std::sort(age.begin(), age.end());
        for (size_t i = 0; i < age.size() / 3; i++) thumbs_.erase(age[i].second);
    }
}

// ---- Browsing --------------------------------------------------------------

std::string App::keyOf(const Entry& e) {
    if (e.online) return "online|" + e.online->id;
    return e.path + "|" + std::to_string(e.size) + "|" + std::to_string(e.modified);
}

void App::go(Source s, const std::string& path) {
    if (!gridHeld_) {
        // The next listing slides in from where the person is heading.
        const bool on = s != source_ ? s > source_ : path.size() > path_[int(s)].size();
        gridFrom_ = on ? 56 : -56;
        gridHeld_ = true;
        gridSince_ = clock_;
    }
    if (s != source_ && (s == Source::Usb || s == Source::Internal)) checkThumbs(s);
    // What didn't open gets another chance.
    for (auto t = thumbs_.begin(); t != thumbs_.end();) t = t->second.failed ? thumbs_.erase(t) : std::next(t);
    source_ = s;
    path_[int(s)] = path;
    unread_.clear();
    list_ = Listing();
    listed_ = listing_ = false;
    selected_ = 0;
    scroll_.jump(0);
    if (s == Source::Wallhaven) {
        look_++;
        list_.entries = found_;
        list_.readable = true;
        showList(true);
    } else {
        refresh();
    }
}

bool App::canGoUp() const {
    const std::string& p = path_[int(source_)];
    return !p.empty() && p != soleDrive_;
}

void App::goUp() {
    std::string& p = path_[int(source_)];
    const Places& pl = svc_.places;
    if (!canGoUp()) return;
    bool root = p == pl.data || p == pl.screenshots || p == pl.inbox ||
                (p.compare(0, pl.usbPrefix.size(), pl.usbPrefix) == 0 && p.find('/', pl.usbPrefix.size()) == std::string::npos);
    size_t cut = p.rfind('/');
    std::string up = root || cut == std::string::npos ? "" : p.substr(0, cut);
    if (source_ == Source::Inbox && up == pl.inbox) up = "";
    go(source_, up);
}

void App::refresh() {
    listing_ = true;
    sinceList_ = 0;
    const int look = ++look_;
    const Source s = source_;
    const std::string path = path_[int(s)];
    const bool known = s == Source::Usb && listed_ && !path.empty();  // then it only matters whether the drive is still there
    auto result = std::make_shared<Listing>();
    auto l = lister_;
    jobs_.post(true, [=] {
        Lock hold(l->mutex);
        if (look == look_) *result = known ? l->lister.drivesFor(path) : l->lister.list(s, path);
    }, [=] {
        if (look != look_) return;  // the person has moved on
        listing_ = false;
        if (known) result->entries = list_.entries;
        gotListing(*result);
    });
}

void App::gotListing(const Listing& l) {
    std::string& path = path_[int(source_)];
    if (source_ == Source::Usb) {
        if (l.drives != drives_) checkThumbs(source_);
        drives_ = l.drives;
    }
    if (!l.readable && !path.empty()) {
        const std::string was = path;
        go(source_, "");
        if (source_ == Source::Usb) unread_ = was;
        return;
    }
    if (source_ == Source::Usb && path.empty()) {
        const std::string was = std::move(unread_);
        unread_.clear();
        if (!was.empty()) {
            const auto drive = std::find_if(l.entries.begin(), l.entries.end(), [&](const Entry& e) { return was.compare(0, e.path.size(), e.path) == 0; });
            say(drive == l.entries.end() ? "The USB drive was removed." : drive->path == was ? "This USB drive can't be read." : "This folder can't be read.");
        }
        // A single USB drive needs no choosing, unless it has just failed to open.
        soleDrive_.clear();
        if (l.entries.size() == 1 && list_.entries.empty() && l.entries[0].path != was) {
            soleDrive_ = l.entries[0].path;
            go(source_, soleDrive_);
            return;
        }
    }
    if (l.drives > 1) soleDrive_.clear();  // now there is a choice to go back to
    if (listed_ && l.entries == list_.entries) return;
    const bool first = !listed_;
    bool same = l.entries.size() == list_.entries.size();  // the same pictures, perhaps a little further along
    for (size_t i = 0; same && i < l.entries.size(); i++) same = l.entries[i].path == list_.entries[i].path;
    std::string keep;
    if (listed_ && selected_ < int(list_.entries.size())) keep = list_.entries[size_t(selected_)].name;
    list_ = l;
    if (!first && !same) grid_.change(clock_, 0, 0, 0.18f);
    if (!keep.empty()) remembered_[std::to_string(int(source_)) + path] = keep;
    showList(first);
}

// Puts the focus where it was the last time.
void App::showList(bool first) {
    listed_ = true;
    int found = -1;
    const auto it = remembered_.find(std::to_string(int(source_)) + path_[int(source_)]);
    for (size_t i = 0; it != remembered_.end() && i < list_.entries.size(); i++)
        if (list_.entries[i].name == it->second) { found = int(i); break; }
    selected_ = found >= 0 ? found : std::clamp(selected_, 0, std::max(0, int(list_.entries.size()) - 1));
    focusChanged();
    if (!first) return;
    grid_.change(clock_, gridHeld_ ? gridFrom_ : 0, 0, 0.24f);
    gridHeld_ = false;
    ringX_.jump(ringX_.to); ringY_.jump(ringY_.to); scroll_.jump(scroll_.to);
}

void App::focusChanged() {
    if (list_.entries.empty()) return;
    remembered_[std::to_string(int(source_)) + path_[int(source_)]] = list_.entries[size_t(selected_)].name;
    aimGrid();
}

// Where the focus ring and the scrolling should go.
void App::aimGrid() {
    int col = selected_ % kCols, row = selected_ / kCols;
    ringX_.to = float(kLeft_ + col * kPitch);
    ringY_.to = float(row * kPitch);
    int rows = (int(list_.entries.size()) + kCols - 1) / kCols;
    float want = scroll_.to;
    float top = float(row * kPitch), bottom = top + kTile + 40;
    if (top < want) want = top;
    if (bottom > want + kGridH) want = bottom - kGridH;
    float limit = std::max(0.0f, float(rows * kPitch - kGap + 40 - kGridH));
    scroll_.to = std::clamp(want, 0.0f, limit);
}

void App::browseInput(uint32_t press) {
    if (loading_) {
        if (press & kCircle) stopOpening();
        return;
    }
    int n = int(list_.entries.size()), before = selected_;
    if (press & kL1 && int(source_) > 0) { go(Source(int(source_) - 1), path_[int(source_) - 1]); return; }
    if (press & kR1 && int(source_) + 1 < int(Source::Count)) { go(Source(int(source_) + 1), path_[int(source_) + 1]); return; }
    if (n) {
        if (press & kLeft && selected_ % kCols) selected_--;
        if (press & kRight && selected_ % kCols < kCols - 1 && selected_ + 1 < n) selected_++;
        if (press & kUp && selected_ >= kCols) selected_ -= kCols;
        if (press & kDown) {
            if (selected_ + kCols < n) selected_ += kCols;
            else if (selected_ / kCols < (n - 1) / kCols) selected_ = n - 1;
        }
        if (selected_ != before) focusChanged();
        if (press & kCross) {
            const Entry e = list_.entries[size_t(selected_)];
            if (e.folder) go(source_, e.path);
            else if (!e.arriving) openPicture(e);
            return;
        }
    }
    if (source_ == Source::Wallhaven && press & (n ? kSquare : kSquare | kCross)) {
        keys_.open(words_);
        openSheet(Sheet::Keyboard);
        return;
    }
    if (press & kCircle) {
        if (canGoUp()) goUp();
        else if (picking_) { picking_ = false; show(Screen::Edit); }
        return;
    }
    if (picking_) return;
    if (press & kOptions) { moreRow_ = 0; moreY_.jump(0); openSheet(Sheet::More); return; }
    if (press & kTriangle && profiles_.size() > 1) { openProfiles(); return; }
    if (press & kSquare && canDelete()) { doomed_ = *focused(); openSheet(Sheet::Delete); }
}

// Only in the inbox: that folder belongs to this app.
bool App::canDelete() const {
    const Entry* e = focused();
    return source_ == Source::Inbox && !picking_ && e && !e->folder && !e->arriving;
}

void App::deletePicture() {
    applying_ = true;
    const std::string path = doomed_.path;
    auto gone = std::make_shared<bool>(false);
    jobs_.post(true, [=] { *gone = unlink(path.c_str()) == 0 || errno == ENOENT; }, [=] {
        applying_ = false;
        closeSheet();
        if (!*gone) { say("This picture can't be deleted."); return; }
        std::vector<Entry>& all = list_.entries;
        const auto it = std::find_if(all.begin(), all.end(), [&](const Entry& e) { return e.path == path; });
        if (it == all.end()) return;
        // On to the next one, or the last.
        grid_.change(clock_, 0, 0, 0.18f);
        if (it - all.begin() < selected_) selected_--;
        all.erase(it);
        selected_ = std::clamp(selected_, 0, std::max(0, int(all.size()) - 1));
        focusChanged();
        refresh();  // a look from before still had it
    });
}

// ---- Searching Wallhaven ---------------------------------------------------

void App::search(const std::string& words) {
    words_ = words;
    ticket_++;
    found_.clear();
    searchProblem_.clear();
    askPage_ = 1;
    askAfter_ = 0;
    asking_ = false;
    remembered_.erase(std::to_string(int(Source::Wallhaven)));
    foundChanged();
    askMore();
}

void App::askMore() {
    if (asking_ || !askPage_ || clock_ < askAfter_ || !svc_.fetch) return;
    asking_ = true;
    const int ticket = ticket_;
    Request q;
    q.url = searchUrl(words_, askPage_);
    q.limit = 4u << 20;
    auto r = std::make_shared<Reply>();
    auto fetch = svc_.fetch;
    net_.post(true, [=] { *r = fetch(q); }, [=] { gotAnswer(ticket, r); });
}

void App::gotAnswer(int ticket, const std::shared_ptr<Reply>& r) {
    if (ticket != ticket_) return;
    asking_ = false;
    std::vector<Found> got;
    bool more = false;
    if (r->status == 200 && readAnswer(std::string(r->body.begin(), r->body.end()), askPage_, got, more)) {
        askPage_ = more && !got.empty() ? askPage_ + 1 : 0;
    } else {
        searchProblem_ = r->status ? "Wallhaven isn't answering. Try again in a minute." : r->problem;
        if (found_.empty()) askPage_ = 0;
        askAfter_ = clock_ + 20;  // the rest of the results can wait a little
    }
    for (Found& f : got) {
        if (std::any_of(found_.begin(), found_.end(), [&](const Entry& e) { return e.online->id == f.id; })) continue;
        Entry e;  // these pictures have no names
        e.name = words_ + " " + std::to_string(found_.size() + 1);
        e.name[0] = char(toupper(static_cast<unsigned char>(e.name[0])));
        e.path = f.full;
        e.online = std::make_shared<Found>(std::move(f));
        found_.push_back(std::move(e));
    }
    foundChanged();
}

void App::foundChanged() {
    if (source_ != Source::Wallhaven || (found_.empty() && list_.entries.empty())) return;
    const bool fresh = found_.empty() || list_.entries.empty();
    list_.entries = found_;
    if (fresh) { selected_ = 0; scroll_.jump(0); showList(true); }
    else aimGrid();
}

// ---- Pictures --------------------------------------------------------------

// Fetches a picture and cuts it to fill w x h; null when that fails.
static ImagePtr fetched(const std::function<Reply(const Request&)>& fetch, const std::string& url, int w, int h) {
    Request q;
    q.url = url;
    q.limit = 8u << 20;
    const Reply r = fetch(q);
    Image full;
    if (r.status != 200 || decodeMemory(r.body.data(), r.body.size(), std::max(w, h) * 2, full) != DecodeError::None) return nullptr;
    return std::make_shared<Image>(coverCrop(full, w, h));
}

App::Thumb& App::thumb(const Entry& e) {
    const std::string key = keyOf(e);
    Thumb& t = thumbs_[key];
    if (!t.seen) { t.source = source_; t.seen = std::make_shared<std::atomic<uint64_t>>(0); }
    *t.seen = frame_.load();
    if (t.asked || e.arriving) return t;
    t.asked = true;
    struct Made { ImagePtr image; int64_t size, modified; bool skipped = false, same = false; };
    auto made = std::make_shared<Made>();
    made->size = t.image ? t.size : -1;
    made->modified = t.modified;
    auto seen = t.seen;
    const std::string path = e.path;
    const FoundPtr online = e.online;
    auto fetch = svc_.fetch;
    (online ? net_ : jobs_).post(false, [=] {
        if (*seen + 20 < frame_) { made->skipped = true; return; }  // out of sight again
        if (online) { made->image = fetched(fetch, online->small, kTile, kTile); return; }
        FileInfo now;
        if (!fileInfo(path, now)) return;
        made->same = made->size == int64_t(now.st_size) && made->modified == int64_t(now.st_mtime);
        made->size = int64_t(now.st_size);
        made->modified = int64_t(now.st_mtime);
        Image full;
        if (!made->same && decodeFile(path, 512, full) == DecodeError::None) made->image = std::make_shared<Image>(coverCrop(full, kTile, kTile));
    }, [=] {
        auto it = thumbs_.find(key);
        if (it == thumbs_.end() || it->second.seen != seen || made->same) return;
        Thumb& to = it->second;
        if (made->skipped) { to.asked = false; return; }
        to.image = made->image;
        to.failed = !made->image;
        to.size = made->size;
        to.modified = made->modified;
        to.born = clock_;
    });
    return t;
}

// Their files may have changed since: look before showing them any longer.
void App::checkThumbs(Source s) {
    for (auto& t : thumbs_) if (t.second.source == s) t.second.asked = false;
}

// ---- Profiles --------------------------------------------------------------

void App::loadProfiles() {
    uint32_t keep = profile() ? profile()->id : svc_.user;
    auto list = std::make_shared<std::vector<Profile>>();
    jobs_.post(true, [=] { *list = store_.profiles(); }, [=] { gotProfiles(std::move(*list), keep); });
}

void App::gotProfiles(std::vector<Profile> list, uint32_t keep) {
    profiles_ = std::move(list);
    profileIndex_ = 0;
    for (size_t i = 0; i < profiles_.size(); i++)
        if (profiles_[i].id == keep) profileIndex_ = int(i);
    if (profile()) loadAvatar(*profile());
}

void App::loadAvatar(const Profile& p) {
    auto a = std::make_shared<Avatar>();
    jobs_.post(true, [=] {
        Image full;
        if (!store_.currentAvatar(p, full)) return;
        a->small = std::make_shared<Image>(coverCrop(full, 80, 80));
        a->medium = std::make_shared<Image>(coverCrop(full, 260, 260));
    }, [=] { avatars_[p.id] = *a; });
}

ImagePtr App::avatarOf(const Profile* p, ImagePtr Avatar::*size) const {
    auto it = p ? avatars_.find(p->id) : avatars_.end();
    return it == avatars_.end() ? nullptr : it->second.*size;
}

void App::openProfiles() {
    openSheet(Sheet::Profiles);
    profileFocus_ = profileIndex_;
    aimProfiles(true);
    for (const Profile& p : profiles_)
        if (!avatars_.count(p.id)) loadAvatar(p);
}

void App::openPicture(const Entry& e) {
    const std::string last = !picking_ && picture_ ? pictureKey_ : "";
    const auto carryOn = [this] {  // where it was left
        panel_ = Panel::Main;
        show(Screen::Edit);
    };
    if (e.online && keyOf(e) == last) { carryOn(); return; }
    loading_ = true;
    const int ticket = ++openTicket_;
    openStop_ = std::make_shared<std::atomic<bool>>(false);
    openPercent_ = std::make_shared<std::atomic<int>>(-1);
    auto mips = std::make_shared<Mips>();
    auto err = std::make_shared<DecodeError>(DecodeError::None);
    auto problem = std::make_shared<std::string>();
    Request q;
    q.url = e.path;
    q.limit = 60u << 20;
    q.stop = openStop_;
    q.percent = openPercent_;
    auto fetch = svc_.fetch;
    auto entry = std::make_shared<Entry>(e);
    auto same = std::make_shared<bool>(false);
    (e.online ? net_ : jobs_).post(true, [=] {
        Image im;
        if (entry->online) {
            const Reply r = fetch(q);
            if (r.status != 200) { *problem = r.status ? "This picture isn't available any more." : r.problem; return; }
            *err = decodeMemory(r.body.data(), r.body.size(), 2048, im);
        } else {
            // Another file may have its name by now.
            FileInfo now;
            if (fileInfo(entry->path, now)) { entry->size = int64_t(now.st_size); entry->modified = int64_t(now.st_mtime); }
            if (keyOf(*entry) == last) { *same = true; return; }
            *err = decodeFile(entry->path, 2048, im);
        }
        if (*err == DecodeError::None) *mips = buildMips(im);
    }, [=] {
        if (ticket != openTicket_) return;  // cancelled
        loading_ = false;
        if (*same) { carryOn(); return; }
        if (!problem->empty()) { say(*problem); return; }
        if (*err != DecodeError::None) { say(describe(*err)); return; }
        gotPicture(*entry, mips);
    });
}

void App::stopOpening() {
    if (openStop_) *openStop_ = true;
    openTicket_++;
    loading_ = false;
}

void App::preparePreview() {
    if (loading_) return;
    penUp();
    loading_ = true;
    if (sceneWanted_ >= 0) { previewWaits_ = true; return; }  // goes on once that background is there
    auto pic = picture_;
    const Edit e = previewed_ = edit_;
    auto out = std::make_shared<std::vector<ImagePtr>>(4);
    jobs_.post(true, [=] {
        std::vector<Image> made = renderAvatars(*pic, e, {440, 260, 128, 64});
        for (size_t i = 0; i < 4; i++) (*out)[i] = std::make_shared<Image>(std::move(made[i]));
    }, [=] {
        loading_ = false;
        for (int i = 0; i < 4; i++) result_[i] = (*out)[size_t(i)];
        show(Screen::Preview);
    });
}

// ---- Applying --------------------------------------------------------------

void App::previewInput(uint32_t press) {
    if (applying_) return;
    if (press & kCircle) { show(Screen::Edit); return; }
    if (press & kTriangle && profiles_.size() > 1) openProfiles();
    if (press & kCross) applyAvatar();
}

void App::applyAvatar() {
    if (!profile()) { say("No profile found."); return; }
    applying_ = true;
    Profile p = *profile();
    auto pic = picture_;
    Edit e = previewed_;
    auto err = std::make_shared<StoreError>(StoreError::None);
    jobs_.post(true, [=] { *err = store_.apply(p, *pic, e); }, [=] {
        applying_ = false;
        applied_ = *err == StoreError::None;
        doneTitle_ = applied_ ? "Avatar set for " + p.name : "The avatar was not set";
        doneText_ = applied_ ? "If the old one still shows, sign out and back in." : describe(*err);
        loadProfiles();
        show(Screen::Done);
    });
}

void App::restoreAvatar() {
    applying_ = true;
    Profile p = *profile();
    auto err = std::make_shared<StoreError>(StoreError::None);
    jobs_.post(true, [=] { *err = store_.restore(p); }, [=] {
        applying_ = false;
        closeSheet();
        loadProfiles();
        say(*err == StoreError::None ? "Original avatar restored." : describe(*err));
    });
}

void App::aimProfiles(bool jump) {
    const int shown = std::min(5, int(profiles_.size()));
    profileScroll_.to = float(std::clamp(profileFocus_ - shown / 2, 0, int(profiles_.size()) - shown) * kProfileRowH);
    profileY_.to = float(profileFocus_ * kProfileRowH);
    if (jump) { profileScroll_.jump(profileScroll_.to); profileY_.jump(profileY_.to); }
}

std::vector<App::More> App::moreRows() const {
    std::vector<More> rows;
    if (profile() && profile()->canRestore) rows.push_back(More::Restore);
    if (svc_.menuReport) rows.push_back(More::Report);
    return rows;
}

void App::sheetInput(uint32_t press) {
    if (applying_ || reporting_) return;
    if (sheet_ == Sheet::Keyboard) {
        const Keyboard::Result r = keys_.input(press);
        if (r == Keyboard::Result::Typing) return;
        closeSheet();
        if (r == Keyboard::Result::Done && !keys_.trimmed().empty()) search(keys_.trimmed());
        return;
    }
    if (press & kCircle) { closeSheet(); return; }
    switch (sheet_) {
        case Sheet::Profiles:
            if (press & kUp && profileFocus_ > 0) profileFocus_--;
            if (press & kDown && profileFocus_ + 1 < int(profiles_.size())) profileFocus_++;
            aimProfiles(false);
            if (press & kCross) { profileIndex_ = profileFocus_; closeSheet(); loadAvatar(*profile()); }
            break;
        case Sheet::More: {
            const std::vector<More> rows = moreRows();
            if (press & kUp && moreRow_ > 0) moreRow_--;
            if (press & kDown && moreRow_ + 1 < int(rows.size())) moreRow_++;
            if (!(press & kCross) || moreRow_ >= int(rows.size())) break;
            if (rows[size_t(moreRow_)] == More::Restore) { openSheet(Sheet::Restore); break; }
            reporting_ = true;
            auto text = std::make_shared<std::string>();
            jobs_.post(true, [=] { *text = svc_.menuReport(); }, [=] {
                reporting_ = false;
                closeSheet();
                say(*text);
            });
            break;
        }
        case Sheet::Restore:
            if (press & kCross) restoreAvatar();
            break;
        case Sheet::Delete:
            if (press & kCross) deletePicture();
            break;
        case Sheet::Keyboard: case Sheet::None: break;
    }
}

}  // namespace av
