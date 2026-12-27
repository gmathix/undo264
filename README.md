# undo264

A H.264 decoder library, command line decoder and viewer, written in C


# Features and Scope
Baseline profile, Main and High profile:
- Single threaded
- CAVLC (Context-Adaptive Variable Length Coding)
- CABAC (Context-Adaptive Binary-Arithmetic Coding)
- I/P/B slices
- Weighted prediction
- 8x8 transforms
- Custom scaling lists
- Deblocking filter
- Memory management control operations (MMCOs)
- Long-term reference pictures
- YUV 4:2:0 and monochrome output

Stereo High and Multiview High profiles (MVC, Annex G):
- Any number of views, with their inter-view dependencies
- Inter-view prediction: reference list initialization and modification
- One DPB per view: POC, reference marking and output order are per view
- `--all-views` decodes every view, the base view going to the output file and the others next to it
  (`out.yuv` -> `out_view1.yuv`, ...). Without it only the base view is decoded, as a decoder that does
  not know about MVC does

Does and will not support :
- MBAFF/PAFF
- Picture field coding
- FMO (multiple slice groups)
- ASO (arbitrary slice ordering)
- Any format other than 4:2:0 or monochrome
- Profiles: CAVLC 4:4:4, High 10-bit, High 4:2:2, High 4:4:4


# Correctness and Testing

Undo264 gives bit-exact output on all official ITU-T conformance bitstreams for Baseline, Main and High profiles
(AVCv1 and FRExt suites), excluding bitstreams that are out of this decoder's scope. The MVC suite decodes with
every view, and its base view is bit-exact on all of its bitstreams but the two interlaced ones.

A script for downloading the AVCv1 (Baseline, Main), FRExt (High) and MVC suites is available in the test/ folder,
as well as an automated script to run those test suites
and compare undo264's output either against given reference decoded files or against FFmpeg's H.264 decoder output,
which is supposed to be bit-exact.

To run the test suites in the test/conformance/ folder :
```shell
chmod +x download_vectors.sh && chmod +x conformance_test.sh
./download_vectors.sh # may take a while to download and extract
./conformance_test.sh --target release AVCv1
./conformance_test.sh --target release FRExt
./conformance_test.sh --target release MVC
```

The MVC package holds no reference at all and FFmpeg only decodes the base view of an MVC stream, so the non-base
views have no reference to be compared with. They are checked by `test/mvc/run_mvc_tests.py`, which builds MVC
streams out of ordinary x264 streams (see `test/mvc/mvc_streams.py`) whose expected per-view output is known,
and covers inter-view prediction, the reference list construction and the reference marking of a non-base view:
```shell
python3 test/mvc/run_mvc_tests.py   # needs ffmpeg with libx264
```

# Robustness

Undo264 is not hardened against malformed or malicious bitstreams, though I'm currently running AFL++ on it,
in order to find bugs and potential vulnerabilities (see **Fuzzing** section below).  
As this is more of an educational project rather than a decoder intended for production, I will not fix everything
the fuzzer finds. Instead, I will fix and document a few vulnerabilities, again, for educational purposes.



# Benchmarks


![benchmarks.png](test/benchmark/benchmarks.png)

*Benchmark computed by medians of 5 runs for each of the 5 bitstreams
(the Forza Horizon 5 trailer in 1080p, re-encoded with different profiles and settings for each set of runs)*

Below is a table with the decoding speeds in FPS shown above :

|                         |  undo264 scalar  | undo264 SSE   | undo264 SSE+AVX2  |  FFmpeg NOASM  |  FFmpeg ASM  |  edge264  |  
|-------------------------|:----------------:|:-------------:|:-----------------:|:--------------:|:------------:|:---------:|
| FH5 Baseline CAVLC      |       58.9       |     82.7      |       85.1        |       90       |    233.4     |   251.3   |  
| FH5 Main CABAC          |       47.5       |     60.8      |       65.3        |      84.6      |    225.2     |    238    |
| FH5 High CABAC          |       49.2       |     62.5      |       65.1        |      88.6      |     233      |   241.3   |
| FH5 High no deblock     |       61.8       |     80.8      |       82.8        |     121.2      |     242      |   259.5   |
| FH5 Baseline no deblock |      114.3       |      140      |       139.7       |     176.4      |     356      |   377.4   |


