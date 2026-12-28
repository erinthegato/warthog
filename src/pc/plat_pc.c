/* plat_pc.c - runs the game on a Windows (or Linux) PC with SDL2 and OpenGL 3.3.
 *
 * The game itself is the same code as on the Vita. This file gives it:
 *  - a window of any size (1920x1080 full screen by default on a 1080p monitor); the game's 960x544
 *    screen is stretched over it, with black bars only if the shape is quite different
 *  - the 3D picture drawn by the graphics card at the window's full resolution (r3d_gl.c)
 *  - 2D shapes and smooth text drawn by the graphics card, sharp at any size (font.c)
 *  - keyboard, mouse (left button = touching the Vita's screen, right button held = looking around),
 *    gamepads as a Vita pad, and flight sticks such as the X52 (hotas.c)
 *  - sound through SDL
 * Keys: F11 or Alt+Enter full screen, F12 screenshot (saved next to the save game). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include "gl.h"
#include "pc.h"
#include "pc_internal.h"
#include "game.h"
#include "audio.h"
#include "r3d.h"
#include "r3d_gpu.h"
#include "font5x7.h"

#ifdef _WIN32
/* laptops with a graphics card as well as built-in graphics: ask for the graphics card */
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
#endif

int pc_win_w = 1920, pc_win_h = 1080;
float pc_view_x, pc_view_y, pc_view_w = 1920, pc_view_h = 1080;
static SDL_Window *g_win;
static SDL_GLContext g_ctx;
static int g_font_ok;
static int g_drawing;
static float g_mouse_k = 1;   /* window pixels per mouse unit (high-DPI screens differ) */

int r3dgl_picture_rows(void);
int pc_demo_run(const char *dir);   /* demo.c */
void pc_save_screenshot(const char *path);

/* ---------------------------------------------------------------- where the game's screen sits */
static void update_view(void)
{
    int w = 0, h = 0;
    SDL_GL_GetDrawableSize(g_win, &w, &h);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    pc_win_w = w;
    pc_win_h = h;
    int ww = 0, wh = 0;
    SDL_GetWindowSize(g_win, &ww, &wh);
    g_mouse_k = ww > 0 ? (float)w / ww : 1;
    float game = (float)SCREEN_W / SCREEN_H, win = (float)w / h;
    /* within 3% of the Vita's shape (16:9 is within 1%) it simply fills the window */
    if (fabsf(win / game - 1) < 0.03f) {
        pc_view_x = pc_view_y = 0; pc_view_w = (float)w; pc_view_h = (float)h;
    } else if (win > game) {
        pc_view_h = (float)h; pc_view_w = h * game;
        pc_view_x = (w - pc_view_w) * 0.5f; pc_view_y = 0;
    } else {
        pc_view_w = (float)w; pc_view_h = w / game;
        pc_view_x = 0; pc_view_y = (h - pc_view_h) * 0.5f;
    }
}

float pc_text_scale(void) { return pc_view_h / SCREEN_H; }

/* the HUD and menu size: the game lays out on a bigger screen when they should be smaller */
int g_screen_w = 960, g_screen_h = 544;
void pc_apply_hud(void)
{
    int pct = PC.hud_pct < 60 ? 60 : PC.hud_pct > 110 ? 110 : PC.hud_pct;
    PC.hud_pct = pct;
    g_screen_w = (960 * 100 + pct / 2) / pct;
    g_screen_h = (544 * 100 + pct / 2) / pct;
}

/* ---------------------------------------------------------------- the 2D batch */
typedef struct { float x, y, u, v; uint8_t r, g, b, a; } V2;
#define MAX_V2 (3 * 65536)
static V2 g_v2[MAX_V2];
static int g_nv2;
static GLuint p2d, vao2d, vbo2d, atlas_tex, img_tex;
static GLint u2_xf, u2_mode;
static int g_mode2d;            /* 0 shapes and letters (atlas), 1 a picture (img_tex) */
static float WHITE_U, WHITE_V;  /* a solid white spot in the atlas, for flat shapes */
static int img_w, img_h;

static const char *VSH2 =
    "#version 330 core\n"
    "in vec2 aPos; in vec2 aUv; in vec4 aCol;\n"
    "uniform vec4 xf;\n"
    "out vec2 vUv; out vec4 vCol;\n"
    "void main() { gl_Position = vec4(aPos * xf.xy + xf.zw, 0.0, 1.0); vUv = aUv; vCol = aCol; }\n";
