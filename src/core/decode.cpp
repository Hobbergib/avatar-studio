#include "decode.h"

#include <cerrno>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>
#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
#include <jpeglib.h>
#include <jerror.h>
}
#include <webp/decode.h>
#include <webp/demux.h>

#include "file_info.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS 16384
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "stb_image.h"
#pragma clang diagnostic pop

namespace av {
namespace {

constexpr size_t kMaxFile = 96u << 20;
constexpr int64_t kMaxPixels = 40'000'000;       // formats decoded at full size
constexpr int64_t kMaxJpegPixels = 250'000'000;  // decoded reduced
constexpr int64_t kMaxProgressivePixels = 64'000'000;

// Very large pictures are decoded one at a time to keep memory in check.
pthread_mutex_t g_oneLarge = PTHREAD_MUTEX_INITIALIZER;
struct OneLarge {
    explicit OneLarge(int64_t pixels = 0) { wait(pixels); }
    ~OneLarge() { if (held) pthread_mutex_unlock(&g_oneLarge); }
    void wait(int64_t pixels) { if (pixels > 8'000'000) { pthread_mutex_lock(&g_oneLarge); held = true; } }
    bool held = false;
};

int be16(const uint8_t* p) { return (p[0] << 8) | p[1]; }

// Orientation tag (1..8) from a JPEG's EXIF block, or 1.
int exifOrientation(const uint8_t* d, size_t n) {
    size_t i = 2;
    while (i + 4 <= n && d[i] == 0xFF) {
        int marker = d[i + 1];
        if (marker == 0xFF) { i++; continue; }
        if (marker == 0xDA || marker == 0xD9) break;
        size_t len = size_t(be16(d + i + 2));
        if (len < 2 || i + 2 + len > n) break;
        const uint8_t* s = d + i + 4;
        size_t sn = len - 2;
        if (marker == 0xE1 && sn >= 14 && !memcmp(s, "Exif\0\0", 6)) {
            const uint8_t* t = s + 6;
            size_t tn = sn - 6;
            bool le = t[0] == 'I';
            auto u16 = [&](size_t o) { return le ? t[o] | (t[o + 1] << 8) : be16(t + o); };
            auto u32 = [&](size_t o) {
                return le ? uint32_t(t[o]) | (uint32_t(t[o + 1]) << 8) | (uint32_t(t[o + 2]) << 16) | (uint32_t(t[o + 3]) << 24)
                          : (uint32_t(be16(t + o)) << 16) | uint32_t(be16(t + o + 2));
            };
            size_t ifd = u32(4);
            if (ifd > tn || tn - ifd < 2) return 1;
            int count = u16(ifd);
            for (int k = 0; k < count; k++) {
                size_t e = ifd + 2 + size_t(k) * 12;
                if (e + 12 > tn) break;
                if (u16(e) == 0x0112) {
                    int v = u16(e + 8);
                    return v >= 1 && v <= 8 ? v : 1;
                }
            }
            return 1;
        }
        i += 2 + len;
    }
    return 1;
}

Image orient(const Image& s, int o) {
    bool swap = o >= 5;
    Image d(swap ? s.h : s.w, swap ? s.w : s.h);
    d.opaque = s.opaque;
    for (int y = 0; y < d.h; y++) {
        Pixel* out = d.row(y);
        for (int x = 0; x < d.w; x++) {
            int sx = x, sy = y;
            switch (o) {
                case 2: sx = s.w - 1 - x; break;
                case 3: sx = s.w - 1 - x; sy = s.h - 1 - y; break;
                case 4: sy = s.h - 1 - y; break;
                case 5: sx = y; sy = x; break;
                case 6: sx = y; sy = s.h - 1 - x; break;
                case 7: sx = s.w - 1 - y; sy = s.h - 1 - x; break;
                case 8: sx = s.w - 1 - y; sy = x; break;
                default: break;
            }
            out[x] = s.row(sy)[sx];
        }
    }
    return d;
}

struct JpegError {
    jpeg_error_mgr base;
    jmp_buf jump;
    bool memory;
};
void jpegFail(j_common_ptr c) {
    auto* e = reinterpret_cast<JpegError*>(c->err);
    e->memory = c->err->msg_code == JERR_OUT_OF_MEMORY;
    longjmp(e->jump, 1);
}
void jpegQuiet(j_common_ptr) {}
void jpegQuietLevel(j_common_ptr, int) {}

// Plain data only: longjmp must not skip destructors.
struct JpegRun {
    jpeg_decompress_struct c;
    JpegError err;
    uint8_t* line;
    Image* out;
    OneLarge* turn;
    int maxSide;
    bool tooLarge;
};

bool jpegRun(JpegRun* r, const uint8_t* data, size_t size) {
    r->c.err = jpeg_std_error(&r->err.base);
    r->err.base.error_exit = jpegFail;
    r->err.base.output_message = jpegQuiet;
    r->err.base.emit_message = jpegQuietLevel;
    if (setjmp(r->err.jump)) {
        jpeg_destroy_decompress(&r->c);
        free(r->line);
        r->line = nullptr;
        return false;
    }
    jpeg_create_decompress(&r->c);
    jpeg_mem_src(&r->c, data, static_cast<unsigned long>(size));
    jpeg_read_header(&r->c, TRUE);
    // Files in several scans, like progressive ones, need the whole picture in
    // memory at once.
    const bool whole = jpeg_has_multiple_scans(&r->c);
    const int64_t pixels = int64_t(r->c.image_width) * r->c.image_height;
    if (pixels > (whole ? kMaxProgressivePixels : kMaxJpegPixels)) {
        r->tooLarge = true;
        jpeg_destroy_decompress(&r->c);
        return false;
    }
    if (whole) r->turn->wait(pixels);
    bool cmyk = r->c.jpeg_color_space == JCS_CMYK || r->c.jpeg_color_space == JCS_YCCK;
    r->c.out_color_space = cmyk ? JCS_CMYK : JCS_RGB;
    // Smallest eighth that still gives at least maxSide pixels.
    int longest = int(std::max(r->c.image_width, r->c.image_height));
    int num = 8;
    while (num > 1 && longest * (num / 2) / 8 >= r->maxSide) num /= 2;
    r->c.scale_num = unsigned(num);
    r->c.scale_denom = 8;
    jpeg_start_decompress(&r->c);
    int w = int(r->c.output_width), h = int(r->c.output_height), n = r->c.output_components;
    r->out->w = w;
    r->out->h = h;
    r->out->opaque = true;
    r->out->px.resize(size_t(w) * h);
    r->line = static_cast<uint8_t*>(malloc(size_t(w) * n));
    while (r->line && int(r->c.output_scanline) < h) {
        Pixel* o = r->out->row(int(r->c.output_scanline));
        JSAMPROW rows[1] = {r->line};
        jpeg_read_scanlines(&r->c, rows, 1);
        const uint8_t* p = r->line;
        if (cmyk) {
            bool inverted = r->c.saw_Adobe_marker;
            for (int x = 0; x < w; x++, p += 4) {
                int k = inverted ? p[3] : 255 - p[3];
                auto mix = [&](int v) { return (inverted ? v : 255 - v) * k / 255; };
                o[x] = argb(255, mix(p[0]), mix(p[1]), mix(p[2]));
            }
        } else {
            for (int x = 0; x < w; x++, p += 3) o[x] = argb(255, p[0], p[1], p[2]);
        }
    }
    bool ok = r->line != nullptr;
    if (ok) jpeg_finish_decompress(&r->c);
    jpeg_destroy_decompress(&r->c);
    free(r->line);
    r->line = nullptr;
    return ok;
}

DecodeError decodeJpeg(const uint8_t* data, size_t size, int maxSide, Image& out) {
    JpegRun* r = static_cast<JpegRun*>(calloc(1, sizeof(JpegRun)));
    if (!r) return DecodeError::OutOfMemory;
    OneLarge turn;
    r->out = &out;
    r->turn = &turn;
    r->maxSide = maxSide;
    bool ok = jpegRun(r, data, size);
    DecodeError e = ok ? DecodeError::None
                  : r->tooLarge ? DecodeError::TooLarge
                  : r->err.memory ? DecodeError::OutOfMemory
                                  : DecodeError::Damaged;
    free(r);
    if (e == DecodeError::None) {
        out.touch();
        int o = exifOrientation(data, size);
        if (o > 1) out = orient(out, o);
    }
    return e;
}

DecodeError decodeWebp(const uint8_t* data, size_t size, int maxSide, Image& out) {
    WebPBitstreamFeatures f;
    if (WebPGetFeatures(data, size, &f) != VP8_STATUS_OK) return DecodeError::Damaged;

    WebPDemuxer* demux = nullptr;
    WebPIterator it;
    int canvasW = f.width, canvasH = f.height, offX = 0, offY = 0;
    if (f.has_animation) {
        WebPData d = {data, size};
        demux = WebPDemux(&d);
        if (!demux) return DecodeError::Damaged;
        if (!WebPDemuxGetFrame(demux, 1, &it)) { WebPDemuxDelete(demux); return DecodeError::Damaged; }
        data = it.fragment.bytes;
        size = it.fragment.size;
        offX = it.x_offset;
        offY = it.y_offset;
    }
    auto cleanup = [&] {
        if (demux) { WebPDemuxReleaseIterator(&it); WebPDemuxDelete(demux); }
    };

    WebPDecoderConfig c;
    WebPInitDecoderConfig(&c);
    if (WebPGetFeatures(data, size, &c.input) != VP8_STATUS_OK) { cleanup(); return DecodeError::Damaged; }
    int w = c.input.width, h = c.input.height;
    // Only plain lossy files are read piece by piece; the others need the whole
    // picture in memory at once, whatever size is asked for.
    const bool whole = c.input.format != 1 || c.input.has_alpha || canvasW != w || canvasH != h;
    const int64_t pixels = int64_t(canvasW) * canvasH;  // frames fit inside it
    if (whole && pixels > kMaxPixels) { cleanup(); return DecodeError::TooLarge; }
    OneLarge turn(whole ? pixels : 0);
    int longest = std::max(w, h);
    if (longest > maxSide && canvasW == w && canvasH == h) {
        c.options.use_scaling = 1;
        w = std::max(1, int(int64_t(w) * maxSide / longest));
        h = std::max(1, int(int64_t(h) * maxSide / longest));
        c.options.scaled_width = w;
        c.options.scaled_height = h;
        canvasW = w;
        canvasH = h;
    }
    Image img(w, h);
    c.output.colorspace = MODE_BGRA;  // 0xAARRGGBB in memory order
    c.output.is_external_memory = 1;
    c.output.u.RGBA.rgba = reinterpret_cast<uint8_t*>(img.px.data());
    c.output.u.RGBA.stride = w * 4;
    c.output.u.RGBA.size = img.px.size() * 4;
    VP8StatusCode st = WebPDecode(data, size, &c);
    WebPFreeDecBuffer(&c.output);
    cleanup();
    if (st == VP8_STATUS_OUT_OF_MEMORY) return DecodeError::OutOfMemory;
    if (st != VP8_STATUS_OK) return DecodeError::Damaged;
    if (canvasW != w || canvasH != h) {
        Image canvas(canvasW, canvasH, 0);
        for (int y = 0; y < h && y + offY < canvasH; y++)
            std::copy_n(img.row(y), std::min(w, canvasW - offX), canvas.row(y + offY) + offX);
        img = std::move(canvas);
    }
    img.updateOpaque();
    out = std::move(img);
    return DecodeError::None;
}

DecodeError decodeStb(const uint8_t* data, size_t size, Image& out) {
    int w = 0, h = 0, n = 0;
    if (!stbi_info_from_memory(data, int(size), &w, &h, &n)) return DecodeError::Damaged;
    if (int64_t(w) * h > kMaxPixels) return DecodeError::TooLarge;
    OneLarge turn(int64_t(w) * h);
    uint8_t* p = stbi_load_from_memory(data, int(size), &w, &h, &n, 4);
    if (!p) {
        const char* why = stbi_failure_reason();
        return why && !strcmp(why, "outofmem") ? DecodeError::OutOfMemory : DecodeError::Damaged;
    }
    out = Image(w, h);
    for (size_t i = 0; i < out.px.size(); i++) out.px[i] = argb(p[i * 4 + 3], p[i * 4], p[i * 4 + 1], p[i * 4 + 2]);
    stbi_image_free(p);
    out.updateOpaque();
    return DecodeError::None;
}

}  // namespace

DecodeError decodeMemory(const uint8_t* d, size_t n, int maxSide, Image& out) {
    if (n < 12) return DecodeError::NotAnImage;
    DecodeError e;
    // Trust the contents, not the file extension.
    if (d[0] == 0xFF && d[1] == 0xD8) e = decodeJpeg(d, n, maxSide, out);
    else if (!memcmp(d, "RIFF", 4) && !memcmp(d + 8, "WEBP", 4)) e = decodeWebp(d, n, maxSide, out);
    else if (!memcmp(d, "\x89PNG", 4) || !memcmp(d, "GIF8", 4) || !memcmp(d, "BM", 2)) e = decodeStb(d, n, out);
    else return DecodeError::NotAnImage;
    if (e != DecodeError::None) return e;
    int longest = std::max(out.w, out.h);
    if (longest > maxSide) {
        out = resize(out, std::max(1, int(int64_t(out.w) * maxSide / longest)),
                     std::max(1, int(int64_t(out.h) * maxSide / longest)));
    }
    return DecodeError::None;
}

bool readFile(const std::string& path, std::vector<uint8_t>& out, size_t maxBytes, bool* tooLarge) {
    // Plain calls: the PS4 toolchain's fopen isn't safe on several threads.
    int f = open(path.c_str(), O_RDONLY);
    if (f < 0) return false;
    FileInfo st;
    bool ok = fileInfo(f, st) && S_ISREG(st.st_mode);
    if (ok && uint64_t(st.st_size) > maxBytes) {
        ok = false;
        if (tooLarge) *tooLarge = true;
    }
    if (ok) {
        out.resize(size_t(st.st_size));
        for (size_t at = 0; ok && at < out.size();) {
            ssize_t n = read(f, out.data() + at, std::min<size_t>(out.size() - at, 1 << 20));
            if (n > 0) at += size_t(n);
            else ok = n < 0 && errno == EINTR;
        }
    }
    close(f);
    return ok;
}

DecodeError decodeFile(const std::string& path, int maxSide, Image& out) {
    std::vector<uint8_t> data;
    bool tooLarge = false;
    if (!readFile(path, data, kMaxFile, &tooLarge)) return tooLarge ? DecodeError::TooLarge : DecodeError::CannotRead;
    return decodeMemory(data.data(), data.size(), maxSide, out);
}

const char* describe(DecodeError e) {
    switch (e) {
        case DecodeError::None: return "";
        case DecodeError::CannotRead: return "This file can't be read.";
        case DecodeError::NotAnImage: return "This isn't a picture the app can open.";
        case DecodeError::Damaged: return "This picture is damaged.";
        case DecodeError::TooLarge: return "This picture is too large.";
        case DecodeError::OutOfMemory: return "Not enough memory for this picture.";
    }
    return "";
}

}  // namespace av
