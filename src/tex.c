/* tex.c - draws every texture with code, so the game needs no picture files */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "tex.h"
#include "platform.h"
#include "noise.h"

R3DTex *TEX[T_COUNT];

static float rnd(int x, int y, uint32_t s) { return hash2i(x, y, s); }

static inline px16 rgb(float r, float g, float b)
{
    int R = (int)r, G = (int)g, B = (int)b;
    R = R < 0 ? 0 : R > 255 ? 255 : R;
    G = G < 0 ? 0 : G > 255 ? 255 : G;
    B = B < 0 ? 0 : B > 255 ? 255 : B;
    return PX16(R, G, B);
}

static inline void put(R3DTex *t, int x, int y, px16 c) { t->pix[(y & (t->h - 1)) * t->w + (x & (t->w - 1))] = c; }

/* tileable noise: value noise on a grid that wraps every 'period' cells */
static float tnoise(float x, float y, int period, uint32_t seed)
{
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - x0, fy = y - y0;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    int a0 = ((x0 % period) + period) % period, a1 = (a0 + 1) % period;
    int b0 = ((y0 % period) + period) % period, b1 = (b0 + 1) % period;
    float v00 = rnd(a0, b0, seed), v10 = rnd(a1, b0, seed), v01 = rnd(a0, b1, seed), v11 = rnd(a1, b1, seed);
    return (v00 + (v10 - v00) * fx) * (1 - fy) + (v01 + (v11 - v01) * fx) * fy;
}

static void make_ground(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float n = 0.55f * tnoise(x / 8.0f, y / 8.0f, t->w / 8, 1) + 0.3f * tnoise(x / 3.0f, y / 3.0f, t->w / 3 + 1, 2) + 0.15f * rnd(x, y, 3);
            float v = 160 + (n - 0.5f) * 100;
            put(t, x, y, rgb(v, v, v));
        }
}

static void make_water(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float n = tnoise(x / 4.0f, y / 2.0f, t->w / 4, 11) * 0.7f + rnd(x, y, 12) * 0.3f;
            float v = 150 + (n - 0.5f) * 70;
            if (n > 0.78f) v = 235;   /* sparkles */
            put(t, x, y, rgb(v * 0.85f, v * 0.95f, v));
        }
}

static float asphalt(int x, int y, uint32_t s) { return 62 + rnd(x, y, s) * 22 + tnoise(x / 6.0f, y / 6.0f, 16, s + 1) * 14; }

static void make_runway(R3DTex *t)   /* 64 wide (across) x 128 long */
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float v = asphalt(x, y, 21);
            px16 c = rgb(v, v, v * 1.03f);
            if (x < 2 || x >= t->w - 2) c = rgb(225, 225, 220);                           /* edge lines */
            if (x >= 31 && x <= 32 && (y % 64) < 36) c = rgb(230, 230, 225);              /* centre dashes */
            put(t, x, y, c);
        }
}

static void make_piano(R3DTex *t)    /* 64 x 32 */
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float v = asphalt(x, y, 22);
            int stripe = x >= 4 && x < t->w - 4 && ((x - 4) % 7) < 4 && y > 2 && y < t->h - 3;
            put(t, x, y, stripe ? rgb(232, 232, 228) : rgb(v, v, v));
        }
}

static void make_taxi(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float v = asphalt(x, y, 23) + 6;
            put(t, x, y, (x == 15 || x == 16) ? rgb(220, 180, 40) : rgb(v, v, v));
        }
}

static void make_apron(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float v = 150 + rnd(x, y, 31) * 20 + tnoise(x / 5.0f, y / 5.0f, 6, 32) * 18;
            if ((x % 16) == 0 || (y % 16) == 0) v -= 40;
            put(t, x, y, rgb(v, v * 0.98f, v * 0.94f));
        }
}

static void make_terminal(R3DTex *t)   /* 64 x 64: two floors of window bands */
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float n = rnd(x, y, 41) * 12;
            px16 c = rgb(200 + n, 198 + n, 188 + n);
            int fy = y % 32;
            if (fy >= 8 && fy < 24) {
                int glass = (x % 8) != 0;
                c = glass ? rgb(70 + n, 110 + n, 140 + n * 2) : rgb(120, 120, 125);
                if (glass && fy < 11) c = rgb(150, 190, 215);
            }
            put(t, x, y, c);
        }
}

static void make_hangar(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float v = 150 + ((x % 4) < 2 ? 18 : -10) + rnd(x, y, 51) * 10 - (y > t->h - 4 ? 40 : 0);
            put(t, x, y, rgb(v * 0.9f, v * 0.95f, v));
        }
}

