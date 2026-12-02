#include "canvas.h"
#include "font_data.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

const FontData &Font(Face f)
{
    switch (f) {
    case Face::Small: return FONT_SMALL;
    case Face::Mid: return FONT_MID;
    case Face::MidBold: return FONT_MIDBOLD;
    default: return FONT_BIG;
    }
}

const Glyph *Find(const FontData &f, uint32_t code)
{
    const Glyph *end = f.glyphs + f.count;
    const Glyph *g = std::lower_bound(f.glyphs, end, code, [](const Glyph &a, uint32_t c) { return a.code < c; });
    return g != end && g->code == code ? g : nullptr;
}

uint32_t NextCode(const std::string &s, size_t &i)
{
    unsigned char c = s[i++];
    if (c < 0x80) return c;
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    uint32_t code = c & (0x3F >> extra);
    while (extra-- > 0 && i < s.size() && (s[i] & 0xC0) == 0x80) code = (code << 6) | (s[i++] & 0x3F);
    return code;
}

float SegmentDistance(float px, float py, Point a, Point b)
{
    float dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
    float t = len > 0 ? std::max(0.f, std::min(1.f, ((px - a.x) * dx + (py - a.y) * dy) / len)) : 0;
    return std::hypot(px - a.x - t * dx, py - a.y - t * dy);
}

}  // namespace

void PopUtf8(std::string &s)
{
    while (!s.empty()) {
        unsigned char c = s.back();
        s.pop_back();
        if ((c & 0xC0) != 0x80) break;
    }
}

std::string Utf8Left(const std::string &s, size_t n)
{
    size_t i = 0;
    while (i < s.size() && n--) NextCode(s, i);
    return s.substr(0, i);
}

Canvas::Canvas() : px(SCREEN_W * SCREEN_H * 4, 255) {}

void Canvas::Blend(int x, int y, Colour c, float a)
{
    if (x < 0 || y < 0 || x >= SCREEN_W || y >= SCREEN_H || a <= 0) return;
    if (a > 1) a = 1;
    uint8_t *p = &px[(y * SCREEN_W + x) * 4];
    const int rgb[3] = {int(c & 255), int((c >> 8) & 255), int((c >> 16) & 255)};   // B, G, R
    for (int i = 0; i < 3; i++) p[i] = uint8_t(p[i] + (rgb[i] - p[i]) * a + 0.5f);
}

void Canvas::Gradient(Colour top, Colour bottom)
{
    for (int y = 0; y < SCREEN_H; y++) {
        float t = float(y) / (SCREEN_H - 1);
        auto mix = [&](int shift) {
            int a = (top >> shift) & 255, b = (bottom >> shift) & 255;
            return int(a + (b - a) * t);
        };
        Fill(0, y, SCREEN_W, 1, Rgb(mix(16), mix(8), mix(0)));
    }
}

void Canvas::Fill(int x, int y, int w, int h, Colour c)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) Blend(i, j, c, 1);
}

void Canvas::Rounded(int x0, int y0, int x1, int y1, int radius, Colour c)
{
    float w = float(x1 - x0 + 1), h = float(y1 - y0 + 1), r = std::min(float(radius), std::min(w, h) / 2);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            float cx = x + 0.5f - x0, cy = y + 0.5f - y0;
            float dx = std::max(std::max(r - cx, cx - (w - r)), 0.f), dy = std::max(std::max(r - cy, cy - (h - r)), 0.f);
            Blend(x, y, c, r - std::hypot(dx, dy) + 0.5f);
        }
}

void Canvas::Circle(float cx, float cy, float r, Colour c)
{
    for (int y = int(cy - r - 1); y <= int(cy + r + 1); y++)
        for (int x = int(cx - r - 1); x <= int(cx + r + 1); x++)
            Blend(x, y, c, r - std::hypot(x + 0.5f - cx, y + 0.5f - cy) + 0.5f);
}

