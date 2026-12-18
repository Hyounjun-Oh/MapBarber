# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

cmake_minimum_required(VERSION 3.22)
project(mapbarber_cpp VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MAPBARBER_SANITIZE "Build with AddressSanitizer, LeakSanitizer and UndefinedBehaviorSanitizer" OFF)
option(MAPBARBER_TESTS "Build the tests (needs Catch2 3)" ON)

add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
set(CMAKE_CXX_FLAGS_DEBUG "-g1 -gz")  # line numbers for sanitizer reports, a fifth of the size of full debug information
if(MAPBARBER_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=address,undefined)
endif()

# The core: data, files and algorithms. No Qt and no VTK here, so it runs headless, in tests and in ROS 2 nodes.
add_library(mapbarber_core
    src/core/src/ledger.cpp
    src/core/src/bitset.cpp
    src/core/src/mapped_file.cpp
    src/core/src/kitti_scan.cpp
    src/core/src/scalar.cpp
    src/core/src/record_table.cpp
    src/core/src/safe_write.cpp
    src/core/src/text.cpp
    src/core/src/npy.cpp
    src/core/src/cloud_io.cpp
    src/core/src/label_io.cpp
    src/core/src/poses.cpp
    src/core/src/sequence.cpp
    src/core/src/octree_io.cpp src/core/src/key_set.cpp src/core/src/grid_map.cpp src/core/src/voxel_editor.cpp src/core/src/clip.cpp
    src/core/src/class_list.cpp
    src/core/src/box_io.cpp
    src/core/src/kdtree.cpp
    src/core/src/voxels.cpp
    src/core/src/filters.cpp
    src/core/src/clusters.cpp
    src/core/src/segments.cpp
    src/core/src/ground.cpp
    src/core/src/box_fit.cpp
    src/core/src/concepts.cpp
    src/core/src/calibration.cpp
    src/core/src/kitti.cpp
    src/core/src/open.cpp
    src/core/src/semantic_kitti.cpp
    src/core/src/standard.cpp
    src/core/src/md5.cpp
    src/core/src/zip.cpp
    src/core/src/boxes.cpp
    src/core/src/nuscenes.cpp
    src/core/src/feather.cpp
    src/core/src/las.cpp
    src/core/src/commandline.cpp
    src/core/src/commands.cpp
    src/core/src/commands_edit.cpp
    src/core/src/commands_picture.cpp
    src/core/src/commands_photos.cpp
    src/core/src/commands_segments.cpp
    src/core/src/image.cpp
    src/core/src/mcp_server.cpp
    src/core/src/confine.cpp
    src/core/src/local.cpp
    src/core/src/window_client.cpp
    src/core/src/laz.cpp
    src/core/src/argoverse.cpp
    src/core/src/tracking.cpp
    src/core/src/auto_boxes.cpp
    src/core/src/camera.cpp
    src/core/src/document.cpp
    src/core/src/label_editor.cpp)
target_include_directories(mapbarber_core PUBLIC src/core/include)
target_include_directories(mapbarber_core SYSTEM PRIVATE third_party/nanoflann)  # one version everywhere: which of equally near points come first is up to it
find_package(Eigen3 REQUIRED NO_MODULE)  # 3.3 or newer, also 5: asking for 3.3 would refuse that
if(Eigen3_VERSION VERSION_LESS 3.3)
    message(FATAL_ERROR "Eigen 3.3 or newer is needed, found ${Eigen3_VERSION}")
endif()
find_package(nlohmann_json 3 REQUIRED)
target_link_libraries(mapbarber_core PUBLIC Eigen3::Eigen nlohmann_json::nlohmann_json)
find_package(OpenMP REQUIRED COMPONENTS CXX)
target_link_libraries(mapbarber_core PRIVATE OpenMP::OpenMP_CXX)
find_package(ZLIB REQUIRED)
target_link_libraries(mapbarber_core PRIVATE ZLIB::ZLIB)
# LZ4 and zstd unpack compressed feather files (Argoverse 2).
find_path(LZ4_INCLUDE_DIR lz4frame.h)
find_library(LZ4_LIBRARY NAMES lz4 liblz4)
find_path(ZSTD_INCLUDE_DIR zstd.h)
find_library(ZSTD_LIBRARY NAMES zstd libzstd)
if(NOT LZ4_INCLUDE_DIR OR NOT LZ4_LIBRARY OR NOT ZSTD_INCLUDE_DIR OR NOT ZSTD_LIBRARY)
    message(FATAL_ERROR "LZ4 and zstd are needed (Ubuntu: liblz4-dev libzstd-dev)")
