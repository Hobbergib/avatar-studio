#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include "layout.h"

namespace av {

void Glide::step(float dt, float k) {
    // Critically damped spring, in small steps so a slow frame can't upset it.
    for (int i = 0; i < 4; i++) {
        float h = dt / 4;
        speed += (-k * (at - to) - 2 * std::sqrt(k) * speed) * h;
        at += speed * h;
    }
    if (std::fabs(at - to) < 0.4f && std::fabs(speed) < 8) { at = to; speed = 0; }
}

App::App(Services s, Fonts& fonts, Pool& pool)
    : svc_(std::move(s)), fonts_(fonts), pool_(pool), store_(svc_.store), lister_(std::make_shared<SharedLister>(svc_.places)), jobs_(2) {
    room_ = paintRoom(pool_);
    if (!svc_.access) { screen_ = Screen::NoAccess; return; }
    makeFolders(svc_.places.inbox);
    gotProfiles(store_.profiles(), svc_.user);
    askAddress();
    go(Source::Inbox, "");
}

void App::say(const std::string& s) { toast_ = s; toastAge_ = 0; }
void App::show(Screen s) { screen_ = s; screenAge_ = 0; }

// ---- Every frame -----------------------------------------------------------

void App::tick(float dt, const Pad& pad) {
    dt = std::min(dt, 0.05f);
    clock_ += dt;
    frame_++;
    screenAge_ += dt; sheetAge_ += dt; toastAge_ += dt; portraitAge_ += dt; focusAge_ += dt; sinceEdit_ += dt;
    jobs_.collect();

    uint32_t held = pad.held;
    if (screen_ != Screen::Edit || sheet_ != Sheet::None) {  // the left stick also moves the focus
        if (pad.lx < -0.55f) held |= kLeft;
        if (pad.lx > 0.55f) held |= kRight;
        if (pad.ly < -0.55f) held |= kUp;
        if (pad.ly > 0.55f) held |= kDown;
    }
    uint32_t press = held & ~last_;
    const uint32_t arrows = kUp | kDown | kLeft | kRight;
    if (press & arrows) {
        repeating_ = press & arrows;
        repeatIn_ = 0.36f;
        holdTime_ = 0;
    } else if (repeating_ && (held & repeating_)) {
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
    last_ = held;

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
        if (sinceList_ > 1.0f && !listing_) refresh();
        if (sinceAddress_ > 5) askAddress();
        if (focusAge_ > 0.09f) askPortrait();
    }
    if (screen_ == Screen::Edit) renderView();
    scroll_.step(dt, 260);
    ringX_.step(dt, 700); ringY_.step(dt, 700);
    tabX_.step(dt, 600); tabW_.step(dt, 600);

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
    return e.path + "|" + std::to_string(e.size) + "|" + std::to_string(e.modified);
}

void App::go(Source s, const std::string& path) {
    source_ = s;
    path_[int(s)] = path;
    list_ = Listing();
    listed_ = false;
    selected_ = 0;
    scroll_.jump(0);
    visit_++;
    refresh();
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
    if (visit != visit_) { refresh(); return; }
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
    std::string keep;
    if (listed_ && selected_ < int(list_.entries.size())) keep = list_.entries[size_t(selected_)].name;
    else {
        auto it = remembered_.find(std::to_string(int(source_)) + path);
        if (it != remembered_.end()) keep = it->second;
    }
    bool first = !listed_;
    list_ = l;
    listed_ = true;
    int found = -1;
    for (size_t i = 0; i < list_.entries.size(); i++)
        if (list_.entries[i].name == keep) found = int(i);
    selected_ = found >= 0 ? found : std::clamp(selected_, 0, std::max(0, int(list_.entries.size()) - 1));
    focusChanged();
    if (first) { ringX_.at = ringX_.to; ringY_.at = ringY_.to; scroll_.at = scroll_.to; }
}

void App::focusChanged() {
    focusAge_ = 0;
    if (list_.entries.empty()) return;
    remembered_[std::to_string(int(source_)) + path_[int(source_)]] = list_.entries[size_t(selected_)].name;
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
    if (loading_) return;
    int n = int(list_.entries.size()), before = selected_;
    if (press & kL1 && source_ != Source::Inbox) { go(Source(int(source_) - 1), path_[int(source_) - 1]); return; }
    if (press & kR1 && source_ != Source::Internal) { go(Source(int(source_) + 1), path_[int(source_) + 1]); return; }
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
        }
    }
    if (press & kCircle) goUp();
    if (press & kTriangle && profiles_.size() > 1) openProfiles();
    if (press & kSquare && profile()) {
        if (profile()->canRestore) { sheet_ = Sheet::Restore; sheetAge_ = 0; }
        else say("Nothing to restore: this profile still has its original avatar.");
    }
    if (press & kOptions) { sheet_ = Sheet::More; sheetAge_ = 0; reportText_.clear(); }
}

