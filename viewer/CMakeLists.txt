# The viewer (BUILD_VIEWER). Included by the CMakeLists.txt of undo264, whose helpers it uses.
#
# Needs SDL3 and OpenGL. Dear ImGui and its C bindings (cimgui) are downloaded by the first configuration; to use a copy that
# is already there, pass -DFETCHCONTENT_SOURCE_DIR_CIMGUI=<directory> (a clone of cimgui with its submodule).
# ImGui is C++, everything that is ours is C.

enable_language(CXX)
find_package(SDL3 REQUIRED CONFIG)
find_package(OpenGL REQUIRED)

# ---- Dear ImGui ----------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(cimgui
        GIT_REPOSITORY https://github.com/cimgui/cimgui.git
        GIT_TAG        bf9b984ef74470996fc6c9a6963d9e988e310101  # 1.92.9bdock
        SOURCE_SUBDIR  not-used)  # its own CMakeLists.txt does not build the backends
FetchContent_MakeAvailable(cimgui)

# the backends are not in cimgui: IMGUI_IMPL_API makes them callable from C, and cimgui_impl.h declares them
add_library(undo264_imgui STATIC
        ${cimgui_SOURCE_DIR}/cimgui.cpp
        ${cimgui_SOURCE_DIR}/imgui/imgui.cpp
        ${cimgui_SOURCE_DIR}/imgui/imgui_demo.cpp
        ${cimgui_SOURCE_DIR}/imgui/imgui_draw.cpp
        ${cimgui_SOURCE_DIR}/imgui/imgui_tables.cpp
        ${cimgui_SOURCE_DIR}/imgui/imgui_widgets.cpp
        ${cimgui_SOURCE_DIR}/imgui/backends/imgui_impl_opengl3.cpp
        ${cimgui_SOURCE_DIR}/imgui/backends/imgui_impl_sdl3.cpp)
target_compile_features(undo264_imgui PRIVATE cxx_std_17)
target_compile_definitions(undo264_imgui
        PUBLIC  CIMGUI_USE_SDL3 CIMGUI_USE_OPENGL3
        PRIVATE IMGUI_DISABLE_OBSOLETE_FUNCTIONS=1 "IMGUI_IMPL_API=extern \"C\"")
target_include_directories(undo264_imgui SYSTEM
        PUBLIC  ${cimgui_SOURCE_DIR}
        PRIVATE ${cimgui_SOURCE_DIR}/imgui ${cimgui_SOURCE_DIR}/imgui/backends)
target_link_libraries(undo264_imgui PUBLIC SDL3::SDL3 PRIVATE ${CMAKE_DL_LIBS})

# ---- Viewer ----------------------------------------------------------------------
# what does not need a window
add_library(undo264_player STATIC
        src/colour.c src/geometry.c src/inspector.c src/macroblocks.c src/player.c src/stream.c src/viewport.c)
undo264_set_flags(undo264_player)
target_include_directories(undo264_player PUBLIC src)
target_link_libraries(undo264_player PUBLIC undo264_lib SDL3::SDL3)
if(NOT WIN32)
    target_link_libraries(undo264_player PUBLIC m)
endif()

undo264_add_executable(undo264_viewer undo264_player
        src/app.c src/gl.c src/gui.c src/gui_help.c src/gui_inspector.c src/main.c src/overlays.c src/shapes.c src/style.c
        src/video_output.c src/widgets.c)
target_link_libraries(undo264_viewer PRIVATE undo264_imgui OpenGL::GL)
set_target_properties(undo264_viewer PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
install(TARGETS undo264_viewer RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(BUILD_TESTS)
    foreach(_test inspector_test player_test)
        undo264_add_executable(${_test} undo264_player tests/${_test}.c)
        target_include_directories(${_test} PRIVATE ${PROJECT_SOURCE_DIR}/src/tests)
        add_test(NAME ${_test} COMMAND ${_test})
    endforeach()
endif()
