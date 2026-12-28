# ==============================================================================
# undo264 — CMakeLists.txt,
# Generated with AI assistance with Claude Sonnet 5.5
# Inspired by edge264's Makefile
#
# Supported targets:   macOS, Linux, Windows (MinGW-w64), WebAssembly (Emscripten)
# Supported compilers: GNU GCC and LLVM Clang (AppleClang included)
#
# Targets:
#   undo264_lib   the library, libundo264 (public header: include/undo264.h). undo264::undo264 is what other
#                 projects link to, from find_package(undo264) or add_subdirectory()
#   undo264       the command line decoder
#   undo264_viewer  the viewer, see viewer/CMakeLists.txt
#
# Parameters:
#   UNDO264_COMPILER   gcc | clang
#   CMAKE_BUILD_TYPE   Release (default) | Debug | RelWithDebInfo
#   USE_NATIVE_ARCH    ON (default): -march=native, for native builds on macOS/Linux/
#                      Windows only. Cross builds must pass their own -march through
#                      CMAKE_C_FLAGS, as with edge264's CFLAGS.
#   ENABLE_ASAN        OFF (default): AddressSanitizer
#   ENABLE_UBSAN       OFF (default): UndefinedBehaviorSanitizer
#   ENABLE_MSAN        OFF (default): MemorySanitizer (Clang + Linux only, exclusive with ASan)
#   BUILD_SHARED_LIBS  OFF (default): static library. ON: shared library, that only exports the public API
#   BUILD_CLI          ON (default): build the undo264 command line decoder
#   BUILD_TESTS        ON (default): build the unit tests, run them with ctest
#   BUILD_TOOLS        ON (default): also build gen_rgb_video / compare_streams
#                      (these three are OFF by default when undo264 is a subproject)
#   BUILD_VIEWER       OFF (default): build undo264_viewer. Needs SDL3, OpenGL and a C++ compiler, downloads Dear ImGui
#   COPY_MINGW_RUNTIME OFF (default): MinGW only, copy runtime DLLs next to the .exes
#   BUILD_FUZZERS      OFF (default): build the fuzz_decoder target for AFL++. Configure with
#                      -DCMAKE_C_COMPILER=afl-clang-fast -DUNDO264_COMPILER=clang
#                      (fuzzing/build_fuzzers.sh does this for you)
#   FUZZ_ENGINE        -fsanitize=fuzzer (default): link flags of the fuzzing engine
#   BUILD_REPLAY_TARGETS OFF (default): build replay_asan / replay_ubsan / replay_msan (Clang on Linux)
# ==============================================================================

cmake_minimum_required(VERSION 3.20)

# ---- Compiler selection ----------------------------------------------------
set(UNDO264_COMPILER "gcc" CACHE STRING "Compiler to build with: gcc | clang")
set_property(CACHE UNDO264_COMPILER PROPERTY STRINGS gcc clang)

if(NOT UNDO264_COMPILER MATCHES "^(gcc|clang)$")
    message(FATAL_ERROR "UNDO264_COMPILER='${UNDO264_COMPILER}' is invalid. Accepted values: gcc  clang")
endif()

if(NOT CMAKE_C_COMPILER AND NOT DEFINED ENV{CC} AND NOT CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_C_COMPILER ${UNDO264_COMPILER})
endif()

project(undo264
        VERSION 1.0
        DESCRIPTION "A H.264 decoder written in C"
        LANGUAGES C
)