App::Thumb& App::thumb(const Entry& e) {
    std::string key = keyOf(e);
    Thumb& t = thumbs_[key];
    t.used = frame_;
    if (!t.asked && !e.arriving) {
        t.asked = true;
        auto img = std::make_shared<Image>();
        int visit = visit_;
        auto skipped = std::make_shared<bool>(false);
        std::string path = e.path;
        jobs_.post(false, [=] {
            if (visit != visit_) { *skipped = true; return; }  // the person has moved on
            Image full;
            if (decodeFile(path, 512, full) == DecodeError::None) *img = coverCrop(full, kTile, kTile);
        }, [=] {
            auto it = thumbs_.find(key);
            if (it == thumbs_.end()) return;
            if (*skipped) it->second.asked = false;
            else if (img->empty()) it->second.failed = true;
            else it->second.image = img;
        });
    }
    return t;
}

void App::setPortrait(ImagePtr p) {
    if (p == portrait_) return;
    portraitBefore_ = portrait_;
    portrait_ = std::move(p);
    portraitAge_ = 0;
}

// The large portrait tries on whatever has the focus.
void App::askPortrait() {
    const Entry* e = focused();
    if (!e || e->folder || e->arriving) {
        portraitWanted_.clear();
        setPortrait(avatarOf(profile(), &Avatar::large));
        return;
    }
    std::string key = keyOf(*e);
    auto have = portraits_.find(key);
    if (have != portraits_.end()) {
        setPortrait(have->second);
        return;
    }
    if (portraitWanted_ == key) return;
    portraitWanted_ = key;
    if (portraits_.size() > 16) portraits_.clear();
    auto img = std::make_shared<Image>();
    std::string path = e->path;
    jobs_.post(true, [=] { Image full; if (decodeFile(path, 1024, full) == DecodeError::None) *img = coverCrop(full, kPortrait, kPortrait); },
               [=] { portraits_[key] = img->empty() ? nullptr : img; });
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
    sheet_ = Sheet::Profiles;
    sheetAge_ = 0;
    profileFocus_ = profileIndex_;
    for (const Profile& p : profiles_)
        if (!avatars_.count(p.id)) loadAvatar(p);
}

bool App::cannotOpen(const Entry& e) const {
    auto it = thumbs_.find(keyOf(e));
    return it != thumbs_.end() && it->second.failed;
}

void App::openPicture(const Entry& e) {
    loading_ = true;
    auto mips = std::make_shared<Mips>();
    auto err = std::make_shared<DecodeError>(DecodeError::None);
    std::string path = e.path, name = e.name;
    jobs_.post(true, [=] {
        Image im;
        *err = decodeFile(path, 2048, im);
        if (*err == DecodeError::None) *mips = buildMips(im);
    }, [=] {
        loading_ = false;
        if (*err != DecodeError::None) { say(describe(*err)); return; }
        picture_ = mips;
        pictureName_ = name;
        edit_ = Edit();
        clampView(*picture_, edit_);
        start_ = edit_;
        undo_.clear();
        row_ = 0;
        viewStale_ = true;
        show(Screen::Edit);
    });
}

// ---- Editing ---------------------------------------------------------------

void App::pushUndo(bool burst) {
    // A held button or a stick movement is undone as one step.
    if (!(burst && sinceEdit_ < 0.7f && !undo_.empty())) {
        undo_.push_back(edit_);
        if (undo_.size() > 100) undo_.erase(undo_.begin());
    }
    sinceEdit_ = 0;
}

void App::adjustRow(int dir) {
    Edit before = edit_;
    auto slider = [&](int& v) { v = std::clamp(v + dir * 5, -100, 100); };
    switch (EditRow(row_)) {
        case EditRow::Turn: dir > 0 ? turnRight(*picture_, edit_) : turnLeft(*picture_, edit_); break;
        case EditRow::Mirror: flip(edit_); break;
        case EditRow::Brightness: slider(edit_.brightness); break;
        case EditRow::Contrast: slider(edit_.contrast); break;
        case EditRow::Saturation: slider(edit_.saturation); break;
        case EditRow::BlackWhite: edit_.blackWhite = !edit_.blackWhite; break;
        case EditRow::Shape: edit_.shape = Shape(std::clamp(int(edit_.shape) + dir, 0, 2)); break;
        case EditRow::Backdrop: edit_.backdrop = std::clamp(edit_.backdrop + dir, 0, kBackdropCount - 1); break;
        case EditRow::Count: break;
    }
    if (edit_ != before) {
        std::swap(edit_, before);
        pushUndo(holdTime_ > 0);
        std::swap(edit_, before);
    }
}

