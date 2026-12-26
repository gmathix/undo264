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
 *                 const char *json = undo264_get_picture_dump(dec, NULL);  // NULL unless info.has_dump
 *                 consume(&pic, json);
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
                            // The macroblocks are not logged, see "Picture dump" below for them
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

    /* initial value of the picture dump switch, see undo264_set_dump_info() */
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

/* frees the decoder and everything it handed out (pictures, dumps), and sets *dec to NULL. *dec may be NULL. */
UNDO264_API void undo264_free(Undo264Decoder **dec);

/* drops all the decoding state (DPBs, pending frames, the current picture, a sticky error) but keeps the parameter
 * sets, e.g. before jumping to another IDR picture of the same stream. Invalidates every picture and dump. */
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
 * Picture dump (the JSON records the viewer reads)
 *
 * Dumping is decided per frame: a frame is dumped if the switch is on when the first slice of its base view picture
 * is decoded, and then all its views are. It can thus be turned on only around the frames of interest, e.g. after
 * seeking, without paying the cost of the dump (several times the decoding time) for the other ones.
 * --------------------------------------------------------------------------------------------------------------- */

/* takes effect from the next access unit whose decoding starts */
UNDO264_API void undo264_set_dump_info(Undo264Decoder *dec, bool enable);

/* the "info" record: schema version, the decoder settings at the time of the first call, and the tables that map the
 * codes used in the picture records to names (mb types, intra modes ...). NULL if out of memory. Owned by the decoder,
 * valid until undo264_free(). */
UNDO264_API const char *undo264_get_dump_header(Undo264Decoder *dec, size_t *len);

/* dump of the picture returned by the last successful undo264_get_frame() call, NULL if its frame was not dumped
 * (or no picture was returned yet, or out of memory). It is a series of newline-terminated JSON records ("JSON lines"):
 *   - one "sps" record and one "pps" record per parameter set used by the picture's slices, so that every dump is
 *     self-contained (a picture can be inspected without the ones before it)
 *   - one "frame" record: picture header (now with view_idx / view_id), slice headers, DPB status, macroblock data
 * decoded_idx counts the pictures of one view. In the records of non-base views, which can reference pictures of other
 * views, each array of decoded_idx (dpb_status.l0 / l1, ref_dec_idx_l0 / l1) comes with the array of their view_idx
 * (l0_view_idx ..., ref_view_idx_l0 ...). dpb_status.slots only has pictures of the view itself.
 * Concatenating the header and the dumps of all the base view pictures gives a file the viewer can load.
 * The string is NUL-terminated, *len (if len is not NULL) gets its length without the NUL. It is owned by the
 * decoder and stays valid as long as the picture does (see undo264_get_frame()). */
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
    bool has_dump;                        // the frame was decoded with the dump switch on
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
 * The samples (and the dump) of all the pictures of a frame stay valid until the first picture of the next frame is
 * returned, or until undo264_reset() / undo264_free(), so all the views of a frame can be used together. Decoding
 * NAL units in between does not invalidate them. */
UNDO264_API int undo264_get_frame(Undo264Decoder *dec, Undo264Picture *out);


#ifdef __cplusplus
}
#endif

#endif // UNDO264_H
