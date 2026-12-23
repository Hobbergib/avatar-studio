// What the controller does in the editor.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

#include "../core/cutout.h"
#include "../core/dds.h"
#include "app.h"
#include "backdrops.h"
#include "layout.h"

extern "C" const unsigned char cutout_net[], cutout_net_end[];

namespace av {

constexpr size_t kMostLayers = 24;

// Squared response: gentle near the centre, quick at the rim.
static double curve(float v) { return double(v * std::fabs(v)); }

// ---- Coming and going ------------------------------------------------------

void App::gotPicture(const Entry& e, const std::shared_ptr<Mips>& m) {
    if (picking_) {
        picking_ = false;
        addSticker(e.name, m);
        show(Screen::Edit);
        return;
    }
    stopCutting();
    picture_ = m;
    pictureKey_ = keyOf(e);
    pictureName_ = e.name;
    edit_ = Edit();
    clampView(*picture_, edit_);
    start_ = edit_;
    undo_.clear();
    cuts_.clear();
    layerThumbs_.clear();
    chosen_ = 0;
    row_ = 0;
    rowY_.jump(0);
    panel_ = Panel::Main;
    viewStale_ = true;
    views_.forget();
    show(Screen::Edit);
}

void App::leaveEditor() {
    stopCutting();
    show(Screen::Browse);
}

void App::openPanel(Panel p, int direction) {
    panels_.change(clock_, direction * 56, 0, 0.22f);
    panel_ = p;
    sinceEdit_ = 9;
    gesture_ = false;
    if (p == Panel::Backdrops) {
        beforePanel_ = edit_;
        dropFocus_ = sceneWanted_ >= 0 ? kBackdropCount + sceneWanted_ : edit_.backdrop;
        wantScenes();
        const Rect r = dropRect(dropFocus_);
        dropX_.jump(float(r.x)); dropY_.jump(float(r.y)); dropW_.jump(float(r.w)); dropH_.jump(float(r.h));
    }
    if (p == Panel::Draw) {
        penReady_ = false;  // the button that opened this is still down
        const Rect r = penRect(penRow_, penRow_ == 0 ? pen_ : penRow_ == 3 ? 0 : penColor_ % 10);
        penX_.jump(float(r.x)); penY_.jump(float(r.y)); penW_.jump(float(r.w)); penH_.jump(float(r.h));
    }
    if (p == Panel::Layers) layerSpots_.clear();
    if (p == Panel::Layer) { layerRow_ = 0; layerY_.jump(0); }
}

// ---- Undo ------------------------------------------------------------------

void App::pushUndo(bool burst) {
    // A held button or a stick movement is undone as one step.
    if (!(burst && sinceEdit_ < 0.7f && !undo_.empty())) {
        undo_.push_back(edit_);
        if (undo_.size() > 100) undo_.erase(undo_.begin());
    }
    sinceEdit_ = 0;
}

void App::undo() {
    if (undo_.empty()) { say("Nothing to undo."); return; }
    const Edit was = edit_;
    edit_ = undo_.back();
    undo_.pop_back();
    sinceEdit_ = 9;
    sceneWanted_ = -1;
    if (was.cut != edit_.cut || was.scene != edit_.scene || was.backdrop != edit_.backdrop) views_.change(clock_, 0, 0, 0.18f, true);
    if (chosen_ && !chosenLayer()) {  // it was undone away
        chosen_ = idAt(stackSize() - 1);
        if (panel_ == Panel::Layer) openPanel(layerFrom_, -1);
    }
}

// ---- Input -----------------------------------------------------------------

void App::editInput(uint32_t press, const Pad& pad, float dt) {
    if (loading_) return;
    if (panel_ == Panel::Draw) { penInput(press, pad, dt); return; }
    if (panel_ == Panel::Backdrops) { backdropInput(press); return; }
    if (press & kOptions) { preparePreview(); return; }
    if (press & kSquare) undo();
    switch (panel_) {
        case Panel::Main: mainInput(press); break;
        case Panel::Layers: layersInput(press); break;
        case Panel::Layer: layerInput(press); break;
        default: break;
    }
    if (screen_ == Screen::Edit && !loading_) sticks(pad, dt);
}

int App::rowCount() const { return advanced_ ? int(EditRow::Count) : int(EditRow::Advanced) + 1; }

void App::mainInput(uint32_t press) {
    if (press & kUp && row_ > 0) { row_--; sinceEdit_ = 9; }
    if (press & kDown && row_ < rowCount() - 1) { row_++; sinceEdit_ = 9; }
    if (press & kLeft) adjustRow(-1);
    if (press & kRight) adjustRow(1);
    if (press & kTriangle && edit_ != start_) {
        pushUndo(false);
        views_.change(clock_, 0, 0, 0.18f, true);
        edit_ = start_;
        chosen_ = 0;
        sinceEdit_ = 9;
    }
    if (press & kCircle) { leaveEditor(); return; }
    if (!(press & kCross)) return;
    switch (EditRow(row_)) {
        case EditRow::CutOut: toggleCut(0); break;
        case EditRow::Backdrop: openPanel(Panel::Backdrops, 1); break;
        case EditRow::Advanced: setAdvanced(!advanced_); break;
        case EditRow::Draw: openPanel(Panel::Draw, 1); break;
        case EditRow::Sticker:
            if (edit_.layers.size() >= kMostLayers) { say("That's as many layers as fit. Remove one first."); break; }
            picking_ = true;
            show(Screen::Browse);
            break;
        case EditRow::Layers:
            if (!chosenLayer()) chosen_ = idAt(stackSize() - 1);
            openPanel(Panel::Layers, 1);
            break;
        default: preparePreview();
    }
}

void App::adjustRow(int dir) {
    const bool burst = holdTime_ > 0;
    const auto slide = [&](int& v) { alter(burst, [&] { v = std::clamp(v + dir * 5, -100, 100); }); };
    switch (EditRow(row_)) {
        case EditRow::Turn: alter(burst, [&] { dir > 0 ? turnRight(*picture_, edit_) : turnLeft(*picture_, edit_); }); break;
        case EditRow::Mirror: alter(burst, [&] { flip(edit_); }); break;
        case EditRow::Brightness: slide(edit_.brightness); break;
        case EditRow::Contrast: slide(edit_.contrast); break;
        case EditRow::Saturation: slide(edit_.saturation); break;
        case EditRow::BlackWhite: alter(burst, [&] { edit_.blackWhite = !edit_.blackWhite; }); break;
        case EditRow::Shape: alter(burst, [&] { edit_.shape = Shape(std::clamp(int(edit_.shape) + dir, 0, 2)); }); break;
        case EditRow::CutOut:
            if (cutting_ || (edit_.cut != nullptr) == (dir > 0)) break;
            toggleCut(0);
            break;
        case EditRow::Backdrop: {
            const int now = sceneWanted_ >= 0 ? kBackdropCount + sceneWanted_ : edit_.backdrop;
            const int next = std::clamp(now + dir, 0, kBackdropCount + kSceneCount - 1);
            if (next != now) setBackdrop(next);
            break;
        }
        case EditRow::Advanced: if (advanced_ != (dir > 0)) setAdvanced(dir > 0); break;
        default: break;
    }
}

void App::setAdvanced(bool on) {
    advanced_ = on;
    // Remembered for the next time the app starts.
    const std::string note = svc_.places.inbox + "/.advanced";
    jobs_.post(false, [=] {
        if (!on) { unlink(note.c_str()); return; }
        const int fd = open(note.c_str(), O_WRONLY | O_CREAT, 0777);
        if (fd >= 0) close(fd);
    }, [] {});
}

void App::sticks(const Pad& pad, float dt) {
    Layer* l = panel_ == Panel::Layers || panel_ == Panel::Layer ? chosenLayer() : nullptr;
    if (!pad.lx && !pad.ly && !pad.ry && !(l && pad.rx)) { gesture_ = false; return; }
    Edit before = edit_;
    if (l) {
        l->x = std::clamp(l->x + curve(pad.lx) * 0.8 * dt, -0.25, 1.25);
        l->y = std::clamp(l->y + curve(pad.ly) * 0.8 * dt, -0.25, 1.25);
        // One thing at a time: sizing shouldn't turn it a little as well.
        if (std::fabs(pad.rx) > std::fabs(pad.ry)) l->angle = std::remainder(l->angle + curve(pad.rx) * 160 * dt, 360.0);
        else l->size = std::clamp(l->size * std::exp(-curve(pad.ry) * 1.6 * dt), 0.04, 3.0);
    } else {
        zoomBy(edit_.cut ? *edit_.cut : *picture_, edit_, std::exp(-curve(pad.ry) * 1.6 * dt));
        pan(*picture_, edit_, curve(pad.lx) * 1.1 * dt, curve(pad.ly) * 1.1 * dt);
    }
    if (edit_ != before && !gesture_) {
        std::swap(edit_, before);
        pushUndo(false);
        std::swap(edit_, before);
        gesture_ = true;
    }
}

// ---- Backgrounds -----------------------------------------------------------

void App::wantScenes() {
    if (sceneThumbsAsked_) return;
    sceneThumbsAsked_ = true;
    auto got = std::make_shared<std::vector<ImagePtr>>();
    jobs_.post(true, [=] { *got = decodeSceneThumbs(); }, [=] { sceneThumbs_ = *got; sceneThumbsBorn_ = clock_; });
}

// Colours at once; painted ones as soon as they are decoded.
void App::setBackdrop(int i) {
    const int scene = i - kBackdropCount;
    const auto use = [&](const MipsPtr& m) {
        views_.change(clock_, 0, 0, 0.18f, true);
        const auto set = [&] { edit_.backdrop = i; edit_.scene = m; };
        if (panel_ == Panel::Backdrops) set();  // one step, however long the person looks around
        else alter(true, set);
    };
    sceneWanted_ = -1;
    if (scene < 0) { use(nullptr); return; }
    sceneOrder_.erase(std::remove(sceneOrder_.begin(), sceneOrder_.end(), scene), sceneOrder_.end());
    sceneOrder_.push_back(scene);
    const auto have = scenes_.find(scene);
    if (have != scenes_.end()) { use(have->second); return; }
    sceneWanted_ = scene;
    auto got = std::make_shared<Mips>();
    jobs_.post(true, [=] { Image im; if (decodeScene(scene, im)) *got = buildMips(im); }, [=] {
        if (got->level.empty()) return;
        scenes_[scene] = got;
        while (scenes_.size() > 6) {
            scenes_.erase(sceneOrder_.front());
            sceneOrder_.erase(sceneOrder_.begin());
        }
        if (sceneWanted_ == scene && picture_) setBackdrop(i);
    });
}

void App::backdropInput(uint32_t press) {
    // A row of colours, then rows of six.
    const int before = dropFocus_;
    int row = dropFocus_ < kBackdropCount ? 0 : 1 + (dropFocus_ - kBackdropCount) / 6;
    int col = row ? (dropFocus_ - kBackdropCount) % 6 : dropFocus_;
    if (press & kLeft && col > 0) col--;
    if (press & kRight && col < (row ? 5 : kBackdropCount - 1)) col++;
    if (press & kUp && row > 0) { if (--row == 0) col = (col * (kBackdropCount - 1) + 2) / 5; }
    if (press & kDown && row < kSceneCount / 6) { if (row++ == 0) col = (col * 5 + 4) / (kBackdropCount - 1); }
    dropFocus_ = row ? kBackdropCount + (row - 1) * 6 + col : col;
    const Rect r = dropRect(dropFocus_);
    dropX_.to = float(r.x); dropY_.to = float(r.y); dropW_.to = float(r.w); dropH_.to = float(r.h);
    if (dropFocus_ != before) setBackdrop(dropFocus_);
    if (press & kTriangle && ((cutting_ && !cutLayer_) || backdropHidden())) toggleCut(0);
    if (press & kCircle) {
        sceneWanted_ = -1;
        if (edit_ != beforePanel_) views_.change(clock_, 0, 0, 0.18f, true);
        edit_ = beforePanel_;
        openPanel(Panel::Main, -1);
    } else if (press & (kCross | kOptions)) {
        if (edit_ != beforePanel_) {
            std::swap(edit_, beforePanel_);
            pushUndo(false);
            std::swap(edit_, beforePanel_);
        }
        openPanel(Panel::Main, -1);
    }
}

// ---- Removing the background -----------------------------------------------

void App::stopCutting() {
    if (cutStop_) *cutStop_ = true;
    cutTicket_++;
    cutting_ = false;
}

void App::useCut(int id, const MipsPtr& whole, const MipsPtr& cut) {
    Layer* l = nullptr;
    for (Layer& q : edit_.layers) if (id && q.id == id) l = &q;
    if (id ? !l || l->photo != whole : picture_ != whole) return;  // gone in the meantime
    penUp();
    views_.change(clock_, 0, 0, 0.3f, true);
    const auto set = [&](Edit& e) {
        for (Layer& q : e.layers) if (id && q.id == id) q.cut = cut;
        if (id) return;
        e.cut = cut;
        clampView(*picture_, e);
    };
    if (panel_ == Panel::Backdrops) {  // a step of its own, also if the background is then left as it was
        undo_.push_back(beforePanel_);
        set(beforePanel_);
        set(edit_);
    } else {
        alter(false, [&] { set(edit_); });
        sinceEdit_ = 9;
    }
}

void App::toggleCut(int id) {
    if (cutting_) {
        if (cutLayer_ == id) { stopCutting(); say("Stopped. The background is still there."); }
        else say("Another background is still being removed.");
        return;
    }
    const Layer* l = nullptr;
    for (const Layer& q : edit_.layers) if (id && q.id == id) l = &q;
    if (id && (!l || !l->photo)) return;
    const MipsPtr whole = l ? l->photo : picture_;
    if (l ? l->cut : edit_.cut) { useCut(id, whole, nullptr); return; }
    for (auto& c : cuts_) if (c.first == whole) { useCut(id, whole, c.second); return; }

    cutting_ = true;
    cutLayer_ = id;
    const int ticket = ++cutTicket_;
    cutStop_ = std::make_shared<std::atomic<bool>>(false);
    cutPercent_ = std::make_shared<std::atomic<int>>(0);
    if (!cutPool_) cutPool_.reset(new Pool(3, true));
    auto stop = cutStop_;
    auto percent = cutPercent_;
    Pool* pool = cutPool_.get();
    auto image = std::make_shared<Image>();
    auto cut = std::make_shared<Mips>();
    auto ok = std::make_shared<CutError>(CutError::None);
    const std::string name = l ? l->name : pictureName_;
    jobs_.post(true, [=] {
        *ok = removeBackground(cutout_net, size_t(cutout_net_end - cutout_net), whole->level[0], *pool,
                               [&](float done) { *percent = int(done * 100); return !*stop; }, *image);
        if (*ok == CutError::None) *cut = buildMips(*image);
    }, [=] {
        if (ticket != cutTicket_) return;
        cutting_ = false;
        if (*ok == CutError::NothingFound) { say("No clear subject was found in this picture, so nothing was removed."); return; }
        if (*ok != CutError::None) { say("The background could not be removed."); return; }
        cuts_.push_back({whole, cut});
        useCut(id, whole, cut);
        saveCut(name, image);
    });
}

// Keeps a copy with real transparency where the person can get at it.
void App::saveCut(const std::string& name, const std::shared_ptr<Image>& image) {
    std::string stem = name.substr(0, name.rfind('.') == std::string::npos ? name.size() : name.rfind('.'));
    for (char& c : stem) if (c == '/' || c == '\\' || c == ':' || static_cast<unsigned char>(c) < 32) c = ' ';
    if (stem.empty() || stem[0] == '.') stem = "picture" + stem;
    if (stem.size() > 80) {
        size_t cut = 80;
        while (cut > 0 && (static_cast<unsigned char>(stem[cut]) & 0xC0) == 0x80) cut--;  // whole characters only
        stem.resize(cut);
    }
    const std::string folder = svc_.places.inbox;
    auto file = std::make_shared<std::string>();
    jobs_.post(false, [=] {
        const std::vector<uint8_t> png = encodePng(*image);
        for (int i = 1; !png.empty() && i < 100; i++) {
            const std::string to = stem + "-cutout" + (i > 1 ? "-" + std::to_string(i) : "") + ".png", path = folder + "/" + to, part = path + ".part";
            std::vector<uint8_t> there;
            if (readFile(path, there, 64u << 20)) {
                if (there == png) { *file = to; return; }  // already saved, the same
                continue;                                  // something else has this name
            }
            const int fd = open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0777);
            if (fd < 0) return;
            size_t done = 0;
            while (done < png.size()) {
                const ssize_t n = write(fd, png.data() + done, png.size() - done);
                if (n <= 0) break;
                done += size_t(n);
            }
            const bool whole = close(fd) == 0 && done == png.size();
            if (whole && rename(part.c_str(), path.c_str()) == 0) *file = to;
            else unlink(part.c_str());
            return;
        }
    }, [=] {
        say(file->empty() ? "Background removed. The copy without it could not be saved; the storage may be full."
                          : "Background removed. A see-through copy is in the Inbox: " + *file);
    });
}

