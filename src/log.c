//
// see log.h
//

#include "log.h"

#include <stdarg.h>


void log_message(const Undo264Context *ctx, int level, const char *fmt, ...) {
    char message[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(message, sizeof(message), fmt, ap);
    va_end(ap);

    if (ctx->settings.log_callback) {
        ctx->settings.log_callback(ctx->settings.log_opaque, level, message);
    } else {
        /* the address tells the decoders of a program apart */
        fprintf(stderr, "[undo264 @ %p] %s\n", (const void *)ctx, message);
    }
}

void log_line_add(LogLine *line, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line->text + line->len, sizeof(line->text) - line->len, fmt, ap);
    va_end(ap);

    if (n > 0) line->len += n;
    if (line->len > sizeof(line->text) - 1) line->len = sizeof(line->text) - 1; // truncated
}
