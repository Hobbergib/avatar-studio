// A software renderer that only repaints what changed. Each frame the app
// describes the whole screen as a list of commands; the renderer compares
// the list with the previous frame tile by tile and repaints the tiles that
// differ, spread over several cores.
#pragma once
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "../core/image.h"
#include "../core/pool.h"

namespace av {

constexpr int kScreenW = 1920, kScreenH = 1080;

enum class Face { Title, Text, Bold };

struct Glyph { int w = 0, h = 0, left = 0, top = 0; float advance = 0; std::vector<uint8_t> a; };
struct Run {
    struct Item { const Glyph* g; int x; };
    std::vector<Item> items;
    int width = 0, left = 0, right = 0, top = 0, bottom = 0;
    uint64_t id = 0, used = 0;
};

class Fonts {
public:
    Fonts();
    ~Fonts();
    // Font files for characters ours lack (Cyrillic, Japanese, Korean...).
    // Each is read the first time it is needed; missing files are skipped.
    void setFallbacks(std::vector<std::string> paths);
    std::shared_ptr<const Run> layout(Face f, int size, const std::string& utf8);
    int width(Face f, int size, const std::string& s) { return layout(f, size, s)->width; }
    std::string ellipsize(Face f, int size, const std::string& s, int maxWidth);
    std::vector<std::string> wrap(Face f, int size, const std::string& s, int maxWidth);
    void endFrame();
private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

class Frame {
public:
    explicit Frame(Fonts& f) : fonts(f) {}
    void clear();

    void image(const ImagePtr& img, int x, int y, int radius = 0);
    void fill(const Rect& r, Pixel color, int radius = 0);
    void stroke(const Rect& r, Pixel color, int radius, int thickness);  // drawn inside r
    void line(float x0, float y0, float x1, float y1, float thickness, Pixel color);
    int text(Face f, int size, int x, int baseline, const std::string& s, Pixel color);  // returns width

    void pushClip(const Rect& r);
    void popClip();
    void setOpacity(float o) { levels_.back().own = o; }
    float opacity() const { return levels_.back().own; }

    // Moves and fades everything drawn before the matching pop().
    void push(int dx, int dy, float opacity);
    void pop();

    Fonts& fonts;

    enum class Kind : uint8_t { Image, Fill, Stroke, Line, Text };
    struct Cmd {
        Kind kind;
        Rect box, clip;  // clip is already limited to box
        Pixel color = 0;
        int radius = 0, thick = 0, alpha = 255;
        float p[5] = {};
        ImagePtr img;
        std::shared_ptr<const Run> run;
        uint64_t hash = 0;
    };
    // Part of a frame, kept to be drawn again in later ones.
    struct Strip { std::vector<Cmd> cmds; int dx = 0, dy = 0; float base = 1; };
    size_t mark() const { return cmds_.size(); }
    Strip since(size_t mark) const;
    void replay(const Strip& s, int dx, int dy, float opacity);

private:
    friend class Renderer;
    struct Level { int dx, dy; float base, own; };
    void add(Cmd c);
    void seal(Cmd c);
    std::vector<Cmd> cmds_;
    std::vector<Rect> clips_{{0, 0, kScreenW, kScreenH}};
    std::vector<Level> levels_{{0, 0, 1, 1}};
};

class Renderer {
public:
    static constexpr int kTileW = 128, kTileH = 120;
    static constexpr int kCols = kScreenW / kTileW, kRows = kScreenH / kTileH;

    explicit Renderer(Pool& p);
    // Paints into canvas(); returns the tiles that changed since last time.
    const std::vector<int>& paint(const Frame& f);
    const Pixel* canvas() const { return canvas_.data(); }
    static Rect tileRect(int i) { return {(i % kCols) * kTileW, (i / kCols) * kTileH, kTileW, kTileH}; }
    void forgetAll() { old_.assign(old_.size(), 0); }

private:
    void paintTile(const Frame& f, int i);
    Pool& pool_;
    std::vector<Pixel> canvas_;
    std::vector<uint64_t> old_, now_;
    std::vector<std::vector<int>> bins_;
    std::vector<int> changed_;
};

}  // namespace av
