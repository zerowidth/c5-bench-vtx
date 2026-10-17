// NTSC-M composite generator at 4x the colour subcarrier (14.318 MS/s), 910 samples a line, 525 lines.
// Each sample becomes one word for the PHY tone NCO. Shared by the firmware and a host test.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define NT_LINE 910
#define NT_HALF 455
#define NT_FRAME_SAMPLES (525 * NT_LINE)
#define NT_ACTIVE_START 135 // 9.4 us after the sync's leading edge
#define NT_ACTIVE_W 754     // 52.6 us
#define NT_FIRST_LINE 10    // first line with an hsync
#define NT_FIRST_ACTIVE 21
#define NT_FIELD_LINES 253  // lines with an hsync per field, line 10 to 262

enum { NT_BLANK, NT_BARS, NT_RAMP, NT_WINDOW, NT_GREY, NT_NTYPES };

typedef struct {
    float base;    // word for blanking level
    float wpi;     // words per IRE
    float burst;   // burst amplitude, IRE peak (20 nominal)
    float sat;     // chroma gain
    int mono;      // 1: no burst, no chroma
    int vstep[2];  // test pattern section lengths in lines: bars, ramp
    int pattern;   // NT_BARS: bars, ramp, window; otherwise that type on every active line
} nt_cfg_t;

static const int8_t NT_SIN[4] = {0, 1, 0, -1};
static const int8_t NT_COS[4] = {1, 0, -1, 0};

static inline uint32_t nt_word(const nt_cfg_t *c, float ire)
{
    return (uint32_t)(int)lrintf(c->base + ire * c->wpi) & 0xfff;
}

// Composite luma and chroma of a picture column 0..NT_ACTIVE_W-1, as fractions of full scale.
static inline void nt_pixel(int type, int x, float *y, float *u, float *v)
{
    static const float bars[8][3] = {{.75f, .75f, .75f}, {.75f, .75f, 0}, {0, .75f, .75f}, {0, .75f, 0},
                                     {.75f, 0, .75f},    {.75f, 0, 0},    {0, 0, .75f},    {0, 0, 0}};
    float r = 0, g = 0, b = 0;
    if (type == NT_BARS) {
        int k = x * 8 / NT_ACTIVE_W;
        r = bars[k][0]; g = bars[k][1]; b = bars[k][2];
    } else if (type == NT_RAMP) {
        r = g = b = x / (float)(NT_ACTIVE_W - 1);
    } else if (type == NT_WINDOW) {
        float l = (x > NT_ACTIVE_W / 4 && x < NT_ACTIVE_W * 3 / 4) ? 1.0f : 0.5f;
        if (x < 6 || x > NT_ACTIVE_W - 7) l = 0;
        r = g = b = l;
    } else if (type == NT_GREY) {
        r = g = b = 0.5f;
    }
    float yy = 0.299f * r + 0.587f * g + 0.114f * b;
    *y = yy;
    *u = 0.492f * (b - yy);
    *v = 0.877f * (r - yy);
}

// One regular line: sample 0 is the sync's leading edge; ph is the absolute sample index mod 4 there.
static void nt_build_line(uint32_t *out, int type, int ph, const nt_cfg_t *c)
{
    for (int n = 0; n < NT_LINE; n++) {
        float ire = 0;
        int m = (ph + n) & 3;
        if (n < 67) {
            ire = n == 0 ? -20 : -40;
        } else if (n == 67) {
            ire = -20;
        } else if (!c->mono && n >= 76 && n < 112) {
            float env = (n < 80 || n >= 108) ? 0.5f : 1.0f;
            ire = -c->burst * env * NT_SIN[m]; // burst is -sin, 180 degrees from the U axis
        } else if (n >= NT_ACTIVE_START && n < NT_ACTIVE_START + NT_ACTIVE_W && type != NT_BLANK) {
            float y, u, v;
            nt_pixel(type, n - NT_ACTIVE_START, &y, &u, &v);
            ire = 7.5f + 92.5f * y;
            if (!c->mono) ire += 92.5f * c->sat * (u * NT_SIN[m] + v * NT_COS[m]);
        }
        out[n] = nt_word(c, ire);
    }
}

// Equalizing (2.3 us) or broad (27.1 us) pulse in the first 33 or 388 samples of a half line.
static void nt_build_vatom(uint32_t *out, int broad, const nt_cfg_t *c)
{
    int w = broad ? 388 : 33;
    for (int n = 0; n < NT_HALF; n++) out[n] = nt_word(c, n < w ? -40 : 0);
}

typedef struct {
    const uint32_t *w;
    uint16_t n;
    uint32_t start; // sample index in the frame
} nt_chunk_t;

#define NT_MAX_CHUNKS 600

typedef struct {
    uint32_t *line[NT_NTYPES][4];
    uint32_t *eq, *broad;
    nt_chunk_t chunks[NT_MAX_CHUNKS];
    int nchunks;
} nt_frame_t;

static inline int nt_line_type(int ln, const nt_cfg_t *c)
{
    int y = ln - NT_FIRST_ACTIVE;
    if (y < 0 || y >= 240) return NT_BLANK;
    if (c->pattern != NT_BARS) return c->pattern;
    if (y < c->vstep[0]) return NT_BARS;
    if (y < c->vstep[0] + c->vstep[1]) return NT_RAMP;
    return NT_WINDOW;
}

static const uint32_t *nt_get_line(nt_frame_t *f, int type, uint32_t start, const nt_cfg_t *c)
{
    int ph = start & 3;
    if (!f->line[type][ph]) {
        f->line[type][ph] = (uint32_t *)malloc(NT_LINE * 4);
        nt_build_line(f->line[type][ph], type, ph, c);
    }
    return f->line[type][ph];
}

static void nt_add(nt_frame_t *f, const uint32_t *w, int n, uint32_t start)
{
    f->chunks[f->nchunks].w = w;
    f->chunks[f->nchunks].n = (uint16_t)n;
    f->chunks[f->nchunks].start = start;
    f->nchunks++;
}

// Field 1 begins on a line boundary, field 2 half a line after the 262nd line.
static void nt_build_frame(nt_frame_t *f, const nt_cfg_t *c)
{
    for (int t = 0; t < NT_NTYPES; t++)
        for (int p = 0; p < 4; p++) { free(f->line[t][p]); f->line[t][p] = NULL; }
    free(f->eq); free(f->broad);
    f->eq = (uint32_t *)malloc(NT_HALF * 4);
    f->broad = (uint32_t *)malloc(NT_HALF * 4);
    nt_build_vatom(f->eq, 0, c);
    nt_build_vatom(f->broad, 1, c);
    f->nchunks = 0;
    for (int fld = 0; fld < 2; fld++) {
        uint32_t s = fld ? 262 * NT_LINE + NT_HALF : 0;
        for (int i = 0; i < 18; i++, s += NT_HALF) nt_add(f, (i >= 6 && i < 12) ? f->broad : f->eq, NT_HALF, s);
        for (int j = 0; j < NT_FIELD_LINES; j++, s += NT_LINE) {
            int ln = NT_FIRST_LINE + j;
            nt_add(f, nt_get_line(f, nt_line_type(ln, c), s, c), NT_LINE, s);
        }
        nt_add(f, nt_get_line(f, NT_BLANK, s, c), NT_HALF, s);
    }
}
