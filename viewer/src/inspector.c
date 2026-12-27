#include "inspector.h"

#include <math.h>


static const Undo264PictureRef NO_REF = { -1, -1 };


void inspector_init(Inspector *ins) {
    const unsigned changes = ins->changes;
    *ins = (Inspector) {
        .hovered_mb = -1, .mb = -1, .partition = -1, .highlighted_ref = NO_REF, .drag_x = -1, .drag_y = -1, .changes = changes + 1,
    };
}

static bool is_same_rect(MBRect a, MBRect b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

static void find_partitions(Inspector *ins) {
    const bool single = ins->info && ins->mb >= 0 && ins->selection.width == 1 && ins->selection.height == 1;
    ins->num_partitions = single ? mb_partitions(ins->info, ins->mb, ins->partitions) : 0;
}

static int partition_at(const Inspector *ins, float x, float y) {
    for (int i = 0; i < ins->num_partitions; i++) {
        const Partition *p = &ins->partitions[i];
        if (x >= (float)p->x && x < (float)(p->x + p->width) && y >= (float)p->y && y < (float)(p->y + p->height)) return i;
    }
    return -1;
}

void inspector_set_picture(Inspector *ins, const Undo264Picture *picture, const Undo264PictureInfo *info) {
    ins->picture = info ? picture : NULL;
    ins->info    = picture ? info : NULL;
    ins->crop_left = ins->crop_top = ins->num_used_refs = 0;
    ins->changes++;
    if (!ins->info) {
        ins->hovered_mb = -1;
        find_partitions(ins);
        return;
    }
    if (info->num_sps > 0) {
        ins->crop_left = info->sps[0].crop_left;
        ins->crop_top  = info->sps[0].crop_top;
    }
    ins->num_used_refs = picture_used_refs(info, ins->used_refs, INSPECTOR_MAX_USED_REFS);

    /* another size */
    if (ins->hovered_mb >= info->width_mbs * info->height_mbs) ins->hovered_mb = -1;
    if (ins->mb >= 0 && (ins->selection.x + ins->selection.width > info->width_mbs
                         || ins->selection.y + ins->selection.height > info->height_mbs
                         || ins->mb != ins->selection.y * info->width_mbs + ins->selection.x)) {
        inspector_clear_selection(ins);
    }

    /* the selected partition becomes the one that is at the same place */
    const Partition old = ins->partition >= 0 ? ins->partitions[ins->partition] : (Partition) { 0 };
    find_partitions(ins);
    if (ins->partition >= 0) {
        ins->partition = partition_at(ins, (float)old.x + (float)old.width / 2, (float)old.y + (float)old.height / 2);
    }
}


int inspector_mb_at(const Inspector *ins, double x, double y) {
    if (!ins->info) return -1;
    if (x < ins->crop_left || x >= ins->crop_left + ins->picture->width_y) return -1;
    if (y < ins->crop_top  || y >= ins->crop_top + ins->picture->height_y) return -1;
    return (int)(y / 16) * ins->info->width_mbs + (int)(x / 16);
}

void inspector_hover(Inspector *ins, double x, double y) {
    ins->hovered_mb = inspector_mb_at(ins, x, y);
}

static void select_rect(Inspector *ins, MBRect rect) {
    if (ins->mb >= 0 && is_same_rect(rect, ins->selection)) return;
    ins->selection = rect;
    ins->mb        = rect.y * ins->info->width_mbs + rect.x;
    ins->partition = -1;
    find_partitions(ins);
    ins->changes++;
}

void inspector_clear_selection(Inspector *ins) {
    ins->mb = ins->partition = ins->drag_x = ins->drag_y = -1;
    find_partitions(ins);
    ins->changes++;
}

void inspector_press(Inspector *ins, double x, double y) {
    const int mb = inspector_mb_at(ins, x, y);
    if (mb < 0) {
        inspector_clear_selection(ins);
        return;
    }
    ins->drag_partition = mb == ins->mb && ins->num_partitions > 0;
    ins->drag_x = mb % ins->info->width_mbs;
    ins->drag_y = mb / ins->info->width_mbs;
    select_rect(ins, (MBRect) { ins->drag_x, ins->drag_y, 1, 1 });
}

void inspector_drag(Inspector *ins, double x, double y) {
    const int mb = inspector_mb_at(ins, x, y);
    if (mb < 0 || ins->drag_x < 0) return;
    const int mb_x = mb % ins->info->width_mbs, mb_y = mb / ins->info->width_mbs;
    const int left = mb_x < ins->drag_x ? mb_x : ins->drag_x, right  = mb_x > ins->drag_x ? mb_x : ins->drag_x;
    const int top  = mb_y < ins->drag_y ? mb_y : ins->drag_y, bottom = mb_y > ins->drag_y ? mb_y : ins->drag_y;
    if (left != right || top != bottom) ins->drag_partition = false;
    select_rect(ins, (MBRect) { left, top, right - left + 1, bottom - top + 1 });
}

void inspector_release(Inspector *ins, double x, double y) {
    inspector_drag(ins, x, y);
    if (ins->drag_x >= 0 && ins->drag_partition && inspector_mb_at(ins, x, y) == ins->mb) {
        const int partition = partition_at(ins, (float)fmod(x, 16), (float)fmod(y, 16));
        if (partition >= 0) inspector_select_partition(ins, partition);
    }
    ins->drag_x = ins->drag_y = -1;
}

void inspector_select_partition(Inspector *ins, int partition) {
    if (partition == ins->partition || partition >= ins->num_partitions) return;
    ins->partition = partition;
    ins->changes++;
}

void inspector_set_kinds(Inspector *ins, unsigned kinds) {
    ins->kinds = kinds;
    ins->changes++;
}

void inspector_highlight_ref(Inspector *ins, Undo264PictureRef ref) {
    ins->highlighted_ref = ref;
    ins->changes++;
}

void inspector_toggle_ref(Inspector *ins, Undo264PictureRef ref) {
    inspector_highlight_ref(ins, same_ref(ref, ins->highlighted_ref) ? NO_REF : ref);
}

Undo264PictureRef inspector_active_ref(const Inspector *ins) {
    return ins->info && picture_has_ref(ins->info, ins->picture->view_idx, ins->highlighted_ref) ? ins->highlighted_ref : NO_REF;
}


const Partition *inspector_partition(const Inspector *ins) {
    if (ins->num_partitions == 0) return NULL;
    return &ins->partitions[ins->partition >= 0 ? ins->partition : 0];
}

bool inspector_motion(const Inspector *ins, int list, Motion *motion) {
    const Partition *partition = inspector_partition(ins);
    return partition && mb_motion(ins->info, ins->mb, partition, list, motion);
}

const Undo264SliceInfo *inspector_slice(const Inspector *ins) {
    if (!ins->info || ins->info->num_slices == 0) return NULL;
    if (ins->mb >= 0 && ins->info->mb_type[ins->mb] != UNDO264_MB_NONE) return &ins->info->slices[ins->info->slice_idx[ins->mb]];
    for (int s = 0; s < ins->info->num_slices; s++) {
        if (ins->info->slices[s].num_ref_idx_active[0] > 0) return &ins->info->slices[s];
    }
    return &ins->info->slices[0];
}
