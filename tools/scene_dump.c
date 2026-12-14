// Play the tile scene on the host the way tl_play does and dump frame fi as int16 NCO words (456 a half line), with the
// modelled store times in off.txt, for tools/txsim.py sim.
// usage: cc -O2 -Imain -o scene_dump tools/scene_dump.c -lm; ./scene_dump out.bin [frame]
#include <stdio.h>
#include "tile_scene.h"

int main(int argc, char **argv)
{
    static sc_t s;
    if (!sc_build(&s)) { printf("build failed (%d families)\n", s.nfam); return 1; }
    int fi = argc > 2 ? atoi(argv[2]) : 0;
    sc_frame(&s, fi);
    FILE *o = fopen(argv[1], "wb");
    for (int h = 0; h < SC_HALVES; h++) {
        int c = (2 * fi + h) & 3;
        for (int g = 0; g < TL_NG; g++) {
            const uint32_t *v = s.list[h][g] + tl_off[c][g] / 4;
            for (int w = 0; w < 8; w++)
                for (int k = 0; k < 3; k++) {
                    int x = (v[w] >> (10 * k)) & 0x3ff;
                    short sv = x & 0x200 ? x - 0x400 : x;
                    fwrite(&sv, 2, 1, o);
                }
        }
    }
    fclose(o);
    FILE *t = fopen("off.txt", "w");
    for (int g = 0; g < TL_NG; g++)
        for (int k = 0; k < 24; k++) fprintf(t, "%f\n", tl_start(g) + tl_local(g, k));
    fprintf(t, "%f\n", tl_cfg.hl);
    fclose(t);
    printf("%d families, %d KB\n", s.nfam, s.nfam * TL_FAM_WORDS * 4 / 1024);
    return 0;
}