// ---- Layers ----------------------------------------------------------------

Layer* App::chosenLayer() {
    for (Layer& l : edit_.layers) if (chosen_ && l.id == chosen_) return &l;
    return nullptr;
}

int App::placeOf(int id) const {
    for (int i = 0; i < int(edit_.layers.size()); i++)
        if (id && edit_.layers[size_t(i)].id == id) return i < edit_.depth ? i : i + 1;
    return edit_.depth;  // the main picture
}
int App::idAt(int place) const {
    place = std::clamp(place, 0, stackSize() - 1);
    return place == edit_.depth ? 0 : edit_.layers[size_t(place < edit_.depth ? place : place - 1)].id;
}

void App::moveInStack(int id, int by) {
    const int from = placeOf(id), to = from + by;
    if (to < 0 || to >= stackSize()) return;
    std::vector<int> order;
    for (int i = 0; i < stackSize(); i++) order.push_back(idAt(i));
    std::swap(order[size_t(from)], order[size_t(to)]);
    alter(holdTime_ > 0, [&] {
        std::vector<Layer> now;
        for (int i = 0; i < int(order.size()); i++) {
            if (!order[size_t(i)]) { edit_.depth = i; continue; }
            for (const Layer& l : edit_.layers) if (l.id == order[size_t(i)]) now.push_back(l);
        }
        edit_.layers = std::move(now);
    });
}

