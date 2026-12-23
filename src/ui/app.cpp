#include "app.h"

#include <algorithm>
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
    askAddress();
    go(Source::Inbox, "");
}
App::~App() {
    if (cutStop_) *cutStop_ = true;
    if (openStop_) *openStop_ = true;
    if (sharpStop_) *sharpStop_ = true;
}

void App::say(const std::string& s) {
    // A message that is already up changes its words; it doesn't come in again.
    if (toastAge_ < 3.75f && s != toast_) toasts_.change(clock_, 0, 0, 0.16f, true);
    toastAge_ = toastAge_ < 3.75f ? std::min(toastAge_, 0.14f) : 0;
    toast_ = s;
}
void App::show(Screen s) {
    const int way = int(s) > int(screen_) ? 1 : -1;
    if (s != screen_) screens_.change(clock_, way * 56, 0, 0.24f);
    if (s == Screen::Browse) sinceList_ = 2;  // read the folder again now: there may be a new cutout in it
    screen_ = s;
    screenAge_ = 0;
}
void App::openSheet(Sheet s) {
    sheets_.change(clock_, 0, 26, 0.2f);
    sheetBar_.clear();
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
    screenAge_ += dt; toastAge_ += dt; focusAge_ += dt; sinceEdit_ += dt;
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
        sinceAddress_ += dt;
        if (source_ != Source::Online && sinceList_ > 1.0f && !listing_) refresh();
        if (sinceAddress_ > 5) askAddress();
        if (focusAge_ > 0.09f && listed_) { askPortrait(); describeFocus(); }
        if (focusAge_ > 0.6f && listed_ && !loading_) sharpenPortrait();
        if (gridHeld_ && clock_ - gridSince_ > 0.4) {  // slow to answer: don't show the last folder for long
            grid_.change(clock_, 0, 0, 0.2f);
            gridHeld_ = false;
        }
        if (source_ == Source::Online && listed_ && selected_ / kCols + 3 > (int(list_.entries.size()) - 1) / kCols) askMore();
    }
    if (screen_ == Screen::Edit) renderView();

    const auto towards = [dt](float& v, bool on, float seconds) { v = std::clamp(v + (on ? dt : -dt) / seconds, 0.0f, 1.0f); };
    towards(shade_, sheet_ != Sheet::None, 0.18f);
    towards(advancedIn_, advanced_, 0.2f);
    towards(outline_, (panel_ == Panel::Layers || panel_ == Panel::Layer) && chosenLayer(), 0.15f);
    towards(cursorIn_, panel_ == Panel::Draw, 0.15f);
    towards(sizeHeat_, penRow_ == 3, 0.14f);
    busyFor_ = loading_ || applying_ || reporting_ ? busyFor_ + dt : 0;
    tabHeat_.step(int(source_), dt);
    tileHeat_.step(listed_ ? selected_ : -1, dt);
    rowHeat_.step(row_, dt);
    layerHeat_.step(chosen_, dt);
    optionHeat_.step(layerRow_, dt);
    penHeat_.step(pen_, dt);
    colorHeat_.step(penColor_, dt);
    profileHeat_.step(profileFocus_, dt);
    searchHeat_.step(searchIn_, dt);
    searchX_.step(dt, 600); searchW_.step(dt, 600);
    scroll_.step(dt, 260);
    ringX_.step(dt, 700); ringY_.step(dt, 700);
    tabX_.step(dt, 600); tabW_.step(dt, 600);
    profileY_.step(dt, 700); profileScroll_.step(dt, 400);
    rowY_.to = float(row_ * kRowH); rowY_.step(dt, 800);
    layerY_.to = float(layerRow_ * kRowH); layerY_.step(dt, 800);
    if (panel_ == Panel::Layers) stepList(dt);
    dropX_.step(dt, 800); dropY_.step(dt, 800); dropW_.step(dt, 800); dropH_.step(dt, 800);
    penX_.step(dt, 800); penY_.step(dt, 800); penW_.step(dt, 800); penH_.step(dt, 800);
    if (sheet_ == Sheet::Keyboard) keys_.step(dt);

    if (thumbs_.size() > 220) {  // forget the pictures not seen for longest
        std::vector<std::pair<uint64_t, std::string>> age;
        for (auto& t : thumbs_)
            if (t.second.image || t.second.failed) age.push_back({t.second.used, t.first});
        std::sort(age.begin(), age.end());
        for (size_t i = 0; i < age.size() / 3; i++) thumbs_.erase(age[i].second);
    }
}

