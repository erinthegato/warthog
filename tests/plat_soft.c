#define _POSIX_C_SOURCE 199309L
/* plat_soft.c - draws the game into memory on a normal computer, for automatic tests */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "platform.h"
#include "r3d.h"

static unsigned char fb[SCREEN_H][SCREEN_W][3];
long soft_tri_count;
long soft_bad;
int soft_draw = 1; /* the test turns drawing off between screenshots to run fast */
/* 1 = the speed test: the game draws everything, but this file skips its own slow 2D painting
   (on the Vita the graphics chip does that part) */
int soft_timing = 0;

static inline void blend(int x, int y, int r, int g, int b, int a)
{
    unsigned char *p = fb[y][x];
    p[0] = (unsigned char)((p[0] * (255 - a) + r * a) / 255);
    p[1] = (unsigned char)((p[1] * (255 - a) + g * a) / 255);
    p[2] = (unsigned char)((p[2] * (255 - a) + b * a) / 255);
}

static void raster(float x0, float y0, float x1, float y1, float x2, float y2, u32 c0, u32 c1, u32 c2, int smooth)
{
    soft_tri_count++;
    if (!soft_draw || soft_timing) return;
    if (!isfinite(x0) || !isfinite(y0) || !isfinite(x1) || !isfinite(y1) || !isfinite(x2) || !isfinite(y2)) {
        soft_bad++; if (getenv("FS2D_ABORT")) abort();
        return;
    }
    float minx = fminf(x0, fminf(x1, x2)), maxx = fmaxf(x0, fmaxf(x1, x2));
    float miny = fminf(y0, fminf(y1, y2)), maxy = fmaxf(y0, fmaxf(y1, y2));
    int ix0 = (int)floorf(fmaxf(minx, 0)), ix1 = (int)ceilf(fminf(maxx, SCREEN_W - 1));
    int iy0 = (int)floorf(fmaxf(miny, 0)), iy1 = (int)ceilf(fminf(maxy, SCREEN_H - 1));
    float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (fabsf(area) < 1e-6f) return;
    for (int y = iy0; y <= iy1; y++)
        for (int x = ix0; x <= ix1; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((x1 - px) * (y2 - py) - (x2 - px) * (y1 - py)) / area;
            float w1 = ((x2 - px) * (y0 - py) - (x0 - px) * (y2 - py)) / area;
            float w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            if (!smooth) { blend(x, y, COL_R(c0), COL_G(c0), COL_B(c0), COL_A(c0)); continue; }
            int r = (int)(COL_R(c0) * w0 + COL_R(c1) * w1 + COL_R(c2) * w2);
            int g = (int)(COL_G(c0) * w0 + COL_G(c1) * w1 + COL_G(c2) * w2);
            int b = (int)(COL_B(c0) * w0 + COL_B(c1) * w1 + COL_B(c2) * w2);
            int a = (int)(COL_A(c0) * w0 + COL_A(c1) * w1 + COL_A(c2) * w2);
            blend(x, y, r, g, b, a);
        }
}

void gfx_tri(float x0, float y0, float x1, float y1, float x2, float y2, u32 c)
{
    if (COL_A(c) == 0) return;
    raster(x0, y0, x1, y1, x2, y2, c, c, c, 0);
}

void gfx_tri3(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float x2, float y2, u32 c2)
{
    raster(x0, y0, x1, y1, x2, y2, c0, c1, c2, 1);
}

/* a tiny 5x7 font so the screenshots are readable */
#include "font5x7.h"

void gfx_text(float x, float y, float size, u32 color, const char *s)
{
    if (soft_timing) return;
    float px = size / 8.0f;
    float cx = x;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch >= 'a' && ch <= 'z' && 0) ch -= 32;
        const unsigned char *g = font5x7_glyph(ch);
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 7; row++)
                if (g[col] & (1 << row)) {
                    float rx = cx + col * px, ry = y + row * px;
                    gfx_tri(rx, ry, rx + px, ry, rx + px, ry + px, color);
                    gfx_tri(rx, ry, rx + px, ry + px, rx, ry + px, color);
                }
        cx += 6 * px;
    }
}

float gfx_text_width(float size, const char *s) { return (float)strlen(s) * 6 * size / 8.0f; }

void gfx_begin(u32 clear)
{
    if (!soft_draw || soft_timing) return;
    for (int y = 0; y < SCREEN_H; y++)
        for (int x = 0; x < SCREEN_W; x++) { fb[y][x][0] = COL_R(clear); fb[y][x][1] = COL_G(clear); fb[y][x][2] = COL_B(clear); }
}

void gfx_end(void) {}
double plat_seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

/* the 3D picture, stretched to the whole screen like on the Vita */
void gfx_image(const uint16_t *pix, int w, int h)
{
    if (!soft_draw) return;
    if (soft_timing) {
        /* the Vita copies the picture into a texture once per frame: do the same amount of work */
        static uint16_t copy[R3D_W * R3D_H];
        memcpy(copy, pix, sizeof(uint16_t) * (size_t)(w * h < R3D_W * R3D_H ? w * h : R3D_W * R3D_H));
        __asm__ volatile("" : : "r"(copy) : "memory");
        return;
    }
    for (int y = 0; y < SCREEN_H; y++)
        for (int x = 0; x < SCREEN_W; x++) {
            uint16_t p = pix[(y * h / SCREEN_H) * w + x * w / SCREEN_W];
            fb[y][x][0] = (unsigned char)PX16_R(p);
            fb[y][x][1] = (unsigned char)PX16_G(p);
            fb[y][x][2] = (unsigned char)PX16_B(p);
        }
}

