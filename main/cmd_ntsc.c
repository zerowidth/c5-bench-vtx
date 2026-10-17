#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_console.h"
#include "esp_cpu.h"
#include "esp_rom_sys.h"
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

extern void nt_play(const uint32_t *const *list, const uint32_t *const *end, volatile uint32_t *reg, uint32_t hi);

#define REG_A (*(volatile uint32_t *)TONE_A)
#define REG_F (*(volatile uint32_t *)TONE_F)

// ntcal [halflines=400]: time nt_play on constant data, expect NT_HL cycles per half line
static int cmd_ntcal(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 400;
    uint32_t *buf = malloc(NT_WORDS * 4);
    uint32_t a = REG_A;
    for (int i = 0; i < NT_WORDS; i++) buf[i] = (a & 0x3ff) | ((a & 0x3ff) << 10) | ((a & 0x3ff) << 20);
    const uint32_t **list = malloc((n + 1) * sizeof(*list));
    for (int i = 0; i <= n; i++) list[i] = buf;
    portDISABLE_INTERRUPTS();
    uint32_t c0 = esp_cpu_get_cycle_count();
    nt_play(list, list + n + 1, (volatile uint32_t *)TONE_A, a & ~0x3ffu);
    uint32_t c1 = esp_cpu_get_cycle_count();
    portENABLE_INTERRUPTS();
    REG_A = a;
    vTaskDelay(pdMS_TO_TICKS(200));
    printf("%d half lines: %u cycles, %.3f per half line (want %.2f)\n", n, (unsigned)(c1 - c0), (c1 - c0) / (double)n, NT_HL);
    free(buf); free(list);
    return 0;
}

static nt_frame_t frame;

// ntx <ms> [base=0] [wpi=1.4] [pattern=0 bars|1 ramp|2 window|3 grey|4 blank] [burst=20] [sat=1] [mono=0] [dither=1]
// Plays 6 frames at a time with interrupts off, with a short gap between bursts so the system keeps running.
static int cmd_ntx(int argc, char **argv)
{
    int ms = argc > 1 ? atoi(argv[1]) : 1000;
    const int frames = 6;
    nt_cfg_t c = {.base = argc > 2 ? atof(argv[2]) : 0, .wpi = argc > 3 ? atof(argv[3]) : 1.4f, .burst = argc > 5 ? atof(argv[5]) : 20,
                  .sat = argc > 6 ? atof(argv[6]) : 1, .mono = argc > 7 ? atoi(argv[7]) : 0, .vstep = {80, 80}, .pattern = NT_BARS,
                  .dither = argc > 8 ? atoi(argv[8]) : 1};
    static const int ptype[] = {NT_BARS, NT_RAMP, NT_WINDOW, NT_GREY, NT_BLANK};
    int pi = argc > 4 ? atoi(argv[4]) : 0;
    c.pattern = ptype[pi < 0 || pi > 4 ? 0 : pi];
    uint32_t a0 = REG_A, f0 = REG_F;
    char key[96] = "";
    for (int i = 2; i < argc && i < 9; i++) { strncat(key, argv[i], 12); strcat(key, " "); }
    static char built[96];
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
    uint32_t t0 = esp_cpu_get_cycle_count();
    for (int b = 0; b < bursts; b++) {
        portDISABLE_INTERRUPTS();
        nt_play(list, list + NT_HALVES * frames + 1, (volatile uint32_t *)TONE_A, a0 & ~0x3ffu);
        portENABLE_INTERRUPTS();
        esp_rom_delay_us(300);
    }
    uint32_t t1 = esp_cpu_get_cycle_count();
    REG_A = a0; REG_F = f0;
    vTaskDelay(pdMS_TO_TICKS(100));
    printf("ntx: %d bursts of %d frames, %u cycles (%.1f per frame, want %.1f incl. gaps)\n", bursts, frames, (unsigned)(t1 - t0),
           (t1 - t0) / (double)(frames * bursts), NT_HALVES * NT_HL);
    free(list);
    return 0;
}

void register_ntsc_cmd(void)
{
    static const esp_console_cmd_t cmds[] = {
        { .command = "sbench", .help = "store timing", .func = cmd_sbench },
        { .command = "ntcal", .help = "ntcal [halflines]", .func = cmd_ntcal },
        { .command = "ntx", .help = "ntx <frames> [base wpi pattern burst sat mono dither]", .func = cmd_ntx },
    };
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) ESP_ERROR_CHECK(esp_console_cmd_register(&cmds[i]));
}
