// Render the tile scene as the picture it describes, with no transmitter or decoder in the loop: frames f0, f0 + step,
// ... as raw RGB, 744 by 240 (one pixel a sample, the first field), on stdout.
// usage: cc -O2 -Imain -o scene_render tools/scene_render.c -lm; ./scene_render frames [step=1] [f0=0] > out.rgb
#define SC_SPECS
#include <stdio.h>
#include "tile_scene.h"

static float clamp1(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void rgb(tl_col_t c, uint8_t *o)
{
    float r = c.y + c.v / 0.877f, b = c.y + c.u / 0.492f, g = (c.y - 0.299f * r - 0.114f * b) / 0.587f;
    o[0] = (uint8_t)lrintf(clamp1(r) * 255);
    o[1] = (uint8_t)lrintf(clamp1(g) * 255);
    o[2] = (uint8_t)lrintf(clamp1(b) * 255);
}

static void pixel(const tl_tile_t *t, float u, uint8_t *o)
{
    tl_col_t c = t->a;
    switch (t->kind) {
    case -1: c = tl_grey(0); break;
    case TK_EDGE: if (u >= t->s) c = t->b; break;
    case TK_POST: if (u >= t->s && u < t->s2) c = t->b; break;
    case TK_MB: c = tl_grey(t->a.y + t->b.y * sinf(6.2831853f * t->s * u / 24)); break;
    default: break;
    }
    rgb(c, o);
}

int main(int argc, char **argv)
{
    static sc_t s;
    static uint8_t img[240][TL_TILES * 24][3];
    if (!sc_build(&s)) { fprintf(stderr, "build failed (%d families)\n", s.nfam); return 1; }
    int n = argc > 1 ? atoi(argv[1]) : 1, step = argc > 2 ? atoi(argv[2]) : 1, f0 = argc > 3 ? atoi(argv[3]) : 0;
    for (int k = 0; k < n; k++) {
        sc_frame(&s, f0 + k * step);
        for (int y = 0; y < 240; y++) {
            int h = sc_half(0, y);
            for (int i = 0; i < TL_TILES; i++) {
                const uint32_t *f = s.list[h + (i >= 13)][i < 13 ? i + 6 : i - 13];
                int j = 0;
                while (j < s.nfam && s.mem[j] != f) j++;
                for (int x = 0; x < 24; x++) pixel(&s.spec[j], x + 0.5f, img[y][24 * i + x]);
            }
        }
        fwrite(img, sizeof img, 1, stdout);
    }
    return 0;
}
