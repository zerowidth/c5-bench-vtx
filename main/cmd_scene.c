#include <stdio.h>
#include <stdlib.h>
#include "esp_console.h"
#include "esp_cpu.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tile_scene.h"

#define TONE_A (*(volatile uint32_t *)0x600a041cu)
#define TONE_F (*(volatile uint32_t *)0x600a0428u)

extern void tl_play(const fam_p *const *list, const fam_p *const *end, volatile uint32_t *reg, uint32_t hi, uint32_t passes,
                    const uint32_t *off_row, const uint32_t *off_base);

#define TL_CALL_CYCLES 35  // from the tl_play call to its first store

static sc_t scene;
static int scene_ok;

static int ensure_scene(void)
{
    if (scene_ok) return 1;
    for (int i = 0; i < scene.nfam; i++) free(scene.mem[i]);
    scene.nfam = 0;
    scene_ok = sc_build(&scene);
    if (!scene_ok) printf("scene build failed: %d families, free heap %u\n", scene.nfam, (unsigned)esp_get_free_heap_size());
    return scene_ok;
}

// tlcal [halves=4000]: time tl_play over blank lines; the result is the half line length tlset wants
static int cmd_tlcal(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) & ~1 : 4000;
    if (n < 4 || !ensure_scene()) return 1;
    const fam_p **list = malloc((n + 1) * sizeof(*list));
    if (!list) return 1;
    for (int i = 0; i < n; i++) list[i] = scene.blank_line.h[i & 1];
    list[n] = list[0];
    uint32_t a = TONE_A;
    portDISABLE_INTERRUPTS();
    uint32_t c0 = esp_cpu_get_cycle_count();
    tl_play(list, list + n + 1, &TONE_A, a & ~0x3ffu, 1, tl_off[0], tl_off[0]);
    uint32_t c1 = esp_cpu_get_cycle_count();
    portENABLE_INTERRUPTS();
    TONE_A = a;
    vTaskDelay(pdMS_TO_TICKS(50));
    printf("%d half lines: %u cycles, %.3f a half line\n", n, (unsigned)(c1 - c0), (c1 - c0) / (double)n);
    free(list);
    return 0;
}

// tlset [hl gap dw base wpi burst]: timing calibration and levels; rebuilds the scene on the next run
static int cmd_tlset(int argc, char **argv)
{
    float *v[] = {&tl_cfg.hl, &tl_cfg.gap, &tl_cfg.dw, &tl_cfg.base, &tl_cfg.wpi, &tl_cfg.burst};
    for (int i = 1; i < argc && i <= 6; i++) { *v[i - 1] = atof(argv[i]); scene_ok = 0; }
    printf("hl %.3f gap %.3f dw %.2f base %.1f wpi %.2f burst %.1f\n", tl_cfg.hl, tl_cfg.gap, tl_cfg.dw, tl_cfg.base, tl_cfg.wpi, tl_cfg.burst);
    return 0;
}

// scene <ms> [first frame=0]: play the tile scene with interrupts off. Start the tone first (wifiscwout).
static int cmd_scene(int argc, char **argv)
{
    int ms = argc > 1 ? atoi(argv[1]) : 5000, f0 = argc > 2 ? atoi(argv[2]) : 0;
    if (!ensure_scene()) return 1;
    const double frame_c = SC_HALVES * (double)tl_cfg.hl;
    int nf = (int)(ms * 240000.0 / frame_c) + 1;
    uint32_t a0 = TONE_A, fr0 = TONE_F, hi = a0 & ~0x3ffu;
    TONE_F = fr0 & ~3u;
    uint32_t tip = hi | (tl_level(-40) & 0x3ffu), blank = hi | (tl_level(0) & 0x3ffu);
    int late = 0;
    uint32_t work = 0;
    sc_frame(&scene, f0);
    portDISABLE_INTERRUPTS();
    uint32_t c0 = esp_cpu_get_cycle_count() + 1000;
    for (int i = 0; i < nf; i++) {
        uint32_t due = c0 + (uint32_t)(uint64_t)llround(i * frame_c);
        if (i && (int32_t)(esp_cpu_get_cycle_count() - due) > 0) late++;
        while ((int32_t)(esp_cpu_get_cycle_count() - due) < 0) {
        }
        // frame i starts on half line 1050 i, so its phase class is 2 i mod 4; tl_play plays up to end - 2
        tl_play(scene.list, scene.list + SC_HALVES - SC_GAP + 1, &TONE_A, hi, 1, tl_off[(2 * i) & 3], tl_off[0]);
        uint32_t sync = due + (uint32_t)llround((SC_HALVES - SC_GAP) * (double)tl_cfg.hl) + TL_CALL_CYCLES;
        while ((int32_t)(esp_cpu_get_cycle_count() - sync) < 0) {
        }
        TONE_A = tip;
        while ((int32_t)(esp_cpu_get_cycle_count() - sync) < 1128) {  // 4.7 us
        }
        TONE_A = blank;
        sc_frame(&scene, f0 + i + 1);
        uint32_t w = esp_cpu_get_cycle_count() - sync;
        if (w > work) work = w;
    }
    portENABLE_INTERRUPTS();
    TONE_A = a0; TONE_F = fr0;
    vTaskDelay(pdMS_TO_TICKS(50));
    printf("scene: %d frames, %d late, gap work %u us, %d families, free heap %u\n", nf, late, (unsigned)(work / 240),
           scene.nfam, (unsigned)esp_get_free_heap_size());
    return 0;
}

void register_scene_cmd(void)
{
    static const esp_console_cmd_t cmds[] = {
        { .command = "tlcal", .help = "tlcal [halves]", .func = cmd_tlcal },
        { .command = "tlset", .help = "tlset [hl gap dw base wpi burst]", .func = cmd_tlset },
        { .command = "scene", .help = "scene <ms> [first frame]", .func = cmd_scene },
    };
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) ESP_ERROR_CHECK(esp_console_cmd_register(&cmds[i]));
}