void App::askAddress() {
    sinceAddress_ = 0;
    if (!svc_.address) return;
    auto got = std::make_shared<std::string>();
    jobs_.post(true, [=] { *got = svc_.address(); }, [=] { address_ = *got; });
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
    source_ = s;
    path_[int(s)] = path;
    list_ = Listing();
    listed_ = false;
    selected_ = 0;
    scroll_.jump(0);
    visit_++;
    if (s == Source::Online) {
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
    int visit = visit_;
    Source s = source_;
    std::string path = path_[int(s)];
    auto result = std::make_shared<Listing>();
    auto l = lister_;
    jobs_.post(true, [=] { Lock hold(l->mutex); *result = l->lister.list(s, path); },
               [=] { listing_ = false; gotListing(visit, *result); });
}

void App::gotListing(int visit, const Listing& l) {
    if (visit != visit_) { if (source_ != Source::Online) refresh(); return; }
    std::string& path = path_[int(source_)];
    if (!l.readable && !path.empty()) {
        if (source_ == Source::Usb) say("The USB drive was removed.");
        go(source_, "");
        return;
    }
    // A single USB drive needs no choosing.
    if (source_ == Source::Usb && path.empty()) {
        soleDrive_.clear();
        if (l.entries.size() == 1 && list_.entries.empty()) {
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
    focusAge_ = 0;
    if (sharpStop_) *sharpStop_ = true;  // that one isn't wanted any more
    if (list_.entries.empty()) return;
    remembered_[std::to_string(int(source_)) + path_[int(source_)]] = list_.entries[size_t(selected_)].name;
    aimGrid();
}

// Where the focus ring and the scrolling should go.
void App::aimGrid() {
    int col = selected_ % kCols, row = selected_ / kCols;
    ringX_.to = float(kGridX + col * kPitch);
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
    const bool online = source_ == Source::Online;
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
            if (e.folder) { go(source_, e.path); return; }
            if (e.arriving) say("This picture is still being received.");
            else openPicture(e);
            return;
        }
    }
    if (online && press & (n ? kSquare : kSquare | kCross)) {
        keys_.open(words_);
        openSheet(Sheet::Keyboard);
        return;
    }
    if (press & kCircle) {
        if (canGoUp()) goUp();
        else if (picking_) { picking_ = false; show(Screen::Edit); }
        return;
    }
    if (press & kOptions) { openSheet(Sheet::More); reportText_.clear(); return; }
    if (picking_) return;
    if (press & kTriangle && profiles_.size() > 1) { openProfiles(); return; }
    if (press & kSquare && profile()) {
        if (profile()->canRestore) openSheet(Sheet::Restore);
        else say("Nothing to restore: this profile still has its original avatar.");
    }
}

// ---- Searching online ------------------------------------------------------

void App::search(const std::string& words) {
    words_ = words;
    foundIn_ = searchIn_;
    searched_ = true;
    ticket_++;
    found_.clear();
    searchProblem_.clear();
    askService_ = foundIn_ ? int(Service::PsnAvatars) : 0;
    askPage_ = 1;
    asking_ = false;
    remembered_.erase(std::to_string(int(Source::Online)));
    visit_++;  // thumbnails of the last search aren't needed any more
    onlineChanged();
    askMore();
}

void App::askMore() {
    if (asking_ || !searched_ || !svc_.fetch || askService_ > int(foundIn_ ? Service::PsnAvatars : Service::Openverse)) return;
    asking_ = true;
    const int ticket = ticket_;
    const Service s = Service(askService_);
    Request q;
    q.url = searchUrl(s, words_, askPage_);
    q.limit = 4u << 20;
    auto r = std::make_shared<Reply>();
    auto fetch = svc_.fetch;
    net_.post(true, [=] { *r = fetch(q); }, [=] { gotAnswer(ticket, s, r); });
}

void App::gotAnswer(int ticket, Service s, const std::shared_ptr<Reply>& r) {
    if (ticket != ticket_) return;
    asking_ = false;
    std::vector<Found> got;
    bool more = false;
    if (r->status != 200 || !readAnswer(s, std::string(r->body.begin(), r->body.end()), askPage_, got, more)) {
        if (searchProblem_.empty()) searchProblem_ = r->status ? std::string(serviceName(s)) + " isn't answering right now. Try again in a minute." : r->problem;
        got.clear();
    }
    for (Found& f : got) {
        if (std::any_of(found_.begin(), found_.end(), [&](const Entry& e) { return e.online->id == f.id; })) continue;
        Entry e;
        if (f.title.empty()) {  // some services name nothing
            f.title = words_ + " " + std::to_string(found_.size() + 1);
            f.title[0] = char(toupper(static_cast<unsigned char>(f.title[0])));
        }
        e.name = f.title;
        e.path = f.full;
        e.size = f.bytes;
        e.online = std::make_shared<Found>(std::move(f));
        found_.push_back(std::move(e));
    }
    if (more && !got.empty()) askPage_++;
    else { askService_++; askPage_ = 1; }
    onlineChanged();
    if (found_.size() < 12) askMore();  // little here: ask the next service too
}

void App::onlineChanged() {
    if (source_ != Source::Online) return;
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
    std::string key = keyOf(e);
    Thumb& t = thumbs_[key];
    t.used = frame_;
    if (!t.asked && !e.arriving) {
        t.asked = true;
        auto img = std::make_shared<ImagePtr>();
        int visit = visit_;
        auto skipped = std::make_shared<bool>(false);
        std::string path = e.path;
        FoundPtr online = e.online;
        auto fetch = svc_.fetch;
        (online ? net_ : jobs_).post(false, [=] {
            if (visit != visit_) { *skipped = true; return; }  // the person has moved on
            if (online) { *img = fetched(fetch, online->small, kTile, kTile); return; }
            Image full;
            if (decodeFile(path, 512, full) == DecodeError::None) *img = std::make_shared<Image>(coverCrop(full, kTile, kTile));
        }, [=] {
            auto it = thumbs_.find(key);
            if (it == thumbs_.end()) return;
            if (*skipped) { it->second.asked = false; return; }
            it->second.failed = !*img;
            it->second.image = *img;
            it->second.born = clock_;
        });
    }
    return t;
}

// The large portrait tries on whatever has the focus.
void App::askPortrait() {
    const Entry* e = focused();
    portraitBlank_ = e && !e->folder;
    if (!e || e->folder || e->arriving) {
        portraitWanted_.clear();
        portrait_ = e && e->arriving ? nullptr : avatarOf(profile(), &Avatar::large);
        return;
    }
    std::string key = keyOf(*e);
    auto have = portraits_.find(key);
    if (have != portraits_.end()) {
        portrait_ = have->second;
        return;
    }
    if (portraitWanted_ == key) return;
    portraitWanted_ = key;
    if (portraits_.size() > 16) portraits_.clear();
    auto img = std::make_shared<ImagePtr>();
    std::string path = e->path;
    FoundPtr online = e->online;
    auto fetch = svc_.fetch;
    (online ? net_ : jobs_).post(true, [=] {
        if (online) { *img = fetched(fetch, online->medium, kPortrait, kPortrait); return; }
        Image full;
        if (decodeFile(path, 1024, full) == DecodeError::None) *img = std::make_shared<Image>(coverCrop(full, kPortrait, kPortrait));
    }, [=] { portraits_[key] = *img; });
}

// Some services' previews are small. Once the person stays on a picture, the
// portrait gets the picture itself, which also makes opening it instant.
void App::sharpenPortrait() {
    const Entry* e = focused();
    if (!e || !e->online || !e->online->rough || e->online->bytes > (8 << 20)) return;
    const std::string key = keyOf(*e);
    if (sharpWanted_ == key || !portraits_.count(key)) return;
    sharpWanted_ = key;
    sharpStop_ = std::make_shared<std::atomic<bool>>(false);
    Request q;
    q.url = e->online->full;
    q.limit = 12u << 20;
    q.stop = sharpStop_;
    auto stop = sharpStop_;
    auto fetch = svc_.fetch;
    auto img = std::make_shared<ImagePtr>();
    net_.post(true, [=] {
        if (*stop) return;
        const Reply r = fetch(q);
        Image full;
        if (r.status == 200 && !*stop && decodeMemory(r.body.data(), r.body.size(), 1024, full) == DecodeError::None) *img = std::make_shared<Image>(coverCrop(full, kPortrait, kPortrait));
    }, [=] {
        if (*img) portraits_[key] = *img;
        else if (sharpWanted_ == key) sharpWanted_.clear();  // to be tried again
    });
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
        a->large = std::make_shared<Image>(coverCrop(full, kPortrait, kPortrait));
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

bool App::cannotOpen(const Entry& e) const {
    auto it = thumbs_.find(keyOf(e));
    return !e.online && it != thumbs_.end() && it->second.failed;
}

void App::openPicture(const Entry& e) {
    if (!picking_ && picture_ && keyOf(e) == pictureKey_) {  // carry on where it was left
        panel_ = Panel::Main;
        show(Screen::Edit);
        return;
    }
    loading_ = true;
    if (sharpStop_) *sharpStop_ = true;  // it would be the same download twice
    const int ticket = ++opening_;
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
    const Entry entry = e;
    (e.online ? net_ : jobs_).post(true, [=] {
        Image im;
        if (entry.online) {
            const Reply r = fetch(q);
            if (r.status != 200) { *problem = r.status ? "This picture isn't available any more. Try another one." : r.problem; return; }
            *err = decodeMemory(r.body.data(), r.body.size(), 2048, im);
        } else {
            *err = decodeFile(entry.path, 2048, im);
        }
        if (*err == DecodeError::None) *mips = buildMips(im);
    }, [=] {
        if (ticket != opening_) return;  // cancelled
        loading_ = false;
        const bool sony = entry.online && entry.online->id.compare(0, 4, "psn/") == 0;
        if (!problem->empty()) { say(sony ? "This avatar is on PlayStation's own servers, and this PS4 can't reach them. Blocking updates can cause that." : *problem); return; }
        if (*err != DecodeError::None) { say(describe(*err)); return; }
        gotPicture(entry, mips);
    });
}

void App::stopOpening() {
    if (openStop_) *openStop_ = true;
    opening_++;
    loading_ = false;
    if (const Entry* e = focused()) sharpWanted_ = keyOf(*e);  // not wanted for the portrait either
}

void App::preparePreview() {
    if (loading_) return;
    penUp();
    loading_ = true;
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
    if (!profile()) { say("No profile was found on this console."); return; }
    applying_ = true;
    Profile p = *profile();
    auto pic = picture_;
    Edit e = previewed_;
    auto err = std::make_shared<StoreError>(StoreError::None);
    jobs_.post(true, [=] { *err = store_.apply(p, *pic, e); }, [=] {
        applying_ = false;
        applied_ = *err == StoreError::None;
        doneTitle_ = applied_ ? "Avatar set for " + p.name : "The avatar was not set";
        doneText_ = applied_ ? "If your old avatar still shows, sign out of this profile and back in, or restart the PS4." : describe(*err);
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
        say(*err == StoreError::None ? "Original avatar restored. Sign out and back in if it doesn't show." : describe(*err));
    });
}

void App::aimProfiles(bool jump) {
    const int shown = std::min(5, int(profiles_.size()));
    profileScroll_.to = float(std::clamp(profileFocus_ - shown / 2, 0, int(profiles_.size()) - shown) * kProfileRowH);
    profileY_.to = float(profileFocus_ * kProfileRowH);
    if (jump) { profileScroll_.jump(profileScroll_.to); profileY_.jump(profileY_.to); }
}

void App::sheetInput(uint32_t press) {
    if (applying_ || reporting_) return;
    if (sheet_ == Sheet::Keyboard) {
        if (press & kL1) searchIn_ = 0;
        if (press & kR1) searchIn_ = 1;
        const Keyboard::Result r = keys_.input(press);
        if (r == Keyboard::Result::Typing) return;
        closeSheet();
        // There are few enough free PSN avatars to look through them all.
        if (r == Keyboard::Result::Done && (searchIn_ || !keys_.trimmed().empty())) search(keys_.trimmed());
        return;
    }
    if (press & kCircle) { closeSheet(); return; }
    switch (sheet_) {
        case Sheet::Profiles:
            if (press & kUp && profileFocus_ > 0) profileFocus_--;
            if (press & kDown && profileFocus_ + 1 < int(profiles_.size())) profileFocus_++;
            aimProfiles(false);
            if (press & kCross) { profileIndex_ = profileFocus_; closeSheet(); loadAvatar(*profile()); focusAge_ = 0; }
            break;
        case Sheet::Restore:
            if (press & kCross) restoreAvatar();
            break;
        case Sheet::More:
            if (press & kCross && svc_.menuReport) {
                reporting_ = true;
                moreText_.change(clock_, 0, 0, 0.16f);
                auto text = std::make_shared<std::string>();
                jobs_.post(true, [=] { *text = svc_.menuReport(); }, [=] {
                    reporting_ = false;
                    reportText_ = *text;
                    moreText_.change(clock_, 0, 0, 0.16f);
                });
            }
            break;
        case Sheet::Keyboard: case Sheet::None: break;
    }
}

}  // namespace av
