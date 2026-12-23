// Stickers, drawings, backgrounds behind the picture, and their order.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "../src/core/edit.h"
#include "../src/core/ink.h"
#include "check.h"

using namespace av;
int g_failed = 0, g_checks = 0;

static bool near(Pixel p, int a, int r, int g, int b, int tol = 3) {
    return abs(alphaOf(p) - a) <= tol && abs(redOf(p) - r) <= tol && abs(greenOf(p) - g) <= tol && abs(blueOf(p) - b) <= tol;
}
static std::shared_ptr<const Mips> plain(int w, int h, Pixel c) {
    Image im(w, h, c);
    im.updateOpaque();
    return std::make_shared<Mips>(buildMips(im));
}
static Pixel at(const Image& im, double x, double y) { return im.row(int(y * im.h))[int(x * im.w)]; }
static Layer sticker(std::shared_ptr<const Mips> photo, double x, double y, double size) {
    Layer l;
    l.photo = std::move(photo);
    l.x = x; l.y = y; l.size = size;
    return l;
}
static std::vector<Pixel> view(const Mips& m, const Edit& e, int size) {
    std::vector<Pixel> v(size_t(size) * size_t(size));
    renderEditing(m, e, size, {0, 0, size, size}, v.data(), size);
    return v;
}

static void stacking() {
    const auto grey = plain(300, 200, 0xFF808080), red = plain(100, 100, 0xFFFF0000), blue = plain(200, 100, 0xFF0000FF);
    Edit e;
    e.layers = {sticker(red, 0.5, 0.5, 0.4), sticker(blue, 0.6, 0.5, 0.4)};
    Image a = renderAvatar(*grey, e, 440);
    CHECK(a.opaque);
    CHECK(near(at(a, 0.35, 0.5), 255, 255, 0, 0) && near(at(a, 0.35, 0.35), 255, 255, 0, 0));
    CHECK(near(at(a, 0.6, 0.5), 255, 0, 0, 255));                       // the later one is in front
    CHECK(near(at(a, 0.75, 0.42), 255, 0, 0, 255) && near(at(a, 0.75, 0.38), 255, 128, 128, 128));  // twice as wide as high
    CHECK(near(at(a, 0.1, 0.1), 255, 128, 128, 128));
    std::swap(e.layers[0], e.layers[1]);
    CHECK(near(at(renderAvatar(*grey, e, 440), 0.6, 0.5), 255, 255, 0, 0));
    e.depth = 2;  // both behind the main picture, which covers everything
    CHECK(near(at(renderAvatar(*grey, e, 440), 0.6, 0.5), 255, 128, 128, 128));
    e.depth = 1;
    CHECK(near(at(renderAvatar(*grey, e, 440), 0.75, 0.42), 255, 128, 128, 128) && near(at(renderAvatar(*grey, e, 440), 0.6, 0.5), 255, 255, 0, 0));

    // Turning, mirroring and see-through.
    Image half(100, 100, 0xFF00FF00);
    for (int y = 0; y < 100; y++) std::fill_n(half.row(y), 50, 0xFFFF0000);
    const auto sides = std::make_shared<Mips>(buildMips(half));  // red left, green right
    Edit t;
    t.layers = {sticker(sides, 0.5, 0.5, 0.5)};
    CHECK(near(at(renderAvatar(*grey, t, 260), 0.4, 0.5), 255, 255, 0, 0));
    t.layers[0].mirror = true;
    CHECK(near(at(renderAvatar(*grey, t, 260), 0.4, 0.5), 255, 0, 255, 0));
    t.layers[0].mirror = false;
    t.layers[0].angle = 90;  // clockwise: left goes to the top
    Image q = renderAvatar(*grey, t, 260);
    CHECK(near(at(q, 0.5, 0.4), 255, 255, 0, 0) && near(at(q, 0.5, 0.6), 255, 0, 255, 0));
    t.layers[0].angle = 45;
    q = renderAvatar(*grey, t, 260);
    CHECK(near(at(q, 0.5, 0.5 - 0.34), 255, 255, 0, 0, 40) || near(at(q, 0.5 - 0.30, 0.5), 255, 255, 0, 0));
    CHECK(near(at(q, 0.27, 0.27), 255, 128, 128, 128));  // the corners moved away
    t.layers[0].angle = 0;
    t.layers[0].strength = 50;
    CHECK(near(at(renderAvatar(*grey, t, 260), 0.4, 0.5), 255, 192, 64, 64));

    // A sticker may hang over the edge, and may be tiny or outside.
    t.layers[0].x = 0; t.layers[0].y = 1;
    for (double s : {0.001, 0.02, 0.5, 4.0}) { t.layers[0].size = s; CHECK(renderAvatar(*grey, t, 128).opaque); }
    t.layers[0].x = 9;
    CHECK(near(at(renderAvatar(*grey, t, 128), 0.99, 0.5), 255, 128, 128, 128));
}

