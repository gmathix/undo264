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


bool widget_toggle(const char *label, const char *tooltip, bool on) {
    if (on) {
        igPushStyleColor_U32(ImGuiCol_Button, packed(style.accent));
        igPushStyleColor_U32(ImGuiCol_ButtonHovered, packed(style.accent));
        igPushStyleColor_U32(ImGuiCol_Text, packed(style.accent_text));
    }
    const bool clicked = igButton(label, vec2(0, 0));
    if (on) igPopStyleColor(3);
    igSetItemTooltip("%s", tooltip);
    return clicked;
}

void widget_section(const char *title) {
    if (igGetCursorPosY() > igGetCursorStartPos().y) igDummy(vec2(0, style_scaled(style.section_spacing)));
    igPushStyleColor_U32(ImGuiCol_Text, packed(style.text_dim));
    igSeparatorText(title);
    igPopStyleColor(1);
}

void widget_badge(const char *text, Colour background, Colour text_colour) {
    const ImVec2_c pos       = igGetCursorScreenPos();
    const ImVec2_c text_size = igCalcTextSize(text, NULL, false, -1);
    const float    padding   = style_scaled(style.badge_padding);
    const float    height    = igGetFrameHeight();
    igDummy(vec2(text_size.x + 2 * padding, height));

    ImDrawList *list = igGetWindowDrawList();
    ImDrawList_AddRectFilled(list, pos, vec2(pos.x + text_size.x + 2 * padding, pos.y + height), packed(background), height / 2, 0);
    ImDrawList_AddText_Vec2(list, vec2(pos.x + padding, pos.y + (height - text_size.y) / 2), packed(text_colour), text, NULL);
}

void widget_legend(const char *label, Colour colour) {
    const ImVec2_c pos  = igGetCursorScreenPos();
    const float    size = igGetTextLineHeight();
    igDummy(vec2(size * 0.7f, size));
    ImDrawList_AddRectFilled(igGetWindowDrawList(), vec2(pos.x, pos.y + size * 0.15f), vec2(pos.x + size * 0.7f, pos.y + size * 0.85f),
                             packed(colour), 0, 0);
    igSameLine(0, size * 0.3f);
    igPushStyleColor_U32(ImGuiCol_Text, packed(style.text_dim));
    igTextUnformatted(label, NULL);
    igPopStyleColor(1);
}

CellEvent widget_cell(const char *id, const char *text, Colour background, Colour text_colour) {
    const ImVec2_c pos    = igGetCursorScreenPos();
    const float    width  = igGetContentRegionAvail().x;
    const float    height = igGetTextLineHeightWithSpacing();
    CellEvent event = CELL_NONE;
    bool hovered = false;
    if (width <= 0) return event;
    if (text[0]) {
        igInvisibleButton(id, vec2(width, height), 0);
        hovered = igIsItemHovered(0);
        if (igIsItemClicked(ImGuiMouseButton_Left)) {
            event = igIsMouseDoubleClicked_Nil(ImGuiMouseButton_Left) ? CELL_DOUBLE_CLICKED : CELL_CLICKED;
        }
    } else {
        igDummy(vec2(width, height));
    }

    ImDrawList *list = igGetWindowDrawList();
    const ImVec2_c end  = vec2(pos.x + width, pos.y + height);
    const ImVec2_c size = igCalcTextSize(text, NULL, false, -1);
    ImDrawList_AddRectFilled(list, pos, end, packed(background), style_scaled(style.rounding) / 2, 0);
    if (hovered) ImDrawList_AddRect(list, pos, end, packed(style.accent), style_scaled(style.rounding) / 2, style_scaled(style.border_width), 0);
    ImDrawList_PushClipRect(list, pos, end, true);
    ImDrawList_AddText_Vec2(list, vec2(pos.x + (width - size.x) / 2, pos.y + (height - size.y) / 2), packed(text_colour), text, NULL);
    ImDrawList_PopClipRect(list);
    return event;
}

bool widget_block_map(const char *id, float size, const MapBlock *blocks, int count, int *selected) {
    const ImVec2_c pos = igGetCursorScreenPos();
    const bool clicked = igInvisibleButton(id, vec2(size, size), 0);
    const float x = (igGetMousePos().x - pos.x) / size, y = (igGetMousePos().y - pos.y) / size;
    bool changed = false;

    ImDrawList *list = igGetWindowDrawList();
    const float line = style_scaled(style.border_width);
    ImDrawList_AddRectFilled(list, pos, vec2(pos.x + size, pos.y + size), packed(style.map_background), 0, 0);
    for (int i = 0; i < count; i++) {
        const MapBlock *b = &blocks[i];
        if (clicked && x >= b->x && y >= b->y && x < b->x + b->width && y < b->y + b->height) {
            *selected = i;
            changed   = true;
        }
    }
    for (int i = 0; i < count; i++) {
        const MapBlock *b = &blocks[i];
        const ImVec2_c start = vec2(pos.x + b->x * size, pos.y + b->y * size);
        const ImVec2_c end   = vec2(start.x + b->width * size, start.y + b->height * size);
        ImDrawList_AddRectFilled(list, start, end, packed(i == *selected ? style.map_selected : style.map_block), 0, 0);
        ImDrawList_AddRect(list, start, end, packed(style.map_border), 0, line, 0);
        if (!b->has_direction) continue;

        const ImVec2_c middle = vec2((start.x + end.x) / 2, (start.y + end.y) / 2);
        const float length = (b->width < b->height ? b->width : b->height) * size * 0.35f;
        if (b->dx == 0 && b->dy == 0) {
            ImDrawList_AddCircleFilled(list, middle, 3 * line, packed(style.map_direction), 0);
        } else {
            ImDrawList_AddCircleFilled(list, middle, 2 * line, packed(style.map_direction), 0);
            ImDrawList_AddLine(list, middle, vec2(middle.x + b->dx * length, middle.y + b->dy * length), packed(style.map_direction), 2 * line);
        }
    }
    ImDrawList_AddRect(list, pos, vec2(pos.x + size, pos.y + size), packed(style.map_border), 0, line, 0);
    return changed;
}


void widget_text(const char *text, Colour colour) {
    igAlignTextToFramePadding();
    igPushStyleColor_U32(ImGuiCol_Text, packed(colour));
    igTextUnformatted(text, NULL);
    igPopStyleColor(1);
}

bool widget_begin_dialog(const char *title, bool *open, bool fit) {
    const ImGuiViewport *main = igGetMainViewport();
    igSetNextWindowPos(vec2(main->Pos.x + main->Size.x / 2, main->Pos.y + main->Size.y / 2), ImGuiCond_FirstUseEver, vec2(0.5f, 0.5f));
    if (!fit) igSetNextWindowSize(vec2(style_scaled(style.dialog_width), style_scaled(style.dialog_height)), ImGuiCond_FirstUseEver);
    igPushStyleVar_Float(ImGuiStyleVar_WindowBorderSize, style.border_width);
    const bool visible = igBegin(title, open, ImGuiWindowFlags_NoDocking | (fit ? ImGuiWindowFlags_AlwaysAutoResize : 0));
    igPopStyleVar(1);
    return visible;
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
