#include "gui_inspector.h"

#include <stdarg.h>
#include <stdio.h>

#include "imgui_c.h"
#include "style.h"
#include "widgets.h"


#define DASH "-"

/* with more slices than this, they are folded */
#define MAX_OPEN_SLICES 4

/* rows of the details of a partition: always the same number, for the controls below to not move */
#define PARTITION_ROWS 8


/* ---------------------------------------------------------------------------------------------------------------
 * Tables of names and values
 * --------------------------------------------------------------------------------------------------------------- */

/* value_width: compared to 1 for the names */
static bool begin_properties(const char *id, ImGuiTableFlags flags, float height, float value_width) {
    if (!igBeginTable(id, 2, flags | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_NoSavedSettings,
                      (ImVec2_c) { 0, height }, 0)) return false;
    igTableSetupColumn("Property", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_IndentEnable, 1, 0);
    igTableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, value_width, 0);
    return true;
}

static void property(const char *name, const char *format, ...) {
    char value[128];
    va_list args;
    va_start(args, format);
    vsnprintf(value, sizeof(value), format, args);
    va_end(args);

    igTableNextRow(0, 0);
    igTableNextColumn();
    igTextUnformatted(name, NULL);
    if (igIsItemHovered(0)) igSetTooltip("%s: %s", name, value);  // the columns can be too narrow
    igTableNextColumn();
    igTextUnformatted(value, NULL);
}

static void property_bool(const char *name, bool value) {
    property(name, value ? "yes" : "no");
}

/* a row that can be folded. If true, igTreePop() must be called after its content */
static bool property_group(const char *name, const char *value, bool open) {
    igTableNextRow(0, 0);
    igTableNextColumn();
    const bool opened = igTreeNodeEx_Str(name, ImGuiTreeNodeFlags_SpanAllColumns | (open ? ImGuiTreeNodeFlags_DefaultOpen : 0));
    igTableNextColumn();
    igTextUnformatted(value, NULL);
    return opened;
}


/* ---------------------------------------------------------------------------------------------------------------
 * Parameter sets and headers
 * --------------------------------------------------------------------------------------------------------------- */

static void sps_group(const Undo264SPSInfo *sps) {
    if (!property_group(sps->subset ? "Subset SPS" : "SPS", "", true)) return;
    property("Profile", "%s", sps->profile_name);
    property("Level", "%d.%d", sps->level_idc / 10, sps->level_idc % 10);
    property("SPS id", "%d", sps->sps_id);
    property("Max frame_num", "%d", sps->max_frame_num);
    property("POC type", "%d", sps->poc_type);
    if (sps->poc_type == 0) property("Max POC LSB", "%d", sps->max_poc_lsb);
    property("Max number of ref frames", "%d", sps->max_num_ref_frames);
    property_bool("Gaps in frame_num allowed", sps->gaps_in_frame_num_allowed);
    property("Size in macroblocks", "%d x %d", sps->width_mbs, sps->height_mbs);
    property("Chroma format", sps->chroma_format_idc == 0 ? "monochrome" : "4:2:0");
    property_bool("Direct 8x8 inference", sps->direct_8x8_inference);
    if (sps->frame_cropping) {
        property("Crop (L, R, T, B)", "%d, %d, %d, %d", sps->crop_left, sps->crop_right, sps->crop_top, sps->crop_bottom);
    }
    property_bool("Scaling matrix", sps->scaling_matrix);
    igTreePop();
}

static void pps_group(const Undo264PPSInfo *pps) {
    static const char *const bipred[] = { "off", "explicit", "implicit" };
    if (!property_group("PPS", "", true)) return;
    property("PPS id", "%d", pps->pps_id);
    property("Entropy coding", pps->cabac ? "CABAC" : "CAVLC");
    property("Default active refs, L0", "%d", pps->num_ref_idx_default_active[0]);
    property("Default active refs, L1", "%d", pps->num_ref_idx_default_active[1]);
    property_bool("Weighted prediction, P", pps->weighted_pred);
    property("Weighted prediction, B", "%s", pps->weighted_bipred_idc >= 0 && pps->weighted_bipred_idc < 3 ? bipred[pps->weighted_bipred_idc] : "?");
    property("Initial QP", "%d", pps->pic_init_qp);
    property("Initial QS", "%d", pps->pic_init_qs);
    property("Chroma QP offsets (Cb, Cr)", "%d, %d", pps->chroma_qp_index_offset[0], pps->chroma_qp_index_offset[1]);
    property_bool("Deblocking control present", pps->deblocking_filter_control_present);
    property_bool("Constrained intra pred", pps->constrained_intra_pred);
    property_bool("Redundant pic_cnt present", pps->redundant_pic_cnt_present);
    property_bool("Transform 8x8 mode", pps->transform_8x8_mode);
    property_bool("Scaling matrix", pps->scaling_matrix);
    igTreePop();
}

