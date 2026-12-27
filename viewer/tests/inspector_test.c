/*
 * Test of what the inspector computes: partitions, vectors, highlighted blocks, selection, zoom. No window is needed.
 *
 * inspector_test           on small streams: the one of picture_info_test, and a MVC one
 * inspector_test <file>    on a file, with all its views
 *
 * Exit code is the number of failed checks.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "inspector.h"
#include "macroblocks.h"
#include "undo264.h"
#include "viewport.h"
#include "picture_info_stream.h"
#include "mvc_stream.h"

static int failures;

#define CHECK(cond, ...) do { \
    if (!(cond)) { \
        if (failures++ < 50) { \
            printf("%s:%d: %s: ", __FILE__, __LINE__, #cond); \
            printf(__VA_ARGS__); \
            printf("\n"); \
        } \
    } \
} while (0)

static const Undo264PictureRef NO_REF = { -1, -1 };

/* what was met in the streams, to know that something was tested */
static struct { long pictures, partitions[3][3], inferred, bipred, inter_view, slice_edges; } met;


/* ---------------------------------------------------------------------------------------------------------------
 * Pictures
 * --------------------------------------------------------------------------------------------------------------- */

/* index of a size in met.partitions: 4, 8, 16 */
static int size_index(int size) {
    return size == 4 ? 0 : size == 8 ? 1 : 2;
}

/* returns the number of vectors that are not 0, per list */
static void check_macroblock(const Undo264PictureInfo *info, const Undo264Picture *pic, int mb, int moving[2]) {
    Partition parts[MB_MAX_PARTITIONS];
    const int count = mb_partitions(info, mb, parts), type = info->mb_type[mb];
    CHECK(count <= MB_MAX_PARTITIONS && (count == 0) == (type == UNDO264_MB_NONE), "%d partitions, type %d", count, type);
    CHECK(!(mb_is_intra(info, mb) && mb_is_inter(info, mb)), "type %d", type);

    /* they cover the macroblock exactly */
    int covered[16] = { 0 };
    for (int i = 0; i < count; i++) {
        const Partition *p = &parts[i];
        CHECK(p->index == i, "partition %d has index %d", i, p->index);
        met.partitions[size_index(p->width)][size_index(p->height)]++;
        for (int y = p->y; y < p->y + p->height; y += 4) for (int x = p->x; x < p->x + p->width; x += 4) covered[y + x/4]++;

        Motion m, block;
        int lists = 0;
        for (int l = 0; l < 2; l++) {
            if (!mb_motion(info, mb, p, l, &m)) continue;
            lists++;
            if (m.mv[0] || m.mv[1]) moving[l]++;
            if (m.ref.view_idx >= 0 && m.ref.view_idx != pic->view_idx) {
                met.inter_view++;
                CHECK(m.ref.decode_idx == pic->decode_idx, "inter-view reference to picture %d in %ld", m.ref.decode_idx, pic->decode_idx);
            }
            /* a single motion in all of it */
            for (int y = p->y; y < p->y + p->height; y += 4) for (int x = p->x; x < p->x + p->width; x += 4) {
                const Partition small = { x, y, 4, 4, 0 };
                CHECK(mb_motion(info, mb, &small, l, &block) && block.mv[0] == m.mv[0] && block.mv[1] == m.mv[1] && block.ref_idx == m.ref_idx,
                      "picture %ld, macroblock %d, type %d: partition %d has several vectors", pic->decode_idx, mb, type, i);
            }
        }
        CHECK((lists > 0) == mb_is_inter(info, mb), "picture %ld, macroblock %d: %d lists", pic->decode_idx, mb, lists);
        met.bipred += lists == 2;

        float dx, dy;
        mb_intra_direction(info, mb, p, &dx, &dy);
        const float length = hypotf(dx, dy);
        CHECK(length == 0 || fabsf(length - 1) < 0.001f, "direction of length %g", length);
        if (mb_is_intra(info, mb)) CHECK(strcmp(mb_luma_mode_name(info, mb, p), "?"), "mode %d", info->intra_modes[mb][i]);
    }
    for (int b = 0; b < 16 && count; b++) CHECK(covered[b] == 1, "macroblock %d, type %d: block %d is in %d partitions", mb, type, b, covered[b]);
    CHECK((mb_kinds(info, mb) == 0) == (count == 0), "kinds %x", mb_kinds(info, mb));
    CHECK(!(mb_kinds(info, mb) & (mb_is_intra(info, mb) ? MB_KINDS_INTER : MB_KINDS_INTRA)), "kinds %x, type %d", mb_kinds(info, mb), type);
    if ((type == UNDO264_MB_SKIP || type == UNDO264_MB_DIRECT) && count > 1) met.inferred++;
}

