cmake_minimum_required(VERSION 3.22)
project(mapbarber_cpp VERSION 0.0.1 LANGUAGES CXX)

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

add_executable(sequence_memory tools/sequence_memory.cpp)
target_link_libraries(sequence_memory PRIVATE mapbarber_core)
add_executable(sequence_info tools/sequence_info.cpp)
target_link_libraries(sequence_info PRIVATE mapbarber_core)
add_executable(track_run tools/track_run.cpp)
target_link_libraries(track_run PRIVATE mapbarber_core)
add_executable(export_run tools/export_run.cpp)
target_link_libraries(export_run PRIVATE mapbarber_core)
add_executable(p2_run tools/p2_run.cpp)
target_link_libraries(p2_run PRIVATE mapbarber_core ZLIB::ZLIB)

if(MAPBARBER_TESTS)
    find_package(Catch2 3 REQUIRED)
    find_package(octomap REQUIRED)  # to check our files with the real library
    include(CTest)
    include(Catch)
    add_executable(mapbarber_tests tests/test_memory.cpp tests/test_formats.cpp tests/test_frames.cpp tests/test_octree.cpp tests/test_labels.cpp tests/test_algo.cpp tests/test_datasets.cpp tests/test_nuscenes.cpp tests/test_tracking.cpp tests/test_view.cpp tests/test_editing.cpp tests/test_voxels.cpp tests/test_points.cpp tests/test_grids.cpp)
    target_link_libraries(mapbarber_tests PRIVATE mapbarber_core octomap Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
    target_compile_definitions(mapbarber_tests PRIVATE MAPBARBER_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/golden")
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
            src/app/i18n.cpp
            src/app/render/gpu.cpp
            src/app/render/scene_renderer.cpp)
        set_target_properties(mapbarber_app PROPERTIES AUTOMOC ON)
        target_include_directories(mapbarber_app PUBLIC src/app)
        target_link_libraries(mapbarber_app PUBLIC mapbarber_core Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Concurrent)
        if(OpenMP_CXX_FOUND)
            target_link_libraries(mapbarber_app PRIVATE OpenMP::OpenMP_CXX)
        endif()
        add_executable(mapbarber src/app/main.cpp src/app/resources.qrc)
        set_target_properties(mapbarber PROPERTIES AUTORCC ON)
        target_link_libraries(mapbarber PRIVATE mapbarber_app)
        if(MAPBARBER_TESTS)
            find_package(Qt6 6.2 REQUIRED COMPONENTS Test)
            add_executable(mapbarber_app_tests tests/test_app.cpp src/app/resources.qrc)
            set_target_properties(mapbarber_app_tests PROPERTIES AUTORCC ON)
            target_compile_definitions(mapbarber_app_tests PRIVATE MAPBARBER_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/golden")
            target_link_libraries(mapbarber_app_tests PRIVATE mapbarber_app Qt6::Test Catch2::Catch2)
        endif()
    else()
        message(STATUS "Qt 6 not found: the application is not built")
    endif()
endif()