static const char *FSH2 =
    "#version 330 core\n"
    "in vec2 vUv; in vec4 vCol;\n"
    "uniform sampler2D tex; uniform int mode;\n"
    "out vec4 frag;\n"
    "void main() {\n"
    "  vec4 t = texture(tex, vUv);\n"
    "  if (mode == 0) frag = vec4(vCol.rgb, vCol.a * t.r);\n"
    "  else frag = vec4(t.rgb * vCol.rgb, vCol.a);\n"
    "}\n";

static int init_2d(void)
{
    static const char *const attr[3] = {"aPos", "aUv", "aCol"};
    p2d = pc_gl_program(VSH2, FSH2, attr, 3);
    if (!p2d) return 0;
    u2_xf = glGetUniformLocation(p2d, "xf");
    u2_mode = glGetUniformLocation(p2d, "mode");
    glGenVertexArrays(1, &vao2d);
    glGenBuffers(1, &vbo2d);
    glBindVertexArray(vao2d);
    glBindBuffer(GL_ARRAY_BUFFER, vbo2d);
    glBufferData(GL_ARRAY_BUFFER, sizeof g_v2, NULL, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(V2), (void *)offsetof(V2, x));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(V2), (void *)offsetof(V2, u));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(V2), (void *)offsetof(V2, r));
    glBindVertexArray(0);
    glGenTextures(1, &atlas_tex);
    glGenTextures(1, &img_tex);
    int aw, ah;
    font_atlas(&aw, &ah);
    WHITE_U = 1.5f / aw;
    WHITE_V = 1.5f / ah;
    font_atlas_dirty = 1;
    return 1;
}

static void upload_atlas(void)
{
    int w, h;
    const unsigned char *a = font_atlas(&w, &h);
    glBindTexture(GL_TEXTURE_2D, atlas_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, a);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    font_atlas_dirty = 0;
}

void pc_batch_flush(void)
{
    if (g_nv2 == 0) return;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, pc_win_w, pc_win_h);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(p2d);
    /* game pixels -> the window's -1..1 */
    float sx = pc_view_w / SCREEN_W * 2.0f / pc_win_w, sy = -pc_view_h / SCREEN_H * 2.0f / pc_win_h;
    float ox = pc_view_x * 2.0f / pc_win_w - 1.0f, oy = 1.0f - pc_view_y * 2.0f / pc_win_h;
    glUniform4f(u2_xf, sx, sy, ox, oy);
    glUniform1i(u2_mode, g_mode2d);
    glActiveTexture(GL_TEXTURE0);
    if (g_mode2d == 0) {
        if (font_atlas_dirty) upload_atlas();
        glBindTexture(GL_TEXTURE_2D, atlas_tex);
    } else glBindTexture(GL_TEXTURE_2D, img_tex);
    glBindVertexArray(vao2d);
    glBindBuffer(GL_ARRAY_BUFFER, vbo2d);
    glBufferData(GL_ARRAY_BUFFER, sizeof g_v2, NULL, GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr_t)(sizeof(V2) * g_nv2), g_v2);
    glDrawArrays(GL_TRIANGLES, 0, g_nv2);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    g_nv2 = 0;
}

static inline void set_mode(int m)
{
    if (g_mode2d != m) { pc_batch_flush(); g_mode2d = m; }
    if (g_nv2 + 6 > MAX_V2) pc_batch_flush();
}

static inline void put(float x, float y, float u, float v, u32 c)
{
    V2 *p = &g_v2[g_nv2++];
    p->x = x; p->y = y; p->u = u; p->v = v;
    p->r = (uint8_t)COL_R(c); p->g = (uint8_t)COL_G(c); p->b = (uint8_t)COL_B(c); p->a = (uint8_t)COL_A(c);
}

void gfx_tri(float x0, float y0, float x1, float y1, float x2, float y2, u32 c)
{
    if (COL_A(c) == 0) return;
    set_mode(0);
    put(x0, y0, WHITE_U, WHITE_V, c);
    put(x1, y1, WHITE_U, WHITE_V, c);
    put(x2, y2, WHITE_U, WHITE_V, c);
}

void gfx_tri3(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float x2, float y2, u32 c2)
{
    set_mode(0);
    put(x0, y0, WHITE_U, WHITE_V, c0);
    put(x1, y1, WHITE_U, WHITE_V, c1);
    put(x2, y2, WHITE_U, WHITE_V, c2);
}

void pc_quad_tex(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, u32 c)
{
    set_mode(0);
    put(x0, y0, u0, v0, c); put(x1, y0, u1, v0, c); put(x1, y1, u1, v1, c);
    put(x0, y0, u0, v0, c); put(x1, y1, u1, v1, c); put(x0, y1, u0, v1, c);
}

