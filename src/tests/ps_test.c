/*
 * Unit test for parameter sets: subset SPS (MVC extension), the SPS / subset SPS / PPS id spaces,
 * scaling list resolution, and VUI / HRD parsing.
 *
 *   ps_test [stream.264:expected_max_dec_frame_buffering ...]
 *
 * Without arguments only the synthetic cases run. Each stream given has all of its SPS decoded, checked to
 * be consumed up to the RBSP trailing bits (this is what catches a misparsed VUI), and optionally to carry
 * the given max_dec_frame_buffering (from the VUI, i.e. after the HRD parameters if there are some).
 * Exit code is the number of failed checks.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../undo264_internal.h"
#include "../annexb.h"
#include "../ps.h"
#include "../dequant.h"
#include "../picture_info.h"
#include "../util/expgolomb.h"

static int failures = 0;

#define CHECK_(cond, ...) do { \
    if (!(cond)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } \
} while (0)


/* ---- tiny bit writer ---------------------------------------------------- */
typedef struct { uint8_t buf[512]; size_t nbits; } BW;

static void put(BW *w, int n, uint32_t v) {
    for (int i = n - 1; i >= 0; i--, w->nbits++) {
        if ((v >> i) & 1) w->buf[w->nbits >> 3] |= 0x80 >> (w->nbits & 7);
    }
}
static void put_ue(BW *w, uint32_t v) {
    uint32_t x = v + 1; int len = 0;
    for (uint32_t t = x; t > 1; t >>= 1) len++;
    put(w, len, 0); put(w, len + 1, x);
}
static void put_se(BW *w, int v) { put_ue(w, v > 0 ? 2*v - 1 : -2*v); }
static size_t finish(BW *w) { put(w, 1, 1); while (w->nbits & 7) put(w, 1, 0); return w->nbits >> 3; }

/* a 4x4 or 8x8 list with all values = v, or "use default" when v = 0 */
static void put_list(BW *w, int size, int v) {
    if (v == 0) { put_se(w, -8); return; }
    put_se(w, v - 8);
    for (int i = 1; i < size; i++) put_se(w, 0);
}

typedef struct {
    int profile, sps_id;
    int seq_matrix;       // 0: none, 1: present
    int list_val[8];      // when seq_matrix: -1 = not signalled, 0 = useDefault, else the constant value of the list
    int vui;              // 1: write a VUI with timing, NAL HRD with 2 CPBs, and bitstream restriction
    int max_dec_frame_buffering;
    int sar_idc, sar_width, sar_height;   // VUI. sar_idc 0: no aspect ratio information
    int colours;                          // VUI: 1 to send a full range BT.709 video signal type
    int no_timing;
} SpsDesc;

