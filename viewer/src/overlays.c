#include "overlays.h"

#include <math.h>
#include <stdlib.h>

#include "shapes.h"
#include "style.h"


enum {
    GRID,
    SLICES,
    DIMMED, OUTLINE,                        // what is not highlighted, and around what is
    VECTORS_L0, VECTORS_L1,
    SELECTION,                              // around it
    BLOCKS, SELECTED_BLOCK, BLOCK_LINES,    // the partitions of the selected macroblock, or the whole selection
    SELECTED_VECTORS_L0, SELECTED_VECTORS_L1,
    SELECTED_DOTS_L0, SELECTED_DOTS_L1,     // the ones that are 0
    DIRECTIONS,                             // of the intra modes, if several macroblocks are selected
    SELECTED_DIRECTIONS, SELECTED_DIRECTION_DOTS,   // of the selected macroblock
    HOVERED,
    PEEKED,
    NUM_LAYERS,
};

/* length of the arrows of the intra modes, and of the marks around the hovered macroblock, in samples */
#define DIRECTION_LENGTH 4.0f
#define MARK_LENGTH 5.0f

/* points per sample from which the vectors of the selected macroblock have their full thickness */
#define FULL_SIZE_SCALE 2.0f

static ShapeBuffer buffers[NUM_LAYERS];
static ShapeArray  shapes[NUM_LAYERS];

/* what the buffers were made for */
static unsigned       made_changes;
static bool           made_anything;
static OverlayOptions made_options;


bool overlays_init(char *error, size_t error_size) {
    made_anything = false;
    return shapes_init(error, error_size);
}

void overlays_shutdown(void) {
    for (int i = 0; i < NUM_LAYERS; i++) {
        shape_buffer_free(&buffers[i]);
        free(shapes[i].items);
        shapes[i] = (ShapeArray) { 0 };
    }
    shapes_shutdown();
}


/* ---------------------------------------------------------------------------------------------------------------
 * Content of the layers
 * --------------------------------------------------------------------------------------------------------------- */

static void make_grid(const Undo264PictureInfo *info) {
    const float width = (float)(info->width_mbs * 16), height = (float)(info->height_mbs * 16);
    for (int x = 0; x <= info->width_mbs; x++)  shape_push_line(&shapes[GRID], (float)(x * 16), 0, (float)(x * 16), height);
    for (int y = 0; y <= info->height_mbs; y++) shape_push_line(&shapes[GRID], 0, (float)(y * 16), width, (float)(y * 16));
}

static void push_selected_vector(int list, float x, float y, float dx, float dy) {
    shape_push(&shapes[(dx == 0 && dy == 0 ? SELECTED_DOTS_L0 : SELECTED_VECTORS_L0) + list], x, y, dx, dy);
}

static void make_selection(const Inspector *ins) {
    const float x = (float)(ins->selection.x * 16), y = (float)(ins->selection.y * 16);
    const float width = (float)(ins->selection.width * 16), height = (float)(ins->selection.height * 16);
    shape_push_outline(&shapes[SELECTION], x, y, width, height);
    if (ins->num_partitions == 0) {
        shape_push(&shapes[BLOCKS], x, y, width, height);
        picture_directions(ins->info, &ins->selection, DIRECTION_LENGTH, &shapes[DIRECTIONS]);
    }

    for (int i = 0; i < ins->num_partitions; i++) {
        const Partition *p = &ins->partitions[i];
        const float left = x + (float)p->x, top = y + (float)p->y, w = (float)p->width, h = (float)p->height;
        const float middle_x = left + w / 2, middle_y = top + h / 2;
        shape_push(&shapes[i == ins->partition ? SELECTED_BLOCK : BLOCKS], left, top, w, h);
        shape_push_outline(&shapes[BLOCK_LINES], left, top, w, h);
        if (ins->partition >= 0 && i != ins->partition) continue;

        if (mb_is_intra(ins->info, ins->mb)) {
            float dx, dy;
            mb_intra_direction(ins->info, ins->mb, p, &dx, &dy);
            dx *= DIRECTION_LENGTH;
            dy *= DIRECTION_LENGTH;
            shape_push(&shapes[dx == 0 && dy == 0 ? SELECTED_DIRECTION_DOTS : SELECTED_DIRECTIONS], middle_x + dx, middle_y + dy, dx, dy);
        }
        for (int l = 0; l < 2; l++) {
            Motion m;
            if (!mb_motion(ins->info, ins->mb, p, l, &m)) continue;
            push_selected_vector(l, middle_x, middle_y, -(float)m.mv[0] / 4, -(float)m.mv[1] / 4);
        }
    }
}