/* the small built-in letters, if the font file is missing */
static void text_5x7(float x, float y, float size, u32 color, const char *s)
{
    float px = size / 8.0f, cx = x;
    for (; *s; s++) {
        const unsigned char *g = font5x7_glyph((unsigned char)*s);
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

void gfx_text(float x, float y, float size, u32 color, const char *s)
{
    if (!s || !*s || size < 2) return;
    if (g_font_ok) font_draw(x, y, size, color, s);
    else text_5x7(x, y, size, color, s);
}

float gfx_text_width(float size, const char *s)
{
    if (!s || !*s) return 0;
    if (g_font_ok) return font_width(size, s);
    return (float)strlen(s) * 6 * size / 8.0f;
}

void gfx_begin(u32 clear_color)
{
    if (g_drawing) return;
    g_drawing = 1;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, pc_win_w, pc_win_h);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (clear_color & 0xFFFFFFu) {
        glEnable(GL_SCISSOR_TEST);
        glScissor((int)pc_view_x, pc_win_h - (int)(pc_view_y + pc_view_h), (int)pc_view_w, (int)pc_view_h);
        glClearColor(COL_R(clear_color) / 255.0f, COL_G(clear_color) / 255.0f, COL_B(clear_color) / 255.0f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
    }
}

/* a picture the CPU drew (the map, or the 3D when the graphics card is not used) */
void gfx_image(const uint16_t *pix, int w, int h)
{
    gfx_begin(RGB(0, 0, 0));
    if (r3d_gpu && pix == r3d_pixels() && r3dg_has_picture()) {
        pc_batch_flush();
        r3dg_show((float)SCREEN_W / w, (float)SCREEN_H / h);
        return;
    }
    pc_batch_flush();
    static unsigned char *rgb;
    static int cap;
    if (w * h * 3 > cap) {
        free(rgb);
        cap = w * h * 3;
        rgb = malloc((size_t)cap);
        if (!rgb) { cap = 0; return; }
    }
    for (int i = 0; i < w * h; i++) {
        rgb[i * 3] = (unsigned char)PX16_R(pix[i]);
        rgb[i * 3 + 1] = (unsigned char)PX16_G(pix[i]);
        rgb[i * 3 + 2] = (unsigned char)PX16_B(pix[i]);
    }
    glBindTexture(GL_TEXTURE_2D, img_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (w != img_w || h != img_h) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb);
        img_w = w; img_h = h;
    } else glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb);
    int filt = PC.retro ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    set_mode(1);
    u32 c = RGB(255, 255, 255);
    put(0, 0, 0, 0, c); put(SCREEN_W, 0, 1, 0, c); put(SCREEN_W, SCREEN_H, 1, 1, c);
    put(0, 0, 0, 0, c); put(SCREEN_W, SCREEN_H, 1, 1, c); put(0, SCREEN_H, 0, 1, c);
    set_mode(0);
}

static const char *g_shot_path;

void gfx_end(void)
{
    if (!g_drawing) gfx_begin(RGB(0, 0, 0));
    pc_menu_draw();   /* the PC settings, over everything */
    pc_batch_flush();
    if (g_shot_path) { pc_save_screenshot(g_shot_path); g_shot_path = NULL; }
    SDL_GL_SwapWindow(g_win);
    g_drawing = 0;
}

/* saves the window as it is now, before it is shown (a .bmp file) */
void pc_save_screenshot(const char *path)
{
    int w = pc_win_w, h = pc_win_h;
    unsigned char *px = malloc((size_t)w * h * 3);
    if (!px) return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px);
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 24, SDL_PIXELFORMAT_RGB24);
    if (s) {
        for (int y = 0; y < h; y++) memcpy((unsigned char *)s->pixels + (size_t)y * s->pitch, px + (size_t)(h - 1 - y) * w * 3, (size_t)w * 3);
        if (SDL_SaveBMP(s, path) == 0) printf("screenshot: %s\n", path);
        SDL_FreeSurface(s);
    }
    free(px);
}

void pc_shot_next_frame(const char *path) { g_shot_path = path; }

/* ---------------------------------------------------------------- several cores */
static SDL_mutex *par_mx;
static SDL_cond *par_go, *par_done;
static void (*par_fn)(int, void *);
static void *par_user;
static int par_count, par_next, par_finished, par_gen, par_workers;

static void par_work(void)   /* called with par_mx locked, returns with it locked */
{
    while (par_next < par_count) {
        int i = par_next++;
        void (*fn)(int, void *) = par_fn;
        void *user = par_user;
        SDL_UnlockMutex(par_mx);
        fn(i, user);
        SDL_LockMutex(par_mx);
        if (++par_finished == par_count) SDL_CondBroadcast(par_done);
    }
}

