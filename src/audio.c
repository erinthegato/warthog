/* audio.c - loads the game's sounds and mixes them.
 *
 * Every sound effect is decoded once at start-up into memory (mono, 16-bit).
 * Looping sounds (engines, wind, rain...) always have their own slot; the game says how
 * loud and how fast each should play every frame, and the mixer slides smoothly to that.
 * One-shot sounds (gear, touchdown...) get a free voice from a small pool.
 * The title music is decoded a little at a time while it plays, so it uses little memory.
 * Sounds play faster or slower by stepping through the samples at a different rate,
 * which is how the engine note rises when you add power. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio.h"
#include "platform.h"

/* stb_vorbis by Sean Barrett (public domain) decodes the .ogg files */
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-value"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wpragmas"
#endif
#include "stb_vorbis.c"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

static const char *NAMES[SND_COUNT] = {
    "engine", "engine_ext", "apu", "wind", "rain", "cabin", "airfield", "stall", "gun", "car",
    "rush", "gear_air", "hydraulic", "radio", "scrape", "rotor", "mig", "growl", "tone", "pump",
    "voice_calm", "voice_urgent", "voice_deep", "ah_rotor", "chaingun",
    "thunder", "gear", "touchdown", "crash", "footstep",
    "click_toggle", "click_button", "click_knob",
    "flaps", "canopy", "eng_start", "eng_stop", "ap_off",
    "caution", "v_stall", "v_pull_up", "v_low_fuel", "v_engine_out",
    "gun_hit", "rocket", "missile", "release", "explosion",
    "speed_brake", "gear_lock", "radio_on", "radio_off",
    "eject", "chute", "hellfire",
};

typedef struct {
    int16_t *data;
    int len, rate;
    int loop_start;     /* where a loop jumps back to */
} Sound;

typedef struct {
    int id;             /* -1 = free */
    double pos;
    float vol, step;
} Voice;

#define MAX_VOICES 12

static Sound snd[SND_COUNT];
static Voice voices[MAX_VOICES];
/* tone: 1 = as recorded, lower = duller (a low-pass filter, e.g. the engines through a closed canopy);
 * lp1 and lp2 are the filter's two stages */
static struct { float want, vol, want_pitch, pitch; double pos; float want_tone, tone, lp1, lp2; } loops[SND_NUM_LOOPS];
static float fx_vol = 0.8f, mus_vol = 0.6f;
static int ready;

/* music: decoded bit by bit */
static stb_vorbis *music;
static int music_rate = 44100;
static volatile int music_on;
static float music_fade;
static int16_t mbuf[2048 * 2];
static int mbuf_len, mbuf_at;
static float m_prev[2], m_cur[2];
static double m_pos;

static void make_loop(Sound *s)
{
    /* blend the end into the start so the loop has no click */
    int n = s->rate / 8;
    if (n > s->len / 4) n = s->len / 4;
    if (n < 1) return;
    for (int i = 0; i < n; i++) {
        float t = (float)i / n;
        int j = s->len - n + i;
        s->data[j] = (int16_t)(s->data[j] * (1 - t) + s->data[i] * t);
    }
    s->loop_start = n;
}

/* voice clips: snd/<name>.ogg, decoded when first asked for, each slot kept for the whole game */
#define MAX_CLIPS 200
static struct { char name[48]; Sound s; } clips[MAX_CLIPS];
static int clip_ask[MAX_CLIPS], clip_n;

static int clip_load(const char *name)
{
    for (int k = 0; k < clip_n; k++) if (strcmp(clips[k].name, name) == 0) return k;
    if (clip_n >= MAX_CLIPS || strlen(name) >= sizeof clips[0].name) return -1;
    char p[256];
    snprintf(p, sizeof p, "%ssnd/%s.ogg", plat_asset_dir(), name);
    int ch = 0, rate = 0;
    short *out = NULL;
    int n = stb_vorbis_decode_filename(p, &ch, &rate, &out);
    if (n <= 0 || !out || ch < 1) { free(out); return -1; }
    if (ch > 1) {
        for (int k = 0; k < n; k++) {
            int sum = 0;
            for (int c = 0; c < ch; c++) sum += out[k * ch + c];
            out[k] = (short)(sum / ch);
        }
    }
    int i = clip_n++;
    snprintf(clips[i].name, sizeof clips[i].name, "%s", name);
    clips[i].s.data = out;
    clips[i].s.len = n;
    clips[i].s.rate = rate;
    return i;
}

