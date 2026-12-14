// NTSC-M composite generator on the transmit loop's own store schedule (see ntsc_sched.h).
// Each half line is 456 values for the tone NCO, packed 3 per word, evaluated at the time each store really happens.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "ntsc_sched.h"

#define NT_LINE_C (2 * NT_HL)          // CPU cycles per line
#define NT_LINE_US 63.5556f
#define NT_SUB_PER_LINE 227.5f         // subcarrier cycles per line
#define NT_FIRST_LINE 10               // first line with an hsync
#define NT_FIRST_ACTIVE 21
#define NT_FIELD_LINES 253             // lines with an hsync per field, line 10 to 262
#define NT_HALVES 1050

enum { NT_BLANK, NT_BARS, NT_RAMP, NT_WINDOW, NT_GREY, NT_BLOCK, NT_NTYPES };

typedef struct {
    float base;    // word for blanking level (12-bit NCO word, signed offset from the carrier)
    float wpi;     // words per IRE
    float burst;   // burst amplitude, IRE peak (20 nominal)
    float sat;     // chroma gain
    int mono;      // 1: no burst, no chroma
    int vstep[2];  // test pattern section lengths in lines: bars, ramp
    int pattern;   // NT_BARS: bars, ramp, window; NT_BLOCK: bars, grey to vstep[1], ramp; otherwise that type on every active line
    int dither;    // first order error feedback when dropping the two low bits
    float hue;     // picture chroma phase offset from the burst, degrees
    int blk_x, blk_w, blk_c;  // NT_BLOCK: block start column, width, bar colour index 0..6
} nt_cfg_t;

// Luma and chroma of a picture column x in 0..753 as fractions of full scale.
static inline void nt_pixel(int type, int x, float *y, float *u, float *v, const nt_cfg_t *c)
{
    static const float bars[8][3] = {{.75f, .75f, .75f}, {.75f, .75f, 0}, {0, .75f, .75f}, {0, .75f, 0},
                                     {.75f, 0, .75f},    {.75f, 0, 0},    {0, 0, .75f},    {0, 0, 0}};
    float r = 0, g = 0, b = 0;
    if (type == NT_BARS) {
        int k = x * 8 / 754;
        r = bars[k][0]; g = bars[k][1]; b = bars[k][2];
    } else if (type == NT_RAMP) {
        r = g = b = x / 753.0f;
    } else if (type == NT_WINDOW) {
        float l = (x > 754 / 4 && x < 754 * 3 / 4) ? 1.0f : 0.5f;
        if (x < 6 || x > 754 - 7) l = 0;
        r = g = b = l;
    } else if (type == NT_GREY) {
        r = g = b = 0.5f;
    } else if (type == NT_BLOCK) {
        r = g = b = 0.5f;
        if (x >= c->blk_x && x < c->blk_x + c->blk_w) { int k = c->blk_c; r = bars[k][0]; g = bars[k][1]; b = bars[k][2]; }
    }
    float yy = 0.299f * r + 0.587f * g + 0.114f * b;
    *y = yy;
    *u = 0.492f * (b - yy);
    *v = 0.877f * (r - yy);
}

// Base subcarrier phase of every sample sub-point within a half line, as sin/cos; a half line starts at one of four quarter turns.
static float nt_tsin[NT_SAMP * 4], nt_tcos[NT_SAMP * 4];
static float nt_tt[NT_SAMP * 4];
static int nt_trig_ready;
static void nt_trig_init(void)
{
    if (nt_trig_ready) return;
    for (int k = 0; k < NT_SAMP; k++)
        for (int j = 0; j < 4; j++) {
            float t = NT_OFF[k] + (NT_OFF[k + 1] - NT_OFF[k]) * (j + 0.5f) / 4;
            float a = 6.2831853f * (113.75f * t / NT_HL - floorf(113.75f * t / NT_HL));
            nt_tt[k * 4 + j] = t; nt_tsin[k * 4 + j] = sinf(a); nt_tcos[k * 4 + j] = cosf(a);
        }
    nt_trig_ready = 1;
}

// Video level in IRE at line time tc (CPU cycles after the sync's leading edge); sb is the sine of the burst phase,
// sp and cp the sine and cosine of the picture chroma phase.
static float nt_level(int type, float tc, float sb, float sp, float cp, const nt_cfg_t *c)
{
    float us = tc * (NT_LINE_US / NT_LINE_C);
    if (us < 4.7f) return -40;
    if (!c->mono && us >= 5.3f && us < 7.82f) {
        float env = (us < 5.58f || us >= 7.54f) ? 0.5f : 1.0f;
        return -c->burst * env * sb;
    }
    if (us >= 9.43f && us < 9.43f + 52.65f && type != NT_BLANK) {
        float y, u, v;
        nt_pixel(type, (int)((us - 9.43f) * (754 / 52.65f)), &y, &u, &v, c);
        float ire = 7.5f + 92.5f * y;
        if (!c->mono) ire += 92.5f * c->sat * (u * sp + v * cp);
        return ire;
    }
    return 0;
}

