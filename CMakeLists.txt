cmake_minimum_required(VERSION 3.24)
project(mapbarber_cpp VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MAPBARBER_SANITIZE "Build with AddressSanitizer, LeakSanitizer and UndefinedBehaviorSanitizer" OFF)
option(MAPBARBER_TESTS "Build the tests (needs Catch2 3)" ON)

add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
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
    src/core/src/octree_io.cpp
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
    src/core/src/nuscenes.cpp)
target_include_directories(mapbarber_core PUBLIC src/core/include)
find_package(Eigen3 3.3 REQUIRED NO_MODULE)
find_package(octomap REQUIRED)
find_package(nlohmann_json 3 REQUIRED)
target_link_libraries(mapbarber_core PUBLIC Eigen3::Eigen nlohmann_json::nlohmann_json)
find_package(ZLIB REQUIRED)
target_link_libraries(mapbarber_core PRIVATE octomap ZLIB::ZLIB)

add_executable(sequence_memory tools/sequence_memory.cpp)
target_link_libraries(sequence_memory PRIVATE mapbarber_core)
add_executable(sequence_info tools/sequence_info.cpp)
target_link_libraries(sequence_info PRIVATE mapbarber_core)
add_executable(export_run tools/export_run.cpp)
target_link_libraries(export_run PRIVATE mapbarber_core)
add_executable(p2_run tools/p2_run.cpp)
target_link_libraries(p2_run PRIVATE mapbarber_core ZLIB::ZLIB)

if(MAPBARBER_TESTS)
    find_package(Catch2 3 REQUIRED)
    include(CTest)
    include(Catch)
    add_executable(mapbarber_tests tests/test_memory.cpp tests/test_formats.cpp tests/test_frames.cpp tests/test_octree.cpp tests/test_labels.cpp tests/test_algo.cpp tests/test_datasets.cpp tests/test_nuscenes.cpp)
    target_link_libraries(mapbarber_tests PRIVATE mapbarber_core Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
    target_compile_definitions(mapbarber_tests PRIVATE MAPBARBER_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/golden")
    catch_discover_tests(mapbarber_tests)
endif()
