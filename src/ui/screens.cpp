// What the screens look like, except the editor (editor_screen.cpp).
#include <algorithm>
#include <cmath>
#include "app.h"
#include "layout.h"

namespace av {
namespace {

std::string sizeText(int64_t n) {
    char b[32];
    if (n >= 1000000) snprintf(b, sizeof b, "%.1f MB", double(n) / 1e6);
    else snprintf(b, sizeof b, "%d KB", int(std::max<int64_t>(1, n / 1000)));
    return b;
}
std::string extension(const std::string& n) {
    const size_t dot = n.rfind('.');
    std::string e = dot == std::string::npos ? "" : n.substr(dot + 1);
    for (char& c : e) c = char(toupper(static_cast<unsigned char>(c)));
    return e;
}
void folderIcon(Frame& f, int cx, int cy, Pixel c) {
    f.fill({cx - 44, cy - 34, 40, 24}, c, 8);
    f.fill({cx - 44, cy - 24, 88, 58}, c, 8);
}
std::string quoted(const std::string& s) { return "\xE2\x80\x9C" + s + "\xE2\x80\x9D"; }

}  // namespace

void App::drawAvatar(Frame& f, const ImagePtr& img, const Rect& r, int radius) {
    if (img) { f.image(img, r.x, r.y, radius); return; }
    f.fill(r, 0xFF22393F, radius);
    const int cx = r.x + r.w / 2, head = r.w * 30 / 100, body = r.w * 62 / 100;
    f.pushClip(r.inset(std::max(1, radius / 6)));
    f.fill({cx - head / 2, r.y + r.h * 22 / 100, head, head}, 0xFF3D5C62, head / 2);
    f.fill({cx - body / 2, r.y + r.h * 60 / 100, body, body}, 0xFF3D5C62, body * 45 / 100);
    f.popClip();
}

void App::draw(Frame& f) {
    f.clear();
    f.image(room_, 0, 0);
    // While the next folder is being read, everything about the last one stays.
    const bool waiting = screen_ == Screen::Browse && gridHeld_;
    if (!waiting) { hintsShown_ = hints(); whereShown_ = whereText(); }
    screens_.draw(f, clock_, [&] {
        switch (screen_) {
            case Screen::Browse: drawBrowse(f); break;
            case Screen::Edit: drawEdit(f); break;
            case Screen::Preview: drawPreview(f); break;
            case Screen::Done: drawDone(f); break;
            case Screen::NoAccess: drawNoAccess(f); break;
        }
    });
    // The hints stay put; only what they say changes.
    footer_.draw(f, clock_, kLeft_, kFooterY, hintsShown_);
    stickBar_.draw(f, clock_, kRight_, kFooterY, stickHints(), true);
    drawSheets(f);
    drawToast(f);
}

std::vector<Hint> App::hints() const {
    std::vector<Hint> h;
    switch (screen_) {
        case Screen::Browse: {
            if (loading_ && busyFor_ > 0.25f) return {{kCircle, "Cancel"}};
            const Entry* e = focused();
            const bool online = source_ == Source::Online, any = !list_.entries.empty();
            if (e && !e->arriving && !cannotOpen(*e)) h.push_back({kCross, e->folder ? "Open" : picking_ ? "Add" : "Edit"});
            if (online && !any && !(asking_ && searched_)) h.push_back({kCross, "Search"});
            if (canGoUp()) h.push_back({kCircle, "Back"});
            else if (picking_) h.push_back({kCircle, "Cancel"});
            if (online && any) h.push_back({kSquare, "New search"});
            if (!picking_) {
                if (profiles_.size() > 1) h.push_back({kTriangle, "Switch profile"});
                if (!online && profile() && profile()->canRestore) h.push_back({kSquare, "Restore original"});
            }
            h.push_back({kOptions, "More"});
            break;
        }
        case Screen::Edit: return editHints();
        case Screen::Preview:
            if (applying_ && busyFor_ > 0.3f) break;
            h = {{kCross, "Set avatar"}, {kCircle, "Keep editing"}};
            if (profiles_.size() > 1) h.push_back({kTriangle, "Switch profile"});
            break;
        case Screen::Done: h = {{kCross, applied_ ? "Done" : "Back"}}; break;
        case Screen::NoAccess: break;
    }
    return h;
}

// ---- Browse ----------------------------------------------------------------

// The picture that has the focus, in words.
void App::describeFocus() {
    const Entry* e = focused();
    if (e && !e->folder) {
        aboutTitle_ = e->name;
        aboutCredit_ = e->online ? e->online->credit : "";
        if (e->online) {
            const Found& o = *e->online;
            aboutDetail_ = o.w ? std::to_string(o.w) + " \xC3\x97 " + std::to_string(o.h) : foundIn_ ? "PSN avatar" : "";
            if (o.bytes) aboutDetail_ += (aboutDetail_.empty() ? "" : ", ") + sizeText(o.bytes);
        } else {
            aboutDetail_ = e->arriving ? "Receiving, " + sizeText(e->size) + " so far"
                         : cannotOpen(*e) ? "This file can't be opened" : sizeText(e->size) + " " + extension(e->name);
        }
        return;
    }
    aboutTitle_ = !profile() ? "No profile found" : avatarOf(profile(), &Avatar::large) ? "Your avatar now" : "No avatar yet";
    aboutDetail_.clear();
    aboutCredit_.clear();
}

std::string App::whereText() const {
    std::string where = path_[int(source_)];
    const bool empty = listed_ && list_.entries.empty();
    switch (source_) {
        case Source::Inbox:
            if (!where.empty() || empty) break;  // an empty inbox is explained at length below
            where = address_.empty() ? "Connect the PS4 to your network to send pictures by FTP"
                                     : "Send pictures by FTP to " + address_ + ", port 2121, folder " + svc_.places.inbox;
            break;
        case Source::Usb: {
            const size_t n = svc_.places.usbPrefix.size();
            if (!where.empty()) where = "USB drive " + std::to_string(where.size() > n ? where[n] - '0' + 1 : 1) + where.substr(std::min(where.size(), n + 1));
            break;
        }
        case Source::Online:
            where = empty ? "" : (foundIn_ ? "PSN avatars that are free on the store" : "Results") + (words_.empty() ? std::string() : (foundIn_ ? ": " : " for ") + quoted(words_));
            break;
        case Source::Internal: case Source::Count: break;
    }
    return where;
}

void App::drawBrowse(Frame& f) {
    const Profile* p = profile();

    // Who this is for.
    const ImagePtr face = avatarOf(p, &Avatar::small);
    who_.show(clock_, picking_ ? "sticker" : p ? std::to_string(p->id) + "|" + std::to_string(face ? face->id : 0) : "nobody");
    who_.draw(f, clock_, [&] {
        if (picking_) {
            f.text(Face::Title, 44, kLeft_, 143, "Choose a sticker", kPaper);
        } else if (p) {
            drawAvatar(f, face, {kLeft_, 88, 80, 80}, 10);
            f.text(Face::Title, 44, kLeft_ + 104, 143, f.fonts.ellipsize(Face::Title, 44, p->name, kPortrait - 104), kPaper);
        }
    });

    // The portrait.
    const Rect frame{kLeft_, kPortraitY, kPortrait, kPortrait};
    face_.show(clock_, portrait_ ? std::to_string(portrait_->id) : portraitBlank_ ? "blank" : "nobody", 0.18f, true);
    face_.draw(f, clock_, [&] {
        if (portrait_ || !portraitBlank_) drawAvatar(f, portrait_, frame, 14);
        else f.fill(frame, 0xFF22393F, 14);
    });
    std::string detail = aboutDetail_;
    if (loading_ && busyFor_ > 0.25f) {
        const int percent = openPercent_ ? int(*openPercent_) : -1;
        detail = percent >= 0 && percent < 100 ? "Downloading, " + std::to_string(percent) + "%" : focused() && focused()->online && percent < 0 ? "Downloading" : "Opening";
    }
    title_.draw(f, clock_, Face::Bold, 32, kLeft_, frame.bottom() + 58, f.fonts.ellipsize(Face::Bold, 32, aboutTitle_, kPortrait), kPaper);
    detail_.draw(f, clock_, Face::Text, 28, kLeft_, frame.bottom() + 100, detail, kMuted);
    credit_.show(clock_, aboutCredit_ + " ", 0.14f);
    credit_.draw(f, clock_, [&] {
        int y = frame.bottom() + 140, lines = 0;
        for (const std::string& l : f.fonts.wrap(Face::Text, 24, aboutCredit_, kPortrait)) {
            if (++lines > 3) break;
            f.text(Face::Text, 24, kLeft_, y, l, kMuted);
            y += 32;
        }
    });

    // Where the pictures come from.
    static const char* const names[] = {"Inbox", "USB", "Internal", "Online"};
    int tx = kGridX;
    drawButton(f, kL1, tx + 26, 116, faint(kMuted, 1 - 0.62f * tabHeat_.of(0)));
    tx += 88;
    for (int i = 0; i < int(Source::Count); i++) {
        const int w = f.text(Face::Text, 36, tx, 129, names[i], blend(kMuted, kPaper, tabHeat_.of(i)));
        if (int(source_) == i) {
            if (tabW_.to == 0) { tabX_.jump(float(tx)); tabW_.jump(float(w)); }
            tabX_.to = float(tx);
            tabW_.to = float(w);
        }
        tx += w + 48;
    }
    f.fill({tabX_.px(), 146, tabW_.px(), 5}, kTungsten, 2);
    drawButton(f, kR1, tx + 10, 116, faint(kMuted, 1 - 0.62f * tabHeat_.of(int(Source::Count) - 1)));

    where_.draw(f, clock_, Face::Text, 26, kGridX, 202, f.fonts.ellipsize(Face::Text, 26, whereShown_, kRight_ - kGridX), kMuted);

    if (gridHeld_) { grid_.hold(f, clock_); return; }
    grid_.draw(f, clock_, [&] {
        if (listed_ && list_.entries.empty()) drawEmpty(f);
        else if (listed_) drawGrid(f);
        else f.text(Face::Text, 32, kGridX, 330, "Looking for pictures", kMuted);
    });
}

void App::drawGrid(Frame& f) {
    const int n = int(list_.entries.size()), scroll = scroll_.px();
    f.pushClip({kGridX - 14, kGridY - 14, kRight_ - kGridX + 28, kGridH + 14});
    const int first = std::max(0, scroll / kPitch - 1) * kCols, last = std::min(n, ((scroll + kGridH) / kPitch + 2) * kCols);
    for (int i = first; i < last; i++) {
        const Entry& e = list_.entries[size_t(i)];
        const int x = kGridX + i % kCols * kPitch, y = kGridY + i / kCols * kPitch - scroll;
        const Rect r{x, y, kTile, kTile};
        const auto label = [&](const std::string& s, int line, Pixel c) {
            std::string t = f.fonts.ellipsize(Face::Text, 26, s, kTile - 32);
            f.text(Face::Text, 26, x + (kTile - f.fonts.width(Face::Text, 26, t)) / 2, line, t, c);
        };
        if (e.folder) {
            const float heat = tileHeat_.of(i);
            f.fill(r, blend(0xC01B2E33, kRaised, heat), 12);
            folderIcon(f, x + kTile / 2, y + 106, blend(kMuted, kPaper, heat));
            label(e.name, y + 204, kPaper);
            continue;
        }
        Thumb& t = thumb(e);
        const float in = t.image ? std::clamp(float(clock_ - t.born) / 0.2f, 0.0f, 1.0f) : 0;
        if (in < 1) f.fill(r, 0xC01B2E33, 12);
        if (t.image) {
            f.setOpacity(in);
            f.image(t.image, x, y, 12);
            f.setOpacity(1);
        } else if (e.arriving) {
            label("Receiving", y + 124, kPaper);
            label(sizeText(e.size), y + 160, kMuted);
        } else if (t.failed) {
            f.setOpacity(std::clamp(float(clock_ - t.born) / 0.2f, 0.0f, 1.0f));
            label(e.online ? "No preview" : "Can't open", y + 124, kPaper);
            label(e.name, y + 160, kMuted);
            f.setOpacity(1);
        }
    }
    if (n) f.stroke({ringX_.px() - 9, kGridY + ringY_.px() - scroll - 9, kTile + 18, kTile + 18}, kTungsten, 20, 5);
    f.popClip();
}

void App::drawEmpty(Frame& f) {
    const int x = kGridX, w = 860;
    int y = 330;
    const auto step = [&](const char* n, const std::string& s) {
        f.text(Face::Bold, 32, x, y, n, kMuted);
        y = paragraph(f, Face::Text, 32, x + 48, y, w - 48, 44, s, kPaper) + 22;
    };
    const auto say = [&](const std::string& title, const std::string& body) {
        f.text(Face::Title, 52, x, y, f.fonts.ellipsize(Face::Title, 52, title, w), kPaper);
        paragraph(f, Face::Text, 32, x, y + 74, w, 44, body, kPaper);
    };
    if (source_ == Source::Online) {
        if (!searched_) say("Find a picture online", "Press X and type what you're looking for: a game, an animal, a place. You can also search PSN avatars that are free on the store.");
        else if (asking_) say(words_.empty() ? "Looking for PSN avatars" : "Searching for " + quoted(words_), "");
        else if (!searchProblem_.empty()) say("The search didn't work", searchProblem_);
        else say(words_.empty() ? "Nothing found" : "Nothing found for " + quoted(words_), foundIn_ ? "Only avatars that are free on the store are shown here. Try the name of a game, or leave the field empty to see them all."
                                                                                                       : "Try other words, or fewer of them. English words find the most.");
    } else if (source_ == Source::Inbox && path_[0].empty()) {
        f.text(Face::Title, 52, x, y, "Send a picture to this PS4", kPaper);
        y += 84;
        step("1", "In the GoldHEN settings, turn on the FTP server.");
        step("2", address_.empty() ? "Connect this PS4 to the same network as your phone or computer."
                                   : "In an FTP app on your phone or computer, connect to " + address_ + ", port 2121.");
        step("3", "Copy pictures into " + svc_.places.inbox + ". They appear here by themselves.");
        y += 20;
        paragraph(f, Face::Text, 28, x, y, w, 40, "Or press R1: pictures can also come from a USB drive or from a search online.", kMuted);
    } else if (source_ == Source::Usb && path_[1].empty()) {
        say("Plug in a USB drive", "It appears here by itself. The drive has to be formatted as exFAT or FAT32.");
    } else {
        say("No pictures in this folder", "The app shows JPG, PNG, WebP, BMP and GIF files.");
    }
}

// ---- Preview ---------------------------------------------------------------

void App::drawPreview(Frame& f) {
    const Profile* p = profile();
    const std::string title = applying_ && busyFor_ > 0.3f ? "Setting your avatar" : p ? "New avatar for " + p->name : "No profile found";
    heading_.draw(f, clock_, Face::Title, 52, kLeft_, 150, f.fonts.ellipsize(Face::Title, 52, title, 1500), kPaper);
    paragraph(f, Face::Text, 30, kLeft_, 204, 1200, 40, "These are the four sizes the PS4 uses.", kMuted);

    const int base = 760;
    int x = kLeft_;
    for (int i = 0; i < 4; i++) {
        if (!result_[i]) continue;
        f.image(result_[i], x, base - result_[i]->h);
        x += result_[i]->w + 56;
    }
    f.text(Face::Bold, 30, kLeft_, base + 56, "New", kPaper);
    const ImagePtr now = avatarOf(p, &Avatar::medium);
    now_.show(clock_, p ? std::to_string(p->id) + "|" + std::to_string(now ? now->id : 0) : "nobody");
    now_.draw(f, clock_, [&] {
        if (!p) return;
        const int nx = kRight_ - 260;
        drawAvatar(f, now, {nx, base - 260, 260, 260}, 0);
        f.text(Face::Bold, 30, nx, base + 56, now ? "Now" : "No avatar now", kMuted);
    });
}

void App::drawDone(Frame& f) {
    if (applied_ && result_[0]) {
        f.image(result_[0], kLeft_, 300);
        // The lamp comes on: a warm outline sweeps outwards once and settles.
        float t = std::min(1.0f, screenAge_ / 0.45f), e = 1 - (1 - t) * (1 - t) * (1 - t);
        int d = int(4 + 12 * e);
        int radius = previewed_.shape == Shape::Circle ? 220 + d : previewed_.shape == Shape::Rounded ? 97 + d : 10;
        f.stroke({kLeft_ - d, 300 - d, 440 + 2 * d, 440 + 2 * d}, kTungsten, radius, 5);
    }
    const int x = applied_ ? kLeft_ + 440 + 96 : kLeft_;
    int y = applied_ ? 470 : 400;
    for (const std::string& l : f.fonts.wrap(Face::Title, 60, doneTitle_, kRight_ - x)) { f.text(Face::Title, 60, x, y, l, kPaper); y += 70; }
    paragraph(f, Face::Text, 32, x, y + 6, 900, 46, doneText_, kPaper);
}

void App::drawNoAccess(Frame& f) {
    f.text(Face::Title, 60, kLeft_, 440, "Can't reach the profile pictures", kPaper);
    paragraph(f, Face::Text, 34, kLeft_, 510, 1100, 48,
              "Avatar Studio needs GoldHEN for this. Close the app, load GoldHEN, then open the app again. If GoldHEN is already loaded, restart the PS4 and load it again.", kPaper);
}

// ---- Sheets and messages ---------------------------------------------------

void App::drawSheets(Frame& f) {
    if (shade_ > 0) f.fill({0, 0, kScreenW, kScreenH}, faint(0xB010191C, shade_));
    sheets_.draw(f, clock_, [&] { if (sheet_ != Sheet::None) drawSheet(f); });
}

void App::drawSheet(Frame& f) {
    const auto panel = [&](int w, int h) {
        Rect r{(kScreenW - w) / 2, (kScreenH - h) / 2, w, h};
        f.fill(r, 0xFF223A40, 24);
        return r;
    };
    constexpr int w = 900;
    const bool busy = (applying_ || reporting_) && busyFor_ > 0.3f;
    if (sheet_ == Sheet::Profiles) {
        const int shown = std::min(5, int(profiles_.size())), scroll = profileScroll_.px();
        Rect r = panel(w, 140 + shown * kProfileRowH + 104);
        f.text(Face::Title, 44, r.x + 48, r.y + 82, "Choose a profile", kPaper);
        const Rect area{r.x + 32, r.y + 124, w - 64, shown * kProfileRowH};
        f.pushClip(area);
        const Rect focus{area.x, area.y + profileY_.px() - scroll, area.w, kProfileRowH - 8};
        f.fill(focus, kWell, 14);
        f.stroke(focus, kTungsten, 14, 4);
        for (int i = 0; i < int(profiles_.size()); i++) {
            const Profile& p = profiles_[size_t(i)];
            const int y = area.y + i * kProfileRowH - scroll;
            drawAvatar(f, avatarOf(&p, &Avatar::small), {area.x + 16, y + 12, 80, 80}, 8);
            f.text(Face::Text, 32, area.x + 124, y + 63, f.fonts.ellipsize(Face::Text, 32, p.name, area.w - 160), blend(kMuted, kPaper, profileHeat_.of(i)));
        }
        f.popClip();
        sheetBar_.draw(f, clock_, r.x + 48, r.bottom() - 58, {{kCross, "Choose"}, {kCircle, "Cancel"}});
    } else if (sheet_ == Sheet::Restore) {
        Rect r = panel(w, 340);
        sheetTitle_.draw(f, clock_, Face::Title, 44, r.x + 48, r.y + 86, busy ? "Restoring" : "Restore the original avatar?", kPaper);
        std::string who = profile() ? profile()->name : "";
        paragraph(f, Face::Text, 30, r.x + 48, r.y + 142, w - 96, 42, "Puts back the avatar " + who + " had before you first changed it here.", kPaper);
        sheetBar_.draw(f, clock_, r.x + 48, r.bottom() - 62, busy ? std::vector<Hint>() : std::vector<Hint>{{kCross, "Restore"}, {kCircle, "Cancel"}});
    } else if (sheet_ == Sheet::Keyboard) {
        Rect r = panel(Keyboard::kWidth + 96, 116 + Keyboard::kHeight + 112);
        // What to search: L1 and R1 choose, as in the browser.
        static const char* const kinds[] = {"Pictures", "PSN avatars"};
        int x = r.x + 48;
        drawButton(f, kL1, x + 26, r.y + 62, faint(kMuted, 1 - 0.62f * searchHeat_.of(0)));
        x += 88;
        for (int i = 0; i < 2; i++) {
            const int w = f.text(Face::Text, 36, x, r.y + 75, kinds[i], blend(kMuted, kPaper, searchHeat_.of(i)));
            if (searchIn_ == i) {
                if (searchW_.to == 0) { searchX_.jump(float(x - r.x)); searchW_.jump(float(w)); }
                searchX_.to = float(x - r.x);
                searchW_.to = float(w);
            }
            x += w + 48;
        }
        f.fill({r.x + searchX_.px(), r.y + 92, searchW_.px(), 5}, kTungsten, 2);
        drawButton(f, kR1, x + 10, r.y + 62, faint(kMuted, 1 - 0.62f * searchHeat_.of(1)));
        keys_.draw(f, r.x + 48, r.y + 116, searchIn_ ? "A game, or nothing to see them all" : "What are you looking for?");
        sheetBar_.draw(f, clock_, r.x + 48, r.bottom() - 54, {{kCross, "Type"}, {kSquare, "Delete"}, {kTriangle, "Space"}, {kOptions, "Search"}, {kCircle, "Cancel"}});
    } else {
        Rect r = panel(w, 620);
        int x = r.x + 48, y = r.y + 86;
        f.text(Face::Title, 44, x, y, "More", kPaper);
        y += 66;
        const auto line = [&](const char* a, const std::string& b) {
            f.text(Face::Text, 30, x, y, a, kMuted);
            f.text(Face::Text, 30, x + 220, y, f.fonts.ellipsize(Face::Text, 30, b, w - 96 - 220), kPaper);
            y += 48;
        };
        line("FTP address", address_.empty() ? "Not connected" : address_ + ", port 2121");
        line("Inbox", svc_.places.inbox);
        line("Version", kVersion);
        y += 34;
        f.text(Face::Bold, 32, x, y, "Menu report", kPaper);
        moreText_.draw(f, clock_, [&] {
            const std::string body = reporting_ ? "Reading the PS4 menu files. This can take a minute."
                                   : reportText_.empty()
                                       ? "Lists the names your PS4 menu uses for its avatar page. They're needed to open this app from Change avatar. It only reads; nothing is changed."
                                       : reportText_;
            paragraph(f, Face::Text, 30, x, y + 48, w - 96, 42, body, reportText_.empty() ? kMuted : kPaper);
        });
        sheetBar_.draw(f, clock_, x, r.bottom() - 62, busy ? std::vector<Hint>() : std::vector<Hint>{{kCross, "Save menu report"}, {kCircle, "Close"}});
    }
}

void App::drawToast(Frame& f) {
    if (toastAge_ > 4 || toast_.empty()) return;
    f.push(0, 0, std::min(std::min(1.0f, toastAge_ / 0.14f), std::min(1.0f, (4 - toastAge_) / 0.25f)));
    toasts_.draw(f, clock_, [&] {
        const std::string s = f.fonts.ellipsize(Face::Text, 30, toast_, 1500);
        const int w = f.fonts.width(Face::Text, 30, s) + 72;
        const Rect r{(kScreenW - w) / 2, 18, w, 60};
        f.fill(r, kPaper, 30);
        f.text(Face::Text, 30, r.x + 36, r.y + 41, s, kInk);
    });
    f.pop();
}

}  // namespace av
