/* gfx.c - shapes built out of triangles, so the look is the same on the Vita and in tests */
#include <math.h>
#include "platform.h"

#define PI_F 3.14159265f

u32 col_lerp(u32 a, u32 b, float t)
{
    if (t <= 0) return a;
    if (t >= 1) return b;
    return RGBA(COL_R(a) + (COL_R(b) - COL_R(a)) * t, COL_G(a) + (COL_G(b) - COL_G(a)) * t,
                COL_B(a) + (COL_B(b) - COL_B(a)) * t, COL_A(a) + (COL_A(b) - COL_A(a)) * t);
}

static int clamp255(float v) { return v < 0 ? 0 : v > 255 ? 255 : (int)v; }

u32 col_mul(u32 c, float r, float g, float b)
{
    return RGBA(clamp255(COL_R(c) * r), clamp255(COL_G(c) * g), clamp255(COL_B(c) * b), COL_A(c));
}

u32 col_alpha(u32 c, int a) { return (c & 0x00FFFFFFu) | ((u32)(a < 0 ? 0 : a > 255 ? 255 : a) << 24); }

void gfx_rect(float x, float y, float w, float h, u32 c)
{
    gfx_tri(x, y, x + w, y, x + w, y + h, c);
    gfx_tri(x, y, x + w, y + h, x, y + h, c);
}

void gfx_rect_vgrad(float x, float y, float w, float h, u32 top, u32 bottom)
{
    gfx_tri3(x, y, top, x + w, y, top, x + w, y + h, bottom);
    gfx_tri3(x, y, top, x + w, y + h, bottom, x, y + h, bottom);
}

void gfx_quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, u32 c)
{
    gfx_tri(x0, y0, x1, y1, x2, y2, c);
    gfx_tri(x0, y0, x2, y2, x3, y3, c);
}

void gfx_poly(const float *xy, int n, u32 c)
{
    for (int i = 1; i + 1 < n; i++)
        gfx_tri(xy[0], xy[1], xy[i * 2], xy[i * 2 + 1], xy[i * 2 + 2], xy[i * 2 + 3], c);
}

void gfx_line(float x0, float y0, float x1, float y1, float w, u32 c)
{
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.001f) return;
    float nx = -dy / len * w * 0.5f, ny = dx / len * w * 0.5f;
    gfx_quad(x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, c);
}

static int circle_segments(float r)
{
    int n = (int)(r * 0.6f) + 8;
    return n > 40 ? 40 : n;
}

void gfx_circle(float x, float y, float r, u32 c)
{
    if (r < 0.5f) return;
    int n = circle_segments(r);
    float px = x + r, py = y;
    for (int i = 1; i <= n; i++) {
        float a = i * 2 * PI_F / n;
        float nx = x + cosf(a) * r, ny = y + sinf(a) * r;
        gfx_tri(x, y, px, py, nx, ny, c);
        px = nx; py = ny;
    }
}

void gfx_ellipse(float x, float y, float rx, float ry, float ang, u32 c)
{
    int n = circle_segments(rx > ry ? rx : ry);
    float ca = cosf(ang), sa = sinf(ang);
    float px = x + ca * rx, py = y + sa * rx;
    for (int i = 1; i <= n; i++) {
        float a = i * 2 * PI_F / n;
        float lx = cosf(a) * rx, ly = sinf(a) * ry;
        float nx = x + lx * ca - ly * sa, ny = y + lx * sa + ly * ca;
        gfx_tri(x, y, px, py, nx, ny, c);
        px = nx; py = ny;
    }
}

void gfx_ring(float x, float y, float r, float w, u32 c)
{
    int n = circle_segments(r);
    float r0 = r - w * 0.5f, r1 = r + w * 0.5f;
    for (int i = 0; i < n; i++) {
        float a0 = i * 2 * PI_F / n, a1 = (i + 1) * 2 * PI_F / n;
        gfx_quad(x + cosf(a0) * r0, y + sinf(a0) * r0, x + cosf(a0) * r1, y + sinf(a0) * r1,
                 x + cosf(a1) * r1, y + sinf(a1) * r1, x + cosf(a1) * r0, y + sinf(a1) * r0, c);
    }
}

void gfx_frame(float x, float y, float w, float h, float t, u32 c)
{
    gfx_rect(x, y, w, t, c);
    gfx_rect(x, y + h - t, w, t, c);
    gfx_rect(x, y + t, t, h - 2 * t, c);
    gfx_rect(x + w - t, y + t, t, h - 2 * t, c);
}

void gfx_text_c(float cx, float y, float size, u32 color, const char *s)
{
    gfx_text(cx - gfx_text_width(size, s) * 0.5f, y, size, color, s);
}

void gfx_text_r(float rx, float y, float size, u32 color, const char *s)
{
    gfx_text(rx - gfx_text_width(size, s), y, size, color, s);
}

void gfx_panel(float x, float y, float w, float h)
{
    gfx_rect(x, y, w, h, RGBA(8, 14, 24, 190));
    gfx_frame(x, y, w, h, 2, RGBA(120, 200, 255, 140));
}
