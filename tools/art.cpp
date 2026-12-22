// Draws the package's pictures with the app's own renderer:
//   icon0.png  the home screen icon
//   pic1.png   the background, the same as the app's, so it opens seamlessly
#include <cstring>
#include <fstream>
#include "../src/core/dds.h"
#include "../src/ui/layout.h"

using namespace av;

static Image cut(const Renderer& r, int x, int y, int w, int h) {
    Image im(w, h);
    for (int i = 0; i < h; i++) memcpy(im.row(i), r.canvas() + size_t(y + i) * kScreenW + x, size_t(w) * 4);
    im.opaque = true;
    im.touch();
    return im;
}
static void save(const Image& im, const std::string& path) {
    auto png = encodePng(im);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), long(png.size()));
}

int main(int, char** argv) {
    const std::string to = argv[1];
    Pool pool(3);
    Fonts fonts;
    Frame f(fonts);
    Renderer r(pool);
    ImagePtr room = paintRoom(pool);

    f.image(room, 0, 0);
    r.paint(f);
    save(cut(r, 0, 0, kScreenW, kScreenH), to + "/pic1.png");

    // The sitter, against the lit part of the backdrop.
    const int x = 200, y = 200, d = 340, c = d / 2;
    f.clear();
    f.fill({0, 0, kScreenW, kScreenH}, 0xFF2A4A51);
    f.fill({x + c - 62, y + 70, 124, 124}, kPaper, 62);
    f.fill({x + c - 122, y + 218, 244, 244}, kPaper, 110);
    r.paint(f);
    auto sitter = std::make_shared<Image>(cut(r, x, y, d, d));

    const int ix = 96, iy = 180, cx = ix + 256, cy = iy + 256;
    f.clear();
    f.image(room, 0, 0);
    f.image(sitter, cx - c, cy - c, c);
    f.stroke({cx - c - 30, cy - c - 30, d + 60, d + 60}, kTungsten, c + 30, 14);
    r.paint(f);
    save(cut(r, ix, iy, 512, 512), to + "/icon0.png");
}