static void make_tower_cab(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            int frame = (x % 8) == 0 || y < 2 || y > t->h - 3;
            put(t, x, y, frame ? rgb(60, 60, 64) : rgb(60 + y * 2, 110 + y * 2, 140 + y));
        }
}

static void make_roof(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float v = 95 + rnd(x, y, 61) * 25 - ((y % 8) == 0 ? 25 : 0);
            put(t, x, y, rgb(v, v * 0.95f, v * 0.9f));
        }
}

static void make_brick(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            int row = y / 4, off = (row & 1) * 4;
            int mortar = (y % 4) == 0 || ((x + off) % 8) == 0;
            float n = rnd(x / 8, row, 71) * 30 + rnd(x, y, 72) * 10;
            put(t, x, y, mortar ? rgb(170, 165, 155) : rgb(150 + n, 70 + n * 0.5f, 50));
        }
}

static void make_pine(R3DTex *t)   /* 32 x 64, see-through around the tree */
{
    memset(t->pix, 0, sizeof(px16) * t->w * t->h);
    int W = t->w, H = t->h;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float fy = (float)y / H;              /* 0 top .. 1 bottom */
            float half = fy < 0.85f ? (0.04f + fy * 0.52f) * W : 0;
            /* layered branches */
            float layer = fmodf(fy * 6, 1.0f);
            half *= 0.75f + 0.25f * layer;
            float dx = fabsf(x + 0.5f - W * 0.5f);
            if (dx < half - rnd(x, y, 81) * 2.0f) {
                float s = 0.7f + 0.3f * (1 - dx / (half + 1)) - rnd(x, y, 82) * 0.25f;
                put(t, x, y, rgb(40 * s, 105 * s, 50 * s));
            } else if (fy >= 0.8f && dx < 2) put(t, x, y, rgb(90, 60, 35));
        }
}

static void make_round(R3DTex *t)   /* 32 x 32 */
{
    memset(t->pix, 0, sizeof(px16) * t->w * t->h);
    int W = t->w, H = t->h;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float dx = (x + 0.5f - W * 0.5f) / (W * 0.46f), dy = (y + 0.5f - H * 0.4f) / (H * 0.38f);
            float d = dx * dx + dy * dy + (rnd(x, y, 91) - 0.5f) * 0.35f;
            if (d < 1) {
                float s = 0.65f + 0.35f * (1 - dy) * 0.5f + rnd(x / 3, y / 3, 92) * 0.25f;
                put(t, x, y, rgb(60 * s, 120 * s, 45 * s));
            } else if (y > H * 0.7f && fabsf(x + 0.5f - W * 0.5f) < 2) put(t, x, y, rgb(95, 65, 40));
        }
}

static void make_cloud(R3DTex *t)   /* 64 x 32 puffy cloud */
{
    memset(t->pix, 0, sizeof(px16) * t->w * t->h);
    int W = t->w, H = t->h;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float fx = (x + 0.5f) / W - 0.5f, fy = (y + 0.5f) / H - 0.6f;
            float n = tnoise(x / 6.0f, y / 6.0f, 11, 101) * 0.6f + tnoise(x / 2.5f, y / 2.5f, 26, 102) * 0.4f;
            float d = fx * fx * 4.2f + fy * fy * 3.2f;
            if (fy > 0.25f) d += 10;     /* flat bottom */
            if (d < 0.38f + (n - 0.5f) * 0.45f) {
                float s = 200 + n * 50 - fy * 60;
                put(t, x, y, rgb(s, s, s * 1.02f));
            }
        }
}

static void make_windows(R3DTex *t)   /* 32 x 8: one window repeated, see-through around it */
{
    memset(t->pix, 0, sizeof(px16) * t->w * t->h);
    for (int y = 1; y < t->h - 1; y++)
        for (int x = 0; x < t->w; x++) {
            int wx = x % 8;
            if (wx >= 2 && wx <= 5 && !((wx == 2 || wx == 5) && (y == 1 || y == t->h - 2)))
                put(t, x, y, rgb(40, 55, 75));
        }
}

static void make_panel(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float v = 58 + rnd(x, y, 111) * 10 + tnoise(x / 4.0f, y / 4.0f, 8, 112) * 8;
            put(t, x, y, rgb(v, v * 1.02f, v * 1.06f));
        }
}

static void make_seat(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float v = rnd(x, y, 121) * 25;
            int pat = ((x / 2 + y / 2) % 5) == 0;
            put(t, x, y, pat ? rgb(70 + v, 90 + v, 160 + v) : rgb(35 + v, 50 + v, 110 + v));
        }
}

static void make_carpet(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float v = rnd(x, y, 131) * 30;
            put(t, x, y, rgb(70 + v, 60 + v, 80 + v));
        }
}

