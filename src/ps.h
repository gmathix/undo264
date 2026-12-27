//
// Created by gmathix on 3/12/26.
//

#ifndef H264_PS_H
#define H264_PS_H





#include "undo264_internal.h"
#include "util/bitreader.h"


#define MAX_SPS_COUNT     32
#define MAX_PPS_COUNT     256




#define EXTENDED_SAR 255 // aspect_ratio_idc, table E-1

typedef struct VUI {
    unsigned chroma_sample_loc_type_top_field;
    unsigned chroma_sample_loc_type_bottom_field;
    unsigned num_units_in_tick;
    unsigned time_scale;

    int aspect_ratio_info_present_flag;
    int aspect_ratio_idc;
    int sar_width;  // only sent when aspect_ratio_idc is EXTENDED_SAR
    int sar_height;
    int overscan_info_present_flag;
    int overscan_appropriate_flag;
    int video_signal_type_present_flag;
    int video_format;
    int video_full_range_flag;
    int colour_description_present_flag;
    int colour_primaries;
    int transfer_characteristics;
    int matrix_coefficients;
    int chroma_loc_info_present_flag;
    int timing_info_present_flag;
    int fixed_frame_rate_flag;
    int nal_hrd_parameters_present_flag;
    int vcl_hrd_parameters_present_flag;
    int low_delay_hrd_flag;
    int pic_struct_present_flag;
    int bitstream_restriction_flag;
    int motion_vectors_over_pic_boundaries_flag;
    int max_bytes_per_pic_denom;
    int max_bits_per_mb_denom;
    int log2_max_mv_length_horizontal;
    int log2_max_mv_length_vertical;
    int max_num_reorder_frames;
    int max_dec_frame_buffering;
} VUI ;

typedef struct SPS {

    bool vui_parameters_present_flag;
    VUI  vui;

    // RAW (from bitstream)


    unsigned bit_depth_chroma_minus8;
    unsigned chroma_format_idc;
    unsigned crop_bottom_offset;
    unsigned crop_left_offset;
    unsigned crop_right_offset;
    unsigned crop_top_offset;
    unsigned log2_max_frame_num_minus4;
    unsigned log2_max_poc_lsb_minus4;
    unsigned num_ref_frames_in_poc_cycle;
    unsigned max_num_ref_frames;
    unsigned poc_type;
    unsigned pic_width_in_mbs_minus1;
    unsigned pic_height_in_map_units_minus1;
    unsigned sps_id;

    int  offset_for_non_ref_pic;
    int *offset_for_ref_frame;
    int  offset_for_top_to_bottom_field;

    int  bit_depth_luma_minus8;
    int  delta_pic_order_always_zero_flag;
    int  direct_8x8_inference_flag;
    int  frame_cropping_flag;
    int  frame_mbs_only_flag;
    int  gaps_in_frame_num_allowed_flag;
    int  level_idc;
    int  max_dec_frame_buffering;
    int  mb_aff_flag;
    int  profile_idc; // 66=baseline, 77=main, 100=high
    int  separate_color_plane_flag;
    int  transform_bypass_flag;

    /* sequence-level scaling lists, resolved: Flat when seq_scaling_matrix_present_flag is 0 */
    bool         seq_scaling_matrix_present_flag;
    ScalingLists scaling;

    int8_t constraint_set0_flag;
    int8_t constraint_set1_flag;
    int8_t constraint_set2_flag;
    int8_t constraint_set3_flag;
    int8_t constraint_set4_flag;
    int8_t constraint_set5_flag;



    // DERIVED
    int  bit_depth_luma;     // bit_depth_luma_minus8 + 8
    unsigned bit_depth_chroma;   // bit_depth_chroma_minus8 + 8
    unsigned log2_max_frame_num; // log2_max_frame_num_minus4 + 4
    unsigned log2_max_poc_lsb; // log2_max_poc_lbs_minus4 + 4
    unsigned pic_width_in_mbs; // pic_width_in_mbs_minus1 + 1
    unsigned pic_height_in_map_units; // (pic_height_in_map_units_minus1 + 1) * (2 - frame_mbs_only_flag)
    unsigned pic_width_samples_l;
    unsigned pic_height_samples_l;

} SPS ;


/* seq_parameter_set_mvc_extension(), G.7.3.2.1.4 (H.7.3.2.1.4 in editions up to 2021)
 *
 * "view_id" values are view ids, the index i in the arrays below is the view order index (ViewIdx) of a view,
 * its position in view_id[]. View 0 is the base view, it has no inter-view references. */
