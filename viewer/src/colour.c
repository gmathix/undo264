#include "colour.h"

#include <stdbool.h>
#include <string.h>


/* values of matrix_coefficients (table E-5) */
enum {
    MATRIX_BT709       = 1,
    MATRIX_FCC         = 4,
    MATRIX_BT470BG     = 5,
    MATRIX_SMPTE170M   = 6,
    MATRIX_SMPTE240M   = 7,
    MATRIX_YCGCO       = 8,
    MATRIX_BT2020_NCL  = 9,
    MATRIX_BT2020_CL   = 10,
};


/* weights of red and blue in luma. False if the matrix is not defined by them */
static bool luma_weights(int matrix_coefficients, double *kr, double *kb) {
    switch (matrix_coefficients) {
        case MATRIX_BT709:      *kr = 0.2126; *kb = 0.0722; return true;
        case MATRIX_FCC:        *kr = 0.30;   *kb = 0.11;   return true;
        case MATRIX_BT470BG:
        case MATRIX_SMPTE170M:  *kr = 0.299;  *kb = 0.114;  return true;
        case MATRIX_SMPTE240M:  *kr = 0.212;  *kb = 0.087;  return true;
        case MATRIX_BT2020_NCL:
        case MATRIX_BT2020_CL:  *kr = 0.2627; *kb = 0.0593; return true;
        default:                return false;
    }
}

void colour_get_conversion(const Undo264VUI *vui, int width, int height, ColourConversion *out) {
    /* the matrix for luma in 0-1 and chroma in -0.5-0.5 */
    double m[3][3] = { { 1, -1, 1 }, { 1, 1, 0 }, { 1, -1, -1 } };  // YCgCo
    if (vui->matrix_coefficients != MATRIX_YCGCO) {
        double kr, kb;
        if (!luma_weights(vui->matrix_coefficients, &kr, &kb)) {
            const bool hd = width >= 1280 || height > 576;
            luma_weights(hd ? MATRIX_BT709 : MATRIX_SMPTE170M, &kr, &kb);
        }
        const double kg = 1 - kr - kb;
        const double bt[3][3] = {
            { 1, 0,                      2 * (1 - kr)           },
            { 1, -2 * (1 - kb) * kb / kg, -2 * (1 - kr) * kr / kg },
            { 1, 2 * (1 - kb),           0                      },
        };
        memcpy(m, bt, sizeof(m));
    }

    const double luma   = vui->full_range ? 1 : 255.0 / 219;
    const double chroma = vui->full_range ? 1 : 255.0 / 224;
    for (int row = 0; row < 3; row++) {
        out->matrix[row][0] = (float)(m[row][0] * luma);
        out->matrix[row][1] = (float)(m[row][1] * chroma);
        out->matrix[row][2] = (float)(m[row][2] * chroma);
    }
    out->offset[0] = vui->full_range ? 0 : 16.0f / 255;
    out->offset[1] = out->offset[2] = 128.0f / 255;
}

void colour_get_chroma_shift(const Undo264VUI *vui, float out[2]) {
    /* chroma_sample_loc_type (figure E-1). x: on the left luma sample for 0, 2 and 4, in the middle for 1, 3 and 5.
     * y: in the middle for 0 and 1, on the top luma sample for 2 and 3, on the bottom one for 4 and 5.
     * Half a luma sample is a quarter of a chroma sample */
    const int loc = vui->chroma_sample_loc_type;
    out[0] = loc % 2 == 0 ? 0.25f : 0;
    out[1] = loc < 2 ? 0 : loc < 4 ? 0.25f : -0.25f;
}
