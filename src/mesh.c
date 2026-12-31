/* mesh.c - simple models: lists of corners and triangles, lit when drawn */
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "mesh.h"
#include "scene.h"

void mesh_init(Mesh *m, const R3DTex *tex, int flags)
{
    memset(m, 0, sizeof *m);
    m->tex = tex;
    m->flags = flags;
}

void mesh_free(Mesh *m)
{
    free(m->v);
    free(m->idx);
    m->v = NULL;
    m->idx = NULL;
    m->nv = m->ni = m->vcap = m->icap = 0;
}

void mesh_clear(Mesh *m) { m->nv = m->ni = 0; }

int mesh_vert(Mesh *m, float x, float y, float z, const float *n, float u, float v, u32 col)
{
    if (m->nv >= 65000) return 0;
    if (m->nv >= m->vcap) {
        int cap = m->vcap ? m->vcap * 2 : 64;
        MVert *nvv = realloc(m->v, sizeof(MVert) * cap);
        if (!nvv) return 0;
        m->v = nvv;
        m->vcap = cap;
    }
    MVert *p = &m->v[m->nv];
    p->p[0] = x; p->p[1] = y; p->p[2] = z;
    if (n) { p->n[0] = n[0]; p->n[1] = n[1]; p->n[2] = n[2]; }
    else { p->n[0] = 0; p->n[1] = 1; p->n[2] = 0; }
    p->u = u; p->v = v;
    p->c[0] = (uint8_t)COL_R(col); p->c[1] = (uint8_t)COL_G(col); p->c[2] = (uint8_t)COL_B(col);
    p->glow = 0;
    return m->nv++;
}

void mesh_tri(Mesh *m, int a, int b, int c)
{
    if (m->ni + 3 > m->icap) {
        int cap = m->icap ? m->icap * 2 : 192;
        uint16_t *ni = realloc(m->idx, sizeof(uint16_t) * cap);
        if (!ni) return;
        m->idx = ni;
        m->icap = cap;
    }
    m->idx[m->ni++] = (uint16_t)a;
    m->idx[m->ni++] = (uint16_t)b;
    m->idx[m->ni++] = (uint16_t)c;
}

static void sub3(float *o, const float *a, const float *b) { o[0] = a[0] - b[0]; o[1] = a[1] - b[1]; o[2] = a[2] - b[2]; }

void mesh_quad(Mesh *m, const float *p0, const float *p1, const float *p2, const float *p3,
               const float *inside, const float *uv, u32 col)
{
    const float *p[4] = {p0, p1, p2, p3};
    float e1[3], e2[3], n[3];
    sub3(e1, p2, p0);
    sub3(e2, p3, p1);
    v3_cross(n, e1, e2);
    /* (p2-p0) x (p3-p1) points out of the front for anticlockwise corners */
    int flip = 0;
    if (inside) {
        float c[3] = {(p0[0] + p1[0] + p2[0] + p3[0]) * 0.25f - inside[0], (p0[1] + p1[1] + p2[1] + p3[1]) * 0.25f - inside[1],
                      (p0[2] + p1[2] + p2[2] + p3[2]) * 0.25f - inside[2]};
        if (v3_dot(n, c) < 0) flip = 1;
    }
    if (flip) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
    float len = sqrtf(v3_dot(n, n));
    if (len < 1e-9f) return;
    n[0] /= len; n[1] /= len; n[2] /= len;
    static const float duv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    if (!uv) uv = duv;
    int i0 = mesh_vert(m, p[0][0], p[0][1], p[0][2], n, uv[0], uv[1], col);
    for (int k = 1; k < 4; k++) mesh_vert(m, p[k][0], p[k][1], p[k][2], n, uv[k * 2], uv[k * 2 + 1], col);
    /* the renderer's front side: (b-a) x (c-a) points toward the viewer */
    float t1[3], t2[3], tn[3];
    sub3(t1, p1, p0);
    sub3(t2, p2, p0);
    v3_cross(tn, t1, t2);
    int same = v3_dot(tn, n) > 0;
    if (same) { mesh_tri(m, i0, i0 + 1, i0 + 2); mesh_tri(m, i0, i0 + 2, i0 + 3); }
    else { mesh_tri(m, i0, i0 + 2, i0 + 1); mesh_tri(m, i0, i0 + 3, i0 + 2); }
}

void mesh_tri3(Mesh *m, const float *p0, const float *p1, const float *p2, const float *inside, u32 col)
{
    float e1[3], e2[3], n[3];
    sub3(e1, p1, p0);
    sub3(e2, p2, p0);
    v3_cross(n, e1, e2);
    int flip = 0;
    if (inside) {
        float c[3] = {(p0[0] + p1[0] + p2[0]) / 3 - inside[0], (p0[1] + p1[1] + p2[1]) / 3 - inside[1], (p0[2] + p1[2] + p2[2]) / 3 - inside[2]};
        if (v3_dot(n, c) < 0) flip = 1;
    }
    float len = sqrtf(v3_dot(n, n));
    if (len < 1e-9f) return;
    if (flip) len = -len;
    n[0] /= len; n[1] /= len; n[2] /= len;
    int i0 = mesh_vert(m, p0[0], p0[1], p0[2], n, 0, 0, col);
    mesh_vert(m, p1[0], p1[1], p1[2], n, 1, 0, col);
    mesh_vert(m, p2[0], p2[1], p2[2], n, 0, 1, col);
    if (flip) mesh_tri(m, i0, i0 + 2, i0 + 1);
    else mesh_tri(m, i0, i0 + 1, i0 + 2);
}