static void put_sps_data(BW *w, const SpsDesc *d) {
    put(w, 8, d->profile); put(w, 8, 0); put(w, 8, 40);
    put_ue(w, d->sps_id);
    put_ue(w, 1); put_ue(w, 0); put_ue(w, 0); put(w, 1, 0);      // chroma_format_idc, bit depths, transform bypass
    put(w, 1, d->seq_matrix);
    if (d->seq_matrix) {
        for (int i = 0; i < 8; i++) {
            put(w, 1, d->list_val[i] >= 0);
            if (d->list_val[i] >= 0) put_list(w, i < 6 ? 16 : 64, d->list_val[i]);
        }
    }
    put_ue(w, 4);          // log2_max_frame_num_minus4
    put_ue(w, 0); put_ue(w, 4); // poc_type 0, log2_max_poc_lsb_minus4
    put_ue(w, 3); put(w, 1, 0); // max_num_ref_frames, gaps
    put_ue(w, 5); put_ue(w, 4); // 96x80
    put(w, 1, 1); put(w, 1, 1); put(w, 1, 0); // frame_mbs_only, direct_8x8, no cropping
    put(w, 1, d->vui);
    if (d->vui) {
        put(w, 1, d->sar_idc > 0);                                       // aspect_ratio_info_present_flag
        if (d->sar_idc > 0) {
            put(w, 8, d->sar_idc);
            if (d->sar_idc == 255) { put(w, 16, d->sar_width); put(w, 16, d->sar_height); }
        }
        put(w, 1, 0);                                                    // overscan_info_present_flag
        put(w, 1, d->colours);                                           // video_signal_type_present_flag
        if (d->colours) {
            put(w, 3, 5); put(w, 1, 1); put(w, 1, 1);                    //   format, full range, colour_description_present_flag
            put(w, 8, 1); put(w, 8, 1); put(w, 8, 1);
        }
        put(w, 1, 0);                                                    // chroma_loc_info_present_flag
        put(w, 1, !d->no_timing);
        if (!d->no_timing) { put(w, 32, 1001); put(w, 32, 60000); put(w, 1, 1); }
        put(w, 1, 1);                                                    // nal_hrd_parameters_present_flag
          put_ue(w, 1); put(w, 4, 3); put(w, 4, 5);                      //   cpb_cnt_minus1 = 1, scales
          for (int i = 0; i < 2; i++) { put_ue(w, 1000 * (i+1)); put_ue(w, 5000); put(w, 1, i); }
          put(w, 5, 23); put(w, 5, 23); put(w, 5, 23); put(w, 5, 24);
        put(w, 1, 0);                                                    // vcl_hrd_parameters_present_flag
        put(w, 1, 0);                                                    // low_delay_hrd_flag
        put(w, 1, 0);                                                    // pic_struct_present_flag
        put(w, 1, 1);                                                    // bitstream_restriction_flag
          put(w, 1, 1); put_ue(w, 2); put_ue(w, 1); put_ue(w, 15); put_ue(w, 15);
          put_ue(w, 2); put_ue(w, d->max_dec_frame_buffering);
    }
}

static size_t g_ext_end_bits;

/* subset_seq_parameter_set_rbsp() for 3 views, view ids 0 / 7 / 300 */
static size_t build_subset_sps(BW *w, const SpsDesc *d, int bit_equal_to_one, int num_views_minus1) {
    memset(w, 0, sizeof *w);
    put_sps_data(w, d);
    put(w, 1, bit_equal_to_one);
    put_ue(w, num_views_minus1);
    if (num_views_minus1 >= 32) return finish(w);   // rejected right there, no need to write the rest
    int ids[3] = {0, 7, 300};
    for (int i = 0; i <= num_views_minus1; i++) put_ue(w, i < 3 ? ids[i] : 400 + i);

    /* anchor refs, i = 1..: view 1: l0 {0} l1 {} ; view 2: l0 {0, 7} l1 {7} */
    for (int i = 1; i <= num_views_minus1; i++) {
        if (i == 1) { put_ue(w, 1); put_ue(w, 0);  put_ue(w, 0); }
        else        { put_ue(w, 2); put_ue(w, 0); put_ue(w, 7);  put_ue(w, 1); put_ue(w, 7); }
    }
    /* non anchor refs: view 1: l0 {0} l1 {0} ; view 2: l0 {7} l1 {} */
    for (int i = 1; i <= num_views_minus1; i++) {
        if (i == 1) { put_ue(w, 1); put_ue(w, 0);  put_ue(w, 1); put_ue(w, 0); }
        else        { put_ue(w, 1); put_ue(w, 7);  put_ue(w, 0); }
    }
    /* 2 level values, the first one with 2 operation points */
    put_ue(w, 1);
      put(w, 8, 40); put_ue(w, 1);
        put(w, 3, 0); put_ue(w, 1); put_ue(w, 0); put_ue(w, 7); put_ue(w, 1);
        put(w, 3, 1); put_ue(w, 0); put_ue(w, 0); put_ue(w, 0);
      put(w, 8, 41); put_ue(w, 0);
        put(w, 3, 2); put_ue(w, 2); put_ue(w, 0); put_ue(w, 7); put_ue(w, 300); put_ue(w, 2);
    g_ext_end_bits = w->nbits;   // the parser stops here, it does not read the two flags below
    put(w, 1, 0);   // mvc_vui_parameters_present_flag
    put(w, 1, 0);   // additional_extension2_flag
    return finish(w);
}