static void picture_group(int number, const Undo264Picture *picture, const Undo264PictureInfo *info) {
    if (!property_group("Frame header", "", true)) return;
    property("Frame (output order)", "%d", number);
    property("Decoding order", "%ld", picture->decode_idx);
    property("POC", "%d", picture->poc);
    property("frame_num", "%d", picture->frame_num);
    property_bool("IDR", picture->idr);
    property("nal_ref_idc", "%d", info->nal_ref_idc);
    if (picture->view_idx > 0) property("View (order index, id)", "%d, %d", picture->view_idx, picture->view_id);
    igTreePop();
}

static void slice_group(const Undo264PictureInfo *info, const Undo264SliceInfo *slice, int number, bool open) {
    char name[32];
    snprintf(name, sizeof(name), "Slice %d", number);
    if (!property_group(name, slice_type_name(slice->type), open)) return;
    property("Type", "%s", slice_type_name(slice->type));
    property("First macroblock", "%d", slice->first_mb);
    property("Macroblocks", "%d", slice->num_mbs);
    property("PPS id", "%d", info->pps[slice->pps_idx].pps_id);
    property("Slice QP", "%d", slice->qp);
    if (slice->type == UNDO264_SLICE_B) property("Direct MV prediction", slice->direct_spatial_mv_pred ? "spatial" : "temporal");
    if (slice->num_ref_idx_active[0] > 0) {
        property("Active refs, L0", "%d%s", slice->num_ref_idx_active[0], slice->num_ref_idx_active_override ? " (override)" : "");
    }
    if (slice->num_ref_idx_active[1] > 0) {
        property("Active refs, L1", "%d%s", slice->num_ref_idx_active[1], slice->num_ref_idx_active_override ? " (override)" : "");
    }
    property("CABAC init_idc", "%d", slice->cabac_init_idc);
    property("Disable deblocking idc", "%d", slice->disable_deblocking_filter_idc);
    property("Deblocking alpha offset", "%d", slice->alpha_c0_offset);
    property("Deblocking beta offset", "%d", slice->beta_offset);
    igTreePop();
}

static void slice_groups(const Undo264PictureInfo *info) {
    char count[32];
    snprintf(count, sizeof(count), "%d", info->num_slices);
    if (!property_group("Slices", count, info->num_slices <= MAX_OPEN_SLICES)) return;
    for (int s = 0; s < info->num_slices; s++) slice_group(info, &info->slices[s], s, info->num_slices <= MAX_OPEN_SLICES);
    igTreePop();
}


/* ---------------------------------------------------------------------------------------------------------------
 * Reference pictures
 * --------------------------------------------------------------------------------------------------------------- */

/* view_id of a view that is known by its order in the stream */
static int view_id_of(const App *app, int view_idx) {
    for (int v = 0; v < app->frame->info.num_views; v++) {
        if (app->frame->views[v].view_idx == view_idx) return app->frame->views[v].view_id;
    }
    return view_idx;
}

static bool uses_ref(const Inspector *ins, Undo264PictureRef ref) {
    for (int i = 0; i < ins->num_used_refs; i++) {
        if (same_ref(ins->used_refs[i], ref)) return true;
    }
    return false;
}

