#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "esp_attr.h"
#include "esp_console.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// The PHY CW tone is a baseband NCO: phy_start_tx_tone_step (ROM) packs the frequency word into
// two registers. Writing them directly retunes the carrier without the ROM call.
#define REG_TONE_A    (*(volatile uint32_t *)0x600a041c) // tone1: [9:0] freq[11:2], [17:10] amplitude, [18] enable
#define REG_TONE_F    (*(volatile uint32_t *)0x600a0428) // [1:0] tone1 freq[1:0]
#define REG_TONE_MODE (*(volatile uint32_t *)0x600a040c) // [1:0] tone path enables

#define LINE_SAMPLES 254
#define LINES        262

typedef struct { uint32_t f, a; } wsample_t;

static inline uint32_t ccount(void) { return esp_cpu_get_cycle_count(); }

static inline void set_word(uint32_t w12, uint32_t a_base, uint32_t f_base)
{
    REG_TONE_F = (f_base & ~3u) | (w12 & 3);
    REG_TONE_A = (a_base & ~0x3ffu) | ((w12 >> 2) & 0x3ff);
}

static int cmd_rd(int argc, char **argv)
{
    if (argc < 2) return 1;
    uint32_t a = strtoul(argv[1], NULL, 0);
    int n = argc > 2 ? atoi(argv[2]) : 1;
    for (int i = 0; i < n; i++) printf("%08x: %08x\n", (unsigned)(a + 4 * i), (unsigned)*(volatile uint32_t *)(a + 4 * i));
    return 0;
}

static int cmd_wr(int argc, char **argv)
{
    if (argc < 3) return 1;
    *(volatile uint32_t *)strtoul(argv[1], NULL, 0) = strtoul(argv[2], NULL, 0);
    return 0;
}

// fmw <word12 signed>: static NCO offset while the CW tone runs
static int cmd_fmw(int argc, char **argv)
{
    if (argc < 2) return 1;
    int w = atoi(argv[1]);
    set_word((uint32_t)w & 0xfff, REG_TONE_A, REG_TONE_F);
    printf("A=%08x F=%08x M=%08x\n", (unsigned)REG_TONE_A, (unsigned)REG_TONE_F, (unsigned)REG_TONE_MODE);
    return 0;
}

static int cmd_fmbench(int argc, char **argv)
{
    uint32_t a = REG_TONE_A, f = REG_TONE_F;
    uint32_t t0 = ccount();
    for (int i = 0; i < 10000; i++) { REG_TONE_F = f; REG_TONE_A = a; }
    uint32_t t1 = ccount();
    for (int i = 0; i < 10000; i++) { REG_TONE_A = a; }
    uint32_t t2 = ccount();
    uint32_t t3 = ccount();
    for (int i = 0; i < 10000; i++) { (void)ccount(); }
    uint32_t t4 = ccount();
    printf("cyc/pair-of-stores %.2f, cyc/single-store %.2f, cyc/ccount read %.2f (t3-t2 %u)\n",
           (t1 - t0) / 10000.0, (t2 - t1) / 10000.0, (t4 - t3) / 10000.0, (unsigned)(t3 - t2));
    return 0;
}

// fmsq <wa> <wb> <half_cycles> <ms>: alternate two words, half_cycles CPU cycles each
static IRAM_ATTR int cmd_fmsq(int argc, char **argv)
{
    if (argc < 5) return 1;
    uint32_t wa = (uint32_t)atoi(argv[1]) & 0xfff, wb = (uint32_t)atoi(argv[2]) & 0xfff;
    uint32_t half = atoi(argv[3]);
    uint32_t ms = atoi(argv[4]);
    uint32_t a = REG_TONE_A, f = REG_TONE_F;
    uint32_t total = ms * 240000u;
    portDISABLE_INTERRUPTS();
    uint32_t t = ccount(), start = t;
    uint32_t w = wa;
    while (ccount() - start < total) {
        t += half;
        while ((int32_t)(ccount() - t) < 0) {}
        set_word(w, a, f);
        w = (w == wa) ? wb : wa;
    }
    portENABLE_INTERRUPTS();
    set_word(0, a, f);
    return 0;
}

static wsample_t *lines[8];
enum { L_SYNC_EQ, L_SYNC_SERR, L_BLANK, L_BARS, L_RAMP, L_WINDOW, L_NTYPES };

// v is video level in volts (-0.286 sync tip, 0 blank, 0.714 white); span is the sync-to-white swing in words
static uint32_t level_to_word(float v, float base, float span)
{
    float w = base + (v + 0.286f) * span;
    return (uint32_t)(int)lrintf(w) & 0xfff;
}

