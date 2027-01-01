/* testlog.c - the test log for trying the game on a real Vita (see testlog.h) */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "testlog.h"
#include "audio.h"
#include "game.h"
#include "campaign.h"
#include "replay.h"
#include "backswipe.h"

/* the places frames are counted in */
enum { P_MENUS, P_COCKPIT, P_OUTSIDE, P_WEATHER, P_WALK, P_ROOMS, P_DRIVE, P_BOARD, P_REPLAY, P_MAP, P_COUNT };
static const char *PLACE_NAME[P_COUNT] = {
    "Title and menus", "Flying, cockpit view", "Flying, outside view", "Flying in rain or fog",
    "Walking outside", "Inside buildings", "Driving the truck", "Boarding or ejecting", "Watching a replay", "World map",
};

typedef struct {
    int frames;
    double frame_ms, work_ms;    /* sums */
    double pic_ms, hud_ms;       /* the part of work on the 3D picture (or the map) and on the screen */
    float worst_ms;              /* the slowest frame (real time between frames) */
    int over16, over33;          /* frames whose work took longer than 1/60 s and 1/30 s */
} Bin;

static float part_pic, part_hud;   /* this frame's picture and screen times, from testlog_part */

#define MAX_EVENTS 12
static struct {
    double t0;                   /* plat_seconds at game_init */
    float start_s;               /* how long the game took to show its first frame */
    float sounds_s;              /* ... and to finish decoding the sound effects (0 = not yet) */
    double played;               /* seconds since the first frame */
    int frames;
    Bin bin[P_COUNT];
    int place, place_frames;     /* where the last frames were, and for how long */
    float worst_ms;
    int worst_place;
    double worst_at;
    int spikes;                  /* frames over 100 ms (loading something, a hitch) */
    float last_fps;
    double next_write;
    int run;                     /* how many times the game has started with this log */
    char last_run[3][TESTLOG_COLS];   /* how the last run ended, said in words */
    int dumps_at_start;
    char newest_dump[TESTLOG_COLS];
    PlatMem mem_start, mem_low;
    struct { char text[TESTLOG_COLS]; } ev[MAX_EVENTS];
    int nev;
    char last_mode[24];
} L;

static void clock_text(char *b, int n)
{
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    if (tm) strftime(b, n, "%H:%M", tm);
    else snprintf(b, n, "--:--");
}

static void path_of(char *p, int n, const char *name) { snprintf(p, n, "%s%s", plat_data_dir(), name); }

static void mb(char *b, int n, long long bytes)
{
    if (bytes < 0) snprintf(b, n, "?");
    else snprintf(b, n, "%.1f MB", bytes / (1024.0 * 1024.0));
}

void testlog_event(const char *fmt, ...)
{
    char text[TESTLOG_COLS - 8], when[8];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    clock_text(when, sizeof when);
    if (L.nev == MAX_EVENTS) { memmove(&L.ev[0], &L.ev[1], sizeof L.ev[0] * (MAX_EVENTS - 1)); L.nev--; }
    snprintf(L.ev[L.nev++].text, TESTLOG_COLS, "%s %s", when, text);
}

static const char *mode_word(void)
{
    switch (G.mode) {
    case M_TITLE: return "title";
    case M_FLY: return view_in_cockpit() ? "cockpit" : "flying outside";
    case M_WALK: return "walking";
    case M_DRIVE: return "truck";
    case M_BOARD: return "boarding";
    case M_EJECT: return "ejected";
    case M_REPLAY: return "replay";
    case M_PAUSE: return "pause menu";
    case M_BRIEF: return "briefing";
    case M_DEBRIEF: return "debrief";
    case M_WAREND: return "war end screen";
    case M_STORE: return "base exchange";
    case M_TARGETS: return "campaign targets";
    case M_LOADOUT: return "loadout";
    case M_SETTINGS: return "settings";
    case M_CRASH: return "crash screen";
    default: return "a menu";
    }
}

