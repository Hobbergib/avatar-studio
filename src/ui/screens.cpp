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
    std::string e = n.substr(n.rfind('.') + 1);
    for (char& c : e) c = char(toupper(static_cast<unsigned char>(c)));
    return e;
}
void folderIcon(Frame& f, int cx, int cy, Pixel c) {
    f.fill({cx - 44, cy - 34, 40, 24}, c, 8);
    f.fill({cx - 44, cy - 24, 88, 58}, c, 8);
}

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
    f.setOpacity(std::min(1.0f, screenAge_ / 0.16f));
    switch (screen_) {
        case Screen::Browse: drawBrowse(f); break;
        case Screen::Edit: drawEdit(f); break;
        case Screen::Preview: drawPreview(f); break;
        case Screen::Done: drawDone(f); break;
        case Screen::NoAccess: drawNoAccess(f); break;
    }
    f.setOpacity(1);
    if (sheet_ != Sheet::None) drawSheet(f);
    drawToast(f);
}

// ---- Browse ----------------------------------------------------------------

void App::drawBrowse(Frame& f) {
    const Profile* p = profile();

    // Who this is for.
    int x = kLeft_;
    if (p) {
        drawAvatar(f, avatarOf(p, &Avatar::small), {x, 88, 80, 80}, 10);
        std::string name = f.fonts.ellipsize(Face::Title, 44, p->name, kPortrait - 104);
        f.text(Face::Title, 44, x + 104, 143, name, kPaper);
    }

    // The portrait.
    const Rect frame{kLeft_, kPortraitY, kPortrait, kPortrait};
    float in = std::min(1.0f, portraitAge_ / 0.14f), base = f.opacity();
    const Entry* e = focused();
    const bool picture = e && !e->folder;  // otherwise this shows the avatar in use
    if (in < 1) drawAvatar(f, portraitBefore_, frame, 14);
    f.setOpacity(base * in);
    if (portrait_ || !picture) drawAvatar(f, portrait_, frame, 14);
    else f.fill(frame, 0xFF22393F, 14);
    f.setOpacity(base);
    std::string title = "Your avatar now", detail;
    if (!p) title = "No profile found";
    else if (!portrait_ && !picture) title = "No avatar yet";
    if (picture) {
        title = e->name;
        detail = e->arriving ? "Receiving, " + sizeText(e->size) + " so far"
                 : cannotOpen(*e) ? "This file can't be opened" : sizeText(e->size) + " " + extension(e->name);
    }
    if (loading_) detail = "Opening";
    f.text(Face::Bold, 32, kLeft_, frame.bottom() + 58, f.fonts.ellipsize(Face::Bold, 32, title, kPortrait), kPaper);
    if (!detail.empty()) f.text(Face::Text, 28, kLeft_, frame.bottom() + 100, detail, kMuted);

    // Where the pictures come from.
    static const char* const names[] = {"Inbox", "USB", "Internal"};
    int tx = kGridX;
    drawButton(f, kL1, tx + 26, 116, source_ == Source::Inbox ? 0x60A9BDBC : kMuted);
    tx += 88;
    for (int i = 0; i < 3; i++) {
        bool on = int(source_) == i;
        int w = f.text(on ? Face::Bold : Face::Text, 36, tx, 129, names[i], on ? kPaper : kMuted);
        if (on) {
            if (tabW_.to == 0) { tabX_.jump(float(tx)); tabW_.jump(float(w)); }
            tabX_.to = float(tx);
            tabW_.to = float(w);
        }
        tx += f.fonts.width(Face::Bold, 36, names[i]) + 48;
    }
    f.fill({int(tabX_.at + 0.5f), 146, int(tabW_.at + 0.5f), 5}, kTungsten, 2);
    drawButton(f, kR1, tx + 10, 116, source_ == Source::Internal ? 0x60A9BDBC : kMuted);

    // Where we are.
    std::string where = path_[int(source_)];
    if (source_ == Source::Inbox && where.empty()) {
        where = address_.empty() ? "Connect the PS4 to your network to send pictures by FTP"
                                 : "Send pictures by FTP to " + address_ + ", port 2121, folder " + svc_.places.inbox;
        if (listed_ && list_.entries.empty()) where.clear();  // explained at length below
    } else if (source_ == Source::Usb && !where.empty()) {
        size_t n = svc_.places.usbPrefix.size();
        std::string rest = where.substr(std::min(where.size(), n + 1));
        where = "USB drive " + std::to_string(where.size() > n ? where[n] - '0' + 1 : 1) + rest;
    }
    if (!where.empty()) f.text(Face::Text, 26, kGridX, 202, f.fonts.ellipsize(Face::Text, 26, where, kRight_ - kGridX), kMuted);

    if (listed_ && list_.entries.empty()) drawEmpty(f);
    else drawGrid(f);

    std::vector<Hint> h;
    if (e && !e->arriving && !cannotOpen(*e)) h.push_back({kCross, e->folder ? "Open" : "Edit"});
    if (canGoUp()) h.push_back({kCircle, "Back"});
    if (profiles_.size() > 1) h.push_back({kTriangle, "Switch profile"});
    if (p && p->canRestore) h.push_back({kSquare, "Restore original"});
    h.push_back({kOptions, "More"});
    hints(f, kLeft_, kFooterY, h);
}

