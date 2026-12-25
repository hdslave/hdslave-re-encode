// SPDX-License-Identifier: MIT
//
// Drawing into the host's canvas: 32-bit 0xAARRGGBB pixels, rows `stride` pixels apart (SPEC 9, The plug-in's
// screen). Every call is clipped, first to the canvas and then to the clip rectangle, so a panel drawn with its own
// rectangle as the clip never touches a pixel outside it. That is what makes the dirty rectangles of version 2 honest.
#pragma once

#include <cstdint>

namespace reencode
{

struct Rect
{
    int x = 0, y = 0, w = 0, h = 0;
    bool contains(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    bool empty() const { return w <= 0 || h <= 0; }
    Rect intersect(const Rect& o) const;
    Rect unite(const Rect& o) const;
};

class Canvas
{
  public:
    Canvas(uint32_t* pixels, int width, int height, int stride);
    int width() const { return w_; }
    bool sees(const Rect& r) const { return ! r.intersect(clip_).empty(); }
    int height() const { return h_; }
    void setClip(const Rect& r) { clip_ = r.intersect({0, 0, w_, h_}); }
    const Rect& clip() const { return clip_; }

    void fill(const Rect& r, uint32_t argb);
    // Letters on a grid of their own: every one is as wide as the next. A dot is a square of `dot` pixels, and capitals are
    // eight dots high from y on.
    static int textWidth(const char* s, int dot);
    void text(int x, int y, const char* s, int dot, uint32_t argb);

  private:
    uint32_t* px_;
    int w_, h_, stride_;
    Rect clip_;
};

} // namespace reencode
