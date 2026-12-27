#include "app.h"

#include <stdio.h>
#include <string.h>


#define WINDOW_TITLE "undo264 viewer"


bool app_init(App *app, SDL_Window *window) {
    *app = (App) { .window = window, .status.speed = 1 };

    char error[1024];
    app->video = video_output_create(error, sizeof(error));
    if (!app->video) return SDL_SetError("%s", error);

    app->open_event = SDL_RegisterEvents(1);
    return app->open_event != 0;
}

static void forget_picture(App *app) {
    app->has_picture = false;
    video_output_clear(app->video);
}

void app_close_file(App *app) {
    player_close(&app->player);
    SDL_free(app->path);
    app->path = NULL;
    app->file_name = NULL;
    app->scrubbing = false;
    app->status = (PlayerStatus) { .speed = 1 };
    forget_picture(app);
    SDL_SetWindowTitle(app->window, WINDOW_TITLE);
}

void app_shutdown(App *app) {
    app_close_file(app);
    video_output_destroy(&app->video);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Commands
 * --------------------------------------------------------------------------------------------------------------- */

static const char *name_of(const char *path) {
    const char *name = path;
    for (const char *c = path; *c; c++) {
        if (*c == '/' || *c == '\\') name = c + 1;
    }
    return name;
}

void app_open(App *app, const char *path) {
    char error[256];
    Player *player = player_open(path, NULL, error, sizeof(error));
    if (!player) {
        snprintf(app->message, sizeof(app->message), "%s\n%s", name_of(path), error);
        return;
    }
    char *copy = SDL_strdup(path);  // path can be the one of the file that gets closed
    app_close_file(app);
    app_dismiss_message(app);
    app->player    = player;
    app->path      = copy;
    app->file_name = copy ? name_of(copy) : "";
    player_get_status(player, &app->status);

    char title[512];
    snprintf(title, sizeof(title), "%s - " WINDOW_TITLE, app->file_name);
    SDL_SetWindowTitle(app->window, title);
}

static void on_file_chosen(void *opaque, const char *const *files, int filter) {
    (void)filter;
    const App *app = opaque;
    SDL_Event event;
    event.user = (SDL_UserEvent) { .type = app->open_event };  // not { .type }: it is a union, the rest would not be set
    if (!files)            event.user.data2 = SDL_strdup(SDL_GetError());
    else if (files[0])     event.user.data1 = SDL_strdup(files[0]);
    else                   return;  // cancelled
    SDL_PushEvent(&event);
}

void app_open_dialog(App *app) {
    static const SDL_DialogFileFilter filters[] = {
        { "H.264 streams", "264;h264;avc;jsv;jvt;26l;mvc;bit;bits" },
        { "All files", "*" },
    };
    SDL_ShowOpenFileDialog(on_file_chosen, app, app->window, filters, SDL_arraysize(filters), app->path, false);
}

void app_dismiss_message(App *app) {
    app->message[0] = '\0';
}

void app_toggle_play(App *app) {
    if (app->player) player_set_playing(app->player, !app->status.playing);
}

void app_step(App *app, int delta, bool repeated) {
    if (!app->player) return;
    /* a held key goes at the speed of the decoder */
    if (repeated && app->shown_number != app->status.position) return;
    player_step(app->player, delta);
}

void app_seek(App *app, int number) {
    if (app->player) player_seek(app->player, number, PLAYER_SEEK_EXACT);
    app->scrubbing = false;
}

void app_scrub(App *app, int number) {
    if (!app->player) return;
    player_seek(app->player, number, PLAYER_SEEK_FAST);
    app->scrubbing = true;
}

void app_set_speed(App *app, double speed) {
    if (app->player) player_set_speed(app->player, speed);
}

void app_set_fps(App *app, double fps) {
    if (app->player) player_set_fps(app->player, fps);
}

void app_toggle_fullscreen(App *app) {
    SDL_SetWindowFullscreen(app->window, !app->fullscreen);
}

void app_quit(App *app) {
    app->quit = true;
}


/* ---------------------------------------------------------------------------------------------------------------
 * Main loop
 * --------------------------------------------------------------------------------------------------------------- */

void app_handle_event(App *app, const SDL_Event *event) {
    if (event->type == app->open_event) {
        if (event->user.data1) app_open(app, event->user.data1);
        if (event->user.data2) {
            snprintf(app->message, sizeof(app->message), "The file dialog failed\n%s", (const char *)event->user.data2);
        }
        SDL_free(event->user.data1);
        SDL_free(event->user.data2);
        return;
    }
    switch (event->type) {
        case SDL_EVENT_QUIT:                    app->quit = true;                 break;
        case SDL_EVENT_DROP_FILE:               app_open(app, event->drop.data);  break;
        case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: app->fullscreen = true;           break;
        case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: app->fullscreen = false;          break;
        default: break;
    }
}

void app_update(App *app, double elapsed) {
    if (!app->player) return;

    player_update(app->player, app->scrubbing ? 0 : elapsed);
    player_get_status(app->player, &app->status);

    /* until the current frame is decoded, the last one stays */
    if (app->has_picture && app->shown_number == app->status.position) return;
    const Frame *frame = player_acquire_frame(app->player);
    if (!frame) return;
    video_output_set_picture(app->video, &frame->views[0], &frame->info.vui);
    app->has_picture  = true;
    app->shown_number = frame->number;
    app->shown_info   = frame->info;
    player_release_frame(app->player, frame);
}

bool app_is_busy(const App *app) {
    return app->player && !app->status.failed && (app->status.playing || !app->status.ready);
}

void app_draw_video(App *app, VideoRect area, int framebuffer_height) {
    video_output_draw(app->video, video_output_fit(app->video, area), framebuffer_height);
}
