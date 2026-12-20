#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "esp_attr.h"
#include "esp_console.h"
#include "esp_cpu.h"
#include "esp_phy_cert_test.h"
#include "esp_system.h"
#include "nvs.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "driver/temperature_sensor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/gpio_ll.h"
#include "hal/usb_serial_jtag_ll.h"
#include "driver/usb_serial_jtag.h"
#include "tile_scene.h"

#define TONE_A (*(volatile uint32_t *)0x600a041cu)
#define TONE_F (*(volatile uint32_t *)0x600a0428u)

extern void tl_play(const fam_p *const *list, const fam_p *const *end, volatile uint32_t *reg, uint32_t hi, uint32_t passes,
                    const uint32_t *off_row, const uint32_t *off_base);

#define TL_CALL_CYCLES 35  // from the tl_play call to its first store

static sc_t scene;
static int scene_ok;
static int scene_shift;  // NCO words added to every sample since the build

static int ensure_scene(void)
{
    if (scene_ok) return 1;
    for (int i = 0; i < scene.nfam; i++) free(scene.mem[i]);
    scene.nfam = 0;
    scene_shift = 0;
    scene_ok = sc_build(&scene);
    if (!scene_ok) printf("scene build failed: %d families, free heap %u\n", scene.nfam, (unsigned)esp_get_free_heap_size());
    return scene_ok;
}

// CPU cycles tl_play takes per half line over n blank half lines, or 0 on failure
static double tl_time(int n)
{
    if (n < 4 || !ensure_scene()) return 0;
    const fam_p **list = malloc((n + 1) * sizeof(*list));
    if (!list) return 0;
    for (int i = 0; i < n; i++) list[i] = scene.blank_line.h[i & 1];
    list[n] = list[0];
    uint32_t a = TONE_A;
    portDISABLE_INTERRUPTS();
    uint32_t c0 = esp_cpu_get_cycle_count();
    tl_play(list, list + n + 1, &TONE_A, a & ~0x3ffu, 1, tl_off[0], tl_off[0]);
    uint32_t c1 = esp_cpu_get_cycle_count();
    portENABLE_INTERRUPTS();
    TONE_A = a;
    free(list);
    return (c1 - c0) / (double)n;
}

// tlcal [halves=4000]: time tl_play over blank lines; the result is the half line length tlset wants
static int cmd_tlcal(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) & ~1 : 4000;
    double hl = tl_time(n);
    if (!hl) return 1;
    vTaskDelay(pdMS_TO_TICKS(50));
    printf("%d half lines: %.3f cycles a half line\n", n, hl);
    return 0;
}

// After a power-on reset the radio register writes run about 12% slow until the next software reset, so every
// frame comes out late. Restart once if the tile player is slow; the flag stops a restart loop.
static RTC_NOINIT_ATTR uint32_t slow_restart;
static void fix_slow_boot(void)
{
    double hl = tl_time(1000);
    if (hl < tl_cfg.hl * 1.02) {
        slow_restart = 0;
        return;
    }
    if (slow_restart != 0x510e) {
        slow_restart = 0x510e;
        esp_restart();
    }
    printf("tile player still slow after a restart: %.0f cycles a half line, %.0f expected\n", hl, tl_cfg.hl);
}

// tlset [hl gap dw base wpi burst]: timing calibration and levels; rebuilds the scene on the next run
static int cmd_tlset(int argc, char **argv)
{
    float *v[] = {&tl_cfg.hl, &tl_cfg.gap, &tl_cfg.dw, &tl_cfg.base, &tl_cfg.wpi, &tl_cfg.burst};
    for (int i = 1; i < argc && i <= 6; i++) { *v[i - 1] = atof(argv[i]); scene_ok = 0; }
    printf("hl %.3f gap %.3f dw %.2f base %.1f wpi %.2f burst %.1f\n", tl_cfg.hl, tl_cfg.gap, tl_cfg.dw, tl_cfg.base, tl_cfg.wpi, tl_cfg.burst);
    return 0;
}