/* the last run, as the state file left it: one line per value */
static void read_last_run(void)
{
    char p[300], line[160];
    path_of(p, sizeof p, "test_state.txt");
    FILE *f = fopen(p, "r");
    L.run = 1;
    snprintf(L.last_run[0], TESTLOG_COLS, "Last run: none written down (first run with the test log).");
    if (!f) return;
    int run = 0, dumps = 0, fps = 0;
    double played = 0;
    char where[40] = "?", ver[24] = "?", clean[8] = "no";
    while (fgets(line, sizeof line, f)) {
        sscanf(line, "run %d", &run);
        sscanf(line, "played %lf", &played);
        sscanf(line, "where %39[^\n]", where);
        sscanf(line, "fps %d", &fps);
        sscanf(line, "dumps %d", &dumps);
        sscanf(line, "version %23s", ver);
        sscanf(line, "quit %7s", clean);
    }
    fclose(f);
    L.run = run + 1;
    snprintf(L.last_run[0], TESTLOG_COLS, "Last run (%s): played %d min %02d s, last seen in %s at %d fps.",
             ver, (int)(played / 60), (int)played % 60, where, fps);
    if (L.dumps_at_start > dumps)
        snprintf(L.last_run[1], TESTLOG_COLS, "It CRASHED: %d new crash dump(s) since then. Newest:", L.dumps_at_start - dumps);
    else if (strcmp(clean, "yes") == 0)
        snprintf(L.last_run[1], TESTLOG_COLS, "It ended at the title screen (Save and quit), no new crash dumps.");
    else
        snprintf(L.last_run[1], TESTLOG_COLS, "No new crash dumps, so it was most likely closed with the PS button.");
    if (L.dumps_at_start > dumps) snprintf(L.last_run[2], TESTLOG_COLS, "  %s", L.newest_dump);
}

void testlog_init(void)
{
    memset(&L, 0, sizeof L);
    L.t0 = plat_seconds();
    L.place = -1;
    plat_make_data_dir();
    L.dumps_at_start = plat_crash_dumps(L.newest_dump, sizeof L.newest_dump);
    read_last_run();
    /* keep the last run's log beside the new one */
    char a[300], b[300];
    path_of(a, sizeof a, "test_log.txt");
    path_of(b, sizeof b, "test_log_prev.txt");
    remove(b);
    rename(a, b);
    plat_memory(&L.mem_start);
    L.mem_low = L.mem_start;
    testlog_event("Game started (version %s, run %d)", GAME_VERSION, L.run);
}

static int place_now(void)
{
    switch (G.mode) {
    case M_FLY:
    case M_CABIN: {
        float w = env_rain(&G.env, G.ac.x, G.ac.z), fg = env_fog(&G.env, G.ac.x, G.ac.z);
        if (w > 0.2f || fg > 0.3f) return P_WEATHER;
        return view_in_cockpit() ? P_COCKPIT : P_OUTSIDE;
    }
    case M_WALK: return game_in_building(G.walk_x, G.walk_z) ? P_ROOMS : P_WALK;
    case M_DRIVE: return P_DRIVE;
    case M_BOARD: case M_EJECT: return P_BOARD;
    case M_REPLAY: return P_REPLAY;
    case M_MAP: return P_MAP;
    default: return P_MENUS;
    }
}

static void write_state(int quit)
{
    char p[300];
    path_of(p, sizeof p, "test_state.txt");
    FILE *f = save_open(p);
    if (!f) return;
    fprintf(f, "run %d\nplayed %.0f\nwhere %s\nfps %d\ndumps %d\nversion %s\nquit %s\n",
            L.run, L.played, mode_word(), (int)(L.last_fps + 0.5f), L.dumps_at_start, GAME_VERSION, quit ? "yes" : "no");
    save_close(f, p);
}

void testlog_part(float pic_ms, float hud_ms) { part_pic = pic_ms; part_hud = hud_ms; }

