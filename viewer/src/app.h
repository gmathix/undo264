#ifndef VIEWER_APP_H
#define VIEWER_APP_H

/* What the viewer can do, whatever its GUI looks like: the GUI reads App, and calls the functions below.
 * It is also what links the player to the video output. */

#include <stdbool.h>

#include <SDL3/SDL.h>

#include "inspector.h"
#include "player.h"
#include "video_output.h"
#include "viewport.h"

/* what is drawn over the picture while it is inspected */
typedef struct OverlayOptions {
    bool  grid;              // the macroblocks
    bool  slices;            // the edges between them
    bool  vectors;           // the motion vectors of the whole picture, or of the selected macroblocks,
    bool  lists[2];          // that use these lists
    float log_length;        // 0: the vectors have their true length, 1: a logarithmic one
} OverlayOptions ;

/* instead of a view_id */
enum {
    APP_BASE_VIEW  = -1,
    APP_OTHER_VIEW = -2,     // the one that goes with the base view, when its view_id is not known yet
};

typedef struct App {
    /* to read only */
    SDL_Window  *window;
    char        *path;          // of the file, NULL if there is none
    const char  *file_name;     // the end of path
    PlayerStatus status;        // its speed is 1 and the rest is 0 if there is no file
    const Frame *frame;         // that is on the screen, NULL if there is none
    bool         scrubbing;     // the position is being dragged
    char         message[512];  // why the last file could not be opened, "" if it could
    bool         fullscreen;

    /* MVC. These choices stay when another file is opened, and do nothing if it is not MVC */
    VideoMode    output;        // what was asked for
    bool         swap_eyes;
    int          shift;         // between the views, in samples (see VideoOptions). Goes back to 0 with each file
    int          other_view_id; // the view that goes with the base one, -1 if it is not known yet
    VideoMode    shown_output;  // what is on the screen: the base view if output is not possible,
    const char  *output_issue;  // and why. NULL if it is, or if the inspector is what needs the base view

    /* Inspector. The choices stay when another file is opened */
    bool         inspector_open;     // what was asked for
    bool         inspecting;         // and it is possible: there is a picture, and it is not in fullscreen
    int          inspected_view_id;  // or APP_BASE_VIEW. Then the output is this view alone
    int          num_view_ids;       // the views that are known, the base one first
    uint16_t     view_ids[UNDO264_MAX_VIEWS];
    int          return_to;          // frame that app_jump_to_reference() left, -1 if there is none

    int          peek;               // list whose reference is asked for in place of the picture, -1 if none is,
    bool         peeking;            // and it is on the screen. The partition is predicted from this block:
    Shape        peeked_block;

    Undo264PictureRef  reference;        // picture whose details are asked for, decode_idx is -1 if none is
    int                reference_number; // its frame, -1 if it is not known (yet)
    const Undo264Picture     *reference_picture;  // NULL if it is not decoded (yet)
    const Undo264PictureInfo *reference_info;

    bool         quit;

    /* that the GUI can change by itself */
    Viewport       viewport;
    Inspector      inspector;
    OverlayOptions overlays;

    /* private */
    Player      *player;
    VideoOutput *video;
    Uint32       open_event;    // the file dialog can answer in another thread
    unsigned     drawn_serial;  // what the video output has: frame, and position of the views in it, -1 for none
    int          drawn_view, drawn_other_view;
    const Frame *reference_frame;
} App ;

bool app_init(App *app, SDL_Window *window);  // the OpenGL context must be current. False (and SDL_GetError()) if it failed
void app_shutdown(App *app);

/* commands */
void app_open(App *app, const char *path);    // on failure, the current file stays open and message is set
void app_open_dialog(App *app);
void app_close_file(App *app);
void app_dismiss_message(App *app);
void app_toggle_play(App *app);
void app_step(App *app, int delta, bool repeated);  // repeated: by a key that is held down
void app_seek(App *app, int number);
void app_scrub(App *app, int number);         // the position is being dragged. app_seek() ends it
void app_set_speed(App *app, double speed);
void app_set_fps(App *app, double fps);       // 0: the one of the stream
void app_toggle_fullscreen(App *app);
void app_set_output(App *app, VideoMode output);
void app_next_output(App *app);
void app_toggle_swap_eyes(App *app);
void app_set_shift(App *app, int shift);
void app_step_shift(App *app, int direction);  // by a small part of the width of the picture
int  app_max_shift(const App *app);
void app_toggle_inspector(App *app);
void app_inspect_view(App *app, int view_id);  // or APP_BASE_VIEW, APP_OTHER_VIEW
void app_peek(App *app, int list);             // as long as it is called with 0 or 1, and not -1. Pauses
void app_open_reference(App *app, Undo264PictureRef reference);
void app_close_reference(App *app);
void app_jump_to_reference(App *app);          // to its frame. Pauses
void app_return(App *app);
void app_quit(App *app);

/* for the main loop */
void app_handle_event(App *app, const SDL_Event *event);
void app_update(App *app, double elapsed);    // elapsed: seconds since the last call
bool app_is_busy(const App *app);             // the picture can change without any event
void app_draw_video(App *app, VideoRect area, int framebuffer_height);

#endif // VIEWER_APP_H
