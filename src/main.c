//
// Created by gmathix on 3/18/26.
//

/* undo264 command line: decodes a file with the public API, and nothing else (undo264.h is the only header needed).
 * Exit code: 0, or the Undo264Status of what went wrong */


#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#include "undo264.h"


#define OUTPUT_BUFFER_SIZE (8 * 1920*1080 * 3/2) // 8 HD frames


typedef struct Options {
    const char *in_path;
    const char *out_path;
    const char *info_path;
    bool monochrome;
    bool no_output;
} Options ;

typedef struct Outputs {
    const Options *opt;
    FILE *views[UNDO264_MAX_VIEWS]; // opened when the first picture of the view comes out
    FILE *info;
    bool failed;
} Outputs ;



static void print_usage(FILE *out) {
    fprintf(out,
        "Usage: undo264 -i <input> [OPTIONS]\n\n"
        "Options:\n"
        "   -h, --help            print this message and exit\n"
        "   -i, --input <file>    input file to decode\n"
        "   -o, --output <file>   output YUV file to write to (output.yuv by default)\n"
        "   -v, --verbosity <n>   what is logged to stderr. 0: only the error that stops the decoder (default),\n"
        "                         1: warnings, parameter sets, slices and pictures,\n"
        "                         2: also headers, reference lists, and DPB, output and MVC operations\n"
        "   --dump-info <file>    dump stream info to <file>, for the viewer\n"
        "   --all-views           MVC: decode all the views. The base view goes to the output file,\n"
        "                         the others to files next to it (out.yuv -> out_view1.yuv, ...).\n"
        "                         Without it only the base view is decoded\n"
        "   --monochrome          dump in grayscale format\n"
        "   --no-simd             disable all SIMD functions\n"
        "   --no-sse              disable SSE SIMD functions\n"
        "   --no-avx2             disable AVX2 SIMD functions\n"
        "   --no-output           don't write to an output file (use when benchmarking)\n"
        "   --no-deblock          disable in-loop deblocking filter\n"
    );
}


/* exits on --help and on invalid options */
static void parse_options(int argc, char *argv[], Options *opt, Undo264Settings *settings) {
    *opt = (Options) { .out_path = "output.yuv" };

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];

        /* options with a value */
        const char **path = NULL;
        bool verbosity = false;
        if      (!strcmp(arg, "--input")     || !strcmp(arg, "-i")) path = &opt->in_path;
        else if (!strcmp(arg, "--output")    || !strcmp(arg, "-o")) path = &opt->out_path;
        else if (!strcmp(arg, "--dump-info"))                       path = &opt->info_path;
        else if (!strcmp(arg, "--verbosity") || !strcmp(arg, "-v")) verbosity = true;

        if (path || verbosity) {
            if (++i >= argc) {
                fprintf(stderr, "%s needs a value\n", arg);
                exit(UNDO264_ERR_INVALID);
            }
            if (path) {
                *path = argv[i];
            } else if (argv[i][0] >= '0' && argv[i][0] <= '2' && argv[i][1] == '\0') {
                settings->verbosity = argv[i][0] - '0';
            } else {
                fprintf(stderr, "%s must be 0, 1 or 2\n", arg);
                exit(UNDO264_ERR_INVALID);
            }
            continue;
        }

        if (!strcmp(arg, "--help") || !strcmp(arg, "-h")) {
            print_usage(stdout);
            exit(0);
        }
        else if (!strcmp(arg, "--all-views"))  settings->all_views = true;
        else if (!strcmp(arg, "--no-deblock")) settings->deblock = false;
        else if (!strcmp(arg, "--no-simd"))    settings->simd = UNDO264_SIMD_NONE;
        else if (!strcmp(arg, "--no-sse"))     settings->simd &= ~UNDO264_SIMD_SSE;
        else if (!strcmp(arg, "--no-avx2"))    settings->simd &= ~UNDO264_SIMD_AVX2;
        else if (!strcmp(arg, "--monochrome")) opt->monochrome = true;
        else if (!strcmp(arg, "--no-output"))  opt->no_output = true;
        else {
            fprintf(stderr, "unrecognized option: %s\n\n", arg);
            print_usage(stderr);
            exit(UNDO264_ERR_INVALID);
        }
    }

    if (!opt->in_path) {
        if (argc > 1) fprintf(stderr, "please specify an input file\n\n");
        print_usage(stderr);
        exit(UNDO264_ERR_INVALID);
    }
    settings->dump_info = opt->info_path != NULL;
}


/* the whole file in memory, NULL (and a message) if it can not be read */
static uint8_t *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return NULL;
    }

    uint8_t *buf = NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (len <= 0) {
        fprintf(stderr, "%s: %s\n", path, len == 0 ? "empty file" : "can not get the size of the file");
    } else if (!(buf = malloc(len))) {
        perror("malloc");
    } else if (fread(buf, 1, len, f) != (size_t)len) {
        fprintf(stderr, "%s: read failed\n", path);
        free(buf);
        buf = NULL;
    }
    fclose(f);

    *size = buf ? (size_t)len : 0;
    return buf;
}


