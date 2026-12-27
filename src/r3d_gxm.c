/* r3d_gxm.c - draws the 3D picture with the Vita's graphics chip (see r3d_gpu.h).
 *
 * The look stays the same as the CPU renderer's: the shaders below copy its maths step by step
 * (texture colour times corner colour, fog, the same 4x4 dither, rounding down to 5 bits per colour),
 * and the picture is drawn at 480x272 and then shown at double size, just like before.
 *
 * Shaders are compiled the first time the game starts, with the Vita's own shader compiler
 * (libshacccg.suprx, which most homebrew that uses the GPU also needs), and the result is kept in
 * ux0:data/Warthog/shaders.bin, so later starts don't need the compiler at all. If it is missing, or
 * anything here fails, the game simply keeps drawing on the CPU; r3dg_status() says why (Show FPS
 * displays it as "CPU"). Every step is written to ux0:data/Warthog/gpu_log.txt. */
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/clib.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <vita2d.h>
#include <vitashark.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "r3d_gpu.h"
#include "platform.h"

int r3d_gpu;
static int g_ready;
int r3dg_ready(void) { return g_ready; }

/* ---------------------------------------------------------------- small helpers */
static char g_status[96] = "not started";

static void log_line(const char *s);
/* a step of the start-up, with how much memory is free, so the log shows where a crash happened */
static void log_step(const char *s)
{
    char buf[160];
    SceKernelFreeMemorySizeInfo fm;
    memset(&fm, 0, sizeof fm);
    fm.size = sizeof fm;
    if (sceKernelGetFreeMemorySize(&fm) >= 0)
        snprintf(buf, sizeof buf, "%s (free memory %d KB, video %d KB)", s, fm.size_user / 1024, fm.size_cdram / 1024);
    else
        snprintf(buf, sizeof buf, "%s", s);
    log_line(buf);
}

static void log_line(const char *s)
{
    char path[128];
    snprintf(path, sizeof path, "%sgpu_log.txt", plat_data_dir());
    SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
    if (fd < 0) return;
    sceIoWrite(fd, s, strlen(s));
    sceIoWrite(fd, "\n", 1);
    sceIoClose(fd);
}

static int fail(const char *why)
{
    snprintf(g_status, sizeof g_status, "CPU (%s)", why);
    log_line(g_status);
    return 0;
}

const char *r3dg_status(void) { return g_status; }
void r3dg_skip(const char *why) { snprintf(g_status, sizeof g_status, "CPU (%s)", why); }

/* A marker file is written before the graphics chip starts and removed once it has drawn a few
   seconds of frames. If the game crashes in between, the marker is still there next time, and the
   game then starts with the CPU drawing instead of crashing again. The marker holds the number of
   the start-up method below; only a new method (a real fix) gets one fresh try, so an ordinary game
   update never crashes again on a Vita where the graphics chip start already failed. */
#define GPU_START_REV "3"
#ifndef GAME_VERSION
#define GAME_VERSION "dev"
#endif
#define MARK_FRAMES 180
static int g_mark_frames;
static void mark_path(char *path, int n) { snprintf(path, n, "%sgpu_starting.txt", plat_data_dir()); }
static int mark_exists(void)
{
    char path[128], buf[32];
    mark_path(path, sizeof path);
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return 0;
    int n = sceIoRead(fd, buf, sizeof buf - 1);
    sceIoClose(fd);
    if (n < 0) n = 0;
    buf[n] = 0;
    char *nl = strchr(buf, '\n');
    if (nl) *nl = 0;
    if (strcmp(buf, GPU_START_REV) == 0) return 1;
    log_line("an older version crashed while starting the graphics chip; trying once with the new start-up");
    return 0;
}
static void mark_set(void)
{
    char path[128], buf[40];
    mark_path(path, sizeof path);
    snprintf(buf, sizeof buf, "%s\n", GPU_START_REV);
    SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd >= 0) { sceIoWrite(fd, buf, strlen(buf)); sceIoClose(fd); }
}
void r3dg_retry(void)
{
    char path[128];
    mark_path(path, sizeof path);
    sceIoRemove(path);
}

/* memory the graphics chip can read (and write) */
static void *gpu_mem(SceKernelMemBlockType type, unsigned size, int attribs)
{
    unsigned align = type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 256 * 1024 : 4 * 1024;
    size = (size + align - 1) & ~(align - 1);
    SceUID uid = sceKernelAllocMemBlock("wh_gpu", type, size, NULL);
    if (uid < 0) return NULL;
    void *p = NULL;
    if (sceKernelGetMemBlockBase(uid, &p) < 0 || !p) { sceKernelFreeMemBlock(uid); return NULL; }
    if (sceGxmMapMemory(p, size, attribs) < 0) { sceKernelFreeMemBlock(uid); return NULL; }
    return p;
}