static int load(int id)
{
    char p[256];
    snprintf(p, sizeof p, "%ssnd/%s.ogg", plat_asset_dir(), NAMES[id]);
    int ch = 0, rate = 0;
    short *out = NULL;
    int n = stb_vorbis_decode_filename(p, &ch, &rate, &out);
    if (n <= 0 || !out || ch < 1) { free(out); return 0; }
    if (ch > 1) {
        for (int i = 0; i < n; i++) {
            int sum = 0;
            for (int c = 0; c < ch; c++) sum += out[i * ch + c];
            out[i] = (short)(sum / ch);
        }
    }
    Sound s;
    memset(&s, 0, sizeof s);
    s.data = out;
    s.len = n;
    s.rate = rate;
    if (id < SND_NUM_LOOPS) make_loop(&s);
    /* the sound mixer may be playing already: hand it over whole */
    plat_audio_lock();
    snd[id] = s;
    plat_audio_unlock();
    return 1;
}

/* decoding every sound takes the Vita a second or more, so it happens while the title is up */
static volatile int g_loaded;
static void load_all(void *user)
{
    (void)user;
    for (int i = 0; i < SND_COUNT; i++) load(i);
    g_loaded = 1;
}
int audio_ready(void) { return g_loaded; }

int audio_init(void)
{
    if (ready) return 0;
    int count = 0;
    for (int i = 0; i < MAX_VOICES; i++) voices[i].id = -1;
    for (int i = 0; i < SND_NUM_LOOPS; i++) { loops[i].pitch = loops[i].want_pitch = 1; loops[i].tone = loops[i].want_tone = 1; }
    char p[256];
    snprintf(p, sizeof p, "%ssnd/music_title.ogg", plat_asset_dir());
    int err = 0;
    music = stb_vorbis_open_filename(p, &err, NULL);
    if (music) {
        stb_vorbis_info info = stb_vorbis_get_info(music);
        music_rate = (int)info.sample_rate;
        count++;
    }
    ready = 1;
    plat_thread(load_all, NULL);
    return count;
}

void audio_loop(int id, float vol, float pitch)
{
    if (id < 0 || id >= SND_NUM_LOOPS) return;
    if (vol < 0) vol = 0;
    if (pitch < 0.25f) pitch = 0.25f;
    if (pitch > 3) pitch = 3;
    plat_audio_lock();
    loops[id].want = vol;
    loops[id].want_pitch = pitch;
    plat_audio_unlock();
}

static int play_count[SND_COUNT];

void audio_loop_tone(int id, float tone)
{
    if (id < 0 || id >= SND_NUM_LOOPS) return;
    tone = tone < 0 ? 0 : tone > 1 ? 1 : tone;
    plat_audio_lock();
    loops[id].want_tone = tone;
    plat_audio_unlock();
}

float audio_loop_pitch(int id) { return id >= 0 && id < SND_NUM_LOOPS ? loops[id].want_pitch : 1; }
float audio_loop_level(int id) { return id >= 0 && id < SND_NUM_LOOPS ? loops[id].want : 0; }
int audio_play_count(int id) { return id >= 0 && id < SND_COUNT ? play_count[id] : 0; }

void audio_play(int id, float vol, float pitch)
{
    if (id < SND_NUM_LOOPS || id >= SND_COUNT || !snd[id].data || vol <= 0) return;
    play_count[id]++;
    plat_audio_lock();
    int best = 0;
    double far = -1;
    for (int i = 0; i < MAX_VOICES; i++) {
        if (voices[i].id == -1) { best = i; break; }
        /* all busy: take over the one that has played the longest (clips have negative ids too) */
        double lim = voices[i].id <= -2 ? clips[-voices[i].id - 2].s.len : snd[voices[i].id].len;
        double done = lim > 0 ? voices[i].pos / lim : 0;
        if (done > far) { far = done; best = i; }
    }
    voices[best].id = id;
    voices[best].pos = 0;
    voices[best].vol = vol;
    voices[best].step = (float)snd[id].rate / AUDIO_RATE * pitch;
    plat_audio_unlock();
}

