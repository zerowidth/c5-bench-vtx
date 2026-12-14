// The test scene for tl_play: colour bars, three boxes moving at different speeds, a frame counter, multiburst and a
// staircase. Static rows are built once; sc_frame() rewrites the moving rows and their list entries between frames.
#pragma once
#include "tile_gen.h"

#define SC_HALVES 1050
#define SC_FIRST_LINE 10    // first line with an hsync
#define SC_FIRST_ACTIVE 21
#define SC_GAP 2            // last half lines of a frame (line 525) left to cmd_scene, which writes its hsync and runs sc_frame()

typedef const uint32_t *fam_p;
typedef struct { fam_p h[2][TL_NG]; } sc_row_t;  // a line's two half rows

enum { BAR_W75, BAR_Y, BAR_C, BAR_G, BAR_M, BAR_R, BAR_B, BAR_K };
enum { NBOX = 3, NEDGE = 7, BOX_W = 72, BOX_H = 20 };
static const int box_col[NBOX] = {BAR_Y, BAR_C, BAR_M};
static const int box_speed[NBOX] = {3, 6, 9};   // samples a field, about pixels
enum { NHUE = 12, HUE_FIELDS = 8 };

typedef struct {
    fam_p sync, blank, s2, b3, b4, eq1, br16;
    fam_p bar[8], grey, white, lpost, rpost;
    fam_p step[6], mb[6];
    fam_p edge[NBOX][2][NEDGE];  // [box][0 left edge, 1 right edge][offset 3..21]
    fam_p hue[NHUE];
    sc_row_t eq, broad, blank_line, bars, mbrow, stairs, lane_bg, ctr_bg, cnt;
    sc_row_t still[5];           // bars, mbrow, stairs, lane_bg, ctr_bg without the tear bar
    sc_row_t lane[2][NBOX], digit[5];
    int box_y[2][NBOX];          // each field's box top rows in the list now
    const fam_p *list[SC_HALVES + 1];  // each half line's row of 19 families
    int nfam;
    uint32_t *mem[128];
#ifdef SC_SPECS
    tl_tile_t spec[128];         // what each family shows, for tools/scene_render.c (kind -1: sync or blank)
#endif
} sc_t;

static fam_p sc_new(sc_t *s)
{
    uint32_t *f = (uint32_t *)malloc(TL_FAM_WORDS * 4);
    if (f) s->mem[s->nfam++] = f;
    return f;
}

static fam_p sc_pic(sc_t *s, int kind, tl_col_t a, tl_col_t b, float s1, float s2)
{
    tl_tile_t t = {kind, a, b, s1, s2};
    uint32_t *f = (uint32_t *)sc_new(s);
    if (f) tl_fam_pic(f, &t);
#ifdef SC_SPECS
    if (f) s->spec[s->nfam - 1] = t;
#endif
    return f;
}

static fam_p sc_sync(sc_t *s, int kind, int g)
{
    uint32_t *f = (uint32_t *)sc_new(s);
    if (f) tl_fam_sync(f, kind, g);
#ifdef SC_SPECS
    if (f) s->spec[s->nfam - 1].kind = -1;
#endif
    return f;
}

// Picture tile i (0..30) of a line sits in half i < 13 ? 0 : 1, group i < 13 ? i + 6 : i - 13.
static inline void sc_set(sc_row_t *r, int i, fam_p f) { r->h[i >= 13][i < 13 ? i + 6 : i - 13] = f; }

static void sc_line(sc_t *s, sc_row_t *r, fam_p fill)
{
    fam_p a[6] = {s->sync, s->sync, s->s2, s->b3, s->b4, s->blank};
    for (int g = 0; g < 6; g++) r->h[0][g] = a[g];
    for (int i = 0; i < TL_TILES; i++) sc_set(r, i, fill);
    r->h[1][TL_NG - 1] = s->blank;
}

static inline int sc_tri(int i, int n) { int p = 2 * (n - 1); i %= p; return i < n ? i : p - i; }

// Scene lines, as active line numbers 0..239 (the same in both fields). The two counter strips carry the frame number
// in binary (CNT_BITS tiles from CNT_TILE, most significant first, white for 1); tools/frametimer.py reads them.
enum { Y_BARS = 0, Y_CNT0 = 40, Y_LANES = 48, LANE_H = 26, Y_CTR = 126, Y_DIG = 131, Y_MB = 166, Y_STAIRS = 200,
       Y_CNT1 = 232, Y_END = 240, CNT_H = 8, CNT_TILE = 7, CNT_BITS = 16 };
static const int dig_rows[5][2] = {{0, 4}, {4, 13}, {13, 17}, {17, 26}, {26, 30}};  // top bar, upper posts, middle, lower, bottom