static void put(wsample_t *l, int i, float v, uint32_t a, uint32_t f, float base, float span)
{
    uint32_t w = level_to_word(v, base, span);
    l[i].f = (f & ~3u) | (w & 3);
    l[i].a = (a & ~0x3ffu) | ((w >> 2) & 0x3ff);
}

static void build_lines(float base, float span, uint32_t a, uint32_t f)
{
    for (int k = 0; k < L_NTYPES; k++) {
        if (!lines[k]) lines[k] = heap_caps_malloc(sizeof(wsample_t) * LINE_SAMPLES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    const int a0 = 38, aw = 211;
    for (int i = 0; i < LINE_SAMPLES; i++) {
        put(lines[L_SYNC_EQ], i, (i % 127) < 9 ? -0.286f : 0.0f, a, f, base, span);
        put(lines[L_SYNC_SERR], i, (i % 127) < 108 ? -0.286f : 0.0f, a, f, base, span);
        float hs = i < 19 ? -0.286f : 0.0f;
        int x = i - a0;
        float bar = hs, ramp = hs, win = hs;
        if (x >= 0 && x < aw) {
            bar = 0.714f * (7 - x * 8 / aw) / 7.0f;
            ramp = 0.714f * x / (float)(aw - 1);
            win = (x > aw / 4 && x < aw * 3 / 4) ? 0.714f : 0.357f;
            if (x < 4 || x > aw - 5) win = 0.0f;
        }
        put(lines[L_BLANK], i, hs, a, f, base, span);
        put(lines[L_BARS], i, bar, a, f, base, span);
        put(lines[L_RAMP], i, ramp, a, f, base, span);
        put(lines[L_WINDOW], i, win, a, f, base, span);
    }
}

static int line_type(int ln)
{
    if (ln < 3 || (ln >= 6 && ln < 9)) return L_SYNC_EQ;
    if (ln < 6) return L_SYNC_SERR;
    if (ln < 21) return L_BLANK;
    if (ln < 21 + 80) return L_BARS;
    if (ln < 21 + 160) return L_RAMP;
    return L_WINDOW;
}

static IRAM_ATTR void run_frames(int nframes, uint32_t spc, uint32_t line_cyc)
{
    static uint8_t types[LINES];
    for (int ln = 0; ln < LINES; ln++) types[ln] = line_type(ln);
    for (int fr = 0; fr < nframes; fr++) {
        portDISABLE_INTERRUPTS();
        uint32_t ls = ccount() + 2000;
        for (int ln = 0; ln < LINES; ln++) {
            const wsample_t *l = lines[types[ln]];
            uint32_t t = ls;
            for (int i = 0; i < LINE_SAMPLES; i++) {
                while ((int32_t)(ccount() - t) < 0) {}
                REG_TONE_F = l[i].f;
                REG_TONE_A = l[i].a;
                t += spc;
            }
            ls += line_cyc;
            while ((int32_t)(ccount() - ls) < 0) {}
        }
        portENABLE_INTERRUPTS();
    }
}

// fmtv <ms> <span_words_per_volt> <base_word> [sample_cycles] [line_cycles]
static int cmd_fmtv(int argc, char **argv)
{
    if (argc < 4) { printf("fmtv <ms> <span_words_per_volt> <base_word> [spc=60] [line=15253]\n"); return 1; }
    int ms = atoi(argv[1]);
    float span = atof(argv[2]), base = atof(argv[3]);
    uint32_t spc = argc > 4 ? atoi(argv[4]) : 60;
    uint32_t lc = argc > 5 ? atoi(argv[5]) : 15253;
    uint32_t a = REG_TONE_A, f = REG_TONE_F;
    build_lines(base, span, a, f);
    int nframes = (ms * 240000 + lc * LINES - 1) / (lc * LINES);
    if (nframes < 1) nframes = 1;
    run_frames(nframes, spc, lc);
    set_word(0, a, f);
    printf("fmtv done: %d frames, spc %u, line %u cyc\n", nframes, (unsigned)spc, (unsigned)lc);
    return 0;
}

void register_fm_cmd(void)
{
    static const esp_console_cmd_t cmds[] = {
        { .command = "rd", .help = "rd <addr> [n]", .func = cmd_rd },
        { .command = "wr", .help = "wr <addr> <val>", .func = cmd_wr },
        { .command = "fmw", .help = "fmw <word12>", .func = cmd_fmw },
        { .command = "fmbench", .help = "store timing", .func = cmd_fmbench },
        { .command = "fmsq", .help = "fmsq <wa> <wb> <half_cyc> <ms>", .func = cmd_fmsq },
        { .command = "fmtv", .help = "fmtv <ms> <span> <base> [spc] [line]", .func = cmd_fmtv },
    };
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) ESP_ERROR_CHECK(esp_console_cmd_register(&cmds[i]));
}
