cmake_minimum_required(VERSION 3.20)
project(ETS2_MultimediaPlugin LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
    message(FATAL_ERROR "This plugin targets Windows (ETS2 x64 DirectX 11).")
endif()

include(FetchContent)

# MinHook
FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG        v1.3.3
)
FetchContent_MakeAvailable(minhook)

set(MINHOOK_SOURCES
    ${minhook_SOURCE_DIR}/src/buffer.c
    ${minhook_SOURCE_DIR}/src/hook.c
    ${minhook_SOURCE_DIR}/src/trampoline.c
    ${minhook_SOURCE_DIR}/src/hde/hde64.c
)

# Dear ImGui
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.91.5
)
FetchContent_MakeAvailable(imgui)

set(IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
)

add_library(ETS2_MultimediaPlugin SHARED
    src/dllmain.cpp
    src/prism/pattern_scanner.cpp
    src/prism/prism_hooks.cpp
    src/dx11/dx11_hook.cpp
    src/sources/window_source.cpp
    src/ui/multimedia_overlay.cpp
    ${MINHOOK_SOURCES}
    ${IMGUI_SOURCES}
)

target_include_directories(ETS2_MultimediaPlugin PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
    ${minhook_SOURCE_DIR}/include
)

target_compile_definitions(ETS2_MultimediaPlugin PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)

target_link_libraries(ETS2_MultimediaPlugin PRIVATE
    d3d11
    dxgi
    ole32
)

set_target_properties(ETS2_MultimediaPlugin PROPERTIES
    OUTPUT_NAME "PrismMultimediaPlugin"
    SUFFIX ".dll"
)
