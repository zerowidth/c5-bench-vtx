#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_console.h"
#include "esp_cpu.h"
#include "esp_rom_sys.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ntsc_gen.h"

#define TONE_A 0x600a041cu
#define TONE_F 0x600a0428u

#define R8(x) x x x x x x x x
#define R64(x) R8(R8(x))

static uint32_t sink[256];

static IRAM_ATTR int cmd_sbench(int argc, char **argv)
{
    uint32_t a = *(volatile uint32_t *)TONE_A, f = *(volatile uint32_t *)TONE_F;
    uint32_t t[8];
    volatile uint32_t *buf = sink;
    for (int i = 0; i < 256; i++) sink[i] = a;
    portDISABLE_INTERRUPTS();
    for (int pass = 0; pass < 2; pass++) { // second pass has warm instruction cache
        uint32_t c0 = esp_cpu_get_cycle_count();
        for (int i = 0; i < 100; i++) asm volatile(R64("sw %0, 0(%1)\n") :: "r"(a), "r"(TONE_A) : "memory");
        uint32_t c1 = esp_cpu_get_cycle_count();
        for (int i = 0; i < 100; i++) asm volatile(R64("sw %0, 0(%1)\n sw %2, 0(%3)\n") :: "r"(a), "r"(TONE_A), "r"(f), "r"(TONE_F) : "memory");
        uint32_t c2 = esp_cpu_get_cycle_count();
        for (int i = 0; i < 100; i++) asm volatile(R64("sw %0, 0(%1)\n") :: "r"(a), "r"(sink) : "memory");
        uint32_t c3 = esp_cpu_get_cycle_count();
        for (int i = 0; i < 100; i++) asm volatile(R64("lw t0, 0(%1)\n sw t0, 0(%0)\n") :: "r"(TONE_A), "r"(buf) : "memory", "t0");
        uint32_t c4 = esp_cpu_get_cycle_count();
        for (int i = 0; i < 100; i++) asm volatile(R64("nop\n") ::: "memory");
        uint32_t c5 = esp_cpu_get_cycle_count();
        // 8 nops between stores
        for (int i = 0; i < 100; i++) asm volatile(R8("sw %0, 0(%1)\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n") :: "r"(a), "r"(TONE_A) : "memory");
        uint32_t c6 = esp_cpu_get_cycle_count();
        t[0] = c1 - c0; t[1] = c2 - c1; t[2] = c3 - c2; t[3] = c4 - c3; t[4] = c5 - c4; t[5] = c6 - c5;
    }
    portENABLE_INTERRUPTS();
    printf("cycles/op: sw A %.2f | sw F+A pair %.2f | sw sram %.2f | lw+sw A %.2f | nop %.2f | sw+8nop (x8) %.2f\n",
           t[0] / 6400.0, t[1] / 6400.0, t[2] / 6400.0, t[3] / 6400.0, t[4] / 6400.0, t[5] / 800.0);
    return 0;
}

extern void nt_play(const uint32_t *const *list, const uint32_t *const *end, volatile uint32_t *reg, uint32_t hi, uint32_t passes);

#define REG_A (*(volatile uint32_t *)TONE_A)
#define REG_F (*(volatile uint32_t *)TONE_F)

// ntcal [halflines=400] [passes=1]: time nt_play on constant data, expect NT_HL cycles per half line
static int cmd_ntcal(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 400;
    uint32_t passes = argc > 2 ? atoi(argv[2]) : 1;
    uint32_t *buf = malloc(NT_WORDS * 4);
    uint32_t a = REG_A;
    for (int i = 0; i < NT_WORDS; i++) buf[i] = (a & 0x3ff) | ((a & 0x3ff) << 10) | ((a & 0x3ff) << 20);
    const uint32_t **list = malloc((n + 1) * sizeof(*list));
    for (int i = 0; i <= n; i++) list[i] = buf;
    portDISABLE_INTERRUPTS();
    uint32_t c0 = esp_cpu_get_cycle_count();
    nt_play(list, list + n + 1, (volatile uint32_t *)TONE_A, a & ~0x3ffu, passes);
    uint32_t c1 = esp_cpu_get_cycle_count();
    portENABLE_INTERRUPTS();
    REG_A = a;
    vTaskDelay(pdMS_TO_TICKS(200));
    printf("%d half lines x %u: %u cycles, %.3f per half line (want %.2f)\n", n, (unsigned)passes, (unsigned)(c1 - c0), (c1 - c0) / (double)n / passes, NT_HL);
    free(buf); free(list);
    return 0;
}