/* number of 8x8 blocks that boxes cover. They must not overlap */
static int count_blocks(const Undo264PictureInfo *info, const ShapeArray *boxes, uint8_t *cells) {
    const int width = 2 * info->width_mbs, height = 2 * info->height_mbs;
    int blocks = 0;
    memset(cells, 0, (size_t)width * height);
    for (int i = 0; i < boxes->count; i++) {
        const Shape *s = &boxes->items[i];
        for (int y = (int)s->y / 8; y < (int)(s->y + s->dy) / 8; y++) {
            for (int x = (int)s->x / 8; x < (int)(s->x + s->dx) / 8; x++, blocks++) {
                CHECK(x < width && y < height && !cells[y * width + x], "box out of the picture, or over another one");
                if (x < width && y < height) cells[y * width + x] = 1;
            }
        }
    }
    return blocks;
}

static float total_length(const ShapeArray *lines) {
    float length = 0;
    for (int i = 0; i < lines->count; i++) length += fabsf(lines->items[i].dx) + fabsf(lines->items[i].dy);
    return length;
}

static void check_highlight(const Undo264PictureInfo *info, unsigned kinds, Undo264PictureRef ref) {
    const int mbs = info->width_mbs * info->height_mbs, width = 2 * info->width_mbs, height = 2 * info->height_mbs;
    ShapeArray outline = { 0 }, others = { 0 };
    uint8_t *cells = malloc((size_t)width * height);
    int expected = 0;
    for (int mb = 0; mb < mbs; mb++) {
        for (int b = 0; b < 4; b++) {
            const bool uses = same_ref(undo264_block_ref(info, mb, 0, b), ref) || same_ref(undo264_block_ref(info, mb, 1, b), ref);
            expected += (!kinds || mb_kinds(info, mb) & kinds) && (ref.decode_idx < 0 || uses);
        }
    }
    picture_highlight(info, kinds, ref, &outline, &others);
    CHECK(count_blocks(info, &others, cells) == width * height - expected, "the wrong number of blocks is highlighted");

    /* length of the edges, block by block */
    int edges = 0;
    for (int y = 0; y <= height; y++) for (int x = 0; x <= width; x++) {
#define LIT(x, y) ((x) >= 0 && (y) >= 0 && (x) < width && (y) < height && !cells[(y) * width + (x)])
        edges += (LIT(x, y) != LIT(x - 1, y)) + (LIT(x, y) != LIT(x, y - 1));
#undef LIT
    }
    CHECK(total_length(&outline) == (float)(edges * 8), "outline of %g samples instead of %d", total_length(&outline), edges * 8);
    free(outline.items);
    free(others.items);
    free(cells);
}

