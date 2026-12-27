#ifndef VIEWER_APP_H
#define VIEWER_APP_H

/* What the viewer can do, whatever its GUI looks like: the GUI reads App, and calls the functions below.
 * It is also what links the player to the video output. */

#include <stdbool.h>

#include <SDL3/SDL.h>

#include "player.h"
#include "video_output.h"

typedef struct App {
    /* to read only */
    SDL_Window  *window;
    char        *path;          // of the file, NULL if there is none
    const char  *file_name;     // the end of path
    PlayerStatus status;        // its speed is 1 and the rest is 0 if there is no file
    bool         has_picture;   // a picture is on the screen, and this is its frame:
    int          shown_number;
    unsigned     shown_serial;
    Undo264FrameInfo shown_info;
    bool         scrubbing;     // the position is being dragged
    char         message[512];  // why the last file could not be opened, "" if it could
    bool         fullscreen;

    /* MVC. These choices stay when another file is opened, and do nothing if it is not MVC */
    VideoMode    output;        // what was asked for
    bool         swap_eyes;
    int          shift;         // between the views, in samples (see VideoOptions). Goes back to 0 with each file
    int          other_view_id; // the view that goes with the base one, -1 if it is not known yet
    VideoMode    shown_output;  // what is on the screen: the base view if output is not possible,
    const char  *output_issue;  // and why. NULL if it is

    bool         quit;

    /* private */
    Player      *player;
    VideoOutput *video;
    Uint32       open_event;    // the file dialog can answer in another thread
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
void app_quit(App *app);

/* for the main loop */
void app_handle_event(App *app, const SDL_Event *event);
void app_update(App *app, double elapsed);    // elapsed: seconds since the last call
bool app_is_busy(const App *app);             // the picture can change without any event
void app_draw_video(App *app, VideoRect area, int framebuffer_height);

#endif // VIEWER_APP_H
