/*
 * Unit test for the NAL header extension parsing (nal_parse_header_extension()), going through the same
 * Annex B extraction path as the decoder (find_next_nal_unit()), so that the emulation prevention interaction
 * is covered: the 3 bytes of nal_unit_header_mvc_extension() are escaped like the rest of the NAL unit.
 *
 * Run with no arguments, exit code is the number of failed checks.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../decoder.h"
#include "../annexb.h"

static int failures = 0;

#define CHECK_(cond, ...) do { \
    if (!(cond)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } \
} while (0)

static const uint8_t stream[] = {
    /* 0: type 20, nal_ref_idc 3. non_idr=1 priority_id=0x15 view_id=0x2A5 temporal_id=5 anchor=1 inter_view=0
     *    ext = 55 A9 6D, payload = 11 22 33 */
    0x00, 0x00, 0x00, 0x01, 0x74, 0x55, 0xA9, 0x6D, 0x11, 0x22, 0x33,

    /* 1: type 14 (prefix), nal_ref_idc 1. non_idr=0 priority_id=0 view_id=0 temporal_id=0 anchor=0 inter_view=1
     *    ext = 00 00 03, which is written 00 00 03 03 once escaped. No payload */
    0x00, 0x00, 0x01, 0x2E, 0x00, 0x00, 0x03, 0x03,

    /* 2: plain type 1 NAL, nothing to parse. payload = 88 99 */
    0x00, 0x00, 0x00, 0x01, 0x41, 0x88, 0x99,

    /* 3: type 20 with svc_extension_flag = 1, ext = C0 00 01 */
    0x00, 0x00, 0x01, 0x74, 0xC0, 0x00, 0x01, 0x77,

    /* 4: truncated type 20, only 2 bytes where there should be 3 */
    0x00, 0x00, 0x01, 0x74, 0xAA, 0xBB,

    /* 5: type 20, view_id = 1023 (max), temporal_id 7, anchor 1 inter_view 1. ext = 3F FF FF
     *    first bit 0 = svc_extension_flag, then non_idr=0, priority_id=0x3F, view_id = 0x3FF, ... */
    0x00, 0x00, 0x01, 0x74, 0x3F, 0xFF, 0xFF, 0x42,

    /* 6: SPS-ish NAL so that the previous one is properly delimited */
    0x00, 0x00, 0x01, 0x67, 0x01,
};

static void next(Undo264Context *ctx, NalUnit **out) {
    memset(ctx->next_nal_unit, 0, sizeof(NalUnit));
    process_curr_nal_payload(ctx->nal_br, ctx);
    *out = ctx->next_nal_unit;
}

int main(void) {
    Undo264Context *ctx = undo264_context_make();
    if (!ctx) return 255;
    decoder_init(ctx);
    bitreader_init(ctx->nal_br, stream, sizeof(stream));

    NalUnit *n;

    /* 0 */
    next(ctx, &n);
    CHECK_(n->data != NULL && n->type == NAL_CODED_SLICE_EXTENSION && n->ref_idc == 3, "nal 0 header");
    CHECK_(n->ext_size == 3 && !n->svc_extension_flag && n->mvc.valid, "nal 0 ext presence");
    CHECK_(n->mvc.non_idr_flag == 1, "nal 0 non_idr_flag %d", n->mvc.non_idr_flag);
    CHECK_(n->mvc.priority_id == 0x15, "nal 0 priority_id 0x%x", n->mvc.priority_id);
    CHECK_(n->mvc.view_id == 0x2A5, "nal 0 view_id 0x%x", n->mvc.view_id);
    CHECK_(n->mvc.temporal_id == 5, "nal 0 temporal_id %d", n->mvc.temporal_id);
    CHECK_(n->mvc.anchor_pic_flag == 1, "nal 0 anchor_pic_flag");
    CHECK_(n->mvc.inter_view_flag == 0, "nal 0 inter_view_flag");
    CHECK_(n->size == 6 && nal_payload_size(n) == 3, "nal 0 sizes %zu/%zu", n->size, nal_payload_size(n));
    CHECK_(nal_payload_size(n) == 3 && !memcmp(nal_payload(n), "\x11\x22\x33", 3), "nal 0 payload");
    free((uint8_t*)n->data); n->data = NULL;

    /* 1: emulation prevention byte inside of the extension */
    next(ctx, &n);
    CHECK_(n->data != NULL && n->type == NAL_PREFIX && n->ref_idc == 1, "nal 1 header");
    CHECK_(n->size == 3, "nal 1 size after unescaping is %zu, expected 3", n->size);
    CHECK_(n->ext_size == 3 && n->mvc.valid && nal_payload_size(n) == 0, "nal 1 ext presence");
    CHECK_(n->mvc.non_idr_flag == 0 && n->mvc.priority_id == 0 && n->mvc.view_id == 0 &&
          n->mvc.temporal_id == 0 && n->mvc.anchor_pic_flag == 0 && n->mvc.inter_view_flag == 1,
          "nal 1 fields: %d %d %d %d %d %d", n->mvc.non_idr_flag, n->mvc.priority_id, n->mvc.view_id,
          n->mvc.temporal_id, n->mvc.anchor_pic_flag, n->mvc.inter_view_flag);
    free((uint8_t*)n->data); n->data = NULL;

    /* 2: untouched path */
    next(ctx, &n);
    CHECK_(n->data != NULL && n->type == NAL_CODED_SLICE_OF_NON_IDR_PICTURE, "nal 2 header");
    CHECK_(n->ext_size == 0 && !n->mvc.valid && n->size == 2 && nal_payload(n) == n->data, "nal 2 must be unchanged");
    free((uint8_t*)n->data); n->data = NULL;

    /* 3: SVC extension, unsupported but must be recognized as such and not be parsed as MVC */
    next(ctx, &n);
    CHECK_(n->data != NULL && n->type == NAL_CODED_SLICE_EXTENSION, "nal 3 header");
    CHECK_(n->svc_extension_flag == 1 && !n->mvc.valid && n->ext_size == 3, "nal 3 svc");
    free((uint8_t*)n->data); n->data = NULL;

    /* 4: truncated, must not read out of bounds or claim a valid extension */
    next(ctx, &n);
    CHECK_(n->data != NULL && n->type == NAL_CODED_SLICE_EXTENSION, "nal 4 header");
    CHECK_(!n->mvc.valid && n->ext_size == 2 && nal_payload_size(n) == 0, "nal 4 truncated: ext_size %d", n->ext_size);
    free((uint8_t*)n->data); n->data = NULL;

    /* 5: all fields at their maximum */
    next(ctx, &n);
    CHECK_(n->data != NULL && n->mvc.valid, "nal 5 valid");
    CHECK_(n->mvc.view_id == 1023 && n->mvc.priority_id == 63 && n->mvc.temporal_id == 7 &&
          n->mvc.anchor_pic_flag && n->mvc.inter_view_flag && !n->mvc.non_idr_flag,
          "nal 5 fields: %d %d %d", n->mvc.view_id, n->mvc.priority_id, n->mvc.temporal_id);
    free((uint8_t*)n->data); n->data = NULL;

    decoder_free(ctx);
    if (!failures) printf("nal_ext_test: all checks passed\n");
    return failures;
}