void App::drawGrid(Frame& f) {
    const int n = int(list_.entries.size()), scroll = int(scroll_.at + 0.5f);
    f.pushClip({kGridX - 14, kGridY - 14, kRight_ - kGridX + 28, kGridH + 14});
    const int first = std::max(0, scroll / kPitch - 1) * kCols, last = std::min(n, ((scroll + kGridH) / kPitch + 2) * kCols);
    for (int i = first; i < last; i++) {
        const Entry& e = list_.entries[size_t(i)];
        int x = kGridX + i % kCols * kPitch, y = kGridY + i / kCols * kPitch - scroll;
        const Rect r{x, y, kTile, kTile};
        bool on = i == selected_;
        auto label = [&](const std::string& s, int line, Pixel c) {
            std::string t = f.fonts.ellipsize(Face::Text, 26, s, kTile - 32);
            f.text(Face::Text, 26, x + (kTile - f.fonts.width(Face::Text, 26, t)) / 2, line, t, c);
        };
        if (e.folder) {
            f.fill(r, on ? kRaised : 0xC01B2E33, 12);
            folderIcon(f, x + kTile / 2, y + 106, on ? kPaper : kMuted);
            label(e.name, y + 204, kPaper);
            continue;
        }
        Thumb& t = thumb(e);
        if (t.image) { f.image(t.image, x, y, 12); continue; }
        f.fill(r, 0xC01B2E33, 12);
        if (e.arriving) {
            label("Receiving", y + 124, kPaper);
            label(sizeText(e.size), y + 160, kMuted);
        } else if (t.failed) {
            label("Can't open", y + 124, kPaper);
            label(e.name, y + 160, kMuted);
        }
    }
    if (n) {
        Rect r{int(ringX_.at + 0.5f) - 9, kGridY + int(ringY_.at + 0.5f) - scroll - 9, kTile + 18, kTile + 18};
        f.stroke(r, kTungsten, 20, 5);
    }
    f.popClip();
}

void App::drawEmpty(Frame& f) {
    const int x = kGridX, w = 860;
    int y = 330;
    auto step = [&](const char* n, const std::string& s) {
        f.text(Face::Bold, 32, x, y, n, kMuted);
        y = paragraph(f, Face::Text, 32, x + 48, y, w - 48, 44, s, kPaper) + 22;
    };
    if (source_ == Source::Inbox && path_[0].empty()) {
        f.text(Face::Title, 52, x, y, "Send a picture to this PS4", kPaper);
        y += 84;
        step("1", "In the GoldHEN settings, turn on the FTP server.");
        step("2", address_.empty() ? "Connect this PS4 to the same network as your phone or computer."
                                   : "In an FTP app on your phone or computer, connect to " + address_ + ", port 2121.");
        step("3", "Copy pictures into " + svc_.places.inbox + ". They appear here by themselves.");
    } else if (source_ == Source::Usb && path_[1].empty()) {
        f.text(Face::Title, 52, x, y, "Plug in a USB drive", kPaper);
        paragraph(f, Face::Text, 32, x, y + 74, w, 44, "It appears here by itself. The drive has to be formatted as exFAT or FAT32.", kPaper);
    } else {
        f.text(Face::Title, 52, x, y, "No pictures in this folder", kPaper);
        paragraph(f, Face::Text, 32, x, y + 74, w, 44, "The app shows JPG, PNG, WebP, BMP and GIF files.", kPaper);
    }
}

