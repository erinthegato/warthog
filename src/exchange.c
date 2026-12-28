/* exchange.c - the Base Exchange: what is on the shelves, what you have bought, and exchange.bin */
#include <stdio.h>
#include <string.h>
#include "exchange.h"
#include "game.h"
#include "model.h"

#define BX_MAGIC 0x52545357u   /* "WSTR" */
#define BX_VERSION 1

typedef struct { const char *name; int price; u32 shell, stripe; } Helmet;
static const Helmet HELMETS[BX_HELMETS] = {
    {"Standard grey", 0, RGB(204, 206, 200), 0},
    {"Olive drab", 300, RGB(98, 106, 66), 0},
    {"Desert tan", 300, RGB(196, 172, 124), 0},
    {"Night black", 600, RGB(40, 42, 46), 0},
    {"Squadron red", 900, RGB(176, 40, 36), RGB(236, 236, 230)},
    {"Sky blue", 900, RGB(86, 146, 206), RGB(236, 236, 230)},
    {"Tiger orange", 1500, RGB(222, 138, 34), RGB(30, 30, 32)},
    {"Gold top", 2500, RGB(214, 172, 60), RGB(30, 30, 32)},
};

static const char *const ART_SHARK[ART_H] = {
    "................................................",
    "................................................",
    "............................KKKK................",
    "...........................KKKWKK...............",
    "KKKKKK......................KKKK................",
    "WWWWWKKKKKKKKK..................................",
    "RWWRRWWRRWWWWKKKKKKK............................",
    "RRRRRRWRRWWRRWWRRWWKKKKKK.......................",
    "RRRRRRRRRRRRRRWRRWWRRWWWKKKKKK..................",
    "RRRRRRRRRRRRRRRRRRRRRWWWWWWWRKK.................",
    "RRRRRRRRRRRRRRRRWRRWWRRWWWWRRRK.................",
    "RRRRRRRRRRRWWRRWWRRWWWKKKKKKKKK.................",
    "RRRRRRRWWRRWWWWKKKKKKKK.........................",
    "RRRWWRRWWKKKKKKK................................",
    "RRRWKKKKKK......................................",
    "RKKKK...........................................",
};
static const char *const ART_CHECKS[ART_H] = {
    "KKYYKKYYKKYYK...................................",
    "KKYYKKYYKKYYK...................................",
    "YYKKYYKKYYKKK...................................",
    "YYKKYYKKYYKKK...................................",
    "KKYYKKYYKKYYK...................................",
    "KKYYKKYYKKYYK...................................",
    "YYKKYYKKYYKKK...................................",
    "YYKKYYKKYYKKK...................................",
    "KKYYKKYYKKYYK...................................",
    "KKYYKKYYKKYYK...................................",
    "YYKKYYKKYYKKK...................................",
    "YYKKYYKKYYKKK...................................",
    "KKYYKKYYKKYYK...................................",
    "KKYYKKYYKKYYK...................................",
    "YYKKYYKKYYKKK...................................",
    "YYKKYYKKYYKKK...................................",
};
static const char *const ART_BOLT[ART_H] = {
    "................................................",
    "..........................................KKK...",
    "........................................KKKYK...",
    "..............................KKK....KKKKYKKK...",
    "...........................KKKKYK..KKKYYYKK.....",
    ".........................KKKYYYKKKKKYYYKKK......",
    "......................KKKKYYYYKKKYYYYKKK........",
    "..............KKKK..KKKYYYYYYKYYYYYKKK..........",
    "............KKKYYKKKKYYYYYYYYYYYYKKK............",
    ".........KKKKYYYYKYYYYYYYYYYYYYKKK..............",
    ".......KKKYYYYYYYYYYYYYYYKKKYYKK................",
    "....KKKKYYYYYKKYYYYYYYKKKKKYKKK.................",
    ".KKKKYYYKKKKKKYYYYYKKKK...KKK...................",
    ".KYKKKKKK....KYYKKKK............................",
    ".KKK.........KKKK...............................",
    "................................................",
};
static const char *const ART_FLAMES[ART_H] = {
    "................................................",
    "................................................",
    "................................................",
    "................................................",
    "................................................",
    "YYYYYYYYYYYOOOOOOORRRRRR........................",
    "YYYYYYYOOOOORRRR................................",
    "YYYYYYYYOOOOORRRR...............................",
    "YYYYYYYYYOOOOORRRR..............................",
    "YYYYYYYYYYYYYYYOOOOOOOOORRRRRRR.................",
    "YYYYYYYYYYYYYYYYYYOOOOOOOOOOORRRRRRRR...........",
    "YYYYYYYYYYOOOOOOORRRR...........................",
    "YYYYYYYYYOOOOOORRRRR............................",
    "YYYYYYYYYOOOOORRRRR.............................",
    "YYYYYYYYYYYOOOOOOORRRRRR........................",
    "YYYYYYYYYYYYYYOOOOOOOORRRRRRR...................",
};
static const char *const ART_STRIPES[ART_H] = {
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
    "..........WWWWWKKKKKWWWWWWKKKKKWWWWW............",
};
static const char *const ART_STAR[ART_H] = {
    "................................................",
    "................................................",
    ".............................BBBB...............",
    "............................BBBBBB..............",
    "...........................BBBWWBBB.............",
    "...........................BWWWWWWB.............",
    "..........................BBBWWWWBBB............",
    "...........................BBWWWWBB.............",
    "...........................BBWBBWBB.............",
    "............................BBBBBB..............",
    ".............................BBBB...............",
    "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB",
    "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB",
    "................................................",
    "................................................",
    "................................................",
};

