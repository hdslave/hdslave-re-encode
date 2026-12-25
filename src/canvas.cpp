// SPDX-License-Identifier: MIT
#include "canvas.h"

#include "font.h"

#include <algorithm>
#if defined(__ARM_NEON) && !defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace reencode
{

Rect Rect::intersect(const Rect& o) const
{
    const int x0 = std::max(x, o.x), y0 = std::max(y, o.y);
    const int x1 = std::min(x + w, o.x + o.w), y1 = std::min(y + h, o.y + o.h);
    return x1 > x0 && y1 > y0 ? Rect{x0, y0, x1 - x0, y1 - y0} : Rect{};
}

Rect Rect::unite(const Rect& o) const
{
    if (empty())
        return o;
    if (o.empty())
        return *this;
    const int x0 = std::min(x, o.x), y0 = std::min(y, o.y);
    const int x1 = std::max(x + w, o.x + o.w), y1 = std::max(y + h, o.y + o.h);
    return {x0, y0, x1 - x0, y1 - y0};
}

Canvas::Canvas(uint32_t* pixels, int width, int height, int stride)
    : px_(pixels), w_(width), h_(height), stride_(stride), clip_{0, 0, width, height}
{
}

void Canvas::fill(const Rect& r, uint32_t c)
{
    const Rect a = r.intersect(clip_);
#if defined(__ARM_NEON) && !defined(__aarch64__)
    if (a.empty())
        return;
    // The screen API guarantees pixel alignment, but pitch may include padding.
    const auto colour = vdupq_n_u32(c);
    for (int y = a.y; y < a.y + a.h; ++y)
    {
        uint32_t* out = px_ + y * stride_ + a.x;
        int left = a.w;
        for (; left >= 16; left -= 16, out += 16)
        {
            vst1q_u32(out, colour);
            vst1q_u32(out + 4, colour);
            vst1q_u32(out + 8, colour);
            vst1q_u32(out + 12, colour);
        }
        for (; left >= 4; left -= 4, out += 4)
            vst1q_u32(out, colour);
        if (left & 2)
        {
            out[0] = out[1] = c;
            out += 2;
        }
        if (left & 1)
            *out = c;
    }
#else
    for (int y = a.y; y < a.y + a.h; ++y)
        std::fill_n(px_ + y * stride_ + a.x, a.w, c);
#endif
}

int Canvas::textWidth(const char* s, int dot)
{
    int n = 0;
    while (s[n])
        ++n;
    return kGlyphWide * dot * n;
}

void Canvas::text(int x, int y, const char* s, int dot, uint32_t ink)
{
    for (; *s; ++s, x += kGlyphWide * dot)
    {
        if (*s <= ' ' || *s > '~' || ! sees({x, y, kGlyphWide * dot, kGlyphTall * dot}))
            continue;
        const uint8_t* const rows = kGlyph[*s - ' '];
        for (int r = 0; r < kGlyphTall; ++r)
            for (unsigned left = rows[r], from = 0; left != 0;)
            {
                while (! (left & 1))
                    left >>= 1, ++from;
                unsigned wide = 0;
                while (left & 1)
                    left >>= 1, ++wide;
                fill({x + static_cast<int>(from) * dot, y + r * dot, static_cast<int>(wide) * dot, dot}, ink);
                from += wide;
            }
    }
}

} // namespace reencode
