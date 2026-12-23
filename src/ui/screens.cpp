// What the screens look like, except the editor (editor_screen.cpp).
#include <algorithm>
#include <cmath>
#include "app.h"
#include "layout.h"

namespace av {

static void folderIcon(Frame& f, int cx, int cy, Pixel c) {
    f.fill({cx - 44, cy - 34, 40, 24}, c, 8);
    f.fill({cx - 44, cy - 24, 88, 58}, c, 8);
}

void App::drawAvatar(Frame& f, const ImagePtr& img, const Rect& r, int radius) {
    if (img) { f.image(img, r.x, r.y, radius); return; }
    f.fill(r, 0xFF22393F, radius);
    const int cx = r.x + r.w / 2, head = r.w * 30 / 100, body = r.w * 62 / 100;
    f.pushClip(r.inset(std::max(1, radius / 6)));
    f.fill({cx - head / 2, r.y + r.h * 22 / 100, head, head}, 0xFF3D5C62, head / 2);
    f.fill({cx - body / 2, r.y + r.h * 60 / 100, body, body}, 0xFF3D5C62, body * 45 / 100);
    f.popClip();
}

void App::drawChoice(Frame& f, int x, int y, const std::string& label) {
    const Rect r{x, y, 300, 76};
    f.fill(r, 0xD01B2E33, 14);
    f.stroke(r, kTungsten, 14, 4);
    choice_.draw(f, clock_, Face::Text, 32, x + (r.w - f.fonts.width(Face::Text, 32, label)) / 2, y + 49, label, kPaper);
}

void App::draw(Frame& f) {
    f.clear();
    f.image(room_, 0, 0);
    if (screen_ != Screen::Browse || !gridHeld_) {  // while the next folder is being read, everything about the last one stays
        hintsShown_ = hints();
        whereShown_ = whereText();
        whereSearch_ = source_ == Source::Wallhaven;
    }
    screens_.draw(f, clock_, [&] {
        switch (screen_) {
            case Screen::Browse: drawBrowse(f); break;
            case Screen::Edit: drawEdit(f); break;
            case Screen::Preview: drawPreview(f); break;
            case Screen::Done: drawDone(f); break;
            case Screen::NoAccess: drawNoAccess(f); break;
        }
    });
    footer_.draw(f, clock_, kLeft_, kFooterY, hintsShown_);  // stays put; only what it says changes
    drawSheets(f);
    drawToast(f);
}

// Only the buttons that nobody would guess.
std::vector<Hint> App::hints() const {
    if (screen_ == Screen::Edit) return editHints();
    if (screen_ != Screen::Browse || picking_) return {};
    std::vector<Hint> h;
    if (canDelete()) h.push_back({kSquare, "Delete"});
    h.push_back({kOptions, ""});
    return h;
}

// ---- Browse ----------------------------------------------------------------

// The folder that is open, or what was searched for. At the top of a tab,
// its name says enough.
std::string App::whereText() const {
    const std::string& path = path_[int(source_)];
    if (source_ == Source::Wallhaven) return list_.entries.empty() ? "" : words_;
    return path.empty() || path == soleDrive_ ? "" : folderName(svc_.places, path);
}

void App::drawBrowse(Frame& f) {
    // Who this is for.
    const Profile* p = profile();
    const ImagePtr face = avatarOf(p, &Avatar::small);
    who_.show(clock_, picking_ ? "sticker" : p ? std::to_string(p->id) + "|" + std::to_string(face ? face->id : 0) : "nobody");
    who_.draw(f, clock_, [&] {
        if (picking_ || !p) { f.text(Face::Title, 44, kLeft_, kTabsY + 27, picking_ ? "Choose a sticker" : "No profile found", kPaper); return; }
        drawAvatar(f, face, {kLeft_, kTabsY - 28, 80, 80}, 10);
        const int w = f.text(Face::Title, 44, kLeft_ + 104, kTabsY + 27, f.fonts.ellipsize(Face::Title, 44, p->name, 620), kPaper);
        if (profiles_.size() > 1) drawButton(f, kTriangle, kLeft_ + 104 + w + 44, kTabsY + 12, kMuted);
    });

    // Where the pictures come from.
    static const char* const names[int(Source::Count)] = {"Inbox", "USB", "Internal", "Wallhaven"};
    constexpr int kApart = 48, kBeside = 36;
    const int l1 = buttonWidth(f, kL1), r1 = buttonWidth(f, kR1);
    int x = kRight_ - r1 - kBeside - l1 - kBeside + kApart;
    for (const char* n : names) x -= f.fonts.width(Face::Text, 36, n) + kApart;
    drawButton(f, kL1, x + l1 / 2, kTabsY, faint(kMuted, 1 - 0.62f * tabHeat_.of(0)));
    x += l1 + kBeside;
    for (int i = 0; i < int(Source::Count); i++) {
        const int w = f.text(Face::Text, 36, x, kTabsY + 13, names[i], blend(kMuted, kPaper, tabHeat_.of(i)));
        if (int(source_) == i) {
            if (tabW_.to == 0) { tabX_.jump(float(x)); tabW_.jump(float(w)); }
            tabX_.to = float(x);
            tabW_.to = float(w);
        }
        x += w + kApart;
    }
    f.fill({tabX_.px(), kTabsY + 30, tabW_.px(), 5}, kTungsten, 2);
    drawButton(f, kR1, kRight_ - r1 / 2, kTabsY, faint(kMuted, 1 - 0.62f * tabHeat_.of(int(Source::Count) - 1)));

    where_.show(clock_, whereShown_ + (whereSearch_ ? "|search" : "|folder"), 0.14f);
    where_.draw(f, clock_, [&] {
        if (whereShown_.empty()) return;
        if (whereSearch_) drawButton(f, kSquare, kLeft_ + 20, kGridY - 48, kMuted);
        const int at = kLeft_ + (whereSearch_ ? 54 : 0);
        f.text(Face::Text, 28, at, kGridY - 38, f.fonts.ellipsize(Face::Text, 28, whereShown_, kRight_ - at), kMuted);
    });

    if (gridHeld_) { grid_.hold(f, clock_); return; }
    grid_.draw(f, clock_, [&] {
        if (!listed_) return;
        if (list_.entries.empty()) drawEmpty(f);
        else drawGrid(f);
    });
}

void App::drawGrid(Frame& f) {
    const int n = int(list_.entries.size()), scroll = scroll_.px();
    f.pushClip({kLeft_ - 14, kGridY - 14, kRight_ - kLeft_ + 28, kGridH + 14});
    const auto place = [&](int i) { return Rect{kLeft_ + i % kCols * kPitch, kGridY + i / kCols * kPitch - scroll, kTile, kTile}; };
    const auto label = [&](const Rect& r, const std::string& s, int y, Pixel c) {
        const std::string t = f.fonts.ellipsize(Face::Text, 26, s, kTile - 32);
        f.text(Face::Text, 26, r.x + (kTile - f.fonts.width(Face::Text, 26, t)) / 2, r.y + y, t, c);
    };
    const int first = std::max(0, scroll / kPitch - 1) * kCols, last = std::min(n, ((scroll + kGridH) / kPitch + 2) * kCols);
    for (int i = first; i < last; i++) {
        const Entry& e = list_.entries[size_t(i)];
        const Rect r = place(i);
        if (e.folder) {
            const float heat = tileHeat_.of(i);
            f.fill(r, blend(0xC01B2E33, kRaised, heat), 12);
            folderIcon(f, r.x + kTile / 2, r.y + 108, blend(kMuted, kPaper, heat));
            label(r, e.name, 206, kPaper);
            continue;
        }
        const Thumb& t = thumb(e);
        const float in = t.image || t.failed ? std::clamp(float(clock_ - t.born) / 0.2f, 0.0f, 1.0f) : 0;
        if (!t.image || in < 1) f.fill(r, 0xC01B2E33, 12);
        if (e.arriving) label(r, "Receiving", 137, kMuted);
        f.setOpacity(in);
        if (t.image) {
            f.image(t.image, r.x, r.y, 12);
        } else if (t.failed) {
            label(r, e.online ? "No preview" : "Can't open", e.online ? 137 : 120, kPaper);
            if (!e.online) label(r, e.name, 158, kMuted);
        }
        f.setOpacity(1);
    }
    if (openingIn_ > 0) {
        const Rect r = place(selected_);
        const int done = openPercent_ ? int(*openPercent_) : -1;
        const bool counting = done >= 0 && done < 100;
        f.push(0, 0, openingIn_);
        f.fill(r, 0xB010191C, 12);
        opening_.draw(f, clock_, Face::Bold, 32, r.x + (kTile - f.fonts.width(Face::Bold, 32, counting ? "88%" : "Opening")) / 2, r.y + 139, counting ? std::to_string(done) + "%" : "Opening", kPaper);
        f.pop();
    }
    f.stroke({ringX_.px() - 9, kGridY + ringY_.px() - scroll - 9, kTile + 18, kTile + 18}, kTungsten, 20, 5);
    f.popClip();
}

void App::drawEmpty(Frame& f) {
    if (source_ != Source::Wallhaven) {
        f.text(Face::Title, 44, kLeft_, kGridY + 54, source_ == Source::Usb && path_[int(Source::Usb)].empty() ? "No USB drive" : "No pictures here", kMuted);
        return;
    }
    const Rect r{kLeft_, kGridY, 860, 84};
    f.fill(r, kWell, 14);
    f.stroke({r.x - 9, r.y - 9, r.w + 18, r.h + 18}, kTungsten, 22, 5);
    field_.draw(f, clock_, Face::Text, 38, r.x + 30, r.y + 56, words_.empty() ? "Search" : f.fonts.ellipsize(Face::Text, 38, words_, r.w - 60), words_.empty() ? kMuted : kPaper);
    fieldNote_.draw(f, clock_, Face::Text, 32, r.x, r.bottom() + 76, asking_ ? "Searching" : words_.empty() ? "" : searchProblem_.empty() ? "Nothing found" : searchProblem_, kMuted);
}

// ---- Preview ---------------------------------------------------------------

void App::drawPreview(Frame& f) {
    const Profile* p = profile();
    const std::string title = p ? "New avatar for " + p->name : "No profile found";
    heading_.show(clock_, title, 0.14f);
    heading_.draw(f, clock_, [&] {
        const int w = f.text(Face::Title, 52, kLeft_, 150, f.fonts.ellipsize(Face::Title, 52, title, 1500), kPaper);
        if (profiles_.size() > 1) drawButton(f, kTriangle, kLeft_ + w + 48, 132, kMuted);
    });

    const int base = 710;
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
        f.text(Face::Bold, 30, nx, base + 56, "Now", kMuted);
    });
    drawChoice(f, kLeft_, base + 130, applying_ && busyFor_ > 0.3f ? "Setting" : "Set avatar");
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
    int y = 440;
    for (const std::string& l : f.fonts.wrap(Face::Title, 60, doneTitle_, kRight_ - x)) { f.text(Face::Title, 60, x, y, l, kPaper); y += 70; }
    y = paragraph(f, Face::Text, 32, x, y + 6, 900, 46, doneText_, kPaper);
    drawChoice(f, x, y + 20, applied_ ? "Done" : "Back");
}