# ---- Compiler check ----------------------------------------------------------
if(MSVC OR NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    message(FATAL_ERROR
            "undo264 requires GCC or Clang (found: ${CMAKE_C_COMPILER_ID}, ${CMAKE_C_COMPILER}). "
            "On Windows, put MinGW-w64's bin folder on the PATH, or pass "
            "-DCMAKE_C_COMPILER=<path to gcc.exe or clang.exe>. "
            "Use a fresh build directory if this one already picked another compiler.")
endif()

# ---- Target OS ---------------------------------------------------------------
if(EMSCRIPTEN)
    set(UNDO264_OS wasm)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    set(UNDO264_OS macos)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(UNDO264_OS linux)
elseif(WIN32)
    set(UNDO264_OS windows)
else()
    message(FATAL_ERROR
            "Unsupported target system '${CMAKE_SYSTEM_NAME}'. "
            "Supported: macOS, Linux, Windows (MinGW), WebAssembly (Emscripten)")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

# is undo264 built for itself, or by another project with add_subdirectory() / FetchContent?
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(UNDO264_TOP_LEVEL ON)
else()
    set(UNDO264_TOP_LEVEL OFF)
endif()

# default to a sane build type if none is given (for makefile/ninja only)
if(UNDO264_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo)
endif()

# ---- User parameters ---------------------------------------------------------
option(USE_NATIVE_ARCH "Optimize for the host CPU (-march=native); native builds only" ON)
option(ENABLE_ASAN  "Build with AddressSanitizer" OFF)
option(ENABLE_UBSAN "Build with UndefinedBehaviorSanitizer" OFF)
option(ENABLE_MSAN  "Build with MemorySanitizer (Clang on Linux only; exclusive with ASan)" OFF)
option(BUILD_SHARED_LIBS "Build undo264 as a shared library instead of a static one" OFF)
option(BUILD_CLI   "Build the undo264 command line decoder" ${UNDO264_TOP_LEVEL})
option(BUILD_TESTS "Build the unit tests (run them with ctest)" ${UNDO264_TOP_LEVEL})
option(BUILD_TOOLS "Build gen_rgb_video / compare_streams helper tools" ${UNDO264_TOP_LEVEL})
option(BUILD_VIEWER "Build the viewer (needs SDL3, OpenGL and a C++ compiler; downloads Dear ImGui)" OFF)
option(COPY_MINGW_RUNTIME "MinGW: copy runtime DLLs next to the executables after building" OFF)
option(BUILD_FUZZERS "Build the fuzz_decoder target for AFL++ (needs afl-clang-fast as the C compiler)" OFF)
option(BUILD_REPLAY_TARGETS "Build replay_asan / replay_ubsan / replay_msan (one sanitizer each; Clang on Linux)" OFF)
# With afl-clang-fast, -fsanitize=fuzzer links AFL++'s own libFuzzer-compatible driver
# (persistent mode), so fuzz_target.c runs unchanged. With plain clang it is libFuzzer.
set(FUZZ_ENGINE "-fsanitize=fuzzer" CACHE STRING
        "Fuzzing engine: -fsanitize=fuzzer (AFL++ via afl-clang-fast, or libFuzzer via clang), or $LIB_FUZZING_ENGINE under OSS-Fuzz/ClusterFuzzLite")


set(UNDO264_SOURCES
        src/undo264.c
        src/intra.c
        src/annexb.c
        src/error.c
        src/ps.c
        src/mb.c
        src/cavlc.c
        src/vlc.c
        src/picture.c
        src/picture_info.c
        src/dequant.c
        src/dpb.c
        src/mvc.c
        src/loopfilter.c
        src/cabac.c
        src/util/dump_info.c
        src/dsp_init.c
        src/log.c
)

# ---- Architecture ------------------------------------------------------------
# flags of the library only, its header does not depend on them
set(_arch_flags "")
set(_arch_defs  "")
if(UNDO264_OS STREQUAL "wasm")
    set(_arch_flags -msimd128 -msse4.2 -mavx2)
    set(_arch_defs  ARCH_X86=1 WASM)
elseif(USE_NATIVE_ARCH AND NOT CMAKE_CROSSCOMPILING)
    include(CheckCCompilerFlag)
    check_c_compiler_flag(-march=native HAVE_MARCH_NATIVE)
    if(HAVE_MARCH_NATIVE)
        set(_arch_flags -march=native)
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|x64")
            set(_arch_defs ARCH_X86=1)
        endif()
    else()
        message(WARNING "USE_NATIVE_ARCH requested but -march=native is unsupported; ignoring")
    endif()
endif()


# ---- Sanitizers --------------------------------------------------------------
set(_san "")
if(ENABLE_ASAN)
    list(APPEND _san address)
endif()
if(ENABLE_UBSAN)
    list(APPEND _san undefined)
endif()
if(ENABLE_MSAN)
    list(APPEND _san memory)
endif()

if(_san AND WIN32 AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
    # MinGW-w64 GCC doesn't ship sanitizer runtimes
    message(WARNING "Sanitizers are not supported with MinGW GCC; ignoring")
    set(_san "")
endif()

if(ENABLE_ASAN AND ENABLE_MSAN)
    message(FATAL_ERROR "ENABLE_ASAN and ENABLE_MSAN are mutually exclusive")
endif()
if(ENABLE_MSAN)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "ENABLE_MSAN needs Clang (use -DUNDO264_COMPILER=clang in a fresh build directory)")
    endif()
    if(NOT UNDO264_OS STREQUAL "linux")
        message(FATAL_ERROR "ENABLE_MSAN is Linux-only (not supported on ${UNDO264_OS})")
    endif()
endif()

list(JOIN _san "," _san_list)
set(_san_flags "")
if(NOT _san_list STREQUAL "")
    set(_san_flags "-fsanitize=${_san_list}")
    if(ENABLE_ASAN)
        list(APPEND _san_flags -fno-omit-frame-pointer -g)   # readable stack traces
    endif()
    if(ENABLE_MSAN)
        list(APPEND _san_flags -fPIE -fno-omit-frame-pointer -g)
    endif()
endif()



# ---- Link flags --------------------------------------------------------------
set(_link_flags "")
if(UNDO264_OS STREQUAL "wasm")
    # strict mode, growable memory, and direct host filesystem access under node
    set(_link_flags -sSTRICT=1 -sALLOW_MEMORY_GROWTH=1 -sNODERAWFS=1)
elseif(MINGW)
    # Link libgcc statically
    set(_link_flags -static-libgcc)
endif()

# libm and pthread (for pthread_once() only, undo264 creates no thread): built in with Emscripten
set(UNDO264_LIBS "")
if(NOT UNDO264_OS STREQUAL "wasm")
    find_package(Threads REQUIRED)
    set(UNDO264_LIBS m Threads::Threads)
endif()


# ---- Target helpers ----------------------------------------------------------
# flags of everything that is built here. All PRIVATE: a project that links to undo264 keeps its own warnings and
# optimization level
function(undo264_set_flags target)
    target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic
            -flax-vector-conversions -Wno-override-init
            $<$<CONFIG:Release>:-O3>
            $<$<CONFIG:Debug>:-O0 -g3>
            ${_san_flags})
    target_link_options(${target} PRIVATE ${_link_flags} ${_san_flags})