// Returns 0 when out of memory.
static int sc_build(sc_t *s)
{
    tl_init_off();
    s->sync = sc_sync(s, 0, 0);
    s->blank = sc_sync(s, 0, 5);
    s->s2 = sc_sync(s, 0, 2);
    s->b3 = sc_sync(s, 0, 3);
    s->b4 = sc_sync(s, 0, 4);
    s->eq1 = sc_sync(s, 1, 1);
    s->br16 = sc_sync(s, 2, 16);
    static const float rgb[8][3] = {{.75f, .75f, .75f}, {.75f, .75f, 0}, {0, .75f, .75f}, {0, .75f, 0},
                                    {.75f, 0, .75f},    {.75f, 0, 0},    {0, 0, .75f},    {0, 0, 0}};
    for (int k = 0; k < 8; k++) s->bar[k] = sc_pic(s, TK_SOLID, tl_rgb(rgb[k][0], rgb[k][1], rgb[k][2]), tl_grey(0), 0, 0);
    s->grey = sc_pic(s, TK_SOLID, tl_grey(0.5f), tl_grey(0), 0, 0);
    s->white = sc_pic(s, TK_SOLID, tl_grey(1), tl_grey(0), 0, 0);
    s->lpost = sc_pic(s, TK_POST, tl_grey(0), tl_grey(1), 1, 7);
    s->rpost = sc_pic(s, TK_POST, tl_grey(0), tl_grey(1), 17, 23);
    for (int k = 0; k < 6; k++) s->step[k] = sc_pic(s, TK_SOLID, tl_grey(k * 0.2f), tl_grey(0), 0, 0);
    static const float mbn[6] = {1, 2, 3, 4, 5, 7};  // cycles a tile: about 0.6, 1.2, 1.8, 2.4, 3.0 and 4.2 MHz
    for (int k = 0; k < 6; k++) s->mb[k] = sc_pic(s, TK_MB, tl_grey(0.5f), tl_grey(0.35f), mbn[k], 0);
    for (int b = 0; b < NBOX; b++) {
        tl_col_t c = tl_rgb(rgb[box_col[b]][0], rgb[box_col[b]][1], rgb[box_col[b]][2]), g = tl_grey(0.5f);
        for (int e = 0; e < NEDGE; e++) {
            s->edge[b][0][e] = sc_pic(s, TK_EDGE, g, c, 3.0f * (e + 1), 0);
            s->edge[b][1][e] = sc_pic(s, TK_EDGE, c, g, 3.0f * (e + 1), 0);
        }
    }
    for (int k = 0; k < NHUE; k++) {
        float a = 6.2831853f * k / NHUE;
        s->hue[k] = sc_pic(s, TK_SOLID, (tl_col_t){0.5f, 0.3f * cosf(a), 0.3f * sinf(a)}, tl_grey(0), 0, 0);
    }
    for (int i = 0; i < s->nfam; i++)
        if (!s->mem[i]) return 0;
    if (s->nfam != 7 + 8 + 4 + 12 + NBOX * 2 * NEDGE + NHUE) return 0;
    for (int b = 0; b < NBOX; b++) s->box_y[0][b] = s->box_y[1][b] = Y_LANES + b * LANE_H;

    for (int g = 0; g < TL_NG; g++) {
        s->eq.h[0][g] = g == 0 ? s->sync : g == 1 ? s->eq1 : s->blank;
        s->broad.h[0][g] = g < 16 ? s->sync : g == 16 ? s->br16 : s->blank;
    }
    sc_line(s, &s->blank_line, s->blank);
    for (int k = 0; k < 2; k++) s->blank_line.h[k][TL_NG - 1] = s->blank;
    for (int i = 0; i < TL_TILES; i++) sc_set(&s->blank_line, i, s->blank);
    sc_line(s, &s->bars, s->bar[BAR_K]);
    for (int i = 0; i < 28; i++) sc_set(&s->bars, i + 1, s->bar[i / 4]);  // bar edges on the half-line join
    sc_line(s, &s->cnt, s->grey);
    sc_line(s, &s->lane_bg, s->grey);
    sc_line(s, &s->ctr_bg, s->grey);
    for (int i = 9; i <= 21; i++) sc_set(&s->ctr_bg, i, s->bar[BAR_K]);
    sc_line(s, &s->mbrow, s->grey);
    for (int i = 1; i < TL_TILES; i++) sc_set(&s->mbrow, i, s->mb[(i - 1) / 5]);
    sc_line(s, &s->stairs, s->white);
    for (int i = 0; i < 30; i++) sc_set(&s->stairs, i, s->step[i / 5]);
    sc_row_t *st[5] = {&s->bars, &s->mbrow, &s->stairs, &s->lane_bg, &s->ctr_bg};
    for (int k = 0; k < 5; k++) s->still[k] = *st[k];

    int n = 0;
    for (int fld = 0; fld < 2; fld++) {
        for (int i = 0; i < 18; i++) s->list[n++] = (i >= 6 && i < 12 ? &s->broad : &s->eq)->h[0];
        // the second field's vsync starts mid-line, so its lines start one half later
        if (fld) s->list[n++] = s->blank_line.h[1];
        for (int ln = SC_FIRST_LINE; ln < SC_FIRST_LINE + 253; ln++) {
            int y = ln - SC_FIRST_ACTIVE;
            const sc_row_t *r = y < 0 || y >= Y_END ? &s->blank_line : y < Y_CNT0 ? &s->bars : y < Y_LANES ? &s->cnt
                              : y < Y_CTR ? &s->lane_bg : y < Y_MB ? &s->ctr_bg : y < Y_STAIRS ? &s->mbrow
                              : y < Y_CNT1 ? &s->stairs : &s->cnt;
            s->list[n++] = r->h[0];
            s->list[n++] = r->h[1];
        }
        if (!fld) s->list[n++] = s->blank_line.h[0];
    }
    s->list[n] = s->list[0];
    return n == SC_HALVES;
}

