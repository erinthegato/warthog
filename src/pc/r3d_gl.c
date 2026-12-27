/* r3d_gl.c - the PC's graphics card draws the 3D picture (the same job r3d_gxm.c does on the Vita).
 *
 * r3d.c still places, clips and lights every triangle on the CPU and hands over the three corners
 * (r3d_gpu.h). Here they are collected in runs that share a texture and a way of drawing, and drawn
 * with OpenGL 3.3 into a picture the size of the screen (or bigger or smaller, PC.render_pct), with
 * smooth edges (PC.msaa) and smooth textures (PC.smooth_tex), then copied onto the window.
 * Depth works like on the Vita: 1/distance, bigger is nearer, compared with "greater"; a float
 * depth buffer keeps far hills from flickering. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gl.h"
#include "pc.h"
#include "r3d_gpu.h"

int r3d_gpu;

#define PC_GL_DEF(ret, name, args) pfn_##name p_##name;
PC_GL_FUNCS(PC_GL_DEF)
#undef PC_GL_DEF
pfn_glClipControl p_glClipControl;

int pc_gl_load(void)
{
    int ok = 1;
#define PC_GL_GET(ret, name, args) \
    p_##name = (pfn_##name)SDL_GL_GetProcAddress(#name); \
    if (!p_##name) { fprintf(stderr, "OpenGL: %s missing\n", #name); ok = 0; }
    PC_GL_FUNCS(PC_GL_GET)
#undef PC_GL_GET
    p_glClipControl = (pfn_glClipControl)SDL_GL_GetProcAddress("glClipControl");
    return ok;
}

static GLuint compile(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, 0x8B81 /* GL_COMPILE_STATUS */, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        fprintf(stderr, "shader error: %s\n", log);
        return 0;
    }
    return s;
}

GLuint pc_gl_program(const char *vsh, const char *fsh, const char *const *attribs, int nattr)
{
    GLuint v = compile(0x8B31 /* GL_VERTEX_SHADER */, vsh), f = compile(0x8B30 /* GL_FRAGMENT_SHADER */, fsh);
    if (!v || !f) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    for (int i = 0; i < nattr; i++) glBindAttribLocation(p, (GLuint)i, attribs[i]);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, 0x8B82 /* GL_LINK_STATUS */, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        fprintf(stderr, "shader link error: %s\n", log);
        return 0;
    }
    return p;
}

/* ---------------------------------------------------------------- collecting the frame */
#define MAX_RUN 60000
#define MAX_PEND 3072
enum { K_TRIS, K_CLEAR };
typedef struct { int kind, state; const R3DTex *tex; int first, count; px16 clear; } Run;
static R3DGVert *g_v;
static int g_cap;
static Run *g_runs;
static int g_run_cap;
static int g_nruns, g_nv, g_open, g_npend, g_in_frame, g_has_pic, g_ready;
static R3DGVert g_pend[MAX_PEND];
static char g_status[160] = "GPU";

static int grow_verts(int need)
{
    if (need <= g_cap) return 1;
    int n = g_cap ? g_cap : 262144;
    while (n < need) n *= 2;
    R3DGVert *v = realloc(g_v, sizeof(R3DGVert) * (size_t)n);
    if (!v) return 0;
    g_v = v;
    g_cap = n;
    return 1;
}

static Run *new_run(void)
{
    if (g_nruns >= g_run_cap) {
        int n = g_run_cap ? g_run_cap * 2 : 4096;
        Run *r = realloc(g_runs, sizeof(Run) * (size_t)n);
        if (!r) return NULL;
        g_runs = r;
        g_run_cap = n;
    }
    return &g_runs[g_nruns++];
}