endfunction()

# undo264_add_library(<target> [STATIC|SHARED]): one build of the decoder. BUILD_SHARED_LIBS decides if there is no type
function(undo264_add_library target)
    add_library(${target} ${ARGN} ${UNDO264_SOURCES})
    undo264_set_flags(${target})
    target_compile_options(${target} PRIVATE ${_arch_flags})
    target_compile_definitions(${target} PRIVATE ${_arch_defs} UNDO264_BUILDING)
    target_include_directories(${target}
            PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            PRIVATE src)
    target_link_libraries(${target} PRIVATE ${UNDO264_LIBS})

    # only what undo264.h marks with UNDO264_API is exported
    set_target_properties(${target} PROPERTIES C_VISIBILITY_PRESET hidden)
    get_target_property(_type ${target} TYPE)
    if(_type STREQUAL "SHARED_LIBRARY")
        target_compile_definitions(${target} PUBLIC UNDO264_SHARED)
    endif()
endfunction()

# undo264_add_executable(<target> <library> <sources>...): <library> can be "" for the tools that do not decode
function(undo264_add_executable target library)
    add_executable(${target} ${ARGN})
    undo264_set_flags(${target})
    target_link_libraries(${target} PRIVATE ${library})
    undo264_copy_mingw_runtime(${target})