static inline int sc_half(int fld, int y) { return fld * 526 + 18 + 2 * (SC_FIRST_ACTIVE + y - SC_FIRST_LINE); }

static void sc_point(sc_t *s, int fld, int y0, int y1, const sc_row_t *r)
{
    for (int y = y0; y < y1; y++) {
        int h = sc_half(fld, y);
        s->list[h] = r->h[0];
        s->list[h + 1] = r->h[1];
    }
}

// Rewrite the moving rows for frame fi; the boxes move every field. Fast enough for the gap at the end of a frame.
static void sc_frame(sc_t *s, int fi)
{
    // a full-height bar a tile further right each frame: a frame stitched from two shows it with a step
    int tb = fi % TL_TILES;
    sc_row_t *st[5] = {&s->bars, &s->mbrow, &s->stairs, &s->lane_bg, &s->ctr_bg};
    for (int k = 0; k < 5; k++) {
        *st[k] = s->still[k];
        sc_set(st[k], tb, s->white);
    }
    for (int k = 0; k < CNT_BITS; k++) sc_set(&s->cnt, CNT_TILE + k, (fi >> (CNT_BITS - 1 - k)) & 1 ? s->white : s->bar[BAR_K]);
    for (int fld = 0; fld < 2; fld++) {
        int t = 2 * fi + fld;
        for (int b = 0; b < NBOX; b++) {
            sc_row_t *r = &s->lane[fld][b];
            *r = s->lane_bg;
            int x = 3 * sc_tri(t * box_speed[b] / 3, (TL_TILES * 24 - BOX_W) / 3 + 1), i0 = x / 24, e = x % 24;
            fam_p c = s->bar[box_col[b]];
            if (e == 0) for (int k = 0; k < 3; k++) sc_set(r, i0 + k, c);
            else {
                sc_set(r, i0, s->edge[b][0][e / 3 - 1]);
                sc_set(r, i0 + 1, c);
                sc_set(r, i0 + 2, c);
                sc_set(r, i0 + 3, s->edge[b][1][e / 3 - 1]);
            }
            int lane = Y_LANES + b * LANE_H, yb = lane + sc_tri(t / 4 + 2 * b, LANE_H - BOX_H + 1);
            sc_point(s, fld, s->box_y[fld][b], s->box_y[fld][b] + BOX_H, &s->lane_bg);
            sc_point(s, fld, yb, yb + BOX_H, r);
            s->box_y[fld][b] = yb;
        }
    }
    // frame number on 7-segment digits (bits a b c d e f g), beside a patch stepping round the hue circle
    static const uint8_t seg[10] = {0x7e, 0x30, 0x6d, 0x79, 0x33, 0x5b, 0x5f, 0x70, 0x7f, 0x7b};
    int num = fi % 10000;
    for (int k = 0; k < 5; k++) s->digit[k] = s->ctr_bg;
    for (int d = 0; d < 4; d++) {
        int v = seg[(num / (d == 0 ? 1000 : d == 1 ? 100 : d == 2 ? 10 : 1)) % 10];
        int A = v & 0x40, B = v & 0x20, C = v & 0x10, D = v & 8, E = v & 4, F = v & 2, G = v & 1;
        int il = 10 + 3 * d;
        fam_p K = s->bar[BAR_K], W = s->white, L = s->lpost, R = s->rpost;
        fam_p lr[5][2] = {{A ? W : F ? L : K, A ? W : B ? R : K}, {F ? L : K, B ? R : K},
                          {G ? W : (F || E) ? L : K, G ? W : (B || C) ? R : K}, {E ? L : K, C ? R : K},
                          {D ? W : E ? L : K, D ? W : C ? R : K}};
        for (int k = 0; k < 5; k++) { sc_set(&s->digit[k], il, lr[k][0]); sc_set(&s->digit[k], il + 1, lr[k][1]); }
    }
    fam_p hue = s->hue[(2 * fi / HUE_FIELDS) % NHUE];
    for (int k = 0; k < 5; k++)
        for (int i = 24; i < 28; i++) sc_set(&s->digit[k], i, hue);
    for (int fld = 0; fld < 2; fld++)
        for (int k = 0; k < 5; k++) sc_point(s, fld, Y_DIG + dig_rows[k][0], Y_DIG + dig_rows[k][1], &s->digit[k]);
}