static size_t build_pps(BW *w, int pps_id, int sps_id, int t8x8, int pic_matrix, const int *list_val) {
    memset(w, 0, sizeof *w);
    put_ue(w, pps_id); put_ue(w, sps_id);
    put(w, 1, 1); put(w, 1, 0); put_ue(w, 0);      // cabac, bottom_field_pic_order, no slice groups
    put_ue(w, 0); put_ue(w, 0); put(w, 1, 0); put(w, 2, 0);
    put_se(w, 0); put_se(w, 0); put_se(w, 0);
    put(w, 1, 1); put(w, 1, 0); put(w, 1, 0);
    if (t8x8 || pic_matrix) {
        put(w, 1, t8x8); put(w, 1, pic_matrix);
        if (pic_matrix) {
            for (int i = 0; i < 6 + 2*t8x8; i++) {
                put(w, 1, list_val[i] >= 0);
                if (list_val[i] >= 0) put_list(w, i < 6 ? 16 : 64, list_val[i]);
            }
        }
        put_se(w, 0);
    }
    return finish(w);
}

/* runs fn on the RBSP, returns 0 or the error code if it failed */
typedef int (*DecFn)(Undo264Context *);
static int run(Undo264Context *ctx, DecFn fn, const BW *w, size_t size) {
    bitreader_init(ctx->br, w->buf, size);
    ctx->err.code = UNDO264_OK;
    if (setjmp(ctx->err_jmp) == 0) { fn(ctx); return 0; }
    return ctx->err.code;
}

static bool all_equal16(const int16_t *a, int16_t v, int n) { for (int i = 0; i < n; i++) if (a[i] != v) return false; return true; }
static bool is_flat(const ScalingLists *l) {
    for (int i = 0; i < 6; i++) if (!all_equal16(l->list4x4[i], 16, 16)) return false;
    for (int i = 0; i < 2; i++) if (!all_equal16(l->list8x8[i], 16, 64)) return false;
    return true;
}