static int par_thread(void *arg)
{
    (void)arg;
    int seen = 0;
    SDL_LockMutex(par_mx);
    for (;;) {
        while (par_gen == seen) SDL_CondWait(par_go, par_mx);
        seen = par_gen;
        par_work();
    }
    return 0;
}

static void par_init(void)
{
    int n = SDL_GetCPUCount() - 1;
    /* the renderer keeps at most 4 lanes of work (r3d.c), so 3 helpers and this core */
    if (n > 3) n = 3;
    if (n < 0) n = 0;
    par_mx = SDL_CreateMutex();
    par_go = SDL_CreateCond();
    par_done = SDL_CreateCond();
    if (!par_mx || !par_go || !par_done) return;
    for (int i = 0; i < n; i++)
        if (SDL_CreateThread(par_thread, "wh_par", NULL)) par_workers++;
}

void plat_parallel_start(int count, void (*fn)(int index, void *user), void *user)
{
    if (!par_mx || par_workers == 0) {
        for (int i = 0; i < count; i++) fn(i, user);
        par_count = par_next = par_finished = 0;
        return;
    }
    SDL_LockMutex(par_mx);
    par_fn = fn; par_user = user; par_count = count; par_next = 0; par_finished = 0;
    par_gen++;
    SDL_CondBroadcast(par_go);
    SDL_UnlockMutex(par_mx);
}

void plat_parallel_wait(void)
{
    if (!par_mx || par_workers == 0) return;
    SDL_LockMutex(par_mx);
    par_work();
    while (par_finished < par_count) SDL_CondWait(par_done, par_mx);
    SDL_UnlockMutex(par_mx);
}

void plat_parallel(int count, void (*fn)(int index, void *user), void *user)
{
    plat_parallel_start(count, fn, user);
    plat_parallel_wait();
}

int plat_cores(void) { return 1 + par_workers; }

/* slow loading (the sounds) on a thread of its own, so the title keeps drawing */
typedef struct { void (*fn)(void *); void *user; } ThreadArg;
static int thread_entry(void *p)
{
    ThreadArg a = *(ThreadArg *)p;
    free(p);
    a.fn(a.user);
    return 0;
}

void plat_thread(void (*fn)(void *), void *user)
{
    ThreadArg *a = malloc(sizeof *a);
    SDL_Thread *t = NULL;
    if (a) { a->fn = fn; a->user = user; t = SDL_CreateThread(thread_entry, "wh_loader", a); }
    if (t) SDL_DetachThread(t);
    else { free(a); fn(user); }   /* no thread: just do it now */
}
int plat_want_picture(void) { return 1; }
double plat_seconds(void) { return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency(); }

/* ---------------------------------------------------------------- files */
static char g_data[1024], g_assets[1024];

const char *plat_data_dir(void)
{
    if (!g_data[0]) {
        char *p = SDL_GetPrefPath("erinthegato", "Warthog");
        snprintf(g_data, sizeof g_data, "%s", p ? p : "./");
        SDL_free(p);
    }
    return g_data;
}

void plat_make_data_dir(void) { (void)plat_data_dir(); }   /* SDL_GetPrefPath makes it */

const char *plat_asset_dir(void)
{
    if (!g_assets[0]) {
#ifdef ASSET_DIR
        snprintf(g_assets, sizeof g_assets, "%s", ASSET_DIR);
#else
        char *p = SDL_GetBasePath();
        snprintf(g_assets, sizeof g_assets, "%s", p ? p : "./");
        SDL_free(p);
#endif
    }
    return g_assets;
}

void plat_memory(PlatMem *m) { m->free_user = m->free_cdram = m->free_phycont = m->heap_used = m->heap_peak = m->heap_size = -1; }
int plat_crash_dumps(char *newest, int n) { if (newest && n > 0) newest[0] = 0; return 0; }

/* the PC draws at the screen's full size: no pixel snapping, no wobble, no dither, unless the retro look is on */
void plat_render_options(void)
{
    r3d_opt.gpu = 1;
    if (!PC.retro) {
        r3d_opt.snap = 0;
        r3d_opt.affine = 0;
        r3d_opt.dither = 0;
        int rows = r3dgl_picture_rows();
        r3d_opt.fine = (rows + R3D_H - 1) / R3D_H;
    } else r3d_opt.fine = 1;
}

/* ---------------------------------------------------------------- sound */
static SDL_mutex *audio_mx;
static SDL_AudioDeviceID audio_dev;
void plat_audio_lock(void) { if (audio_mx) SDL_LockMutex(audio_mx); }
void plat_audio_unlock(void) { if (audio_mx) SDL_UnlockMutex(audio_mx); }