// Move the whole scene by dq NCO words (about 150 kHz each), for channels between the PHY's own.
static void shift_scene(int dq)
{
    if (dq == scene_shift) return;
    int d = dq - scene_shift;
    for (int f = 0; f < scene.nfam; f++)
        for (int w = 0; w < TL_FAM_WORDS; w++) {
            uint32_t v = scene.mem[f][w], o = 0;
            for (int k = 0; k < 3; k++) o |= (((v >> (10 * k)) + d) & 0x3ffu) << (10 * k);
            scene.mem[f][w] = o;
        }
    scene_shift = dq;
}

// Console bytes read during play, up to a line end. The console driver can't run with interrupts off, and bytes left
// in the FIFO for it lose the first one, so play reads them itself.
static char line[128];
static int line_n;

// Echoes straight into the USB FIFO, so it works with interrupts off. The FIFO is busy until the host takes each
// write, so callers echo a whole batch at once.
static void echo(const char *t, int n)
{
    if (n && usb_serial_jtag_ll_txfifo_writable()) {
        usb_serial_jtag_ll_write_txfifo((const uint8_t *)t, n);
        usb_serial_jtag_ll_txfifo_flush();
    }
}

// The console's VFS drops output while it thinks the host is gone, which it decides from USB SOF checks in the tick
// interrupt, so it does after a stretch with interrupts off. It also drops output when the FIFO is still busy with the
// echo. Let a few ticks run and the echo go out before a command prints.
static void wait_console(void)
{
    for (int i = 0; i < 20 && !usb_serial_jtag_is_connected(); i++) vTaskDelay(1);
    uint32_t t0 = esp_cpu_get_cycle_count();
    while (!usb_serial_jtag_ll_txfifo_writable() && esp_cpu_get_cycle_count() - t0 < 240000 * 20) {
    }
}

static bool take_input(void)
{
    uint8_t buf[64];
    char out[64 * 3];
    int n = usb_serial_jtag_ll_read_rxfifo(buf, sizeof buf), k = 0;
    bool done = false;
    for (int i = 0; i < n && !done; i++) {
        if (buf[i] == '\r' || buf[i] == '\n') {
            k += sprintf(out + k, "\r\n%s", line_n ? "" : "vtx> ");
            done = line_n;
        } else if ((buf[i] == 8 || buf[i] == 127) && line_n) {
            line_n--;
            k += sprintf(out + k, "\b \b");
        } else if (buf[i] >= ' ' && line_n < (int)sizeof line - 1) {
            line[line_n++] = buf[i];
            out[k++] = buf[i];
        }
    }
    echo(out, k);
    return done;
}

#define LED CONFIG_BENCH_VTX_LED_GPIO
#ifdef CONFIG_BENCH_VTX_LED_ACTIVE_LOW
#define LED_LIT 0
#else
#define LED_LIT 1
#endif

static void led_init(void)
{
#if LED >= 0
    gpio_reset_pin(LED);
    gpio_set_direction(LED, GPIO_MODE_OUTPUT);
#endif
}

// A bare register write, so it can run between frames with interrupts off.
static inline void led(bool lit)
{
#if LED >= 0
    gpio_ll_set_level(&GPIO, LED, lit ? LED_LIT : !LED_LIT);
#endif
}