# Architecture

![architecture_diagram.png](architecture_diagram.png)  
*Diagram describing the architecture of H.264 decoding*

undo264 is a library (`libundo264`) whose public API is `include/undo264.h`. The command line decoder (`src/main.c`), the
fuzz target and the replay targets are programs built on top of it.

The SIMD/scalar functions dispatch is done at runtime, using a DSPContext structure that holds function pointers,
allowing runtime dispatch with CPU features detection.

# Viewer

The viewer plays streams while undo264 decodes them, and has an inspector that shows how each macroblock is coded. It was
rewritten in C; the [first one](#python-viewer), in Python, is still there.

## Player

```shell
cmake --preset viewer              # needs SDL3, OpenGL 3.3 and a C++ compiler. Downloads Dear ImGui
cmake --build --preset viewer -j
build/viewer/undo264_viewer [file.264]
```

It plays raw H.264 streams (Annex B). Files can also be dropped on the window.
The colours follow what the stream says (matrix, range, position of the chroma samples, sample aspect ratio); the primaries
and the transfer function are not converted. If the decoder is too slow for a stream, it is played slower, and the real
speed is shown.

| Key          | Action                      | Key         | Action                  |
|--------------|-----------------------------|-------------|-------------------------|
| Space        | Play / pause                | Ctrl+O      | Open a file             |
| Left / Right | Previous / next frame       | Ctrl+W      | Close it                |
| Home / End   | First / last frame          | F11, Escape | Fullscreen, leave it    |
| V            | MVC: next output            | Ctrl+Q      | Quit                    |
| X            | MVC: swap eyes              | Ctrl+Left / Right | MVC: shift between the views |

MVC streams have several outputs, in the menu View > MVC output:
- **Base view**: in 2D. The other views are not decoded, which is about twice as fast.
- **Row-interleaved**: for passive 3D monitors, one row of the screen out of two for each eye. Only in fullscreen and at the
  native resolution of the screen, otherwise the rows would not match those of the screen. If the depth looks inverted, swap the
  eyes: the stream does not tell which eye the base view is for, and it depends on the monitor too.
- **Blend of both views**: their average, to check how they are aligned without glasses.

If everything is seen double, the views have to be shifted (Ctrl+Right, or the slider of the menu): what is at the same place in
both views is seen at the distance of the screen. 3D films do not need it, but most of the MVC conformance streams do: they were
shot with parallel cameras that are far apart. The blend shows when an object is aligned. In `MVCDS1` to `MVCDS3` the cameras
are too far apart for a comfortable 3D picture with any shift, `MVCRP_1` to `MVCRP_6` are better (about 10 to 20 px).

When a stream has more than two views, the base view is shown with the one whose `view_id` is the closest.

The look (colours, sizes, font) is all in `viewer/src/style.c`, with three themes (View > Theme).

## Inspector

I opens it, at any time and even while playing. Nothing has to be dumped to a file first.

- **Stream info**: the SPS, the PPS, the frame header and the slice headers of the frame, then its reference pictures: the DPB and
  the lists L0 / L1, numbered in decoding order. Click a reference to highlight the blocks that are predicted from it, double-click
  to see its header and go to it (a button then goes back to the frame you came from).
- **Macroblock**: type, QP, CBP, the partitions (click one), and its intra modes or its motion vectors, in quarter-pel and in pixels.
  The boxes under it highlight macroblocks by type over the whole frame.
- **Over the picture**: macroblock grid, slice boundaries and motion vectors, red for L0 and blue for L1. The slider shortens the
  longest vectors. What is selected always shows its vectors, and the directions of its intra modes in green.
- **MVC**: any view can be inspected, choose it at the top of the stream info. The blocks that are predicted from another view
  show it as their reference ("view 0").

| Key               | Action                                    | Mouse                   | Action                         |
|-------------------|-------------------------------------------|-------------------------|--------------------------------|
| I                 | Open or close the inspector               | Click                   | Select a macroblock            |
| G / S / M         | Grid / slices / motion vectors            | Click again             | Select one of its partitions   |
| Shift+Left, Right | Held: see the L0 / L1 reference in place  | Drag                    | Select several macroblocks     |
| F / 1             | Fit to the window / actual size           | Ctrl+wheel              | Zoom                           |
| Up / Down         | Scroll                                    | Wheel, middle drag      | Move the picture               |
| Ctrl+1, 2         | Show or hide each panel                   |                         |                                |
| Escape            | Clear the selection                       | F1                      | All the controls               |

The inspector is not shown in fullscreen. The panels can be moved; their layout and the theme are saved from one run to the next.

## Python viewer

A viewer app written by Claude Sonnet 5.5 in Python lets you inspect H.264 stream within this decoder's scope
in an intuitive UI.
Below is a screenshot of the app in use with numbered callouts explaining how to use the app.  
![viewer/viewer_screenshot.png](viewer/viewer_screenshot.png)
1. **Viewport with a selected macroblock**: clicking selects a macroblock and Ctrl+wheel and middle-drag zoom and pan.
2. **Motion Vectors**: red for MVs pointing to L0 (past) and blue for L1 (future). Can be toggled with M or the button
   in the top toolbar.
3. **Top toolbar**: Fit frame to the viewport (F), 1:1 frame ratio (1), draw MB grid (G), draw Slice boundaries (S),
   and the MV length slider.
4. **Stream Info tree (left dock)**: the SPS (Sequence Parameter Set), PPS (Picture Parameter Set), Frame Header and Slice Headers
   of the current frame
5. **Decoder Picture Buffer (DPB) table (left dock)**: pictures are numbered using their decoded index. Click a reference
   to highlight the blocks in the current frame that use it, double-click to open its header and jump to it.
6. **Macroblock Inspector (right dock)**: type, QP, CBP, the partition map (click a partition) for both Intra and Inter
   macroblocks, and the motion vectors in quarter-pel and pixels.
7. **Macroblock filters (right dock)**: they highlight macroblocks by type across the frame.
8. **Transport bar**: with Play, Step, the slider, and return to the active frame after jumping to a
   reference frame.
9. **Window menu**: to hide or reopen any dock.

When an Inter macroblock is selected, Shift+Left peeks to the L0 reference block that it uses, by temporarily replacing the
active frame with the reference frame. Shift+Right does the same for L1.
More key controls are detailed in the Help>Controls dialog.


In order to run the app, a H.264 bitstream has to be decoded with undo264 using the ```--dump-info <out>.json``` option,
that dumps the stream info necessary to the viewer.  
Then, run:
```shell
pip install -r viewer/requirements.txt
python3 viewer/viewer.py
```

One warning: the app indexes all frames in the video file before playing it, which is why I recommend you to use
short videos (no more than a few minutes) to save you memory, otherwise you will get a very large .json info file,
and the viewer will consume a lot of memory.


# Building

**Requirements:** CMake ≥ 3.20 and a C11 compiler, either GCC or Clang (AppleClang included). MSVC is not supported.
The build generator is Unix Makefiles on macOS/Linux and Ninja on Windows (the presets pick it for you).

**Supported targets:** macOS, Linux, Windows (MinGW-w64) and WebAssembly (Emscripten).

### Quick start

```shell
cmake --preset release
cmake --build --preset release -j $(nproc)
cmake --install build/release --prefix /usr/local
undo264 -i <input.264> -o <output.yuv>
```
See ```undo264 --help``` to view command-line options.

## Presets

| Preset            | Platform | Build type       | Purpose                                                              |
|-------------------|----------|------------------|----------------------------------------------------------------------|
| `release`         | Unix     | Release (`-O3`)  | Normal use                                                           |
| `viewer`          | Unix     | Release (`-O3`)  | `release` with the viewer                                            |
| `debug`           | Unix     | Debug (`-O0 -g3`)| Development and debugging                                            |
| `debug_sanitize`  | Unix     | Debug            | Bug hunting with sanitizers: ASan + UBSan by default (much slower)   |
| `replay_targets`  | Linux    | Debug            | Builds `replay_asan`, `replay_ubsan` and `replay_msan` with Clang    |
| `win-release`     | Windows  | Release (`-O3`)  | Normal use with MinGW GCC/Clang, copies the runtime DLLs             |
| `win-debug`       | Windows  | Debug            | Development with MinGW GCC/Clang, copies the runtime DLLs            |

Build presets with the same names exist for `release`, `viewer`, `debug`, `debug_sanitize`, `replay_targets`, `win-release` and `win-debug`.
`ctest --preset <name>` runs the unit tests with any of them but `replay_targets`.

The `release` and `win-release` presets use `-march=native`, so the binary is tuned to the machine that built it and may crash
with an illegal instruction on older CPUs. Don't build on one machine and run the binary on another.

## Without presets

```shell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Add `-G Ninja` to the configure command if you prefer Ninja over Make. If `CMAKE_BUILD_TYPE` is not given,
single-config generators default to `Release`.

## Options

Pass with `-D<option>=<value>` at configure time.

| Option                 | Default   | Effect                                                                                                                                                                                                                     |
|------------------------|-----------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `UNDO264_COMPILER`     | `gcc`     | `gcc` or `clang`. Ignored if you set `CMAKE_C_COMPILER`, the `CC` environment variable or a toolchain file.                                                                                                                |
| `CMAKE_BUILD_TYPE`     | `Release` | `Release`, `Debug` or `RelWithDebInfo`.                                                                                                                                                                                    |
| `BUILD_SHARED_LIBS`    | `OFF`     | Builds `libundo264` as a shared library instead of a static one. It only exports the functions of `undo264.h`.                                                                                                             |
| `BUILD_CLI`            | `ON` \*   | Builds the `undo264` command line decoder.                                                                                                                                                                                 |
| `BUILD_TESTS`          | `ON` \*   | Builds the unit tests, run them with `ctest`.                                                                                                                                                                              |
| `USE_NATIVE_ARCH`      | `ON`      | Adds `-march=native` (native builds on macOS/Linux/Windows only). SIMD is currently x86-only, other architectures build and run using the plain C paths. For cross builds, pass your own `-march` through `CMAKE_C_FLAGS`. |
| `ENABLE_ASAN`          | `OFF`     | Builds with AddressSanitizer. Cannot be combined with `ENABLE_MSAN`.                                                                                                                                                       |
| `ENABLE_UBSAN`         | `OFF`     | Builds with UndefinedBehaviorSanitizer.                                                                                                                                                                                    |
| `ENABLE_MSAN`          | `OFF`     | Builds with MemorySanitizer. Requires Clang on Linux.                                                                                                                                                                      |
| `BUILD_VIEWER`         | `OFF`     | Builds `undo264_viewer`, see [Viewer](#viewer). Needs SDL3, OpenGL and a C++ compiler, and downloads Dear ImGui (cimgui) at the first configuration, unless `FETCHCONTENT_SOURCE_DIR_CIMGUI` is the directory of a copy.             |
| `BUILD_TOOLS`          | `ON` \*   | Builds the `gen_rgb_video` and `compare_streams` helper tools.                                                                                                                                                             |
| `COPY_MINGW_RUNTIME`   | `OFF`     | MinGW only: copies the runtime DLLs next to the executables after building.                                                                                                                                                |
| `BUILD_FUZZERS`        | `OFF`     | Builds the `fuzz_decoder` AFL++ target (needs `afl-clang-fast` as the C compiler). See [Fuzzing](#fuzzing).                                                                                                                |
| `FUZZ_ENGINE`          | `-fsanitize=fuzzer` | Fuzzing engine flags. With `afl-clang-fast` this links AFL++'s libFuzzer-compatible driver; also accepts `$LIB_FUZZING_ENGINE` under OSS-Fuzz/ClusterFuzzLite.                                                             |
| `BUILD_REPLAY_TARGETS` | `OFF`     | Builds `replay_asan`, `replay_ubsan` and `replay_msan`, to replay crashes found by the fuzzers (needs Clang on Linux).                                                                                                     |

\* `OFF` when undo264 is a subproject of another CMake project.

Notes:
- Logging is not a build option, it is chosen at runtime: see [Logging](#logging).
- Sanitizers are ignored with a warning on MinGW GCC, which doesn't ship sanitizer runtimes.
- Options are cached in the build directory. When switching sanitizers or compilers, use a fresh build directory
  or add `--fresh` to the configure command (CMake ≥ 3.24).

### Building with sanitizers

The `debug_sanitize` preset enables ASan + UBSan. Choose other combinations with the `ENABLE_*` options:

```shell
# default: ASan + UBSan
cmake --preset debug_sanitize
cmake --build --preset debug_sanitize -j

# UBSan only
cmake --preset debug_sanitize --fresh -DENABLE_ASAN=OFF

# MSan only (Clang on Linux, ASan must be off)
cmake --preset debug_sanitize --fresh -DENABLE_ASAN=OFF -DENABLE_UBSAN=OFF \
      -DENABLE_MSAN=ON -DUNDO264_COMPILER=clang
```

MSan requires every translation unit to be instrumented, otherwise it reports false positives.

### Replay targets

The replay targets exist only to replay crashes found by the fuzzers. Each one is a separate executable with its own
instrumented copy of the decoder:

```shell
cmake --preset replay_targets
cmake --build --preset replay_targets -j
```

### WebAssembly

```shell
emcmake cmake -B build-wasm -DCMAKE_BUILD_TYPE=Release
cmake --build build-wasm -j
```

This produces `libundo264.a`, and `undo264.js` and `undo264.wasm` (built with `-msimd128`), which run under Node with direct host
filesystem access (`NODERAWFS`).

### Windows

```shell
cmake --preset win-release
cmake --build --preset win-release
```

Put MinGW-w64's `bin` folder on the `PATH`, or pass `-DCMAKE_C_COMPILER=<path to gcc.exe or clang.exe>`.
Use a fresh build directory if it already picked another compiler.

## Installing

```shell
cmake --install build/release --prefix /usr/local
```

This installs the `undo264` executable, the library, its header `undo264.h`, and the files that let CMake and pkg-config
find it.


# Using undo264 as a library

The whole API is in [include/undo264.h](include/undo264.h), which documents every function. The decoder is fed one NAL unit
at a time from a buffer that holds an Annex B stream, and gives decoded frames back in output order:

```c
#include <undo264.h>

Undo264Settings settings;
undo264_default_settings(&settings);
settings.all_views = true;                           // MVC: decode the non-base views too
Undo264Decoder *dec = undo264_alloc(&settings);

const uint8_t *nal = undo264_find_start_code(buf, end);
int ret;
do {
    ret = undo264_decode_nal(dec, nal, end, &nal);
    if (ret == UNDO264_END) undo264_flush(dec);      // end of the stream: output what is left in the DPB

    Undo264FrameInfo info;
    while (undo264_get_next_frame_info(dec, &info) == UNDO264_OK) {
        for (int v = 0; v < info.num_views; v++) {   // one picture per view, 1 for a stream that is not MVC
            Undo264Picture pic;
            undo264_get_frame(dec, &pic);
            // pic.planes[0..2], pic.stride_y, pic.width_y ... valid until the next frame is fetched
        }
    }
} while (ret == UNDO264_OK || ret == UNDO264_AGAIN); // AGAIN: nal did not move, it is decoded by the next call

if (ret != UNDO264_END) fprintf(stderr, "%s\n", undo264_error_message(dec));
undo264_free(&dec);
```

- There is no global mutable state: several decoders can run at the same time in different threads.
- `undo264_reset()` gets a decoder ready for another position of the stream, or recovers from an error.
- `info.vui` tells how the frames are meant to be displayed: frame rate, sample aspect ratio, colour matrix and range.
- With `settings.dump_info` or `undo264_set_dump_info()`, `undo264_get_picture_info()` tells how each picture was coded:
  parameter sets, slice headers, DPB, and arrays with the type, QP, prediction modes, motion vectors and references of the
  macroblocks. `undo264_get_picture_dump()` returns the same in JSON, which is what the Python viewer uses.

`src/main.c` is a complete example: the command line decoder only uses this API.

### Linking

With CMake, once undo264 is installed:
```cmake
find_package(undo264 REQUIRED)
target_link_libraries(my_app PRIVATE undo264::undo264)
```
or from its sources, `undo264` being the directory of this repository (only the library is built by default):
```cmake
add_subdirectory(undo264)
target_link_libraries(my_app PRIVATE undo264::undo264)
```
Without CMake (`--static` is only needed with the static library, which is the default):
```shell
gcc my_app.c $(pkg-config --cflags --libs --static undo264) -o my_app
```

### Logging

The library prints nothing by default: errors are reported by the status codes and `undo264_error_message()`.
Each decoder has its own verbosity, which does not depend on how undo264 was built:

| `settings.verbosity`    | `undo264` option | What is logged                                                                             |
|-------------------------|------------------|--------------------------------------------------------------------------------------------|
| `UNDO264_LOG_QUIET` (0) | `-v 0` (default) | Nothing                                                                                    |
| `UNDO264_LOG_INFO` (1)  | `-v 1`           | Errors, warnings, and one line per parameter set, slice and picture                        |
| `UNDO264_LOG_DEBUG` (2) | `-v 2`           | Also the NAL units, the content of the parameter sets and slice headers, the reference lists and their modifications, the MMCOs, and the DPB, output and MVC operations |

Messages go to stderr, prefixed with the address of their decoder, or to `settings.log_callback` if it is set:
```c
static void my_log(void *opaque, int level, const char *message) { /* one line, without a newline at the end */ }

settings.verbosity    = UNDO264_LOG_DEBUG;
settings.log_callback = my_log;
settings.log_opaque   = my_data;
```
Macroblocks are not logged, the picture info and the viewer are made for them.



# Fuzzing

There are numerous ways to fuzz video decoding software like undo264, so feel free to run your own fuzzing setup on it if you want to.
Still, I wrote fuzzing workflow scripts using AI to automate building and running the fuzz targets with [AFL++](https://github.com/AFLplusplus/AFLplusplus),
as well as automatically generate bug category reports to make it easier to sort, replay, and fix bugs.

Example commands given below should be run in the fuzzing/ directory.

## Building fuzzers

**Requirements:** AFL++ built with LLVM mode (`afl-clang-fast` and `afl-fuzz` on your PATH), plus `llvm-symbolizer`
for readable crash stack traces.

The fuzz target is a standard `LLVMFuzzerTestOneInput` function (`fuzz_target.c`) that uses the library like the command
line decoder does. The scripts only build the library and this target. `afl-clang-fast` links AFL++'s own
libFuzzer-compatible driver (when it sees `-fsanitize=fuzzer`), so the same target runs in AFL++ persistent mode with no change.

Two kinds of executables are built, in `build/afl/`:
- `O3-address+undefined`: ASan + UBSan, slow but finds memory bugs and undefined behavior
- `O3-none`: no sanitizer, fast, finds crashes and hangs

```bash
./build_fuzzers.sh                      # builds both
./build_fuzzers.sh -s address+undefined # builds only the sanitizer one
```
Options: `-o` optimisation levels (default `3`), `-s` sanitizer variants (default `"address+undefined none"`; a variant is
`none` or any of `address`, `undefined`, `memory` joined with `+`), `-D VAR=VAL` extra CMake definition.

## Making seed corpora

Although you can use any set of H.264 videos you want to fuzz undo264, I recommend to use the AVCv1 and FRExt
conformance suites, because they have very good coverage (this is the point of the suites).  
The make_seed_corpus.sh script can search for H.264 bitstreams in given directories, and group them into a given
output seed directory. It discards unsupported videos, because undo264 almost immediately exits with them,
before decoding any slice. Therefore they are pointless to fuzz with, because it would consume precious fuzzing time.

Example command to make a seed corpus from AVCv1 and FRExt, assuming they have been downloaded and extracted with the
script test/conformance/download_vectors.sh :
```bash
./make_seed_corpus.sh seeds/ ../test/conformance/AVCv1 ../test/conformance/FRExt
```

## Running fuzzers

### With fuzzing script

The run_fuzz.sh script operates as follows :
1. Builds the fuzz targets (skip with `-n`)
2. Starts several `afl-fuzz` processes sharing one output directory: the first one is the main instance (`-M`),
   the others are secondary instances (`-S`). They use the executables in turn, so the sanitizer build is the main instance
   and the fast build runs alongside it. AFL++ saves crashes and hangs and keeps going, so the run is continuous
3. When the run ends, replays every crash and hang with the ASan build and extracts its stack trace
4. Groups them by stack trace and saves the results to report.md

Example run :
```bash
./run_fuzz.sh -j 4 -S seeds -N AVCv1
```
- ```-j 4```: run 4 `afl-fuzz` processes
- ```-S seeds/```: input seeds directory
- ```-N AVCv1```: run name. Re-using a name resumes that run (same queue) instead of starting a new one
- ```-t SEC```: optional, stop after SEC seconds. By default (`-t 0`) it runs until Ctrl-C, then triage starts
- ```-R```: triage only. Regenerates the report of the latest run (or of the run given with `-N`), even while it is still fuzzing

Other options: `-o` optimisation levels, `-s` sanitizer variants (the first one is the main instance), `-n` do not build.
`MAX_LEN` (default 65536 bytes) and `TIMEOUT_MS` (default 2000 ms, slower inputs count as hangs) can be set as environment variables.

Results are in `findings/<run name>/`:
- ```main/, s2/, s3/, ...```: one AFL++ output directory per instance, each with `queue/`, `crashes/` and `hangs/`
- ```main.log, s2.log, ...```: output of each `afl-fuzz` process
- ```report.md```: crashes grouped by stack trace, with the smallest input of each group
- ```triage/```: one replay log per crash, and one `.stack` file per group

For best performance on Linux, run `echo core | sudo tee /proc/sys/kernel/core_pattern` once.
The script sets the AFL++ variables that let it start without it, but crash handling is faster this way.

### Manually

Each executable is a normal AFL++ target: run it with `afl-fuzz`, e.g.
```bash
AFL_AUTORESUME=1 ASAN_OPTIONS=abort_on_error=1:detect_leaks=0:symbolize=0 \
afl-fuzz -i seeds/ -o findings/manual -m none -t 2000+ -G 65536 \
        -x fuzz_decoder.dict \
        -- ../build/afl/O3-address+undefined/fuzz_decoder
```
- ```-i seeds/```: seed video directory
- ```-o findings/manual```: output directory (queue, crashes and hangs)
- ```-m none```: no memory limit (ASan needs this)
- ```-t 2000+```: per-input time limit in ms before calling a hang (the `+` skips slow seeds instead of aborting)
- ```-G 65536```: maximum input size in bytes
- ```-x```: optional, dictionary of "magic values". Recommended if fuzzing without a starting seed corpus
- ```-M main``` / ```-S name```: add one of these, with a different name for each process, to run several in parallel

Replay a crash with the same executable: `../build/afl/O3-address+undefined/fuzz_decoder findings/manual/default/crashes/id:000000,...`

The available fuzz_decoder.dict dictionary contains start codes, NAL unit types, delimiters, etc.


# License
MIT, see LICENSE file for details.