static void audio_cb(void *user, Uint8 *stream, int len)
{
    (void)user;
    audio_mix((int16_t *)stream, len / 4);
}

static void audio_start(void)
{
    SDL_AudioSpec want, got;
    SDL_zero(want);
    want.freq = AUDIO_RATE;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = audio_cb;
    audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);
    if (audio_dev) SDL_PauseAudioDevice(audio_dev, 0);
    else fprintf(stderr, "no sound: %s\n", SDL_GetError());
}

/* ---------------------------------------------------------------- controls */
static SDL_GameController *g_pad;
static int g_mouse_look;
static float g_look_dx, g_look_dy;
static float g_wheel;   /* mouse wheel clicks since the last frame */
static float g_kb_x, g_kb_y, g_kb_yaw;

static void open_pad(void)
{
    if (g_pad) return;
    for (int i = 0; i < SDL_NumJoysticks(); i++)
        if (SDL_IsGameController(i)) { g_pad = SDL_GameControllerOpen(i); if (g_pad) return; }
}

static float pad_axis(SDL_GameControllerAxis a)
{
    float f = SDL_GameControllerGetAxis(g_pad, a) / 32767.0f;
    if (fabsf(f) < 0.15f) return 0;
    f = (f > 0 ? f - 0.15f : f + 0.15f) / 0.85f;
    return f > 1 ? 1 : f < -1 ? -1 : f;
}

/* moves a keyboard value towards where the keys say, so taps give small movements */
static float ramp(float v, float target, float dt)
{
    float rate = target == 0 ? 6.0f : (target * v < 0 ? 8.0f : 3.0f);
    float d = target - v, m = rate * dt;
    if (d > m) d = m;
    if (d < -m) d = -m;
    return v + d;
}