// Distance to the whole poly-line, so joints are not blended twice.
void Canvas::Line(const std::vector<Point> &pts, float width, Colour c)
{
    if (pts.size() < 2) return;
    float lo = pts[0].y, hi = pts[0].y, left = pts[0].x, right = pts[0].x;
    for (const Point &p : pts) {
        lo = std::min(lo, p.y);
        hi = std::max(hi, p.y);
        left = std::min(left, p.x);
        right = std::max(right, p.x);
    }
    for (int y = int(lo - width); y <= int(hi + width); y++)
        for (int x = int(left - width); x <= int(right + width); x++) {
            float best = 1e9f;
            for (size_t i = 1; i < pts.size(); i++)
                best = std::min(best, SegmentDistance(x + 0.5f, y + 0.5f, pts[i - 1], pts[i]));
            Blend(x, y, c, width / 2 - best + 0.5f);
        }
}

void Canvas::Under(const std::vector<Point> &pts, float bottom, Colour c)
{
    for (size_t i = 1; i < pts.size(); i++) {
        const Point a = pts[i - 1], b = pts[i];
        for (int x = int(std::floor(a.x + 0.5f)); x < int(std::floor(b.x + 0.5f)); x++) {
            float t = b.x > a.x ? std::max(0.f, std::min(1.f, (x + 0.5f - a.x) / (b.x - a.x))) : 0;
            float top = a.y + (b.y - a.y) * t;
            for (int y = int(top); y < int(bottom); y++) Blend(x, y, c, std::min(1.f, y + 1 - top));
        }
    }
}

float Canvas::Width(const std::string &s, Face face)
{
    const FontData &f = Font(face);
    int total = 0;
    for (size_t i = 0; i < s.size();) {
        const Glyph *g = Find(f, NextCode(s, i));
        if (!g) g = Find(f, '?');
        total += g->advance64;
    }
    return total / 64.f;
}

void Canvas::Text(float x, float y, const std::string &s, Face face, Colour c)
{
    const FontData &f = Font(face);
    int pen = int(std::lround(x * 64)), top = int(std::lround(y));
    for (size_t i = 0; i < s.size();) {
        const Glyph *g = Find(f, NextCode(s, i));
        if (!g) g = Find(f, '?');
        int gx = (pen + 32) / 64 + g->x, gy = top + g->y;
        for (int j = 0; j < g->h; j++)
            for (int k = 0; k < g->w; k++) Blend(gx + k, gy + j, c, f.alpha[g->offset + j * g->w + k] / 255.f);
        pen += g->advance64;
    }
}

// PNG with an uncompressed ("stored") zlib stream, which needs no compression library.
bool Canvas::SavePng(const char *path) const
{
    auto be = [](std::string &s, uint32_t v) {
        for (int i = 24; i >= 0; i -= 8) s += char(v >> i);
    };
    auto chunk = [&](FILE *f, const char *type, const std::string &data) {
        std::string head, body = std::string(type, 4) + data, tail;
        be(head, uint32_t(data.size()));
        uint32_t crc = 0xFFFFFFFFu;
        for (unsigned char ch : body) {
            crc ^= ch;
            for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1));
        }
        be(tail, ~crc);
        fwrite(head.data(), 1, head.size(), f);
        fwrite(body.data(), 1, body.size(), f);
        fwrite(tail.data(), 1, tail.size(), f);
    };
    std::string raw;
    for (int y = 0; y < SCREEN_H; y++) {
        raw += char(0);
        for (int x = 0; x < SCREEN_W; x++) {
            const uint8_t *p = &px[(y * SCREEN_W + x) * 4];
            raw += char(p[2]);
            raw += char(p[1]);
            raw += char(p[0]);
        }
    }
    std::string z = "\x78\x01";
    for (size_t at = 0; at < raw.size(); at += 65535) {
        size_t n = std::min<size_t>(65535, raw.size() - at);
        z += char(at + n == raw.size() ? 1 : 0);
        z += char(n & 255);
        z += char(n >> 8);
        z += char(~n & 255);
        z += char((~n >> 8) & 255);
        z.append(raw, at, n);
    }
    uint32_t a = 1, b = 0;
    for (unsigned char ch : raw) {
        a = (a + ch) % 65521;
        b = (b + a) % 65521;
    }
    be(z, (b << 16) | a);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    std::string ihdr;
    be(ihdr, SCREEN_W);
    be(ihdr, SCREEN_H);
    ihdr += std::string("\x08\x02\x00\x00\x00", 5);
    chunk(f, "IHDR", ihdr);
    chunk(f, "IDAT", z);
    chunk(f, "IEND", "");
    return fclose(f) == 0;
}