void mesh_box(Mesh *m, float cx, float cy, float cz, float hx, float hy, float hz, u32 col)
{
    float pts[4][3] = {{cx - hx, cy - hy, cz - hz}, {cx + hx, cy - hy, cz - hz}, {cx + hx, cy - hy, cz + hz}, {cx - hx, cy - hy, cz + hz}};
    float off[3] = {0, hy * 2, 0};
    mesh_slab(m, pts, off, col);
}

void mesh_slab(Mesh *m, const float pts[4][3], const float *off, u32 col)
{
    float top[4][3], mid[3] = {0, 0, 0};
    for (int k = 0; k < 4; k++)
        for (int i = 0; i < 3; i++) {
            top[k][i] = pts[k][i] + off[i];
            mid[i] += (pts[k][i] + top[k][i]) * 0.125f;
        }
    mesh_quad(m, pts[0], pts[1], pts[2], pts[3], mid, NULL, col);
    mesh_quad(m, top[0], top[1], top[2], top[3], mid, NULL, col);
    for (int k = 0; k < 4; k++) {
        int j = (k + 1) & 3;
        mesh_quad(m, pts[k], pts[j], top[j], top[k], mid, NULL, col);
    }
}

void mesh_tube(Mesh *m, int rings, const float *z, const float *y, const float *rx, const float *ry,
               int sides, float xoff, u32 col, const u32 *cols, int close_ends)
{
    for (int i = 0; i + 1 < rings; i++) {
        float in[3] = {xoff, (y[i] + y[i + 1]) * 0.5f, (z[i] + z[i + 1]) * 0.5f};
        for (int k = 0; k < sides; k++) {
            float a0 = (k + 0.5f) / sides * 6.2831853f, a1 = (k + 1.5f) / sides * 6.2831853f;
            float p0[3] = {xoff + cosf(a0) * rx[i], y[i] + sinf(a0) * ry[i], z[i]};
            float p1[3] = {xoff + cosf(a1) * rx[i], y[i] + sinf(a1) * ry[i], z[i]};
            float p2[3] = {xoff + cosf(a1) * rx[i + 1], y[i + 1] + sinf(a1) * ry[i + 1], z[i + 1]};
            float p3[3] = {xoff + cosf(a0) * rx[i + 1], y[i + 1] + sinf(a0) * ry[i + 1], z[i + 1]};
            u32 c = cols ? cols[i * sides + k] : col;
            if (rx[i] < 1e-4f && rx[i + 1] < 1e-4f) continue;
            if (rx[i] < 1e-4f) mesh_tri3(m, p0, p2, p3, in, c);
            else if (rx[i + 1] < 1e-4f) mesh_tri3(m, p0, p1, p2, in, c);
            else mesh_quad(m, p0, p1, p2, p3, in, NULL, c);
        }
    }
    if (close_ends) {
        for (int e = 0; e < 2; e++) {
            int i = e ? rings - 1 : 0;
            if (rx[i] < 1e-4f) continue;
            float in[3] = {xoff, y[i], e ? z[i] - 1 : z[i] + 1};
            float c0[3] = {xoff, y[i], z[i]};
            for (int k = 0; k < sides; k++) {
                float a0 = (k + 0.5f) / sides * 6.2831853f, a1 = (k + 1.5f) / sides * 6.2831853f;
                float p0[3] = {xoff + cosf(a0) * rx[i], y[i] + sinf(a0) * ry[i], z[i]};
                float p1[3] = {xoff + cosf(a1) * rx[i], y[i] + sinf(a1) * ry[i], z[i]};
                u32 c = cols ? cols[(e ? rings - 2 : 0) * sides + k] : col;
                mesh_tri3(m, c0, p0, p1, in, c);
            }
        }
    }
}

void mesh_glow_last(Mesh *m, int n)
{
    for (int i = m->nv - n; i < m->nv; i++)
        if (i >= 0) m->v[i].glow = 1;
}

void xf_identity(Xform *x)
{
    memset(x, 0, sizeof *x);
    x->rot[0] = 1;
    x->rot[4] = 1;
    x->rot[8] = 1;
}

void xf_mul(Xform *out, const Xform *p, const Xform *c)
{
    Xform o;
    const float *R = p->rot, *U = p->rot + 3, *F = p->rot + 6;
    for (int a = 0; a < 3; a++) {
        const float *v = c->rot + a * 3;
        for (int i = 0; i < 3; i++) o.rot[a * 3 + i] = R[i] * v[0] + U[i] * v[1] + F[i] * v[2];
    }
    o.x = p->x + R[0] * c->x + U[0] * c->y + F[0] * c->z;
    o.y = p->y + R[1] * c->x + U[1] * c->y + F[1] * c->z;
    o.z = p->z + R[2] * c->x + U[2] * c->y + F[2] * c->z;
    *out = o;
}

