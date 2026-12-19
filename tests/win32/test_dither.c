/* The palette and the dither of the Windows port's 256-colour displays
 * (src/platform/win32/dither_win.c). */
#include "dither_win.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c)                                                          \
    do {                                                                  \
        if (!(c)) {                                                       \
            printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);  \
            failures++;                                                   \
        }                                                                 \
    } while (0)

/* Windows' 20, as NT 4.0 has them. */
static const uint8_t sys20[20][3] = {
    {0, 0, 0},       {128, 0, 0},     {0, 128, 0},     {128, 128, 0}, {0, 0, 128},
    {128, 0, 128},   {0, 128, 128},   {192, 192, 192}, {192, 220, 192}, {166, 202, 240},
    {255, 251, 240}, {160, 160, 164}, {128, 128, 128}, {255, 0, 0},   {0, 255, 0},
    {255, 255, 0},   {0, 0, 255},     {255, 0, 255},   {0, 255, 255}, {255, 255, 255}};

/* One 4 x 4 tile of c; its average in avg; whether it is one colour. */
static bool tile(AuDither *d, uint32_t c, int avg[3])
{
    uint32_t in[4] = {c, c, c, c};
    uint8_t out[16];
    for (int y = 0; y < 4; y++)
        au_dither_row(d, in, 4, 0, y, out + y * 4);
    int sum[3] = {0, 0, 0};
    bool solid = true;
    for (int i = 0; i < 16; i++) {
        solid = solid && out[i] == out[0];
        for (int k = 0; k < 3; k++)
            sum[k] += au_dither_colour(d, out[i])[k];
    }
    for (int k = 0; k < 3; k++)
        avg[k] = (sum[k] + 8) / 16;
    return solid;
}

static bool exact(AuDither *d, uint32_t c)
{
    int a[3];
    return tile(d, c, a) && a[0] == (int)(c >> 16) && a[1] == (int)(c >> 8 & 255) && a[2] == (int)(c & 255);
}

int main(void)
{
    AuDither *d = au_dither_new(sys20);

    /* The system's colours keep their places, and every palette colour,
     * web colours included, is drawn solid. */
    for (int i = 0; i < 20; i++)
        CHECK(!memcmp(au_dither_colour(d, i < 10 ? i : 236 + i), sys20[i], 3));
    for (int i = 0; i < 256; i++) {
        const uint8_t *p = au_dither_colour(d, i);
        CHECK(exact(d, (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2]));
    }
    for (int i = 0; i < 216; i++)
        CHECK(exact(d, (uint32_t)(i / 36 * 51) << 16 | (uint32_t)(i / 6 % 6 * 51) << 8 | (uint32_t)(i % 6 * 51)));

    /* The 31 greys, 8.5 apart, are all there. */
    for (int i = 0; i <= 30; i++) {
        uint32_t v = (uint32_t)(i * 17 + 1) / 2;
        CHECK(exact(d, v << 16 | v << 8 | v));
    }

    /* Any other colour averages to itself. */
    int worst = 0;
    for (int r = 0; r < 256; r += 5)
        for (int g = 0; g < 256; g += 5)
            for (int b = 0; b < 256; b += 5) {
                int a[3];
                tile(d, (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b, a);
                int e = abs(a[0] - r) > abs(a[1] - g) ? abs(a[0] - r) : abs(a[1] - g);
                e = abs(a[2] - b) > e ? abs(a[2] - b) : e;
                worst = e > worst ? e : worst;
            }
    printf("largest error of a tile's average: %d\n", worst);
    CHECK(worst <= 5);

    /* A part painted again matches the whole: any start, any length. */
    uint32_t in[64];
    uint8_t whole[64], part[64];
    for (int i = 0; i < 64; i++)
        in[i] = 0xFF000000u | (uint32_t)i * 0x030201u;
    for (int y = 0; y < 5; y++) {
        au_dither_row(d, in, 64, 0, y, whole);
        for (int x = 0; x < 64; x += 7) {
            memset(part, 0xAA, sizeof part);
            au_dither_row(d, in + x, 64 - x - 1, x, y, part);
            CHECK(!memcmp(part, whole + x, (size_t)(64 - x - 1)));
            CHECK(part[64 - x - 1] == 0xAA);
        }
    }
    au_dither_free(d);
    au_dither_free(NULL);
    if (!failures)
        printf("dither: ok\n");
    return failures != 0;
}