static void behind() {
    // A cut-out subject over a colour, a scene, and nothing.
    Image whole(400, 400, 0xFF20C020), hole = whole;
    for (int y = 0; y < 400; y++) for (int x = 0; x < 400; x++) if (std::hypot(x - 199.5, y - 199.5) > 120) hole.row(y)[x] = 0;
    hole.updateOpaque();
    const Mips m = buildMips(whole);
    Edit e;
    e.cut = std::make_shared<Mips>(buildMips(hole));
    Image a = renderAvatar(m, e, 440);
    CHECK(!a.opaque && alphaOf(at(a, 0.05, 0.05)) == 0 && near(at(a, 0.5, 0.5), 255, 0x20, 0xC0, 0x20));
    e.backdrop = 1;
    CHECK(near(at(renderAvatar(m, e, 440), 0.05, 0.05), 255, 255, 255, 255));
    e.backdrop = 0;
    Image sky(880, 880);
    for (int y = 0; y < 880; y++) for (int x = 0; x < 880; x++) sky.row(y)[x] = argb(255, x * 255 / 879, y * 255 / 879, 40);
    e.scene = std::make_shared<Mips>(buildMips(sky));
    a = renderAvatar(m, e, 440);
    CHECK(a.opaque && near(at(a, 0.05, 0.9), 255, 13, 230, 40) && near(at(a, 0.5, 0.5), 255, 0x20, 0xC0, 0x20));
    // A cut-out can be made smaller than the whole picture and moved about freely.
    zoomBy(m, e, 0.0001);
    CHECK(e.zoom < minZoom(m) * 0.5);
    pan(m, e, 0.4, 0);
    CHECK(near(at(renderAvatar(m, e, 440), 0.1, 0.5), 255, 0x20, 0xC0, 0x20, 4) || e.cx > 1);
    for (int i = 0; i < 50; i++) pan(m, e, 1, 1);
    a = renderAvatar(m, e, 128);
    bool any = false;
    for (Pixel p : a.px) any |= near(p, 255, 0x20, 0xC0, 0x20, 12);
    CHECK(any);  // but never out of sight
    e.cut = nullptr;
    clampView(m, e);
    CHECK_NEAR(e.zoom, minZoom(m), 1e-9);
    // Zoomed in, it can be moved at least as far as the whole picture, so
    // removing the background never moves anything.
    const Mips tall = buildMips(Image(300, 400, 0xFF20C020));
    for (double zoom : {0.75, 1.0, 1.5, 2.0, 2.5, 4.0, 8.0})
        for (double way : {-9.0, 9.0}) {
            Edit w;
            w.zoom = zoom;
            pan(tall, w, way, way);
            Edit c = w;
            c.cut = std::make_shared<Mips>(tall);
            clampView(tall, c);
            CHECK(c.cx == w.cx && c.cy == w.cy);
        }
}