static void read_input(Input *in, float dt, unsigned *prev_btn, unsigned *prev_ext, int *was_touch)
{
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    SDL_Keymod mod = SDL_GetModState();
    int flying = G.mode == M_FLY;
    float pad_yaw = 0;
    unsigned b = 0, ext = 0;
    /* keys every screen uses */
    if (k[SDL_SCANCODE_ESCAPE]) b |= BTN_START;
    if (k[SDL_SCANCODE_BACKSPACE]) b |= BTN_CIRCLE;
    if (flying) {
        float sx = 0, sy = 0, yaw = 0;
        if (k[SDL_SCANCODE_LEFT] || k[SDL_SCANCODE_KP_4]) sx -= 1;
        if (k[SDL_SCANCODE_RIGHT] || k[SDL_SCANCODE_KP_6]) sx += 1;
        if (k[SDL_SCANCODE_UP] || k[SDL_SCANCODE_KP_8]) sy -= 1;
        if (k[SDL_SCANCODE_DOWN] || k[SDL_SCANCODE_KP_2]) sy += 1;
        if (k[SDL_SCANCODE_Z]) yaw -= 1;
        if (k[SDL_SCANCODE_X]) yaw += 1;
        g_kb_x = ramp(g_kb_x, sx, dt);
        g_kb_y = ramp(g_kb_y, sy, dt);
        g_kb_yaw = ramp(g_kb_yaw, yaw, dt);
        in->lx = g_kb_x;
        in->ly = g_kb_y;
        if (yaw != 0 || fabsf(g_kb_yaw) > 0.01f) { in->ext_axes |= EXT_AX_RUDDER; in->ext_yaw = g_kb_yaw; }
        if (k[SDL_SCANCODE_W] || (mod & KMOD_SHIFT)) ext |= EXT_THR_UP;
        if (k[SDL_SCANCODE_S] || ((mod & KMOD_CTRL) && !k[SDL_SCANCODE_E])) ext |= EXT_THR_DOWN;
        if (k[SDL_SCANCODE_SPACE]) ext |= EXT_GUN;
        if (k[SDL_SCANCODE_RETURN]) ext |= EXT_RELEASE;
        if (k[SDL_SCANCODE_TAB]) ext |= EXT_WPN_NEXT;
        if (k[SDL_SCANCODE_T]) ext |= EXT_LOCK;
        if (k[SDL_SCANCODE_M]) ext |= EXT_ARM;
        if (k[SDL_SCANCODE_G]) ext |= EXT_GEAR;
        if (k[SDL_SCANCODE_F]) ext |= EXT_FLAPS_DOWN;
        if (k[SDL_SCANCODE_V]) ext |= EXT_FLAPS_UP;
        if (k[SDL_SCANCODE_B]) ext |= EXT_SPDBRK;
        if (k[SDL_SCANCODE_J]) ext |= EXT_AP;
        if (k[SDL_SCANCODE_C]) ext |= EXT_CANOPY;
        if (k[SDL_SCANCODE_P]) ext |= EXT_PARK;
        if (k[SDL_SCANCODE_F1]) ext |= EXT_CAM;
        if (k[SDL_SCANCODE_R]) ext |= EXT_RADIO;
        if (k[SDL_SCANCODE_N]) ext |= EXT_NVG;
        if (k[SDL_SCANCODE_E] && (mod & KMOD_CTRL)) ext |= EXT_EJECT;
        if (k[SDL_SCANCODE_F2]) ext |= EXT_MAP;
        if (k[SDL_SCANCODE_F3]) ext |= EXT_TIME;
        if (k[SDL_SCANCODE_HOME] || k[SDL_SCANCODE_KP_5]) ext |= EXT_LOOK_CENTER;
        if (k[SDL_SCANCODE_K]) ext |= EXT_WING;
        if (k[SDL_SCANCODE_Y]) ext |= EXT_WALK;
    } else {
        g_kb_x = g_kb_y = g_kb_yaw = 0;
        /* menus, walking and driving: like the Vita's buttons */
        if (k[SDL_SCANCODE_W]) in->ly = -1;
        if (k[SDL_SCANCODE_S]) in->ly = 1;
        if (k[SDL_SCANCODE_A]) in->lx = -1;
        if (k[SDL_SCANCODE_D]) in->lx = 1;
        if (k[SDL_SCANCODE_UP]) b |= BTN_UP;
        if (k[SDL_SCANCODE_DOWN]) b |= BTN_DOWN;
        if (k[SDL_SCANCODE_LEFT]) b |= BTN_LEFT;
        if (k[SDL_SCANCODE_RIGHT]) b |= BTN_RIGHT;
        if (k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_SPACE] || k[SDL_SCANCODE_E] || k[SDL_SCANCODE_KP_ENTER]) b |= BTN_CROSS;
        if (k[SDL_SCANCODE_F]) b |= BTN_SQUARE;
        if (k[SDL_SCANCODE_T] || k[SDL_SCANCODE_Q]) b |= BTN_TRIANGLE;
        if (k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_RSHIFT]) b |= BTN_R;
        if (k[SDL_SCANCODE_LCTRL] || k[SDL_SCANCODE_RCTRL]) b |= BTN_L;
        if (k[SDL_SCANCODE_TAB]) b |= BTN_SELECT;
    }
    /* a gamepad is a Vita pad */
    if (g_pad) {
        static const struct { SDL_GameControllerButton sb; unsigned vb; } M[] = {
            {SDL_CONTROLLER_BUTTON_DPAD_UP, BTN_UP}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN, BTN_DOWN},
            {SDL_CONTROLLER_BUTTON_DPAD_LEFT, BTN_LEFT}, {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, BTN_RIGHT},
            {SDL_CONTROLLER_BUTTON_A, BTN_CROSS}, {SDL_CONTROLLER_BUTTON_B, BTN_CIRCLE},
            {SDL_CONTROLLER_BUTTON_X, BTN_SQUARE}, {SDL_CONTROLLER_BUTTON_Y, BTN_TRIANGLE},
            {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, BTN_L}, {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, BTN_R},
            {SDL_CONTROLLER_BUTTON_START, BTN_START}, {SDL_CONTROLLER_BUTTON_BACK, BTN_SELECT}};
        for (unsigned i = 0; i < sizeof M / sizeof M[0]; i++)
            if (SDL_GameControllerGetButton(g_pad, M[i].sb)) b |= M[i].vb;
        float lt = pad_axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT), rt = pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
        if (flying) {
            /* flying: the triggers are a smooth rudder (the bumpers stay L and R: arm, one wheel's brake) */
            pad_yaw = rt - lt;
            if (SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_RIGHTSTICK)) ext |= EXT_LOOK_CENTER;
            if (SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_LEFTSTICK)) ext |= EXT_CAM;
        } else {
            if (lt > 0.4f) b |= BTN_L;
            if (rt > 0.4f) b |= BTN_R;
        }
        float lx = pad_axis(SDL_CONTROLLER_AXIS_LEFTX), ly = pad_axis(SDL_CONTROLLER_AXIS_LEFTY);
        float rx = pad_axis(SDL_CONTROLLER_AXIS_RIGHTX), ry = pad_axis(SDL_CONTROLLER_AXIS_RIGHTY);
        if (fabsf(lx) > fabsf(in->lx)) in->lx = lx;
        if (fabsf(ly) > fabsf(in->ly)) in->ly = ly;
        in->rx = rx;
        in->ry = ry;
    }
    in->held = b;
    in->pressed = b & ~*prev_btn;
    *prev_btn = b;
    in->ext_held = ext;
    in->ext_pressed = ext & ~*prev_ext;
    *prev_ext = ext;
    /* the flight stick adds its own axes, buttons and hat */
    hotas_read(in);
    if (fabsf(pad_yaw) > 0.02f) { in->ext_axes |= EXT_AX_RUDDER; in->ext_yaw = pad_yaw; }
    /* right mouse button held: look around */
    if (g_mouse_look) {
        float lx = g_look_dx / (dt > 0 ? dt : 0.016f) * 0.004f, ly = g_look_dy / (dt > 0 ? dt : 0.016f) * 0.004f;
        lx = lx > 1 ? 1 : lx < -1 ? -1 : lx;
        ly = ly > 1 ? 1 : ly < -1 ? -1 : ly;
        if (fabsf(lx) > fabsf(in->rx)) in->rx = lx;
        if (fabsf(ly) > fabsf(in->ry)) in->ry = ly;
    }
    g_look_dx = g_look_dy = 0;
    /* the mouse wheel zooms the cockpit view, like a pinch on the Vita's rear touchpad */
    if (g_wheel != 0) in->pinch = powf(1.12f, g_wheel);
    g_wheel = 0;
    /* left mouse button: a finger on the screen */
    int mx, my;
    Uint32 mb = SDL_GetMouseState(&mx, &my);
    if (mb & SDL_BUTTON(SDL_BUTTON_LEFT)) {
        float px = mx * g_mouse_k, py = my * g_mouse_k;
        in->touching = 1;
        in->tx = (px - pc_view_x) * SCREEN_W / pc_view_w;
        in->ty = (py - pc_view_y) * SCREEN_H / pc_view_h;
        in->tapped = !*was_touch;
    }
    *was_touch = in->touching;
}

