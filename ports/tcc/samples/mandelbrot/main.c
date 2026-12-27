/*
 * mandelbrot — ASCII Mandelbrot renderer for 68k benchmarking
 *
 * Usage:
 *   ./mandelbrot          (fast Q12 fixed-point integer math)
 *   ./mandelbrot --float  (IEEE-754 soft-float double math)
 */
#include <stdio.h>
#include <string.h>

static const char *PAL = " .:-=+*#%@";

static void render_fixed(int w, int h, int max_iter)
{
    int y, x;
    for (y = 0; y < h; y++) {
        int ci = -4915 + (y * 9830) / (h - 1); /* -1.2 .. +1.2 in Q12 */
        for (x = 0; x < w; x++) {
            int cr = -8192 + (x * 11468) / (w - 1); /* -2.0 .. +0.8 in Q12 */
            int zr = 0, zi = 0, it = 0;
            while (it < max_iter) {
                int zr2 = (zr * zr) >> 12;
                int zi2 = (zi * zi) >> 12;
                if (zr2 + zi2 > 16384)
                    break;
                zi = ((zr * zi) >> 11) + ci;
                zr = zr2 - zi2 + cr;
                it++;
            }
            int idx = (it == max_iter) ? 9 : (it * 9) / max_iter;
            putchar(PAL[idx]);
        }
        putchar('\n');
    }
}

static void render_float(int w, int h, int max_iter)
{
    int y, x;
    for (y = 0; y < h; y++) {
        double ci = -1.2 + (2.4 * y) / (double)(h - 1);
        for (x = 0; x < w; x++) {
            double cr = -2.0 + (2.8 * x) / (double)(w - 1);
            double zr = 0.0, zi = 0.0;
            int it = 0;
            while (it < max_iter) {
                double zr2 = zr * zr;
                double zi2 = zi * zi;
                if (zr2 + zi2 > 4.0)
                    break;
                zi = 2.0 * zr * zi + ci;
                zr = zr2 - zi2 + cr;
                it++;
            }
            int idx = (it == max_iter) ? 9 : (it * 9) / max_iter;
            putchar(PAL[idx]);
        }
        putchar('\n');
    }
}

int main(int argc, char **argv)
{
    int use_float = (argc > 1 && strcmp(argv[1], "--float") == 0);
    if (use_float)
        render_float(56, 20, 24);
    else
        render_fixed(56, 20, 24);
    return 0;
}