void App::removeLayer(int id) {
    const int place = placeOf(id);
    if (!id || cutLayer_ == id) stopCutting();
    if (!id) return;
    alter(false, [&] {
        for (size_t i = 0; i < edit_.layers.size(); i++)
            if (edit_.layers[i].id == id) {
                if (int(i) < edit_.depth) edit_.depth--;
                edit_.layers.erase(edit_.layers.begin() + long(i));
                break;
            }
    });
    chosen_ = idAt(place - 1);
    if (panel_ == Panel::Layer) openPanel(layerFrom_, -1);
}

void App::addSticker(const std::string& name, const MipsPtr& m) {
    Layer l;
    l.id = nextId_++;
    l.name = name;
    l.photo = m;
    pushUndo(false);
    sinceEdit_ = 9;
    edit_.layers.push_back(l);
    chosen_ = l.id;
    layerFrom_ = Panel::Main;
    openPanel(Panel::Layer, 1);
}

void App::layersInput(uint32_t press) {
    const int place = placeOf(chosen_);
    if (press & kUp && place + 1 < stackSize()) chosen_ = idAt(place + 1);
    if (press & kDown && place > 0) chosen_ = idAt(place - 1);
    if (press & kR1) moveInStack(chosen_, 1);
    if (press & kL1) moveInStack(chosen_, -1);
    if (press & kTriangle) {
        if (chosen_) removeLayer(chosen_);
        else say("This is the main picture. Go back to choose another one.");
    }
    if (press & kCircle) openPanel(Panel::Main, -1);
    else if (press & kCross) {
        layerFrom_ = Panel::Layers;
        if (chosen_) openPanel(Panel::Layer, 1);
        else openPanel(Panel::Main, -1);
    }
}

