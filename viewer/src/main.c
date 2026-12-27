/* undo264 viewer: window and main loop */

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "app.h"
#include "gui.h"


/* When nothing moves, the window is only drawn again after an event, a few times as ImGui can need more than one frame
 * to react to it, and from time to time for what the decoding thread changes */
#define FRAMES_AFTER_EVENT 4
#define IDLE_PERIOD_MS 200

/* between two frames, if the driver does not wait for the screen */
#define NO_VSYNC_DELAY_MS 5


static void handle_event(App *app, const SDL_Event *event) {
    gui_handle_event(event);
    app_handle_event(app, event);
}

/* The time between two frames that are shown is a whole number of refreshes of the screen, but it is measured with some
 * noise, which would make frames stay for one refresh too many or too few */
static double snap_to_refresh(SDL_Window *window, double elapsed) {
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
    if (!mode || mode->refresh_rate <= 0) return elapsed;
    const double refresh   = 1.0 / mode->refresh_rate;
    const double refreshes = SDL_round(elapsed / refresh);
    return refreshes >= 1 && SDL_fabs(elapsed - refreshes * refresh) < 0.2 * refresh ? refreshes * refresh : elapsed;
}

static void run(App *app) {
    int    vsync = 0;
    Uint64 last  = SDL_GetTicksNS();
    int    draws = FRAMES_AFTER_EVENT;
    SDL_GL_GetSwapInterval(&vsync);

    while (!app->quit) {
        SDL_Event event;
        if (draws == 0 && !app_is_busy(app) && SDL_WaitEventTimeout(&event, IDLE_PERIOD_MS)) {
            handle_event(app, &event);
            draws = FRAMES_AFTER_EVENT;
        }
        while (SDL_PollEvent(&event)) {
            handle_event(app, &event);
            draws = FRAMES_AFTER_EVENT;
        }
        if (draws > 0) draws--;

        const Uint64 now = SDL_GetTicksNS();
        const double elapsed = (double)(now - last) / 1e9;
        last = now;
        app_update(app, vsync ? snap_to_refresh(app->window, elapsed) : elapsed);

        int width, height;
        SDL_GetWindowSizeInPixels(app->window, &width, &height);
        const VideoRect area = gui_update(app);
        gui_clear();
        app_draw_video(app, area, height);
        gui_draw(app, height);
        SDL_GL_SwapWindow(app->window);
        if (!vsync) SDL_Delay(NO_VSYNC_DELAY_MS);
    }
}


static int fail(const char *what) {
    fprintf(stderr, "undo264_viewer: %s: %s\n", what, SDL_GetError());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, what, SDL_GetError(), NULL);
    return 1;
}

int main(int argc, char *argv[]) {
    if (argc > 2 || (argc == 2 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")))) {
        printf("Usage: undo264_viewer [file.264]\n");
        return argc > 2;
    }

    SDL_SetAppMetadata("undo264 viewer", NULL, "undo264_viewer");
    if (!SDL_Init(SDL_INIT_VIDEO)) return fail("could not start SDL");

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);  // needed by macOS
    SDL_Window *window = SDL_CreateWindow("undo264 viewer", 1280, 800,
                                          SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) return fail("could not open a window");
    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (!context) return fail("could not start OpenGL 3.3");
    SDL_GL_SetSwapInterval(1);

    App app;
    if (!app_init(&app, window))    return fail("could not start the video output");
    if (!gui_init(window, context)) return fail("could not start the GUI");

    if (argc == 2) app_open(&app, argv[1]);
    run(&app);

    gui_shutdown();
    app_shutdown(&app);
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
