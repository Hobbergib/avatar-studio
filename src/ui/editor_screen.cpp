// What the editor looks like.
#include <algorithm>
#include <cmath>
#include "app.h"
#include "backdrops.h"
#include "layout.h"

namespace av {

const Pixel kPenColors[kPenColorCount] = {
    0xFFFFFFFF, 0xFF111111, 0xFF8A8F94, 0xFF7A4A2B, 0xFFE23B3B, 0xFFF27C2E, 0xFFFFD23E, 0xFF5BBF4A, 0xFF1E7E4F, 0xFF25B8B2,
    0xFF6FC8F5, 0xFF2E7CF0, 0xFF1E3A9E, 0xFF7E4BD8, 0xFFC04FD0, 0xFFFF5FA2, 0xFFFFB7C9, 0xFFFFDDB8, 0xFFC98E62, 0xFF6B4330,
};
const float kPenSizes[kPenSizeCount] = {4, 7, 11, 16, 23, 32, 44, 60, 82, 110};

namespace {

constexpr int kMid = (kRowH - 4) / 2, kValueX = kPanelX + 330, kValueR = kPanelX + kPanelW - 40;
constexpr int kDrop = 70, kScenePitch = 142;

const char* const kPenNames[] = {"Pen", "Brush", "Marker", "Neon", "Spray", "Eraser"};

// Nothing, a colour or a small picture of a scene.
void swatch(Frame& f, const Rect& r, int i, const std::vector<ImagePtr>& scenes, int radius) {
    if (i >= kBackdropCount) {
        const size_t k = size_t(i - kBackdropCount);
        if (k < scenes.size() && scenes[k]->w == r.w) f.image(scenes[k], r.x, r.y, radius);
        else f.fill(r, 0xC01B2E33, radius);
    } else if (kBackdrops[i].color) {
        f.fill(r, kBackdrops[i].color, radius);
    } else {
        f.stroke(r, kMuted, radius, 2);
        const float d = float(r.w) * 0.24f;
        f.line(float(r.x) + d, float(r.bottom()) - d, float(r.right()) - d, float(r.y) + d, 2, kMuted);
    }
}

std::string percent(double v) { return std::to_string(int(std::lround(v * 100))) + "%"; }

}  // namespace

Rect dropRect(int i) {
    if (i < kBackdropCount) return {kPanelX + 7 + i * 84, kViewY, kDrop, kDrop};
    i -= kBackdropCount;
    const int top = i < kLandscapes ? kViewY + 134 : kViewY + 466;
    return {kPanelX + i % 6 * kScenePitch, top + i % kLandscapes / 6 * kScenePitch, kSceneThumb, kSceneThumb};
}

Rect penRect(int row, int i) {
    if (row == 0) return {kPanelX + i * kScenePitch, kViewY, 128, 128};
    if (row < 3) return {kPanelX + 7 + i * 84, kViewY + 200 + (row - 1) * 84, kDrop, kDrop};
    return {kPanelX, kViewY + 396, kPanelW, kRowH - 4};
}

// ---- Hints -----------------------------------------------------------------

bool App::backdropHidden() const {
    return picture_ && !edit_.cut && picture_->level[0].opaque && edit_.zoom >= 1;
}

std::vector<Hint> App::editHints() const {
    switch (panel_) {
        case Panel::Backdrops: {
            std::vector<Hint> h{{kCross, "Choose"}, {kCircle, "Cancel"}};
            if (cutting_ && !cutLayer_) h.push_back({kTriangle, "Stop"});
            else if (backdropHidden()) h.push_back({kTriangle, "Remove the picture's background"});
            return h;
        }
        case Panel::Draw:
            return {{kCross, "Draw"}, {kCircle, "Done"}, {kSquare, "Undo"}, {kTriangle, "Clear"}, {kPadAll, "Pen and colour"}, {kL1 | kR1, "Size"}};
        case Panel::Layers: {
            std::vector<Hint> h{{kCross, chosen_ ? "Change" : "Edit"}, {kCircle, "Back"}, {kSquare, "Undo"}};
            if (chosen_) h.push_back({kTriangle, "Remove"});
            if (stackSize() > 1) h.push_back({kL1 | kR1, "Reorder"});
            return h;
        }
        case Panel::Layer: {
            const std::vector<LayerRow> rows = layerRows();
            const LayerRow r = rows[size_t(std::min(layerRow_, int(rows.size()) - 1))];
            const bool cuttingThis = cutting_ && cutLayer_ == chosen_;
            const char* what = "Done";
            if (r == LayerRow::Remove) what = "Remove";
            if (r == LayerRow::CutOut) what = cuttingThis ? "Stop" : "Change";
            std::vector<Hint> h{{kCross, what}, {kCircle, "Back"}, {kSquare, "Undo"}, {kOptions, "Preview"}};
            return h;
        }
        case Panel::Main: break;
    }
    const char* what = nullptr;
    switch (EditRow(row_)) {
        case EditRow::CutOut: what = cutting_ && !cutLayer_ ? "Stop" : edit_.cut ? "Put it back" : "Remove"; break;
        case EditRow::Backdrop: what = "Choose"; break;
        case EditRow::Advanced: what = advanced_ ? "Turn off" : "Turn on"; break;
        case EditRow::Draw: what = "Draw"; break;
        case EditRow::Sticker: what = "Choose a picture"; break;
        case EditRow::Layers: what = "Open"; break;
        default: break;
    }
    std::vector<Hint> h{{kCross, what ? what : "Preview"}, {kCircle, "Back"}, {kSquare, "Undo"}, {kTriangle, "Start over"}};
    if (what) h.push_back({kOptions, "Preview"});
    return h;
}

std::vector<Hint> App::stickHints() const {
    if (screen_ != Screen::Edit || panel_ == Panel::Backdrops) return {};
    if (panel_ == Panel::Draw) return {{kStickL, "Cursor"}};
    if (panel_ != Panel::Main && chosen_) return {{kStickL, "Move"}, {kStickR, "Size and turn"}};
    return {{kStickL, "Move"}, {kStickR, "Zoom"}};
}

// ---- Rows ------------------------------------------------------------------

void App::drawFocus(Frame& f, int y) {
    const Rect r{kPanelX, y, kPanelW, kRowH - 4};
    f.fill(r, 0xD01B2E33, 14);
    f.stroke(r, kTungsten, 14, 4);
}

void App::drawRow(Frame& f, int y, float heat, const char* label) {
    f.text(Face::Text, 30, kPanelX + 32, y + kMid + 11, label, blend(kMuted, kPaper, heat));
}

// A value with chevrons that show left and right change it. `beside` draws
// something that belongs to it and ends at `right`.
void App::drawArrows(Frame& f, int y, float heat, const std::string& s, bool less, bool more, const std::function<void(int right)>& beside) {
    const float m = float(y + kMid);
    const auto chevron = [&](float tip, float back, bool on) {
        if (heat <= 0) return;
        const Pixel c = faint(on ? kTungsten : kMuted, heat * (on ? 1 : 0.35f));
        f.line(back, m - 9, tip, m, 3, c);
        f.line(tip, m, back, m + 9, 3, c);
    };
    chevron(kValueR + 19, kValueR + 11, more);
    Stage& value = values_[int(panel_) * kScreenH + y];
    value.show(clock_, s, 0.14f);
    value.draw(f, clock_, [&] {
        const int x = kValueR - f.fonts.width(Face::Text, 30, s);
        chevron(float(x - 24), float(x - 16), less);
        f.text(Face::Text, 30, x, y + kMid + 11, s, blend(kMuted, kPaper, heat));
        if (beside) beside(x - 44);
    });
}

// `at` and `zero` are places on the track, 0..1.
void App::drawSlider(Frame& f, int y, float heat, float at, float zero, const std::string& s) {
    const Pixel ink = blend(kMuted, kPaper, heat);
    const int w = kValueR - kValueX - 100, m = y + kMid;
    const int z = kValueX + int(float(w) * zero + 0.5f), x = kValueX + int(float(w) * std::clamp(at, 0.0f, 1.0f) + 0.5f);
    f.fill({kValueX, m - 3, w, 6}, blend(0xFF2B454B, kRaised, heat), 3);
    if (x != z) f.fill({std::min(z, x), m - 3, std::abs(x - z), 6}, ink, 3);
    if (zero > 0) f.fill({z - 1, m - 10, 2, 20}, blend(0xFF4A666B, kMuted, heat));
    f.fill({x - 13, m - 13, 26, 26}, blend(kMuted, kTungsten, heat), 13);
    f.text(Face::Text, 30, kValueR - f.fonts.width(Face::Text, 30, s), m + 11, s, ink);
}

// A row that leads somewhere.
void App::drawOpen(Frame& f, int y, float heat, const std::string& s) {
    const float x = float(kValueR), m = float(y + kMid);
    const Pixel c = blend(faint(kMuted, 0.6f), kTungsten, heat);
    f.line(x + 6, m - 9, x + 15, m, 3, c);
    f.line(x + 15, m, x + 6, m + 9, 3, c);
    f.text(Face::Text, 30, kValueR - 8 - f.fonts.width(Face::Text, 30, s), y + kMid + 11, s, blend(kMuted, kPaper, heat));
}

void App::drawCutRow(Frame& f, int y, float heat, int id, bool cut) {
    if (cutting_ && cutLayer_ == id) {
        const int done = std::clamp(int(*cutPercent_), 0, 100), w = kValueR - kValueX - 100, m = y + kMid;
        const std::string s = std::to_string(done) + "%";
        f.fill({kValueX, m - 4, w, 8}, blend(0xFF2B454B, kRaised, heat), 4);
        if (done) f.fill({kValueX, m - 4, std::max(8, w * done / 100), 8}, kTungsten, 4);
        f.text(Face::Text, 30, kValueR - f.fonts.width(Face::Text, 30, s), m + 11, s, blend(kMuted, kPaper, heat));
    } else {
        drawArrows(f, y, heat, cut ? "On" : "Off", cut, !cut);
    }
}

// ---- The editor ------------------------------------------------------------

void App::drawEdit(Frame& f) {
    f.text(Face::Title, 44, kLeft_, 132, f.fonts.ellipsize(Face::Title, 44, pictureName_, kView), kPaper);
    views_.draw(f, clock_, [&] { if (view_) f.image(view_, kLeft_, kViewY, 6); });
    if (outline_ > 0) drawOutline(f);
    if (cursorIn_ > 0) drawCursor(f);
    panels_.draw(f, clock_, [&] {
        switch (panel_) {
            case Panel::Main: drawMainPanel(f); break;
            case Panel::Backdrops: drawBackdropPanel(f); break;
            case Panel::Draw: drawPenPanel(f); break;
            case Panel::Layers: drawLayersPanel(f); break;
            case Panel::Layer: drawLayerPanel(f); break;
        }
    });
}

// Shows which layer the sticks move.
void App::drawOutline(Frame& f) {
    const Layer* l = nullptr;
    for (const Layer& q : edit_.layers) if (q.id == chosen_) l = &q;
    if (!l) return;
    double c[4][2];
    layerCorners(*l, c);
    f.pushClip({kLeft_ - 3, kViewY - 3, kView + 6, kView + 6});
    f.push(0, 0, outline_);
    for (int pass = 0; pass < 2; pass++)  // dark under light, to be seen on anything
        for (int i = 0; i < 4; i++) {
            const double *a = c[i], *b = c[(i + 1) & 3];
            f.line(float(kLeft_ + a[0] * kView), float(kViewY + a[1] * kView), float(kLeft_ + b[0] * kView), float(kViewY + b[1] * kView),
                   pass ? 3.0f : 7.0f, pass ? kTungsten : 0x70000000);
        }
    f.pop();
    f.popClip();
}

void App::drawCursor(Frame& f) {
    const int x = kLeft_ + int(cursorX_ * kView + 0.5f), y = kViewY + int(cursorY_ * kView + 0.5f);
    const int r = std::max(6, int(kPenSizes[penSize_] * float(kView) / Ink::kSide / 2 + 0.5f)) + 2;
    f.push(0, 0, cursorIn_);
    f.stroke({x - r - 2, y - r - 2, 2 * r + 4, 2 * r + 4}, 0xB0000000, r + 2, 6);
    f.stroke({x - r, y - r, 2 * r, 2 * r}, Pen(pen_) == Pen::Eraser ? kPaper : kPenColors[penColor_] == 0xFF111111 ? 0xFFB9C4C2 : kPenColors[penColor_], r, 2);
    f.fill({x - 2, y - 2, 4, 4}, kPaper, 2);
    f.pop();
}

void App::drawMainPanel(Frame& f) {
    static const char* const labels[] = {"Turn", "Mirror", "Brightness", "Contrast", "Saturation", "Black and white", "Shape", "Remove background",
                                         "Background", "Advanced options", "Draw", "Add a sticker", "Layers"};
    drawFocus(f, kViewY + rowY_.px());
    for (int i = 0; i < int(EditRow::Count); i++) {
        const bool extra = i > int(EditRow::Advanced);
        if (extra && advancedIn_ <= 0) break;
        const int y = kViewY + i * kRowH - (extra ? int((1 - advancedIn_) * 14) : 0);
        const float h = rowHeat_.of(i);
        if (extra) f.push(0, 0, advancedIn_);
        drawRow(f, y, h, labels[i]);
        const auto adjust = [&](int v) { drawSlider(f, y, h, float(v + 100) / 200, 0.5f, v > 0 ? "+" + std::to_string(v) : std::to_string(v)); };
        switch (EditRow(i)) {
            case EditRow::Turn: drawArrows(f, y, h, std::to_string((edit_.mirror ? (4 - edit_.turns) % 4 : edit_.turns) * 90) + "\xC2\xB0", true, true); break;
            case EditRow::Mirror: drawArrows(f, y, h, edit_.mirror ? "On" : "Off", true, true); break;
            case EditRow::Brightness: adjust(edit_.brightness); break;
            case EditRow::Contrast: adjust(edit_.contrast); break;
            case EditRow::Saturation: adjust(edit_.saturation); break;
            case EditRow::BlackWhite: drawArrows(f, y, h, edit_.blackWhite ? "On" : "Off", true, true); break;
            case EditRow::Shape:
                drawArrows(f, y, h, edit_.shape == Shape::Square ? "Square" : edit_.shape == Shape::Rounded ? "Rounded" : "Circle", edit_.shape != Shape::Square, edit_.shape != Shape::Circle);
                break;
            case EditRow::CutOut: drawCutRow(f, y, h, 0, edit_.cut != nullptr); break;
            case EditRow::Backdrop: {
                const int now = sceneWanted_ >= 0 ? kBackdropCount + sceneWanted_ : edit_.backdrop;
                drawArrows(f, y, h, backdropName(now), now > 0, now + 1 < kBackdropCount + kSceneCount, [&](int right) {
                    const Rect r{right - 36, y + kMid - 18, 36, 36};
                    if (now < kBackdropCount) swatch(f, r, now, {}, 10);
                    else if (const ImagePtr t = smallScene(now - kBackdropCount)) f.image(t, r.x, r.y, 10);
                });
                break;
            }
            case EditRow::Advanced: drawArrows(f, y, h, advanced_ ? "On" : "Off", advanced_, !advanced_); break;
            case EditRow::Draw: drawOpen(f, y, h, ""); break;
            case EditRow::Sticker: drawOpen(f, y, h, ""); break;
            case EditRow::Layers: drawOpen(f, y, h, edit_.layers.empty() ? "" : std::to_string(stackSize())); break;
            case EditRow::Count: break;
        }
        if (extra) f.pop();
    }
}

ImagePtr App::smallScene(int i) {
    if (size_t(i) >= sceneThumbs_.size()) return nullptr;
    ImagePtr& t = sceneDots_[i];
    if (!t) t = std::make_shared<Image>(resize(*sceneThumbs_[size_t(i)], 36, 36));
    return t;
}

void App::drawBackdropPanel(Frame& f) {
    f.text(Face::Title, 44, kPanelX, 132, "Background", kPaper);
    const std::string name = backdropName(dropFocus_);
    dropName_.draw(f, clock_, Face::Text, 30, kRight_ - f.fonts.width(Face::Text, 30, name), 130, name, kMuted);
    const float in = sceneThumbs_.empty() ? 0 : std::clamp(float(clock_ - sceneThumbsBorn_) / 0.2f, 0.0f, 1.0f);
    for (int i = 0; i < kBackdropCount + kSceneCount; i++) {
        const Rect r = dropRect(i);
        if (i < kBackdropCount) { swatch(f, r, i, {}, 16); continue; }
        if (in < 1) swatch(f, r, i, {}, 12);
        if (in > 0) {
            f.setOpacity(in);
            swatch(f, r, i, sceneThumbs_, 12);
            f.setOpacity(1);
        }
    }
    f.text(Face::Text, 28, kPanelX, dropRect(kBackdropCount).y - 20, "Landscapes", kMuted);
    f.text(Face::Text, 28, kPanelX, dropRect(kBackdropCount + kLandscapes).y - 20, "Patterns", kMuted);
    f.stroke({dropX_.px() - 7, dropY_.px() - 7, dropW_.px() + 14, dropH_.px() + 14}, kTungsten, 20, 4);
    std::string note;
    if (cutting_ && !cutLayer_) note = "Removing the picture's background: " + std::to_string(std::clamp(int(*cutPercent_), 0, 100)) + "%";
    else if (backdropHidden()) note = "Your picture covers all of this. Remove its background to see the new one.";
    dropNote_.draw(f, clock_, Face::Text, 26, kPanelX, 962, note, kPaper);
}

// Samples of every pen in the chosen colour.
void App::makePenThumbs() {
    if (penThumbColor_ == penColor_) return;
    penThumbColor_ = penColor_;
    penThumbs_.clear();
    static const float wide[] = {11, 26, 26, 11, 44, 24};
    for (int i = 0; i < int(Pen::Count); i++) {
        Ink ink;
        const auto wave = [&](Pen pen, float w, float lift) {
            Stroke s(ink, pen, kPenColors[penColor_], w);
            for (int k = 0; k <= 16; k++) s.to(24 + float(k) * 5, 64 + lift * std::sin(float(k) / 16 * 6.2831853f));
            s.end();
            ink = s.ink();
        };
        if (Pen(i) == Pen::Eraser) {  // rubs a gap into some lines
            for (int k = 0; k < 4; k++) {
                Stroke s(ink, Pen::Pen, kPenColors[penColor_], 8);
                s.to(26, 34 + float(k) * 20); s.to(64, 34 + float(k) * 20); s.to(102, 34 + float(k) * 20);
                s.end();
                ink = s.ink();
            }
            wave(Pen::Eraser, wide[i], -20);
        } else {
            wave(Pen(i), wide[i], -26);
        }
        auto im = std::make_shared<Image>(128, 128);
        for (int y = 0; y < 128; y++)
            for (int x = 0; x < 128; x++) {
                const Pixel p = ink.get(x, y);
                const int a = alphaOf(p);
                im->row(y)[x] = a ? argb(a, std::min(255, redOf(p) * 255 / a), std::min(255, greenOf(p) * 255 / a), std::min(255, blueOf(p) * 255 / a)) : 0;
            }
        im->opaque = false;
        penThumbs_.push_back(im);
    }
}

void App::drawPenPanel(Frame& f) {
    makePenThumbs();
    f.text(Face::Title, 44, kPanelX, 132, "Draw", kPaper);
    for (int i = 0; i < int(Pen::Count); i++) {
        const Rect r = penRect(0, i);
        const float h = penHeat_.of(i);
        f.fill(r, blend(0xC01B2E33, kRaised, h), 14);
        f.text(Face::Text, 26, r.x + (r.w - f.fonts.width(Face::Text, 26, kPenNames[i])) / 2, r.bottom() + 34, kPenNames[i], blend(kMuted, kPaper, h));
    }
    penSamples_.show(clock_, std::to_string(penColor_), 0.14f);
    penSamples_.draw(f, clock_, [&] { for (int i = 0; i < int(Pen::Count); i++) f.image(penThumbs_[size_t(i)], penRect(0, i).x, penRect(0, i).y, 14); });
    for (int i = 0; i < kPenColorCount; i++) {
        const Rect r = penRect(1 + i / 10, i % 10);
        const int in = 7 - int(5 * colorHeat_.of(i));  // the chosen one is larger
        f.fill(r.inset(in), kPenColors[i], 35);
        if (i == 1) f.stroke(r.inset(in), 0xFF5F777B, 35, 2);  // black, on a dark panel
    }
    const Rect size = penRect(3, 0);
    if (penRow_ == 3) f.fill(size, 0xD01B2E33, 14);
    f.stroke({penX_.px() - (penH_.px() > 60 ? 6 : 0), penY_.px() - (penH_.px() > 60 ? 6 : 0), penW_.px() + (penH_.px() > 60 ? 12 : 0), penH_.px() + (penH_.px() > 60 ? 12 : 0)}, kTungsten,
             penW_.px() < 100 ? 41 : 18, 4);
    const float h = sizeHeat_;
    drawRow(f, size.y, h, "Size");
    drawSlider(f, size.y, h, float(penSize_) / float(kPenSizeCount - 1), 0, std::to_string(penSize_ + 1));
    paragraph(f, Face::Text, 28, kPanelX, size.bottom() + 74, kPanelW, 40,
              "Hold X or R2 to draw. You can also slide a finger over the touchpad to move the cursor, and press the touchpad to draw.", kMuted);
}

ImagePtr App::layerThumbOf(const Layer& l) {
    const std::shared_ptr<const void> key = l.ink ? std::shared_ptr<const void>(l.ink) : std::shared_ptr<const void>(l.cut ? l.cut : l.photo);
    for (const auto& t : layerThumbs_) if (t.first == key) return t.second;
    if (layerThumbs_.size() > 40) layerThumbs_.erase(layerThumbs_.begin(), layerThumbs_.begin() + 20);
    layerThumbs_.push_back({key, std::make_shared<Image>(layerThumb(l, 56))});
    return layerThumbs_.back().second;
}

void App::drawLayersPanel(Frame& f) {
    f.text(Face::Title, 44, kPanelX, 132, "Layers", kPaper);
    const std::string note = "Front first";
    f.text(Face::Text, 26, kRight_ - f.fonts.width(Face::Text, 26, note), 130, note, kMuted);
    const int scroll = listScroll_.px();
    f.pushClip({kPanelX, kViewY, kPanelW, kListShown * kListRowH});
    const Rect focus{kPanelX, kViewY + listY_.px() - scroll, kPanelW, kListRowH - 6};
    f.fill(focus, 0xD01B2E33, 14);
    f.stroke(focus, kTungsten, 14, 4);
    for (const auto& row : layerSpots_) {
        const int id = row.first, y = kViewY + row.second.y.px() - scroll;
        const Layer& l = row.second.look;
        f.push(0, 0, row.second.in);
        f.fill({kPanelX + 18, y + 7, 56, 56}, 0xFF2B454B, 8);
        f.image(layerThumbOf(l), kPanelX + 18, y + 7, 8);
        f.text(Face::Text, 30, kPanelX + 98, y + 46, f.fonts.ellipsize(Face::Text, 30, l.name, id ? kPanelW - 160 : kPanelW - 380), blend(kMuted, kPaper, layerHeat_.of(id)));
        if (!id) {
            const std::string what = "Main picture";
            f.text(Face::Text, 26, kPanelX + kPanelW - 32 - f.fonts.width(Face::Text, 26, what), y + 45, what, kMuted);
        }
        f.pop();
    }
    f.popClip();
    listNote_.draw(f, clock_, Face::Text, 28, kPanelX, kViewY + kListRowH + 50, edit_.layers.empty() ? "Stickers and drawings you add show up here." : "", kMuted);
}

void App::drawLayerPanel(Frame& f) {
    const Layer* l = nullptr;
    for (const Layer& q : edit_.layers) if (q.id == chosen_) l = &q;
    if (!l) return;
    f.text(Face::Title, 44, kPanelX, 132, f.fonts.ellipsize(Face::Title, 44, l->name, kPanelW), kPaper);
    drawFocus(f, kViewY + layerY_.px());
    const std::vector<LayerRow> rows = layerRows();
    const int place = placeOf(chosen_), top = stackSize() - 1;
    for (int i = 0; i < int(rows.size()); i++) {
        const int y = kViewY + i * kRowH;
        const float h = optionHeat_.of(i);
        static const char* const labels[] = {"Size", "Turn", "Mirror", "Opacity", "Remove background", "Order", "Remove this layer"};
        drawRow(f, y, h, labels[int(rows[size_t(i)])]);
        switch (rows[size_t(i)]) {
            case LayerRow::Size: drawSlider(f, y, h, float(std::log(l->size / 0.04) / std::log(3 / 0.04)), 0, percent(l->size)); break;
            case LayerRow::Angle: {
                const int a = int(std::lround(l->angle));
                drawSlider(f, y, h, float(l->angle + 180) / 360, 0.5f, std::to_string(a) + "\xC2\xB0");
                break;
            }
            case LayerRow::Mirror: drawArrows(f, y, h, l->mirror ? "On" : "Off", true, true); break;
            case LayerRow::Strength: drawSlider(f, y, h, float(l->strength) / 100, 0, percent(l->strength / 100.0)); break;
            case LayerRow::CutOut: drawCutRow(f, y, h, chosen_, l->cut != nullptr); break;
            case LayerRow::Order:
                drawArrows(f, y, h, top == 0 ? "" : place == top ? "In front" : place == 0 ? "At the back" : std::to_string(top - place + 1) + " of " + std::to_string(top + 1), place > 0, place < top);
                break;
            case LayerRow::Remove: case LayerRow::Count: break;
        }
    }
}

}  // namespace av
