// Host test: write the generated frame's words to a file. usage: ntsc_host out.bin
#include <stdio.h>
#include "../main/ntsc_gen.h"
int main(int argc, char **argv)
{
    static nt_frame_t f;
    nt_cfg_t c = {.base = 2048, .wpi = 0.5f, .burst = 20, .sat = 1, .vstep = {80, 80}, .pattern = NT_BARS};
    nt_build_frame(&f, &c);
    static uint16_t out[NT_FRAME_SAMPLES];
    uint32_t pos = 0;
    for (int k = 0; k < f.nchunks; k++) {
        if (f.chunks[k].start != pos) { fprintf(stderr, "gap at chunk %d: %u vs %u\n", k, (unsigned)f.chunks[k].start, (unsigned)pos); return 1; }
        for (int i = 0; i < f.chunks[k].n; i++) out[pos++] = f.chunks[k].w[i];
    }
    fprintf(stderr, "%d chunks, %u samples (want %d)\n", f.nchunks, (unsigned)pos, NT_FRAME_SAMPLES);
    FILE *o = fopen(argv[1], "wb"); fwrite(out, 2, pos, o); fclose(o);
    return pos == NT_FRAME_SAMPLES ? 0 : 1;
}