void xf_local(Xform *out, const Xform *parent, float px, float py, float pz, int axis, float angle)
{
    Xform c;
    xf_identity(&c);
    float cs = cosf(angle), sn = sinf(angle);
    if (axis == 0) {        /* about right: + tips forward up */
        c.rot[3] = 0; c.rot[4] = cs; c.rot[5] = -sn;
        c.rot[6] = 0; c.rot[7] = sn; c.rot[8] = cs;
    } else if (axis == 1) { /* about up: + turns forward to the right */
        c.rot[0] = cs; c.rot[1] = 0; c.rot[2] = -sn;
        c.rot[6] = sn; c.rot[7] = 0; c.rot[8] = cs;
    } else {                /* about forward: + turns up to the right */
        c.rot[0] = cs; c.rot[1] = -sn; c.rot[2] = 0;
        c.rot[3] = sn; c.rot[4] = cs; c.rot[5] = 0;
    }
    /* rotate about the pivot: offset = pivot - R * pivot */
    c.x = px - (c.rot[0] * px + c.rot[3] * py + c.rot[6] * pz);
    c.y = py - (c.rot[1] * px + c.rot[4] * py + c.rot[7] * pz);
    c.z = pz - (c.rot[2] * px + c.rot[5] * py + c.rot[8] * pz);
    xf_mul(out, parent, &c);
}

#ifdef WARTHOG_PC
#define MESH_MAX_VERTS 65535   /* the PC's finer A-10 parts have up to about 16,000 corners */
#else
#define MESH_MAX_VERTS 8192
#endif
static R3DVert g_dv[MESH_MAX_VERTS];

void mesh_draw_ex(const Mesh *m, const Xform *xf, const R3DTex *tex, int flags, float bright)
{
    if (!m->nv || !m->ni) return;
    const float *R = xf->rot, *U = xf->rot + 3, *F = xf->rot + 6;
    int nv = m->nv < MESH_MAX_VERTS ? m->nv : MESH_MAX_VERTS;
    int textured = flags & R3D_TEX;
    /* the sun in the model's own frame: lighting a corner is then one short dot product, the same
       shading as scene_shade() without turning every normal into the world first */
    float sl[3] = {R[0] * SL.sun[0] + R[1] * SL.sun[1] + R[2] * SL.sun[2],
                   U[0] * SL.sun[0] + U[1] * SL.sun[1] + U[2] * SL.sun[2],
                   F[0] * SL.sun[0] + F[1] * SL.sun[1] + F[2] * SL.sun[2]};
    for (int i = 0; i < nv; i++) {
        const MVert *s = &m->v[i];
        R3DVert *d = &g_dv[i];
        d->x = s->p[0]; d->y = s->p[1]; d->z = s->p[2];
        d->u = s->u; d->v = s->v; d->a = 255;
        if (s->glow) {
            d->r = s->c[0]; d->g = s->c[1]; d->b = s->c[2];
        } else {
            float sun = s->n[0] * sl[0] + s->n[1] * sl[1] + s->n[2] * sl[2];
            float k = SL.amb + SL.dif * (sun > 0 ? sun : 0);
            int rr = (int)(s->c[0] * k * SL.tr), gg = (int)(s->c[1] * k * SL.tg), bb = (int)(s->c[2] * k * SL.tb);
            d->r = (uint8_t)(rr > 255 ? 255 : rr); d->g = (uint8_t)(gg > 255 ? 255 : gg); d->b = (uint8_t)(bb > 255 ? 255 : bb);
        }
        if (bright != 1.0f) {
            int r = (int)(d->r * bright), g = (int)(d->g * bright), b = (int)(d->b * bright);
            d->r = (uint8_t)(r > 255 ? 255 : r); d->g = (uint8_t)(g > 255 ? 255 : g); d->b = (uint8_t)(b > 255 ? 255 : b);
        }
        if (textured && !s->glow) {
            /* textures use 128 as "as is" */
            d->r >>= 1; d->g >>= 1; d->b >>= 1;
        }
    }
    r3d_set_model(xf->x, xf->y, xf->z, xf->rot, 1.0f);
    /* only triangles whose corners are all in range */
    if (m->nv <= MESH_MAX_VERTS) {
        r3d_draw(g_dv, nv, m->idx, m->ni / 3, tex, flags);
    } else {
        for (int t = 0; t < m->ni; t += 3)
            if (m->idx[t] < MESH_MAX_VERTS && m->idx[t + 1] < MESH_MAX_VERTS && m->idx[t + 2] < MESH_MAX_VERTS)
                r3d_tri(&g_dv[m->idx[t]], &g_dv[m->idx[t + 1]], &g_dv[m->idx[t + 2]], tex, flags);
    }
}

void mesh_draw(const Mesh *m, const Xform *xf) { mesh_draw_ex(m, xf, m->tex, m->flags, 1.0f); }
