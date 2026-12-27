//
// Created by gmathix on 10/15/26.
//

/* JSON form of the picture info of undo264.h. It is written from the public structs only, once the picture is returned to
 * the caller: what is recorded while decoding is in picture_info.c */

#ifndef UNDO264_DUMP_INFO_H
#define UNDO264_DUMP_INFO_H

#include "../../include/undo264.h"
#include "strbuf.h"


/* A record is one line of JSON, '\n' included. These functions append to a string and can't fail: like every StrBuf
 * function they do nothing once an allocation failed, which sb_ok() / sb_cstr() tell in the end */

/* the "info" record */
void write_info_header_json(StrBuf *sb, const Undo264Settings *settings);

/* the whole dump of a picture: the records of its parameter sets, then its "frame" record */
void write_picture_json(StrBuf *sb, const Undo264Picture *pic, const Undo264PictureInfo *info);

#endif //UNDO264_DUMP_INFO_H