static void test_subset_sps(Undo264Context *ctx) {
    ParamSets *ps = ctx->ps;
    BW w; size_t n;

    /* a base SPS first: id 0, High, no matrix */
    SpsDesc base = { .profile = 100, .sps_id = 0, .vui = 0 };
    memset(&w, 0, sizeof w); put_sps_data(&w, &base); n = finish(&w);
    CHECK_(run(ctx, decode_sps, &w, n) == 0, "base SPS failed: %s", ctx->err.msg);
    SPS *first = ps->sps_list[0];
    CHECK_(first && first->log2_max_frame_num == 8 && ps->sps == NULL, "a SPS is stored, but only a picture activates it");
    ps_set_active_sps(ps, first);

    /* sent again: the stored one is replaced, the active one is a copy that stays valid */
    base.vui = 1; base.max_dec_frame_buffering = 5;
    memset(&w, 0, sizeof w); put_sps_data(&w, &base); n = finish(&w);
    CHECK_(run(ctx, decode_sps, &w, n) == 0 && ps->sps_list[0]->max_dec_frame_buffering == 5 &&
           ps->sps->max_dec_frame_buffering == 0, "SPS sent again");
    SPS *stored = ps->sps_list[0];

    /* truncated: the stored one is kept, and what was parsed is not leaked */
    CHECK_(run(ctx, decode_sps, &w, 5) == UNDO264_ERR_BITSTREAM && ps->sps_list[0] == stored, "truncated SPS");

    /* out of range: the DPB and the output queue would not have enough room */
    base.max_dec_frame_buffering = 17;
    memset(&w, 0, sizeof w); put_sps_data(&w, &base); n = finish(&w);
    CHECK_(run(ctx, decode_sps, &w, n) == UNDO264_ERR_BITSTREAM && ps->sps_list[0] == stored, "max_dec_frame_buffering = 17");
    SPS *active = ps->sps;

    /* subset SPS: Stereo High, id 3, 3 views, with a VUI that has HRD parameters in front of the extension */
    SpsDesc ss = { .profile = PROFILE_STEREO_HIGH, .sps_id = 3, .vui = 1, .max_dec_frame_buffering = 6 };
    n = build_subset_sps(&w, &ss, 1, 2);
    uint32_t gen = ps->generation;
    CHECK_(run(ctx, decode_subset_sps, &w, n) == 0, "subset SPS failed: %s", ctx->err.msg);
    SubsetSPS *s = ps->subset_sps_list[3];
    CHECK_(s != NULL, "subset SPS not stored");
    CHECK_(ps->sps == active && ps->sps_list[3] == NULL, "subset SPS leaked into the SPS list / active SPS");
    CHECK_(ps->generation != gen, "generation not incremented");
    if (s) {
        CHECK_(s->sps.profile_idc == 128 && s->sps.sps_id == 3 && s->sps.pic_width_in_mbs == 6, "sps data");
        CHECK_(s->sps.max_dec_frame_buffering == 6, "VUI after HRD: max_dec_frame_buffering = %d", s->sps.max_dec_frame_buffering);
        CHECK_(s->sps.vui.nal_hrd_parameters_present_flag && !s->sps.vui.vcl_hrd_parameters_present_flag, "hrd flags");
        const SPSMvcExt *m = &s->mvc;
        CHECK_(m->num_views == 3 && m->view_id[0] == 0 && m->view_id[1] == 7 && m->view_id[2] == 300, "view ids");
        CHECK_(m->num_anchor_refs[1][0] == 1 && m->anchor_ref[1][0][0] == 0 && m->num_anchor_refs[1][1] == 0, "anchor refs view 1");
        CHECK_(m->num_anchor_refs[2][0] == 2 && m->anchor_ref[2][0][0] == 0 && m->anchor_ref[2][0][1] == 7 &&
               m->num_anchor_refs[2][1] == 1 && m->anchor_ref[2][1][0] == 7, "anchor refs view 2");
        CHECK_(m->num_non_anchor_refs[1][0] == 1 && m->non_anchor_ref[1][0][0] == 0 &&
               m->num_non_anchor_refs[1][1] == 1 && m->non_anchor_ref[1][1][0] == 0, "non anchor refs view 1");
        CHECK_(m->num_non_anchor_refs[2][0] == 1 && m->non_anchor_ref[2][0][0] == 7 && m->num_non_anchor_refs[2][1] == 0,
               "non anchor refs view 2");
        CHECK_(m->num_anchor_refs[0][0] == 0 && m->num_non_anchor_refs[0][1] == 0, "base view has no refs");
    }
    CHECK_(bitreader_bits_consumed(ctx->br) == g_ext_end_bits, "subset SPS: parsing stopped at bit %zu, extension ends at %zu",
           (size_t)bitreader_bits_consumed(ctx->br), g_ext_end_bits);

    /* re-sending it replaces it, and the same id in the other space is independent */
    SubsetSPS *old = ps->subset_sps_list[3]; (void)old;
    n = build_subset_sps(&w, &ss, 1, 1);
    CHECK_(run(ctx, decode_subset_sps, &w, n) == 0 && ps->subset_sps_list[3]->mvc.num_views == 2, "re-sent subset SPS");

    /* out of scope subset SPS (MVC + depth): ignored, no error, nothing stored */
    SpsDesc dep = { .profile = PROFILE_MULTIVIEW_DEPTH_HIGH, .sps_id = 5 };
    n = build_subset_sps(&w, &dep, 1, 1);
    CHECK_(run(ctx, decode_subset_sps, &w, n) == 0 && ps->subset_sps_list[5] == NULL, "MVCD subset SPS should be ignored");
    SpsDesc svc = { .profile = PROFILE_SCALABLE_HIGH, .sps_id = 6 };
    n = build_subset_sps(&w, &svc, 1, 1);
    CHECK_(run(ctx, decode_subset_sps, &w, n) == 0 && ps->subset_sps_list[6] == NULL, "SVC subset SPS should be ignored");

    /* malformed */
    n = build_subset_sps(&w, &ss, 0, 1);
    CHECK_(run(ctx, decode_subset_sps, &w, n) == UNDO264_ERR_BITSTREAM, "bit_equal_to_one = 0 must fail");
    n = build_subset_sps(&w, &ss, 1, 40);
    CHECK_(run(ctx, decode_subset_sps, &w, n) == UNDO264_ERR_UNSUPPORTED, "too many views must be unsupported");
    n = build_subset_sps(&w, &ss, 1, 1500);
    CHECK_(run(ctx, decode_subset_sps, &w, n) == UNDO264_ERR_BITSTREAM, "num_views_minus1 > 1023 must fail");

    /* a base SPS in a profile that only subset SPS may have is still rejected */
    SpsDesc bad = { .profile = PROFILE_STEREO_HIGH, .sps_id = 1 };
    memset(&w, 0, sizeof w); put_sps_data(&w, &bad); n = finish(&w);
    CHECK_(run(ctx, decode_sps, &w, n) == UNDO264_ERR_UNSUPPORTED, "profile 128 in a NAL 7 SPS must be unsupported");
    CHECK_(ps->sps_list[1] == NULL, "a rejected SPS must not be stored");
}