static int play_clip(int slot, float vol)
{
    if (slot < 0 || slot >= clip_n || !clips[slot].s.data || vol <= 0) return 0;
    if (ready) clip_ask[slot]++;   /* calls before audio_init() are only the table being filled */
    plat_audio_lock();
    int best = 0;
    double far = -1;
    for (int i = 0; i < MAX_VOICES; i++) {
        if (voices[i].id == -1) { best = i; break; }
        double lim = voices[i].id <= -2 ? clips[-voices[i].id - 2].s.len : snd[voices[i].id].len;
        double done = lim > 0 ? voices[i].pos / lim : 0;
        if (done > far) { far = done; best = i; }
    }
    voices[best].id = -(slot + 2);   /* negative ids are voice clips: -(slot + 2) */
    voices[best].pos = 0;
    voices[best].vol = vol;
    voices[best].step = (float)clips[slot].s.rate / AUDIO_RATE;
    plat_audio_unlock();
    return 1;
}

int audio_clip_play(const char *name, float vol)
{
    if (!name || !name[0]) return 0;
    int i;
    for (i = 0; i < clip_n; i++) if (strcmp(clips[i].name, name) == 0) break;
    if (i >= clip_n) i = clip_load(name);
    return play_clip(i, vol);
}

void audio_clip(const char *name, float vol) { audio_clip_play(name, vol); }

int audio_clip_count(const char *name)
{
    for (int i = 0; i < clip_n; i++) if (strcmp(clips[i].name, name) == 0) return clip_ask[i];
    return 0;
}

void audio_music(int on) { music_on = on; }

void audio_volumes(float effects, float mus)
{
    fx_vol = effects < 0 ? 0 : effects > 1 ? 1 : effects;
    mus_vol = mus < 0 ? 0 : mus > 1 ? 1 : mus;
}

static inline float sample(const Sound *s, double pos, int loop)
{
    int i = (int)pos;
    float f = (float)(pos - i);
    float a = s->data[i];
    float b = i + 1 < s->len ? s->data[i + 1] : loop ? s->data[s->loop_start] : 0;
    return a + (b - a) * f;
}

static int music_next(float *lr)
{
    if (mbuf_at >= mbuf_len) {
        mbuf_len = stb_vorbis_get_samples_short_interleaved(music, 2, mbuf, 2048 * 2);
        mbuf_at = 0;
        if (mbuf_len <= 0) {
            /* end of the song: start again */
            stb_vorbis_seek_start(music);
            mbuf_len = stb_vorbis_get_samples_short_interleaved(music, 2, mbuf, 2048 * 2);
            if (mbuf_len <= 0) { mbuf_len = 0; return 0; }
        }
    }
    lr[0] = mbuf[mbuf_at * 2];
    lr[1] = mbuf[mbuf_at * 2 + 1];
    mbuf_at++;
    return 1;
}

static inline int16_t to16(float x)
{
    /* soft limit so loud moments squash instead of crackling */
    float ax = fabsf(x);
    if (ax > 0.8f) {
        float y = 0.8f + 0.2f * tanhf((ax - 0.8f) / 0.2f);
        x = x < 0 ? -y : y;
    }
    int v = (int)(x * 32767.0f);
    if (v > 32767) v = 32767;
    if (v < -32768) v = -32768;
    return (int16_t)v;
}

#define BLOCK 256