static void drawing() {
    Ink none;
    CHECK(none.empty());
    Stroke s(none, Pen::Pen, 0xFFFF0000, 20);
    s.to(200, 200); s.to(300, 200); s.to(500, 200); s.end();
    const Ink one = s.ink();
    CHECK(!one.empty() && none.empty());
    CHECK(near(one.get(350, 200), 255, 255, 0, 0) && near(one.get(350, 191), 255, 255, 0, 0) && one.get(350, 212) == 0 && one.get(480, 200) != 0);
    CHECK(alphaOf(one.get(192, 200)) > 200 && one.get(187, 200) == 0);  // a round end
    const Rect d = s.takeDirty();
    CHECK(d.x <= 190 && d.y <= 190 && d.right() >= 510 && d.bottom() >= 210 && d.w < 360 && d.h < 40);
    CHECK(s.takeDirty().empty());

    // A see-through pen is even along its own line, darker where two lines cross.
    Stroke m(none, Pen::Marker, 0xFF0000FF, 30);
    m.to(100, 100); m.to(200, 100); m.to(100, 101); m.to(200, 100); m.end();
    const int once = alphaOf(m.ink().get(150, 100));
    CHECK(once > 90 && once < 180);
    Stroke n(m.ink(), Pen::Marker, 0xFF0000FF, 30);
    n.to(150, 50); n.to(150, 150); n.end();
    CHECK(alphaOf(n.ink().get(150, 100)) > once + 30 && abs(alphaOf(n.ink().get(150, 60)) - once) <= 2);

    // The eraser takes it away again; the earlier copy is untouched.
    Stroke x(one, Pen::Eraser, 0, 40);
    x.to(350, 150); x.to(350, 250); x.end();
    CHECK(x.ink().get(350, 200) == 0 && x.ink().get(250, 200) == one.get(250, 200) && near(one.get(350, 200), 255, 255, 0, 0));
    CHECK(x.ink() != one && one == s.ink());

    // Every pen leaves a mark, also at the rim and outside, in a colour close to the one asked for.
    for (int p = 0; p < int(Pen::Count); p++) {
        if (Pen(p) == Pen::Eraser) continue;
        for (float w : {3.0f, 24.0f, 160.0f}) {
            Stroke k(none, Pen(p), 0xFF2080E0, w);
            k.to(-40, 448);
            for (int i = 0; i < 12; i++) k.to(float(i) * 90, 448 + float(i % 3));
            k.to(5000, 5000); k.end();
            int most = 0;
            for (int yy = 400; yy < 500; yy++) for (int xx = 0; xx < 896; xx += 7) most = std::max(most, alphaOf(k.ink().get(xx, yy)));
            CHECK(most > 90);
            for (int yy = 0; yy < 896; yy += 5) for (int xx = 0; xx < 896; xx += 5) {
                const Pixel c = k.ink().get(xx, yy);
                if (redOf(c) > alphaOf(c) || greenOf(c) > alphaOf(c) || blueOf(c) > alphaOf(c)) CHECK(!"premultiplied");
            }
        }
    }

    // On the avatar: in its place, above the picture, and moved like a sticker.
    const auto grey = plain(300, 300, 0xFF808080);
    Edit e;
    Layer l;
    l.ink = std::make_shared<Ink>(one);
    l.size = 1;
    e.layers = {l};
    CHECK(near(at(renderAvatar(*grey, e, 440), 350.0 / 896, 200.0 / 896), 255, 255, 0, 0, 6));
    CHECK(near(at(renderAvatar(*grey, e, 440), 350.0 / 896, 230.0 / 896), 255, 128, 128, 128));
    e.layers[0].y += 0.25;
    CHECK(near(at(renderAvatar(*grey, e, 440), 350.0 / 896, 200.0 / 896 + 0.25), 255, 255, 0, 0, 6));
}