/* ---------------------------------------------------------------- shaders */
/* every corner is already placed on the screen by r3d.c, so the vertex shader only passes it on */
static const char VSH[] =
    "void main(float4 aPos, float2 aUv, float4 aCol, float4 aFog,\n"
    "  float4 out oPos : POSITION, float2 out oUv : TEXCOORD0, float4 out oCol : TEXCOORD1, float4 out oFog : TEXCOORD2)\n"
    "{ oPos = aPos; oUv = aUv; oCol = aCol; oFog = aFog; }\n";

/* The pixel shader, written in parts so the 4 versions (with or without texture, with or without
   dither) come from the same text. Each step matches the CPU pixel loop in r3d.c. */
static const char FSH_HEAD_TEX[] =
    "float4 main(float2 vUv : TEXCOORD0, float4 vCol : TEXCOORD1, float4 vFog : TEXCOORD2, float4 wpos : WPOS,\n"
    "            uniform sampler2D tex) : COLOR\n"
    "{\n"
    "  float4 t = tex2D(tex, vUv);\n"
    "  if (t.a < 0.5) discard;\n"                                   /* a hole in the texture */
    "  float3 t8 = floor(t.rgb * 31.0 + 0.5) * 8.0;\n"              /* the texel's 5 bits, as 0..248 */
    "  float3 vc = floor(vCol.rgb * 255.0 + 0.01);\n"
    "  float3 c = floor(t8 * vc / 128.0);\n";                       /* 128 = texture as it is */
static const char FSH_HEAD_COL[] =
    "float4 main(float4 vCol : TEXCOORD1, float4 vFog : TEXCOORD2, float4 wpos : WPOS) : COLOR\n"
    "{\n"
    "  float3 c = floor(vCol.rgb * 255.0 + 0.01);\n";
static const char FSH_FOG[] =
    "  float ff = floor(vFog.a * 255.0 + 0.01);\n"
    "  float3 fc = floor(vFog.rgb * 255.0 + 0.5);\n"
    "  c = c + floor((fc - c) * ff / 256.0);\n";
static const char FSH_DITHER[] =
    "  float2 p = floor(wpos.xy);\n"
    "  float2 m = p - 4.0 * floor(p * 0.25);\n"
    "  float4 ex = saturate(1.0 - abs(float4(0.0, 1.0, 2.0, 3.0) - m.x));\n"
    "  float4 ey = saturate(1.0 - abs(float4(0.0, 1.0, 2.0, 3.0) - m.y));\n"
    "  float4x4 D = float4x4(-4.0, 0.0, -3.0, 1.0,  2.0, -2.0, 3.0, -1.0,  -3.0, 1.0, -4.0, 0.0,  3.0, -1.0, 2.0, -2.0);\n"
    "  float d = dot(ey, mul(D, ex));\n";
static const char FSH_NODITHER[] = "  float d = 0.0;\n";
static const char FSH_TAIL[] =
    "  c = floor(clamp(c + d, 0.0, 255.0) / 8.0) / 31.0;\n"         /* down to 5 bits per colour */
    "  return float4(c, vCol.a);\n"
    "}\n";

static SceGxmShaderPatcher *g_patcher;
static SceGxmContext *g_ctx;
static SceGxmVertexProgram *g_vp;
/* [textured][dither][blend: 0 solid, 1 half, 2 add, 3 depth only] */
static SceGxmFragmentProgram *g_fp[2][2][4];
static int g_dither_ok = 1;

static void shark_log(const char *msg, shark_log_level level, int line)
{
    char buf[256];
    snprintf(buf, sizeof buf, "shader %s line %d: %s", level == SHARK_LOG_ERROR ? "error" : "note", line, msg);
    log_line(buf);
}

static SceGxmProgram *compile(const char *src, shark_type type, uint32_t *out_size)
{
    /* the size goes in as the length of the shader text and comes back as the size of the program
       (with 0 going in, the compiler saw an empty shader and answered "fatal internal error") */
    uint32_t size = (uint32_t)strlen(src);
    SceGxmProgram *p = shark_compile_shader(src, &size, type);
    if (!p || !size) { shark_clear_output(); return NULL; }
    /* the compiler's output is reused by the next compile, so keep a copy */
    SceGxmProgram *copy = (SceGxmProgram *)malloc(size);
    if (copy) memcpy(copy, p, size);
    shark_clear_output();
    if (copy && sceGxmProgramCheck(copy) < 0) { free(copy); return NULL; }
    *out_size = size;
    return copy;
}