// ---- Edit ------------------------------------------------------------------

void App::drawEdit(Frame& f) {
    f.text(Face::Title, 44, kLeft_, 132, f.fonts.ellipsize(Face::Title, 44, pictureName_, kView), kPaper);
    if (view_) f.image(view_, kLeft_, kViewY, 6);

    static const char* const labels[] = {"Turn", "Mirror", "Brightness", "Contrast", "Saturation", "Black and white", "Shape", "Background"};
    const int vx = kPanelX + 312, vw = kPanelX + kPanelW - 32 - vx;
    for (int i = 0; i < int(EditRow::Count); i++) {
        const Rect r{kPanelX, kViewY + i * kRowH, kPanelW, kRowH - 8};
        const int mid = r.y + r.h / 2, base = mid + 11;
        const bool on = i == row_;
        if (on) { f.fill(r, 0xD01B2E33, 14); f.stroke(r, kTungsten, 14, 4); }
        f.text(on ? Face::Bold : Face::Text, 30, r.x + 32, base, labels[i], on ? kPaper : kMuted);
        const Pixel ink = on ? kPaper : kMuted;
        auto value = [&](const std::string& s) {
            int w = f.fonts.width(Face::Text, 30, s);
            f.text(Face::Text, 30, vx + vw - w, base, s, ink);
        };
        auto arrows = [&](const std::string& s, bool less, bool more) {
            // Chevrons show that left and right change this.
            float xr = float(vx + vw), y = float(mid);
            int w = f.fonts.width(Face::Text, 30, s);
            float xl = xr - float(w) - 24;
            Pixel dim = (ink & 0xFFFFFF) | 0x50000000u;
            if (on) {
                Pixel a = less ? kTungsten : dim, b = more ? kTungsten : dim;
                f.line(xl + 8, y - 9, xl, y, 3, a); f.line(xl, y, xl + 8, y + 9, 3, a);
                f.line(xr + 11, y - 9, xr + 19, y, 3, b); f.line(xr + 19, y, xr + 11, y + 9, 3, b);
            }
            f.text(Face::Text, 30, int(xr) - w, base, s, ink);
        };
        auto slider = [&](int v) {
            const int w = vw - 96;
            const Rect track{vx, mid - 3, w, 6};
            const int centre = vx + w / 2, at = vx + (v + 100) * w / 200;
            f.fill(track, on ? kRaised : 0xFF2B454B, 3);
            if (v) f.fill({std::min(centre, at), mid - 3, std::abs(at - centre), 6}, ink, 3);
            f.fill({centre - 1, mid - 10, 2, 20}, on ? kMuted : 0xFF4A666B);
            f.fill({at - 13, mid - 13, 26, 26}, on ? kTungsten : kMuted, 13);
            value(v > 0 ? "+" + std::to_string(v) : std::to_string(v));
        };
        switch (EditRow(i)) {
            case EditRow::Turn: arrows(std::to_string((edit_.mirror ? (4 - edit_.turns) % 4 : edit_.turns) * 90) + "\xC2\xB0", true, true); break;
            case EditRow::Mirror: arrows(edit_.mirror ? "On" : "Off", true, true); break;
            case EditRow::Brightness: slider(edit_.brightness); break;
            case EditRow::Contrast: slider(edit_.contrast); break;
            case EditRow::Saturation: slider(edit_.saturation); break;
            case EditRow::BlackWhite: arrows(edit_.blackWhite ? "On" : "Off", true, true); break;
            case EditRow::Shape: {
                const char* n = edit_.shape == Shape::Square ? "Square" : edit_.shape == Shape::Rounded ? "Rounded" : "Circle";
                arrows(n, edit_.shape != Shape::Square, edit_.shape != Shape::Circle);
                break;
            }
            case EditRow::Backdrop: {
                const int step = (vw - 36) / (kBackdropCount - 1);
                for (int k = 0; k < kBackdropCount; k++) {
                    const int cx = vx + 18 + k * step;
                    if (k == edit_.backdrop) f.stroke({cx - 22, mid - 22, 44, 44}, on ? kTungsten : kPaper, 22, 3);
                    if (kBackdrops[k].color) {
                        f.fill({cx - 15, mid - 15, 30, 30}, kBackdrops[k].color, 15);
                    } else {
                        f.stroke({cx - 15, mid - 15, 30, 30}, ink, 15, 2);
                        f.line(float(cx - 9), float(mid + 9), float(cx + 9), float(mid - 9), 2, ink);
                    }
                }
                break;
            }
            case EditRow::Count: break;
        }
    }

    int y = kViewY + int(EditRow::Count) * kRowH + 56;
    auto stick = [&](const char* letter, const char* what) {
        drawStick(f, kPanelX + 52, y - 10, letter);
        f.text(Face::Text, 28, kPanelX + 92, y, what, kMuted);
        y += 58;
    };
    stick("L", "Move the picture");
    stick("R", "Zoom");
    hints(f, kLeft_, kFooterY, {{kCross, "Preview"}, {kCircle, "Back"}, {kSquare, "Undo"}, {kTriangle, "Start over"}});
}