void testlog_frame(float frame_ms, float work_ms)
{
    if (L.frames == 0) {
        L.start_s = (float)(plat_seconds() - L.t0);
        testlog_event("First picture %.1f s after start, 3D drawn by %s", L.start_s, r3d_mode());
        L.next_write = 5;   /* soon, so even a crash at the start leaves a log */
    } else {
        L.played += frame_ms / 1000.0;
    }
    if (L.sounds_s == 0 && audio_ready()) {
        L.sounds_s = (float)(plat_seconds() - L.t0);
        testlog_event("Sounds loaded %.1f s after start", L.sounds_s);
    }
    L.frames++;
    int p = place_now();
    Bin *b = &L.bin[p];
    if (L.frames > 1) {   /* the first frame's time includes the start */
        b->frames++;
        b->frame_ms += frame_ms;
        b->work_ms += work_ms;
        b->pic_ms += part_pic;
        b->hud_ms += part_hud;
        if (frame_ms > b->worst_ms) b->worst_ms = frame_ms;
        if (work_ms > 16.7f) b->over16++;
        if (work_ms > 33.4f) b->over33++;
        if (frame_ms > L.worst_ms) { L.worst_ms = frame_ms; L.worst_place = p; L.worst_at = L.played; }
        if (frame_ms > 100 && L.spikes++ < 30 && p != P_MENUS) testlog_event("Slow frame: %.0f ms (%s)", frame_ms, PLACE_NAME[p]);
    }
    if (p != L.place) {
        L.place_frames++;
        if (L.place_frames > 240) {   /* a new place for 4 s or more */
            testlog_event("Now: %s", PLACE_NAME[p]);
            L.place = p;
            L.place_frames = 0;
        }
    } else L.place_frames = 0;
    /* things worth a line of their own */
    static int camp_was, crash_was;
    if (CAMP.state != camp_was) {
        static const char *what[] = {"Sortie over", "Sortie started", "Sortie done, flying home", "Sortie failed", "Sortie lost, flying home"};
        if (CAMP.state >= 0 && CAMP.state <= CS_LOST)
            testlog_event("%s: %s", what[CAMP.state], campaign_type_name(CAMP.m.type));
        camp_was = CAMP.state;
    }
    if (G.ac.crashed != crash_was) {
        if (G.ac.crashed == CRASH_DEAD) testlog_event("The jet crashed");
        else if (G.ac.crashed == CRASH_SLIDE) testlog_event("Belly landing");
        crash_was = G.ac.crashed;
    }
    part_pic = part_hud = 0;
    if (G.fps > 0) L.last_fps = G.fps;
    if (L.played >= L.next_write) {
        L.next_write = L.played + 15;
        testlog_write();
    }
    /* entering the title screen counts as quitting properly */
    static int was_title;
    int title = G.mode == M_TITLE;
    if (title && !was_title && L.frames > 1) write_state(1);
    was_title = title;
}