static void fragment_src(char *src, int n, int textured, int dither)
{
    snprintf(src, n, "%s%s%s%s", textured ? FSH_HEAD_TEX : FSH_HEAD_COL, FSH_FOG,
             dither ? FSH_DITHER : FSH_NODITHER, FSH_TAIL);
}

static const char *g_shark_lib, *g_shark_fail;
static SceGxmProgram *g_vsh, *g_fsh[2][2];
static uint32_t g_vsh_size, g_fsh_size[2][2];

static SceGxmProgram *compile_step(const char *what, const char *src, shark_type type, uint32_t *size)
{
    char buf[96];
    snprintf(buf, sizeof buf, "compiling the %s", what);
    log_step(buf);
    SceGxmProgram *p = compile(src, type, size);
    log_line(p ? "  done" : "  did not compile");
    return p;
}

static int shader_thread(SceSize args, void *argp)
{
    (void)args; (void)argp;
    log_step("loading the shader compiler");
    /* the plain start: no patches to the compiler (the game's shaders don't need its extras) */
    if (shark_init_simple(g_shark_lib) < 0) { g_shark_fail = "shader compiler did not start"; return 0; }
    log_line("shader compiler loaded");
    shark_install_log_cb(shark_log);
    static char src[4096];
    g_vsh = compile_step("vertex shader", VSH, SHARK_VERTEX_SHADER, &g_vsh_size);
    static const char *names[2][2] = {{"colour pixel shader", "colour pixel shader with dither"},
                                      {"texture pixel shader", "texture pixel shader with dither"}};
    for (int t = 0; t < 2 && g_vsh; t++)
        for (int d = 0; d < 2; d++) {
            fragment_src(src, sizeof src, t, d);
            g_fsh[t][d] = compile_step(names[t][d], src, SHARK_FRAGMENT_SHADER, &g_fsh_size[t][d]);
        }
    /* The compiler is left loaded: on a real Vita the game crashed while closing it. The shaders are
       saved to the memory card, so it is only loaded on the very first start. */
    log_step("shaders done; the compiler stays loaded until the game closes");
    return 0;
}

/* ---------------------------------------------------------------- the shaders kept on the memory card */
static uint32_t shader_key(void)
{
    /* changes whenever the shader text changes, so an old file is never used with new shaders */
    static char src[4096];
    uint32_t h = 2166136261u;
    for (int i = -1; i < 4; i++) {
        const char *t = VSH;
        if (i >= 0) { fragment_src(src, sizeof src, i >> 1, i & 1); t = src; }
        for (; *t; t++) h = (h ^ (unsigned char)*t) * 16777619u;
    }
    return h;
}
static void cache_path(char *path, int n) { snprintf(path, n, "%sshaders.bin", plat_data_dir()); }

static void cache_save(void)
{
    char path[128];
    cache_path(path, sizeof path);
    SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0) return;
    uint32_t head[2] = {0x48534857u /* "WHSH" */, shader_key()};
    int ok = sceIoWrite(fd, head, sizeof head) == sizeof head;
    SceGxmProgram *progs[5] = {g_vsh, g_fsh[0][0], g_fsh[0][1], g_fsh[1][0], g_fsh[1][1]};
    uint32_t sizes[5] = {g_vsh_size, g_fsh_size[0][0], g_fsh_size[0][1], g_fsh_size[1][0], g_fsh_size[1][1]};
    for (int i = 0; i < 5 && ok; i++) {
        uint32_t n = progs[i] ? sizes[i] : 0;
        ok = sceIoWrite(fd, &n, 4) == 4 && (!n || sceIoWrite(fd, progs[i], n) == (int)n);
    }
    sceIoClose(fd);
    if (!ok) sceIoRemove(path);
    else log_line("shaders saved for next time");
}

static int cache_load(void)
{
    char path[128];
    cache_path(path, sizeof path);
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return 0;
    uint32_t head[2] = {0, 0};
    int ok = sceIoRead(fd, head, sizeof head) == sizeof head && head[0] == 0x48534857u && head[1] == shader_key();
    SceGxmProgram *progs[5] = {0};
    uint32_t sizes[5] = {0};
    for (int i = 0; i < 5 && ok; i++) {
        ok = sceIoRead(fd, &sizes[i], 4) == 4 && sizes[i] < 64 * 1024;
        if (!ok || !sizes[i]) continue;
        progs[i] = (SceGxmProgram *)malloc(sizes[i]);
        ok = progs[i] && sceIoRead(fd, progs[i], sizes[i]) == (int)sizes[i] && sceGxmProgramCheck(progs[i]) >= 0;
    }
    sceIoClose(fd);
    if (ok) ok = progs[0] && progs[1] && progs[3];
    if (!ok) {
        for (int i = 0; i < 5; i++) free(progs[i]);
        log_line("the saved shaders don't match this version, so they will be compiled again");
        return 0;
    }
    g_vsh = progs[0]; g_fsh[0][0] = progs[1]; g_fsh[0][1] = progs[2]; g_fsh[1][0] = progs[3]; g_fsh[1][1] = progs[4];
    log_line("using the shaders saved last time");
    return 1;
}