// ---- Preview ---------------------------------------------------------------

void App::drawPreview(Frame& f) {
    const Profile* p = profile();
    std::string title = applying_ ? "Setting your avatar" : p ? "New avatar for " + p->name : "No profile found";
    f.text(Face::Title, 52, kLeft_, 150, f.fonts.ellipsize(Face::Title, 52, title, 1500), kPaper);
    paragraph(f, Face::Text, 30, kLeft_, 204, 1200, 40, "These are the four sizes the PS4 uses.", kMuted);

    const int base = 760;
    int x = kLeft_;
    for (int i = 0; i < 4; i++) {
        if (!result_[i]) continue;
        f.image(result_[i], x, base - result_[i]->h);
        x += result_[i]->w + 56;
    }
    f.text(Face::Bold, 30, kLeft_, base + 56, "New", kPaper);
    if (p) {
        const int nx = kRight_ - 260;
        ImagePtr now = avatarOf(p, &Avatar::medium);
        drawAvatar(f, now, {nx, base - 260, 260, 260}, 0);
        f.text(Face::Bold, 30, nx, base + 56, now ? "Now" : "No avatar now", kMuted);
    }
    if (applying_) return;
    std::vector<Hint> h{{kCross, "Set avatar"}, {kCircle, "Keep editing"}};
    if (profiles_.size() > 1) h.push_back({kTriangle, "Switch profile"});
    hints(f, kLeft_, kFooterY, h);
}

void App::drawDone(Frame& f) {
    if (applied_ && result_[0]) {
        f.image(result_[0], kLeft_, 300);
        // The lamp comes on: a warm outline sweeps outwards once and settles.
        float t = std::min(1.0f, screenAge_ / 0.45f), e = 1 - (1 - t) * (1 - t) * (1 - t);
        int d = int(4 + 12 * e);
        int radius = edit_.shape == Shape::Circle ? 220 + d : edit_.shape == Shape::Rounded ? 97 + d : 10;
        f.stroke({kLeft_ - d, 300 - d, 440 + 2 * d, 440 + 2 * d}, kTungsten, radius, 5);
    }
    const int x = applied_ ? kLeft_ + 440 + 96 : kLeft_;
    int y = applied_ ? 470 : 400;
    for (const std::string& l : f.fonts.wrap(Face::Title, 60, doneTitle_, kRight_ - x)) { f.text(Face::Title, 60, x, y, l, kPaper); y += 70; }
    paragraph(f, Face::Text, 32, x, y + 6, 900, 46, doneText_, kPaper);
    hints(f, kLeft_, kFooterY, {{kCross, applied_ ? "Done" : "Back"}});
}

void App::drawNoAccess(Frame& f) {
    f.text(Face::Title, 60, kLeft_, 440, "Can't reach the profile pictures", kPaper);
    paragraph(f, Face::Text, 34, kLeft_, 510, 1100, 48,
              "Avatar Studio needs GoldHEN for this. Close the app, load GoldHEN, then open the app again. If GoldHEN is already loaded, restart the PS4 and load it again.", kPaper);
}

// ---- Sheets and messages ---------------------------------------------------