endfunction()

function(undo264_copy_mingw_runtime target)
    if(NOT MINGW OR NOT COPY_MINGW_RUNTIME)
        return()
    endif()
    get_filename_component(_mingw_bin "${CMAKE_C_COMPILER}" DIRECTORY)
    foreach(_dll libwinpthread-1.dll libgcc_s_seh-1.dll libgcc_s_dw2-1.dll libgcc_s_sjlj-1.dll)
        if(EXISTS "${_mingw_bin}/${_dll}")
            add_custom_command(TARGET ${target} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${_mingw_bin}/${_dll}" "$<TARGET_FILE_DIR:${target}>"
                    VERBATIM)
        endif()
    endforeach()
endfunction()


# ---- Library and command line decoder ----------------------------------------
undo264_add_library(undo264_lib)
add_library(undo264::undo264 ALIAS undo264_lib)
set_target_properties(undo264_lib PROPERTIES
        OUTPUT_NAME undo264
        EXPORT_NAME undo264
        VERSION     ${PROJECT_VERSION}
        SOVERSION   ${PROJECT_VERSION_MAJOR})
if(_san_flags)
    # whatever links to an instrumented library needs the sanitizer runtimes
    target_link_options(undo264_lib INTERFACE ${_san_flags})
endif()

if(BUILD_CLI)
    undo264_add_executable(undo264 undo264_lib src/main.c)
endif()


# ---- Unit tests --------------------------------------------------------------
# They test internal functions, which a shared library does not export: they need a static one
if(BUILD_TESTS)
    enable_testing()
    set(_test_lib undo264_lib)
    if(BUILD_SHARED_LIBS)
        undo264_add_library(undo264_test_lib STATIC)
        set(_test_lib undo264_test_lib)
    endif()

    foreach(_test nal_ext_test ps_test picture_info_test pcm_test)
        undo264_add_executable(${_test} ${_test_lib} src/tests/${_test}.c)
        add_test(NAME ${_test} COMMAND ${_test})
    endforeach()
endif()


# ---- Fuzz target -------------------------------------------------------------
if(BUILD_FUZZERS)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "BUILD_FUZZERS needs Clang (use -DCMAKE_C_COMPILER=afl-clang-fast "
                "-DUNDO264_COMPILER=clang in a fresh build directory, or run fuzzing/build_fuzzers.sh).")
    endif()
    # afl-clang-fast instruments every source it compiles, so the library is instrumented too
    separate_arguments(_fuzz_engine UNIX_COMMAND "${FUZZ_ENGINE}")
    undo264_add_executable(fuzz_decoder undo264_lib fuzzing/fuzz_target.c)
    target_include_directories(fuzz_decoder PRIVATE src)
    target_link_libraries(fuzz_decoder PRIVATE ${_fuzz_engine})

    target_compile_options(undo264_lib PRIVATE -UNDEBUG)
endif()

# ---- Replay targets: one executable per sanitizer ----------------------------
# Each variant gets its own instrumented copy of the library, since MSan
# needs every translation unit instrumented (mixing would give false positives).
function(undo264_add_replay_target suffix sanitizer)
    set(_flags -fsanitize=${sanitizer} -fno-omit-frame-pointer -g)

    if(sanitizer STREQUAL "memory")
        list(APPEND _flags -fsanitize-memory-track-origins=2)  # report where uninit values came from
    elseif(sanitizer STREQUAL "undefined")
        list(APPEND _flags -fno-sanitize-recover=undefined)    # abort on the first UB, like ASan/MSan
    endif()

    undo264_add_library(undo264_lib_${suffix} STATIC)
    undo264_add_executable(replay_${suffix} undo264_lib_${suffix} fuzzing/replay_main.c fuzzing/fuzz_target.c)
    target_include_directories(replay_${suffix} PRIVATE src)

    foreach(_target undo264_lib_${suffix} replay_${suffix})
        target_compile_options(${_target} PRIVATE ${_flags} -UNDEBUG)
    endforeach()
    target_link_options(replay_${suffix} PRIVATE ${_flags})
