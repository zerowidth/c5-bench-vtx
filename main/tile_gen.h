// Tile scene for tl_play (tile_tx.S): every 24-sample group of a half line comes from a family of 32 phase variants.
// Picture tiles are shared by any group and use the variant nearest the group's subcarrier phase (within 5.6 degrees);
// the sync and burst tiles are only used at their own group and hold the exact phase for each of the four half-line classes.
// The last group of a half holds its last sample longer, so every family also has exact variants for it.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TL_Q 32           // phase variants per family, then one exact variant per phase class for the last group
#define TL_FAM_WORDS ((TL_Q + 4) * 8)
#define TL_TILES 31       // picture tiles a line: first half groups 6..18, second half groups 0..17
#define TL_LINE_US 63.5556f
#define TL_NG 19

// Timing model, from I/Q captures: stores within a group are gap cycles apart (16 instructions and some stalls); each
// group's load window takes the rest, the last group's dw cycles more.
typedef struct {
    float hl;     // CPU cycles per half line (tlcal)
    float gap;    // CPU cycles between stores within a group
    float dw;     // extra cycles in the last group's load window
    float base;   // NCO word at blanking
    float wpi;    // words per IRE
    float burst;  // burst amplitude, IRE peak
} tl_cfg_t;

static tl_cfg_t tl_cfg = {.hl = 7626.06f, .gap = 16.05f, .dw = 46.3f, .base = -40, .wpi = 1.4f, .burst = 20};
static uint32_t tl_off[4][32] __attribute__((aligned(512)));  // byte offset of the variant for [phase class][group]

static inline float tl_glen(void) { return (tl_cfg.hl - tl_cfg.dw) / TL_NG; }
static inline float tl_start(int g) { return g * tl_glen(); }
// Store k of group g starts at tl_start(g) + tl_local(g, k); k = 24 is the group's end.
static inline float tl_local(int g, int k) { return k < 24 ? k * tl_cfg.gap : tl_glen() + (g == TL_NG - 1 ? tl_cfg.dw : 0); }
static inline float tl_fpc(void) { return 113.75f / tl_cfg.hl; }  // subcarrier turns per CPU cycle
static inline float tl_phase(int c, int g) { float p = 0.75f * c + tl_fpc() * tl_start(g); return p - floorf(p); }
static inline int tl_bucket(int c, int g) { return (int)lrintf(tl_phase(c, g) * TL_Q) & (TL_Q - 1); }

static void tl_init_off(void)
{
    for (int c = 0; c < 4; c++)
        for (int g = 0; g < 32; g++) tl_off[c][g] = g == TL_NG - 1 ? (TL_Q + c) * 32 : g < TL_NG ? tl_bucket(c, g) * 32 : 0;
}

// What a tile shows, as a function of its position u in 0..24 (one unit a sample, about one pixel).
enum { TK_SOLID, TK_EDGE, TK_POST, TK_MB, TK_SYNC };
typedef struct { float y, u, v; } tl_col_t;
typedef struct {
    int kind;
    tl_col_t a, b;  // SOLID: a; EDGE: a below s, b from s; POST: b in [s, s2), a elsewhere
    float s, s2;    // MB: s cycles a tile around a.y with amplitude b.y
} tl_tile_t;

static inline tl_col_t tl_rgb(float r, float g, float b)
{
    float y = 0.299f * r + 0.587f * g + 0.114f * b;
    return (tl_col_t){y, 0.492f * (b - y), 0.877f * (r - y)};
}
static inline tl_col_t tl_grey(float y) { return (tl_col_t){y, 0, 0}; }

static float tl_pic_ire(const tl_tile_t *t, float u, float th)
{
    tl_col_t c = t->a;
    float y;
    switch (t->kind) {
    case TK_EDGE: if (u >= t->s) c = t->b; break;
    case TK_POST: if (u >= t->s && u < t->s2) c = t->b; break;
    case TK_MB: y = t->a.y + t->b.y * sinf(6.2831853f * t->s * u / 24); return 7.5f + 92.5f * y;
    default: break;
    }
    return 7.5f + 92.5f * (c.y + c.u * sinf(th) + c.v * cosf(th));
}

// Line-time levels for the sync groups: kind 0 a line's start (sync, burst), 1 equalizing pulse, 2 broad pulse.
static float tl_sync_ire(int kind, float us, float th)
{
    if (kind == 1) return us < 2.3f ? -40 : 0;
    if (kind == 2) return us < 27.1f ? -40 : 0;
    if (us < 4.7f) return -40;
    if (us >= 5.3f && us < 7.82f) return -tl_cfg.burst * ((us < 5.58f || us >= 7.54f) ? 0.5f : 1.0f) * sinf(th);
    return 0;
}

static inline int tl_level(float ire) { return (int)lrintf((tl_cfg.base + ire * tl_cfg.wpi) * 0.25f); }

static uint32_t tl_word3(const float *ire3, float *err)
{
    uint32_t w = 0;
    for (int s = 0; s < 3; s++) {
        float v = (tl_cfg.base + ire3[s] * tl_cfg.wpi) * 0.25f + *err;
        int q = (int)lrintf(v);
        *err = v - q;
        w |= ((uint32_t)q & 0x3ff) << (10 * s);
    }
    return w;
}

// Fill one variant: 24 samples, each the level averaged over its hold time. sync_kind >= 0 evaluates line time from group g.
static void tl_variant(uint32_t *out, const tl_tile_t *t, int sync_kind, int g, float ph0)
{
    const float fpc = tl_fpc(), len = tl_glen();
    const float t0 = tl_start(g), us_per_c = TL_LINE_US / 2 / tl_cfg.hl;
    float ire[24], err = 0;
    for (int k = 0; k < 24; k++) {
        float a = tl_local(g, k), b = tl_local(g, k + 1), acc = 0;
        for (int j = 0; j < 4; j++) {
            float tc = a + (b - a) * (j + 0.5f) / 4, th = 6.2831853f * (ph0 + fpc * tc);
            acc += sync_kind >= 0 ? tl_sync_ire(sync_kind, (t0 + tc) * us_per_c, th) : tl_pic_ire(t, tc / len * 24, th);
        }
        ire[k] = acc / 4;
    }
    for (int w = 0; w < 8; w++) out[w] = tl_word3(ire + 3 * w, &err);
}

// A picture family: variant q at subcarrier phase q/32 at the tile's start.
static void tl_fam_pic(uint32_t *fam, const tl_tile_t *t)
{
    for (int q = 0; q < TL_Q; q++) tl_variant(fam + 8 * q, t, -1, 6, (float)q / TL_Q);
    for (int c = 0; c < 4; c++) tl_variant(fam + 8 * (TL_Q + c), t, -1, TL_NG - 1, tl_phase(c, TL_NG - 1));
}

// A sync-region family for group g only, exact for each phase class.
static void tl_fam_sync(uint32_t *fam, int kind, int g)
{
    for (int q = 0; q < TL_Q; q++) tl_variant(fam + 8 * q, NULL, kind, g, (float)q / TL_Q);
    for (int c = 0; c < 4; c++) {
        tl_variant(fam + 8 * tl_bucket(c, g), NULL, kind, g, tl_phase(c, g));
        tl_variant(fam + 8 * (TL_Q + c), NULL, kind, TL_NG - 1, tl_phase(c, TL_NG - 1));
    }
}
