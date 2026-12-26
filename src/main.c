//
// Created by gmathix on 3/18/26.
//


#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#include "ps.h"
#include "undo264_internal.h"

#ifdef UNIX
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#endif

#ifdef WIN32
#include <Windows.h>
#endif





static void print_usage(void) {
    fprintf(stderr,
        "Usage: undo264 -i <input> [OPTIONS]\n\n"
        "Options:\n"
        "   -h, --help            print this message and exit\n"
        "   -i, --input <file>    input file to decode\n"
        "   -o, --output <file>   output YUV file to write to (output.yuv by default)\n"
        "   --dump-info <file>    dump stream info to <file>\n"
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


static void dump_picture(Undo264Picture *p, FILE *out) {
    if (!out) return;


    for (int i = 0; i < p->height_y; i++) {
        fwrite(&p->planes[0][i*p->stride_y],   1, p->width_y, out);
    }

    for (int i = 0; i < p->height_c; i++) {
        fwrite(&p->planes[1][i*p->stride_c], 1, p->width_c, out);
    }
    for (int i = 0; i < p->height_c; i++) {
        fwrite(&p->planes[2][i*p->stride_c], 1, p->width_c, out);
    }
}

#define CLI_ERR(message) \
    fprintf(stderr, message); \
    return UNDO264_ERR_INVALID;

static int parse_options(int argc, char *argv[], Undo264Context *ctx, char **in_path, char **out_path, char **info_path) {
    if (argc == 1) {
        print_usage();
        exit(UNDO264_ERR_INVALID);
    }

    bool input_file_specified = false;
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (!strcmp(arg, "--help") || !strcmp(arg, "-h")) {
            print_usage();
            exit(0);
        } else if (!strcmp(arg, "--input") || !strcmp(arg, "-i")) {
            if (++i >= argc) { CLI_ERR("--input needs a value\n") }
            *in_path = argv[i];
            input_file_specified = true;
        } else if (!strcmp(arg, "--output") || !strcmp(arg, "-o")) {
            if (++i >= argc) { CLI_ERR("--output needs a value\n") }
            *out_path = argv[i];
        } else if (!strcmp(arg, "--dump-info")) {
            if (++i >= argc) { CLI_ERR("--dump-info needs a value\n") }
            *info_path = argv[i];
            ctx->settings.dump_info = true;
        } else if (!strcmp(arg, "--all-views")) {
            ctx->settings.all_views = true;
        } else if (!strcmp(arg, "--no-simd")) {
            ctx->settings.simd = UNDO264_SIMD_NONE;
        } else if (!strcmp(arg, "--no-sse")) {
            ctx->settings.simd &= ~UNDO264_SIMD_SSE;
        } else if (!strcmp(arg, "--no-avx2")) {
            ctx->settings.simd &= ~UNDO264_SIMD_AVX2;
        } else if (!strcmp(arg, "--no-deblock")) {
            ctx->settings.deblock = false;
        } else {
            fprintf(stderr, "unrecognized option : %s\n", arg);
            print_usage();
            return UNDO264_ERR_INVALID;
        }
    }

    if (!input_file_specified) {
        CLI_ERR("please specify an input file.\n")
    }

    return 0;
}

//
// static int open_files(Undo264Context *ctx) {
//     FILE *test_input = fopen(ctx->in_path, "rb");
//     if (!test_input) {
//         fprintf(stderr, "input file not found: %s\n", ctx->in_path);
//         return UNDO264_ERR_INTERNAL;
//     }
//     fclose(test_input);
//
//
//     /* input file, uses memory mapping which is platform-specific */
// #if defined(UNIX) && !defined(WASM)
//     int fd = open(ctx->in_path, O_RDONLY);
//     if (fd < 0) {
//         perror("open");
//         return UNDO264_ERR_INTERNAL;
//     }
//     struct stat st;
//     fstat(fd, &st);
//     if (st.st_size == 0) {
//         fprintf(stderr, "Opening input file : file is empty\n");
//         close(fd);
//         return UNDO264_ERR_INTERNAL;
//     }
//     ctx->data_size = st.st_size;
//
//     ctx->data = mmap(NULL, ctx->data_size, PROT_READ, MAP_PRIVATE, fd, 0);
//     close(fd);
//     if (ctx->data == MAP_FAILED) {
//         perror("mmap");
//         return UNDO264_ERR_INTERNAL;
//     }
//     madvise((uint8_t*)ctx->data, ctx->data_size, MADV_SEQUENTIAL);
//     ctx->data_is_mapped = true;
// #elif defined(WIN32)
//     char *lpFileName = ctx->in_path;
//     HANDLE hFile;
//     HANDLE hMap;
//     LPVOID lpBasePtr;
//     LARGE_INTEGER liFileSize;
//
//     /* opening input and output files */
//     hFile = CreateFile(lpFileName, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
//     if (hFile == INVALID_HANDLE_VALUE) {
//         fprintf(stderr, "Opening input file : CreateFile failed with error %d\n", GetLastError());
//         return UNDO264_ERR_INTERNAL;
//     }
//     if (!GetFileSizeEx(hFile, &liFileSize)) {
//         fprintf(stderr, "Opening input file : GetFileSizeEx failed with error %d\n", GetLastError());
//         CloseHandle(hFile);
//         return UNDO264_ERR_INTERNAL;
//     }
//     if (liFileSize.QuadPart == 0) {
//         fprintf(stderr, "Opening input file : file is empty\n");
//         CloseHandle(hFile);
//         return UNDO264_ERR_INTERNAL;
//     }
//
//     hMap = CreateFileMapping(hFile, NULL, PAGE_READONLY, 0, 0, NULL);
//     if (hMap == 0) {
//         fprintf(stderr, "Opening input file : CreateFileMapping failed with error %d\n", GetLastError());
//         CloseHandle(hFile);
//         return UNDO264_ERR_INTERNAL;
//     }
//
//     lpBasePtr = MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
//     if (lpBasePtr == NULL) {
//         fprintf(stderr, "Opening input file : MapViewOfFile failed with error %d\n", GetLastError());
//         CloseHandle(hFile);
//         CloseHandle(hMap);
//         return UNDO264_ERR_INTERNAL;
//     }
//     ctx->data = lpBasePtr;
//     ctx->data_size = (size_t)liFileSize.QuadPart;
//     ctx->lpBasePtr = lpBasePtr;
//     ctx->hMap = hMap;
//     ctx->hFile = hFile;
// #else
//     /* portable fallback (wasm):read the whole file */
//     FILE *f = fopen(ctx->in_path, "rb");
//     if (!f) { perror("fopen"); return UNDO264_ERR_INTERNAL; }
//     fseek(f, 0, SEEK_END);
//     size_t size = ftell(f);
//     fseek(f, 0, SEEK_SET);
//     if (size <= 0) {
//         fprintf(stderr, "Error opening input file: file is empty\n");
//         fclose(f);
//         return UNDO264_ERR_INTERNAL;
//     }
//     ctx->data = malloc(size * sizeof(uint8_t));
//     if (!ctx->data) { perror("malloc"); return UNDO264_ERR_INTERNAL; }
//     if (fread(ctx->data, 1, size, f) != size) {
//         fprintf(stderr, "Error opening input file: read failed\n");
//         free(ctx->data);
//         fclose(f);
//         return UNDO264_ERR_INTERNAL;
//     }
//     fclose(f);
//     ctx->data_size = size;
//     ctx->data_is_mapped = false;
// #endif
//
//
//
//     /* output .yuv file */
//     if (ctx->cli_options->dump_frames) {
//         ctx->out_file = fopen(ctx->out_path, "wb");
//         if (!ctx->out_file) {
//             perror("fopen");
//             return UNDO264_ERR_INTERNAL;
//         }
//         setvbuf(ctx->out_file, NULL, _IOFBF, (size_t)(8 * 1920*1080*1.5)); // 8 frame buffer for HD
//     }
//
//     /* info .json file for viewer */
//     if (ctx->cli_options->dump_info) {
//         ctx->info_out_file = fopen(ctx->info_out_path, "wb");
//         if (!ctx->info_out_file) {
//             perror("fopen");
//             return UNDO264_ERR_INTERNAL;
//         }
//     }
//
//     return 0;
// }


int main(int argc, char *argv[]) {


    Undo264Settings settings;
    undo264_default_settings(&settings);
    settings.all_views = true;
    Undo264Decoder *dec = undo264_alloc(&settings);
    if (!dec) {
        perror("undo264_alloc");
        return UNDO264_ERR_NOMEM;
    }


    char *in_path;
    char *out_path = "output.yuv";
    char *info_path = NULL;
    if (parse_options(argc, argv, (Undo264Context*)dec, &in_path, &out_path, &info_path) != 0) {
        return UNDO264_ERR_INTERNAL;
    }

    FILE *in_file = fopen(in_path, "rb");
    if (!in_file) { perror("fopen"); return 1; }
    fseek(in_file, 0, SEEK_END);
    size_t size = ftell(in_file);
    fseek(in_file, 0, SEEK_SET);

    FILE *out_file = fopen(out_path, "wb");

    /* info .json file for viewer */
    FILE *info_file = NULL;
    if (info_path) {
        info_file = fopen(info_path, "wb");
        if (!info_file) { perror("fopen"); return 1; }
        const char *header = undo264_get_dump_header(dec, NULL);
        if (header) fputs(header, info_file);
    }

    uint8_t *buf = malloc(size);
    fread(buf, 1, size, in_file);
    uint8_t *end = buf + size;

    const uint8_t *nal = undo264_find_start_code(buf, end);
    for (;;) {
        int ret = undo264_decode_nal(dec, nal, end, &nal);
        if (ret == UNDO264_END) undo264_flush(dec);
        else if (ret != UNDO264_OK && ret != UNDO264_AGAIN) {
            fprintf(stderr, "%s\n", undo264_error_message(dec));
            break;
        }

        Undo264FrameInfo info;
        while (undo264_get_next_frame_info(dec, &info) == UNDO264_OK) {
            for (int v = 0; v < info.num_views; v++) {
                Undo264Picture pic;
                undo264_get_frame(dec, &pic);
                dump_picture(&pic, out_file);

                /* the viewer only knows about the base view for now */
                const char *json = undo264_get_picture_dump(dec, NULL);
                if (info_file && json && pic.view_idx == 0) fputs(json, info_file);
            }
        }
        if (ret == UNDO264_END) break;
    }

    if (info_file) fclose(info_file);
    undo264_free(&dec);
    free(buf);




    /*
    int ret = open_files(undo264ctx);
    if (ret != 0) return ret;


    decoder_init(undo264ctx);

    Undo264Status st = decoder_run(undo264ctx);
    if (st != UNDO264_OK) {
        fprintf(stderr, "undo264: %s\n", undo264_error_message(undo264ctx));
        decoder_free(undo264ctx);
        return st;
    }



    long long total_frames_us = get_total_frame_microseconds(undo264ctx->prf);

    size_t total_frames = undo264ctx->prf->total_frames;
    if (total_frames > 0) {
        printf("Done, decoded %lu frames, avg : %.3fms per frame (%.3ffps)\n",
            undo264ctx->prf->total_frames,
            (double)total_frames_us / (double)total_frames / 1000,
            (double)((double)total_frames / ((double)total_frames_us/1000000))
        );
    }


    decoder_free(undo264ctx);
    */


    return 0;
}