static void test_pps_and_scaling(Undo264Context *ctx) {
    ParamSets *ps = ctx->ps;
    BW w; size_t n;
    ps_uninit(ps);

    /* SPS 2: High with a sequence matrix: list 0 default, 1 absent, 3 = 20, 6 = 30, the rest absent
     * subset SPS 2: Stereo High, no sequence matrix */
    SpsDesc sps = { .profile = 100, .sps_id = 2, .seq_matrix = 1, .list_val = {0, -1, -1, 20, -1, -1, 30, -1} };
    memset(&w, 0, sizeof w); put_sps_data(&w, &sps); n = finish(&w);
    CHECK_(run(ctx, decode_sps, &w, n) == 0, "SPS: %s", ctx->err.msg);
    SpsDesc ssps = { .profile = PROFILE_STEREO_HIGH, .sps_id = 2 };
    n = build_subset_sps(&w, &ssps, 1, 1);
    CHECK_(run(ctx, decode_subset_sps, &w, n) == 0, "subset SPS: %s", ctx->err.msg);

    const SPS *b = ps_get_sps(ps, &(PPS){ .sps_id = 2 }, false);
    const SPS *v = ps_get_sps(ps, &(PPS){ .sps_id = 2 }, true);
    CHECK_(b == ps->sps_list[2] && v == &ps->subset_sps_list[2]->sps && b != v, "ps_get_sps");
    CHECK_(ps_get_sps(ps, &(PPS){ .sps_id = 9 }, true) == NULL, "ps_get_sps on a missing id");

    /* SPS lists: 0 = Default_4x4_Intra, 1 and 2 follow list 0, 3 = 20, 4 and 5 follow list 3, 6 = 30, 7 = Default_8x8_Inter */
    CHECK_(!memcmp(b->scaling.list4x4[0], default_4x4_intra, 32) && !memcmp(b->scaling.list4x4[1], default_4x4_intra, 32) &&
           !memcmp(b->scaling.list4x4[2], default_4x4_intra, 32), "SPS intra 4x4 lists");
    CHECK_(all_equal16(b->scaling.list4x4[3], 20, 16) && all_equal16(b->scaling.list4x4[4], 20, 16) &&
           all_equal16(b->scaling.list4x4[5], 20, 16), "SPS inter 4x4 lists");
    CHECK_(all_equal16(b->scaling.list8x8[0], 30, 64) && !memcmp(b->scaling.list8x8[1], default_8x8_inter, 128), "SPS 8x8 lists");
    CHECK_(is_flat(&v->scaling) && !v->seq_scaling_matrix_present_flag, "subset SPS without matrix must be flat");

    /* PPS 4 -> sps id 2, with a picture matrix: list 0 absent, 1 = 12, 2 absent, 3 absent, 4 default, 5 absent, 6 absent, 7 = 40 */
    int pic[8] = { -1, 12, -1, -1, 0, -1, -1, 40 };
    n = build_pps(&w, 4, 2, 1, 1, pic);
    CHECK_(run(ctx, decode_pps, &w, n) == 0, "PPS: %s", ctx->err.msg);
    const PPS *pps = ps->pps_list[4];
    CHECK_(pps && pps->pic_scaling_matrix_present_flag && pps->transform_8x8_mode_flag, "PPS flags");

    ScalingLists r;
    /* against the SPS that has a matrix: rule set B, absent lists 0, 3, 6 take the SPS ones */
    ps_resolve_scaling(b, pps, &r);
    CHECK_(!memcmp(r.list4x4[0], default_4x4_intra, 32), "B: list 0 is the SPS one (= Default_4x4_Intra here)");
    CHECK_(all_equal16(r.list4x4[1], 12, 16), "B: list 1 signalled");
    CHECK_(all_equal16(r.list4x4[2], 12, 16), "B: list 2 follows list 1");
    CHECK_(all_equal16(r.list4x4[3], 20, 16), "B: list 3 is the SPS one");
    CHECK_(!memcmp(r.list4x4[4], default_4x4_inter, 32), "B: list 4 default");
    CHECK_(!memcmp(r.list4x4[5], default_4x4_inter, 32), "B: list 5 follows list 4");
    CHECK_(all_equal16(r.list8x8[0], 30, 64) && all_equal16(r.list8x8[1], 40, 64), "B: 8x8 lists");

    /* the very same PPS against the subset SPS (flat): rule set A, absent lists 0, 3, 6 are Default */
    ps_resolve_scaling(v, pps, &r);
    CHECK_(!memcmp(r.list4x4[0], default_4x4_intra, 32), "A: list 0 Default_4x4_Intra");
    CHECK_(all_equal16(r.list4x4[1], 12, 16) && all_equal16(r.list4x4[2], 12, 16), "A: lists 1, 2");
    CHECK_(!memcmp(r.list4x4[3], default_4x4_inter, 32), "A: list 3 Default_4x4_Inter, not the 20 of the other SPS");
    CHECK_(!memcmp(r.list8x8[0], default_8x8_intra, 128) && all_equal16(r.list8x8[1], 40, 64), "A: 8x8 lists");

    /* PPS without a matrix: the SPS lists, whatever they are */
    int none[8] = {0};
    n = build_pps(&w, 5, 2, 0, 0, none);
    CHECK_(run(ctx, decode_pps, &w, n) == 0, "PPS 5: %s", ctx->err.msg);
    ps_resolve_scaling(b, ps->pps_list[5], &r);
    CHECK_(!memcmp(&r, &b->scaling, sizeof r), "no pic matrix: SPS lists");
    ps_resolve_scaling(v, ps->pps_list[5], &r);
    CHECK_(is_flat(&r), "no pic matrix, flat SPS: flat");

    /* a PPS that only refers to a subset SPS id is valid, one that refers to nothing is not */
    SpsDesc only = { .profile = PROFILE_STEREO_HIGH, .sps_id = 9 };
    n = build_subset_sps(&w, &only, 1, 1);
    CHECK_(run(ctx, decode_subset_sps, &w, n) == 0, "subset SPS 9");
    n = build_pps(&w, 6, 9, 0, 0, none);
    CHECK_(run(ctx, decode_pps, &w, n) == 0 && ps->sps_list[9] == NULL, "PPS referring to a subset SPS only");
    n = build_pps(&w, 7, 11, 0, 0, none);
    CHECK_(run(ctx, decode_pps, &w, n) == UNDO264_ERR_BITSTREAM, "PPS referring to nothing");
    n = build_pps(&w, MAX_PPS_COUNT, 2, 0, 0, none);
    CHECK_(run(ctx, decode_pps, &w, n) == UNDO264_ERR_BITSTREAM, "pps_id == MAX_PPS_COUNT must fail (was an out of bounds write)");

    /* ps_activate_scaling: tables follow the (SPS, PPS) pair, and are redone when a parameter set is re-sent */
    ps_activate_scaling(ctx, b, pps);
    int16_t l3_b = ctx->levelScale4x4[3][0][0][0];
    ps_activate_scaling(ctx, v, pps);
    int16_t l3_a = ctx->levelScale4x4[3][0][0][0];
    CHECK_(l3_b != l3_a, "levelScale of list 3 must differ between the two SPS (%d vs %d)", l3_b, l3_a);
    ps_activate_scaling(ctx, b, pps);
    CHECK_(ctx->levelScale4x4[3][0][0][0] == l3_b, "levelScale back to the first SPS");
}