static void agreeing() {
    // The editor shows what the avatar will be, and may repaint any part of itself.
    Image photo(640, 480);
    for (int y = 0; y < 480; y++) for (int x = 0; x < 640; x++) photo.row(y)[x] = argb(255, x * 255 / 639, y * 255 / 479, (x / 40 + y / 40) % 2 * 120 + 40);
    const Mips m = buildMips(photo);
    Stroke s(Ink(), Pen::Neon, 0xFF40FFC0, 24);
    for (int i = 0; i < 40; i++) s.to(float(120 + i * 16), 450 + 200 * std::sin(float(i) / 5));
    s.end();
    Edit e;
    e.zoom = 1.3; e.contrast = 20; e.saturation = -30; e.turns = 1; e.mirror = true;
    clampView(m, e);
    Layer a = sticker(plain(200, 140, 0xFFFFC020), 0.3, 0.7, 0.45), b;
    a.angle = 23; a.strength = 80;
    b.ink = std::make_shared<Ink>(s.ink());
    b.size = 1;
    e.layers = {a, b};
    e.depth = 0;
    const int S = 440;
    const std::vector<Pixel> whole = view(m, e, S);
    const Image fin = renderAvatar(m, e, S);
    double diff = 0;
    for (size_t i = 0; i < whole.size(); i++) diff += abs(greenOf(whole[i]) - greenOf(fin.px[i])) + abs(redOf(whole[i]) - redOf(fin.px[i]));
    CHECK(diff / double(whole.size()) < 3);
    for (Shape shape : {Shape::Square, Shape::Rounded, Shape::Circle}) {
        e.shape = shape;
        const std::vector<Pixel> all = view(m, e, S);
        std::vector<Pixel> parts(size_t(S) * S, 1);
        srand(5);
        for (int y = 0; y < S; y += 37)
            for (int x = 0; x < S; x += 53) renderEditing(m, e, S, {x, y, std::min(53, S - x), std::min(37, S - y)}, parts.data() + size_t(y) * S + x, S);
        CHECK(parts == all);
    }
    // Layers are values: changing a copy leaves the first alone.
    Edit f = e;
    CHECK(f == e);
    f.layers[0].angle++;
    CHECK(f != e);
    f = e; f.depth = 1; CHECK(f != e);
    f = e; f.cut = std::make_shared<Mips>(m); CHECK(f != e);
    // Where a layer is, for the outline: its corners, clockwise from the top left.
    double c[4][2];
    Layer u = sticker(plain(200, 100, ~0u), 0.5, 0.5, 0.4);
    layerCorners(u, c);
    CHECK_NEAR(c[0][0], 0.3, 1e-9); CHECK_NEAR(c[0][1], 0.4, 1e-9); CHECK_NEAR(c[2][0], 0.7, 1e-9); CHECK_NEAR(c[2][1], 0.6, 1e-9);
    u.angle = 90;
    layerCorners(u, c);
    CHECK_NEAR(c[0][0], 0.6, 1e-9); CHECK_NEAR(c[0][1], 0.3, 1e-9);
    const Image small = layerThumb(a, 56);
    CHECK(small.w == 56 && small.h == 56 && alphaOf(small.row(28)[28]) == 255 && alphaOf(small.row(1)[28]) == 0);
}

// The picture as it hangs on the wall: turned, then mirrored.
static Image hung(Image p, int turns, bool mirror) {
    for (; turns > 0; turns--) {
        Image q(p.h, p.w);
        for (int y = 0; y < p.h; y++) for (int x = 0; x < p.w; x++) q.row(x)[p.h - 1 - y] = p.row(y)[x];
        p = std::move(q);
    }
    if (mirror) for (int y = 0; y < p.h; y++) std::reverse(p.row(y), p.row(y) + p.w);
    return p;
}
// What one output pixel covers, averaged to the letter.
static Pixel covered(const Image& p, double x, double y, double wide) {
    double sum[4] = {};
    for (int yy = std::max(0, int(y)); yy < std::min<double>(p.h, y + wide); yy++)
        for (int xx = std::max(0, int(x)); xx < std::min<double>(p.w, x + wide); xx++) {
            const double k = (std::min<double>(xx + 1, x + wide) - std::max<double>(xx, x)) * (std::min<double>(yy + 1, y + wide) - std::max<double>(yy, y)) / (wide * wide);
            const Pixel q = p.row(yy)[xx];
            for (int c = 0; c < 4; c++) sum[c] += k * (q >> c * 8 & 255);
        }
    return argb(int(sum[3] + 0.5), int(sum[2] + 0.5), int(sum[1] + 0.5), int(sum[0] + 0.5));
}
static int apart(Pixel a, Pixel b) {
    int most = 0;
    for (int c = 0; c < 32; c += 8) most = std::max(most, abs(int(a >> c & 255) - int(b >> c & 255)));
    return most;
}

