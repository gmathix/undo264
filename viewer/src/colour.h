#ifndef VIEWER_COLOUR_H
#define VIEWER_COLOUR_H

/* How to display the samples of a picture, from its VUI. Only maths, nothing depends on OpenGL.
 *
 * The primaries and the transfer characteristics are not converted: the RGB values are sent to the screen as they are,
 * which is right for BT.709 on an ordinary screen and what most players do for the others. */

#include "undo264.h"

/* rgb = matrix * (yuv - offset), everything being in 0-1 */
typedef struct ColourConversion {
    float matrix[3][3];      // [row][column]
    float offset[3];
} ColourConversion ;

/* the matrix is guessed from the size of the picture if the stream does not tell */
void colour_get_conversion(const Undo264VUI *vui, int width, int height, ColourConversion *out);

/* where to read the chroma planes for a luma position, compared to chroma samples that would be in the middle of their 4
 * luma samples. In chroma samples, x then y */
void colour_get_chroma_shift(const Undo264VUI *vui, float out[2]);

#endif // VIEWER_COLOUR_H