typedef struct SPSMvcExt {
    unsigned num_views;                                // num_views_minus1 + 1
    uint16_t view_id[MAX_MVC_VIEWS];

    /* inter-view references of the view with view order index i, for list X (0 or 1):
     * used by anchor view components (anchor_pic_flag = 1) / by non-anchor ones */
    uint8_t  num_anchor_refs    [MAX_MVC_VIEWS][2];
    uint8_t  num_non_anchor_refs[MAX_MVC_VIEWS][2];
    uint16_t anchor_ref    [MAX_MVC_VIEWS][2][MAX_INTER_VIEW_REFS];  // view_id of the references
    uint16_t non_anchor_ref[MAX_MVC_VIEWS][2][MAX_INTER_VIEW_REFS];

    /* NOT stored: level values / operation points (parsed and checked, but not used by the decoding process)
     * and mvc_vui_parameters_extension() (not even parsed, nothing follows it that is needed) */
} SPSMvcExt;

/* subset_seq_parameter_set_rbsp(), NAL unit type 15: a seq_parameter_set_data() with the same syntax as
 * a SPS, followed by the MVC extension. It is used to decode the non-base views, and lives in its own
 * id space: a PPS refers to a SPS when it is used by a base view slice, to a subset SPS when it is used
 * by a coded slice extension (NAL unit type 20) */
typedef struct SubsetSPS {
    SPS       sps;   // must stay the first member: a SubsetSPS * can be used as a SPS *
    SPSMvcExt mvc;
} SubsetSPS;


typedef struct PPS {
    // RAW (from bitstream)
    unsigned num_ref_idx_l0_default_active_minus1;
    unsigned num_ref_idx_l1_default_active_minus1;
    unsigned num_slice_groups_minus1;
    unsigned pps_id;
    unsigned sps_id;

    int  chroma_qp_index_offset;
    int  second_chroma_qp_index_offset;
    int  pic_init_qp_minus26;
    int  pic_init_qs_minus26;

    int  bottom_field_pic_order_in_frame_present_flag;
    int  constrained_intra_pred_flag;
    int  deblocking_filter_control_present_flag;
    int  cabac_flag;
    int  redundant_pic_cnt_present_flag;
    int  transform_8x8_mode_flag;
    int  weighted_pred_flag;
    int  weighted_bipred_idc;


    /* pic-level scaling lists as parsed. They can not be resolved here because the fall-back rules depend
     * on the SPS that the PPS ends up being used with, see ps_resolve_scaling() */
    bool         pic_scaling_matrix_present_flag;
    bool         pic_scaling_list_present_flag[8];
    bool         pic_scaling_list_use_default[8];
    ScalingLists pic_scaling_list;   // only the lists flagged as present are meaningful

    // DERIVED
    unsigned num_ref_idx_l0_default_active;
    unsigned num_ref_idx_l1_default_active;
    unsigned num_slice_groups;
    int  pic_init_qp;
    int  pic_init_qs;

} PPS ;


typedef struct ParamSets {
    SPS       *sps_list[MAX_SPS_COUNT];
    SubsetSPS *subset_sps_list[MAX_SPS_COUNT];   // separate id space from sps_list
    PPS       *pps_list[MAX_PPS_COUNT];            // shared by both, see SubsetSPS

    /* active SPS of the base view, NULL before the first picture. It is a copy: a new SPS with the same id can be
     * received at any time, but is only used from the next picture that refers to it, see activate_sps() */
    SPS *sps;
    SPS  active_sps;

    /* the parameter set being parsed, that is not in the lists above yet. Parsing errors do not return to the
     * parsing functions: it is freed by the next one, or with the rest */
    void *parsing;

    /* incremented each time a parameter set is parsed. Parameter sets are replaced by freeing the old struct
     * and allocating a new one, so a pointer can not tell if what it points to changed */
    uint32_t generation;

    /* what ctx->levelScale* currently holds, see ps_activate_scaling() */
    const SPS *scaling_sps;
    const PPS *scaling_pps;
    uint32_t   scaling_generation;

} ParamSets ;


int  get_profile (ParamSets *ps);
int  decode_sps  (Undo264Context *ctx);
int  decode_subset_sps(Undo264Context *ctx);
int  decode_pps  (Undo264Context *ctx);
int  decode_vui (SPS *sps, Undo264Context *ctx);

/* the SPS a PPS refers to, for a slice of NAL unit type 20 (non_base_view = true) or of any other type.
 * NULL if there is none */
static inline SPS *ps_get_sps(const ParamSets *ps, const PPS *pps, bool non_base_view) {
    if (pps->sps_id >= MAX_SPS_COUNT) return NULL;
    return non_base_view ? (ps->subset_sps_list[pps->sps_id] ? &ps->subset_sps_list[pps->sps_id]->sps : NULL)
                         : ps->sps_list[pps->sps_id];
}

/* resolves the scaling lists that a slice using this SPS and PPS decodes with (7.4.2.2, Table 7-2) */
void ps_resolve_scaling(const SPS *sps, const PPS *pps, ScalingLists *out);

/* makes ctx->levelScale* match the SPS and PPS of the slice being decoded; has to be called by each slice
 * header, as slices of a picture, and of different views, can use different parameter sets */
void ps_activate_scaling(Undo264Context *ctx, const SPS *sps, const PPS *pps);

void ps_set_active_sps(ParamSets *ps, const SPS *sps);

void ps_uninit   (ParamSets *ps);


#endif //H264_PS_H