// Subcarrier phase at the start of half line h, in turns.
static inline float nt_phase0(int h) { return (float)((3 * h) & 3) * 0.25f; }

// Fill one half line table. kind: 0 line first half, 1 line second half, 2 equalizing, 3 broad.
static void nt_build_half(uint32_t *out, int type, int kind, int h, const nt_cfg_t *c)
{
    nt_trig_init();
    float err = 0;
    float dq = 6.2831853f * nt_phase0(h), dp = dq + c->hue * 0.0174533f;
    float cq = cosf(dq), sq = sinf(dq), cpp = cosf(dp), spp = sinf(dp);
    for (int w = 0; w < NT_WORDS; w++) {
        uint32_t packed = 0;
        for (int s = 0; s < 3; s++) {
            int k = w * 3 + s;
            float acc = 0;
            for (int j = 0; j < 4; j++) {
                int i4 = k * 4 + j;
                float t = nt_tt[i4], ire;
                if (kind >= 2) {
                    ire = t < (kind == 3 ? 27.1f : 2.3f) * (NT_HL / (NT_LINE_US / 2)) ? -40 : 0;
                } else {
                    float sa = nt_tsin[i4], ca = nt_tcos[i4];
                    ire = nt_level(type, t + (kind ? NT_HL : 0), sa * cq + ca * sq, sa * cpp + ca * spp, ca * cpp - sa * spp, c);
                }
                acc += ire;
            }
            float v = (c->base + acc / 4 * c->wpi) * 0.25f;
            int q;
            if (c->dither) { float vv = v + err; q = (int)lrintf(vv); err = vv - q; }
            else q = (int)lrintf(v);
            packed |= ((uint32_t)q & 0x3ff) << (10 * s);
        }
        out[w] = packed;
    }
}

typedef struct {
    uint32_t *tab[NT_NTYPES][2][4];  // [type][half of line][start half line mod 4]
    uint32_t *eq, *broad;
    const uint32_t *list[NT_HALVES + 1];
    int n;
} nt_frame_t;

static inline int nt_line_type(int ln, const nt_cfg_t *c)
{
    int y = ln - NT_FIRST_ACTIVE;
    if (y < 0 || y >= 240) return NT_BLANK;
    if (c->pattern == NT_BLOCK) return y < c->vstep[0] ? NT_BARS : y < c->vstep[1] ? NT_GREY : NT_RAMP; // bounce backdrop
    if (c->pattern != NT_BARS) return c->pattern;
    if (y < c->vstep[0]) return NT_BARS;
    if (y < c->vstep[0] + c->vstep[1]) return NT_RAMP;
    return NT_WINDOW;
}

static const uint32_t *nt_get(nt_frame_t *f, int type, int half, int h, const nt_cfg_t *c)
{
    uint32_t **p = &f->tab[type][half][h & 3];
    if (!*p) {
        *p = (uint32_t *)malloc(NT_WORDS * 4);
        nt_build_half(*p, type, half, h, c);
    }
    return *p;
}

static void nt_add(nt_frame_t *f, const uint32_t *t) { f->list[f->n++] = t; }

// Field 1 begins on a line boundary and ends with the first half of line 263; field 2's vsync starts there, so its
// lines start one half later.
static void nt_build_frame(nt_frame_t *f, const nt_cfg_t *c)
{
    for (int t = 0; t < NT_NTYPES; t++)
        for (int hf = 0; hf < 2; hf++)
            for (int p = 0; p < 4; p++) { free(f->tab[t][hf][p]); f->tab[t][hf][p] = NULL; }
    free(f->eq); free(f->broad);
    f->eq = (uint32_t *)malloc(NT_WORDS * 4);
    f->broad = (uint32_t *)malloc(NT_WORDS * 4);
    nt_build_half(f->eq, 0, 2, 0, c);
    nt_build_half(f->broad, 0, 3, 0, c);
    f->n = 0;
    for (int fld = 0; fld < 2; fld++) {
        for (int i = 0; i < 18; i++) nt_add(f, (i >= 6 && i < 12) ? f->broad : f->eq);
        if (fld) nt_add(f, nt_get(f, NT_BLANK, 1, f->n, c));
        for (int j = 0; j < NT_FIELD_LINES; j++) {
            int ln = NT_FIRST_LINE + j, h = f->n, ty = nt_line_type(ln, c);
            nt_add(f, nt_get(f, ty, 0, h, c));
            nt_add(f, nt_get(f, ty, 1, h + 1, c));
        }
        if (!fld) nt_add(f, nt_get(f, NT_BLANK, 0, f->n, c));
    }
    f->list[f->n] = f->list[0]; // sentinel, never read
}
