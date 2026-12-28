/* exchange.h - the Base Exchange at the main base: helmets and nose art for your jet, bought with the
 * mission points your campaign sorties earn. Points and what you own are kept in exchange.bin, so they
 * stay with you from one war to the next. Looks only: nothing here changes how the jet flies. */
#ifndef EXCHANGE_H
#define EXCHANGE_H

#include "platform.h"

enum { BX_HELMET, BX_ART, BX_KINDS };
#define BX_HELMETS 8
#define BX_ARTS 7      /* 0 = bare metal, no nose art */
#define ART_W 48          /* nose art is a little picture of ART_W x ART_H squares, front of the jet on the left */
#define ART_H 16

void bx_init(void);           /* load exchange.bin and put what you wear on the pilot and jet */
int bx_points(void);
void bx_earn(int points);     /* a campaign sortie's score, when it is above 0 */
/* the first time the store is seen with a war already going, the points that war has earned so far */
void bx_seed(int points);
int bx_count(int kind);
const char *bx_name(int kind, int i);
int bx_price(int kind, int i);
int bx_owned(int kind, int i);
int bx_chosen(int kind);
/* buy one you don't have: 1 bought (and worn), 0 not enough points */
int bx_buy(int kind, int i);
/* wear or paint one you own */
void bx_choose(int kind, int i);
/* a helmet's shell and stripe colours (stripe 0 = none) */
void bx_helmet_cols(int i, u32 *shell, u32 *stripe);
/* nose art: ART_H rows of ART_W letters, '.' bare; NULL for "none" */
const char *const *bx_art_rows(int i);
u32 bx_art_col(char c);
/* for the tests: start from nothing (points 0, only the standard helmet), without touching the file */
void bx_reset(void);          /* back to nothing owned, no points, and saved (for the tests) */

#endif
