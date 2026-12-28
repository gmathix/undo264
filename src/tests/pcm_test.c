/*
 * I_PCM macroblocks, in 4:2:0 and in monochrome, where they have no chroma samples. The stream is written here, with the
 * samples that the decoder has to give back. Public API only.
 *
 * Exit code is the number of failed checks.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "undo264.h"

#define MBS 3 // in both directions
#define W   (16 * MBS)

static int failures = 0;

#define CHECK_(cond, ...) do { \
    if (!(cond)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } \
} while (0)


/* ---- bitstream writer. The samples are never 0, and the parameter sets are short: there is nothing to escape ---- */
static uint8_t buf[1 << 16];
static size_t  num_bits;

static void u(int n, unsigned v) {
    while (n--) {
        if (v >> n & 1) buf[num_bits / 8] |= 0x80 >> num_bits % 8;
        num_bits++;
    }
}
static void ue(unsigned v) {
    int n = 0;
    while ((v + 1) >> (n + 1)) n++;
    u(n, 0);
    u(n + 1, v + 1);
}
static void align(void) { while (num_bits % 8) u(1, 0); }
static void nal(int header) { u(24, 1); u(8, header); }
static void end_nal(void) { u(1, 1); align(); }


static void write_stream(int chroma_format_idc, uint8_t planes[3][W * W]) {
    memset(buf, 0, sizeof(buf));
    num_bits = 0;

    nal(0x67); // SPS: High, level 3
    u(8, 100); u(8, 0); u(8, 30);
    ue(0); ue(chroma_format_idc); ue(0); ue(0); u(1, 0); u(1, 0);
    ue(0); ue(2); ue(1); u(1, 0); // max_frame_num, POC type 2, one reference
    ue(MBS - 1); ue(MBS - 1);
    u(1, 1); u(1, 1); u(1, 0); u(1, 0);
    end_nal();

    nal(0x68); // PPS: CAVLC
    ue(0); ue(0); u(1, 0); u(1, 0); ue(0); ue(0); ue(0); u(1, 0); u(2, 0); ue(0); ue(0); ue(0); u(3, 0);
    end_nal();

    nal(0x65); // IDR slice
    ue(0); ue(7); ue(0); u(4, 0); ue(0); u(2, 0); ue(0);
    for (int mb = 0; mb < MBS * MBS; mb++) {
        ue(25);
        align();
        for (int c = 0; c < (chroma_format_idc ? 3 : 1); c++) {
            const int size = c ? 8 : 16;
            for (int y = 0; y < size; y++) {
                for (int x = 0; x < size; x++) {
                    uint8_t sample = (uint8_t)(1 + rand() % 255);
                    planes[c][(mb / MBS * size + y) * (MBS * size) + mb % MBS * size + x] = sample;
                    u(8, sample);
                }
            }
        }
    }
    end_nal();
}

static void test(int chroma_format_idc) {
    static uint8_t planes[3][W * W];
    memset(planes, 128, sizeof(planes)); // what the chroma planes of a monochrome picture are filled with
    write_stream(chroma_format_idc, planes);

    Undo264Decoder *dec = undo264_alloc(NULL);
    const uint8_t *end = buf + num_bits / 8;
    const uint8_t *pos = undo264_find_start_code(buf, end);
    int ret;
    while ((ret = undo264_decode_nal(dec, pos, end, &pos)) == UNDO264_OK) {}
    CHECK_(ret == UNDO264_END, "chroma_format_idc %d: %s", chroma_format_idc, undo264_error_message(dec));
    undo264_flush(dec);

    Undo264Picture pic;
    CHECK_(undo264_get_frame(dec, &pic) == UNDO264_OK, "chroma_format_idc %d: no picture", chroma_format_idc);
    if (!failures) {
        for (int c = 0; c < 3; c++) {
            const int size   = c ? W / 2 : W;
            const int stride = c ? pic.stride_c : pic.stride_y;
            for (int y = 0; y < size; y++) {
                CHECK_(!memcmp(pic.planes[c] + y * stride, planes[c] + y * size, size), "chroma_format_idc %d: plane %d, row %d",
                    chroma_format_idc, c, y);
            }
        }
    }
    undo264_free(&dec);
}

int main(void) {
    test(1);
    test(0);
    if (!failures) printf("pcm_test: all checks passed\n");
    return failures;
}