static int compile_all(void)
{
    const char *lib = NULL;
    static const char *paths[] = {"ur0:data/libshacccg.suprx", "ur0:data/external/libshacccg.suprx"};
    for (unsigned i = 0; i < 2 && !lib; i++) {
        SceIoStat st;
        if (sceIoGetstat(paths[i], &st) >= 0) lib = paths[i];
    }
    if (!lib) return fail("no libshacccg.suprx");
    g_shark_lib = lib;
    /* the shader compiler needs far more stack than the game's main thread has, so it runs on a
       thread of its own with a big stack, and the game waits for it */
    int ok = 0;
    static const unsigned stacks[] = {0x400000, 0x200000, 0x100000};
    for (unsigned i = 0; i < 3 && !ok; i++) {
        SceUID th = sceKernelCreateThread("wh_shaders", shader_thread, 0x10000100, stacks[i], 0, 0, NULL);
        if (th < 0) continue;
        if (sceKernelStartThread(th, 0, NULL) >= 0) {
            sceKernelWaitThreadEnd(th, NULL, NULL);
            ok = 1;
        }
        sceKernelDeleteThread(th);
    }
    if (!ok) return fail("could not start the shader thread");
    if (g_shark_fail) return fail(g_shark_fail);
    log_line("shaders compiled");
    if (g_vsh && g_fsh[0][0] && g_fsh[1][0]) cache_save();
    return 1;
}

static int make_programs(void)
{
    if (!cache_load() && !compile_all()) return 0;
    SceGxmProgram *vsh = g_vsh;
    SceGxmProgram *(*fsh)[2] = g_fsh;
    if (!vsh || !fsh[0][0] || !fsh[1][0]) return fail("shader did not compile");
    if (!fsh[0][1] || !fsh[1][1]) {   /* no dither then, but still the graphics chip */
        g_dither_ok = 0;
        log_line("dither shader did not compile; drawing without dither");
        fsh[0][1] = fsh[0][0]; fsh[1][1] = fsh[1][0];
    }

    SceGxmShaderPatcherId vid;
    if (sceGxmShaderPatcherRegisterProgram(g_patcher, vsh, &vid) < 0) return fail("vertex shader not accepted");
    const SceGxmProgramParameter *pp[4] = {
        sceGxmProgramFindParameterByName(vsh, "aPos"), sceGxmProgramFindParameterByName(vsh, "aUv"),
        sceGxmProgramFindParameterByName(vsh, "aCol"), sceGxmProgramFindParameterByName(vsh, "aFog")};
    for (int i = 0; i < 4; i++) if (!pp[i]) return fail("vertex shader inputs missing");
    SceGxmVertexAttribute at[4];
    memset(at, 0, sizeof at);
    static const unsigned short ofs[4] = {0, 16, 24, 28};
    static const unsigned char fmt[4] = {SCE_GXM_ATTRIBUTE_FORMAT_F32, SCE_GXM_ATTRIBUTE_FORMAT_F32,
                                         SCE_GXM_ATTRIBUTE_FORMAT_U8N, SCE_GXM_ATTRIBUTE_FORMAT_U8N};
    static const unsigned char cnt[4] = {4, 2, 4, 4};
    for (int i = 0; i < 4; i++) {
        at[i].streamIndex = 0;
        at[i].offset = ofs[i];
        at[i].format = fmt[i];
        at[i].componentCount = cnt[i];
        at[i].regIndex = sceGxmProgramParameterGetResourceIndex(pp[i]);
    }
    SceGxmVertexStream stream;
    stream.stride = sizeof(R3DGVert);
    stream.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    if (sceGxmShaderPatcherCreateVertexProgram(g_patcher, vid, at, 4, &stream, 1, &g_vp) < 0) return fail("vertex program failed");

    /* half see-through and added light only change red, green and blue; the picture's alpha stays solid */
    SceGxmBlendInfo blend[4];
    memset(blend, 0, sizeof blend);
    blend[1].colorMask = SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B;
    blend[1].colorFunc = SCE_GXM_BLEND_FUNC_ADD; blend[1].alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    blend[1].colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA; blend[1].colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend[1].alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; blend[1].alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
    blend[2] = blend[1];
    blend[2].colorSrc = SCE_GXM_BLEND_FACTOR_ONE; blend[2].colorDst = SCE_GXM_BLEND_FACTOR_ONE;
    blend[3].colorMask = SCE_GXM_COLOR_MASK_NONE;
    blend[3].colorFunc = SCE_GXM_BLEND_FUNC_NONE; blend[3].alphaFunc = SCE_GXM_BLEND_FUNC_NONE;
    blend[3].colorSrc = SCE_GXM_BLEND_FACTOR_ONE; blend[3].colorDst = SCE_GXM_BLEND_FACTOR_ZERO;
    blend[3].alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; blend[3].alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
    for (int t = 0; t < 2; t++)
        for (int d = 0; d < 2; d++) {
            if (d && fsh[t][1] == fsh[t][0]) { memcpy(g_fp[t][1], g_fp[t][0], sizeof g_fp[t][0]); continue; }
            SceGxmShaderPatcherId fid;
            if (sceGxmShaderPatcherRegisterProgram(g_patcher, fsh[t][d], &fid) < 0) return fail("pixel shader not accepted");
            for (int b = 0; b < 4; b++)
                if (sceGxmShaderPatcherCreateFragmentProgram(g_patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                        SCE_GXM_MULTISAMPLE_NONE, b ? &blend[b] : NULL, vsh, &g_fp[t][d][b]) < 0)
                    return fail("pixel program failed");
        }
    return 1;
}

