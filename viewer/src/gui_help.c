#include "gui_help.h"

#include <SDL3/SDL.h>

#include "imgui_c.h"
#include "style.h"
#include "widgets.h"


/* a new shortcut only needs a row here. A row without keys starts a section */
static const struct { const char *keys, *action; } CONTROLS[] = {
    { NULL,                     "Playback" },
    { "Space",                  "Play or pause. From the last frame, plays from the start" },
    { "Left / Right",           "Previous / next frame, in display order. Can be held down" },
    { "Home / End",             "First / last frame" },
    { "Timeline",               "Drag to go to any frame" },
    { NULL,                     "Picture" },
    { "Ctrl + wheel",           "Zoom, around the mouse cursor" },
    { "Middle drag",            "Move the picture, when it is zoomed in" },
    { "Wheel, Up / Down",       "Scroll it. With Shift, the wheel scrolls sideways" },
    { "F",                      "Fit the picture to the window" },
    { "1",                      "One pixel of the picture per pixel of the screen" },
    { "F11",                    "Fullscreen, without the inspector" },
    { NULL,                     "Inspector" },
    { "I",                      "Open or close the inspector" },
    { "G",                      "Macroblock grid" },
    { "S",                      "Slice boundaries" },
    { "M",                      "Motion vectors of the whole frame. The selection always shows its own" },
    { "Click",                  "Select a macroblock. On the selected one: select the partition under the cursor" },
    { "Drag",                   "Select a rectangle of macroblocks" },
    { "Escape",                 "Clear the selection" },
    { "Shift + Left",           "Hold to see the L0 reference of the selected partition, with a box on the block its vector points to" },
    { "Shift + Right",          "The same with the L1 reference" },
    { NULL,                     "Reference pictures" },
    { "Click",                  "Highlight the blocks that are predicted from this picture, in every frame. Click again to stop" },
    { "Double click",           "Open its header, with a button to go to its frame" },
    { "Return",                 "Button of the bottom bar: back to the frame you left" },
    { NULL,                     "MVC streams" },
    { "V",                      "Next output: base view, row-interleaved, blend" },
    { "X",                      "Swap the eyes" },
    { "Ctrl + Left / Right",    "Shift between the views" },
    { NULL,                     "Windows and files" },
    { "Ctrl + 1 / 2",           "Show or hide the stream info / the macroblock" },
    { "Ctrl + O / W / Q",       "Open a file, close it, quit" },
    { "F1",                     "This list" },
};

void gui_controls_window(bool *open) {
    if (widget_begin_dialog("Controls", open, false)) {
        bool in_table = false;
        for (size_t i = 0; i < SDL_arraysize(CONTROLS); i++) {
            if (!CONTROLS[i].keys) {
                if (in_table) igEndTable();
                widget_section(CONTROLS[i].action);
                in_table = igBeginTable(CONTROLS[i].action, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings, (ImVec2_c) { 0, 0 }, 0);
                if (!in_table) continue;
                igTableSetupColumn("Keys", ImGuiTableColumnFlags_WidthStretch, 1, 0);
                igTableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 2, 0);
            } else if (in_table) {
                igTableNextRow(0, 0);
                igTableNextColumn();
                igTextUnformatted(CONTROLS[i].keys, NULL);
                igTableNextColumn();
                igTextWrapped("%s", CONTROLS[i].action);
            }
        }
        if (in_table) igEndTable();
    }
    igEnd();
}

void gui_about_window(bool *open) {
    if (widget_begin_dialog("About undo264 viewer", open, true)) {
        widget_text("undo264 viewer", style.text);
        igTextDisabled("Plays and inspects H.264 streams, decoded by undo264.");
        igTextDisabled("SDL %d.%d.%d, Dear ImGui %s", SDL_VERSIONNUM_MAJOR(SDL_GetVersion()), SDL_VERSIONNUM_MINOR(SDL_GetVersion()),
                       SDL_VERSIONNUM_MICRO(SDL_GetVersion()), igGetVersion());
    }
    igEnd();
}