// Play frames f0.. with interrupts off until nf frames (nf < 0: no limit) or, with stop_on_input, a whole line typed
// on the console (left in line[]). Returns the frames played. The tone must be on.
static int play(int f0, int nf, bool stop_on_input, int *late, uint32_t *work)
{
    const double frame_c = SC_HALVES * (double)tl_cfg.hl;
    uint32_t a0 = TONE_A, fr0 = TONE_F, hi = a0 & ~0x3ffu;
    TONE_F = fr0 & ~3u;
    uint32_t tip = hi | ((tl_level(-40) + scene_shift) & 0x3ffu), blank = hi | ((tl_level(0) + scene_shift) & 0x3ffu);
    *late = 0;
    *work = 0;
    sc_frame(&scene, f0);
    portDISABLE_INTERRUPTS();
    uint32_t c0 = esp_cpu_get_cycle_count() + 1000;
    int i = 0;
    for (; nf < 0 || i < nf; i++) {
        uint32_t due = c0 + (uint32_t)(uint64_t)llround(i * frame_c);
        if (i && (int32_t)(esp_cpu_get_cycle_count() - due) > 0) ++*late;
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
        led(((f0 + i) / 15) & 1);  // about 1 Hz
        if (stop_on_input && usb_serial_jtag_ll_rxfifo_data_available() && take_input()) { i++; break; }
        sc_frame(&scene, f0 + i + 1);
        uint32_t w = esp_cpu_get_cycle_count() - sync;
        if (w > *work) *work = w;
    }
    portENABLE_INTERRUPTS();
    TONE_A = a0; TONE_F = fr0;
    return i;
}

// Broadcast in the background: the task plays the scene until a command line is typed, runs it, then resumes where
// it stopped.
static struct {
    volatile bool on;  // starts on, so a board broadcasts as soon as it's plugged in
    volatile int mhz, backoff;
    TaskHandle_t task;
} bc = {.on = true, .mhz = 5658, .backoff = 60};  // R1, about 2 mW

static struct {
    int64_t on_since;  // us, when the current broadcast started
    int frames, late;  // of the current broadcast
} st;

// tx's last state, channel and backoff survive a reboot.
static void bc_load(void)
{
    nvs_handle_t h;
    if (nvs_open("vtx", NVS_READONLY, &h) != ESP_OK) return;
    int32_t v;
    if (nvs_get_i32(h, "on", &v) == ESP_OK) bc.on = v;
    if (nvs_get_i32(h, "mhz", &v) == ESP_OK) bc.mhz = v;
    if (nvs_get_i32(h, "backoff", &v) == ESP_OK) bc.backoff = v;
    nvs_close(h);
}