/* ---------------------------------------------------------------- the picture it draws into */
#define PIC_W 480
#define PIC_H 272
static SceGxmRenderTarget *g_rt;
static SceGxmColorSurface g_color[2];
static SceGxmTexture g_pic_tex[2];
static SceGxmDepthStencilSurface g_depth;
static int g_pic;            /* which of the two pictures is drawn this frame */
static int g_has_pic;

static int make_target(void)
{
    SceGxmRenderTargetParams p;
    memset(&p, 0, sizeof p);
    p.flags = 0;
    p.width = PIC_W;
    p.height = PIC_H;
    p.scenesPerFrame = 1;
    p.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    p.multisampleLocations = 0;
    p.driverMemBlock = -1;
    if (sceGxmCreateRenderTarget(&p, &g_rt) < 0) return fail("render target failed");
    for (int i = 0; i < 2; i++) {
        void *mem = gpu_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, PIC_W * PIC_H * 4,
                            SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE);
        if (!mem) return fail("no memory for the picture");
        memset(mem, 0, PIC_W * PIC_H * 4);
        if (sceGxmColorSurfaceInit(&g_color[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                   SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,
                                   PIC_W, PIC_H, PIC_W, mem) < 0) return fail("colour surface failed");
        if (sceGxmTextureInitLinear(&g_pic_tex[i], mem, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, PIC_W, PIC_H, 0) < 0)
            return fail("picture texture failed");
        sceGxmTextureSetMinFilter(&g_pic_tex[i], SCE_GXM_TEXTURE_FILTER_POINT);
        sceGxmTextureSetMagFilter(&g_pic_tex[i], SCE_GXM_TEXTURE_FILTER_POINT);
        sceGxmTextureSetUAddrMode(&g_pic_tex[i], SCE_GXM_TEXTURE_ADDR_CLAMP);
        sceGxmTextureSetVAddrMode(&g_pic_tex[i], SCE_GXM_TEXTURE_ADDR_CLAMP);
    }
    /* depth is kept as a float of 1/distance (big = near), like the CPU renderer, so far-away
       things stay sorted correctly */
    unsigned dw = (PIC_W + 31) & ~31u, dh = (PIC_H + 31) & ~31u;
    void *dmem = gpu_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, dw * dh * 4,
                         SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE);
    if (!dmem) return fail("no memory for depth");
    if (sceGxmDepthStencilSurfaceInit(&g_depth, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,
                                      dw, dmem, NULL) < 0) return fail("depth surface failed");
    return 1;
}

/* ---------------------------------------------------------------- per-frame memory */
/* Three sets, used in turn, so this frame can be filled while the chip still draws the last ones.
   Before a set is reused, we wait for the chip to report it finished with it. */
#define SETS 3
#define MAX_VERTS 98304                 /* corners per frame (about 32,000 triangles) */
#define DYN_TEX_BYTES (2 * 1024 * 1024) /* textures that change every frame (cockpit instruments) */
#define STATIC_TEX_BYTES (8 * 1024 * 1024)
#define MAX_RUN 63000                   /* corners in one draw (16-bit corner numbers) */
static R3DGVert *g_vbuf[SETS];
static uint8_t *g_dbuf[SETS];
static unsigned g_dused;
static uint8_t *g_sbuf;
static unsigned g_sused;
static uint16_t *g_index;
static volatile unsigned int *g_notify_addr[SETS];
static unsigned g_notify_val[SETS];
static unsigned g_frame;
static int g_set;