static nt_frame_t frame;
static char built[96]; // key of the configuration the table set in `frame` was built for

// ntx <ms> [base=-40] [wpi=1.4] [pattern=0 bars|1 ramp|2 window|3 grey|4 blank] [burst=20] [sat=1] [mono=0] [dither=1] [hue=0] [amp_end=-1] [seg=105] [ramp_frames=0] [gapless=0]
// amp_end: tone amplitude field (216 is backoff 0, 136 is backoff 80, 0.5 dB per unit) reached linearly by the end; seg: half lines per call, one amplitude each.
// Plays 6 frames at a time with interrupts off, with a short gap between bursts so the system keeps running.
static int cmd_ntx(int argc, char **argv)
{
    int ms = argc > 1 ? atoi(argv[1]) : 1000;
    int frames = 6;
    uint32_t t1x = 0;
    nt_cfg_t c = {.base = argc > 2 ? atof(argv[2]) : -40, .wpi = argc > 3 ? atof(argv[3]) : 1.4f, .burst = argc > 5 ? atof(argv[5]) : 20,
                  .sat = argc > 6 ? atof(argv[6]) : 1, .mono = argc > 7 ? atoi(argv[7]) : 0, .vstep = {80, 80}, .pattern = NT_BARS,
                  .dither = argc > 8 ? atoi(argv[8]) : 1, .hue = argc > 9 ? atof(argv[9]) : 0};
    static const int ptype[] = {NT_BARS, NT_RAMP, NT_WINDOW, NT_GREY, NT_BLANK};
    int pi = argc > 4 ? atoi(argv[4]) : 0;
    c.pattern = ptype[pi < 0 || pi > 4 ? 0 : pi];
    uint32_t a0 = REG_A, f0 = REG_F;
    char key[96] = "";
    for (int i = 2; i < argc && i < 10; i++) { strncat(key, argv[i], 12); strcat(key, " "); }
    if (strcmp(key, built)) {
        nt_build_frame(&frame, &c);
        strcpy(built, key);
    }
    if (frame.n != NT_HALVES) { printf("half line count %d, want %d\n", frame.n, NT_HALVES); return 1; }
    const uint32_t **list = malloc(sizeof(*list) * (NT_HALVES * frames + 1));
    for (int i = 0; i < frames; i++) memcpy(list + i * NT_HALVES, frame.list, NT_HALVES * sizeof(*list));
    list[NT_HALVES * frames] = frame.list[0];
    REG_F = f0 & ~3u;
    int bursts = (int)(ms * 240000.0 * 1.0 / (frames * NT_HALVES * NT_HL)) + 1;
    int amp0 = (a0 >> 10) & 0xff, amp1 = argc > 10 ? atoi(argv[10]) : -1;
    int seg = argc > 11 ? atoi(argv[11]) : 105;
    if (seg < 1 || seg > NT_HALVES * frames) seg = NT_HALVES * frames;
    uint32_t base_hi = a0 & ~0x3ffu & ~(0xffu << 10);
    uint32_t t0 = esp_cpu_get_cycle_count();
    if (argc > 13 && atoi(argv[13])) { // gapless: one call; needs the interrupt watchdog off, and ms below the task watchdog limit
        uint32_t passes = (uint32_t)(ms * 240000.0 / (NT_HALVES * NT_HL)) + 1;
        portDISABLE_INTERRUPTS();
        nt_play(frame.list, frame.list + NT_HALVES + 1, (volatile uint32_t *)TONE_A, base_hi | ((uint32_t)amp0 << 10), passes);
        portENABLE_INTERRUPTS();
        t1x = esp_cpu_get_cycle_count();
        bursts = passes; frames = 1;
        goto finish;
    }
    int rf = argc > 12 ? atoi(argv[12]) : 0;
    double total = rf > 0 ? rf * (double)NT_HALVES : bursts * frames * (double)NT_HALVES;
    int done = 0;
    for (int b = 0; b < bursts; b++) {
        portDISABLE_INTERRUPTS();
        for (int off = 0; off < NT_HALVES * frames; off += seg) {
            int n = off + seg > NT_HALVES * frames ? NT_HALVES * frames - off : seg;
            int amp = amp1 < 0 ? amp0 : amp0 + (int)lrint((amp1 - amp0) * fmod(done + off, total) / total);
            nt_play(list + off, list + off + n + 1, (volatile uint32_t *)TONE_A, base_hi | ((uint32_t)amp << 10), 1);
        }
        done += NT_HALVES * frames;
        portENABLE_INTERRUPTS();
        esp_rom_delay_us(300);
    }
finish:;
    uint32_t t1 = t1x ? t1x : esp_cpu_get_cycle_count();
    REG_A = a0; REG_F = f0;
    vTaskDelay(pdMS_TO_TICKS(100));
    printf("free heap %u, largest block %u\n", (unsigned)esp_get_free_heap_size(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    printf("ntx: %d bursts of %d frames, %u cycles (%.1f per frame, want %.1f incl. gaps)\n", bursts, frames, (unsigned)(t1 - t0),
           (t1 - t0) / (double)(frames * bursts), NT_HALVES * NT_HL);
    free(list);
    return 0;
}

// ntanim <ms> [frames=24]: a coloured block moving across a grey band, one table set per frame, looped from SRAM
#define ANIM_MAX 32
static uint32_t *blk_tab[ANIM_MAX][2][4];

static int cmd_ntanim(int argc, char **argv)
{
    int ms = argc > 1 ? atoi(argv[1]) : 3000;
    int nf = argc > 2 ? atoi(argv[2]) : 24;
    if (nf < 2 || nf > ANIM_MAX) { printf("frames 2..%d\n", ANIM_MAX); return 1; }
    nt_cfg_t c = {.base = -40, .wpi = 1.4f, .burst = 20, .sat = 1, .vstep = {80, 80}, .pattern = NT_GREY, .dither = 1, .hue = 0, .blk_w = 150};
    uint32_t a0 = REG_A, f0 = REG_F;
    nt_build_frame(&frame, &c); // grey picture, blank, eq and broad tables; its list is the template
    for (int i = 0; i < ANIM_MAX; i++)
        for (int hf = 0; hf < 2; hf++)
            for (int p = 0; p < 4; p++) { free(blk_tab[i][hf][p]); blk_tab[i][hf][p] = NULL; }
    strcpy(built, "anim");
    for (int i = 0; i < nf; i++) {
        c.blk_x = (754 - c.blk_w) * i / (nf - 1);
        c.blk_c = 1 + (i / 4) % 6;
        for (int hf = 0; hf < 2; hf++)
            for (int p = 0; p < 4; p++) {
                blk_tab[i][hf][p] = malloc(NT_WORDS * 4);
                if (!blk_tab[i][hf][p]) { printf("out of memory at frame %d\n", i); return 1; }
                nt_build_half(blk_tab[i][hf][p], NT_BLOCK, hf, p, &c);
            }
    }
    const int frames = 6;
    const uint32_t **list = malloc(sizeof(*list) * (NT_HALVES * frames + 1));
    if (!list) { printf("out of memory for the list\n"); return 1; }
    REG_F = f0 & ~3u;
    int bursts = (int)(ms * 240000.0 / (frames * NT_HALVES * NT_HL)) + 1;
    uint32_t hi = a0 & ~0x3ffu;
    uint32_t t0 = esp_cpu_get_cycle_count();
    int fi = 0;
    for (int b = 0; b < bursts; b++) {
        for (int k = 0; k < frames; k++, fi++) {
            int f = fi % nf, band_lo = NT_FIRST_LINE, n = 0;
            const uint32_t **l = list + k * NT_HALVES;
            for (int i = 0; i < NT_HALVES; i++) l[i] = frame.list[i];
            // the template's line half lines sit at fixed positions: line ln of field fld starts at half line fld*525 + 18 + 2*(ln - 10)
            for (int fld = 0; fld < 2; fld++)
                for (int y = 60; y < 180; y++) {
                    int h = fld * 525 + 18 + 2 * (NT_FIRST_ACTIVE + y - band_lo);
                    l[h] = blk_tab[f][0][h & 3];
                    l[h + 1] = blk_tab[f][1][(h + 1) & 3];
                    n++;
                }
        }
        list[NT_HALVES * frames] = list[0];
        portDISABLE_INTERRUPTS();
        nt_play(list, list + NT_HALVES * frames + 1, (volatile uint32_t *)TONE_A, hi, 1);
        portENABLE_INTERRUPTS();
        esp_rom_delay_us(100);
    }
    uint32_t t1 = esp_cpu_get_cycle_count();
    REG_A = a0; REG_F = f0;
    vTaskDelay(pdMS_TO_TICKS(100));
    printf("ntanim: %d frames of %d, %d bursts, %u cycles, free heap %u\n", nf, nf, bursts, (unsigned)(t1 - t0), (unsigned)esp_get_free_heap_size());
    free(list);
    return 0;
}

// ntbounce <ms> [colour=1..6] [positions=32] [w=120] [h=40]: a box bouncing diagonally over a grey band between bars and a ramp.
// Each horizontal position has its own tables, only for the halves of the line the box touches; vertical motion is just the list.
#define BOUNCE_MAX 40
#define BAND_TOP 50
#define BAND_END 190
static uint32_t *bnc_tab[BOUNCE_MAX][2][4];

static int tri(int i, int n) { int p = 2 * (n - 1); i %= p; return i < n ? i : p - i; }

static int cmd_ntbounce(int argc, char **argv)
{
    int ms = argc > 1 ? atoi(argv[1]) : 5000;
    int colour = argc > 2 ? atoi(argv[2]) : 1;
    int np = argc > 3 ? atoi(argv[3]) : 32;
    int w = argc > 4 ? atoi(argv[4]) : 120, bh = argc > 5 ? atoi(argv[5]) : 40;
    if (np < 2 || np > BOUNCE_MAX || colour < 0 || colour > 6 || bh < 1 || bh > BAND_END - BAND_TOP) { printf("bad arguments\n"); return 1; }
    nt_cfg_t c = {.base = -40, .wpi = 1.4f, .burst = 20, .sat = 1, .vstep = {BAND_TOP, BAND_END}, .pattern = NT_BLOCK, .dither = 1,
                  .hue = 0, .blk_w = w, .blk_c = colour};
    uint32_t a0 = REG_A, f0 = REG_F;
    nt_build_frame(&frame, &c);
    strcpy(built, "bounce");
    for (int i = 0; i < BOUNCE_MAX; i++)
        for (int hf = 0; hf < 2; hf++)
            for (int p = 0; p < 4; p++) { free(bnc_tab[i][hf][p]); bnc_tab[i][hf][p] = NULL; }
    // active columns that fall in the first half line, with a little margin for the samples that straddle it
    const int split = (int)((NT_LINE_US / 2 - 9.43f) * (754 / 52.65f));
    for (int i = 0; i < np; i++) {
        c.blk_x = (754 - w) * i / (np - 1);
        for (int hf = 0; hf < 2; hf++) {
            if (hf == 0 ? c.blk_x > split + 2 : c.blk_x + w < split - 2) continue;
            for (int p = 0; p < 4; p++) {
                bnc_tab[i][hf][p] = malloc(NT_WORDS * 4);
                if (!bnc_tab[i][hf][p]) { printf("out of memory at position %d\n", i); return 1; }
                nt_build_half(bnc_tab[i][hf][p], NT_BLOCK, hf, p, &c);
            }
        }
    }
    const uint32_t *grey[2][4];
    for (int hf = 0; hf < 2; hf++)
        for (int p = 0; p < 4; p++) grey[hf][p] = nt_get(&frame, NT_GREY, hf, p, &c);
    // One frame list patched in place. Each frame plays all but its last five half lines (lines 261 and 262, blank), and the
    // patching happens in their place, so the sync train stays on time with just two hsyncs missing before vsync.
    const uint32_t **list = malloc(sizeof(*list) * (NT_HALVES + 1));
    if (!list) { printf("out of memory for the list\n"); return 1; }
    memcpy(list, frame.list, (NT_HALVES + 1) * sizeof(*list));
    REG_F = f0 & ~3u;
    int nf = (int)(ms * 240000.0 / (NT_HALVES * NT_HL)) + 1, prev = -1;
    uint32_t hi = a0 & ~0x3ffu;
    portDISABLE_INTERRUPTS();
    uint32_t c0 = esp_cpu_get_cycle_count();
    for (int fi = 0; fi < nf; fi++) {
        int pos = tri(fi, np), y0 = BAND_TOP + 3 * tri(fi, (BAND_END - BAND_TOP - bh) / 3 + 1);
        for (int fld = 0; fld < 2; fld++) {
            int hp = fld * 525 + 18 + 2 * (NT_FIRST_ACTIVE + prev - NT_FIRST_LINE);
            if (prev >= 0) memcpy(list + hp, frame.list + hp, 2 * bh * sizeof(*list));
            for (int y = y0; y < y0 + bh; y++) {
                int h = fld * 525 + 18 + 2 * (NT_FIRST_ACTIVE + y - NT_FIRST_LINE);
                for (int hf = 0; hf < 2; hf++) {
                    const uint32_t *t = bnc_tab[pos][hf][(h + hf) & 3];
                    list[h + hf] = t ? t : grey[hf][(h + hf) & 3];
                }
            }
        }
        prev = y0;
        uint32_t due = c0 + (uint32_t)(uint64_t)llround(fi * (double)(NT_HALVES * NT_HL));
        while ((int32_t)(esp_cpu_get_cycle_count() - due) < 0) {
        }
        nt_play(list, list + NT_HALVES - 4, (volatile uint32_t *)TONE_A, hi, 1);
    }
    portENABLE_INTERRUPTS();
    REG_A = a0; REG_F = f0;
    vTaskDelay(pdMS_TO_TICKS(100));
    printf("ntbounce: %d positions, %d frames, free heap %u\n", np, nf, (unsigned)esp_get_free_heap_size());
    free(list);
    return 0;
}

void register_ntsc_cmd(void)
{
    static const esp_console_cmd_t cmds[] = {
        { .command = "sbench", .help = "store timing", .func = cmd_sbench },
        { .command = "ntanim", .help = "ntanim <ms> [frames]", .func = cmd_ntanim },
        { .command = "ntbounce", .help = "ntbounce <ms> [colour positions w h]", .func = cmd_ntbounce },
        { .command = "ntcal", .help = "ntcal [halflines]", .func = cmd_ntcal },
        { .command = "ntx", .help = "ntx <frames> [base wpi pattern burst sat mono dither]", .func = cmd_ntx },
    };
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) ESP_ERROR_CHECK(esp_console_cmd_register(&cmds[i]));
}
