/* plat_vita.c - runs the game on a PS Vita using vita2d */
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/touch.h>
#include <psp2/io/stat.h>
#include <psp2/power.h>
#include <psp2/apputil.h>
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/io/dirent.h>
#include <malloc.h>
#include <stdio.h>
#include <psp2/gxm.h>
#include <vita2d.h>
#include <string.h>
#include <math.h>
#include "platform.h"
#include "game.h"
#include "audio.h"
#include "r3d.h"
#include "r3d_gpu.h"

/* vita-elf-create needs a little free room after the program code. If the code happens to end
 * just before the data starts, the build adds some padding here and tries again (see build.yml). */
#if defined(FS2D_PAD) && FS2D_PAD > 0
__attribute__((used)) static const unsigned char fs2d_pad[FS2D_PAD] = {1};
#endif

/* triangles are collected into one big batch and drawn together, which is much faster.
 * One block of vertex memory is taken per frame. Each flush draws only the part added since
 * the last flush, because the GPU reads the memory later and it must not be reused this frame. */
#define MAX_VERTS 200000
static vita2d_color_vertex *verts;
static int nverts, vstart;
static vita2d_pgf *font;

static void new_block(void)
{
    verts = (vita2d_color_vertex *)vita2d_pool_memalign(MAX_VERTS * sizeof(vita2d_color_vertex), sizeof(vita2d_color_vertex));
    nverts = vstart = 0;
}

static void flush(void)
{
    if (!verts || nverts <= vstart) return;
    vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, verts + vstart, nverts - vstart);
    vstart = nverts;
}

static inline int room3(void)
{
    if (verts && nverts + 3 <= MAX_VERTS) return 1;
    flush();
    new_block();
    return verts != NULL;
}

static inline void put(float x, float y, u32 c)
{
    vita2d_color_vertex *v = &verts[nverts++];
    v->x = x; v->y = y; v->z = 0.5f; v->color = c;
}

void gfx_tri(float x0, float y0, float x1, float y1, float x2, float y2, u32 c)
{
    if (COL_A(c) == 0) return;
    if (!room3()) return;
    put(x0, y0, c); put(x1, y1, c); put(x2, y2, c);
}

void gfx_tri3(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float x2, float y2, u32 c2)
{
    if (!room3()) return;
    put(x0, y0, c0); put(x1, y1, c1); put(x2, y2, c2);
}

void gfx_text(float x, float y, float size, u32 color, const char *s)
{
    if (!s || !*s || size < 2) return;
    flush();
    float sc = size / 20.0f;
    vita2d_pgf_draw_text(font, (int)x, (int)(y + size * 0.85f), color, sc, s);
}

float gfx_text_width(float size, const char *s)
{
    if (!s || !*s) return 0;
    return (float)vita2d_pgf_text_width(font, size / 20.0f, s);
}

static int drawing;

/* The 2D drawing of a frame is kept in vita2d's memory pool, which the next frame clears and
   reuses. The chip writes done2d_val here when it has finished a frame's 2D drawing, and the next
   frame waits for that before it reuses the pool. (vita2d's own end of frame instead waited for
   the screen's next refresh, which left the CPU idle and halved the frame rate whenever a frame
   took a little longer than 1/60 s. The screen still changes only on a refresh: the display
   queue waits for it.) */
static volatile unsigned int *done2d;
static unsigned done2d_val;

static void wait_2d(void)
{
    if (!done2d || !done2d_val) return;
    SceGxmNotification n;
    n.address = done2d;
    n.value = done2d_val;
    sceGxmNotificationWait(&n);
}

void gfx_begin(u32 clear_color)
{
    if (drawing) return;
    wait_2d();
    if (r3dg_has_picture()) {
        /* the graphics chip has just drawn the 3D picture: this scene must wait until it is done */
        vita2d_pool_reset();
        vita2d_start_drawing_advanced(NULL, SCE_GXM_SCENE_VERTEX_WAIT_FOR_DEPENDENCY);
    } else {
        vita2d_start_drawing();
    }
    vita2d_set_clear_color(clear_color);
    vita2d_clear_screen();
    new_block();
    drawing = 1;
}

/* the 3D picture goes into one of two textures (the GPU may still be reading the other one) */
static vita2d_texture *img_tex[2];
static int img_w, img_h, img_cur;

