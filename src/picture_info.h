//
// Picture info: what undo264_get_picture_info() returns, recorded while the picture is decoded.
//
// Everything is copied or resolved at that time, because none of it lasts as long as the picture does: the macroblock
// metadata is overwritten by the next picture, the parameter sets can be sent again, and the pictures in the reference
// lists can go back to the pool. The motion vectors are the exception, they already belong to the picture.
//

#ifndef UNDO264_PICTURE_INFO_H
#define UNDO264_PICTURE_INFO_H

#include "global.h"
#include "undo264_internal.h"


struct Macroblock;
struct Picture;
struct SliceHeader;
struct SPS;

typedef struct PictureInfo {
    Undo264PictureInfo pub;   // what the caller gets, its pointers are to the arrays below

    /* these grow with the picture that needs the most of them */
    Undo264SPSInfo   *sps;
    Undo264PPSInfo   *pps;
    Undo264SliceInfo *slices;
    int cap_sps, cap_pps, cap_slices;

    /* one entry per macroblock */
    int32_t  *slice_idx;
    int8_t   *mb_type;
    int8_t  (*sub_mb_type)[4];
    uint8_t  *qp;
    uint8_t  *cbp;
    uint8_t  *transform_8x8;
    int8_t  (*intra_modes)[16];
    int8_t   *intra_chroma_mode;
    uint8_t (*pred_lists)[4];
    int8_t  (*ref_idx)[2][4];
} PictureInfo ;


/* for the pictures of the size of pic, which it is going to belong to. Fails if out of memory, like calloc_check() */
PictureInfo *picture_info_alloc(const struct Picture *pic, Undo264Context *ctx);
void         picture_info_free(PictureInfo *info);

/* pic, which has an info, starts being decoded: forgets the previous picture */
void picture_info_begin(struct Picture *pic);

/* once the slice header is parsed and the reference lists are built */
void picture_info_add_slice(const struct SliceHeader *sh, Undo264Context *ctx);

/* once the macroblock is decoded */
void picture_info_add_macroblock(const struct Macroblock *mb, Undo264Context *ctx);

/* the VUI of a SPS with the values that are not sent, or that mean "unspecified", replaced by their default */
void vui_to_public(const struct SPS *sps, Undo264VUI *out);


#endif //UNDO264_PICTURE_INFO_H