void App::editInput(uint32_t press, const Pad& pad, float dt) {
    if (loading_) return;
    if (press & kUp && row_ > 0) { row_--; sinceEdit_ = 9; }
    if (press & kDown && row_ < int(EditRow::Count) - 1) { row_++; sinceEdit_ = 9; }
    if (press & kLeft) adjustRow(-1);
    if (press & kRight) adjustRow(1);

    bool moving = pad.lx || pad.ly || pad.ry;
    if (moving) {
        Edit before = edit_;
        // Squared response: gentle near the centre, quick at the rim.
        auto curve = [](float v) { return v * std::fabs(v); };
        zoomBy(*picture_, edit_, std::exp(double(-curve(pad.ry)) * 1.6 * dt));
        pan(*picture_, edit_, double(curve(pad.lx)) * 1.1 * dt, double(curve(pad.ly)) * 1.1 * dt);
        if (edit_ != before && !gesture_) {
            std::swap(edit_, before);
            pushUndo(false);
            std::swap(edit_, before);
            gesture_ = true;
        }
    } else {
        gesture_ = false;
    }

    if (press & kSquare) {
        if (undo_.empty()) say("Nothing to undo.");
        else { edit_ = undo_.back(); undo_.pop_back(); sinceEdit_ = 9; }
    }
    if (press & kTriangle && edit_ != start_) { pushUndo(false); edit_ = start_; sinceEdit_ = 9; }
    if (press & kCircle) { show(Screen::Browse); return; }
    if (press & kCross) preparePreview();
}

void App::renderView() {
    const bool moved = viewStale_ || viewOf_ != edit_;
    if (!picture_ || (!moved && !viewDraft_)) return;
    std::shared_ptr<Image> v;
    for (auto& s : views_) {  // reuse a buffer nobody is showing
        if (!s) s = std::make_shared<Image>(kView, kView);
        if (s != view_ && s.use_count() == 1) { v = s; break; }
    }
    if (!v) v = std::make_shared<Image>(kView, kView);
    v->opaque = true;
    viewDraft_ = moved && !viewStale_ && fullCost_ > draftAbove;
    constexpr int kBands = 19, kHalf = kView / 2;
    const double start = svc_.millis();
    if (viewDraft_) {
        half_.resize(size_t(kHalf) * kHalf);
        pool_.run(kBands, [&](int i) {
            const int a = kHalf * i / kBands, b = kHalf * (i + 1) / kBands;
            renderEditing(*picture_, edit_, kHalf, a, b, half_.data());
            for (int y = a; y < b; y++) {
                const Pixel* s = half_.data() + size_t(y) * kHalf;
                Pixel* d = v->row(y * 2);
                for (int x = 0; x < kHalf; x++) d[x * 2] = d[x * 2 + 1] = s[x];
                memcpy(d + kView, d, kView * sizeof(Pixel));
            }
        });
    } else {
        pool_.run(kBands, [&](int i) {
            renderEditing(*picture_, edit_, kView, kView * i / kBands, kView * (i + 1) / kBands, v->px.data());
        });
        fullCost_ = float(svc_.millis() - start);
    }
    v->touch();
    view_ = v;
    viewOf_ = edit_;
    viewStale_ = false;
}

void App::preparePreview() {
    loading_ = true;
    auto pic = picture_;
    Edit e = edit_;
    auto out = std::make_shared<std::vector<ImagePtr>>(4);
    jobs_.post(true, [=] {
        const int sizes[] = {440, 260, 128, 64};
        for (int i = 0; i < 4; i++) (*out)[size_t(i)] = std::make_shared<Image>(renderAvatar(*pic, e, sizes[i]));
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
    Edit e = edit_;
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
        sheet_ = Sheet::None;
        loadProfiles();
        say(*err == StoreError::None ? "Original avatar restored. Sign out and back in if it doesn't show." : describe(*err));
    });
}

void App::sheetInput(uint32_t press) {
    if (applying_ || reporting_) return;
    if (press & kCircle) { sheet_ = Sheet::None; return; }
    switch (sheet_) {
        case Sheet::Profiles:
            if (press & kUp && profileFocus_ > 0) profileFocus_--;
            if (press & kDown && profileFocus_ + 1 < int(profiles_.size())) profileFocus_++;
            if (press & kCross) { profileIndex_ = profileFocus_; sheet_ = Sheet::None; loadAvatar(*profile()); focusAge_ = 0; }
            break;
        case Sheet::Restore:
            if (press & kCross) restoreAvatar();
            break;
        case Sheet::More:
            if (press & kCross && svc_.menuReport) {
                reporting_ = true;
                auto text = std::make_shared<std::string>();
                jobs_.post(true, [=] { *text = svc_.menuReport(); }, [=] { reporting_ = false; reportText_ = *text; });
            }
            break;
        case Sheet::None: break;
    }
}

}  // namespace av