void gfx_image(const uint16_t *pix, int w, int h)
{
    gfx_begin(RGB(0, 0, 0));
    if (r3d_gpu && pix == r3d_pixels() && r3dg_has_picture()) {
        flush();
        r3dg_show((float)SCREEN_W / w, (float)SCREEN_H / h);
        return;
    }
    if (!img_tex[0] || img_w != w || img_h != h) {
        for (int i = 0; i < 2; i++) {
            if (img_tex[i]) { vita2d_wait_rendering_done(); vita2d_free_texture(img_tex[i]); }
            img_tex[i] = vita2d_create_empty_texture_format(w, h, SCE_GXM_TEXTURE_FORMAT_U1U5U5U5_ABGR);
            if (img_tex[i]) vita2d_texture_set_filters(img_tex[i], SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
        }
        img_w = w; img_h = h;
    }
    img_cur ^= 1;
    vita2d_texture *t = img_tex[img_cur];
    if (!t) return;
    /* the renderer keeps every pixel solid (bit 15 set), so the picture is copied as it is */
    uint16_t *dst = (uint16_t *)vita2d_texture_get_datap(t);
    unsigned stride = vita2d_texture_get_stride(t) / 2;
    if (stride == (unsigned)w) memcpy(dst, pix, (size_t)w * h * 2);
    else for (int y = 0; y < h; y++) memcpy(dst + y * stride, pix + y * w, (size_t)w * 2);
    flush();
    vita2d_draw_texture_scale(t, 0, 0, (float)SCREEN_W / w, (float)SCREEN_H / h);
}

double plat_seconds(void) { return sceKernelGetProcessTimeWide() / 1000000.0; }

void gfx_end(void)
{
    if (!drawing) gfx_begin(RGB(0, 0, 0));
    flush();
    if (done2d) {
        SceGxmNotification n;
        n.address = done2d;
        n.value = ++done2d_val;
        if (n.value == 0) n.value = done2d_val = 1;
        sceGxmEndScene(vita2d_get_context(), NULL, &n);
    } else {
        vita2d_end_drawing();
    }
    vita2d_swap_buffers();
    drawing = 0;
}

/* ---- drawing the 3D picture on three of the four CPU cores at once ---- */
#define NUM_WORKERS 2
static SceUID par_start, par_done;
static int par_workers;
static void (*par_fn)(int, void *);
static void *par_user;
static int par_count, par_next;

static void par_run(void)
{
    for (;;) {
        int i = __atomic_fetch_add(&par_next, 1, __ATOMIC_ACQ_REL);
        if (i >= par_count) break;
        par_fn(i, par_user);
    }
}

static int par_thread(SceSize args, void *argp)
{
    (void)args; (void)argp;
    for (;;) {
        sceKernelWaitSema(par_start, 1, NULL);
        par_run();
        sceKernelSignalSema(par_done, 1);
    }
    return 0;
}

static void par_init(void)
{
    par_start = sceKernelCreateSema("wh_par_go", 0, 0, NUM_WORKERS, NULL);
    par_done = sceKernelCreateSema("wh_par_done", 0, 0, NUM_WORKERS, NULL);
    if (par_start < 0 || par_done < 0) return;
    static const int masks[NUM_WORKERS] = {SCE_KERNEL_CPU_MASK_USER_1, SCE_KERNEL_CPU_MASK_USER_2};
    for (int i = 0; i < NUM_WORKERS; i++) {
        SceUID th = sceKernelCreateThread("wh_draw", par_thread, 0x10000100, 0x10000, 0, masks[i], NULL);
        if (th < 0) break;
        if (sceKernelStartThread(th, 0, NULL) < 0) break;
        par_workers++;
    }
}

static int par_pending;   /* workers that still have to report back */

void plat_parallel_start(int count, void (*fn)(int index, void *user), void *user)
{
    if (par_workers == 0 || count <= 1) {
        for (int i = 0; i < count; i++) fn(i, user);
        return;
    }
    par_fn = fn;
    par_user = user;
    par_count = count;
    __atomic_store_n(&par_next, 0, __ATOMIC_RELEASE);
    par_pending = par_workers;
    sceKernelSignalSema(par_start, par_workers);
}

void plat_parallel_wait(void)
{
    if (!par_pending) return;
    par_run();   /* this core helps with the rest */
    for (int i = 0; i < par_pending; i++) sceKernelWaitSema(par_done, 1, NULL);
    par_pending = 0;
}

void plat_parallel(int count, void (*fn)(int index, void *user), void *user)
{
    plat_parallel_start(count, fn, user);
    plat_parallel_wait();
}

int plat_cores(void) { return 1 + par_workers; }
int plat_want_picture(void) { return 1; }

const char *plat_data_dir(void) { return "ux0:data/Warthog/"; }
void plat_make_data_dir(void) { sceIoMkdir("ux0:data/Warthog", 0777); }
const char *plat_asset_dir(void) { return "app0:"; }

/* ---- memory and crash dumps, for the test log (testlog.c) ---- */
void plat_memory(PlatMem *m)
{
    SceKernelFreeMemorySizeInfo fi;
    memset(&fi, 0, sizeof fi);
    fi.size = sizeof fi;
    m->free_user = m->free_cdram = m->free_phycont = -1;
    if (sceKernelGetFreeMemorySize(&fi) >= 0) {
        m->free_user = fi.size_user; m->free_cdram = fi.size_cdram; m->free_phycont = fi.size_phycont;
    }
    struct mallinfo mi = mallinfo();
    m->heap_used = mi.uordblks;
    m->heap_size = mi.arena;
    static long long peak;
    if (m->heap_used > peak) peak = m->heap_used;
    m->heap_peak = peak;
}

void plat_render_options(void) {}

int plat_crash_dumps(char *newest, int n)
{
    if (newest && n > 0) newest[0] = 0;
    SceUID d = sceIoDopen("ux0:data");
    if (d < 0) return 0;
    int count = 0;
    unsigned long long best = 0;
    SceIoDirent e;
    memset(&e, 0, sizeof e);
    while (sceIoDread(d, &e) > 0) {
        size_t l = strlen(e.d_name);
        if (l > 8 && strcmp(e.d_name + l - 8, ".psp2dmp") == 0) {
            count++;
            const SceDateTime *t = &e.d_stat.st_mtime;
            unsigned long long k = ((((((unsigned long long)t->year * 13 + t->month) * 32 + t->day) * 24 + t->hour) * 60 + t->minute) * 60) + t->second;
            if (newest && k >= best) {
                best = k;
                snprintf(newest, n, "%s (%04d-%02d-%02d %02d:%02d UTC)", e.d_name, t->year, t->month, t->day, t->hour, t->minute);
            }
        }
        memset(&e, 0, sizeof e);
    }
    sceIoDclose(d);
    return count;
}

/* ---- sound: a thread that keeps the Vita's audio output fed ---- */
static SceKernelLwMutexWork audio_mutex;
static int audio_mutex_ok;
void plat_audio_lock(void) { if (audio_mutex_ok) sceKernelLockLwMutex(&audio_mutex, 1, NULL); }
void plat_audio_unlock(void) { if (audio_mutex_ok) sceKernelUnlockLwMutex(&audio_mutex, 1); }

#define AUDIO_GRAIN 1024
static int audio_thread(SceSize args, void *argp)
{
    (void)args; (void)argp;
    static int16_t buf[2][AUDIO_GRAIN * 2];
    int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, AUDIO_GRAIN, AUDIO_RATE, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) return 0;
    int vol[2] = {SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB};
    sceAudioOutSetVolume(port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vol);
    int b = 0;
    for (;;) {
        audio_mix(buf[b], AUDIO_GRAIN);
        sceAudioOutOutput(port, buf[b]);   /* waits until the previous piece has played */
        b ^= 1;
    }
    return 0;
}