static FILE *open_output(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) perror(path);
    else    setvbuf(f, NULL, _IOFBF, OUTPUT_BUFFER_SIZE);
    return f;
}

/* the base view goes to the output file, the others to files next to it named after their view order index:
 * out.yuv -> out_view1.yuv, out_view2.yuv ... */
static FILE *open_view(const char *out_path, int view_idx) {
    if (view_idx == 0) return open_output(out_path);

    /* the suffix goes before the extension of the file name, if it has one */
    const char *name = out_path;
    for (const char *c = out_path; *c; c++) {
        if (*c == '/' || *c == '\\') name = c + 1;
    }
    const char *ext = strrchr(name, '.');
    size_t len  = strlen(out_path);
    size_t stem = ext && ext != name ? (size_t)(ext - out_path) : len;

    char *path = malloc(len + 32);
    if (!path) {
        perror("malloc");
        return NULL;
    }
    snprintf(path, len + 32, "%.*s_view%d%s", (int)stem, out_path, view_idx, out_path + stem);
    FILE *f = open_output(path);
    free(path);
    return f;
}


static bool write_plane(const uint8_t *plane, int stride, int width, int height, FILE *out) {
    for (int y = 0; y < height; y++) {
        if (fwrite(plane + (size_t)y * stride, 1, width, out) != (size_t)width) return false;
    }
    return true;
}

static void write_picture(Outputs *out, const Undo264Picture *pic) {
    if (out->opt->no_output || out->failed) return;

    FILE **f = &out->views[pic->view_idx];
    if (!*f && !(*f = open_view(out->opt->out_path, pic->view_idx))) {
        out->failed = true;
        return;
    }

    bool ok = write_plane(pic->planes[0], pic->stride_y, pic->width_y, pic->height_y, *f);
    for (int c = 1; c < 3 && ok && !out->opt->monochrome; c++) {
        ok = write_plane(pic->planes[c], pic->stride_c, pic->width_c, pic->height_c, *f);
    }
    if (!ok) {
        perror("writing the output");
        out->failed = true;
    }
}

/* every frame that is ready */
static void write_frames(Outputs *out, Undo264Decoder *dec) {
    Undo264FrameInfo info;
    while (undo264_get_next_frame_info(dec, &info) == UNDO264_OK) {
        for (int v = 0; v < info.num_views; v++) {
            Undo264Picture pic;
            if (undo264_get_frame(dec, &pic) != UNDO264_OK) return;
            write_picture(out, &pic);

            /* the viewer only knows about the base view for now */
            const char *json = pic.view_idx == 0 ? undo264_get_picture_dump(dec, NULL) : NULL;
            if (out->info && json) fputs(json, out->info);
        }
    }
}

static bool close_output(FILE *f) {
    if (!f) return true;
    bool ok = !ferror(f);
    if (fclose(f) != 0) ok = false; // the end of the file is only written there
    if (!ok) fprintf(stderr, "could not write all of the output\n");
    return ok;
}


int main(int argc, char *argv[]) {
    Options opt;
    Undo264Settings settings;
    undo264_default_settings(&settings);
    parse_options(argc, argv, &opt, &settings);

    size_t size;
    uint8_t *buf = read_file(opt.in_path, &size);
    if (!buf) return UNDO264_ERR_INVALID;

    Undo264Decoder *dec = undo264_alloc(&settings);
    if (!dec) {
        fprintf(stderr, "undo264: out of memory\n");
        free(buf);
        return UNDO264_ERR_NOMEM;
    }

    Outputs out = { .opt = &opt };

    /* the output file is there even if no picture comes out */
    if (!opt.no_output && !(out.views[0] = open_view(opt.out_path, 0))) out.failed = true;

    /* info .json file for viewer */
    if (opt.info_path) {
        const char *header = undo264_get_dump_header(dec, NULL);
        out.info = open_output(opt.info_path);
        if (out.info && header) fputs(header, out.info);
        else                    out.failed = true;
    }


    int ret = UNDO264_OK;
    const uint8_t *end = buf + size;
    const uint8_t *nal = undo264_find_start_code(buf, end);

    while (!out.failed && (ret == UNDO264_OK || ret == UNDO264_AGAIN)) {
        ret = undo264_decode_nal(dec, nal, end, &nal);
        write_frames(&out, dec);
    }

    /* the end of the stream, or an error: the pictures that were decoded before it are still good */
    if (ret != UNDO264_END && !out.failed) {
        fprintf(stderr, "undo264: %s\n", undo264_error_message(dec));
    }
    undo264_flush(dec);
    write_frames(&out, dec);

    for (int i = 0; i < UNDO264_MAX_VIEWS; i++) {
        if (!close_output(out.views[i])) out.failed = true;
    }
    if (!close_output(out.info)) out.failed = true;

    undo264_free(&dec);
    free(buf);

    if (out.failed) return UNDO264_ERR_INVALID;
    return ret == UNDO264_END ? 0 : ret;
}
