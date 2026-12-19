/* The colours and the dither for a 256-colour display. Plain C without
 * windows.h, so that the tests run it anywhere (tests/win32/test_dither.c);
 * winutil_win.c makes the Windows palette from it and draws with it.
 *
 * Windows keeps 20 of the 256 colours for itself, the first and the last
 * 10. Aura asks for the 236 between them: the 6 x 6 x 6 cube of web
 * colours without its corners, which Windows has, and greys between the
 * cube's, for the edges of text. A colour within 3 steps of one of the
 * 256 is drawn solid; any other by a 4 x 4 pattern of them.
 *
 * The pattern depends on the pixel's place in the window alone, so a part
 * that is painted again matches what is around it. (Mac OS 9's
 * kDitherCopy spreads the error from pixel to pixel instead.) */
#ifndef AURA_DITHER_WIN_H
#define AURA_DITHER_WIN_H

#include <stddef.h>
#include <stdint.h>

#define AU_DITHER_STATIC 10 /* the system's colours at each end */

typedef struct AuDither AuDither;

/* system: the red, green and blue of the 20 system colours, the first 10,
 * then the last 10. */
AuDither *au_dither_new(const uint8_t system[2 * AU_DITHER_STATIC][3]);
void au_dither_free(AuDither *d); /* NULL is allowed */
const uint8_t *au_dither_colour(const AuDither *d, int index); /* red, green, blue */
/* Turns n pixels (0xRRGGBB, the top byte ignored) from (x, y) on into
 * palette indices. */
void au_dither_row(AuDither *d, const uint32_t *in, int n, int x, int y, uint8_t *out);

#endif