/* the held-back depth-only halves of ground markings go in after the run they belong to */
static void close_run(void)
{
    if (!g_open) return;
    g_open = 0;
    Run *r = &g_runs[g_nruns - 1];
    if (g_npend == 0) return;
    int n = g_npend;
    g_npend = 0;
    int state = r->state;
    const R3DTex *tex = r->tex;
    if (!grow_verts(g_nv + n)) return;
    Run *d = new_run();
    if (!d) return;
    memcpy(&g_v[g_nv], g_pend, (size_t)n * sizeof(R3DGVert));
    d->kind = K_TRIS;
    d->state = (state & ~(G_BLEND_MASK | G_ZWRITE)) | G_ZWRITE | G_DEPTH_ONLY;
    d->tex = tex;
    d->first = g_nv;
    d->count = n;
    g_nv += n;
}

static void add_clear(int state, px16 colour)
{
    close_run();
    Run *r = new_run();
    if (!r) return;
    r->kind = K_CLEAR; r->state = state; r->tex = NULL; r->first = r->count = 0; r->clear = colour;
}

int r3dg_init(void) { return g_ready; }
const char *r3dg_status(void) { return g_status; }
int r3dg_ready(void) { return g_ready; }
void r3dg_skip(const char *why) { (void)why; }
void r3dg_retry(void) {}
int r3dg_has_picture(void) { return g_has_pic; }

void r3dg_begin(px16 clear, int dither)
{
    (void)dither;
    g_nruns = g_nv = g_open = g_npend = 0;
    g_in_frame = 1;
    g_has_pic = 0;
    add_clear(G_ZWRITE, clear);
}

R3DGVert *r3dg_tris(const R3DTex *tex, int state, int n)
{
    if (!g_in_frame || n <= 0) return NULL;
    Run *r = g_nruns ? &g_runs[g_nruns - 1] : NULL;
    int same = g_open && r && r->kind == K_TRIS && r->state == state && r->tex == tex && r->count + n <= MAX_RUN;
    if (!same) {
        close_run();
        r = new_run();
        if (!r) return NULL;
        r->kind = K_TRIS; r->state = state; r->tex = tex; r->first = g_nv; r->count = 0;
        g_open = !(state & G_DEPTH_ONLY);
    }
    if (!grow_verts(g_nv + n)) return NULL;
    R3DGVert *v = &g_v[g_nv];
    g_nv += n;
    r->count += n;
    return v;
}

R3DGVert *r3dg_tri(const R3DTex *tex, int state)
{
    if (!g_in_frame) return NULL;
    if ((state & G_DEPTH_ONLY) && g_open && g_npend + 3 <= MAX_PEND) {
        g_npend += 3;
        return &g_pend[g_npend - 3];
    }
    return r3dg_tris(tex, state, 3);
}

void r3dg_clear_depth(void)
{
    if (g_in_frame) add_clear(G_ZWRITE | G_DEPTH_ONLY, 0);
}

/* ---------------------------------------------------------------- textures */
typedef struct { GLuint id; unsigned rev; int w, h, smooth; } GLTex;

static void upload(R3DTex *t, GLTex *g, int fresh)
{
    int w = t->w, h = t->h;
    unsigned char *rgba = malloc((size_t)w * h * 4);
    if (!rgba) return;
    for (int i = 0; i < w * h; i++) {
        px16 p = t->pix[i];
        unsigned char *d = &rgba[i * 4];
        d[0] = (unsigned char)PX16_R(p); d[1] = (unsigned char)PX16_G(p); d[2] = (unsigned char)PX16_B(p);
        d[3] = (p & 0x8000) ? 255 : 0;
    }
    /* holes take the colour of a solid neighbour, so smooth textures don't get dark edges round them */
    if (PC.smooth_tex) {
        for (int pass = 0; pass < 2; pass++)
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    unsigned char *d = &rgba[(y * w + x) * 4];
                    if (d[3]) continue;
                    static const int N[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                    for (int k = 0; k < 4; k++) {
                        int nx = (x + N[k][0]) & (w - 1), ny = (y + N[k][1]) & (h - 1);
                        const unsigned char *s = &rgba[(ny * w + nx) * 4];
                        if (s[3]) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; break; }
                    }
                }
    }
    glBindTexture(GL_TEXTURE_2D, g->id);
    if (fresh || g->w != w || g->h != h) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    else glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    g->w = w; g->h = h;
    int smooth = PC.smooth_tex && !PC.retro;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (smooth) {
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameterf(GL_TEXTURE_2D, 0x84FE /* GL_TEXTURE_MAX_ANISOTROPY */, 8.0f);
        glGetError();   /* fine if the card has no anisotropic filtering */
    } else {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    g->smooth = smooth;
    g->rev = t->rev;
    free(rgba);
}