// Keeps the list's parts moving to where they belong.
void App::stepList(float dt) {
    const int n = stackSize(), focus = n - 1 - placeOf(chosen_);
    const bool fresh = layerSpots_.empty();
    for (auto& s : layerSpots_) s.second.there = false;
    for (int place = 0; place < n; place++) {
        const int id = idAt(place);
        const auto got = layerSpots_.insert({id, Spot()});
        Spot& s = got.first->second;
        const float y = float((n - 1 - place) * kListRowH);
        if (got.second) { s.y.jump(y); s.in = fresh ? 1 : 0; }
        s.y.to = y;
        s.there = true;
        if (!id) { s.look.photo = picture_; s.look.cut = edit_.cut; s.look.name = pictureName_; }
        for (const Layer& l : edit_.layers) if (l.id == id) s.look = l;
    }
    for (auto i = layerSpots_.begin(); i != layerSpots_.end();) {
        Spot& s = i->second;
        s.y.step(dt, 700);
        s.in = std::clamp(s.in + (s.there ? dt : -dt) / 0.14f, 0.0f, 1.0f);
        if (s.there || s.in > 0) i++;
        else i = layerSpots_.erase(i);
    }
    listY_.to = float(focus * kListRowH);
    const float top = float(std::max(0, focus - kListShown + 1) * kListRowH), bottom = float(std::min(focus, std::max(0, n - kListShown)) * kListRowH);
    listScroll_.to = std::clamp(listScroll_.to, top, std::max(top, bottom));
    if (fresh) { listY_.jump(listY_.to); listScroll_.jump(listScroll_.to); }
    listY_.step(dt, 700);
    listScroll_.step(dt, 400);
}