static void set_fullscreen(int on)
{
    SDL_SetWindowFullscreen(g_win, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    if (!on) { SDL_SetWindowSize(g_win, PC.win_w, PC.win_h); SDL_SetWindowPosition(g_win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED); }
    PC.fullscreen = on;
    pc_settings_save();
    update_view();
}

void pc_set_fullscreen(int on) { set_fullscreen(on); }

void pc_set_window_size(int w, int h)
{
    PC.win_w = w;
    PC.win_h = h;
    if (!PC.fullscreen) {
        SDL_SetWindowSize(g_win, w, h);
        SDL_SetWindowPosition(g_win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        update_view();
    }
}

/* model.c: draw the PC's finer A-10 for planes close by (not in the Vita look) */
int pc_plane_hi(void) { return PC.plane_hi && !PC.retro; }

void pc_set_vsync(int on)
{
    PC.vsync = on;
    if (SDL_GL_SetSwapInterval(on ? -1 : 0) != 0 && on) SDL_GL_SetSwapInterval(1);
}

float pc_fps = 60;

/* the modes where the game itself is stopped, so the PC settings can open over it */
static int game_is_still(void)
{
    return G.mode == M_TITLE || G.mode == M_PAUSE || G.mode == M_SETTINGS || G.mode == M_HELP || G.mode == M_MAP;
}

/* ---------------------------------------------------------------- start */
int main(int argc, char **argv)
{
    const char *shots = NULL;
    int force_w = 0, force_h = 0, windowed = 0, force_hud = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shots") && i + 1 < argc) shots = argv[++i];
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) { sscanf(argv[++i], "%dx%d", &force_w, &force_h); windowed = 1; }
        else if (!strcmp(argv[i], "--window")) windowed = 1;
        else if (!strcmp(argv[i], "--hud") && i + 1 < argc) force_hud = atoi(argv[++i]);
    }
#ifdef SDL_HINT_WINDOWS_DPI_AWARENESS
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#endif
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    pc_settings_load();
    if (force_w > 0 && force_h > 0) { PC.win_w = force_w; PC.win_h = force_h; }
    if (windowed) PC.fullscreen = 0;
    if (force_hud) PC.hud_pct = force_hud;
    pc_apply_hud();

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (PC.fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    g_win = SDL_CreateWindow("Warthog", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, PC.win_w, PC.win_h, flags);
    if (!g_win) { fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
    g_ctx = SDL_GL_CreateContext(g_win);
    if (!g_ctx || !pc_gl_load()) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Warthog",
                                 "Warthog needs a graphics card with OpenGL 3.3. Updating the graphics driver may help.", g_win);
        return 1;
    }
    SDL_GL_MakeCurrent(g_win, g_ctx);
    if (SDL_GL_SetSwapInterval(PC.vsync ? -1 : 0) != 0 && PC.vsync) SDL_GL_SetSwapInterval(1);
    update_view();

    g_font_ok = font_init();
    if (!init_2d() || !r3dgl_init()) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Warthog", "The graphics card could not set up its drawing.", g_win);
        return 1;
    }
    printf("graphics: %s\n", r3dgl_info());
    /* laptop graphics built into the processor: start with lighter smoothing (the settings can change it) */
    PC.integrated = r3dgl_integrated();
    if (PC.integrated && !pc_settings_existed()) PC.msaa = 2;
    if (PC.integrated) printf("laptop graphics: picture capped at 1920x1080 worth, %dx smoothing\n", PC.msaa);

    par_init();
    r3d_opt.threads = plat_cores();
    plat_make_data_dir();
    hotas_init();
    open_pad();
    audio_mx = SDL_CreateMutex();   /* before game_init: the sounds load on their own thread */
    r3d_canvas_scale = 4;          /* cockpit instruments drawn with 4x the pixels each way, smooth letters */
    game_init();   /* loads the game's settings too */
    G.set.gpu = 1;
    if (!shots) audio_start();
    if (shots) return pc_demo_run(shots);

    unsigned prev_btn = 0, prev_ext = 0;
    int was_touch = 0, running = 1, menu_after_pause = 0;
    double last = plat_seconds();
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: running = 0; break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || e.window.event == SDL_WINDOWEVENT_RESIZED) {
                    update_view();
                    if (!PC.fullscreen && !(SDL_GetWindowFlags(g_win) & SDL_WINDOW_MAXIMIZED)) {
                        SDL_GetWindowSize(g_win, &PC.win_w, &PC.win_h);
                    }
                }
                break;
            case SDL_KEYDOWN:
                if (e.key.repeat) break;
                if (e.key.keysym.sym == SDLK_F11 || (e.key.keysym.sym == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT)))
                    set_fullscreen(!PC.fullscreen);
                else if (e.key.keysym.sym == SDLK_F10) {
                    /* the PC settings; while flying or walking, pause first */
                    if (pc_menu_active()) pc_menu_input(&(Input){.pressed = BTN_START});
                    else if (game_is_still()) pc_menu_open(0);
                    else menu_after_pause = 2;
                }
                else if (e.key.keysym.sym == SDLK_F12) {
                    static char path[1200];
                    static int n;
                    snprintf(path, sizeof path, "%swarthog_%03d.bmp", plat_data_dir(), n++);
                    pc_shot_next_frame(path);
                }
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_RIGHT) g_mouse_look = 1;
                break;
            case SDL_MOUSEBUTTONUP:
                if (e.button.button == SDL_BUTTON_RIGHT) g_mouse_look = 0;
                break;
            case SDL_MOUSEWHEEL:
                g_wheel += (float)(e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y);
                break;
            case SDL_MOUSEMOTION:
                if (g_mouse_look) { g_look_dx += e.motion.xrel; g_look_dy += e.motion.yrel; }
                break;
            case SDL_CONTROLLERDEVICEADDED: open_pad(); break;
            case SDL_CONTROLLERDEVICEREMOVED:
                if (g_pad && !SDL_GameControllerGetAttached(g_pad)) { SDL_GameControllerClose(g_pad); g_pad = NULL; open_pad(); }
                break;
            default:
                hotas_event(&e);
                break;
            }
        }
        double now = plat_seconds();
        float dt = (float)(now - last);
        last = now;
        if (dt > 0.1f) dt = 0.1f;
        if (dt <= 0) dt = 1.0f / 60.0f;
        Input in;
        memset(&in, 0, sizeof in);
        read_input(&in, dt, &prev_btn, &prev_ext, &was_touch);
        if (menu_after_pause == 2) { in.pressed |= BTN_START; in.held |= BTN_START; menu_after_pause = 1; }
        else if (menu_after_pause == 1) { menu_after_pause = 0; if (game_is_still()) pc_menu_open(0); }
        if (pc_menu_active()) {
            /* the PC settings take the keys, mouse and pads; the game below only draws */
            pc_menu_input(&in);
            memset(&in, 0, sizeof in);
        }
        game_frame(&in, dt);
        pc_fps += (1.0f / dt - pc_fps) * 0.05f;
        /* without vsync, keep it under 300 frames a second */
        if (!PC.vsync) {
            double spent = plat_seconds() - now;
            if (spent < 1.0 / 300) SDL_Delay((Uint32)((1.0 / 300 - spent) * 1000));
        }
    }
    if (G.mode != M_TITLE) game_save();
    pc_settings_save();
    if (audio_dev) SDL_CloseAudioDevice(audio_dev);
    SDL_GL_DeleteContext(g_ctx);
    SDL_DestroyWindow(g_win);
    SDL_Quit();
    return 0;
}