/* drawing on several cores, like the Vita: normally the test draws everything on one core (the
   pictures come out the same either way). WARTHOG_THREADS=1 uses 2 helper threads like the Vita,
   to check that the cores never get in each other's way (build with -fsanitize=thread to be sure). */
#include <pthread.h>
#define SOFT_WORKERS 2
static int par_on = -1;
static pthread_mutex_t par_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t par_go = PTHREAD_COND_INITIALIZER, par_end = PTHREAD_COND_INITIALIZER;
static void (*par_fn)(int, void *);
static void *par_user;
static int par_count, par_next, par_gen, par_left;

static void par_run(void)
{
    for (;;) {
        int i = __atomic_fetch_add(&par_next, 1, __ATOMIC_ACQ_REL);
        if (i >= par_count) break;
        par_fn(i, par_user);
    }
}

static void *par_thread(void *arg)
{
    (void)arg;
    int seen = 0;
    for (;;) {
        pthread_mutex_lock(&par_mx);
        while (par_gen == seen) pthread_cond_wait(&par_go, &par_mx);
        seen = par_gen;
        pthread_mutex_unlock(&par_mx);
        par_run();
        pthread_mutex_lock(&par_mx);
        if (--par_left == 0) pthread_cond_signal(&par_end);
        pthread_mutex_unlock(&par_mx);
    }
    return NULL;
}

static int par_enabled(void)
{
    if (par_on < 0) {
        par_on = getenv("WARTHOG_THREADS") != NULL;
        for (int i = 0; par_on && i < SOFT_WORKERS; i++) {
            pthread_t t;
            if (pthread_create(&t, NULL, par_thread, NULL) != 0) par_on = 0;
            else pthread_detach(t);
        }
    }
    return par_on;
}

static int par_pending;
void plat_parallel_start(int count, void (*fn)(int index, void *user), void *user)
{
    if (!par_enabled()) {
        for (int i = 0; i < count; i++) fn(i, user);
        return;
    }
    pthread_mutex_lock(&par_mx);
    par_fn = fn; par_user = user; par_count = count;
    __atomic_store_n(&par_next, 0, __ATOMIC_RELEASE);
    par_left = SOFT_WORKERS;
    par_gen++;
    par_pending = 1;
    pthread_cond_broadcast(&par_go);
    pthread_mutex_unlock(&par_mx);
}

void plat_parallel_wait(void)
{
    if (!par_pending) return;
    par_run();
    pthread_mutex_lock(&par_mx);
    while (par_left > 0) pthread_cond_wait(&par_end, &par_mx);
    pthread_mutex_unlock(&par_mx);
    par_pending = 0;
}

void plat_parallel(int count, void (*fn)(int index, void *user), void *user)
{
    plat_parallel_start(count, fn, user);
    plat_parallel_wait();
}
void plat_thread(void (*fn)(void *), void *user) { fn(user); }
int plat_cores(void) { return par_enabled() ? 1 + SOFT_WORKERS : 1; }
int plat_want_picture(void) { return soft_draw; }

/* FS2D_DATA_DIR lets two robots run at once without sharing save files */
const char *plat_data_dir(void) { const char *d = getenv("FS2D_DATA_DIR"); return d ? d : "/tmp/fs2d_test/"; }
void plat_make_data_dir(void) { char c[300]; snprintf(c, sizeof c, "mkdir -p %s", plat_data_dir()); if (system(c)) {} }
#ifndef ASSET_DIR
#define ASSET_DIR "./"
#endif
const char *plat_asset_dir(void) { return ASSET_DIR; }
/* the test calls audio_mix itself on the same thread, so no locking is needed */
/* the test machine: the heap as glibc counts it, system memory unknown */
#include <malloc.h>
void plat_memory(PlatMem *m)
{
    m->free_user = m->free_cdram = m->free_phycont = -1;
    m->heap_used = m->heap_size = -1;
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
    struct mallinfo2 mi = mallinfo2();
    m->heap_used = (long long)mi.uordblks; m->heap_size = (long long)mi.arena;
#endif
    static long long peak;
    if (m->heap_used > peak) peak = m->heap_used;
    m->heap_peak = peak;
}
void plat_render_options(void) {}

int plat_crash_dumps(char *newest, int n)
{
    const char *f = getenv("WARTHOG_FAKE_DUMPS");   /* the test pretends the Vita wrote some */
    if (newest && n > 0) snprintf(newest, n, "%s", f ? "psp2core-test-eboot.bin.psp2dmp" : "");
    return f ? atoi(f) : 0;
}
void plat_audio_lock(void) {}
void plat_audio_unlock(void) {}

void soft_save_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
    fwrite(fb, 1, sizeof fb, f);
    fclose(f);
}
