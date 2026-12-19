/* See dither_win.h. */
#include "dither_win.h"

#include <string.h>

#include "core/core.h"

enum {
    LEVELS = 6, /* of the cube, 51 apart */
    GREYS = 31, /* 8.5 apart: every sixth is also in the cube */
    CELLS = 16, /* the pattern's pixels */
    CACHE = 2048
};

/* The pattern of one colour: what its pixels are, darkest first. */
typedef struct Pattern {
    uint32_t key; /* the colour's cell + 1; 0: empty */
    uint8_t index[CELLS];
} Pattern;

struct AuDither {
    uint8_t rgb[256][3];
    uint8_t cube[LEVELS * LEVELS * LEVELS]; /* palette indices */
    uint8_t grey[GREYS];
    Pattern cache[CACHE];
};

static const uint8_t bayer4[CELLS] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

AuDither *au_dither_new(const uint8_t system[2 * AU_DITHER_STATIC][3])
{
    AuDither *d = au_calloc(sizeof *d);
    const int last = 256 - AU_DITHER_STATIC;
    memcpy(d->rgb[0], system[0], AU_DITHER_STATIC * 3);
    memcpy(d->rgb[last], system[AU_DITHER_STATIC], AU_DITHER_STATIC * 3);
    int next = AU_DITHER_STATIC;
    for (int i = 0; i < LEVELS * LEVELS * LEVELS; i++) {
        int r = i / 36, g = i / 6 % 6, b = i % 6;
        if (r % 5 == 0 && g % 5 == 0 && b % 5 == 0) {
            /* A corner: black is the first colour, and red, green,
             * yellow, blue, magenta, cyan and white are the last 7. */
            int bits = (r ? 1 : 0) | (g ? 2 : 0) | (b ? 4 : 0);
            d->cube[i] = (uint8_t)(bits ? 248 + bits : 0);
            continue;
        }
        d->rgb[next][0] = (uint8_t)(r * 51);
        d->rgb[next][1] = (uint8_t)(g * 51);
        d->rgb[next][2] = (uint8_t)(b * 51);
        d->cube[i] = (uint8_t)next++;
    }
    for (int i = 0; i < GREYS; i++) {
        if (i % 6 == 0) {
            d->grey[i] = d->cube[i / 6 * 43];
            continue;
        }
        memset(d->rgb[next], (i * 17 + 1) / 2, 3);
        d->grey[i] = (uint8_t)next++;
    }
    /* A few are left over: blacks, which nothing uses. */
    return d;
}

void au_dither_free(AuDither *d)
{
    au_free(d);
}

const uint8_t *au_dither_colour(const AuDither *d, int index)
{
    return d->rgb[index & 255];
}

static int clamp(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

/* Green counts most, as the eye has it. Blue must not count much less
 * than red: with 2, 4 and 1 what was left over of it piled up until a
 * pixel far too blue made up for it. */
static int distance(const uint8_t *p, int r, int g, int b)
{
    int dr = p[0] - r, dg = p[1] - g, db = p[2] - b;
    return 2 * dr * dr + 3 * dg * dg + 2 * db * db;
}

/* The nearer of the cube's nearest colour and the nearest grey. The
 * values may lie outside 0 to 255: by how much still counts in the
 * distance, or what a colour lacks would be forgotten. */
static uint8_t nearest(const AuDither *d, int r, int g, int b)
{
    uint8_t c = d->cube[(clamp(r) + 25) / 51 * 36 + (clamp(g) + 25) / 51 * 6 + (clamp(b) + 25) / 51];
    uint8_t e = d->grey[(clamp((2 * r + 3 * g + 2 * b) / 7) * (GREYS - 1) + 127) / 255];
    return distance(d->rgb[e], r, g, b) < distance(d->rgb[c], r, g, b) ? e : c;
}

/* Colours are told apart by 6 bits a channel, so that a photograph's
 * neighbouring pixels share patterns. */
static uint32_t cell_of(uint32_t c)
{
    return (c >> 18 & 63) << 12 | (c >> 10 & 63) << 6 | (c >> 2 & 63);
}

static uint32_t cell_of_entry(const uint8_t *p)
{
    return cell_of((uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2]);
}

static void make_pattern(const AuDither *d, uint32_t cell, uint8_t out[CELLS])
{
    int r = (int)(cell >> 12), g = (int)(cell >> 6 & 63), b = (int)(cell & 63);
    r = r << 2 | r >> 4;
    g = g << 2 | g >> 4;
    b = b << 2 | b >> 4;
    /* Solid when the palette has the colour. The system's own come first:
     * the chrome's face must match the native controls'. */
    int solid = -1;
    for (int i = 0; i < 2 * AU_DITHER_STATIC && solid < 0; i++) {
        int k = i < AU_DITHER_STATIC ? i : 256 - 2 * AU_DITHER_STATIC + i;
        if (cell_of_entry(d->rgb[k]) == cell)
            solid = k;
    }
    if (solid < 0) {
        int k = nearest(d, r, g, b);
        if (cell_of_entry(d->rgb[k]) == cell)
            solid = k;
    }
    if (solid >= 0) {
        memset(out, solid, CELLS);
        return;
    }
    /* Each pixel takes the colour nearest to what the ones before it left
     * over, so the 16 together average to the colour. */
    int er = 0, eg = 0, eb = 0;
    for (int i = 0; i < CELLS; i++) {
        uint8_t k = nearest(d, r + er, g + eg, b + eb);
        const uint8_t *p = d->rgb[k];
        er += r - p[0];
        eg += g - p[1];
        eb += b - p[2];
        /* In order of brightness, so the matrix spreads them evenly. */
        int light = 2 * p[0] + 4 * p[1] + p[2], j = i;
        for (; j > 0; j--) {
            const uint8_t *q = d->rgb[out[j - 1]];
            if (2 * q[0] + 4 * q[1] + q[2] <= light)
                break;
            out[j] = out[j - 1];
        }
        out[j] = k;
    }
}

void au_dither_row(AuDither *d, const uint32_t *in, int n, int x, int y, uint8_t *out)
{
    const uint8_t *matrix = bayer4 + (y & 3) * 4;
    uint32_t last = 0;
    const Pattern *p = NULL;
    for (int i = 0; i < n; i++) {
        uint32_t c = in[i] & 0xFFFFFF;
        if (!p || c != last) {
            uint32_t cell = cell_of(c);
            Pattern *e = &d->cache[(cell ^ cell >> 7) & (CACHE - 1)];
            if (e->key != cell + 1) {
                make_pattern(d, cell, e->index);
                e->key = cell + 1;
            }
            p = e;
            last = c;
        }
        out[i] = p->index[matrix[(x + i) & 3]];
    }
}