/* decodes a SPS and gives its VUI. What comes last in the VUI tells if all of it was read correctly */
static Undo264VUI get_vui(Undo264Context *ctx, SpsDesc d) {
    BW w = {0};
    Undo264VUI vui;
    d.profile = 100;
    d.max_dec_frame_buffering = 7;
    put_sps_data(&w, &d);
    size_t n = finish(&w);
    CHECK_(run(ctx, decode_sps, &w, n) == 0, "SPS with a VUI: %s", ctx->err.msg);
    CHECK_(ctx->ps->sps_list[0]->max_dec_frame_buffering == (d.vui ? 7 : 0), "end of the VUI");
    vui_to_public(ctx->ps->sps_list[0], &vui);
    return vui;
}

static void test_vui(Undo264Context *ctx) {
    Undo264VUI v = get_vui(ctx, (SpsDesc) { .vui = 0 });
    CHECK_(!v.present && v.fps_num == 0 && v.fps_den == 1 && v.sar_width == 1 && v.sar_height == 1 && !v.full_range &&
           v.matrix_coefficients == 2 && v.colour_primaries == 2 && v.transfer_characteristics == 2 && v.video_format == 5,
           "defaults without a VUI");

    v = get_vui(ctx, (SpsDesc) { .vui = 1, .no_timing = 1 });
    CHECK_(v.present && v.fps_num == 0 && v.fps_den == 1 && !v.fixed_frame_rate && v.sar_width == 1 && v.sar_height == 1 &&
           v.matrix_coefficients == 2, "defaults with an empty VUI");

    v = get_vui(ctx, (SpsDesc) { .vui = 1, .colours = 1 });
    CHECK_(v.fps_num == 30000 && v.fps_den == 1001 && v.fixed_frame_rate && v.time_scale == 60000 && v.num_units_in_tick == 1001,
           "timing");
    CHECK_(v.full_range && v.matrix_coefficients == 1 && v.colour_primaries == 1 && v.transfer_characteristics == 1, "colours");

    /* sent explicitly: this used to shift everything after it */
    v = get_vui(ctx, (SpsDesc) { .vui = 1, .colours = 1, .sar_idc = 255, .sar_width = 123, .sar_height = 65535 });
    CHECK_(v.sar_width == 123 && v.sar_height == 65535 && v.aspect_ratio_idc == 255, "explicit SAR: %d:%d", v.sar_width, v.sar_height);
    CHECK_(v.fps_num == 30000 && v.full_range && v.matrix_coefficients == 1, "fields after an explicit SAR");

    /* from table E-1, unspecified (one of the two is 0), and reserved */
    v = get_vui(ctx, (SpsDesc) { .vui = 1, .sar_idc = 2 });
    CHECK_(v.sar_width == 12 && v.sar_height == 11, "aspect_ratio_idc 2");
    v = get_vui(ctx, (SpsDesc) { .vui = 1, .sar_idc = 16 });
    CHECK_(v.sar_width == 2 && v.sar_height == 1, "aspect_ratio_idc 16");
    v = get_vui(ctx, (SpsDesc) { .vui = 1, .sar_idc = 255, .sar_width = 4, .sar_height = 0 });
    CHECK_(v.sar_width == 1 && v.sar_height == 1, "SAR with a 0");
    v = get_vui(ctx, (SpsDesc) { .vui = 1, .sar_idc = 17 });
    CHECK_(v.sar_width == 1 && v.sar_height == 1 && v.aspect_ratio_idc == 17, "reserved aspect_ratio_idc");
}

