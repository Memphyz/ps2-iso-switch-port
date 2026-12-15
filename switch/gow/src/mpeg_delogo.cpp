// Removes a logo burned into the game's movies.
//
// The user's disc is a fan-subtitled one whose movies carry the translators'
// logo in a corner. Every decoded picture goes through libmpeg2's
// mpeg2_parse (Kernel/Stubs/MPEG.cpp converts info->display_fbuf to RGBA
// right after it). This wrapper (-Wl,--wrap=mpeg2_parse) hands that
// conversion a copy of the picture in which the logo's rectangle is filled
// from its border, as FFmpeg's delogo filter does. libmpeg2 only writes
// display_fbuf, never reads it back to decode (header.c), so pointing it at
// the copy leaves the reference pictures, and the prediction of the next
// ones, untouched.
//
// GOW_DELOGO=x0,y0,x1,y1 sets the rectangle as fractions of the picture;
// GOW_DELOGO=0 turns it off. GOW_DELOGO_DIAG=1 logs each new picture size.

#include <cstdint>
extern "C"
{
#include <mpeg2.h>
}

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" mpeg2_state_t __real_mpeg2_parse(mpeg2dec_t *dec);

namespace
{
    struct Rect
    {
        float x0, y0, x1, y1;
        bool on;
    };

    const Rect &rect()
    {
        static const Rect r = [] {
            // measured on the opening movie: the logo spans about 0.75-0.95 of
            // the width and 0.06-0.25 of the height, plus a margin
            Rect v{0.735f, 0.04f, 0.97f, 0.27f, true};
            const char *e = std::getenv("GOW_DELOGO");
            if (e && e[0] == '0' && e[1] == '\0')
                v.on = false;
            else if (e)
                std::sscanf(e, "%f,%f,%f,%f", &v.x0, &v.y0, &v.x1, &v.y1);
            return v;
        }();
        return r;
    }

    // Fills [x0,x1) x [y0,y1) of a plane from the rows and columns just
    // outside it: the mean of the horizontal and the vertical interpolation.
    void fill(uint8_t *p, int stride, int w, int h, int x0, int y0, int x1, int y1)
    {
        x0 = std::clamp(x0, 0, w), x1 = std::clamp(x1, 0, w);
        y0 = std::clamp(y0, 0, h), y1 = std::clamp(y1, 0, h);
        if (x1 - x0 < 1 || y1 - y0 < 1)
            return;
        const bool hasL = x0 > 0, hasR = x1 < w, hasT = y0 > 0, hasB = y1 < h;
        const int rw = x1 - x0 + 1, rh = y1 - y0 + 1;
        std::vector<uint8_t> top(p + (hasT ? y0 - 1 : y1) * stride, p + (hasT ? y0 - 1 : y1) * stride + w);
        std::vector<uint8_t> bottom(p + (hasB ? y1 : y0 - 1) * stride, p + (hasB ? y1 : y0 - 1) * stride + w);
        for (int y = y0; y < y1; ++y)
        {
            uint8_t *row = p + y * stride;
            const int left = hasL ? row[x0 - 1] : row[x1];
            const int right = hasR ? row[x1] : row[x0 - 1];
            const int dy = y - y0 + 1;
            for (int x = x0; x < x1; ++x)
            {
                const int dx = x - x0 + 1;
                const int hv = (left * (rw - dx) + right * dx) / rw;
                const int vv = (top[x] * (rh - dy) + bottom[x] * dy) / rh;
                row[x] = static_cast<uint8_t>((hv + vv + 1) >> 1);
            }
        }
    }

    struct Copy
    {
        std::vector<uint8_t> planes[3];
        mpeg2_fbuf_t fbuf{};
        unsigned width = 0, height = 0;
    } s_copy;
}

extern "C" mpeg2_state_t __wrap_mpeg2_parse(mpeg2dec_t *dec)
{
    const mpeg2_state_t state = __real_mpeg2_parse(dec);
    if (state != STATE_SLICE && state != STATE_END && state != STATE_INVALID_END)
        return state;
    const Rect &r = rect();
    if (!r.on)
        return state;
    auto *info = const_cast<mpeg2_info_t *>(mpeg2_info(dec));
    if (!info || !info->sequence || !info->display_fbuf || info->display_fbuf == &s_copy.fbuf)
        return state;
    const mpeg2_sequence_t &seq = *info->sequence;
    if (seq.width != s_copy.width || seq.height != s_copy.height)
    {
        s_copy.width = seq.width;
        s_copy.height = seq.height;
        if (std::getenv("GOW_DELOGO_DIAG"))
            std::fprintf(stderr, "[delogo] picture %ux%u (shown %ux%u)\n", seq.width, seq.height, seq.picture_width,
                         seq.picture_height);
    }
    const int pw = static_cast<int>(seq.picture_width), ph = static_cast<int>(seq.picture_height);
    for (int i = 0; i < 3; ++i)
    {
        const int stride = static_cast<int>(i ? seq.chroma_width : seq.width);
        const int rows = static_cast<int>(i ? seq.chroma_height : seq.height);
        const int sx = i && seq.chroma_width < seq.width ? 1 : 0, sy = i && seq.chroma_height < seq.height ? 1 : 0;
        std::vector<uint8_t> &plane = s_copy.planes[i];
        plane.resize(static_cast<size_t>(stride) * rows);
        std::memcpy(plane.data(), info->display_fbuf->buf[i], plane.size());
        const int w = pw >> sx, h = ph >> sy;
        fill(plane.data(), stride, w, h, static_cast<int>(r.x0 * w), static_cast<int>(r.y0 * h),
             static_cast<int>(r.x1 * w + 0.999f), static_cast<int>(r.y1 * h + 0.999f));
        s_copy.fbuf.buf[i] = plane.data();
    }
    s_copy.fbuf.id = info->display_fbuf->id;
    info->display_fbuf = &s_copy.fbuf;
    return state;
}