std::vector<LayerRow> App::layerRows() const {
    std::vector<LayerRow> rows{LayerRow::Size, LayerRow::Angle, LayerRow::Mirror, LayerRow::Strength};
    for (const Layer& l : edit_.layers) if (l.id == chosen_ && l.photo) rows.push_back(LayerRow::CutOut);
    rows.push_back(LayerRow::Order);
    rows.push_back(LayerRow::Remove);
    return rows;
}

void App::layerInput(uint32_t press) {
    const std::vector<LayerRow> rows = layerRows();
    if (!chosenLayer()) return;
    if (press & kUp && layerRow_ > 0) { layerRow_--; sinceEdit_ = 9; }
    if (press & kDown && layerRow_ + 1 < int(rows.size())) { layerRow_++; sinceEdit_ = 9; }
    if (press & kLeft) adjustLayer(-1);
    if (press & kRight) adjustLayer(1);
    if (press & kCircle) { openPanel(layerFrom_, -1); return; }
    if (!(press & kCross)) return;
    switch (rows[size_t(layerRow_)]) {
        case LayerRow::CutOut: toggleCut(chosen_); break;
        case LayerRow::Remove: removeLayer(chosen_); break;
        default: openPanel(layerFrom_, -1);
    }
}

void App::adjustLayer(int dir) {
    Layer& l = *chosenLayer();
    const bool burst = holdTime_ > 0;
    switch (layerRows()[size_t(layerRow_)]) {
        case LayerRow::Size: alter(burst, [&] { l.size = std::clamp(std::round(l.size * 50 + dir) / 50, 0.04, 3.0); }); break;
        case LayerRow::Angle: alter(burst, [&] { l.angle = std::remainder((std::floor(l.angle / 5 + (dir > 0 ? 1e-6 : 1 - 1e-6)) + dir) * 5, 360.0); }); break;
        case LayerRow::Mirror: alter(burst, [&] { l.mirror = !l.mirror; }); break;
        case LayerRow::Strength: alter(burst, [&] { l.strength = std::clamp(l.strength + dir * 5, 10, 100); }); break;
        case LayerRow::CutOut: if (!cutting_ && (l.cut != nullptr) != (dir > 0)) toggleCut(chosen_); break;
        case LayerRow::Order: moveInStack(chosen_, dir); break;
        default: break;
    }
}