static void make_layers(const Inspector *ins, const OverlayOptions *options) {
    for (int i = 0; i < HOVERED; i++) shapes[i].count = 0;

    if (options->grid)    make_grid(ins->info);
    if (options->slices)  picture_slice_edges(ins->info, &shapes[SLICES]);
    /* what is selected always shows its vectors: a single macroblock does it in make_selection() */
    if (options->vectors || (ins->mb >= 0 && ins->num_partitions == 0)) {
        picture_vectors(ins->info, ins->mb >= 0 ? &ins->selection : NULL, &shapes[VECTORS_L0]);
    }
    if (ins->mb >= 0)     make_selection(ins);
    const Undo264PictureRef ref = inspector_active_ref(ins);
    if (ins->kinds || ref.decode_idx >= 0) {
        picture_highlight(ins->info, ins->kinds, ref, &shapes[OUTLINE], &shapes[DIMMED]);
    }
    for (int i = 0; i < HOVERED; i++) shape_buffer_set(&buffers[i], &shapes[i]);
}

static void make_hovered(const Inspector *ins) {
    ShapeArray *marks = &shapes[HOVERED];
    marks->count = 0;
    if (ins->hovered_mb >= 0) {
        for (int corner = 0; corner < 4; corner++) {
            const float x = (float)((ins->hovered_mb % ins->info->width_mbs + (corner & 1)) * 16);
            const float y = (float)((ins->hovered_mb / ins->info->width_mbs + (corner >> 1)) * 16);
            shape_push_line(marks, x + (corner & 1 ? -MARK_LENGTH : MARK_LENGTH), y, x, y);
            shape_push_line(marks, x, y + (corner >> 1 ? -MARK_LENGTH : MARK_LENGTH), x, y);
        }
    }
    shape_buffer_set(&buffers[HOVERED], marks);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Drawing
 * --------------------------------------------------------------------------------------------------------------- */

static ShapeOptions look(ShapeKind kind, Colour colour, float alpha, float width) {
    return (ShapeOptions) {
        .kind   = kind,
        .colour = { (float)(colour >> 16 & 0xff) / 255, (float)(colour >> 8 & 0xff) / 255, (float)(colour & 0xff) / 255, alpha },
        .width  = width,
    };
}

static void draw(int layer, ShapeKind kind, Colour colour, float alpha, float width) {
    const ShapeOptions options = look(kind, colour, alpha, width);
    shapes_draw(&buffers[layer], &options);
}

static void draw_vectors(int layer, Colour colour, float log_length, float pixels) {
    ShapeOptions o = look(SHAPE_ARROW, colour, 1, style.vector_width * pixels);
    o.log_length   = log_length;
    o.head_min     = 2;
    o.head_max     = 10;
    o.head_visible = style.head_visible * pixels;
    shapes_draw(&buffers[layer], &o);
}

/* thick arrows with an outline, and dots for the ones that are 0. A single partition can have both vectors, and none of them is
 * hidden */
static void draw_selected_vectors(int layer, int dots, Colour colour, float log_length, float head_min, float pixels) {
    ShapeOptions o = look(SHAPE_ARROW, style.outline, style.outline_alpha, style.selected_vector_outline * pixels);
    o.log_length = log_length;
    o.head_min   = head_min;
    o.head_max   = 14;
    shapes_draw(&buffers[layer], &o);
    const ShapeOptions inside = look(SHAPE_ARROW, colour, 1, style.selected_vector_width * pixels);
    o.width = inside.width;
    for (int i = 0; i < 4; i++) o.colour[i] = inside.colour[i];
    shapes_draw(&buffers[layer], &o);

    draw(dots, SHAPE_LINE, style.outline, style.outline_alpha, (style.dot_size + 2) * pixels);
    draw(dots, SHAPE_LINE, colour, 1, style.dot_size * pixels);
}

void overlays_draw(const App *app, int framebuffer_height, float pixels) {
    const Inspector *ins = &app->inspector;
    if (!app->inspecting || !ins->info) return;
    pixels = style_scaled(pixels);

    const OverlayOptions *options = &app->overlays;
    if (!made_anything || made_changes != ins->changes || made_options.grid != options->grid
        || made_options.slices != options->slices || made_options.vectors != options->vectors) {
        make_layers(ins, options);
        made_anything = true;
        made_changes  = ins->changes;
        made_options  = *options;
    }

    const ShapeTransform transform = {
        .area = app->viewport.area, .picture = viewport_rect(&app->viewport), .framebuffer_height = framebuffer_height,
        .crop_left = ins->crop_left, .crop_top = ins->crop_top, .width = ins->picture->width_y, .height = ins->picture->height_y,
    };
    if (transform.area.width <= 0 || transform.area.height <= 0) return;
    shapes_begin(&transform);
    draw(GRID, SHAPE_LINE, style.grid, style.grid_alpha, style.grid_width * pixels);

    if (app->peeking) {
        /* it is another picture: only what is about it */
        const Shape *b = &app->peeked_block;
        shapes[PEEKED].count = 0;
        shape_push_outline(&shapes[PEEKED], b->x, b->y, b->dx, b->dy);
        shape_buffer_set(&buffers[PEEKED], &shapes[PEEKED]);
        draw(PEEKED, SHAPE_LINE, style.peek, 1, style.marker_width * pixels);
        shapes_end();
        return;
    }

    draw(SLICES, SHAPE_LINE, style.slices, 1, style.slices_width * pixels);
    draw(DIMMED, SHAPE_BOX, 0x000000, style.dim_alpha, 0);
    if (ins->mb >= 0) {
        draw(BLOCKS, SHAPE_BOX, style.selected, ins->num_partitions ? style.partition_alpha : style.selected_alpha, 0);
        draw(SELECTED_BLOCK, SHAPE_BOX, style.selected, style.selected_partition_alpha, 0);
    }
    for (int l = 0; l < 2; l++) {
        if (options->lists[l]) draw_vectors(VECTORS_L0 + l, l ? style.l1 : style.l0, options->log_length, pixels);
    }
    draw_vectors(DIRECTIONS, style.direction, 0, pixels);
    draw(OUTLINE, SHAPE_LINE, style.highlight, 1, style.marker_width * pixels);

    if (ins->mb >= 0) {
        draw(BLOCK_LINES, SHAPE_LINE, style.selected, 1, style.partition_width * pixels);
        draw(SELECTION, SHAPE_LINE, style.selected, 1, style.marker_width * pixels);
        /* thinner when the macroblock is small on the screen, to not hide it */
        const float scale = (float)viewport_scale(&app->viewport) / pixels;
        const float size  = pixels * (scale > FULL_SIZE_SCALE ? 1 : scale < FULL_SIZE_SCALE / 2 ? 0.5f : scale / FULL_SIZE_SCALE);
        for (int l = 0; l < 2; l++) {
            if (!options->lists[l]) continue;
            draw_selected_vectors(SELECTED_VECTORS_L0 + l, SELECTED_DOTS_L0 + l, l ? style.l1 : style.l0, options->log_length, 3, size);
        }
        draw_selected_vectors(SELECTED_DIRECTIONS, SELECTED_DIRECTION_DOTS, style.direction, 0, 1.4f, size);
    }
    make_hovered(ins);
    draw(HOVERED, SHAPE_LINE, style.hovered, 1, style.marker_width * pixels);
    shapes_end();
}