/* one picture, in the DPB (list = -1) or at a position of a reference list, which can have the same picture several times */
static void ref_cell(App *app, Undo264PictureRef ref, int list, int ref_idx, bool active) {
    Inspector *ins = &app->inspector;
    char text[32] = "", id[32];
    if (ref.decode_idx >= 0) {
        if (ref.view_idx == ins->picture->view_idx) snprintf(text, sizeof(text), "%d", ref.decode_idx);
        else snprintf(text, sizeof(text), "view %d", view_id_of(app, ref.view_idx));  // always in the same frame
    }
    snprintf(id, sizeof(id), "cell %d", list);

    Colour background  = ref.decode_idx >= 0 ? style.ref_cell : style.ref_empty;
    Colour text_colour = active ? style.text : style.text_dim;
    Motion m;
    for (int l = 0; l < 2 && ref.decode_idx >= 0; l++) {
        if (!inspector_motion(ins, l, &m)) continue;
        if (list < 0 ? same_ref(m.ref, ref) : list == l && m.ref_idx == ref_idx) {
            background = list < 0 ? style.ref_slot : l == 0 ? style.ref_l0 : style.ref_l1;
        }
    }
    if (uses_ref(ins, ref)) text_colour = style.ref_used;
    if (ref.decode_idx >= 0 && same_ref(ref, ins->highlighted_ref)) {
        background  = style.ref_selected;
        text_colour = style.ref_selected_text;
    }

    switch (widget_cell(id, text, background, text_colour)) {
        case CELL_CLICKED:
            inspector_toggle_ref(ins, ref);
            break;
        case CELL_DOUBLE_CLICKED:
            inspector_highlight_ref(ins, ref);  // the first click may have turned it off
            app_open_reference(app, ref);
            break;
        case CELL_NONE:
            break;
    }
    igSetItemTooltip("Click: highlight the blocks that are predicted from it\nDouble click: its header, and a button to go to it");
}

static int num_dpb_rows(const Inspector *ins) {
    const Undo264SliceInfo *slice = inspector_slice(ins);
    int rows = ins->info->dpb_size;
    for (int l = 0; l < 2 && slice; l++) {
        if (slice->num_ref_idx_active[l] > rows) rows = slice->num_ref_idx_active[l];
    }
    return rows < 1 ? 1 : rows > UNDO264_MAX_DPB_SLOTS ? UNDO264_MAX_DPB_SLOTS : rows;
}

static void dpb_table(App *app) {
    const Inspector *ins = &app->inspector;
    const Undo264PictureInfo *info = ins->info;
    const Undo264SliceInfo *slice = inspector_slice(ins);

    if (!igBeginTable("dpb", 6, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_ScrollY, (ImVec2_c) { 0, 0 }, 0)) return;
    igTableSetupScrollFreeze(0, 1);
    igTableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 0, 0);
    igTableSetupColumn("DPB", ImGuiTableColumnFlags_WidthStretch, 1, 0);
    igTableSetupColumn("POC", ImGuiTableColumnFlags_WidthFixed, 0, 0);
    igTableSetupColumn("Ref", ImGuiTableColumnFlags_WidthFixed, 0, 0);
    igTableSetupColumn("L0", ImGuiTableColumnFlags_WidthStretch, 1, 0);
    igTableSetupColumn("L1", ImGuiTableColumnFlags_WidthStretch, 1, 0);
    igTableHeadersRow();

    for (int i = 0; i < num_dpb_rows(ins); i++) {
        static const char *const markings[] = { "", "short", "long" };
        const Undo264DPBSlot slot = i < info->dpb_size ? info->dpb[i] : (Undo264DPBSlot) { .decode_idx = -1 };
        const bool used = slot.decode_idx >= 0;
        igPushID_Int(i);
        igTableNextRow(0, 0);
        igTableNextColumn();
        igTextDisabled("%d", i);
        igTableNextColumn();
        ref_cell(app, (Undo264PictureRef) { slot.decode_idx, used ? ins->picture->view_idx : -1 }, -1, i, slot.marking != UNDO264_REF_UNUSED);
        igTableNextColumn();
        if (used) igTextDisabled("%d", slot.poc);
        igTableNextColumn();
        igTextDisabled("%s", used && slot.marking >= 0 && slot.marking < 3 ? markings[slot.marking] : "");
        for (int l = 0; l < 2; l++) {
            igTableNextColumn();
            const bool active = slice && i < slice->num_ref_idx_active[l];
            const Undo264PictureRef none = { -1, -1 };
            ref_cell(app, slice && i < UNDO264_MAX_REFS ? slice->ref_list[l][i] : none, l, i, active);
        }
        igPopID();
    }
    igEndTable();
}