/* ---- real streams: every SPS must be consumed up to its trailing bits ---- */
static void test_stream(Undo264Context *ctx, const char *arg) {
    char path[512]; volatile int expected = -1;
    strncpy(path, arg, sizeof path - 1); path[sizeof path - 1] = 0;
    char *colon = strrchr(path, ':');
    if (colon) { expected = atoi(colon + 1); *colon = 0; }

    FILE *f = fopen(path, "rb");
    if (!f) { failures++; printf("FAIL: cannot open %s\n", path); return; }
    fseek(f, 0, SEEK_END); long size = ftell(f); rewind(f);
    uint8_t *data = malloc(size + 16); memset(data, 0, size + 16);
    if (fread(data, 1, size, f) != (size_t)size) { failures++; fclose(f); free(data); return; }
    fclose(f);

    int nsps = 0;
    const uint8_t *end = data + size;
    for (const uint8_t *pos = undo264_find_start_code(data, end); pos < end; pos = undo264_find_start_code(pos, end)) {
        bitreader_init(ctx->nal_br, pos, end - pos);
        memset(ctx->next_nal_unit, 0, sizeof(NalUnit));
        process_curr_nal_payload(ctx->nal_br, ctx);
        NalUnit *nal = ctx->next_nal_unit;
        if (nal->type == NAL_SPS) {
            bitreader_init(ctx->br, nal_payload(nal), nal_payload_size(nal));
            ctx->err.code = UNDO264_OK;
            if (setjmp(ctx->err_jmp) == 0) {
                decode_sps(ctx);
                nsps++;
                CHECK_(!more_rbsp_data(ctx->br), "%s: SPS %d not consumed up to the trailing bits", path, nsps);
                bitreader_init(ctx->br, nal_payload(nal), nal_payload_size(nal));
                bitreader_skip_bits(ctx->br, 24); // profile, constraint flags, level
                int max_dfb = ctx->ps->sps_list[read_ue(ctx->br)]->max_dec_frame_buffering;
                if (expected >= 0)
                    CHECK_(max_dfb == expected, "%s: max_dec_frame_buffering %d, expected %d", path, max_dfb, expected);
            } else {
                CHECK_(0, "%s: SPS failed: %s", path, ctx->err.msg);
            }
        }
    }
    CHECK_(nsps > 0, "%s: no SPS found", path);
    free(data);
}

int main(int argc, char **argv) {
    Undo264Decoder *dec = undo264_alloc(NULL);
    if (!dec) return 255;
    Undo264Context *ctx = (Undo264Context *)dec;
    /* as undo264_decode_nal() does: reading past the end of a parameter set is an error, instead of zeros forever */
    ctx->br->err       = &ctx->err;
    ctx->br->err_jmp   = &ctx->err_jmp;
    ctx->br->jmp_armed = true;

    test_subset_sps(ctx);
    test_pps_and_scaling(ctx);
    test_vui(ctx);
    for (int i = 1; i < argc; i++) test_stream(ctx, argv[i]);

    undo264_free(&dec);
    if (!failures) printf("ps_test: all checks passed\n");
    return failures;
}
