/*
 * Runtime logging, in the spirit of FFmpeg's av_log(): the messages of a decoder go to the callback of its settings,
 * or to stderr if there is none, and the verbosity of its settings decides which ones. Nothing is global.
 *
 *   LOG_WARN    level 1, "warning: " prefix: the stream does something it should not, decoding goes on
 *   LOG_INFO    level 1: one line per parameter set, slice and picture
 *   LOG_DEBUG   level 2: what a parameter set, a slice header, the reference lists, the DPBs or the output queue hold
 *
 * A message is one line, without a newline at the end. The arguments are only evaluated if the message is logged.
 * There is nothing below the slice level on purpose: macroblocks are what the info dump (dump_info.c) is for, and
 * a verbosity test has no place in the macroblock loop.
 */

#ifndef UNDO264_LOG_H
#define UNDO264_LOG_H

#include "undo264_internal.h"


#define LOG_ENABLED(ctx, level) UNLIKELY((ctx)->settings.verbosity >= (level))

#define LOG(ctx, level, ...) \
    do { if (LOG_ENABLED((ctx), (level))) log_message((ctx), (level), __VA_ARGS__); } while (0)

#define LOG_WARN(ctx, ...)  LOG((ctx), UNDO264_LOG_INFO, "warning: " __VA_ARGS__)
#define LOG_INFO(ctx, ...)  LOG((ctx), UNDO264_LOG_INFO, __VA_ARGS__)
#define LOG_DEBUG(ctx, ...) LOG((ctx), UNDO264_LOG_DEBUG, __VA_ARGS__)


/* use the macros above */
void log_message(const Undo264Context *ctx, int level, const char *fmt, ...) __attribute__((format(printf, 3, 4)));


/* a line made of a variable number of parts (a reference list ...). What does not fit is dropped */
typedef struct LogLine {
    char   text[1024];
    size_t len;
} LogLine ;

void log_line_add(LogLine *line, const char *fmt, ...) __attribute__((format(printf, 2, 3)));


#endif // UNDO264_LOG_H