/* the frame is a list of runs: corners in a row that are drawn the same way */
enum { K_TRIS, K_CLEAR };
typedef struct {
    int kind, state, dither;
    const R3DTex *tex;
    int first, count;
} Run;
#define MAX_RUNS 4096
static Run g_runs[MAX_RUNS];
static int g_nruns;
static int g_nv;
static int g_open;              /* the last run can still grow */
static int g_dither;
static px16 g_clear;
static int g_in_frame;
/* depth-only halves of ground markings wait here and follow their run (see r3dg_tri) */
#define MAX_PEND 3072
static R3DGVert g_pend[MAX_PEND];
static int g_npend;

/* the texture's copy in graphics memory */
typedef struct {
    SceGxmTexture tex;
    unsigned rev;          /* which version of the pixels was copied */
    unsigned frame;        /* last frame it was made ready for */
    int is_static;
    int ok;
} GTex;

static int make_buffers(void)
{
    const int rw = SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE;
    volatile unsigned int *region = sceGxmGetNotificationRegion();
    if (!region) return fail("no notification memory");
    for (int i = 0; i < SETS; i++) {
        g_vbuf[i] = (R3DGVert *)gpu_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, MAX_VERTS * sizeof(R3DGVert), rw);
        g_dbuf[i] = (uint8_t *)gpu_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, DYN_TEX_BYTES, rw);
        if (!g_vbuf[i] || !g_dbuf[i]) return fail("no memory for triangles");
        g_notify_addr[i] = region + 480 + i;
        *g_notify_addr[i] = 0;
        g_notify_val[i] = 0;
    }
    g_sbuf = (uint8_t *)gpu_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, STATIC_TEX_BYTES, rw);
    if (!g_sbuf) g_sbuf = (uint8_t *)gpu_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, STATIC_TEX_BYTES, rw);
    g_index = (uint16_t *)gpu_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, MAX_RUN * 2 + 64, rw);
    if (!g_sbuf || !g_index) return fail("no memory for textures");
    for (int i = 0; i < MAX_RUN; i++) g_index[i] = (uint16_t)i;
    return 1;
}

int r3dg_init(void)
{
    r3d_gpu = 0;
    if (mark_exists()) {
        log_line("the graphics chip start did not finish last time, so the CPU draws (turn \"Draw 3D on graphics chip\" off and on in Settings to try again)");
        return fail("graphics chip crashed last time");
    }
    mark_set();
    log_step("graphics chip starting, game version " GAME_VERSION);
    g_ctx = vita2d_get_context();
    g_patcher = vita2d_get_shader_patcher();
    if (!g_ctx || !g_patcher) { r3dg_retry(); return fail("vita2d not ready"); }
    if (!make_programs() || !make_target() || !make_buffers()) { r3dg_retry(); return 0; }
    snprintf(g_status, sizeof g_status, g_dither_ok ? "GPU" : "GPU (no dither)");
    log_line(g_status);
    g_mark_frames = MARK_FRAMES;   /* the marker goes once it has drawn this many frames */
    r3d_gpu = 1;
    g_ready = 1;
    return 1;
}

/* ---------------------------------------------------------------- filling a frame */
static void close_run(void)
{
    if (!g_open) return;
    g_open = 0;
    Run *r = &g_runs[g_nruns - 1];
    if (g_npend == 0) return;
    /* the depth-only halves of the ground markings just drawn */
    int n = g_npend;
    g_npend = 0;
    if (g_nruns >= MAX_RUNS || g_nv + n > MAX_VERTS) return;
    memcpy(&g_vbuf[g_set][g_nv], g_pend, n * sizeof(R3DGVert));
    Run *d = &g_runs[g_nruns++];
    d->kind = K_TRIS;
    d->state = (r->state & ~(G_BLEND_MASK | G_ZWRITE)) | G_ZWRITE | G_DEPTH_ONLY;
    d->dither = 0;
    d->tex = r->tex;
    d->first = g_nv;
    d->count = n;
    g_nv += n;
}

