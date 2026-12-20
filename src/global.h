//
// Created by gmathix on 4/6/26.
//

#ifndef H264_GLOBAL_H
#define H264_GLOBAL_H



#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <assert.h>


#define ALL_LOG     0

#define CAVLC_LOG   (ALL_LOG    |   0)
#define NAL_LOG     (ALL_LOG    |   0)


#define always_inline inline __attribute__((always_inline))
#define flatten __attribute__((flatten))
#define unused __attribute__((unused))
#define dontuse(a) (void)(a);
#define OPTIMIZE_O0   __attribute__((optimize("O0")))
#define OPTIMIZE_O1   __attribute__((optimize("O1")))
#define OPTIMIZE_O2   __attribute__((optimize("O2")))
#define OPTIMIZE_O3   __attribute__((optimize("O3")))





#define MAX_NUM_REF_PICTURES    16  // it's 32 for fields but I won't implement them so
#define L0  0
#define L1  1

#define MAX_U8 255



extern const int debugging;
extern const int frame_debug;
extern const int mb_debug;
extern const int nb_frames_before_stop;
extern const int frame_num_debug;
extern const int poc_debug;





enum NalUnitType {
    NAL_UNSPECIFIED = 0,
    NAL_CODED_SLICE_OF_NON_IDR_PICTURE = 1,
    NAL_CODED_SLICE_DATA_PARTITION_A = 2,
    NAL_CODED_SLICE_DATA_PARTITION_B = 3,
    NAL_CODED_SLICE_DATA_PARTITION_C = 4,
    NAL_CODED_SLICE_OF_IDR_PICTURE = 5,
    NAL_SEI = 6,
    NAL_SPS = 7,
    NAL_PPS = 8,
    NAL_AUD = 9,
    NAL_EOSEQ = 10,
    NAL_EOSTREAM = 11,
    NAL_FILLER_DATA = 12,
    NAL_SPS_EXTENSION = 13,
    NAL_PREFIX = 14,
    NAL_SUBSET_SPS = 15,

    // 16..18 : reserved
    NAL_RS16 = 16,
    NAL_RS17 = 17,
    NAL_RS18 = 18,

    NAL_CODED_SLICE_OF_AUX_CODED_PICTURE = 19,
    NAL_CODED_SLICE_EXTENSION = 20,

    // 21..23 : reserved
    NAL_RS21 = 21,
    NAL_RS22 = 22,
    NAL_RS23 = 23,

    // 24..31 : unspecified
    NAL_UNSPEC24 = 24,
    NAL_UNSPEC25 = 25,
    NAL_UNSPEC26 = 26,
    NAL_UNSPEC27 = 27,
    NAL_UNSPEC28 = 28,
    NAL_UNSPEC29 = 29,
    NAL_UNSPEC30 = 30,
    NAL_UNSPEC31 = 31,
} ;


enum Profile {
    PROFILE_CAVLC_444       =  44,
    PROFILE_BASELINE        =  66,
    PROFILE_MAIN            =  77,
    PROFILE_EXTENDED        =  88,
    PROFILE_HIGH            = 100,
    PROFILE_HIGH_10         = 110,
    PROFILE_HIGH_422        = 122,
    PROFILE_HIGH_PRED_444   = 244,

    /* profiles of Annexes F (SVC), G (MVC) and H (MVC + depth) that undo264 has to recognize,
     * (subset SPS carry these) */
    PROFILE_SCALABLE_BASELINE        =  83,
    PROFILE_SCALABLE_HIGH            =  86,
    PROFILE_MULTIVIEW_HIGH           = 118,
    PROFILE_STEREO_HIGH              = 128,
    PROFILE_MFC_HIGH                 = 134,
    PROFILE_MFC_DEPTH_HIGH           = 135,
    PROFILE_MULTIVIEW_DEPTH_HIGH     = 138,
    PROFILE_ENHANCED_MULTIVIEW_DEPTH = 139,
};

/* scaling lists, in zig-zag order as in the bitstream.
 * [0..2] intra Y/Cb/Cr 4x4, [3..5] inter Y/Cb/Cr 4x4, 8x8: [0] intra Y, [1] inter Y */
typedef struct ScalingLists {
    int16_t list4x4[6][16];
    int16_t list8x8[2][64];
} ScalingLists;

