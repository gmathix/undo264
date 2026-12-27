#ifndef VIEWER_VIDEO_OUTPUT_H
#define VIEWER_VIDEO_OUTPUT_H

/* Draws the frames with OpenGL 3.3, in the current context. It knows nothing about the player nor about the GUI.
 *
 * A frame is a pair of pictures: the base view and another one. When the latter is missing, the base view replaces it. */

#include <stdbool.h>
#include <stddef.h>

#include "undo264.h"

typedef struct VideoOutput VideoOutput;

/* in pixels of the framebuffer, y going down from its top */
typedef struct VideoRect {
    int x, y, width, height;
} VideoRect ;

typedef enum VideoMode {
    VIDEO_BASE_VIEW,
    VIDEO_ROW_INTERLEAVED,   // for the 3D screens with polarised rows: one row of the framebuffer out of two for each eye.
                             // Every row of the framebuffer has to be a row of the screen
    VIDEO_BLEND,             // the average of both views
    VIDEO_NUM_MODES,
} VideoMode ;

typedef struct VideoOptions {
    VideoMode mode;

    /* the base view is for the left eye, or for the right one with swap_eyes. The left eye has the first row of the
     * framebuffer, wherever the picture is */
    bool swap_eyes;

    /* moves the views apart, by this number of samples of the picture: the other view to the right and the base view to the
     * left, half of it each. What is at the same place in both is seen at the distance of the screen. It is for the streams of
     * parallel cameras, which have everything in front of it. The edge that a view leaves is black */
    int shift;
} VideoOptions ;

/* NULL if it failed, and error tells why */
VideoOutput *video_output_create(char *error, size_t error_size);
void video_output_destroy(VideoOutput **vo);

/* the pictures to draw from now on. other is NULL if it is missing or not needed. The samples are copied */
void video_output_set_pictures(VideoOutput *vo, const Undo264Picture *base, const Undo264Picture *other, const Undo264VUI *vui);
void video_output_clear(VideoOutput *vo);   // no picture

/* the biggest rectangle with the shape of the picture (its sample aspect ratio included) that fits in area */
VideoRect video_output_fit(const VideoOutput *vo, VideoRect area);

/* draws the whole picture in rect */
void video_output_draw(VideoOutput *vo, VideoRect rect, int framebuffer_height, const VideoOptions *options);

#endif // VIEWER_VIDEO_OUTPUT_H
