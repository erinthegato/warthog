/* font.c - smooth text on the PC (DejaVu Sans Bold, drawn with stb_truetype).
 *
 * Each text size is drawn once into a shared picture of letters (the atlas) at the size it really has
 * on the screen, so 1920x1080 text is as sharp as the screen allows. plat_pc.c draws the letters out of
 * that picture with the rest of the 2D. When the atlas is full it starts again. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_truetype.h"
#pragma GCC diagnostic pop
#include "pc.h"
#include "pc_internal.h"
#include "r3d.h"

#define FIRST 32
#define NCH 95
#define AT_W 1024
#define AT_H 2048
#define MAX_SIZES 48
/* the game's sizes were made for the Vita's own font, which is narrower than DejaVu */
#define HEIGHT_K 0.92f
#define SQUEEZE 0.86f

typedef struct { int px; int y0; stbtt_bakedchar ch[NCH]; unsigned used; } Size;

static unsigned char *g_ttf;
static int g_ok;
static unsigned char *g_atlas;     /* AT_W x AT_H, one byte per pixel */
static int g_atlas_y = 4;          /* next free row (rows 0..3 are solid white, for flat shapes) */
static Size g_sizes[MAX_SIZES];
static int g_nsizes;
static unsigned g_clock;
int font_atlas_dirty;              /* plat_pc.c sends the atlas to the graphics card again */
int font_atlas_gen;                /* goes up when the atlas is started again */

const unsigned char *font_atlas(int *w, int *h) { *w = AT_W; *h = AT_H; return g_atlas; }

int font_init(void)
{
    g_atlas = calloc(AT_W, AT_H);
    if (!g_atlas) return 0;
    memset(g_atlas, 255, AT_W * 4);
    char path[1024];
    snprintf(path, sizeof path, "%spc/DejaVuSans-Bold.ttf", plat_asset_dir());
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(path, sizeof path, "%spc/assets/DejaVuSans-Bold.ttf", plat_asset_dir());
        f = fopen(path, "rb");
    }
    if (!f) { fprintf(stderr, "font: %s not found, using the small built-in letters\n", path); return 0; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    g_ttf = malloc((size_t)n);
    if (!g_ttf || fread(g_ttf, 1, (size_t)n, f) != (size_t)n) { fclose(f); return 0; }
    fclose(f);
    font_atlas_dirty = 1;
    g_ok = 1;
    return 1;
}

static void reset_atlas(void)
{
    pc_batch_flush();   /* letters already waiting are drawn from the old atlas first */
    memset(g_atlas + AT_W * 4, 0, (size_t)AT_W * (AT_H - 4));
    g_atlas_y = 4;
    g_nsizes = 0;
    font_atlas_gen++;
    font_atlas_dirty = 1;
}

static Size *get_size(int px)
{
    g_clock++;
    for (int i = 0; i < g_nsizes; i++)
        if (g_sizes[i].px == px) { g_sizes[i].used = g_clock; return &g_sizes[i]; }
    /* rows this size needs, roughly */
    int per_row = AT_W / (px + 2);
    if (per_row < 1) per_row = 1;
    int need = (NCH / per_row + 2) * (px + 2) + px;
    if (need > AT_H - 4) return NULL;
    if (g_nsizes >= MAX_SIZES || g_atlas_y + need > AT_H) reset_atlas();
    Size *s = &g_sizes[g_nsizes];
    int rows = stbtt_BakeFontBitmap(g_ttf, 0, (float)px, g_atlas + (size_t)g_atlas_y * AT_W, AT_W, AT_H - g_atlas_y,
                                    FIRST, NCH, s->ch);
    if (rows <= 0) { reset_atlas(); return NULL; }
    s->px = px;
    s->y0 = g_atlas_y;
    s->used = g_clock;
    g_atlas_y += rows + 1;
    g_nsizes++;
    font_atlas_dirty = 1;
    return s;
}

/* size is in the game's 960x544 pixels; scale = screen pixels per game pixel */
static float glyph_px(float size) { return size * HEIGHT_K * pc_text_scale(); }

float font_width(float size, const char *s)
{
    if (!g_ok || !s) return 0;
    int px = (int)(glyph_px(size) + 0.5f);
    if (px < 4) px = 4;
    Size *z = get_size(px);
    if (!z) return 0;
    float w = 0;
    for (; *s; s++) {
        int c = (unsigned char)*s;
        if (c < FIRST || c >= FIRST + NCH) c = '?';
        w += z->ch[c - FIRST].xadvance;
    }
    return w * SQUEEZE / pc_text_scale();
}