// ---- Drawing by hand -------------------------------------------------------

static bool untouched(const Layer& l) {
    return l.ink && l.x == 0.5 && l.y == 0.5 && l.size == 1 && l.angle == 0 && !l.mirror && l.strength == 100;
}

void App::penUp() {
    if (!stroke_) return;
    stroke_->end();
    for (Layer& l : edit_.layers) if (l.id == strokeLayer_) l.ink = std::make_shared<Ink>(stroke_->ink());
    stroke_.reset();
    viewStale_ = true;
}

void App::penInput(uint32_t press, const Pad& pad, float dt) {
    // The cursor.
    float dx = float(curve(pad.lx)) * 0.75f * dt, dy = float(curve(pad.ly)) * 0.75f * dt;
    if (pad.touching && touched_) {  // like a laptop's touchpad
        dx += (pad.tx - touchX_) * 1.35f;
        dy += (pad.ty - touchY_) * 0.66f;  // it is half as high as wide
    }
    touched_ = pad.touching;
    touchX_ = pad.tx; touchY_ = pad.ty;
    cursorX_ = std::clamp(cursorX_ + dx, 0.0f, 1.0f);
    cursorY_ = std::clamp(cursorY_ + dy, 0.0f, 1.0f);

    const bool down = held_ & (kCross | kR2 | kTouch);
    if (!down) penReady_ = true;
    if (stroke_ && !down) penUp();
    if (stroke_ || (down && penReady_)) {
        const bool current = !viewStale_ && !viewDraft_ && viewOf_ == edit_;
        if (!stroke_) {
            // Lines go into the drawing in front, or into a new one.
            const int front = idAt(stackSize() - 1);
            Layer* l = nullptr;
            for (Layer& q : edit_.layers) if (q.id == front && untouched(q)) l = &q;
            if (!l && Pen(pen_) == Pen::Eraser) { say("Nothing to rub out: the eraser works on what you have drawn."); penReady_ = false; return; }
            if (!l && edit_.layers.size() >= kMostLayers) { say("That's as many layers as fit. Remove one first."); penReady_ = false; return; }
            pushUndo(false);
            sinceEdit_ = 9;
            if (!l) {
                Layer q;
                q.id = nextId_++;
                q.name = "Drawing";
                q.ink = std::make_shared<Ink>();
                q.size = 1;
                edit_.layers.push_back(q);
                l = &edit_.layers.back();
            }
            strokeLayer_ = chosen_ = l->id;
            stroke_.reset(new Stroke(*l->ink, Pen(pen_), kPenColors[penColor_], kPenSizes[penSize_]));
        }
        stroke_->to(cursorX_ * Ink::kSide, cursorY_ * Ink::kSide);
        const Rect d = stroke_->takeDirty();
        if (!d.empty()) {
            for (Layer& l : edit_.layers) if (l.id == strokeLayer_) l.ink = std::make_shared<Ink>(stroke_->ink());
            constexpr float k = float(kView) / Ink::kSide;
            const int x = int(float(d.x) * k) - 2, y = int(float(d.y) * k) - 2;
            if (current) viewPart_ = intersect({x, y, int(float(d.right()) * k) + 3 - x, int(float(d.bottom()) * k) + 3 - y}, {0, 0, kView, kView});
        }
        return;  // everything else waits until the pen is up
    }

    if (press & kUp && penRow_ > 0) penRow_--;
    if (press & kDown && penRow_ < 3) penRow_++;
    const int dir = (press & kRight ? 1 : 0) - (press & kLeft ? 1 : 0);
    if (penRow_ == 0) pen_ = std::clamp(pen_ + dir, 0, int(Pen::Count) - 1);
    if (penRow_ == 1 || penRow_ == 2) penColor_ = (penRow_ - 1) * 10 + std::clamp(penColor_ % 10 + dir, 0, 9);
    if (penRow_ == 3) penSize_ = std::clamp(penSize_ + dir, 0, kPenSizeCount - 1);
    if (press & kL1 && penSize_ > 0) penSize_--;
    if (press & kR1 && penSize_ + 1 < kPenSizeCount) penSize_++;
    const Rect r = penRect(penRow_, penRow_ == 0 ? pen_ : penRow_ == 3 ? 0 : penColor_ % 10);
    penX_.to = float(r.x); penY_.to = float(r.y); penW_.to = float(r.w); penH_.to = float(r.h);

    if (press & kSquare) undo();
    if (press & kTriangle) {
        const int front = idAt(stackSize() - 1);
        for (const Layer& q : edit_.layers) if (q.id == front && untouched(q)) { removeLayer(front); break; }
    }
    if (press & kCircle) openPanel(Panel::Main, -1);
    if (press & kOptions) preparePreview();
}

