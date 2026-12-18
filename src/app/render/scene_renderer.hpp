// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Draws frames of points, boxes and axes with OpenGL 3.3, in whatever context and framebuffer are current.
//
// A frame is one buffer holding its scan as the file has it (float32 x y z intensity), its pose a matrix, its labels
// one 32-bit word a point. Colours are looked up on the graphics card, so recolouring or hiding a class uploads
// nothing but a small table. While the view moves, every k-th point is drawn (a longer stride through the same
// buffer) when drawing all of them would take too long.
#pragma once

#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "gpu.hpp"
#include "mapbarber/labels/class_list.hpp"
#include "mapbarber/session/document.hpp"
#include "mapbarber/session/voxel_editor.hpp"
#include "mapbarber/view/camera.hpp"

namespace mapbarber::app {

enum class Colour { Height, Intensity, Class, Instance, Rgb };

struct Line {
    Eigen::Vector3d from, to;  // world
    std::array<int, 3> rgb;
    float width = 2.0f;        // pixels
};

struct Look {
    Colour colour = Colour::Height;
    std::pair<double, double> height{0.0, 1.0}, intensity{0.0, 1.0};
    float point_size = 3.0f;   // pixels
    bool shading = true;       // darken points behind an edge (eye-dome lighting)
    std::array<float, 3> background{0.10f, 0.11f, 0.13f};
    // Points the brush would touch are lit up: everything within `radius` of `brush` (world; no radius: none).
    Eigen::Vector3d brush = Eigen::Vector3d::Zero();
    double radius = 0;
    std::array<int, 3> brush_rgb{255, 51, 204};
    session::Clip clip;        // points outside are not drawn, and so not found under the cursor
};

struct Picked {
    std::size_t frame;
    std::uint32_t point;
};

class SceneRenderer {
public:
    SceneRenderer();
    ~SceneRenderer();

    // Throws std::runtime_error when the context has no OpenGL 3.3 or a shader does not build.
    void initialize();
    // Frees everything on the graphics card; the context must be current.
    void release();

    bool holds(std::size_t frame) const { return frames_.count(frame) > 0; }
    void upload(std::size_t frame, const session::Frame& data);
    // Labels, suggestions and the selection of a frame held changed.
    void recolour(std::size_t frame, const session::Frame& data);
    void drop(std::size_t frame) { frames_.erase(frame); }
    void drop_all() { frames_.clear(); }
    // Voxels: the visible sides of each chunk (session::VoxelEditor::faces). Picked then gives the chunk and the place
    // of the side in it.
    void upload_voxels(maps::ChunkId chunk, std::span<const session::VoxelFace> faces, double resolution);
    void drop_voxels() { chunks_.clear(); }
    std::size_t sides() const;         // held
    void set_classes(const labels::ClassList& classes, const std::set<std::uint16_t>& hidden);
    void set_lines(const std::vector<Line>& lines);

    // Draw the frames held into `target` (width x height pixels). `step`: every step-th point. Returns the points drawn.
    std::size_t draw(const view::Camera& camera, const Look& look, const view::Bounds& bounds, GLuint target, int width, int height,
                     std::size_t step = 1);
    std::size_t points() const;        // of the frames held
    // The point nearest to the eye within `reach` pixels of a pixel (y down) of the last picture: the card wrote
    // down which point every pixel shows, so nothing is searched.
    std::optional<Picked> pick(int x, int y, int reach);
    // Milliseconds the graphics card took for the last draw whose time is known, and its points (0: none yet).
    std::pair<double, std::size_t> last_time() const noexcept { return last_time_; }

private:
    struct Held {
        GpuBuffer points, labels, rgb, marks;  // marks: 1 selected, 2 suggested, 4 deleted
        std::size_t count = 0;
        Eigen::Matrix4d pose;
    };
    void resize(int width, int height);
    std::size_t draw_voxels(const Eigen::Matrix4d& clip, const Eigen::Vector3d& eye, const Look& look);
    void tables();  // binds the colour tables

    Gl gl_;
    bool ready_ = false;
    std::unique_ptr<QOpenGLShaderProgram> point_program_, shade_program_, line_program_;
    std::unique_ptr<QOpenGLVertexArrayObject> point_array_, empty_array_, line_array_;
    std::map<std::size_t, Held> frames_;
    struct Sides {
        GpuBuffer faces;
        std::size_t count = 0;
        double resolution = 0;
    };
    std::map<maps::ChunkId, Sides> chunks_;
    std::unique_ptr<QOpenGLShaderProgram> side_program_;
    std::unique_ptr<QOpenGLVertexArrayObject> side_array_;
    GpuTexture class_colours_, object_colours_, colour_, which_, depth_;
    std::vector<std::size_t> slots_;  // frame of each number written into which_
    GLuint layer_ = 0;
    int width_ = 0, height_ = 0;
    GpuBuffer lines_;
    std::size_t line_count_ = 0;
    Eigen::Vector3d line_origin_ = Eigen::Vector3d::Zero();
    GLuint timer_ = 0;
    bool timing_ = false;
    std::size_t timed_points_ = 0;
    std::pair<double, std::size_t> last_time_{0.0, 0};
};

}  // namespace mapbarber::app