static void make_cabin_wall(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float v = 215 + rnd(x, y, 141) * 15 - (y > t->h - 3 ? 40 : 0);
            put(t, x, y, rgb(v, v * 0.98f, v * 0.94f));
        }
}

static void make_cabin_win(R3DTex *t)   /* 16 x 16: wall panel with one window hole */
{
    make_cabin_wall(t);
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float dx = (x - 7.5f) / 3.6f, dy = (y - 6.5f) / 4.6f;
            float r = dx * dx * dx * dx + dy * dy * dy * dy;
            if (r < 1) t->pix[y * t->w + x] = 0;
            else if (r < 1.9f) put(t, x, y, rgb(150, 150, 155));
        }
}

static void make_houses(R3DTex *t)   /* towns seen from high up: roofs, streets, gardens */
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            int bx = x / 8, by = y / 8, lx = x % 8, ly = y % 8;
            px16 c;
            if (lx == 0 || ly == 0) c = rgb(110, 110, 105);                        /* streets */
            else if (rnd(bx, by, 151) < 0.2f) c = rgb(70, 115, 55);                /* park */
            else {
                int house = lx >= 2 && lx <= 6 && ly >= 2 && ly <= 5;
                float r = rnd(bx, by, 152);
                c = house ? (r < 0.5f ? rgb(160, 80, 60) : r < 0.8f ? rgb(120, 110, 110) : rgb(185, 180, 170))
                          : rgb(85, 125, 60);
            }
            put(t, x, y, c);
        }
}

static void make_road(R3DTex *t)   /* 32 across x 32 along: one dash and one gap of the middle line */
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float v = asphalt(x, y, 25) + 10;
            px16 c = rgb(v, v, v * 1.02f);
            if (x == 2 || x == t->w - 3) c = rgb(190, 190, 182);                 /* edge lines */
            if (x < 2 || x >= t->w - 2) c = rgb(v + 30, v + 26, v + 18);          /* worn edges */
            if ((x == 15 || x == 16) && y < 14) c = rgb(225, 225, 218);            /* middle dashes */
            put(t, x, y, c);
        }
}

static void make_block(R3DTex *t)   /* 32 x 32: two floors of four windows */
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            float n = rnd(x, y, 171) * 14;
            px16 c = rgb(190 + n, 188 + n, 180 + n);
            int fy = y % 16, fx = x % 8;
            if (fy >= 4 && fy < 12 && fx >= 2 && fx < 7) {
                float k = rnd(x / 8, y / 16, 172);
                c = k < 0.15f ? rgb(200, 180, 110) : rgb(60 + n, 82 + n, 104 + n * 2);   /* a few lit or sunny panes */
                if (fy == 4) c = rgb(120, 126, 130);
            }
            put(t, x, y, c);
        }
}

static void make_fields(R3DTex *t)
{
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            int fx = x / 16, fy = y / 16;
            float r = rnd(fx, fy, 161);
            float v = rnd(x, y, 162) * 14;
            px16 c;
            if (r < 0.3f) c = rgb(190 + v, 170 + v, 90);                          /* wheat */
            else if (r < 0.55f) c = rgb(120 + v, 95 + v, 60 + v);                 /* ploughed */
            else if (r < 0.8f) c = rgb(110 + v, 160 + v, 70);                     /* bright crop */
            else c = rgb(80 + v, 130 + v, 60);
            if ((r < 0.55f) && (((fx & 1) ? x : y) % 3) == 0) c = rgb(100 + v, 80 + v, 50);   /* furrows */
            if ((x % 16) == 0 || (y % 16) == 0) c = rgb(70, 100, 50);              /* hedges */
            put(t, x, y, c);
        }
}

/* a picture made by tools/blender/export_a10.py: 2 bytes a pixel (little-endian px16), top row first.
 * When the file is missing the plane is plain light grey. */
static void load_bin(R3DTex *t, const char *name)
{
    char p[512];
    snprintf(p, sizeof p, "%s%s", plat_asset_dir(), name);
    FILE *f = fopen(p, "rb");
    size_t n = (size_t)t->w * t->h, got = 0;
    if (f) {
        unsigned char *b = (unsigned char *)t->pix;
        got = fread(b, 2, n, f);
        fclose(f);
        /* the file is little-endian, like the Vita and PCs; fix it up anywhere else */
        const unsigned one = 1;
        if (!*(const unsigned char *)&one)
            for (size_t i = 0; i < got; i++) t->pix[i] = (px16)(b[2 * i] | (b[2 * i + 1] << 8));
    }
    for (size_t i = got; i < n; i++) t->pix[i] = PX16(196, 200, 204);
}

/* the A-10's paint, made the first time a textured part asks for it (today's low-poly A-10 has
 * plain colours only, so it is never made and its 512 KB stay free) */