static void bc_save(void)
{
    nvs_handle_t h;
    if (nvs_open("vtx", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_i32(h, "on", bc.on);
    nvs_set_i32(h, "mhz", bc.mhz);
    nvs_set_i32(h, "backoff", bc.backoff);
    nvs_commit(h);
    nvs_close(h);
}

static const char *const bands = "ABEFRL";
static const int band_mhz[6][8] = {
    {5865, 5845, 5825, 5805, 5785, 5765, 5745, 5725}, {5733, 5752, 5771, 5790, 5809, 5828, 5847, 5866},
    {5705, 5685, 5665, 5645, 5885, 5905, 5925, 5945}, {5740, 5760, 5780, 5800, 5820, 5840, 5860, 5880},
    {5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917}, {5362, 5399, 5436, 5473, 5510, 5547, 5584, 5621},
};

// "R1", "f4" or MHz; 0 if not a channel this can reach.
static int parse_channel(const char *a)
{
    const char *b = strchr(bands, a[0] & ~0x20);
    if (b && a[0] && a[1] >= '1' && a[1] <= '8' && !a[2]) return band_mhz[b - bands][a[1] - '1'];
    int m = atoi(a);
    return m >= 5150 && m <= 5950 ? m : 0;
}

// The PHY tone sits on a Wi-Fi channel (5000 + 5 ch MHz); the NCO covers the rest, about +-60 MHz.
static int wifi_channel(int mhz)
{
    static const int ok[] = {36, 40, 44, 48, 52, 56, 60, 64, 100, 104, 108, 112, 116, 120, 124, 128, 132, 136, 140, 144,
                             149, 153, 157, 161, 165, 169, 173, 177};
    int best = ok[0];
    for (size_t i = 0; i < sizeof(ok) / sizeof(ok[0]); i++)
        if (abs(5000 + 5 * ok[i] - mhz) < abs(5000 + 5 * best - mhz)) best = ok[i];
    return best;
}

// The NCO step is 150 kHz near zero and about 154 kHz tens of words out (P4USB, 2026-12-14).
static int offset_words(int mhz) { return (int)lrintf((mhz - (5000 + 5 * wifi_channel(mhz))) * 1000 / 154.0f); }

static void bc_task(void *arg)
{
    int frame = 0, tone_mhz = 0, tone_backoff = -1;
    printf("vtx> ");
    fflush(stdout);
    for (;;) {
        int mhz = bc.mhz, backoff = bc.backoff, late;
        uint32_t work;
        if (bc.on && !ensure_scene()) bc.on = false;
        if (!bc.on) {
            led(true);
            if (tone_mhz) { esp_phy_wifi_tx_tone(0, wifi_channel(tone_mhz), 0); tone_mhz = 0; }
            if (!(usb_serial_jtag_ll_rxfifo_data_available() && take_input())) {
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            goto run;
        }
        if (mhz != tone_mhz || backoff != tone_backoff) {
            if (tone_mhz) esp_phy_wifi_tx_tone(0, wifi_channel(tone_mhz), 0);
            esp_phy_wifi_tx_tone(1, wifi_channel(mhz), backoff);
            tone_mhz = mhz;
            tone_backoff = backoff;
        }
        shift_scene(offset_words(mhz));
        int nf = play(frame, -1, true, &late, &work);
        frame += nf;
        st.frames += nf;
        st.late += late;
    run:
        line[line_n] = 0;
        line_n = 0;
        int ret;
        wait_console();
        esp_err_t err = esp_console_run(line, &ret);
        if (err == ESP_ERR_NOT_FOUND) printf("Unrecognized command\n");
        else if (err == ESP_OK && ret) printf("Command returned non-zero error code: 0x%x\n", ret);
        printf("vtx> ");
        fflush(stdout);
        fsync(fileno(stdout));  // sends the prompt, which has no newline to flush it
    }
}

static temperature_sensor_handle_t tsens;

static void print_duration(const char *label, int64_t us)
{
    int s = (int)(us / 1000000);
    if (s >= 3600) printf("%s%dh%02dm", label, s / 3600, s / 60 % 60);
    else printf("%s%dm%02ds", label, s / 60, s % 60);
}

static void tx_status(void)
{
    if (bc.on) {
        print_duration("broadcast  on for ", esp_timer_get_time() - st.on_since);
        printf(", %d frames, %d late\n", st.frames, st.late);
    } else {
        printf("broadcast  off\n");
    }
    printf("channel    ");
    int named = 0;
    for (int b = 0; b < 6; b++)
        for (int n = 0; n < 8; n++)
            if (band_mhz[b][n] == bc.mhz) printf("%s%c%d", named++ ? "/" : "", bands[b], n + 1);
    printf("%s%d MHz (Wi-Fi channel %d %+d NCO words)\n", named ? ", " : "", bc.mhz, wifi_channel(bc.mhz), offset_words(bc.mhz));
    // backoff 0 taken as the datasheet's 18 dBm, so only an estimate
    printf("power      backoff %d, about %.1f mW\n", bc.backoff, powf(10, (18 - bc.backoff / 4.0f) / 10));
    float t;
    printf("chip       ");
    if (tsens && temperature_sensor_get_celsius(tsens, &t) == ESP_OK) printf("%.0f C, ", t);
    print_duration("up ", esp_timer_get_time());
    printf(", %u KB heap free\n", (unsigned)esp_get_free_heap_size() / 1024);
    uint8_t m[6];
    esp_read_mac(m, ESP_MAC_BASE);
    printf("board      MAC %02X:%02X:%02X:%02X:%02X:%02X\n", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static int cmd_status(int argc, char **argv)
{
    tx_status();
    return 0;
}

// tx [on|off] [channel] [backoff]: broadcast the scene in the background. Commands run in the broadcast task
// between frames, so a command that blocks keeps it off the air.

static int cmd_tx(int argc, char **argv)
{
    int i = 1;
    bool on = bc.on;
    if (i < argc && !strcasecmp(argv[i], "on")) { on = true; i++; }
    else if (i < argc && !strcasecmp(argv[i], "off")) { on = false; i++; }
    if (i < argc) {
        int m = parse_channel(argv[i]);
        if (!m || abs(offset_words(m)) > 400) { printf("unknown or unreachable channel %s\n", argv[i]); return 1; }
        bc.mhz = m;
        i++;
    }
    if (i < argc) {
        int b = atoi(argv[i]);
        if (b < 0 || b > 80) { printf("backoff is 0 to 80 (0.25 dB steps)\n"); return 1; }
        bc.backoff = b;
    }
    if (on && !bc.on) {
        st.on_since = esp_timer_get_time();
        st.frames = st.late = 0;
    }
    bc.on = on;
    bc_save();
    tx_status();
    return 0;
}

// scene <ms> [first frame=0]: play the scene in the foreground with interrupts off, on tx's channel and backoff, and
// print its timing.
static int cmd_scene(int argc, char **argv)
{
    if (bc.on) { printf("stop tx first\n"); return 1; }
    int ms = argc > 1 ? atoi(argv[1]) : 5000, f0 = argc > 2 ? atoi(argv[2]) : 0, late;
    uint32_t work;
    if (!ensure_scene()) return 1;
    shift_scene(offset_words(bc.mhz));
    esp_phy_wifi_tx_tone(1, wifi_channel(bc.mhz), bc.backoff);
    int nf = play(f0, (int)(ms * 240000.0 / (SC_HALVES * tl_cfg.hl)) + 1, false, &late, &work);
    esp_phy_wifi_tx_tone(0, wifi_channel(bc.mhz), 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    printf("scene: %d frames, %d late, gap work %u us, %d families, free heap %u\n", nf, late, (unsigned)(work / 240),
           scene.nfam, (unsigned)esp_get_free_heap_size());
    return 0;
}

void register_scene_cmd(void)
{
    bc_load();
    led_init();
    led(true);
    fix_slow_boot();
    st.on_since = esp_timer_get_time();
    temperature_sensor_config_t tc = TEMPERATURE_SENSOR_CONFIG_DEFAULT(20, 100);
    if (temperature_sensor_install(&tc, &tsens) != ESP_OK || temperature_sensor_enable(tsens) != ESP_OK) tsens = NULL;
    static const esp_console_cmd_t cmds[] = {
        { .command = "tx", .hint = "[on|off] [channel] [backoff]",
          .help = "Broadcast the test scene in the background; returns at once. Channel is R1, F4, ... or MHz. Backoff is "
                  "0 (full power) to 80 in 0.25 dB steps (default 60). Settings and on/off survive a reboot. "
                  "With no arguments, shows the status.", .func = cmd_tx },
        { .command = "status", .help = "Show the broadcast state, channel, power, chip temperature and uptime.",
          .func = cmd_status },
        { .command = "scene", .hint = "[ms=5000] [first frame]",
          .help = "Play the scene in the foreground on tx's channel for ms (console blocked), then print frame timing. "
                  "tx must be off.", .func = cmd_scene },
        { .command = "tlcal", .hint = "[halves]", .help = "Time the tile player against the cycle counter.", .func = cmd_tlcal },
        { .command = "tlset", .hint = "[hl gap dw base wpi burst]",
          .help = "Show or set the timing model the scene is built from; the next tx or scene rebuilds it.", .func = cmd_tlset },
    };
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) ESP_ERROR_CHECK(esp_console_cmd_register(&cmds[i]));
    xTaskCreate(bc_task, "bc", 6144, NULL, 1, &bc.task);
}