void App::drawSheet(Frame& f) {
    float t = std::min(1.0f, sheetAge_ / 0.16f), e = 1 - (1 - t) * (1 - t);
    f.setOpacity(e);
    f.fill({0, 0, kScreenW, kScreenH}, 0xB010191C);
    const int w = 900, rise = int((1 - e) * 24);
    auto panel = [&](int h) {
        Rect r{(kScreenW - w) / 2, (kScreenH - h) / 2 + rise, w, h};
        f.fill(r, 0xFF223A40, 24);
        return r;
    };
    if (sheet_ == Sheet::Profiles) {
        const int rowH = 112, shown = std::min(5, int(profiles_.size()));
        const int first = std::clamp(profileFocus_ - shown / 2, 0, int(profiles_.size()) - shown);
        Rect r = panel(140 + shown * rowH + 104);
        f.text(Face::Title, 44, r.x + 48, r.y + 82, "Choose a profile", kPaper);
        for (int i = 0; i < shown; i++) {
            const Profile& p = profiles_[size_t(first + i)];
            const Rect q{r.x + 32, r.y + 124 + i * rowH, w - 64, rowH - 8};
            const bool on = first + i == profileFocus_;
            if (on) { f.fill(q, kWell, 14); f.stroke(q, kTungsten, 14, 4); }
            drawAvatar(f, avatarOf(&p, &Avatar::small), {q.x + 16, q.y + 12, 80, 80}, 8);
            f.text(on ? Face::Bold : Face::Text, 32, q.x + 124, q.y + 63, f.fonts.ellipsize(Face::Bold, 32, p.name, q.w - 160), kPaper);
        }
        hints(f, r.x + 48, r.bottom() - 58, {{kCross, "Choose"}, {kCircle, "Cancel"}});
    } else if (sheet_ == Sheet::Restore) {
        Rect r = panel(340);
        f.text(Face::Title, 44, r.x + 48, r.y + 86, applying_ ? "Restoring" : "Restore the original avatar?", kPaper);
        std::string who = profile() ? profile()->name : "";
        paragraph(f, Face::Text, 30, r.x + 48, r.y + 142, w - 96, 42, "Puts back the avatar " + who + " had before you first changed it here.", kPaper);
        if (!applying_) hints(f, r.x + 48, r.bottom() - 62, {{kCross, "Restore"}, {kCircle, "Cancel"}});
    } else {
        Rect r = panel(620);
        int x = r.x + 48, y = r.y + 86;
        f.text(Face::Title, 44, x, y, "More", kPaper);
        y += 66;
        auto line = [&](const char* a, const std::string& b) {
            f.text(Face::Text, 30, x, y, a, kMuted);
            f.text(Face::Text, 30, x + 220, y, f.fonts.ellipsize(Face::Text, 30, b, w - 96 - 220), kPaper);
            y += 48;
        };
        line("FTP address", address_.empty() ? "Not connected" : address_ + ", port 2121");
        line("Inbox", svc_.places.inbox);
        line("Version", kVersion);
        y += 34;
        f.text(Face::Bold, 32, x, y, "Menu report", kPaper);
        std::string body = reporting_ ? "Reading the PS4 menu files. This can take a minute."
                           : reportText_.empty()
                               ? "Lists the names your PS4 menu uses for its avatar page. They're needed to open this app from Change avatar. It only reads; nothing is changed."
                               : reportText_;
        paragraph(f, Face::Text, 30, x, y + 48, w - 96, 42, body, reportText_.empty() ? kMuted : kPaper);
        if (!reporting_) hints(f, x, r.bottom() - 62, {{kCross, "Save menu report"}, {kCircle, "Close"}});
    }
    f.setOpacity(1);
}

void App::drawToast(Frame& f) {
    if (toastAge_ > 4 || toast_.empty()) return;
    float in = std::min(1.0f, toastAge_ / 0.14f), out = std::min(1.0f, (4 - toastAge_) / 0.25f);
    f.setOpacity(std::min(in, out));
    std::string s = f.fonts.ellipsize(Face::Text, 30, toast_, 1500);
    int w = f.fonts.width(Face::Text, 30, s) + 72;
    Rect r{(kScreenW - w) / 2, 18, w, 60};
    f.fill(r, kPaper, 30);
    f.text(Face::Text, 30, r.x + 36, r.y + 41, s, kInk);
    f.setOpacity(1);
}

}  // namespace av