static void check_picture(const Undo264Picture *pic, const Undo264PictureInfo *info) {
    const int mbs = info->width_mbs * info->height_mbs;
    int moving[2] = { 0 }, edges = 0;
    met.pictures++;
    for (int mb = 0; mb < mbs; mb++) {
        check_macroblock(info, pic, mb, moving);
        if (mb % info->width_mbs > 0)  edges += info->slice_idx[mb] != info->slice_idx[mb - 1];
        if (mb >= info->width_mbs)     edges += info->slice_idx[mb] != info->slice_idx[mb - info->width_mbs];
    }

    ShapeArray vectors[2] = { 0 }, lines = { 0 };
    picture_vectors(info, NULL, vectors);
    for (int l = 0; l < 2; l++) CHECK(vectors[l].count == moving[l], "%d vectors instead of %d", vectors[l].count, moving[l]);
    vectors[0].count = vectors[1].count = 0;
    picture_vectors(info, &(MBRect) { 1, 1, 2, 1 }, vectors);
    for (int l = 0; l < 2; l++) for (int i = 0; i < vectors[l].count; i++) {
        const Shape *s = &vectors[l].items[i];
        CHECK(s->x > 16 && s->x < 48 && s->y > 16 && s->y < 32, "a vector of another macroblock at %g, %g", s->x, s->y);
    }
    int partitions = 0, inside = 0;
    for (int mb = 0; mb < mbs; mb++) {
        Partition p[MB_MAX_PARTITIONS];
        const int count = mb_is_intra(info, mb) ? mb_partitions(info, mb, p) : 0;
        partitions += count;
        if (mb / info->width_mbs == 1 && (mb % info->width_mbs == 1 || mb % info->width_mbs == 2)) inside += count;
    }
    picture_directions(info, NULL, 4, &lines);
    CHECK(lines.count == partitions, "%d intra directions instead of %d", lines.count, partitions);
    lines.count = 0;
    picture_directions(info, &(MBRect) { 1, 1, 2, 1 }, 4, &lines);
    CHECK(lines.count == inside, "%d intra directions in a rectangle instead of %d", lines.count, inside);
    for (int i = 0; i < lines.count; i++) {
        const float x = lines.items[i].x - lines.items[i].dx, y = lines.items[i].y - lines.items[i].dy;
        CHECK(x > 16 && x < 48 && y > 16 && y < 32, "the direction of another macroblock at %g, %g", x, y);
    }
    lines.count = 0;
    picture_slice_edges(info, &lines);
    CHECK(total_length(&lines) == (float)(edges * 16), "slice edges of %g samples instead of %d", total_length(&lines), edges * 16);
    met.slice_edges += edges;
    free(vectors[0].items);
    free(vectors[1].items);
    free(lines.items);

    Undo264PictureRef refs[INSPECTOR_MAX_USED_REFS];
    const int num_refs = picture_used_refs(info, refs, INSPECTOR_MAX_USED_REFS);
    CHECK(num_refs > 0 || info->nal_ref_idc > 0 || moving[0] + moving[1] == 0, "no reference");
    if (num_refs > 0) check_highlight(info, 0, refs[num_refs - 1]);
    if (num_refs > 0) check_highlight(info, MB_KINDS_SUB | MB_KIND_SKIP, refs[0]);
    check_highlight(info, 1u << met.pictures % 11, NO_REF);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Selection
 * --------------------------------------------------------------------------------------------------------------- */

static void click(Inspector *ins, double x, double y) {
    inspector_press(ins, x, y);
    inspector_release(ins, x, y);
}

/* ins has the previous picture: the selection goes on */
static void check_inspector(Inspector *ins, const Undo264Picture *pic, const Undo264PictureInfo *info) {
    inspector_set_picture(ins, pic, info);
    CHECK(ins->picture == pic && ins->info == info, "not the right picture");
    CHECK(ins->partition < ins->num_partitions, "partition %d of %d", ins->partition, ins->num_partitions);

    for (int mb = 0; mb < info->width_mbs * info->height_mbs; mb += 7) {
        const double x = mb % info->width_mbs * 16, y = mb / info->width_mbs * 16;
        if (inspector_mb_at(ins, x + 8, y + 8) != mb) continue;  // cropped

        inspector_clear_selection(ins);
        click(ins, x + 1, y + 1);
        CHECK(ins->mb == mb && ins->partition == -1 && ins->num_partitions > 0, "%d selected instead of %d", ins->mb, mb);
        CHECK(inspector_partition(ins) == &ins->partitions[0], "not the first partition");
        CHECK(inspector_slice(ins) == &info->slices[info->slice_idx[mb]], "wrong slice");

        /* again on it: a partition. Then from there to another macroblock */
        const Partition last = ins->partitions[ins->num_partitions - 1];
        const double last_x = x + last.x + 1, last_y = y + last.y + 1;
        if (inspector_mb_at(ins, last_x, last_y) != mb) continue;
        click(ins, last_x, last_y);
        CHECK(ins->mb == mb && ins->partition == ins->num_partitions - 1, "partition %d of %d", ins->partition, ins->num_partitions);
        inspector_set_picture(ins, pic, info);
        CHECK(ins->partition == ins->num_partitions - 1, "the partition is lost");
        if (mb % info->width_mbs < 2 || inspector_mb_at(ins, x - 24, y + 8) < 0) continue;
        inspector_press(ins, x + 8, y + 8);
        inspector_drag(ins, x - 8, y + 8);
        inspector_release(ins, x - 24, y + 8);
        CHECK(ins->mb == mb - 2 && ins->selection.width == 3 && ins->selection.height == 1 && ins->num_partitions == 0,
              "%d, %d x %d", ins->mb, ins->selection.width, ins->selection.height);
        CHECK(!inspector_partition(ins), "a partition of several macroblocks");
    }

    inspector_drag(ins, 8, 8);
    CHECK(ins->mb != 0 || ins->selection.width > 1, "the mouse button is not down");
    inspector_press(ins, -1, 5);
    CHECK(ins->mb == -1 && !inspector_partition(ins), "selected out of the picture");
    inspector_release(ins, 20, 20);
    CHECK(ins->mb == -1, "selected without a press");
    CHECK(inspector_mb_at(ins, ins->crop_left + pic->width_y, ins->crop_top) == -1, "out of the picture");
    CHECK(inspector_mb_at(ins, ins->crop_left + pic->width_y - 1, ins->crop_top + pic->height_y - 1) >= 0, "in the picture");

    /* a highlighted reference only counts for the pictures that have it, but it is not forgotten */
    const Undo264PictureRef elsewhere = { 1 << 20, 0 };
    inspector_highlight_ref(ins, elsewhere);
    CHECK(inspector_active_ref(ins).decode_idx == -1 && same_ref(ins->highlighted_ref, elsewhere), "not a reference");
    for (int i = 0; i < ins->num_used_refs; i++) {
        inspector_highlight_ref(ins, ins->used_refs[i]);
        CHECK(same_ref(inspector_active_ref(ins), ins->used_refs[i]), "used, but not a reference");
    }
    inspector_toggle_ref(ins, ins->highlighted_ref);
    CHECK(inspector_active_ref(ins).decode_idx == -1, "still highlighted");

    /* stays for the next picture */
    click(ins, ins->crop_left + 20, ins->crop_top + 20);
    click(ins, ins->crop_left + 20, ins->crop_top + 20);
}

static void check_stream(const uint8_t *data, size_t size) {
    Undo264Settings settings;
    undo264_default_settings(&settings);
    settings.all_views = settings.dump_info = true;
    Undo264Decoder *dec = undo264_alloc(&settings);
    Inspector ins = { 0 };
    inspector_init(&ins);

    const uint8_t *end = data + size, *nal = undo264_find_start_code(data, end);
    int ret;
    do {
        ret = undo264_decode_nal(dec, nal, end, &nal);
        if (ret != UNDO264_OK && ret != UNDO264_AGAIN) undo264_flush(dec);
        Undo264Picture pic, copy;
        while (undo264_get_frame(dec, &pic) == UNDO264_OK) {
            const Undo264PictureInfo *info = undo264_get_picture_info(dec);
            check_picture(&pic, info);
            copy = pic;
            check_inspector(&ins, &copy, info);
            inspector_set_picture(&ins, NULL, NULL);  // it is only valid until the next one
            CHECK(ins.mb >= 0 && !inspector_partition(&ins) && inspector_mb_at(&ins, 20, 20) == -1, "without a picture");
        }
    } while (ret == UNDO264_OK || ret == UNDO264_AGAIN);
    undo264_free(&dec);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Zoom
 * --------------------------------------------------------------------------------------------------------------- */

static void check_viewport(void) {
    Viewport v = { .fit = true };
    viewport_set_area(&v, (VideoRect) { 100, 50, 800, 600 });
    viewport_set_picture(&v, 1920, 1080, 1);
    VideoRect r = viewport_rect(&v);
    CHECK(r.x == 100 && r.y == 125 && r.width == 800 && r.height == 450, "%d %d %d %d", r.x, r.y, r.width, r.height);

    /* the point under the mouse does not move */
    double x0, y0, x1, y1;
    viewport_to_picture(&v, 400, 300, &x0, &y0);
    viewport_zoom(&v, 3, 400, 300);
    viewport_to_picture(&v, 400, 300, &x1, &y1);
    CHECK(!v.fit && fabs(x0 - x1) < 2 && fabs(y0 - y1) < 2, "%g, %g became %g, %g", x0, y0, x1, y1);
    CHECK(fabs(viewport_scale(&v) - 1.25) < 1e-9, "scale %g", viewport_scale(&v));

    viewport_pan(&v, 125, -250);
    viewport_to_picture(&v, 400, 300, &x0, &y0);
    CHECK(fabs(x1 - x0 - 100) < 2 && fabs(y0 - y1 - 200) < 2, "moved by %g, %g", x0 - x1, y0 - y1);
    viewport_pan(&v, 1e6, 1e6);
    r = viewport_rect(&v);
    CHECK(r.x == 500 && r.y == 350, "the picture is lost: %d, %d", r.x, r.y);
    viewport_zoom(&v, 1e9, 400, 300);
    CHECK(viewport_scale(&v) == 80, "scale %g", viewport_scale(&v));
    viewport_zoom(&v, 0, 400, 300);
    CHECK(viewport_scale(&v) == 0.05, "scale %g", viewport_scale(&v));

    viewport_actual_size(&v);
    r = viewport_rect(&v);
    CHECK(r.width == 1920 && r.height == 1080, "%d x %d", r.width, r.height);
    viewport_set_picture(&v, 1920, 1080, 1);
    CHECK(!v.fit, "the zoom is lost");
    viewport_set_picture(&v, 720, 576, 64.0 / 45);
    CHECK(v.fit, "another picture is not fitted");
    r = viewport_rect(&v);
    CHECK(r.width == 800 && r.height == 450, "%d x %d", r.width, r.height);
    viewport_set_area(&v, (VideoRect) { 0, 0, 0, 0 });
    viewport_rect(&v);
    viewport_to_picture(&v, 0, 0, &x0, &y0);
    CHECK(isfinite(x0) && isfinite(y0), "%g %g", x0, y0);
}


int main(int argc, char *argv[]) {
    if (argc > 1) {
        size_t size;
        uint8_t *data = SDL_LoadFile(argv[1], &size);
        if (!data) return 1;
        check_stream(data, size);
        SDL_free(data);
    } else {
        check_viewport();
        check_stream(stream, sizeof(stream));
        check_stream(mvc_stream, sizeof(mvc_stream));
        CHECK(met.bipred && met.inter_view && met.slice_edges, "the streams do not test everything");
    }
    printf("%s: %ld pictures, partitions", argc > 1 ? argv[1] : "inspector_test", met.pictures);
    for (int w = 0; w < 3; w++) for (int h = 0; h < 3; h++) {
        if (met.partitions[w][h]) printf(" %dx%d: %ld", 4 << w, 4 << h, met.partitions[w][h]);
    }
    printf(", inferred: %ld, bi-predicted: %ld, inter-view: %ld, %d failed checks\n", met.inferred, met.bipred, met.inter_view, failures);
    return failures > 255 ? 255 : failures;
}
