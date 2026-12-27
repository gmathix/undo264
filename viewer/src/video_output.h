#ifndef VIEWER_VIDEO_OUTPUT_H
#define VIEWER_VIDEO_OUTPUT_H

/* Draws the frames with OpenGL 3.3, in the current context. It knows nothing about the player nor about the GUI.
 * Only the base view for now. */

#include <stdbool.h>
#include <stddef.h>

#include "undo264.h"

typedef struct VideoOutput VideoOutput;

/* in pixels of the framebuffer, y going down from its top */
typedef struct VideoRect {
    int x, y, width, height;
} VideoRect ;

/* NULL if it failed, and error tells why */
VideoOutput *video_output_create(char *error, size_t error_size);
void video_output_destroy(VideoOutput **vo);

/* the picture to draw from now on. Its samples are copied */
void video_output_set_picture(VideoOutput *vo, const Undo264Picture *pic, const Undo264VUI *vui);
void video_output_clear(VideoOutput *vo);   // no picture

/* the biggest rectangle with the shape of the picture (its sample aspect ratio included) that fits in area */
VideoRect video_output_fit(const VideoOutput *vo, VideoRect area);

/* draws the whole picture in rect */
void video_output_draw(VideoOutput *vo, VideoRect rect, int framebuffer_height);

#endif // VIEWER_VIDEO_OUTPUT_H
