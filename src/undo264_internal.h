//
// Created by gmathix on 3/20/26.
//

#ifndef H264_DECODER_H
#define H264_DECODER_H


#include "global.h"
#include "../include/undo264.h"

#include "error.h"
#include "util/strbuf.h"




/* the context is const for most of the macroblock decoding, which can still find errors in the stream */
#define DEC_FAIL(d, code, ...) \
    FAIL((&((Undo264Context *)(d))->err), (&((Undo264Context *)(d))->err_jmp), (code), __VA_ARGS__)
#define DEC_CHECK(d, cond, code, ...) \
    CHECK((&((Undo264Context *)(d))->err), (&((Undo264Context *)(d))->err_jmp), (cond), (code), __VA_ARGS__)


#define DEFAULT_NAL_BUFFER_SIZE (1024*1024*10)

typedef struct Undo264Context {
    bool initialized;

    Undo264Settings settings;


    /* error handling */
    jmp_buf  err_jmp;
    int      jmp_armed;
    int      failed;
    DecError err;

    int maxFrameNum;
    int maxLongTermFrameIdx;

    struct BitReader        *br;
    struct BitReader        *nal_br;
    struct CabacContext     *cabac;
    struct CavlcContext     *cavlc;
    struct DPB              *dpb;
    struct DSPContext       *dsp;
    struct FrameOutputQueue *output_queue;
    struct Macroblock       *scratchMb;
    struct Macroblock       *currMb;
    struct MvcState         *mvc;
    struct NalUnit          *next_nal_unit;
    struct ParamSets        *ps;
    struct Picture          *curr_pic;
    struct PicturePool      *pool;
    struct Slice            *current_slice;

    uint8_t *nal_payload; // contains NAL data after RBSP stripping
    size_t   nal_payload_size;

    bool   flushed;     // undo264_flush() was called, and no NAL unit was decoded since
    StrBuf dump_header; // undo264_get_dump_header()




    bool pic_pool_initialized;



    /* dequantization tables of the (SPS, PPS) pair of the current slice, see ps_activate_scaling().
     * The scaling lists themselves live in the SPS / PPS */

    int16_t (*levelScale4x4) [52][4][4];
    int16_t (*levelScale8x8) [52][8][8];



    /* metadata */

    bool mb_metadata_initialized;
    int  num_mbs;
    int  mb_width;
    int  mb_height;

    struct MacroblockMetadata *mb_metadata;
    uint8_t (*total_coeffs)           [24]; // CAVLC: 16 values for luma, 4 values for Cb, 4 values for Cr
    uint8_t (*mvd)                    [2][8][2]; // CABAC: absolute vector differences of the 4x4 blocks that the next macroblocks
                                                 // see: bottom row from the left, then right column from the top

    int8_t prevQPY;



    /* what the reference lists of the current slice are in the macroblock state (MbRefs)
     * set up in setup_slice_refs() at the start of decoding a slice */
    struct {
        uint16_t id[2][1 + MAX_NUM_REF_PICTURES + 1]; // dpb_pic_id of refs[list][1+ref_idx], 0 for ref_idx -1

        /* temporal direct prediction only */
        int8_t   l0_idx[MAX_PIC_IDS];                  // lowest index in L0 of the picture with that id, -1 if it is not there
        int16_t  temporal_scale[MAX_NUM_REF_PICTURES]; // DistScaleFactor for each reference of L0, 256 when there is no scaling
    } slice_refs ;



    /* weighted prediction variables */
    struct {
        bool is_active; // implicitMode == 1 || explicitMode == 1
        int logWD[3];
        int weight[2][3];
        int offset[2][3];

        /* parsing */
        unsigned luma_log2_weight_denom;
        unsigned chroma_log2_weight_denom;
        int luma_weight[2][MAX_NUM_REF_PICTURES];
        int luma_offset[2][MAX_NUM_REF_PICTURES];
        int chroma_weight[2][MAX_NUM_REF_PICTURES][2];
        int chroma_offset[2][MAX_NUM_REF_PICTURES][2];
    } wpred ;



    struct {
        int16_t blk_4x4_mb_neighbors        [16][4];
        int8_t  blk_4x4_neighbor_idx        [16][4];
        int8_t  blk_4x4_neighbor_coords  [16][4][2];
        int16_t blk_2x2_mb_neighbors         [4][4];
        int8_t  blk_2x2_neighbor_idx         [4][4];
        int8_t  blk_2x2_neighbor_coords   [4][4][2];
    } blk_off ;




    /* helper buffers  */

    /* reference sample buffers for every MB partition dimension
     * needs 5 extra pixel length for qpel */
    uint8_t buf_16x16 [(16+5) * (16+5)];
    uint8_t buf_16x8  [(16+5) * (8+5)];
    uint8_t buf_8x8   [(8+5)  * (8+5)];
    uint8_t buf_8x4   [(8+5)  * (4+5)];
    uint8_t buf_4x4   [(4+5)  * (4+5)];
    uint8_t buf_4x2   [(4+5)  * (2+5)];
    uint8_t buf_2x2   [(2+5)  * (2+5)];
    uint8_t *mc_scratch_buffers[64]; // mc_scratch_buffers[(W * H) / 4 - 1] = &buf_WxH (same as buf_HxW)

    /* temp buffers for bipred sample accumulation */
    uint8_t temp_bi_buf_16x16 [2 * 256];
    uint8_t temp_bi_buf_16x8  [2 * 128];
    uint8_t temp_bi_buf_8x8   [2 *  64];
    uint8_t temp_bi_buf_8x4   [2 *  32];
    uint8_t temp_bi_buf_4x4   [2 *  16];
    uint8_t temp_bi_buf_4x2   [2 *   8];
    uint8_t temp_bi_buf_2x2   [2 *   2];
    uint8_t *mc_temp_bi_buffers[64]; // same idea as mc_scratch_buffers

    /* temp buffers for qpel horizontal/vertical pass pre-computation */
    int16_t qpel_pass_buf_16 [16+5];
    int16_t qpel_pass_buf_8  [ 8+5];
    int16_t qpel_pass_buf_4  [ 4+5];
    int16_t *qpel_pass_buffers[4];


    // small buffers used for bS derivation
    int16_t  mv_cache          [2][48];
    uint16_t ref_cache         [2][24]; // dpb_pic_id of the reference pictures, unique across views
    uint8_t  coded_cache          [24]; // whether the block has coefficients
} Undo264Context ;


void decoder_free_metadata(Undo264Context *ctx);
void decoder_alloc_metadata(Undo264Context *ctx);

/* called at the start of each picture with the SPS its first slice refers to, once the view of the slice is current */
struct SPS;
void activate_sps(Undo264Context *ctx, const struct SPS *sps, bool base_view, bool idr);

void *calloc_check(size_t nb, size_t size, Undo264Context *ctx);


#endif //H264_DECODER_H