/* noise.h - repeatable "random" numbers so the endless world looks the same every visit */
#ifndef NOISE_H
#define NOISE_H

#include <math.h>
#include <stdint.h>

static inline uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

static inline uint32_t hash2(uint32_t a, uint32_t b) { return hash32(a ^ hash32(b + 0x9e3779b9U)); }

/* 0..1 from a 64-bit cell number, a seed and a "salt" */
static inline float hashf(int64_t cell, uint32_t salt)
{
    uint32_t h = hash2((uint32_t)cell ^ hash32((uint32_t)(cell >> 32) + 77u), salt);
    return (h >> 8) * (1.0f / 16777216.0f);
}

static inline double smooth01(double t) { return t * t * (3 - 2 * t); }

static inline double smoothstep(double e0, double e1, double x)
{
    double t = (x - e0) / (e1 - e0);
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return t * t * (3 - 2 * t);
}

/* smooth value noise, about -1..1 */
static inline double vnoise(double x, uint32_t seed)
{
    double fl = floor(x);
    int64_t i = (int64_t)fl;
    double f = x - fl;
    double a = hashf(i, seed) * 2.0 - 1.0;
    double b = hashf(i + 1, seed) * 2.0 - 1.0;
    return a + (b - a) * smooth01(f);
}

/* several layers of noise added together: big shapes plus small detail */
static inline double fbm(double x, uint32_t seed, int octaves)
{
    double sum = 0, amp = 0.5, norm = 0;
    for (int o = 0; o < octaves; o++) {
        sum += vnoise(x, seed + (uint32_t)o * 1013u) * amp;
        norm += amp;
        x = x * 2.03 + 17.17;
        amp *= 0.5;
    }
    return sum / norm;
}

/* sharp mountain ridges, 0..1 */
static inline double ridge(double x, uint32_t seed, int octaves)
{
    double sum = 0, amp = 0.5, norm = 0;
    for (int o = 0; o < octaves; o++) {
        double n = 1.0 - fabs(vnoise(x, seed + (uint32_t)o * 7919u));
        sum += n * n * amp;
        norm += amp;
        x = x * 2.11 + 3.3;
        amp *= 0.5;
    }
    return sum / norm;
}

/* ---- 2D versions, for the map seen from above ---- */

static inline float hash2i(int32_t ix, int32_t iz, uint32_t seed)
{
    uint32_t h = hash32((uint32_t)ix * 0x8da6b343u ^ hash32((uint32_t)iz * 0xd8163841u + seed));
    return (h >> 8) * (1.0f / 16777216.0f);
}

/* smooth value noise on a square grid, about -1..1 */
static inline double vnoise2(double x, double z, uint32_t seed)
{
    double fx = floor(x), fz = floor(z);
    int32_t ix = (int32_t)(int64_t)fx, iz = (int32_t)(int64_t)fz;
    double tx = smooth01(x - fx), tz = smooth01(z - fz);
    double a = hash2i(ix, iz, seed), b = hash2i(ix + 1, iz, seed);
    double c = hash2i(ix, iz + 1, seed), d = hash2i(ix + 1, iz + 1, seed);
    double ab = a + (b - a) * tx, cd = c + (d - c) * tx;
    return (ab + (cd - ab) * tz) * 2.0 - 1.0;
}

static inline double fbm2(double x, double z, uint32_t seed, int octaves)
{
    double sum = 0, amp = 0.5, norm = 0;
    for (int o = 0; o < octaves; o++) {
        sum += vnoise2(x, z, seed + (uint32_t)o * 1013u) * amp;
        norm += amp;
        double nx = x * 1.62 - z * 1.18 + 17.17, nz = x * 1.18 + z * 1.62 - 4.31;  /* turn each layer */
        x = nx; z = nz;
        amp *= 0.5;
    }
    return sum / norm;
}

static inline double ridge2(double x, double z, uint32_t seed, int octaves)
{
    double sum = 0, amp = 0.5, norm = 0;
    for (int o = 0; o < octaves; o++) {
        double n = 1.0 - fabs(vnoise2(x, z, seed + (uint32_t)o * 7919u));
        sum += n * n * amp;
        norm += amp;
        double nx = x * 1.71 - z * 1.07 + 3.3, nz = x * 1.07 + z * 1.71 + 9.1;
        x = nx; z = nz;
        amp *= 0.5;
    }
    return sum / norm;
}

#endif