typedef struct { const char *name; int price; const char *const *rows; } Art;
static const Art ARTS[BX_ARTS] = {
    {"None", 0, NULL},
    {"Checkered nose", 800, ART_CHECKS},
    {"Lightning bolt", 1000, ART_BOLT},
    {"Nose stripes", 1000, ART_STRIPES},
    {"Star and stripe", 1200, ART_STAR},
    {"Shark mouth", 1800, ART_SHARK},
    {"Flames", 2200, ART_FLAMES},
};

static struct {
    int points, seeded;
    unsigned owned[BX_KINDS];
    int chosen[BX_KINDS];
} S;

static void path(char *out, int n) { snprintf(out, n, "%sexchange.bin", plat_data_dir()); }

static void apply(void)
{
    u32 shell, stripe;
    bx_helmet_cols(S.chosen[BX_HELMET], &shell, &stripe);
    model_set_helmet(shell, stripe);
    model_set_nose_art(bx_art_rows(S.chosen[BX_ART]));
}

static void clear(void)
{
    memset(&S, 0, sizeof S);
    S.owned[BX_HELMET] = S.owned[BX_ART] = 1;   /* the standard helmet and bare metal */
}

static void save(void)
{
    char p[256];
    plat_make_data_dir();
    path(p, sizeof p);
    FILE *f = save_open(p);
    if (!f) return;
    int32_t d[8] = {(int32_t)BX_MAGIC, BX_VERSION, S.points, S.seeded,
                    (int32_t)S.owned[BX_HELMET], (int32_t)S.owned[BX_ART], S.chosen[BX_HELMET], S.chosen[BX_ART]};
    fwrite(d, sizeof d, 1, f);
    save_close(f, p);
}

void bx_reset(void)
{
    clear();
    save();
    apply();
}

void bx_init(void)
{
    clear();
    char p[256];
    path(p, sizeof p);
    FILE *f = load_open(p);
    if (!f) return;
    int32_t d[8];
    if (fread(d, sizeof d, 1, f) == 1 && (uint32_t)d[0] == BX_MAGIC && d[1] >= 1) {
        S.points = d[2] < 0 ? 0 : d[2];
        S.seeded = d[3] != 0;
        S.owned[BX_HELMET] = ((unsigned)d[4] | 1u) & ((1u << BX_HELMETS) - 1);
        S.owned[BX_ART] = ((unsigned)d[5] | 1u) & ((1u << BX_ARTS) - 1);
        S.chosen[BX_HELMET] = d[6] >= 0 && d[6] < BX_HELMETS && (S.owned[BX_HELMET] >> d[6] & 1) ? d[6] : 0;
        S.chosen[BX_ART] = d[7] >= 0 && d[7] < BX_ARTS && (S.owned[BX_ART] >> d[7] & 1) ? d[7] : 0;
    }
    fclose(f);
    apply();
}

int bx_points(void) { return S.points; }

void bx_earn(int points)
{
    if (points <= 0) return;
    S.points += points;
    if (S.points > 99999999) S.points = 99999999;
    save();
}

void bx_seed(int points)
{
    if (S.seeded) return;
    S.seeded = 1;
    if (points > 0) S.points += points;
    save();
}

int bx_count(int kind) { return kind == BX_HELMET ? BX_HELMETS : BX_ARTS; }

static int ok(int kind, int i) { return (kind == BX_HELMET || kind == BX_ART) && i >= 0 && i < bx_count(kind); }

const char *bx_name(int kind, int i)
{
    if (!ok(kind, i)) return "";
    return kind == BX_HELMET ? HELMETS[i].name : ARTS[i].name;
}

int bx_price(int kind, int i)
{
    if (!ok(kind, i)) return 0;
    return kind == BX_HELMET ? HELMETS[i].price : ARTS[i].price;
}

int bx_owned(int kind, int i) { return ok(kind, i) && (S.owned[kind] >> i & 1); }
int bx_chosen(int kind) { return kind == BX_HELMET || kind == BX_ART ? S.chosen[kind] : 0; }

int bx_buy(int kind, int i)
{
    if (!ok(kind, i)) return 0;
    if (bx_owned(kind, i)) { bx_choose(kind, i); return 1; }
    int price = bx_price(kind, i);
    if (S.points < price) return 0;
    S.points -= price;
    S.owned[kind] |= 1u << i;
    S.chosen[kind] = i;
    apply();
    save();
    return 1;
}

void bx_choose(int kind, int i)
{
    if (!bx_owned(kind, i)) return;
    S.chosen[kind] = i;
    apply();
    save();
}

void bx_helmet_cols(int i, u32 *shell, u32 *stripe)
{
    if (i < 0 || i >= BX_HELMETS) i = 0;
    *shell = HELMETS[i].shell;
    *stripe = HELMETS[i].stripe;
}

const char *const *bx_art_rows(int i) { return i > 0 && i < BX_ARTS ? ARTS[i].rows : NULL; }

u32 bx_art_col(char c)
{
    switch (c) {
    case 'R': return RGB(186, 32, 30);
    case 'W': return RGB(236, 236, 230);
    case 'K': return RGB(22, 22, 24);
    case 'Y': return RGB(236, 196, 36);
    case 'O': return RGB(232, 118, 24);
    case 'B': return RGB(30, 58, 140);
    default: return 0;
    }
}