static void dpb_section(App *app) {
    const Inspector *ins = &app->inspector;
    const Undo264SliceInfo *slice = inspector_slice(ins);
    widget_section("Reference pictures (decoding order)");
    widget_legend("L0 block", style.ref_l0);
    igSameLine(0, -1);
    widget_legend("L1 block", style.ref_l1);
    igSameLine(0, -1);
    widget_legend("selected", style.ref_selected);
    igSameLine(0, -1);
    widget_legend("used", style.ref_used);
    igTextDisabled("Lists of slice %d", slice ? (int)(slice - ins->info->slices) : 0);
    dpb_table(app);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Windows
 * --------------------------------------------------------------------------------------------------------------- */

static void view_choice(App *app) {
    char label[64];
    const int shown = app->inspector.picture ? app->inspector.picture->view_id : 0;
    const bool waiting = app->inspected_view_id != APP_BASE_VIEW && app->inspected_view_id != shown;
    snprintf(label, sizeof(label), "View %d%s%s", shown, app->inspected_view_id == APP_BASE_VIEW ? " (base)" : "",
             waiting ? ": the other one is missing or not decoded yet" : "");
    igSetNextItemWidth(-1);
    if (!igBeginCombo("##view", label, 0)) return;
    for (int v = 0; v < app->num_view_ids; v++) {
        const int id = v == 0 ? APP_BASE_VIEW : app->view_ids[v];
        snprintf(label, sizeof(label), "View %d%s", app->view_ids[v], v == 0 ? " (base)" : "");
        if (igSelectable_Bool(label, app->inspected_view_id == id, 0, (ImVec2_c) { 0, 0 })) app_inspect_view(app, id);
    }
    if (app->num_view_ids <= 1 && igSelectable_Bool("Decode the other views", false, 0, (ImVec2_c) { 0, 0 })) {
        app_inspect_view(app, APP_OTHER_VIEW);
    }
    igEndCombo();
}

void gui_stream_window(App *app, bool *open) {
    const Inspector *ins = &app->inspector;
    if (igBegin(STREAM_WINDOW, open, 0) && ins->info) {
        const Undo264PictureInfo *info = ins->info;
        if (app->status.multiview) view_choice(app);

        /* the table of references has the height it needs, or half of the window, and the tree has the rest */
        const float all  = igGetContentRegionAvail().y;
        const float line = igGetTextLineHeightWithSpacing() + 2 * igGetStyle()->CellPadding.y;
        const float dpb  = line * (float)(num_dpb_rows(ins) + 5) + style_scaled(style.section_spacing);
        if (begin_properties("stream", ImGuiTableFlags_ScrollY, dpb < all / 2 ? all - dpb : all / 2, 0.6f)) {
            for (int i = 0; i < info->num_sps; i++) {
                igPushID_Int(i);
                sps_group(&info->sps[i]);
                igPopID();
            }
            for (int i = 0; i < info->num_pps; i++) {
                igPushID_Int(i);
                pps_group(&info->pps[i]);
                igPopID();
            }
            picture_group(app->frame->number, ins->picture, info);
            slice_groups(info);
            igEndTable();
        }
        dpb_section(app);
    }
    igEnd();
}


static void macroblock_section(const Inspector *ins) {
    char title[64] = "No selection", address[32] = "";
    const bool selected = ins->info && ins->mb >= 0;
    const int  type     = selected ? ins->info->mb_type[ins->mb] : UNDO264_MB_NONE;
    if (selected) {
        snprintf(title, sizeof(title), "MB (%d, %d)", ins->selection.x, ins->selection.y);
        snprintf(address, sizeof(address), "#%d", ins->mb);
        if (ins->selection.width > 1 || ins->selection.height > 1) {
            snprintf(address, sizeof(address), "#%d, first of %d x %d", ins->mb, ins->selection.width, ins->selection.height);
        }
    }

    widget_section("Macroblock");
    widget_text(title, style.text);
    igSameLine(0, -1);
    widget_text(address, style.text_dim);
    if (selected) {
        widget_badge(mb_type_name(type), mb_is_intra(ins->info, ins->mb) ? style.intra
                                         : type >= UNDO264_MB_16x16 ? style.inter : style.skipped, style.badge_text);
    } else {
        igDummy((ImVec2_c) { 0, igGetFrameHeight() });
    }

    if (!begin_properties("macroblock", 0, 0, 1.2f)) return;
    if (selected && type != UNDO264_MB_NONE) {
        const int mb = ins->mb, cbp = ins->info->cbp[mb];
        property("QP (luma)", "%d", ins->info->qp[mb]);
        property("CBP luma", "%d%d%d%d", cbp >> 3 & 1, cbp >> 2 & 1, cbp >> 1 & 1, cbp & 1);
        property("CBP chroma", "%d", cbp >> 4);
        property_bool("Transform 8x8", ins->info->transform_8x8[mb]);
        property("Slice", "%d", ins->info->slice_idx[mb]);
    } else {
        property("QP (luma)", DASH);
        property("CBP luma", DASH);
        property("CBP chroma", DASH);
        property("Transform 8x8", DASH);
        property("Slice", DASH);
    }
    igEndTable();
}

static void partition_map(Inspector *ins) {
    MapBlock blocks[MB_MAX_PARTITIONS];
    for (int i = 0; i < ins->num_partitions; i++) {
        const Partition *p = &ins->partitions[i];
        blocks[i] = (MapBlock) {
            .x = (float)p->x / 16, .y = (float)p->y / 16, .width = (float)p->width / 16, .height = (float)p->height / 16,
            .has_direction = mb_is_intra(ins->info, ins->mb),
        };
        mb_intra_direction(ins->info, ins->mb, p, &blocks[i].dx, &blocks[i].dy);
    }
    const float size = style_scaled(style.map_size), left = (igGetContentRegionAvail().x - size) / 2;
    int selected = ins->partition;
    if (left > 0) igSetCursorPosX(igGetCursorPosX() + left);
    if (widget_block_map("map", size, blocks, ins->num_partitions, &selected)) inspector_select_partition(ins, selected);
}

/* returns the number of rows */
static int partition_details(const App *app, const Partition *p) {
    const Inspector *ins = &app->inspector;
    property("Partition", "%dx%d at (%d, %d)", p->width, p->height, p->x, p->y);
    if (mb_is_intra(ins->info, ins->mb)) {
        property("Luma mode", "%s", mb_luma_mode_name(ins->info, ins->mb, p));
        const int chroma = ins->info->intra_chroma_mode[ins->mb];
        property("Chroma mode", "%s", chroma >= 0 ? mb_chroma_mode_name(chroma) : DASH);
        return 3;
    }

    Motion m[2];
    const bool used[2] = { inspector_motion(ins, 0, &m[0]), inspector_motion(ins, 1, &m[1]) };
    property("Prediction", "%s", used[0] && used[1] ? "L0 + L1" : used[0] ? "L0" : used[1] ? "L1" : DASH);
    for (int l = 0; l < 2; l++) {
        const char *const names[2][3] = { { "L0 ref", "L0 MV (1/4 px)", "L0 MV (px)" }, { "L1 ref", "L1 MV (1/4 px)", "L1 MV (px)" } };
        if (!used[l]) {
            for (int i = 0; i < 3; i++) property(names[l][i], DASH);
            continue;
        }
        char view[32] = "";
        if (m[l].ref.view_idx != ins->picture->view_idx) snprintf(view, sizeof(view), ", view %d", view_id_of(app, m[l].ref.view_idx));
        if (m[l].ref.decode_idx >= 0) property(names[l][0], "%d (#%d%s)", m[l].ref.decode_idx, m[l].ref_idx, view);
        else                          property(names[l][0], "missing (#%d)", m[l].ref_idx);
        property(names[l][1], "%+d, %+d", m[l].mv[0], m[l].mv[1]);
        property(names[l][2], "%+.2f, %+.2f", m[l].mv[0] / 4.0, m[l].mv[1] / 4.0);
    }
    return PARTITION_ROWS;
}

static void partition_section(App *app) {
    Inspector *ins = &app->inspector;
    const Partition *p = inspector_partition(ins);
    widget_section("Partition");
    partition_map(ins);
    if (!begin_properties("partition", 0, 0, 1.2f)) return;
    int rows = 0;
    if (p) rows = partition_details(app, p);
    for (; rows < PARTITION_ROWS; rows++) property(rows == 0 ? "Partition" : " ", rows == 0 ? DASH : " ");
    igEndTable();
}

static void kinds_section(Inspector *ins) {
    static const struct { const char *label; unsigned kinds; int level; bool same_row; } boxes[] = {
        { "Intra",              MB_KINDS_INTRA,                   0, false },
        { "16x16##intra",       MB_KIND_I16x16,                   1, false },
        { "8x8##intra",         MB_KIND_I8x8,                     1, true },
        { "4x4##intra",         MB_KIND_I4x4,                     1, true },
        { "Inter",              MB_KINDS_INTER,                   0, false },
        { "16x16##inter",       MB_KIND_P16x16,                   1, false },
        { "16x8 / 8x16",        MB_KIND_P16x8,                    1, true },
        { "Skip",               MB_KIND_SKIP,                     1, false },
        { "Direct",             MB_KIND_DIRECT,                   1, true },
        { "8x8 sub-blocks",     MB_KINDS_SUB,                     1, false },
        { "8x8##sub",           MB_KIND_SUB_8x8,                  2, false },
        { "8x4##sub",           MB_KIND_SUB_8x4,                  2, true },
        { "4x8##sub",           MB_KIND_SUB_4x8,                  2, true },
        { "4x4##sub",           MB_KIND_SUB_4x4,                  2, true },
    };
    unsigned kinds = ins->kinds;
    widget_section("Highlight macroblocks");
    igPushStyleVarY(ImGuiStyleVar_FramePadding, style_scaled(style.check_padding));
    for (size_t i = 0; i < SDL_arraysize(boxes); i++) {
        const float indent = igGetStyle()->IndentSpacing * (float)boxes[i].level;
        if (boxes[i].same_row) igSameLine(0, -1);
        else if (indent > 0)   igSetCursorPosX(igGetCursorPosX() + indent);
        igCheckboxFlags_UintPtr(boxes[i].label, &kinds, boxes[i].kinds);
    }
    igPopStyleVar(1);
    if (kinds != ins->kinds) inspector_set_kinds(ins, kinds);
}

void gui_macroblock_window(App *app, bool *open) {
    if (igBegin(MACROBLOCK_WINDOW, open, 0)) {
        macroblock_section(&app->inspector);
        partition_section(app);
        kinds_section(&app->inspector);
    }
    igEnd();
}

void gui_reference_window(App *app) {
    if (app->reference.decode_idx < 0) return;
    bool open = true;
    if (widget_begin_dialog("Reference picture", &open, false)) {
        char view[32] = "", text[128];
        const int number = app->reference_number;
        if (app->reference.view_idx > 0) snprintf(view, sizeof(view), " of view %d", view_id_of(app, app->reference.view_idx));
        if (number < 0) snprintf(text, sizeof(text), "Picture %d%s: its frame is not known yet", app->reference.decode_idx, view);
        else            snprintf(text, sizeof(text), "Picture %d%s: frame %d", app->reference.decode_idx, view, number);
        widget_text(text, style.text);

        const float buttons = igGetFrameHeightWithSpacing();
        if (app->reference_info) {
            if (begin_properties("reference", ImGuiTableFlags_ScrollY, igGetContentRegionAvail().y - buttons, 0.8f)) {
                picture_group(app->reference_frame->number, app->reference_picture, app->reference_info);
                slice_groups(app->reference_info);
                igEndTable();
            }
        } else {
            igDummy((ImVec2_c) { 0, igGetContentRegionAvail().y - buttons - igGetStyle()->ItemSpacing.y });
        }

        igBeginDisabled(number < 0 || number == app->status.position);
        if (igButton("Go to this frame", (ImVec2_c) { 0, 0 })) app_jump_to_reference(app);
        igEndDisabled();
        igSameLine(0, -1);
        igBeginDisabled(app->return_to < 0);
        if (app->return_to < 0) snprintf(text, sizeof(text), "Return###return");
        else                    snprintf(text, sizeof(text), "Return to frame %d###return", app->return_to);
        if (igButton(text, (ImVec2_c) { 0, 0 })) app_return(app);
        igEndDisabled();
        igSameLine(0, -1);
        if (igButton("Close", (ImVec2_c) { 0, 0 })) open = false;
    }
    igEnd();
    if (!open) app_close_reference(app);
}