static GLuint bind_tex(const R3DTex *ct)
{
    R3DTex *t = (R3DTex *)ct;
    GLTex *g = t->gpu;
    if (!g) {
        g = calloc(1, sizeof *g);
        if (!g) return 0;
        glGenTextures(1, &g->id);
        t->gpu = g;
        upload(t, g, 1);
    } else if (g->rev != t->rev || g->smooth != (PC.smooth_tex && !PC.retro)) {
        upload(t, g, 0);
    }
    return g->id;
}

void r3dg_forget(R3DTex *t)
{
    GLTex *g = t->gpu;
    if (!g) return;
    glDeleteTextures(1, &g->id);
    free(g);
    t->gpu = NULL;
}

/* ---------------------------------------------------------------- drawing */
static const char *VSH =
    "#version 330 core\n"
    "in vec4 aPos; in vec2 aUv; in vec4 aCol; in vec4 aFog;\n"
    "out vec2 vUv; out vec4 vCol; out vec4 vFog;\n"
    "void main() { gl_Position = aPos; vUv = aUv; vCol = aCol; vFog = aFog; }\n";
/* the colour is "texture times corner colour, 128 = as it is", then fog, as on the Vita */
static const char *FSH =
    "#version 330 core\n"
    "in vec2 vUv; in vec4 vCol; in vec4 vFog;\n"
    "uniform sampler2D tex; uniform int useTex;\n"
    "out vec4 frag;\n"
    "void main() {\n"
    "  vec3 c;\n"
    "  if (useTex == 1) {\n"
    "    vec4 t = texture(tex, vUv);\n"
    "    if (t.a < 0.5) discard;\n"
    "    c = t.rgb * vCol.rgb * (255.0 / 128.0);\n"
    "  } else c = vCol.rgb;\n"
    "  c = mix(c, vFog.rgb, vFog.a * (255.0 / 256.0));\n"
    "  frag = vec4(c, vCol.a);\n"
    "}\n";

static GLuint g_prog, g_vao, g_vbo;
static GLint u_tex, u_use;
static int g_clip_control;
/* the picture: drawn into fb_ms (several samples per pixel) or straight into fb, which the window shows */
static GLuint fb, fb_col, fb_depth, fb_ms, ms_col, ms_depth;
static int fb_w, fb_h, fb_samples;
static GLsizeiptr_t vbo_size;
static char g_info[200];

const char *r3dgl_info(void) { return g_info; }

int r3dgl_integrated(void)
{
    const char *r = (const char *)glGetString(GL_RENDERER);
    if (!r) return 0;
    /* graphics cards of their own say GeForce, RTX, Radeon RX, Arc A... */
    static const char *const shared[] = {"Intel", "UHD", "Iris", "Radeon(TM) Graphics", "Radeon Graphics",
                                         "Vega", "Radeon 7", "Radeon 6", "Radeon 8", "Adreno", "llvmpipe", "Microsoft Basic"};
    if (strstr(r, "Arc(TM) A") || strstr(r, "Arc A")) return 0;
    for (unsigned i = 0; i < sizeof shared / sizeof shared[0]; i++)
        if (strstr(r, shared[i])) return 1;
    return 0;
}