endfunction()

if(BUILD_REPLAY_TARGETS)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "BUILD_REPLAY_TARGETS needs Clang (MSan is Clang-only). "
                "Use -DUNDO264_COMPILER=clang in a fresh build directory.")
    endif()
    if(NOT UNDO264_OS STREQUAL "linux")
        message(FATAL_ERROR "BUILD_REPLAY_TARGETS is Linux-only (MemorySanitizer is not supported on ${UNDO264_OS}).")
    endif()

    undo264_add_replay_target(asan  address)
    undo264_add_replay_target(ubsan undefined)
    undo264_add_replay_target(msan  memory)
endif()


# ---- Optional helper tools ---------------------------------------------------
if(BUILD_TOOLS)
    undo264_add_executable(gen_rgb_video "${UNDO264_LIBS}" src/tests/gen_rgb_video.c)
    undo264_add_executable(compare_streams "" src/tests/streamcomp.c)
endif()


# ---- Viewer ------------------------------------------------------------------
include(GNUInstallDirs)
if(BUILD_VIEWER)
    add_subdirectory(viewer)
endif()


# ---- Install rules -----------------------------------------------------------
include(CMakePackageConfigHelpers)

install(TARGETS undo264_lib EXPORT undo264Targets
        ARCHIVE  DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY  DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME  DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES include/undo264.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

# find_package(undo264), which defines undo264::undo264
set(_package_dir ${CMAKE_INSTALL_LIBDIR}/cmake/undo264)
install(EXPORT undo264Targets NAMESPACE undo264:: DESTINATION ${_package_dir})
configure_package_config_file(cmake/undo264Config.cmake.in ${CMAKE_CURRENT_BINARY_DIR}/undo264Config.cmake
        INSTALL_DESTINATION ${_package_dir})
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/undo264ConfigVersion.cmake
        VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/undo264Config.cmake ${CMAKE_CURRENT_BINARY_DIR}/undo264ConfigVersion.cmake
        DESTINATION ${_package_dir})

# pkg-config. The prefix is relative to the .pc file, as it is only known by cmake --install
file(RELATIVE_PATH UNDO264_PC_PREFIX "/prefix/${CMAKE_INSTALL_LIBDIR}/pkgconfig" "/prefix")
string(REGEX REPLACE "/$" "" UNDO264_PC_PREFIX "${UNDO264_PC_PREFIX}")
if(WIN32 AND BUILD_SHARED_LIBS)
    set(UNDO264_PC_CFLAGS " -DUNDO264_SHARED")
endif()
configure_file(cmake/undo264.pc.in ${CMAKE_CURRENT_BINARY_DIR}/undo264.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/undo264.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

if(BUILD_CLI)
    install(TARGETS undo264 RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    if(UNDO264_OS STREQUAL "wasm")
        # emcc writes undo264.wasm next to the undo264.js glue file
        install(FILES "$<TARGET_FILE_DIR:undo264>/undo264.wasm" DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
endif()


# ---- Configuration summary (cf. `make help` in edge264) ------------------------
if("-march=native" IN_LIST _arch_flags)
    set(_native yes)
else()
    set(_native no)
endif()
if(BUILD_SHARED_LIBS)
    set(_type shared)
else()
    set(_type static)
endif()
message(STATUS "undo264 ${PROJECT_VERSION}: OS=${UNDO264_OS}"
        " compiler=${CMAKE_C_COMPILER_ID} (${CMAKE_C_COMPILER}) [UNDO264_COMPILER=${UNDO264_COMPILER}]"
        " build=${CMAKE_BUILD_TYPE} library=${_type} native=${_native} sanitize='${_san_list}'"
        " cli=${BUILD_CLI} tests=${BUILD_TESTS} tools=${BUILD_TOOLS} viewer=${BUILD_VIEWER}")