void audio_mix(int16_t *out, int frames)
{
    static float mono[BLOCK], ml[BLOCK], mr[BLOCK];
    if (!ready) { memset(out, 0, frames * 4); return; }
    while (frames > 0) {
        int n = frames > BLOCK ? BLOCK : frames;
        memset(mono, 0, sizeof mono);
        memset(ml, 0, sizeof ml);
        memset(mr, 0, sizeof mr);

        plat_audio_lock();
        float blk = (float)n / AUDIO_RATE;
        /* loops: slide toward what the game asked for */
        for (int l = 0; l < SND_NUM_LOOPS; l++) {
            Sound *s = &snd[l];
            float v0 = loops[l].vol;
            /* the gun starts and stops at once, like the real one; the others ease in and out */
            float k = fminf(1.0f, blk * (l == SND_GUN ? 40.0f : 6.0f));
            float v1 = v0 + (loops[l].want - v0) * k;
            loops[l].pitch += (loops[l].want_pitch - loops[l].pitch) * fminf(1.0f, blk * 10.0f);   /* quick enough for a Doppler sweep */
            loops[l].vol = v1;
            if (!s->data || (v0 < 0.0005f && v1 < 0.0005f)) continue;
            double step = (double)s->rate / AUDIO_RATE * loops[l].pitch;
            double pos = loops[l].pos;
            float t0 = loops[l].tone;
            loops[l].tone += (loops[l].want_tone - t0) * fminf(1.0f, blk * 8.0f);
            if (t0 > 0.999f && loops[l].tone > 0.999f) {
                for (int i = 0; i < n; i++) {
                    float v = (v0 + (v1 - v0) * i / n) * (1.0f / 32768.0f);
                    mono[i] += sample(s, pos, 1) * v;
                    pos += step;
                    if (pos >= s->len) pos = s->loop_start + (pos - s->len);
                }
                loops[l].lp1 = loops[l].lp2 = 0;
            } else {
                /* two one-pole low-pass stages: tone 1 lets nearly everything through (20 kHz),
                 * tone 0 keeps only what is under about 500 Hz. One coefficient per block is plenty. */
                float fc = 500.0f * powf(40.0f, 0.5f * (t0 + loops[l].tone));
                float a = 1.0f - expf(-6.2832f * fc / AUDIO_RATE);
                float y1 = loops[l].lp1, y2 = loops[l].lp2;
                for (int i = 0; i < n; i++) {
                    float v = (v0 + (v1 - v0) * i / n) * (1.0f / 32768.0f);
                    float x = sample(s, pos, 1) * v;
                    y1 += a * (x - y1);
                    y2 += a * (y1 - y2);
                    mono[i] += y2;
                    pos += step;
                    if (pos >= s->len) pos = s->loop_start + (pos - s->len);
                }
                loops[l].lp1 = y1; loops[l].lp2 = y2;
            }
            loops[l].pos = pos;
        }
        /* one-shots */
        for (int vi = 0; vi < MAX_VOICES; vi++) {
            Voice *v = &voices[vi];
            if (v->id == -1) continue;
            Sound *s = v->id <= -2 ? &clips[-v->id - 2].s : &snd[v->id];
            float g = v->vol * (1.0f / 32768.0f);
            for (int i = 0; i < n; i++) {
                if (v->pos >= s->len - 1) { v->id = -1; break; }
                mono[i] += sample(s, v->pos, 0) * g;
                v->pos += v->step;
            }
        }
        float fv = fx_vol, mv = mus_vol;
        plat_audio_unlock();

        /* music: only this thread touches it */
        float target = music_on ? 1.0f : 0.0f;
        if (music && (music_fade > 0 || target > 0)) {
            double step = (double)music_rate / AUDIO_RATE;
            for (int i = 0; i < n; i++) {
                music_fade += (target - music_fade) * (1.0f / (AUDIO_RATE * 0.3f));
                if (target > 0 && music_fade > 0.999f) music_fade = 1;
                m_pos += step;
                while (m_pos >= 1) {
                    m_prev[0] = m_cur[0]; m_prev[1] = m_cur[1];
                    if (!music_next(m_cur)) { m_cur[0] = m_cur[1] = 0; }
                    m_pos -= 1;
                }
                float f = (float)m_pos;
                float g = music_fade * mv * (1.0f / 32768.0f);
                ml[i] = (m_prev[0] + (m_cur[0] - m_prev[0]) * f) * g;
                mr[i] = (m_prev[1] + (m_cur[1] - m_prev[1]) * f) * g;
            }
            if (target == 0 && music_fade < 0.001f) music_fade = 0;
        }

        for (int i = 0; i < n; i++) {
            float m = mono[i] * fv;
            out[i * 2] = to16(m + ml[i]);
            out[i * 2 + 1] = to16(m + mr[i]);
        }
        out += n * 2;
        frames -= n;
    }
}