/* a full-screen pair of triangles (to clear the colour and the depth) */
static void add_clear(int state, px16 colour)
{
    close_run();
    if (g_nruns >= MAX_RUNS || g_nv + 6 > MAX_VERTS) return;
    R3DGVert *v = &g_vbuf[g_set][g_nv];
    static const float P[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    uint8_t r = (uint8_t)((colour & 31) << 3), g = (uint8_t)(((colour >> 5) & 31) << 3), b = (uint8_t)(((colour >> 10) & 31) << 3);
    for (int i = 0; i < 6; i++) {
        v[i].x = P[i][0]; v[i].y = P[i][1]; v[i].z = 0; v[i].w = 1;
        v[i].u = v[i].v = 0;
        v[i].r = r; v[i].g = g; v[i].b = b; v[i].a = 255;
        v[i].fr = v[i].fg = v[i].fb = v[i].ff = 0;
    }
    Run *run = &g_runs[g_nruns++];
    run->kind = K_CLEAR;
    run->state = state;
    run->dither = 0;
    run->tex = NULL;
    run->first = g_nv;
    run->count = 6;
    g_nv += 6;
}

void r3dg_begin(px16 clear, int dither)
{
    g_frame++;
    g_set = (g_set + 1) % SETS;
    /* wait until the chip has finished with this set's memory (from three frames ago) */
    if (g_notify_val[g_set]) {
        SceGxmNotification n;
        n.address = g_notify_addr[g_set];
        n.value = g_notify_val[g_set];
        sceGxmNotificationWait(&n);
    }
    g_nruns = 0;
    g_nv = 0;
    g_open = 0;
    g_npend = 0;
    g_dused = 0;
    g_dither = dither && g_dither_ok;
    g_clear = clear;
    g_in_frame = 1;
    g_has_pic = 0;
    add_clear(G_ZWRITE, clear);   /* colour to the clear colour, depth to "nothing drawn yet" */
}

R3DGVert *r3dg_tris(const R3DTex *tex, int state, int n)
{
    if (!g_in_frame || n <= 0) return NULL;
    Run *r = g_nruns ? &g_runs[g_nruns - 1] : NULL;
    int same = g_open && r && r->kind == K_TRIS && r->state == state && r->tex == tex && r->count + n <= MAX_RUN;
    if (!same) {
        close_run();
        if (g_nruns >= MAX_RUNS) return NULL;
        r = &g_runs[g_nruns++];
        r->kind = K_TRIS;
        r->state = state;
        r->dither = g_dither;
        r->tex = tex;
        r->first = g_nv;
        r->count = 0;
        g_open = !(state & G_DEPTH_ONLY);
    }
    if (g_nv + n + g_npend + 3 > MAX_VERTS) return NULL;
    R3DGVert *v = &g_vbuf[g_set][g_nv];
    g_nv += n;
    r->count += n;
    return v;
}

R3DGVert *r3dg_tri(const R3DTex *tex, int state)
{
    if (!g_in_frame) return NULL;
    if (state & G_DEPTH_ONLY) {
        /* the second half of a ground marking: held back so the markings stay one run */
        if (g_open && g_npend + 3 <= MAX_PEND) { g_npend += 3; return &g_pend[g_npend - 3]; }
        /* otherwise it becomes a run of its own below */
    }
    return r3dg_tris(tex, state, 3);
}

void r3dg_clear_depth(void)
{
    if (!g_in_frame) return;
    add_clear(G_ZWRITE | G_DEPTH_ONLY, 0);
}

/* gets a texture ready in graphics memory (at most once per frame) */
static const SceGxmTexture *ready_tex(const R3DTex *ct)
{
    R3DTex *t = (R3DTex *)ct;
    GTex *g = (GTex *)t->gpu;
    if (!g) {
        g = (GTex *)calloc(1, sizeof *g);
        if (!g) return NULL;
        t->gpu = g;
        g->rev = t->rev - 1;
    }
    if (g->frame == g_frame) return g->ok ? &g->tex : NULL;
    g->frame = g_frame;
    unsigned bytes = (unsigned)t->w * t->h * 2;
    bytes = (bytes + 15) & ~15u;
    if (g->ok && g->is_static && g->rev == t->rev) return &g->tex;
    uint8_t *dst = NULL;
    int first_time = !g->ok;
    if (first_time && g_sused + bytes <= STATIC_TEX_BYTES) {
        dst = g_sbuf + g_sused;     /* most textures never change: copied once */
        g_sused += bytes;
        g->is_static = 1;
    } else {
        /* it changed since (cockpit instruments are repainted all the time): a fresh copy each frame */
        if (g_dused + bytes > DYN_TEX_BYTES) return NULL;
        dst = g_dbuf[g_set] + g_dused;
        g_dused += bytes;
        g->is_static = 0;
    }
    memcpy(dst, t->pix, (size_t)t->w * t->h * 2);
    g->rev = t->rev;
    if (sceGxmTextureInitLinear(&g->tex, dst, SCE_GXM_TEXTURE_FORMAT_U1U5U5U5_ABGR, t->w, t->h, 0) < 0) { g->ok = 0; return NULL; }
    sceGxmTextureSetMinFilter(&g->tex, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetMagFilter(&g->tex, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&g->tex, SCE_GXM_TEXTURE_ADDR_REPEAT);
    sceGxmTextureSetVAddrMode(&g->tex, SCE_GXM_TEXTURE_ADDR_REPEAT);
    g->ok = 1;
    return &g->tex;
}

void r3dg_forget(R3DTex *t)
{
    free(t->gpu);   /* its copy in graphics memory is simply left unused */
    t->gpu = NULL;
}

static void set_depth(SceGxmDepthFunc func, SceGxmDepthWriteMode write)
{
    sceGxmSetFrontDepthFunc(g_ctx, func);
    sceGxmSetBackDepthFunc(g_ctx, func);
    sceGxmSetFrontDepthWriteEnable(g_ctx, write);
    sceGxmSetBackDepthWriteEnable(g_ctx, write);
}

void r3dg_finish(void)
{
    if (!g_in_frame) return;
    close_run();
    g_in_frame = 0;
    /* make the textures ready first (they are read as they are now, like the CPU renderer does) */
    for (int i = 0; i < g_nruns; i++)
        if (g_runs[i].tex && !ready_tex(g_runs[i].tex)) g_runs[i].tex = NULL;

    g_pic ^= 1;
    sceGxmBeginScene(g_ctx, SCE_GXM_SCENE_FRAGMENT_SET_DEPENDENCY, g_rt, NULL, NULL, NULL, &g_color[g_pic], &g_depth);
    sceGxmSetViewport(g_ctx, PIC_W * 0.5f, PIC_W * 0.5f, PIC_H * 0.5f, -PIC_H * 0.5f, 0.0f, 1.0f);
    sceGxmSetCullMode(g_ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontPolygonMode(g_ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    sceGxmSetBackPolygonMode(g_ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    sceGxmSetVertexProgram(g_ctx, g_vp);
    const R3DGVert *base = g_vbuf[g_set];
    SceGxmFragmentProgram *cur_fp = NULL;
    int cur_depth = -1;
    const R3DTex *cur_tex = NULL;
    for (int i = 0; i < g_nruns; i++) {
        const Run *r = &g_runs[i];
        if (r->count <= 0) continue;
        int textured = r->tex != NULL;
        int blend = (r->state & G_DEPTH_ONLY) ? 3 : (r->state & G_BLEND_MASK);
        SceGxmFragmentProgram *fp = g_fp[textured][r->dither][blend];
        if (fp != cur_fp) { sceGxmSetFragmentProgram(g_ctx, fp); cur_fp = fp; }
        int depth = r->kind == K_CLEAR ? 8 : ((r->state & G_ZTEST) ? 1 : 0) | ((r->state & G_ZWRITE) ? 4 : 0);
        if (depth != cur_depth) {
            if (r->kind == K_CLEAR) set_depth(SCE_GXM_DEPTH_FUNC_ALWAYS, SCE_GXM_DEPTH_WRITE_ENABLED);
            else set_depth((r->state & G_ZTEST) ? SCE_GXM_DEPTH_FUNC_GREATER : SCE_GXM_DEPTH_FUNC_ALWAYS,
                           (r->state & G_ZWRITE) ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
            cur_depth = depth;
        }
        if (textured && r->tex != cur_tex) {
            sceGxmSetFragmentTexture(g_ctx, 0, &((GTex *)r->tex->gpu)->tex);
            cur_tex = r->tex;
        }
        sceGxmSetVertexStream(g_ctx, 0, base + r->first);
        sceGxmDraw(g_ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, g_index, r->count);
    }
    /* leave the settings as vita2d expects them for the 2D drawing that follows */
    set_depth(SCE_GXM_DEPTH_FUNC_ALWAYS, SCE_GXM_DEPTH_WRITE_ENABLED);
    SceGxmNotification n;
    n.address = g_notify_addr[g_set];
    n.value = ++g_notify_val[g_set];
    if (n.value == 0) n.value = g_notify_val[g_set] = 1;
    sceGxmEndScene(g_ctx, NULL, &n);
    g_has_pic = 1;
    if (g_mark_frames > 0 && --g_mark_frames == 0) { r3dg_retry(); log_line("graphics chip drawing works"); }
}

int r3dg_has_picture(void) { return g_has_pic && r3d_gpu; }

void r3dg_show(float sx, float sy)
{
    if (!g_has_pic) return;
    static vita2d_texture wrap;
    wrap.gxm_tex = g_pic_tex[g_pic];
    vita2d_draw_texture_scale(&wrap, 0, 0, sx, sy);
    g_has_pic = 0;
}