// Fine detail has to melt into even tones when a picture is shown smaller,
// however much smaller. Left over, it is what makes a picture look grainy.
static void smooth() {
    unsigned r = 3;
    const auto noise = [&](int w, int h) {  // one pixel fine
        Image i(w, h);
        for (Pixel& p : i.px) { const int v = 96 + int(rand_r(&r) % 64); p = argb(255, v, 255 - v, v / 2); }
        return i;
    };
    {  // Down to half the size, everything a pixel covers counts for exactly its share.
        const Image photo = noise(500, 400);
        const Mips m = buildMips(photo);
        for (int turns = 0; turns < 4; turns++)
            for (bool mirror : {false, true})
                for (const double k : {1.05, 1.42, 1.98}) {
                    Edit e;
                    e.turns = turns; e.mirror = mirror; e.zoom = 1.3; e.cx = 0.47; e.cy = 0.53;
                    clampView(m, e);
                    const Image seen = hung(photo, turns, mirror);
                    const double side = 400 / e.zoom;
                    const int size = int(side / k);
                    const std::vector<Pixel> v = view(m, e, size);
                    int most = 0;
                    for (int y = 0; y < size; y++)
                        for (int x = 0; x < size; x++)
                            most = std::max(most, apart(v[size_t(y * size + x)], covered(seen, e.cx * seen.w + (double(x) / size - 0.5) * side, e.cy * seen.h + (double(y) / size - 0.5) * side, side / size)));
                    if (most > 2) printf("  turned %d, %s, reduced %.2f times: off by %d\n", turns, mirror ? "mirrored" : "plain", k, most);
                    CHECK(most <= 2);
                }
    }
    const int side = 1536;
    const Mips m = buildMips(noise(side, side));
    const auto rough = [&](const Mips& of, const Edit& e, int size) {  // how much neighbours differ
        const std::vector<Pixel> v = view(of, e, size);
        double sum = 0;
        for (int y = 8; y < size - 8; y++) for (int x = 8; x < size - 8; x++) sum += abs(greenOf(v[size_t(y * size + x)]) - greenOf(v[size_t(y * size + x + 1)]));
        return sum / ((size - 16) * (size - 16));
    };
    Edit whole;
    const double full = rough(m, whole, side);  // as it is
    CHECK(full > 18);
    // Shown at 1/k of its size, the average over k x k source pixels varies 1/k as much.
    const auto fits = [&](const char* what, double got, double k) {
        got /= full / k;
        const bool ok = got < 1.05 && got > 0.45;
        if (!ok) printf("  %s, reduced %.2f times: %.2f of the detail that belongs there\n", what, k, got);
        return ok;
    };
    for (const double k : {1.25, 1.42, 1.6, 1.8, 1.95, 2.4, 2.8, 3.6}) CHECK(fits("picture", rough(m, whole, int(side / k)), k));
    // The same for a sticker, also at an angle.
    Edit s;
    s.layers = {sticker(std::make_shared<Mips>(m), 0.5, 0.5, 1.5)};
    const Mips grey = *plain(100, 100, 0xFF808080);
    for (const double angle : {0.0, 7.0, 45.0, 90.0}) {
        s.layers[0].angle = angle;
        for (const double k : {1.42, 1.8, 2.8}) CHECK(fits("sticker", rough(grey, s, int(side / k / 1.5)), k));
    }
    // Flat areas stay exactly what they are, at every size and up to the rim.
    const auto flat = plain(1111, 777, 0xFF4080C0);
    for (int size : {2000, 900, 777, 760, 700, 500, 380, 300, 90, 20}) for (Pixel p : view(*flat, whole, size)) if (p != 0xFF4080C0) { CHECK(!"flat"); break; }
}

// Drawn at half the size while it moves, and enlarged without steps.
static void enlarging() {
    const int side = 24;
    std::vector<Pixel> in(size_t(side) * side), out(size_t(side) * side * 4);
    unsigned r = 9;
    for (Pixel& p : in) p = argb(255, int(rand_r(&r) % 256), int(rand_r(&r) % 256), int(rand_r(&r) % 256));
    enlarge(in.data(), side, 0, 14, out.data());  // in two parts, as several threads do
    enlarge(in.data(), side, 14, side * 2, out.data());
    const auto from = [&](int x, int y) { return in[size_t(std::clamp(y, 0, side - 1) * side + std::clamp(x, 0, side - 1))]; };
    int most = 0;
    for (int y = 0; y < side * 2; y++)
        for (int x = 0; x < side * 2; x++) {
            const int u = x / 2, v = y / 2, l = x % 2 ? u + 1 : u - 1, t = y % 2 ? v + 1 : v - 1;
            for (int c = 0; c < 32; c += 8) {
                const auto of = [&](int xx, int yy) { return double(from(xx, yy) >> c & 255); };
                most = std::max(most, int(std::fabs((of(u, v) * 9 + of(l, v) * 3 + of(u, t) * 3 + of(l, t)) / 16 - double(out[size_t(y * side * 2 + x)] >> c & 255)) + 0.5));
            }
        }
    CHECK(most <= 2);
    std::fill(in.begin(), in.end(), 0xFF336699);
    enlarge(in.data(), side, 0, side * 2, out.data());
    CHECK(out == std::vector<Pixel>(out.size(), 0xFF336699));
}

int main() {
    smooth();
    enlarging();
    stacking();
    behind();
    drawing();
    agreeing();
    printf("layers: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