void App::drawNoAccess(Frame& f) {
    f.text(Face::Title, 60, kLeft_, 440, "GoldHEN is needed", kPaper);
    paragraph(f, Face::Text, 34, kLeft_, 510, 1100, 48, "Close the app, load GoldHEN and open the app again. If it is already loaded, restart the PS4 and load it again.", kPaper);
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
    const auto focus = [&](const Rect& r) { f.fill(r, kWell, 14); f.stroke(r, kTungsten, 14, 4); };
    const auto ask = [&](int x, int y, const char* question, const char* yes) {
        f.text(Face::Title, 44, x, y, question, kPaper);
        const bool busy = applying_ && busyFor_ > 0.3f;
        sheetBar_.draw(f, clock_, x, y + 84, busy ? std::vector<Hint>() : std::vector<Hint>{{kCross, yes}, {kCircle, "Cancel"}});
    };
    constexpr int w = 900;
    switch (sheet_) {
        case Sheet::Profiles: {
            const int shown = std::min(5, int(profiles_.size())), scroll = profileScroll_.px();
            const Rect r = panel(w, 124 + shown * kProfileRowH + 24);
            f.text(Face::Title, 44, r.x + 48, r.y + 82, "Profiles", kPaper);
            const Rect area{r.x + 32, r.y + 124, w - 64, shown * kProfileRowH};
            f.pushClip(area);
            focus({area.x, area.y + profileY_.px() - scroll, area.w, kProfileRowH - 8});
            for (int i = 0; i < int(profiles_.size()); i++) {
                const Profile& p = profiles_[size_t(i)];
                const int y = area.y + i * kProfileRowH - scroll;
                drawAvatar(f, avatarOf(&p, &Avatar::small), {area.x + 16, y + 12, 80, 80}, 8);
                f.text(Face::Text, 32, area.x + 124, y + 63, f.fonts.ellipsize(Face::Text, 32, p.name, area.w - 160), blend(kMuted, kPaper, profileHeat_.of(i)));
            }
            f.popClip();
            break;
        }
        case Sheet::More: {
            const std::vector<More> rows = moreRows();
            const Rect r = panel(w, 32 + int(rows.size()) * kMoreRowH + 72);
            if (!rows.empty()) focus({r.x + 32, r.y + 32 + moreY_.px(), w - 64, kMoreRowH - 8});
            for (int i = 0; i < int(rows.size()); i++) {
                const int x = r.x + 64, y = r.y + 32 + i * kMoreRowH + 49;
                const Pixel c = blend(kMuted, kPaper, moreHeat_.of(i));
                if (rows[size_t(i)] == More::Restore) f.text(Face::Text, 32, x, y, "Restore original avatar", c);
                else reportRow_.draw(f, clock_, Face::Text, 32, x, y, reporting_ && busyFor_ > 0.3f ? "Saving menu report" : "Save menu report", c);
            }
            f.text(Face::Text, 24, r.x + 64, r.bottom() - 30, std::string("Version ") + kVersion, kMuted);
            break;
        }
        case Sheet::Restore: {
            const Rect r = panel(w, 240);
            ask(r.x + 48, r.y + 96, "Restore the original avatar?", "Restore");
            break;
        }
        case Sheet::Delete: {
            const Rect r = panel(w, kTile + 96);
            const auto t = thumbs_.find(keyOf(doomed_));
            const int x = r.x + 48 + kTile + 48;
            if (t != thumbs_.end() && t->second.image) {
                f.image(t->second.image, r.x + 48, r.y + 48, 12);
            } else {
                f.fill({r.x + 48, r.y + 48, kTile, kTile}, kWell, 12);
                f.text(Face::Text, 28, x, r.bottom() - 60, f.fonts.ellipsize(Face::Text, 28, doomed_.name, r.right() - 48 - x), kMuted);
            }
            ask(x, r.y + 140, "Delete this picture?", "Delete");
            break;
        }
        case Sheet::Keyboard: {
            const Rect r = panel(Keyboard::kWidth + 96, Keyboard::kHeight + 96);
            keys_.draw(f, r.x + 48, r.y + 48);
            break;
        }
        case Sheet::None: break;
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