/* made before game_init: the sounds load on their own thread and lock it as each one is ready */
static void audio_mutex_make(void)
{
    audio_mutex_ok = sceKernelCreateLwMutex(&audio_mutex, "wh_audio", 0, 0, NULL) >= 0;
}

typedef struct { void (*fn)(void *); void *user; } ThreadArg;
static int thread_entry(SceSize len, void *argp)
{
    (void)len;
    ThreadArg *a = argp;
    a->fn(a->user);
    return sceKernelExitDeleteThread(0);
}

void plat_thread(void (*fn)(void *), void *user)
{
    ThreadArg a = {fn, user};
    /* a little below the game's own priority, so the title keeps drawing while it works */
    SceUID th = sceKernelCreateThread("wh_loader", thread_entry, 0x10000110, 0x40000, 0, 0, NULL);
    if (th < 0 || sceKernelStartThread(th, sizeof a, &a) < 0) fn(user);   /* no thread: just do it now */
}

static void audio_start(void)
{
    SceUID th = sceKernelCreateThread("wh_audio", audio_thread, 0x10000100, 0x40000, 0, 0, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
}

static float stick(unsigned char v)
{
    float f = ((float)v - 127.5f) / 127.5f;
    if (fabsf(f) < 0.15f) return 0;
    f = (f > 0 ? f - 0.15f : f + 0.15f) / 0.85f;
    if (f > 1) f = 1;
    if (f < -1) f = -1;
    return f;
}

int main(void)
{
    /* run the CPU and GPU at full speed */
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);

    SceAppUtilInitParam ip; SceAppUtilBootParam bp;
    memset(&ip, 0, sizeof ip); memset(&bp, 0, sizeof bp);
    sceAppUtilInit(&ip, &bp);

    vita2d_init_advanced(16 * 1024 * 1024);
    vita2d_set_vblank_wait(1);
    /* a free slot in the chip's notification memory (r3d_gxm.c uses 480 to 482) */
    done2d = sceGxmGetNotificationRegion();
    if (done2d) { done2d += 490; *done2d = 0; }
    font = vita2d_load_default_pgf();

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);   /* pinch to zoom */

    par_init();
    r3d_opt.threads = plat_cores();
    plat_make_data_dir();
    audio_mutex_make();
    game_init();   /* loads the settings too */
    /* draw the 3D with the graphics chip if it can; otherwise the CPU does it as before */
    if (G.set.gpu) r3dg_init();
    else r3dg_skip("graphics chip off in Settings");
    audio_start();

    unsigned prev = 0;
    int was_touch = 0;
    float pinch_d0 = 0, pinch_last = 0;   /* the fingers' spread when they came down, and last frame */
    int pinching = 0;
    SceUInt64 last = sceKernelGetProcessTimeWide();

    for (;;) {
        SceCtrlData pad;
        memset(&pad, 0, sizeof pad);
        sceCtrlPeekBufferPositive(0, &pad, 1);
        Input in;
        memset(&in, 0, sizeof in);
        unsigned b = 0;
        if (pad.buttons & SCE_CTRL_UP) b |= BTN_UP;
        if (pad.buttons & SCE_CTRL_DOWN) b |= BTN_DOWN;
        if (pad.buttons & SCE_CTRL_LEFT) b |= BTN_LEFT;
        if (pad.buttons & SCE_CTRL_RIGHT) b |= BTN_RIGHT;
        if (pad.buttons & SCE_CTRL_CROSS) b |= BTN_CROSS;
        if (pad.buttons & SCE_CTRL_CIRCLE) b |= BTN_CIRCLE;
        if (pad.buttons & SCE_CTRL_SQUARE) b |= BTN_SQUARE;
        if (pad.buttons & SCE_CTRL_TRIANGLE) b |= BTN_TRIANGLE;
        if (pad.buttons & SCE_CTRL_LTRIGGER) b |= BTN_L;
        if (pad.buttons & SCE_CTRL_RTRIGGER) b |= BTN_R;
        if (pad.buttons & SCE_CTRL_START) b |= BTN_START;
        if (pad.buttons & SCE_CTRL_SELECT) b |= BTN_SELECT;
        in.held = b;
        in.pressed = b & ~prev;
        prev = b;
        in.lx = stick(pad.lx); in.ly = stick(pad.ly);
        in.rx = stick(pad.rx); in.ry = stick(pad.ry);

        SceTouchData touch;
        memset(&touch, 0, sizeof touch);
        sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);
        if (touch.reportNum > 0) {
            in.touching = 1;
            /* the front panel reports 1920x1088 */
            in.tx = touch.report[0].x * (SCREEN_W / 1920.0f);
            in.ty = touch.report[0].y * (SCREEN_H / 1088.0f);
            in.tapped = !was_touch;
        }
        was_touch = in.touching;

        /* the rear touchpad: two fingers spreading or closing zoom the cockpit view. Hands rest on
         * the back, so the fingers must move apart or together a little before it counts */
        SceTouchData back;
        memset(&back, 0, sizeof back);
        sceTouchPeek(SCE_TOUCH_PORT_BACK, &back, 1);
        if (back.reportNum >= 2) {
            float dx = (float)back.report[0].x - back.report[1].x, dy = (float)back.report[0].y - back.report[1].y;
            float d = sqrtf(dx * dx + dy * dy);
            if (d < 1) d = 1;
            if (pinch_d0 <= 0) { pinch_d0 = d; pinching = 0; }
            else if (!pinching && fabsf(d - pinch_d0) > 60) pinching = 1;
            if (pinching && pinch_last > 0) in.pinch = d / pinch_last;
            pinch_last = d;
        } else {
            pinch_d0 = pinch_last = 0;
            pinching = 0;
        }

        SceUInt64 now = sceKernelGetProcessTimeWide();
        float dt = (float)(now - last) / 1000000.0f;
        last = now;
        if (dt > 0.1f) dt = 0.1f;
        if (dt <= 0) dt = 1.0f / 60.0f;

        game_frame(&in, dt);
    }

    vita2d_fini();
    sceKernelExitProcess(0);
    return 0;
}
