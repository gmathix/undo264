#include "widgets.h"

#include "imgui_c.h"


static ImU32 packed(Colour colour) {
    return 0xff000000u | (colour & 0xff) << 16 | (colour & 0xff00) | (colour >> 16 & 0xff);
}

static ImVec2_c vec2(float x, float y) {
    return (ImVec2_c) { x, y };
}


/* in the square of a given size whose top left corner is x, y */
static void draw_icon(ImDrawList *list, Icon icon, float x, float y, float size, ImU32 colour) {
    const float bar = size * 0.28f, right = x + size, bottom = y + size, middle = y + size / 2;
    switch (icon) {
        case ICON_PLAY:
            ImDrawList_AddTriangleFilled(list, vec2(x + size * 0.1f, y), vec2(right, middle), vec2(x + size * 0.1f, bottom), colour);
            break;
        case ICON_PAUSE:
            ImDrawList_AddRectFilled(list, vec2(x + size * 0.1f, y), vec2(x + size * 0.1f + bar, bottom), colour, 0, 0);
            ImDrawList_AddRectFilled(list, vec2(right - size * 0.1f - bar, y), vec2(right - size * 0.1f, bottom), colour, 0, 0);
            break;
        case ICON_STEP_BACK:
            ImDrawList_AddRectFilled(list, vec2(x, y), vec2(x + bar * 0.7f, bottom), colour, 0, 0);
            ImDrawList_AddTriangleFilled(list, vec2(right, y), vec2(x + bar, middle), vec2(right, bottom), colour);
            break;
        case ICON_STEP_FORWARD:
            ImDrawList_AddRectFilled(list, vec2(right - bar * 0.7f, y), vec2(right, bottom), colour, 0, 0);
            ImDrawList_AddTriangleFilled(list, vec2(x, y), vec2(right - bar, middle), vec2(x, bottom), colour);
            break;
    }
}

bool widget_icon_button(const char *id, Icon icon, const char *tooltip, bool repeat, bool *held) {
    const ImVec2_c pos  = igGetCursorScreenPos();
    const float    icon_size = style_scaled(style.icon_size);
    const float    height = igGetFrameHeight();
    const float    width  = icon_size + 2 * igGetStyle()->FramePadding.x;

    igPushID_Str(id);
    igPushItemFlag(ImGuiItemFlags_ButtonRepeat, repeat);
    const bool clicked = igButton("##button", vec2(width, height));
    if (held) *held = !igIsMouseClicked_Bool(ImGuiMouseButton_Left, false);
    igPopItemFlag();
    igPopID();
    igSetItemTooltip("%s", tooltip);

    draw_icon(igGetWindowDrawList(), icon, pos.x + (width - icon_size) / 2, pos.y + (height - icon_size) / 2, icon_size,
              igGetColorU32_Col(ImGuiCol_Text, 1));
    return clicked;
}


TimelineEvent widget_timeline(const char *id, float width, int *value, int last, int decoded_from, int decoded_to) {
    const ImVec2_c pos    = igGetCursorScreenPos();
    const float    height = igGetFrameHeight();
    const float    radius = style_scaled(style.timeline_grab_radius);
    const float    track  = width - 2 * radius;
    if (track <= 0) return TIMELINE_NONE;
    const float    scale  = last > 0 ? track / (float)last : 0;

    igInvisibleButton(id, vec2(width, height), 0);
    TimelineEvent event = TIMELINE_NONE;
    if (igIsItemActive() && scale > 0) {
        const float v = (igGetMousePos().x - pos.x - radius) / scale + 0.5f;
        *value = v < 0 ? 0 : v > (float)last ? last : (int)v;
        event  = TIMELINE_DRAGGED;
    } else if (igIsItemDeactivated()) {
        event  = TIMELINE_RELEASED;
    }

    ImDrawList *list = igGetWindowDrawList();
    const float half   = style_scaled(style.timeline_height) / 2;
    const float left   = pos.x + radius;
    const float middle = pos.y + height / 2;
    const float grab   = left + (float)*value * scale;
    ImDrawList_AddRectFilled(list, vec2(left, middle - half), vec2(left + track, middle + half), packed(style.timeline), half, 0);
    ImDrawList_AddRectFilled(list, vec2(left + (float)decoded_from * scale, middle - half),
                             vec2(left + (float)decoded_to * scale, middle + half), packed(style.timeline_decoded), half, 0);
    ImDrawList_AddRectFilled(list, vec2(left, middle - half), vec2(grab, middle + half), packed(style.accent), half, 0);
    ImDrawList_AddCircleFilled(list, vec2(grab, middle), radius, packed(style.accent), 0);
    return event;
}


void widget_text(const char *text, Colour colour) {
    igAlignTextToFramePadding();
    igPushStyleColor_U32(ImGuiCol_Text, packed(colour));
    igTextUnformatted(text, NULL);
    igPopStyleColor(1);
}

void widget_message(float x, float y, float width, float height, const char *title, Colour title_colour, const char *text) {
    const float padding = style_scaled(style.message_padding);
    igSetNextWindowPos(vec2(x + width / 2, y + height / 2), ImGuiCond_Always, vec2(0.5f, 0.5f));
    igPushStyleVar_Vec2(ImGuiStyleVar_WindowPadding, vec2(padding, padding));
    igPushStyleVar_Float(ImGuiStyleVar_WindowRounding, style_scaled(style.rounding));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove
                                 | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize
                                 | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoDocking;
    if (igBegin("##message", NULL, flags)) {
        igPushStyleColor_U32(ImGuiCol_Text, packed(title_colour));
        igTextUnformatted(title, NULL);
        igPopStyleColor(1);
        igPushStyleColor_U32(ImGuiCol_Text, packed(style.text_dim));
        igTextUnformatted(text, NULL);
        igPopStyleColor(1);
    }
    igEnd();
    igPopStyleVar(2);
}