int r3dgl_init(void)
{
    static const char *const attr[4] = {"aPos", "aUv", "aCol", "aFog"};
    g_prog = pc_gl_program(VSH, FSH, attr, 4);
    if (!g_prog) { snprintf(g_status, sizeof g_status, "CPU (the 3D shader did not build)"); return 0; }
    u_tex = glGetUniformLocation(g_prog, "tex");
    u_use = glGetUniformLocation(g_prog, "useTex");
    glGenVertexArrays(1, &g_vao);
    glGenBuffers(1, &g_vbo);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(R3DGVert), (void *)offsetof(R3DGVert, x));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(R3DGVert), (void *)offsetof(R3DGVert, u));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(R3DGVert), (void *)offsetof(R3DGVert, r));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(R3DGVert), (void *)offsetof(R3DGVert, fr));
    glBindVertexArray(0);
    g_clip_control = p_glClipControl != NULL;
    snprintf(g_info, sizeof g_info, "%s, OpenGL %s", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
    snprintf(g_status, sizeof g_status, "GPU");
    g_ready = 1;
    r3d_gpu = 1;
    return 1;
}

static void free_targets(void)
{
    if (fb) glDeleteFramebuffers(1, &fb);
    if (fb_ms) glDeleteFramebuffers(1, &fb_ms);
    if (fb_col) glDeleteTextures(1, &fb_col);
    if (fb_depth) glDeleteRenderbuffers(1, &fb_depth);
    if (ms_col) glDeleteRenderbuffers(1, &ms_col);
    if (ms_depth) glDeleteRenderbuffers(1, &ms_depth);
    fb = fb_ms = fb_col = fb_depth = ms_col = ms_depth = 0;
}

static int make_targets(int w, int h, int samples)
{
    free_targets();
    glGenTextures(1, &fb_col);
    glBindTexture(GL_TEXTURE_2D, fb_col);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenRenderbuffers(1, &fb_depth);
    glBindRenderbuffer(GL_RENDERBUFFER, fb_depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, w, h);
    glGenFramebuffers(1, &fb);
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fb_col, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, fb_depth);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { free_targets(); return 0; }
    if (samples > 1) {
        GLint maxs = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &maxs);
        if (samples > maxs) samples = maxs;
    }
    if (samples > 1) {
        glGenRenderbuffers(1, &ms_col);
        glBindRenderbuffer(GL_RENDERBUFFER, ms_col);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
        glGenRenderbuffers(1, &ms_depth);
        glBindRenderbuffer(GL_RENDERBUFFER, ms_depth);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT32F, w, h);
        glGenFramebuffers(1, &fb_ms);
        glBindFramebuffer(GL_FRAMEBUFFER, fb_ms);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, ms_col);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, ms_depth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glDeleteFramebuffers(1, &fb_ms);
            glDeleteRenderbuffers(1, &ms_col);
            glDeleteRenderbuffers(1, &ms_depth);
            fb_ms = ms_col = ms_depth = 0;
            samples = 1;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    fb_w = w; fb_h = h; fb_samples = samples;
    return 1;
}

/* the size of the 3D picture for the window's game area */
static void picture_size(int *w, int *h)
{
    if (PC.retro) { *w = R3D_W; *h = R3D_H; return; }
    int pct = PC.render_pct < 50 ? 50 : PC.render_pct > 200 ? 200 : PC.render_pct;
    *w = (int)(pc_view_w * pct / 100.0f + 0.5f);
    *h = (int)(pc_view_h * pct / 100.0f + 0.5f);
    /* laptop graphics: at render scale 100 % or less, never draw more than a 1920x1080 picture's worth,
       even on a high-DPI screen (2880x1800 is 2.5 times the work, for little difference) */
    if (PC.integrated && pct <= 100 && (float)*w * *h > 1920.0f * 1080.0f) {
        float k = sqrtf(1920.0f * 1080.0f / ((float)*w * *h));
        *w = (int)(*w * k + 0.5f);
        *h = (int)(*h * k + 0.5f);
    }
    if (*w < 64) *w = 64;
    if (*h < 36) *h = 36;
}

int r3dgl_picture_rows(void)
{
    int w, h;
    picture_size(&w, &h);
    return h;
}

