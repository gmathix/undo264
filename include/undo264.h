/*
 * undo264 public API
 *
 * undo264 decodes H.264 (Constrained Baseline, Main, High, 8-bit 4:2:0 / 4:0:0, progressive frames) and the
 * non-base views of MVC streams (Multiview High, Stereo High). It is fed one NAL unit at a time from a memory
 * buffer holding an Annex B byte stream, and hands back decoded frames in output order.
 *
 * Frames and pictures
 *   A *picture* is one decoded view component: three planes of samples.
 *   A *frame* is what is output at one instant: the pictures of all the views of one access unit, base view first,
 *   then in view order index (VOIdx) order. An AVC stream (or an MVC stream decoded with all_views = false) only
 *   has frames of one picture. An MVC frame may have fewer pictures than the stream has views, if a view component
 *   was missing from its access unit, which is why the number of views is given per frame.
 *
 * Threading
 *   There is no global mutable state: any number of decoders can be used concurrently from different threads.
 *   A given decoder must not be used by two threads at once.
 *
 * Typical use:
 *
 *     Undo264Settings s;
 *     undo264_default_settings(&s);
 *     s.all_views = true;
 *     Undo264Decoder *dec = undo264_alloc(&s);
 *
 *     const uint8_t *nal = undo264_find_start_code(buf, end);
 *     for (;;) {
 *         int ret = undo264_decode_nal(dec, nal, end, &nal);
 *         if (ret == UNDO264_END) undo264_flush(dec);     // end of the buffer: release what is left in the DPBs
 *         else if (ret != UNDO264_OK && ret != UNDO264_AGAIN) { fprintf(stderr, "%s\n", undo264_error_message(dec)); break; }
 *
 *         Undo264FrameInfo info;
 *         while (undo264_get_next_frame_info(dec, &info) == UNDO264_OK) {
 *             for (int v = 0; v < info.num_views; v++) {
 *                 Undo264Picture pic;
 *                 undo264_get_frame(dec, &pic);
 *                 const Undo264PictureInfo *details = undo264_get_picture_info(dec);  // NULL unless info.has_dump
 *                 consume(&pic, details);
 *             }
 *         }
 *         if (ret == UNDO264_END) break;
 *     }
 *     undo264_free(&dec);
 */

#ifndef UNDO264_H
#define UNDO264_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/* the symbols of the shared library. UNDO264_SHARED must be defined to use it on Windows, the CMake target and the
 * pkg-config file do it */
#if defined(_WIN32) && defined(UNDO264_SHARED)
#  ifdef UNDO264_BUILDING
#    define UNDO264_API __declspec(dllexport)
#  else
#    define UNDO264_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__)
#  define UNDO264_API __attribute__((visibility("default")))
#else
#  define UNDO264_API
#endif

