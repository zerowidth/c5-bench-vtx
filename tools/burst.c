// FM-demodulate a P4 I/Q capture (40 MS/s u16le, I low, Q high), find hsyncs, report per-line burst amplitude, phase and subcarrier frequency.
// usage: burst in.bin [ire_per_MHz=0: derive from sync tip vs blanking]
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <stdint.h>
#include <complex.h>
#define FS 40e6
#define W 4
static int cmpf(const void *a, const void *b) { float x = *(float *)a, y = *(float *)b; return (x > y) - (x < y); }
int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); fseek(f, 0, SEEK_END); long sz = ftell(f); rewind(f);
    uint16_t *w = malloc(sz); fread(w, 1, sz, f); fclose(f);
    long n = sz / 2, skip = 64;
    float *fr = calloc(n, sizeof(float)), *sm = calloc(n, sizeof(float));
    double pi = 0, pq = 0;
    for (long i = skip; i < n; i++) {
        double Iv = (int8_t)(w[i] & 255), Qv = (int8_t)(w[i] >> 8);
        double re = Iv * pi + Qv * pq, im = Qv * pi - Iv * pq;
        fr[i] = i > skip ? atan2(im, re) * FS / (2 * M_PI) / 1e6 : 0;
        pi = Iv; pq = Qv;
    }
    double acc = 0;
    for (long i = skip; i < n; i++) { acc += fr[i]; if (i - skip >= W) acc -= fr[i - W]; sm[i] = acc / W; }
    // hsync: falling crossings of the midpoint between blanking and sync tip, using percentiles of the smoothed frequency
    long m = n - skip - W; float *srt = malloc(sizeof(float) * m);
    for (long i = 0; i < m; i++) srt[i] = sm[skip + W + i];
    qsort(srt, m, sizeof(float), cmpf);
    float lo = srt[m / 50], hi = srt[m - m / 50 - 1];
    float tip = lo; // sync tip is held 4.7 us, so a low percentile of the 16-sample average sits on it
    float *s16 = calloc(n, sizeof(float));
    for (long i = skip + 16; i < n - 16; i++) { double a = 0; for (int k = -8; k < 8; k++) a += fr[i + k]; s16[i] = a / 16; }
    for (long i = 0; i < m; i++) srt[i] = s16[skip + 16 + i % (n - skip - 32)];
    qsort(srt, m, sizeof(float), cmpf);
    tip = srt[m / 40];
    long hs[1000]; int nh = 0;
    for (long i = skip + W; i < n - 400 && nh < 1000; i++) {
        if (s16[i - 1] > tip + 0.75f && s16[i] <= tip + 0.75f) {
            int ok = 1;
            for (int k = 20; k < 150; k++) if (s16[i + k] > tip + 1.0f) { ok = 0; break; }
            if (ok && (nh == 0 || i - hs[nh - 1] > 1000)) hs[nh++] = i;
        }
    }
    printf("freq range %.2f..%.2f MHz, sync tip ~%.2f, %d hsyncs\n", lo, hi, tip, nh);
    if (nh < 4) return 1;
    // blanking level: mean of the back porch after the burst (8.0..9.0 us)
    double bl = 0; int nb = 0;
    for (int i = 0; i < nh; i++) for (long k = hs[i] + 330; k < hs[i] + 370; k++) { bl += sm[k]; nb++; }
    bl /= nb;
    double st = 0; nb = 0;
    for (int i = 0; i < nh; i++) for (long k = hs[i] + 40; k < hs[i] + 160; k++) { st += sm[k]; nb++; }
    st /= nb;
    double mhz_per_ire = (bl - st) / 40.0;
    printf("blanking %.3f MHz, sync tip %.3f MHz => %.1f kHz/IRE\n", bl, st, mhz_per_ire * 1e3);
    double sp = 0; int ns = 0;
    for (int i = 1; i < nh; i++) { double d = (hs[i] - hs[i - 1]) / FS * 1e6; if (d > 60 && d < 67) { sp += d; ns++; } }
    printf("line period mean %.4f us over %d lines (%.3f kHz)\n", sp / ns, ns, ns * 1e3 / sp);
    // burst: samples 5.6..7.6 us after the sync edge. Correlate with 3.579545 MHz at the absolute sample index.
    double fref = 3.579545e6;
    double complex prev = 0; double amps = 0, ampq = 0, dphs = 0, dphq = 0; int na = 0, nd = 0;
    for (int i = 0; i < nh; i++) {
        double complex c = 0; int cnt = 0;
        for (long k = hs[i] + 225; k < hs[i] + 305; k++) { c += (sm[k] - bl) * cexp(-I * 2 * M_PI * fref * k / FS); cnt++; }
        c = c * 2 / cnt / mhz_per_ire; // peak IRE
        double a = cabs(c);
        amps += a; ampq += a * a; na++;
        if (i > 0 && hs[i] - hs[i - 1] < 67 * FS / 1e6) { double d = carg(c * conj(prev)); dphs += d; dphq += d * d; nd++; }
        prev = c;
        if (i >= 100 && i < 116) printf("  line %d: burst %.1f IRE pk, phase %.1f deg\n", i, a, carg(c) * 180 / M_PI);
    }
    printf("burst amplitude mean %.1f IRE peak (rms spread %.1f)\n", amps / na, sqrt(ampq / na - (amps / na) * (amps / na)));
    double md = dphs / nd;
    printf("line-to-line burst phase step %.1f deg (rms spread %.1f) against a 3.579545 MHz reference\n", md * 180 / M_PI, sqrt(dphq / nd - md * md) * 180 / M_PI);
    double fb = fref + md / (2 * M_PI * (sp / ns * 1e-6));
    printf("=> burst frequency %.0f Hz (nominal 3579545)\n", fb);
    return 0;
}