// ---- The view --------------------------------------------------------------

void App::renderView() {
    const bool moved = viewStale_ || viewOf_ != edit_;
    if (!picture_ || (!moved && !viewDraft_)) return;
    std::shared_ptr<Image> v;
    for (auto& s : buffers_) {  // reuse one nobody is showing
        if (!s) s = std::make_shared<Image>(kView, kView);
        if (s != view_ && s.use_count() == 1) { v = s; break; }
    }
    if (!v) v = std::make_shared<Image>(kView, kView);
    v->opaque = true;
    constexpr int kBands = 19, kHalf = kView / 2;
    const Rect part = viewStale_ || viewDraft_ || !view_ ? Rect() : viewPart_;
    viewPart_ = {};
    const auto render = [&](const Rect& r) {
        const int bands = std::max(1, r.h * kBands / kView);
        pool_.run(bands, [&](int i) {
            const int a = r.y + r.h * i / bands, b = r.y + r.h * (i + 1) / bands;
            renderEditing(*picture_, edit_, kView, {r.x, a, r.w, b - a}, v->row(a) + r.x, kView);
        });
    };
    if (!part.empty()) {  // only a line grew
        memcpy(v->px.data(), view_->px.data(), v->px.size() * sizeof(Pixel));
        render(part);
    } else if (viewDraft_ = moved && !viewStale_ && fullCost_ > draftAbove; viewDraft_) {
        half_.resize(size_t(kHalf) * kHalf);
        pool_.run(kBands, [&](int i) {
            const int a = kHalf * i / kBands, b = kHalf * (i + 1) / kBands;
            renderEditing(*picture_, edit_, kHalf, {0, a, kHalf, b - a}, half_.data() + size_t(a) * kHalf, kHalf);
            for (int y = a; y < b; y++) {
                const Pixel* s = half_.data() + size_t(y) * kHalf;
                Pixel* d = v->row(y * 2);
                for (int x = 0; x < kHalf; x++) d[x * 2] = d[x * 2 + 1] = s[x];
                memcpy(d + kView, d, kView * sizeof(Pixel));
            }
        });
    } else {
        const double start = svc_.millis();
        render({0, 0, kView, kView});
        fullCost_ = float(svc_.millis() - start);
    }
    v->touch();
    view_ = v;
    viewOf_ = edit_;
    viewStale_ = false;
}

}  // namespace av