#ifdef __cplusplus
extern "C" {
#endif


/* views an MVC stream can have for undo264 (the syntax allows 1024, more than 32 is rejected as unsupported) */
#define UNDO264_MAX_VIEWS 32


/* ---------------------------------------------------------------------------------------------------------------
 * Status codes. Every function returning int returns one of these.
 * --------------------------------------------------------------------------------------------------------------- */

typedef enum Undo264Status {
    UNDO264_OK              = 0,
    UNDO264_ERR_BITSTREAM   = 2,  // invalid per the spec, or truncated
    UNDO264_ERR_UNSUPPORTED = 3,  // valid, but out of undo264's scope (fields, MBAFF, 4:2:2/4:4:4, >8 bits, FMO, POC type 1 ...)
    UNDO264_ERR_LIMIT       = 4,  // exceeds the limits set by level_idc
    UNDO264_ERR_NOMEM       = 5,
    UNDO264_ERR_INTERNAL    = 6,
    UNDO264_ERR_INVALID     = 7,  // invalid argument, or call made in a state that does not allow it

    /* not errors */
    UNDO264_AGAIN           = 8,  // decode_nal: frames must be fetched before this NAL unit can be decoded (it was not consumed)
                                  // get_*: no frame is ready yet, decode more NAL units
    UNDO264_END             = 9,  // decode_nal: nothing left in the buffer (buf >= end)
                                  // get_*: undo264_flush() was called and every frame has been fetched
} Undo264Status ;

/* static string describing a status code */
UNDO264_API const char *undo264_status_string(int status);



/* ---------------------------------------------------------------------------------------------------------------
 * Decoder settings, fixed for the lifetime of a decoder
 * --------------------------------------------------------------------------------------------------------------- */

/* Logging: nothing global, each decoder has its own verbosity and its own destination for its messages */
enum {
    UNDO264_LOG_QUIET = 0,  // nothing is logged, errors are only reported by the status codes
    UNDO264_LOG_INFO  = 1,  // errors, warnings (oddities that do not stop the decoder), and one line per parameter
                            // set, slice and picture
    UNDO264_LOG_DEBUG = 2,  // also the NAL units, the content of the parameter sets and of the slice headers, the
                            // reference lists and their modifications, the MMCOs, the DPB, output and MVC operations.
                            // The macroblocks are not logged, see "Picture info" below for them
};

/* message is a single line without a newline at the end, only valid during the call. level is the lowest verbosity
 * the message is logged at (UNDO264_LOG_INFO or UNDO264_LOG_DEBUG). It is called from the thread that is using the
 * decoder, and must not call the functions of undo264 on that decoder. */
typedef void (*Undo264LogCallback)(void *opaque, int level, const char *message);

enum {
    UNDO264_SIMD_NONE = 0,
    UNDO264_SIMD_SSE  = 1 << 0,
    UNDO264_SIMD_AVX2 = 1 << 1,
    UNDO264_SIMD_ALL  = ~0,
};

typedef struct Undo264Settings {
    /* MVC: decode and output the non-base views. When false, the NAL units of the other views are ignored and every
     * frame has exactly one picture, as with a decoder that does not know about MVC. */
    bool all_views;

    /* in-loop deblocking filter. Turning it off gives a non-conforming output (drift), for inspection only. */
    bool deblock;

    /* initial value of the picture info switch, see undo264_set_dump_info() */
    bool dump_info;

    /* UNDO264_SIMD_* mask of the instruction sets the decoder may use. It is intersected with what the CPU supports
     * and what undo264 was compiled with, so UNDO264_SIMD_ALL is always safe. */
    unsigned simd;

    /* UNDO264_LOG_* */
    int verbosity;

    /* where the messages go, stderr if NULL. log_opaque is passed back to it as is */
    Undo264LogCallback log_callback;
    void *log_opaque;
} Undo264Settings ;

/* all_views = false, deblock = true, dump_info = false, simd = UNDO264_SIMD_ALL, verbosity = UNDO264_LOG_QUIET,
 * log_callback = NULL. Always start from these values: a later version may add settings. */
UNDO264_API void undo264_default_settings(Undo264Settings *settings);



/* ---------------------------------------------------------------------------------------------------------------
 * Lifetime
 * --------------------------------------------------------------------------------------------------------------- */

typedef struct Undo264Decoder Undo264Decoder;   // opaque

/* settings may be NULL for the defaults. Returns NULL if out of memory. */
UNDO264_API Undo264Decoder *undo264_alloc(const Undo264Settings *settings);

/* frees the decoder and everything it handed out (pictures, picture info, dumps), and sets *dec to NULL. *dec may be NULL. */
UNDO264_API void undo264_free(Undo264Decoder **dec);

/* drops all the decoding state (DPBs, pending frames, the current picture, a sticky error) but keeps the parameter
 * sets, e.g. before jumping to another IDR picture of the same stream. Invalidates every picture, picture info and dump. */
UNDO264_API void undo264_reset(Undo264Decoder *dec);



/* ---------------------------------------------------------------------------------------------------------------
 * Input
 * --------------------------------------------------------------------------------------------------------------- */

/* returns a pointer to the first byte following the first start code (00 00 01) in [buf, end), or end if there is
 * none. Use it once to find the first NAL unit of a buffer, undo264_decode_nal() then gives the next ones. */
UNDO264_API const uint8_t *undo264_find_start_code(const uint8_t *buf, const uint8_t *end);

/* decodes the NAL unit whose header byte is at buf. It ends at the next start code, or at end. On return, *next_nal
 * points to the header byte of the following NAL unit (or end), and can be passed back as buf.
 * The buffer is only read during the call, it can be released or overwritten afterwards.
 *
 * Returns:
 *   UNDO264_OK      the NAL unit was decoded (or ignored, e.g. SEI, or a non-base view when all_views is false)
 *   UNDO264_AGAIN   frames are waiting to be fetched, and the decoder needs the room they take: fetch them all, then
 *                   call again with the same buf (*next_nal == buf)
 *   UNDO264_END     buf >= end
 *   UNDO264_ERR_*   the decoder stops: the error is sticky, every following call returns it until undo264_reset().
 *                   Frames that were already ready can still be fetched. undo264_error_message() tells more.
 */
UNDO264_API int undo264_decode_nal(Undo264Decoder *dec, const uint8_t *buf, const uint8_t *end, const uint8_t **next_nal);

/* end of the stream: every picture still in the DPBs becomes ready for output. Once they are all fetched, the get_*
 * functions return UNDO264_END. A picture whose last slices are missing is dropped. Decoding a NAL unit afterwards
 * starts a new stream, whose decode_idx and output_idx continue those of the previous one. */
UNDO264_API void undo264_flush(Undo264Decoder *dec);

/* description of the last error, "" if there was none. Valid until the next call. */
UNDO264_API const char *undo264_error_message(const Undo264Decoder *dec);



/* ---------------------------------------------------------------------------------------------------------------
 * Video usability information (VUI, Annex E): how the pictures are meant to be displayed
 * --------------------------------------------------------------------------------------------------------------- */

/* A stream does not have to send any of this: what it does not send, or what it sends with a value that means
 * "unspecified", has the default value given below. */
typedef struct Undo264VUI {
    bool present;                 // the SPS has VUI parameters

    /* frames per second = fps_num / fps_den, a reduced fraction. 0 / 1 if the stream does not tell.
     * It is time_scale / (2 * num_units_in_tick): a tick is the duration of a field, even in a progressive stream */
    int64_t  fps_num, fps_den;
    bool     fixed_frame_rate;    // false: the time between two frames may vary
    uint32_t num_units_in_tick;   // as sent, 0 by default
    uint32_t time_scale;

    /* shape of a sample, width : height. 1:1 by default */
    int sar_width, sar_height;
    int aspect_ratio_idc;         // as sent (table E-1), 0 (unspecified) by default. 255: the ratio is sent explicitly

    /* conversion to RGB. The codes are those of tables E-3 to E-5 */
    bool full_range;              // false (default): luma is in 16-235 and chroma in 16-240. true: both are in 0-255
    int  matrix_coefficients;     // 1: BT.709, 5 and 6: BT.601, 9: BT.2020, 2 (default): unspecified ...
    int  colour_primaries;        // 2 (unspecified) by default
    int  transfer_characteristics;
    int  video_format;            // table E-2, 5 (unspecified) by default
    int  chroma_sample_loc_type;  // where the chroma samples are (figure E-1), 0 (left, between two rows) by default
} Undo264VUI ;



/* ---------------------------------------------------------------------------------------------------------------
 * Picture info: how a picture was coded (parameter sets, slice headers, DPB, macroblocks)
 *
 * It is recorded per frame: a frame has it if the switch is on when the first slice of its base view picture is
 * decoded, and then all its views do. It can thus be turned on only around the frames of interest, e.g. after
 * seeking, without slowing down the decoding of the other ones.
 *
 * It comes in two forms, made from the same data: C structs (undo264_get_picture_info()), and JSON for the programs
 * that read it from a file (undo264_get_picture_dump()). The JSON is only written when it is asked for, which takes
 * much longer than recording the info.
 * --------------------------------------------------------------------------------------------------------------- */

/* takes effect from the next access unit whose decoding starts */
UNDO264_API void undo264_set_dump_info(Undo264Decoder *dec, bool enable);


enum {
    UNDO264_MAX_REFS      = 16,  // entries of a reference list
    UNDO264_MAX_DPB_SLOTS = 17,  // 16 frames, and the room to store the current one
};

typedef enum Undo264MbType {
    UNDO264_MB_NONE   = -1,  // not decoded: its slice is missing from the stream
    UNDO264_MB_I4x4   = 0,
    UNDO264_MB_I8x8   = 1,
    UNDO264_MB_I16x16 = 2,
    UNDO264_MB_PCM    = 3,
    UNDO264_MB_SKIP   = 4,   // P_Skip or B_Skip
    UNDO264_MB_DIRECT = 5,   // B_Direct_16x16
    UNDO264_MB_16x16  = 6,   // inter, from here on
    UNDO264_MB_16x8   = 7,
    UNDO264_MB_8x16   = 8,
    UNDO264_MB_8x8    = 9,   // see sub_mb_type
} Undo264MbType ;

typedef enum Undo264SubMbType {
    UNDO264_SUB_MB_NONE   = -1, // the macroblock is not a UNDO264_MB_8x8
    UNDO264_SUB_MB_DIRECT = 0,
    UNDO264_SUB_MB_8x8    = 1,
    UNDO264_SUB_MB_8x4    = 2,
    UNDO264_SUB_MB_4x8    = 3,
    UNDO264_SUB_MB_4x4    = 4,
} Undo264SubMbType ;

typedef enum Undo264SliceType {
    UNDO264_SLICE_P  = 0,
    UNDO264_SLICE_B  = 1,
    UNDO264_SLICE_I  = 2,
    UNDO264_SLICE_SP = 3,
    UNDO264_SLICE_SI = 4,
} Undo264SliceType ;

typedef enum Undo264RefMarking {
    UNDO264_REF_UNUSED     = 0, // not a reference anymore, it only waits for its output
    UNDO264_REF_SHORT_TERM = 1,
    UNDO264_REF_LONG_TERM  = 2,
} Undo264RefMarking ;

/* names a picture: the decode_idx and view_idx of its Undo264Picture. In a non-base view, view_idx can be another view
 * than the one of the picture that uses the reference (inter-view prediction).
 * Both are -1 if there is no picture, or if it was made up to fill a gap in frame_num */
typedef struct Undo264PictureRef {
    int decode_idx;
    int view_idx;
} Undo264PictureRef ;

/* The fields below have the names and the meaning of the syntax elements of the spec (7.4), with the "_minusN" and
 * "log2_" ones already converted. */

typedef struct Undo264SPSInfo {
    int  sps_id;
    bool subset;                     // subset SPS, used by the non-base views. They have their own ids
    int  profile_idc;
    const char *profile_name;        // static string
    int  constraint_flags;           // bit i: constraint_seti_flag
    int  level_idc;                  // 10 times the level
    int  chroma_format_idc;
    int  max_frame_num;
    int  poc_type;
    int  max_poc_lsb;                // 0 unless poc_type is 0
    int  max_num_ref_frames;
    bool gaps_in_frame_num_allowed;
    int  width_mbs, height_mbs;
    bool direct_8x8_inference;
    bool frame_cropping;
    int  crop_left, crop_right, crop_top, crop_bottom;  // luma samples
    bool scaling_matrix;             // the SPS has its own scaling lists
    Undo264VUI vui;
} Undo264SPSInfo ;

typedef struct Undo264PPSInfo {
    int  pps_id;
    int  sps_id;
    bool cabac;                      // false: CAVLC
    int  num_ref_idx_default_active[2];
    bool weighted_pred;
    int  weighted_bipred_idc;        // 0: off, 1: explicit, 2: implicit
    int  pic_init_qp, pic_init_qs;
    int  chroma_qp_index_offset[2];  // Cb, Cr
    bool deblocking_filter_control_present;
    bool constrained_intra_pred;
    bool redundant_pic_cnt_present;
    bool transform_8x8_mode;
    bool scaling_matrix;             // the PPS has its own scaling lists
} Undo264PPSInfo ;

typedef struct Undo264SliceInfo {
    int  sps_idx, pps_idx;           // position of its parameter sets in the arrays of Undo264PictureInfo, not their ids
    int  first_mb;
    int  num_mbs;
    int  type;                       // Undo264SliceType
    int  frame_num;
    bool idr;
    int  idr_pic_id;                 // 0 unless idr
    int  poc_lsb;                    // 0 unless poc_type is 0
    bool direct_spatial_mv_pred;     // B slices. false: temporal
    bool num_ref_idx_active_override;
    int  num_ref_idx_active[2];      // entries of ref_list that the slice can use, 0 for the lists it does not have
    int  cabac_init_idc;             // 0 unless P or B with CABAC
    int  qp;                         // initial QP of the slice
    int  disable_deblocking_filter_idc;     // 0: on, 1: off, 2: on, but not across the edges of the slice
    int  alpha_c0_offset, beta_offset;

    /* reference picture lists 0 and 1. They can have more pictures than num_ref_idx_active, or holes if pictures are missing */
    Undo264PictureRef ref_list[2][UNDO264_MAX_REFS];
} Undo264SliceInfo ;

typedef struct Undo264DPBSlot {
    int decode_idx;                  // -1 if the slot is empty, or has a frame that fills a gap in frame_num
    int poc;
    int marking;                     // Undo264RefMarking
} Undo264DPBSlot ;

typedef struct Undo264PictureInfo {
    int width_mbs, height_mbs;
    int nal_ref_idc;                 // 0: not a reference picture

    /* parameter sets that the slices use, and the slices in decoding order */
    int num_sps, num_pps, num_slices;
    const Undo264SPSInfo   *sps;
    const Undo264PPSInfo   *pps;
    const Undo264SliceInfo *slices;

    /* DPB of the view of the picture, when the picture was decoded: the picture itself is not in it yet */
    int            dpb_size;
    Undo264DPBSlot dpb[UNDO264_MAX_DPB_SLOTS];

    /* Macroblocks: arrays of width_mbs * height_mbs entries, in raster order.
     * [4] is indexed by 8x8 block and [16] by 4x4 block, both in raster order inside of the macroblock too.
     * Only mb_type is meaningful for the macroblocks that were not decoded (UNDO264_MB_NONE). */
    const int32_t *slice_idx;               // position in slices
    const int8_t  *mb_type;                 // Undo264MbType
    const int8_t  (*sub_mb_type)[4];        // Undo264SubMbType
    const uint8_t *qp;                      // luma, 0-51
    const uint8_t *cbp;                     // coded_block_pattern: bit i is the luma 8x8 block i, bits 4-5 are chroma (0-2).
                                            // 47 (everything) for PCM
    const uint8_t *transform_8x8;           // 1: 8x8 transform, 0: 4x4
    const int8_t  (*intra_modes)[16];       // prediction modes: 16 values for I4x4, the first 4 for I8x8, the first one for
                                            // I16x16. -1 for the others. The dump header has their names
    const int8_t  *intra_chroma_mode;       // -1 for inter and PCM macroblocks

    /* inter prediction, of the macroblocks whose type is UNDO264_MB_SKIP or above */
    const uint8_t (*pred_lists)[4];         // lists used: 0 for none (intra), 1: L0, 2: L1, 3: both
    const int8_t  (*ref_idx)[2][4];         // per list, index in the ref_list of the slice. -1 if the list is not used
    const int16_t (*mv)[2][16][2];          // per list, x and y in quarter samples. Undefined if the list is not used
} Undo264PictureInfo ;

/* info of the picture returned by the last successful undo264_get_frame() call, NULL if its frame was decoded without
 * the switch (or if no picture was returned yet). It is owned by the decoder, and stays valid with everything it points
 * to as long as the picture does (see undo264_get_frame()). */
UNDO264_API const Undo264PictureInfo *undo264_get_picture_info(Undo264Decoder *dec);

/* picture that the 8x8 block blk (0-3) of a macroblock is predicted from with list 0 or 1. {-1, -1} if there is none */
static inline Undo264PictureRef undo264_block_ref(const Undo264PictureInfo *info, int mb, int list, int blk) {
    Undo264PictureRef ref = { -1, -1 };
    if (info->mb_type[mb] != UNDO264_MB_NONE && info->ref_idx[mb][list][blk] >= 0) {
        ref = info->slices[info->slice_idx[mb]].ref_list[list][info->ref_idx[mb][list][blk]];
    }
    return ref;
}


/* the "info" JSON record: schema version, the decoder settings at the time of the first call, and the tables that map the
 * codes used in the picture records to names (mb types, intra modes ...). NULL if out of memory. Owned by the decoder,
 * valid until undo264_free(). */
UNDO264_API const char *undo264_get_dump_header(Undo264Decoder *dec, size_t *len);

/* the info of the same picture in JSON, NULL when undo264_get_picture_info() is, or if out of memory. It is a series of
 * newline-terminated JSON records ("JSON lines"):
 *   - one "sps" record and one "pps" record per parameter set used by the picture's slices, so that every dump is
 *     self-contained (a picture can be inspected without the ones before it)
 *   - one "frame" record: picture header (now with view_idx / view_id), slice headers, DPB status, macroblock data
 * decoded_idx counts the pictures of one view. In the records of non-base views, which can reference pictures of other
 * views, each array of decoded_idx (dpb_status.l0 / l1, ref_dec_idx_l0 / l1) comes with the array of their view_idx
 * (l0_view_idx ..., ref_view_idx_l0 ...). dpb_status.slots only has pictures of the view itself.
 * Concatenating the header and the dumps of all the base view pictures gives what the command line decoder writes with
 * --dump-info.
 * The string is NUL-terminated, *len (if len is not NULL) gets its length without the NUL. It is owned by the
 * decoder and stays valid as long as the picture does. */
UNDO264_API const char *undo264_get_picture_dump(Undo264Decoder *dec, size_t *len);



/* ---------------------------------------------------------------------------------------------------------------
 * Output
 * --------------------------------------------------------------------------------------------------------------- */

typedef struct Undo264FrameInfo {
    int  num_views;                       // number of pictures in the frame (1 for AVC, or when all_views is false)
    int  next_view;                       // how many of them were already fetched, 0 unless called mid-frame
    uint16_t view_id[UNDO264_MAX_VIEWS];  // view_id of each picture, in the order undo264_get_frame() returns them

    int  width, height;                   // cropped luma dimensions, the same for every view
    int  chroma_format_idc;               // 0: monochrome, 1: 4:2:0
    int  poc;                             // PicOrderCnt of the base view picture
    long output_idx;                      // position of the frame in output order, from 0
    bool idr;                             // the base view picture is an IDR picture
    bool has_dump;                        // the frame was decoded with the picture info switch on
    Undo264VUI vui;                       // of the base view: frame rate, sample aspect ratio, colours
} Undo264FrameInfo ;

typedef struct Undo264Picture {
    /* first sample of the cropped picture for each plane, Y / Cb / Cr. Samples are 8 bits.
     * For monochrome streams the chroma planes are there and filled with 128. */
    const uint8_t *planes[3];
    int stride_y, stride_c;               // bytes between rows
    int width_y, height_y;                // cropped
    int width_c, height_c;
    int chroma_format_idc;

    int  view_idx;                        // view order index, 0 for the base view
    int  view_id;
    int  poc;
    int  frame_num;
    long decode_idx;                      // position in the decoding order of its view, from 0
    long output_idx;                      // same as the frame's
    bool idr;
} Undo264Picture ;

/* describes the frame of the next picture undo264_get_frame() will return, without returning it.
 * Returns UNDO264_OK, UNDO264_AGAIN (no frame ready), or UNDO264_END (flushed and drained). */
UNDO264_API int undo264_get_next_frame_info(Undo264Decoder *dec, Undo264FrameInfo *info);

/* returns the next picture in output order: the pictures of a frame come one after the other, base view first, so
 * a frame takes info.num_views calls. Returns UNDO264_OK, UNDO264_AGAIN or UNDO264_END as above, *out being left
 * untouched if it is not UNDO264_OK.
 *
 * The samples (and the info, and the dump) of all the pictures of a frame stay valid until the first picture of the next frame is
 * returned, or until undo264_reset() / undo264_free(), so all the views of a frame can be used together. Decoding
 * NAL units in between does not invalidate them. */
UNDO264_API int undo264_get_frame(Undo264Decoder *dec, Undo264Picture *out);


#ifdef __cplusplus
}
#endif

#endif // UNDO264_H