R3DTex *tex_a10_skin(void)
{
    if (!TEX[T_A10_SKIN]) {
        TEX[T_A10_SKIN] = tex_new(9, 9);
        if (TEX[T_A10_SKIN]) load_bin(TEX[T_A10_SKIN], "tex/a10_skin.bin");
    }
    return TEX[T_A10_SKIN];
}

void tex_init(void)
{
    static const struct { int id, wb, hb; void (*fn)(R3DTex *); } L[] = {
        {T_GROUND, 6, 6, make_ground}, {T_WATER, 5, 5, make_water}, {T_RUNWAY, 6, 7, make_runway},
        {T_PIANO, 6, 5, make_piano}, {T_TAXI, 5, 5, make_taxi}, {T_APRON, 5, 5, make_apron},
        {T_TERMINAL, 6, 6, make_terminal}, {T_HANGAR, 5, 5, make_hangar}, {T_TOWER_CAB, 5, 4, make_tower_cab},
        {T_ROOF, 5, 5, make_roof}, {T_BRICK, 5, 5, make_brick}, {T_TREE_PINE, 5, 6, make_pine},
        {T_TREE_ROUND, 5, 5, make_round}, {T_CLOUD, 6, 5, make_cloud}, {T_WINDOWS, 5, 3, make_windows},
        {T_PANEL, 5, 5, make_panel}, {T_SEAT, 4, 4, make_seat}, {T_CARPET, 4, 4, make_carpet},
        {T_CABIN_WALL, 4, 4, make_cabin_wall}, {T_CABIN_WIN, 4, 4, make_cabin_win}, {T_HOUSES, 6, 6, make_houses}, {T_FIELDS, 6, 6, make_fields},
        {T_ROAD, 5, 5, make_road}, {T_BLOCK, 5, 5, make_block},
    };
    for (unsigned i = 0; i < sizeof L / sizeof L[0]; i++) {
        if (TEX[L[i].id]) continue;
        TEX[L[i].id] = tex_new(L[i].wb, L[i].hb);
        if (TEX[L[i].id]) L[i].fn(TEX[L[i].id]);
    }
}

const R3DTex *tex_runway_number(int number)
{
    static R3DTex *nums[37];
    if (number < 1 || number > 36) number = 36;
    if (!nums[number]) {
        R3DTex *t = tex_new(6, 6);
        if (!t) return TEX[T_RUNWAY];
        for (int y = 0; y < t->h; y++)
            for (int x = 0; x < t->w; x++) {
                float v = asphalt(x, y, 24);
                put(t, x, y, rgb(v, v, v));
            }
        char s[4];
        snprintf(s, sizeof s, "%d", number);
        /* drawn upside down in texture space so it reads right when you land: v runs along the runway */
        R3DTex *tmp = tex_new(6, 6);
        if (tmp) {
            memset(tmp->pix, 0, sizeof(px16) * 64 * 64);
            cv_text_c(tmp, 32, 18, 4, PX16(232, 232, 228), s);
            for (int y = 0; y < 64; y++)
                for (int x = 0; x < 64; x++)
                    if (tmp->pix[y * 64 + x] & 0x8000) put(t, x, 63 - y, tmp->pix[y * 64 + x]);
            tex_free(tmp);
        }
        nums[number] = t;
    }
    return nums[number];
}

void tex_thermal(int on)
{
    static R3DTex *grey[T_COUNT], *colour[T_COUNT];
    static unsigned made_rev[T_COUNT];
    static int swapped;
    if (!on) {
        if (!swapped) return;
        for (int i = 0; i < T_COUNT; i++) if (colour[i]) { TEX[i] = colour[i]; colour[i] = NULL; }
        swapped = 0;
        return;
    }
    if (swapped) return;
    for (int i = 0; i < T_COUNT; i++) {
        R3DTex *src = TEX[i];
        if (!src || i == T_A10_SKIN) continue;
        if (!grey[i] || grey[i]->w != src->w || grey[i]->h != src->h) {
            tex_free(grey[i]);
            grey[i] = tex_new(src->wbits, src->hbits);
            if (!grey[i]) continue;
            made_rev[i] = src->rev + 1;
        }
        if (made_rev[i] != src->rev) {
            int n = src->w * src->h;
            for (int k = 0; k < n; k++) {
                px16 p = src->pix[k];
                unsigned l = (PX16_R(p) * 77u + PX16_G(p) * 150u + PX16_B(p) * 29u) >> 8;
                grey[i]->pix[k] = (px16)((PX16(l, l, l) & 0x7fffu) | (p & 0x8000u));
            }
            made_rev[i] = src->rev;
            grey[i]->rev++;
        }
        colour[i] = src;
        TEX[i] = grey[i];
    }
    swapped = 1;
}
