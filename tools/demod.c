// FM-demodulate a P4 I/Q capture (u16le words, I low byte, Q high byte, 40 MS/s), find hsync, write a PGM.
// usage: demod in.bin out.pgm [invert=0] [smooth=16]
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <stdint.h>
static int cmpf(const void *a, const void *b) { float x = *(float *)a, y = *(float *)b; return (x > y) - (x < y); }
int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); fseek(f, 0, SEEK_END); long sz = ftell(f); rewind(f);
    uint16_t *w = malloc(sz); fread(w, 1, sz, f); fclose(f);
    long n = sz / 2, skip = 64; int invert = argc > 3 ? atoi(argv[3]) : 0, W = argc > 4 ? atoi(argv[4]) : 16;
    const double fs = 40e6;
    float *fr = malloc(sizeof(float) * n);
    double pi = 0, pq = 0;
    for (long i = skip; i < n; i++) {
        double I = (int8_t)(w[i] & 255), Q = (int8_t)(w[i] >> 8);
        double re = I * pi + Q * pq, im = Q * pi - I * pq;
        fr[i] = (i > skip) ? atan2(im, re) * fs / (2 * M_PI) / 1e6 : 0;
        pi = I; pq = Q;
    }
    float *sm = malloc(sizeof(float) * n); double acc = 0;
    for (long i = skip; i < n; i++) { acc += fr[i]; if (i - skip >= W) acc -= fr[i - W]; sm[i] = acc / W; }
    long m = n - skip - W; float *srt = malloc(sizeof(float) * m);
    for (long i = 0; i < m; i++) srt[i] = sm[skip + W + i] * (invert ? -1 : 1);
    qsort(srt, m, sizeof(float), cmpf);
    float lo = srt[m / 100], hi = srt[m - m / 100 - 1], thr = lo + 0.3f * (hi - lo);
    printf("samples %ld (%.1f ms), freq range lo %.2f hi %.2f MHz, thr %.2f\n", n, n / fs * 1e3, lo, hi, thr);
    long edges[2000], widths[2000]; int ne = 0, low = 0; long start = 0;
    for (long i = skip + W; i < n; i++) {
        float v = sm[i] * (invert ? -1 : 1);
        if (!low && v < thr) { low = 1; start = i; }
        else if (low && v > thr + 0.1f * (hi - lo)) { low = 0; if (ne < 2000) { edges[ne] = start; widths[ne++] = i - start; } }
    }
    int nh = 0; long hs[2000];
    for (int i = 0; i < ne; i++) { double us = widths[i] / fs * 1e6; if (us > 3.0 && us < 6.5) hs[nh++] = edges[i]; }
    printf("low pulses %d, hsync-width (3-6.5us) %d\n", ne, nh);
    double sp[2000]; int ns = 0;
    for (int i = 1; i < nh; i++) { double us = (hs[i] - hs[i - 1]) / fs * 1e6; if (us > 55 && us < 75) sp[ns++] = us; }
    if (ns < 2) { printf("no regular hsync\n"); return 1; }
    double mean = 0, var = 0; for (int i = 0; i < ns; i++) mean += sp[i]; mean /= ns;
    for (int i = 0; i < ns; i++) var += (sp[i] - mean) * (sp[i] - mean);
    printf("hsync spacing: %d intervals, mean %.3f us (%.2f kHz), std %.3f us\n", ns, mean, 1e3 / mean, sqrt(var / ns));
    int cols = 508; double ll = mean * 1e-6 * fs; int rows = 0; unsigned char *img = malloc(cols * nh);
    for (int i = 0; i < nh; i++) {
        long s0 = hs[i]; if (s0 + (long)ll + 1 >= n) break;
        for (int c = 0; c < cols; c++) {
            long k = s0 + (long)(c * ll / cols); float v = sm[k] * (invert ? -1 : 1);
            float g = (v - lo) / (hi - lo); g = g < 0 ? 0 : g > 1 ? 1 : g; img[rows * cols + c] = (unsigned char)(g * 255);
        }
        rows++;
    }
    FILE *o = fopen(argv[2], "wb"); fprintf(o, "P5\n%d %d\n255\n", cols, rows); fwrite(img, 1, cols * rows, o); fclose(o);
    printf("wrote %s %dx%d\n", argv[2], cols, rows);
}