int testlog_lines(char out[][TESTLOG_COLS], int max)
{
    int n = 0;
    char when[8], a[24], b[24], c[24], d[24], e[24];
#define LINE(...) do { if (n < max) snprintf(out[n++], TESTLOG_COLS, __VA_ARGS__); } while (0)
    clock_text(when, sizeof when);
    LINE("Warthog %s test log, run %d, written %s. Played %d min %02d s.", GAME_VERSION, L.run, when,
         (int)(L.played / 60), (int)L.played % 60);
    for (int i = 0; i < 3; i++) if (L.last_run[i][0]) LINE("%s", L.last_run[i]);
    LINE("Crash dumps on the memory card: %d. 3D drawn by: %s. Start-up: %.1f s, sounds %.1f s.", L.dumps_at_start, r3d_mode(), L.start_s, L.sounds_s);
    PlatMem m;
    plat_memory(&m);
    if (m.free_user >= 0 && m.free_user < L.mem_low.free_user) L.mem_low.free_user = m.free_user;
    if (m.free_cdram >= 0 && m.free_cdram < L.mem_low.free_cdram) L.mem_low.free_cdram = m.free_cdram;
    mb(a, sizeof a, m.heap_used); mb(b, sizeof b, m.heap_peak); mb(c, sizeof c, m.heap_size);
    LINE("Memory: game heap %s in use, most %s, of %s.", a, b, c);
    mb(a, sizeof a, m.free_user); mb(b, sizeof b, L.mem_low.free_user); mb(d, sizeof d, m.free_cdram); mb(e, sizeof e, m.free_phycont);
    LINE("Free: system %s (lowest %s), graphics %s, joined %s.", a, b, d, e);
    LINE("Frames (work = time the Vita spends on a frame; under 16.7 ms can run 60 fps):");
    LINE("  Place\tframes\tfps\twork ms\tworst ms\tover 16.7\tover 33");
    for (int p = 0; p < P_COUNT; p++) {
        const Bin *bn = &L.bin[p];
        if (!bn->frames) continue;
        float fps = bn->frame_ms > 0 ? 1000.0f * bn->frames / (float)bn->frame_ms : 0;
        LINE("  %s\t%d\t%.0f\t%.1f\t%.0f\t%d%%\t%d%%", PLACE_NAME[p], bn->frames, fps, bn->work_ms / bn->frames, bn->worst_ms,
             bn->over16 * 100 / bn->frames, bn->over33 * 100 / bn->frames);
    }
    {   /* where the work went: picture (3D or the map) / screen (HUD, menus) / other (game logic) */
        static const char *short_name[P_COUNT] = {"Menus", "Cockpit", "Outside", "Weather", "Walking", "Rooms", "Truck", "Boarding", "Replay", "Map"};
        char line[TESTLOG_COLS] = "";
        int used = 0;
        LINE("Work split, picture / screen / other ms:");
        for (int p = 0; p < P_COUNT; p++) {
            const Bin *bn = &L.bin[p];
            if (!bn->frames) continue;
            char one[80];
            snprintf(one, sizeof one, "%s %.1f/%.1f/%.1f", short_name[p], bn->pic_ms / bn->frames, bn->hud_ms / bn->frames,
                     (bn->work_ms - bn->pic_ms - bn->hud_ms) / bn->frames);
            int len = (int)strlen(one);
            if (used && used + 3 + len > TESTLOG_COLS - 4) { LINE("  %s", line); used = 0; line[0] = 0; }
            if (used) { strcat(line, "   "); used += 3; }
            strcat(line, one); used += len;
        }
        if (used) LINE("  %s", line);
    }
    if (L.worst_ms > 0)
        LINE("Slowest frame: %.0f ms, %s, %d min %02d s in. Frames over 100 ms: %d.", L.worst_ms, PLACE_NAME[L.worst_place],
             (int)(L.worst_at / 60), (int)L.worst_at % 60, L.spikes);
    LINE("Settings: view %s, trees %d, clouds %d, rain on screen %d, weather %s, wobble %d, dither %d.",
         G.set.view_dist == 0 ? "near" : G.set.view_dist == 1 ? "medium" : "far", G.set.trees, G.set.clouds, G.set.rain_fx,
         env_mode_name(G.set.weather), G.set.wobble, G.set.dither);
#ifndef WARTHOG_PC
    {
        const BackSwipeStats *b = &bs_stats;
        if (b->touches)
            LINE("Back pad: %d touches, %d swipes, %d zoom frames, %d not zoomed, up to %d fingers, x %.0f-%.0f, y %.0f-%.0f.",
                 b->touches, b->swipes, b->zoomed, b->ignored, b->most, b->x_lo, b->x_hi, b->y_lo, b->y_hi);
        else LINE("Back pad: no touches seen yet.");
        LINE("Back pad, last: %s.", b->last);
    }
#endif
    LINE("What happened:");
    for (int i = 0; i < L.nev; i++) LINE("  %s", L.ev[i].text);
#undef LINE
    return n;
}

void testlog_write(void)
{
    static char lines[TESTLOG_LINES][TESTLOG_COLS];
    int n = testlog_lines(lines, TESTLOG_LINES);
    char p[300];
    path_of(p, sizeof p, "test_log.txt");
    FILE *f = save_open(p);
    if (f) {
        static const int width[] = {26, 8, 6, 9, 10, 11, 9};
        for (int i = 0; i < n; i++) {
            /* table rows: each column padded to its width */
            const char *c = lines[i];
            for (int col = 0; ; col++) {
                const char *tab = strchr(c, '\t');
                int len = tab ? (int)(tab - c) : (int)strlen(c);
                fprintf(f, col == 0 ? "%-*.*s" : "%*.*s", col < 7 ? width[col] : 0, len, c);
                if (!tab) break;
                c = tab + 1;
            }
            fprintf(f, "\r\n");
        }
        save_close(f, p);
    }
    write_state(G.mode == M_TITLE && L.frames > 1);
}

float testlog_start_seconds(void) { return L.start_s; }
int testlog_frames(void) { return L.frames; }
