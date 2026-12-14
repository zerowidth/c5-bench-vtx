// Dump one NTSC frame from ntsc_gen.h as int16 NCO words, 456 per half line, and the store schedule to off.txt.
// usage: cc -O2 -Imain -o ntsc_dump tools/ntsc_dump.c -lm; ./ntsc_dump out.bin base wpi dither hue
#include <stdio.h>
#include <stdlib.h>
#include "ntsc_gen.h"
int main(int argc, char **argv) {
    nt_cfg_t c = {.base = atof(argv[2]), .wpi = atof(argv[3]), .burst = 20, .sat = 1, .mono = 0, .vstep = {80, 80},
                  .pattern = NT_BARS, .dither = atoi(argv[4]), .hue = atof(argv[5])};
    static nt_frame_t f;
    nt_build_frame(&f, &c);
    FILE *o = fopen(argv[1], "wb");
    for (int h = 0; h < f.n; h++)
        for (int w = 0; w < NT_WORDS; w++)
            for (int s = 0; s < 3; s++) {
                int v = (f.list[h][w] >> (10 * s)) & 0x3ff; if (v & 0x200) v -= 0x400;
                short sv = v; fwrite(&sv, 2, 1, o);
            }
    fclose(o);
    FILE *t = fopen("off.txt", "w"); for (int k = 0; k <= NT_SAMP; k++) fprintf(t, "%f\n", NT_OFF[k]); fclose(t);
    printf("halves %d samp %d\n", f.n, NT_SAMP);
}