void r3dg_finish(void)
{
    if (!g_in_frame) return;
    close_run();
    g_in_frame = 0;
    if (!g_ready) return;
    int w, h, samples = PC.retro ? 0 : PC.msaa;
    picture_size(&w, &h);
    if (w != fb_w || h != fb_h || (samples > 1 ? samples : 1) != (fb_samples > 1 ? fb_samples : 1) || !fb) {
        if (!make_targets(w, h, samples)) return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fb_ms ? fb_ms : fb);
    glViewport(0, 0, w, h);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    if (g_clip_control) p_glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
    /* "far" is depth 0 in the corners' own numbers: 0 with clip control, 0.5 without */
    float far_depth = g_clip_control ? 0.0f : 0.5f;
    if (fb_ms) glEnable(GL_MULTISAMPLE);

    glUseProgram(g_prog);
    glUniform1i(u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    GLsizeiptr_t need = (GLsizeiptr_t)sizeof(R3DGVert) * g_nv;
    if (need > vbo_size) {
        vbo_size = need + need / 2;
        glBufferData(GL_ARRAY_BUFFER, vbo_size, NULL, GL_STREAM_DRAW);
    } else glBufferData(GL_ARRAY_BUFFER, vbo_size, NULL, GL_STREAM_DRAW);   /* a fresh buffer each frame */
    if (need > 0) glBufferSubData(GL_ARRAY_BUFFER, 0, need, g_v);

    glEnable(GL_DEPTH_TEST);
    int last_tex = -1;
    for (int i = 0; i < g_nruns; i++) {
        const Run *r = &g_runs[i];
        if (r->kind == K_CLEAR) {
            glDepthMask(GL_TRUE);
            glClearDepth(far_depth);
            if (r->state & G_DEPTH_ONLY) glClear(GL_DEPTH_BUFFER_BIT);
            else {
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                glClearColor(PX16_R(r->clear) / 255.0f, PX16_G(r->clear) / 255.0f, PX16_B(r->clear) / 255.0f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            }
            continue;
        }
        if (r->count <= 0) continue;
        int st = r->state;
        int depth_only = (st & G_DEPTH_ONLY) != 0;
        glColorMask(!depth_only, !depth_only, !depth_only, GL_TRUE);
        int blend = depth_only ? 0 : (st & G_BLEND_MASK);
        if (blend == 0) glDisable(GL_BLEND);
        else {
            glEnable(GL_BLEND);
            if (blend == 1) glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
            else glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
        }
        glDepthFunc((st & G_ZTEST) ? GL_GREATER : GL_ALWAYS);
        glDepthMask((st & G_ZWRITE) ? GL_TRUE : GL_FALSE);
        int use = r->tex != NULL;
        if (use) glBindTexture(GL_TEXTURE_2D, bind_tex(r->tex));
        if (use != last_tex) { glUniform1i(u_use, use); last_tex = use; }
        glDrawArrays(GL_TRIANGLES, r->first, r->count);
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    if (fb_ms) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fb_ms);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fb);
        glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    if (g_clip_control) p_glClipControl(GL_LOWER_LEFT, 0x935E /* GL_NEGATIVE_ONE_TO_ONE */);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindVertexArray(0);
    glUseProgram(0);
    g_has_pic = 1;
}

/* copies the picture onto the window, over the game's area */
void r3dg_show(float sx, float sy)
{
    (void)sx; (void)sy;
    if (!g_has_pic || !fb) return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    int x0 = (int)(pc_view_x + 0.5f), x1 = (int)(pc_view_x + pc_view_w + 0.5f);
    /* OpenGL counts rows from the bottom */
    int y1 = pc_win_h - (int)(pc_view_y + 0.5f), y0 = pc_win_h - (int)(pc_view_y + pc_view_h + 0.5f);
    glBlitFramebuffer(0, 0, fb_w, fb_h, x0, y0, x1, y1, GL_COLOR_BUFFER_BIT, PC.retro ? GL_NEAREST : GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    g_has_pic = 0;
}

/* the 3D picture as it was last drawn, for the screenshot key (RGB rows from the top) */
int r3dgl_read(unsigned char *rgb, int w, int h)
{
    if (!fb || w != fb_w || h != fb_h) return 0;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    return 1;
}
