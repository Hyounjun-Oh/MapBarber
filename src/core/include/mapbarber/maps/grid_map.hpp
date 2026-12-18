// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// 2D occupancy grids in the layout of ROS map_server: a YAML description and an image (grid.py). Cells are kept row 0
// at the bottom, so cell (row, column) sits at origin + (column, row) * resolution. Undo keeps runs of cells and what
// they were, not copies of the map; greys of the source image stay wherever a cell still reads as it did.
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "mapbarber/algo/voxels.hpp"
#include "mapbarber/memory/booking.hpp"
#include "mapbarber/memory/buffer.hpp"

namespace mapbarber::maps {

using algo::kFree;
using algo::kOccupied;
using algo::kUnknown;

struct GreyImage {
    std::size_t width = 0, height = 0;
    memory::Buffer<std::uint8_t> pixels;  // top row first
};
GreyImage read_pgm(const std::filesystem::path& path);  // P2 or P5, any depth; throws std::runtime_error
// PNG and other pictures need a library the core does not have: the program hands its own functions in.
void set_picture_functions(std::function<GreyImage(const std::filesystem::path&)> read, std::function<void(const std::filesystem::path& path, const std::string& format, const GreyImage&)> write);

using GridCell = std::array<std::int64_t, 2>;  // row, column; may lie outside
// The end moved onto the nearest direction of 0, 45 or 90 degrees from the start.
GridCell snap_angle(GridCell start, GridCell end);
// Corners of a rectangle being drawn: `square` with equal sides, `centred` grown around its start.
std::array<GridCell, 2> shape_corners(GridCell start, GridCell end, bool square, bool centred);

class GridMap {
public:
    // A .yaml, or an image (with the .yaml beside it, when that names it); throws std::runtime_error.
    static std::unique_ptr<GridMap> load(const std::filesystem::path& path);
    explicit GridMap(const algo::GridCells& cells);
    GridMap(std::size_t rows, std::size_t columns, double resolution, std::uint8_t state = kUnknown);

    const std::filesystem::path& path() const noexcept { return path_; }
    std::size_t rows() const noexcept { return rows_; }
    std::size_t columns() const noexcept { return columns_; }
    std::span<const std::uint8_t> cells() const noexcept { return cells_.span(); }  // row by row from the bottom
    std::uint8_t at(std::size_t row, std::size_t column) const noexcept { return cells_[row * columns_ + column]; }
    bool holds(GridCell cell) const noexcept { return cell[0] >= 0 && cell[1] >= 0 && cell[0] < static_cast<std::int64_t>(rows_) && cell[1] < static_cast<std::int64_t>(columns_); }
    double resolution() const noexcept { return resolution_; }
    const std::array<double, 3>& origin() const noexcept { return origin_; }        // x, y, yaw of the lower left corner
    const std::array<std::size_t, 3>& counts() const noexcept { return counts_; }   // free, occupied, unknown
    std::array<double, 2> world(double row, double column) const noexcept;          // of a cell's centre
    GridCell cell_at(double x, double y) const noexcept;
    algo::GridCells copy() const;                         // for converting

    // ---- changes: one undo step each, or one for everything done while a Step lives. They return the cells changed.
    class Step {
    public:
        explicit Step(GridMap& map) : map_(map) { ++map.depth_; }
        ~Step() { map_.close_step(); }
        Step(const Step&) = delete;
        Step& operator=(const Step&) = delete;

    private:
        GridMap& map_;
    };
    std::size_t stamp(GridCell centre, int size, std::uint8_t state);                 // a square brush
    std::size_t line(GridCell from, GridCell to, int size, std::uint8_t state);
    std::size_t rectangle(GridCell a, GridCell b, std::uint8_t state);
    std::size_t flood(GridCell from, std::uint8_t state);                             // the region of equal state around a cell
    std::pair<std::size_t, std::size_t> clear_speckles(std::size_t largest, std::uint8_t state = kFree);  // cells, groups
    bool trim();                                                                      // the unknown border; false: there is none
    void set_place(double resolution, std::array<double, 3> origin);
    bool undo() { return swap_step(undo_, redo_); }
    bool redo() { return swap_step(redo_, undo_); }
    bool can_undo() const noexcept { return !undo_.empty(); }
    bool can_redo() const noexcept { return !redo_.empty(); }
    void set_undo_limit(std::size_t bytes) noexcept { undo_limit_ = bytes; }

    bool dirty() const noexcept { return path_.empty() || state_ != saved_; }
    GreyImage image() const;
    // Both files, named after `path` (.yaml: the picture becomes a .pgm); replaced only when both were written.
    void save(const std::filesystem::path& path);
    // The same two files, the map itself staying as it is (unsaved changes stay unsaved): a safety copy.
    void write_copy(const std::filesystem::path& path) const;
    // Shape, place and cells of another map, as one step that can be undone (a safety copy coming back).
    void take(const GridMap& other);

private:
    struct Run {
        std::uint32_t from, count;
        std::uint8_t was;
    };
    struct Whole {                                        // for changes of shape or place
        std::size_t rows, columns;
        double resolution;
        std::array<double, 3> origin;
        bool with_cells;
        memory::Buffer<std::uint8_t> cells, pixels;
        std::array<std::size_t, 3> counts;
    };
    struct Record {
        std::vector<Run> runs;
        std::unique_ptr<Whole> whole;
        std::uint64_t state = 0;                          // to go back to
        std::size_t bytes = 0;
        memory::Booking booked;
    };
    GridMap() = default;
    GreyImage write_files(const std::filesystem::path& path) const;
    std::size_t change(std::size_t from, std::size_t count, std::uint8_t state);  // cells side by side
    std::size_t block(std::int64_t row, std::int64_t column, std::int64_t rows, std::int64_t columns, std::uint8_t state);
    void count_all();
    void close_step();
    bool swap_step(std::deque<Record>& from, std::deque<Record>& to);

    std::filesystem::path path_;
    std::size_t rows_ = 0, columns_ = 0;
    double resolution_ = 0.05;
    std::array<double, 3> origin_{};
    memory::Buffer<std::uint8_t> cells_, pixels_;         // pixels_: the picture the cells were read from, bottom row first
    std::array<std::size_t, 3> counts_{};
    bool negate_ = false;
    double occupied_above_ = 0.65, free_below_ = 0.196;
    std::string mode_ = "trinary", occupied_text_ = "0.65", free_text_ = "0.196";
    std::deque<Record> undo_, redo_;
    Record open_;
    int depth_ = 0;
    std::uint64_t states_ = 0, state_ = 0, saved_ = 0;
    std::size_t undo_bytes_ = 0, undo_limit_ = std::size_t{256} << 20;
};

}  // namespace mapbarber::maps