void font_draw(float x, float y, float size, u32 color, const char *s)
{
    if (!g_ok || !s) return;
    float k = pc_text_scale();
    int px = (int)(glyph_px(size) + 0.5f);
    if (px < 4) px = 4;
    Size *z = get_size(px);
    if (!z) return;
    /* the baseline sits where the Vita puts it: 85% of the size down */
    float base = y + size * 0.85f;
    float cx = x;
    for (; *s; s++) {
        int c = (unsigned char)*s;
        if (c < FIRST || c >= FIRST + NCH) c = '?';
        const stbtt_bakedchar *b = &z->ch[c - FIRST];
        if (b->x1 > b->x0) {
            float gx0 = cx + b->xoff * SQUEEZE / k, gy0 = base + b->yoff / k;
            float gx1 = gx0 + (b->x1 - b->x0) * SQUEEZE / k, gy1 = gy0 + (b->y1 - b->y0) / k;
            float u0 = b->x0 / (float)AT_W, u1 = b->x1 / (float)AT_W;
            float v0 = (b->y0 + z->y0) / (float)AT_H, v1 = (b->y1 + z->y0) / (float)AT_H;
            pc_quad_tex(gx0, gy0, gx1, gy1, u0, v0, u1, v1, color);
        }
        cx += b->xadvance * SQUEEZE / k;
    }
}

/* letters drawn into an instrument texture (r3d.c cv_text on the PC), blended into its pixels.
 * x, y: top left in the texture's pixels; h: the height of a capital letter; boxw: the room the
 * Vita's square letters take, which the line is squeezed into if it is wider (centre: centred in it). */
int font_canvas_text(R3DTex *t, float x, float y, float h, float boxw, int centre, px16 c, const char *s)
{
    if (!g_ok || !s || h < 6) return 0;
    /* DejaVu's capitals are about 0.73 of its size */
    int px = (int)(h / 0.73f + 0.5f);
    Size *z = get_size(px);
    if (!z) return 0;
    float w = 0;
    for (const char *p = s; *p; p++) {
        int ch = (unsigned char)*p;
        if (ch < FIRST || ch >= FIRST + NCH) ch = '?';
        w += z->ch[ch - FIRST].xadvance;
    }
    float sq = w > boxw && w > 0 ? boxw / w : 1.0f;
    float cx = x + (centre ? (boxw - w * sq) * 0.5f : 0), base = y + h;
    int cr = PX16_R(c), cg = PX16_G(c), cb = PX16_B(c);
    for (; *s; s++) {
        int ch = (unsigned char)*s;
        if (ch < FIRST || ch >= FIRST + NCH) ch = '?';
        const stbtt_bakedchar *b = &z->ch[ch - FIRST];
        int gw = b->x1 - b->x0, gh = b->y1 - b->y0;
        if (gw > 0 && gh > 0) {
            float gx0 = cx + b->xoff * sq;
            int top = (int)floorf(base + b->yoff + 0.5f);
            int dx0 = (int)floorf(gx0), dx1 = (int)ceilf(gx0 + gw * sq);
            for (int j = 0; j < gh; j++) {
                int yy = top + j;
                if (yy < 0 || yy >= t->h) continue;
                const unsigned char *src = g_atlas + (size_t)(z->y0 + b->y0 + j) * AT_W + b->x0;
                px16 *row = t->pix + (size_t)yy * t->w;
                for (int xx = dx0; xx < dx1; xx++) {
                    if (xx < 0 || xx >= t->w) continue;
                    /* the glyph column this pixel's middle falls on, sampled between its two neighbours */
                    float u = (xx + 0.5f - gx0) / sq - 0.5f;
                    int u0 = (int)floorf(u);
                    float f = u - u0;
                    int a0 = u0 >= 0 && u0 < gw ? src[u0] : 0, a1 = u0 + 1 >= 0 && u0 + 1 < gw ? src[u0 + 1] : 0;
                    int a = (int)(a0 + (a1 - a0) * f);
                    if (a <= 0) continue;
                    px16 d = row[xx];
                    int r = PX16_R(d) + (cr - (int)PX16_R(d)) * a / 255;
                    int g = PX16_G(d) + (cg - (int)PX16_G(d)) * a / 255;
                    int bl = PX16_B(d) + (cb - (int)PX16_B(d)) * a / 255;
                    row[xx] = PX16(r, g, bl);
                }
            }
        }
        cx += b->xadvance * sq;
    }
    t->rev++;
    return 1;
}
