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
    Undo264FrameInfo shown_info;
    bool         scrubbing;     // the position is being dragged
    char         message[512];  // why the last file could not be opened, "" if it could
    bool         fullscreen;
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
void app_quit(App *app);

/* for the main loop */
void app_handle_event(App *app, const SDL_Event *event);
void app_update(App *app, double elapsed);    // elapsed: seconds since the last call
bool app_is_busy(const App *app);             // the picture can change without any event
void app_draw_video(App *app, VideoRect area, int framebuffer_height);

#endif // VIEWER_APP_H
