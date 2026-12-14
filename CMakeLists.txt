cmake_minimum_required(VERSION 3.16)
project(1337CutterMergerCompressor LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

# Fetch GLFW 3.4
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
    GIT_SHALLOW TRUE
)

# Fetch Dear ImGui v1.91.8
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.8
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(glfw imgui)

find_package(OpenGL REQUIRED)

set(IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)

set(APP_SOURCES
    src/main.cpp
    ${IMGUI_SOURCES}
)

if(WIN32)
    enable_language(RC)
    list(APPEND APP_SOURCES assets/gui.rc)
    add_executable(cmc WIN32 ${APP_SOURCES})
    set_target_properties(cmc PROPERTIES OUTPUT_NAME "1337-Cutter-Merger-Compressor")
    target_include_directories(cmc PRIVATE assets)
else()
    add_executable(cmc ${APP_SOURCES})
    set_target_properties(cmc PROPERTIES OUTPUT_NAME "1337-cutter-merger-compressor")
endif()

target_include_directories(cmc PRIVATE
    src
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)

target_link_libraries(cmc PRIVATE glfw OpenGL::GL)

if(WIN32)
    target_link_libraries(cmc PRIVATE comdlg32 shell32 ole32 uuid dwmapi gdi32)
    if(MINGW)
        target_compile_options(cmc PRIVATE -O2 -Wall -finput-charset=UTF-8 -fexec-charset=UTF-8)
        target_link_options(cmc PRIVATE -static -static-libgcc -static-libstdc++ -Wl,-Bstatic -lpthread -Wl,-Bdynamic)
    endif()
elseif(APPLE)
    target_link_libraries(cmc PRIVATE "-framework Cocoa" "-framework IOKit" "-framework CoreVideo")
else()
    find_package(Threads REQUIRED)
    target_link_libraries(cmc PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
endif()