endif()
target_include_directories(mapbarber_core SYSTEM PRIVATE ${LZ4_INCLUDE_DIR} ${ZSTD_INCLUDE_DIR})
target_link_libraries(mapbarber_core PRIVATE ${LZ4_LIBRARY} ${ZSTD_LIBRARY})
# libjpeg reads the colour photos taken with a scan (tool `photos`); without it only PNG photos are read.
find_package(JPEG)
if(JPEG_FOUND)
    message(STATUS "JPEG photos: ${JPEG_LIBRARIES}")
    target_link_libraries(mapbarber_core PRIVATE JPEG::JPEG)
    target_compile_definitions(mapbarber_core PRIVATE MAPBARBER_JPEG=1)
else()
    message(STATUS "JPEG photos: libjpeg not found, only PNG photos are read")
endif()
# LASzip reads and writes LAZ; without it LAS still works and LAZ files are refused with a reason.
find_path(LASZIP_INCLUDE_DIR laszip/laszip_api.h)
find_library(LASZIP_LIBRARY NAMES laszip)
if(LASZIP_INCLUDE_DIR AND LASZIP_LIBRARY)
    # Tried before it is relied on: an optional library must never be what stops the build. Newer LASzip headers
    # include each other without the folder's name, so the folder itself is searched too.
    include(CheckCXXSourceCompiles)
    set(CMAKE_REQUIRED_INCLUDES ${LASZIP_INCLUDE_DIR} ${LASZIP_INCLUDE_DIR}/laszip)
    set(CMAKE_REQUIRED_LIBRARIES ${LASZIP_LIBRARY})
    check_cxx_source_compiles("#include <sstream>
#include <laszip/laszip_api.h>
int main() { laszip_POINTER p = nullptr; std::ostringstream out; return laszip_create(&p) + laszip_open_writer_stream(p, out, 1, 0) + laszip_read_point(p); }" MAPBARBER_LASZIP_WORKS)
    unset(CMAKE_REQUIRED_INCLUDES)
    unset(CMAKE_REQUIRED_LIBRARIES)
endif()
if(MAPBARBER_LASZIP_WORKS)
    message(STATUS "LAZ files: LASzip ${LASZIP_LIBRARY}")
    target_compile_definitions(mapbarber_core PRIVATE MAPBARBER_LASZIP=1)
    target_include_directories(mapbarber_core SYSTEM PRIVATE ${LASZIP_INCLUDE_DIR} ${LASZIP_INCLUDE_DIR}/laszip)
    target_link_libraries(mapbarber_core PRIVATE ${LASZIP_LIBRARY})
elseif(LASZIP_INCLUDE_DIR AND LASZIP_LIBRARY)
    message(STATUS "LAZ files: LASzip not found in a form that can be used (${LASZIP_LIBRARY}), so .laz files cannot be opened")
else()
    message(STATUS "LAZ files: LASzip not found, so .laz files cannot be opened (Ubuntu: liblaszip-dev)")
endif()

add_executable(mapbarber-cli tools/mapbarber_cli.cpp)
target_link_libraries(mapbarber-cli PRIVATE mapbarber_core)
target_compile_definitions(mapbarber-cli PRIVATE MAPBARBER_VERSION="${PROJECT_VERSION}")
add_executable(mapbarber-mcp tools/mapbarber_mcp.cpp)
target_link_libraries(mapbarber-mcp PRIVATE mapbarber_core)
target_compile_definitions(mapbarber-mcp PRIVATE MAPBARBER_VERSION="${PROJECT_VERSION}")
# Local development tools (tools/dev, not part of the repository) are built when they are there.
file(GLOB MAPBARBER_DEV_TOOLS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/dev/*.cpp)
foreach(source IN LISTS MAPBARBER_DEV_TOOLS)
    get_filename_component(name ${source} NAME_WE)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE mapbarber_core ZLIB::ZLIB)
endforeach()

if(MAPBARBER_TESTS)
    find_package(Catch2 3 REQUIRED)
    find_package(octomap REQUIRED)  # to check our files with the real library
    include(CTest)
    include(Catch)
    add_executable(mapbarber_tests tests/test_memory.cpp tests/test_formats.cpp tests/test_frames.cpp tests/test_octree.cpp tests/test_labels.cpp tests/test_algo.cpp tests/test_datasets.cpp tests/test_nuscenes.cpp tests/test_tracking.cpp tests/test_view.cpp tests/test_editing.cpp tests/test_voxels.cpp tests/test_points.cpp tests/test_grids.cpp tests/test_argoverse.cpp tests/test_las.cpp tests/test_cli.cpp tests/test_commands.cpp tests/test_mcp.cpp)
    target_link_libraries(mapbarber_tests PRIVATE mapbarber_core octomap Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
    target_compile_definitions(mapbarber_tests PRIVATE MAPBARBER_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/golden" MAPBARBER_MCP_PROGRAM="$<TARGET_FILE:mapbarber-mcp>" MAPBARBER_VERSION="${PROJECT_VERSION}")
    add_dependencies(mapbarber_tests mapbarber-mcp)  # one test starts the server and talks to it
    catch_discover_tests(mapbarber_tests)
endif()

# The window: Qt 6 and OpenGL 3.3, nothing else. Left out when Qt 6 is not installed.
option(MAPBARBER_APP "Build the Qt 6 application" ON)
if(MAPBARBER_APP)
    find_package(Qt6 6.2 COMPONENTS Widgets OpenGL OpenGLWidgets Concurrent)
    if(Qt6_FOUND)
        add_library(mapbarber_app OBJECT
            src/app/main_window.cpp
            src/app/page.hpp src/app/cloud_page.hpp src/app/cloud_page.cpp src/app/grid_page.hpp src/app/grid_page.cpp
            src/app/panel.cpp src/app/ruler.cpp src/app/guides.hpp src/app/guides.cpp src/app/voxel_page.hpp src/app/voxel_page.cpp
            src/app/viewport.cpp
            src/app/timeline.cpp
            src/app/mcp_link.hpp src/app/mcp_link.cpp
            src/app/i18n.cpp
            src/app/render/gpu.cpp
            src/app/render/scene_renderer.cpp)
        set_target_properties(mapbarber_app PROPERTIES AUTOMOC ON)
        target_include_directories(mapbarber_app PUBLIC src/app)
        target_compile_definitions(mapbarber_app PRIVATE MAPBARBER_VERSION="${PROJECT_VERSION}")
        target_link_libraries(mapbarber_app PUBLIC mapbarber_core Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Concurrent)
        if(OpenMP_CXX_FOUND)
            target_link_libraries(mapbarber_app PRIVATE OpenMP::OpenMP_CXX)
        endif()
        add_executable(mapbarber src/app/main.cpp src/app/resources.qrc)
        set_target_properties(mapbarber PROPERTIES AUTORCC ON)
        target_link_libraries(mapbarber PRIVATE mapbarber_app)
        target_compile_definitions(mapbarber PRIVATE MAPBARBER_VERSION="${PROJECT_VERSION}")
        if(MAPBARBER_TESTS)
            find_package(Qt6 6.2 REQUIRED COMPONENTS Test)
            add_executable(mapbarber_app_tests tests/test_app.cpp src/app/resources.qrc)
            set_target_properties(mapbarber_app_tests PROPERTIES AUTORCC ON)
            target_compile_definitions(mapbarber_app_tests PRIVATE MAPBARBER_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/golden" MAPBARBER_VERSION="${PROJECT_VERSION}")
            target_link_libraries(mapbarber_app_tests PRIVATE mapbarber_app Qt6::Test Catch2::Catch2)
        endif()
    else()
        message(STATUS "Qt 6 not found: the application is not built")
    endif()
endif()
