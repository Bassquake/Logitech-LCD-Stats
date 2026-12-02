// Small anti-aliased software canvas (no libraries): a 320x240 B,G,R,A frame, shapes, text and PNG output.
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

constexpr int SCREEN_W = 320, SCREEN_H = 240;

using Colour = uint32_t;   // 0x00RRGGBB
constexpr Colour Rgb(int r, int g, int b) { return (r << 16) | (g << 8) | b; }

struct Point {
    float x, y;
};

enum class Face { Small, Mid, MidBold, Big };

class Canvas {
public:
    Canvas();
    const uint8_t *Pixels() const { return px.data(); }   // B, G, R, A
    void Gradient(Colour top, Colour bottom);
    void Fill(int x, int y, int w, int h, Colour c);
    void Rounded(int x0, int y0, int x1, int y1, int radius, Colour c);   // both corners included
    void Circle(float cx, float cy, float r, Colour c);
    void Line(const std::vector<Point> &pts, float width, Colour c);
    void Under(const std::vector<Point> &pts, float bottom, Colour c);    // area below a left-to-right line
    void Text(float x, float y, const std::string &utf8, Face face, Colour c);
    static float Width(const std::string &utf8, Face face);
    bool SavePng(const char *path) const;

private:
    std::vector<uint8_t> px;
    void Blend(int x, int y, Colour c, float alpha);
};

// Remove the last UTF-8 character.
void PopUtf8(std::string &s);
// The first n characters.
std::string Utf8Left(const std::string &s, size_t n);