enum MMCO_values {
    MMCO_END_LOOP                   = 0,
    MMCO_MARK_SHORT_TERM_UNUSED     = 1,
    MMCO_MARK_LONG_TERM_UNUSED      = 2,
    MMCO_MARK_LONG_TERM_ASSIGN      = 3,
    MMCO_MARK_OOB_LONG_TERM_UNUSED  = 4,
    MMCO_RESET                      = 5,
    MMCO_MARK_CURR_AS_LONG_TERM     = 6
} ;


typedef enum {
    UNDO_OK              = 0,
/*  SANITIZER_ERR        = 1, */
    UNDO_ERR_BITSTREAM   = 2, // invalid per spec or truncated bitstream
    UNDO_ERR_UNSUPPORTED = 3, // valid but out of scope, see below
    UNDO_ERR_LIMIT       = 4, // exceeds limits defined by level_idc
    UNDO_ERR_NOMEM       = 5,
    UNDO_ERR_INTERNAL    = 6,
    UNDO_ERR_OTHER       = 7,
} undo_status ;

// this also directly maps to ctxBlockCat
typedef enum {
    LUMA_INTRA_16x16_DC_LEVEL,
    LUMA_INTRA_16x16_AC_LEVEL,
    LUMA_LEVEL_4x4,
    CHROMA_DC_LEVEL,
    CHROMA_AC_LEVEL,
    LUMA_LEVEL_8x8,
    CB_INTRA_16x16_DC_LEVEL,
    CB_INTRA_16x16_AC_LEVEL,
    CB_LEVEL_4x4,
    CB_LEVEL_8x8,
    CR_INTRA_16x16_DC_LEVEL,
    CR_INTRA_16x16_AC_LEVEL,
    CR_LEVEL_4x4,
    CR_LEVEL_8x8,
} BlockType ;

typedef enum {
    BLOCK_16x16, BLOCK_16x8, BLOCK_8x16,
    BLOCK_8x8, BLOCK_8x4, BLOCK_4x8,
    BLOCK_4x4, BLOCK_4x2, BLOCK_2x4, BLOCK_2x2
} BlockShape ;
#define NUM_BLOCK_SHAPES_LUMA 7
#define NUM_BLOCK_SHAPES_CHROMA 7
#define NUM_BLOCK_SHAPES 10

char* blockType_to_string(int bt);
extern char* profile_to_string(int profile);


/* MVC limits of undo264. The syntax allows up to 1024 views, but a stream with more views than that
 * is rejected as unsupported (a decoder can only decode the views that its DPB can hold anyway) */
#define MAX_MVC_VIEWS       32
#define MAX_INTER_VIEW_REFS 15  // num_{non_}anchor_refs_lX[i] <= Min(15, num_views_minus1)

/* nal_units_header_mvc_extension(), 3 bytes following the NAL header byte of
 * NAL types 14 (prefix) and 20 (coded slice extension), when svc_extension_flag = 0 */
typedef struct NalMvcExt {
    bool     valid;           // extension was present, complete and svc_extension_flag = 0
    bool     non_idr_flag;    // 1: not an IDR view component (IdrPicFlag = !non_idr_flag)
    bool     anchor_pic_flag;
    bool     inter_view_flag; // 1: this component may be used for inter-view prediction
    uint8_t  priority_id;     // 6 bits
    uint8_t  temporal_id;     // 3 bits
    uint16_t view_id;         // 10 bits
} NalMvcExt ;

typedef struct NalUnit {
    const uint8_t *data;   // start of the RBSP buffer
                           // it begins with the MVC header extension if there is one
                           // use payload() / payload_size() below to skip it

    size_t        size;    // byte count AFTER emulation prevention removal
    uint8_t       ref_idc; // nal_ref_idc (bits 5-6 of first byte)
    uint8_t       type;    // nal_unit_type (low 5 bits of first byte)

    uint8_t       ext_size;
    bool          svc_extension_flag; // only meaningful when ext_size != 0. Unsupported by undo264 if set
    NalMvcExt     mvc;
} NalUnit;

static inline const uint8_t *nal_payload(const NalUnit *nal)      { return nal->data + nal->ext_size; }
static inline size_t         nal_payload_size(const NalUnit *nal) { return nal->size - nal->ext_size; }

typedef struct Coord {
    int16_t x;
    int16_t y;
} Coord ;

typedef struct MotionVector {
    int8_t ref_idx;
    int16_t x;
    int16_t y;
} MotionVector ;



#endif //H264_GLOBAL_H