// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "scene_renderer.hpp"

#include <Eigen/Dense>
#include <QMatrix4x4>
#include <QVector4D>
#include <stdexcept>

namespace mapbarber::app {

namespace {

constexpr int kTable = 256;  // colour tables are 256 x 256: one entry for every 16-bit number

const char* kPointVertex = R"(#version 330 core
layout(location = 0) in vec4 point;   // x y z intensity, as in a KITTI scan
layout(location = 1) in uint label;   // class | object << 16
layout(location = 2) in uint rgb;
layout(location = 3) in uint marks;   // 1 selected, 2 only suggested, 4 deleted
uniform int cuts;                     // planes in use
uniform vec4 cut[7];                  // among the points: shown where dot(cut, point) >= 0
uniform mat4 clip_from_points;
uniform vec4 height_row;              // world z of a point
uniform int mode;                     // 0 height, 1 intensity, 2 class, 3 object, 4 stored colour
uniform vec2 range;
uniform float point_size;
uniform sampler2D class_colours;      // alpha 0: hidden
uniform sampler2D object_colours;
uniform bool labeled, coloured, marked;  // without the buffer, the attribute holds nothing to go by
uniform vec4 brush;                   // among the points: centre, radius squared (negative: no brush)
uniform vec3 brush_colour;
uniform uint slot;                    // the frame, counted from 1
uniform int step;                     // every step-th point is drawn
out vec3 colour;
flat out uvec2 which;
const vec3 ramp[7] = vec3[7](vec3(59, 76, 192), vec3(51, 153, 230), vec3(38, 204, 178), vec3(120, 220, 80), vec3(240, 215, 50),
                             vec3(245, 130, 40), vec3(200, 40, 30));
vec3 along(float value) {
    float t = clamp((value - range.x) / max(range.y - range.x, 1e-9), 0.0, 1.0) * 6.0;
    int i = min(int(t), 5);
    return mix(ramp[i], ramp[i + 1], t - float(i)) / 255.0;
}
void main() {
    uint word = labeled ? label : 0u, number = word & 0xFFFFu, object = word >> 16;
    vec4 of_class = texelFetch(class_colours, ivec2(number & 255u, number >> 8), 0);
    bool bad = isnan(point.x + point.y + point.z) || isinf(point.x + point.y + point.z);
    uint mark = marked ? marks : 0u;
    for (int k = 0; k < cuts; ++k) bad = bad || dot(cut[k], vec4(point.xyz, 1.0)) < 0.0;
    if (bad || of_class.a < 0.5 || (mark & 4u) != 0u) {    // outside the view: not drawn
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        gl_PointSize = 1.0;
        colour = vec3(0.0), which = uvec2(0u);
        return;
    }
    gl_Position = clip_from_points * vec4(point.xyz, 1.0);
    gl_PointSize = point_size;
    which = uvec2(slot, uint(gl_VertexID * step));
    if (mode == 0) colour = along(dot(height_row, vec4(point.xyz, 1.0)));
    else if (mode == 1) colour = along(point.w);
    else if (mode == 2) colour = min(of_class.rgb * (object > 0u ? 0.72 + 0.5 * fract(float(object) * 0.6180339887) : 1.0), 1.0);
    else if (mode == 3) colour = texelFetch(object_colours, ivec2(object & 255u, object >> 8), 0).rgb;
    else if (!coloured) colour = vec3(0.59);
    else colour = vec3(float((rgb >> 16) & 255u), float((rgb >> 8) & 255u), float(rgb & 255u)) / 255.0;
    if ((mark & 2u) != 0u && mode >= 2 && mode <= 3) colour = colour * 0.5 + 0.47;   // suggestions are pale
    if ((mark & 1u) != 0u) colour = vec3(1.0, 0.157, 0.784);
    vec3 from_brush = point.xyz - brush.xyz;
    if (dot(from_brush, from_brush) <= brush.w) colour = brush_colour, gl_PointSize = point_size * 1.8;
}
)";

const char* kPointFragment = R"(#version 330 core
in vec3 colour;
flat in uvec2 which;
uniform float point_size;
layout(location = 0) out vec4 result;
layout(location = 1) out uvec2 shown;
void main() {
    vec2 at = gl_PointCoord * 2.0 - 1.0;
    float far = dot(at, at);
    if (point_size > 2.5 && far > 1.0) discard;   // round points
    result = vec4(colour * (point_size > 2.5 ? 0.82 + 0.18 * sqrt(max(1.0 - far, 0.0)) : 1.0), 1.0);
    shown = which;
}
)";

// One side of a voxel: a strip of four corners, its cell and direction packed into one number.
const char* kSideVertex = R"(#version 330 core
layout(location = 0) in uvec2 face;   // x | y << 6 | z << 12 | side << 18; class | 1 << 16 selected | 1 << 17 added
uniform mat4 clip_from_cells;         // from cells of this chunk
uniform vec3 eye;                     // in cells of this chunk
uniform vec2 heights;                 // world z = x + y * cell
uniform vec2 range;
uniform bool by_class;
uniform sampler2D class_colours;
uniform uint slot;
out vec3 colour;
out vec2 at;
flat out uvec2 which;
const vec3 ramp[7] = vec3[7](vec3(59, 76, 192), vec3(51, 153, 230), vec3(38, 204, 178), vec3(120, 220, 80), vec3(240, 215, 50),
                             vec3(245, 130, 40), vec3(200, 40, 30));
void main() {
    vec3 cell = vec3(float(face.x & 63u), float((face.x >> 6) & 63u), float((face.x >> 12) & 63u));
    int side = int(face.x >> 18), axis = side / 2;
    vec3 corner = cell, out_way = vec3(0.0);
    out_way[axis] = (side & 1) == 1 ? 1.0 : -1.0;
    if ((side & 1) == 1) corner[axis] += 1.0;
    at = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)), which = uvec2(slot, face.x), colour = vec3(0.0);
    if (dot(eye - corner, out_way) <= 0.0) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }   // seen from behind
    corner[(axis + 1) % 3] += at.x, corner[(axis + 2) % 3] += at.y;
    gl_Position = clip_from_cells * vec4(corner, 1.0);
    uint number = face.y & 0xFFFFu;
    if ((face.y & 0x10000u) != 0u) colour = vec3(1.0, 0.157, 0.784);
    else if (by_class) colour = texelFetch(class_colours, ivec2(number & 255u, number >> 8), 0).rgb;
    else if ((face.y & 0x20000u) != 0u) colour = vec3(0.96);
    else {
        float t = clamp((heights.x + heights.y * (cell.z + 0.5) - range.x) / max(range.y - range.x, 1e-9), 0.0, 1.0) * 6.0;
        int i = min(int(t), 5);
        colour = mix(ramp[i], ramp[i + 1], t - float(i)) / 255.0;
    }
    colour *= axis == 2 ? ((side & 1) == 1 ? 1.0 : 0.6) : axis == 1 ? 0.86 : 0.76;
}
)";

const char* kSideFragment = R"(#version 330 core
in vec3 colour;
in vec2 at;
flat in uvec2 which;
layout(location = 0) out vec4 result;
layout(location = 1) out uvec2 shown;
void main() {
    vec2 pixel = max(fwidth(at), vec2(1e-6)), edge = min(at, 1.0 - at) / pixel;   // to the next border, in pixels
    float large = clamp((1.0 / max(pixel.x, pixel.y) - 5.0) / 6.0, 0.0, 1.0);     // no borders on voxels too small for them
    result = vec4(colour * (1.0 - 0.45 * large * clamp(1.3 - min(edge.x, edge.y), 0.0, 1.0)), 1.0);
    shown = which;
}
)";

const char* kScreenVertex = R"(#version 330 core
void main() {   // one triangle over the whole view
    vec2 at = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(at * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Eye-dome lighting (Boucheny 2009): a pixel is darkened by how far it lies behind its neighbours, which draws edges
// and gives unlit points their shape.
const char* kShadeFragment = R"(#version 330 core
uniform sampler2D colours;
uniform sampler2D depths;
uniform vec2 planes;       // near, far
uniform vec3 background;
uniform float strength;
uniform int reach;         // pixels
out vec4 result;
float distance_at(ivec2 at) {
    float d = texelFetch(depths, clamp(at, ivec2(0), textureSize(depths, 0) - 1), 0).r;
    return d >= 1.0 ? -1.0 : 2.0 * planes.x * planes.y / (planes.y + planes.x - (2.0 * d - 1.0) * (planes.y - planes.x));
}
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    float here = distance_at(at);
    if (here < 0.0) {
        result = vec4(background, 1.0);
        gl_FragDepth = 1.0;
        return;
    }
    float behind = 0.0;
    if (strength > 0.0) {
        const ivec2 around[8] = ivec2[8](ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1), ivec2(1, 1), ivec2(1, -1), ivec2(-1, 1), ivec2(-1, -1));
        for (int k = 0; k < 8; ++k) {
            float there = distance_at(at + around[k] * reach);
            if (there > 0.0) behind += max(0.0, log2(here) - log2(there));
        }
    }
    result = vec4(texelFetch(colours, at, 0).rgb * max(exp(-behind * strength), 0.12), 1.0);
    gl_FragDepth = texelFetch(depths, at, 0).r;
}
)";

// A line is a strip of four corners, widened on screen: OpenGL's own wide lines are not available everywhere.
const char* kLineVertex = R"(#version 330 core
layout(location = 0) in vec3 from;
layout(location = 1) in vec3 to;
layout(location = 2) in vec3 rgb;
layout(location = 3) in float width;
uniform mat4 clip_from_lines;
uniform vec2 view;         // pixels
uniform float scale;       // device pixels a pixel
out vec3 colour;
out float across;
out float half_width;
void main() {
    vec4 a = clip_from_lines * vec4(from, 1.0), b = clip_from_lines * vec4(to, 1.0);
    const float least = 1e-3;
    colour = rgb, across = 0.0, half_width = 1.0;
    if (a.w < least && b.w < least) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }
    if (a.w < least) a = mix(a, b, (least - a.w) / (b.w - a.w));   // cut off what lies behind the eye
    if (b.w < least) b = mix(b, a, (least - b.w) / (a.w - b.w));
    vec2 sa = a.xy / a.w * view * 0.5, sb = b.xy / b.w * view * 0.5, along = sb - sa;
    along = length(along) > 1e-6 ? normalize(along) : vec2(1.0, 0.0);
    half_width = width * scale * 0.5;
    float side = (gl_VertexID & 1) == 0 ? -1.0 : 1.0;
    across = side * (half_width + 1.0);
    vec4 end = gl_VertexID < 2 ? a : b;
    gl_Position = vec4(end.xy + vec2(-along.y, along.x) * across / (view * 0.5) * end.w, end.z, end.w);
}
)";

const char* kLineFragment = R"(#version 330 core
in vec3 colour;
in float across;
in float half_width;
uniform float strength;
out vec4 result;
void main() { result = vec4(colour, strength * clamp(half_width + 0.5 - abs(across), 0.0, 1.0)); }
)";

std::unique_ptr<QOpenGLShaderProgram> program(const char* vertex, const char* fragment) {
    auto out = std::make_unique<QOpenGLShaderProgram>();
    if (!out->addShaderFromSourceCode(QOpenGLShader::Vertex, vertex) || !out->addShaderFromSourceCode(QOpenGLShader::Fragment, fragment) || !out->link())
        throw std::runtime_error("a shader does not build: " + out->log().toStdString());
    return out;
}

QMatrix4x4 matrix(const Eigen::Matrix4d& m) {
    QMatrix4x4 out;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out(r, c) = static_cast<float>(m(r, c));
    return out;
}

GpuTexture colour_table(Gl& gl, const std::vector<std::uint8_t>& rgba) {
    return GpuTexture(gl, GL_RGBA8, kTable, kTable, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data(), 4);
}

struct LineVertex {
    float from[3], to[3], rgb[3], width;
};
}  // namespace

SceneRenderer::SceneRenderer() = default;
SceneRenderer::~SceneRenderer() = default;

void SceneRenderer::initialize() {
    if (ready_) return;
    if (!gl_.initializeOpenGLFunctions()) throw std::runtime_error("the graphics driver offers no OpenGL 3.3");
    point_program_ = program(kPointVertex, kPointFragment);
    shade_program_ = program(kScreenVertex, kShadeFragment);
    line_program_ = program(kLineVertex, kLineFragment);
    side_program_ = program(kSideVertex, kSideFragment);
    for (auto* array : {&point_array_, &empty_array_, &line_array_, &side_array_}) *array = std::make_unique<QOpenGLVertexArrayObject>(), (*array)->create();
    std::vector<std::uint8_t> rgba(kTable * kTable * 4, 255);
    for (long number = 0; number < kTable * kTable; ++number) {
        const auto rgb = number ? labels::shade(number) : labels::kUnlabeledRgb;
        for (std::size_t a = 0; a < 3; ++a) rgba[static_cast<std::size_t>(number) * 4 + a] = static_cast<std::uint8_t>(rgb[a]);
    }
    object_colours_ = colour_table(gl_, rgba);
    class_colours_ = colour_table(gl_, rgba);
    gl_.glGenQueries(1, &timer_);
    ready_ = true;
}

void SceneRenderer::release() {
    if (!ready_) return;
    frames_.clear(), chunks_.clear();
    lines_ = {}, line_count_ = 0;
    class_colours_ = {}, object_colours_ = {}, colour_ = {}, which_ = {}, depth_ = {};
    if (layer_) gl_.glDeleteFramebuffers(1, &layer_), layer_ = 0;
    gl_.glDeleteQueries(1, &timer_);
    timer_ = 0, timing_ = false, width_ = height_ = 0;
    point_program_.reset(), shade_program_.reset(), line_program_.reset(), side_program_.reset();
    point_array_.reset(), empty_array_.reset(), line_array_.reset(), side_array_.reset();
    ready_ = false;
}

void SceneRenderer::upload(std::size_t frame, const session::Frame& data) {
    Held held;
    const auto points = data.points();
    held.count = points.size(), held.pose = data.points_pose();
    held.points = GpuBuffer(gl_, points.data(), points.size_bytes());  // a raw scan goes from the file to the card
    if (!data.rgb.empty()) held.rgb = GpuBuffer(gl_, data.rgb.data(), data.rgb.bytes());
    if (data.scan) data.scan->let_go();
    frames_.insert_or_assign(frame, std::move(held));
    recolour(frame, data);
}

void SceneRenderer::recolour(std::size_t frame, const session::Frame& data) {
    const auto found = frames_.find(frame);
    if (found == frames_.end()) return;
    Held& held = found->second;
    if (!data.labels.empty()) {
        if (held.labels) held.labels.write(data.labels.data(), data.labels.bytes());
        else held.labels = GpuBuffer(gl_, data.labels.data(), data.labels.bytes(), GpuBuffer::Use::Changing);
    }
    const bool any = data.selected.any() || data.pending.any() || data.removed.any();
    if (!any && !held.marks) return;
    auto marks = memory::Buffer<std::uint8_t>::zeros(held.count, memory::Category::Render);
    data.selected.for_each([&](std::size_t p) { marks[p] |= 1; });
    data.pending.for_each([&](std::size_t p) { marks[p] |= 2; });
    data.removed.for_each([&](std::size_t p) { marks[p] |= 4; });
    if (held.marks) held.marks.write(marks.data(), marks.bytes());
    else held.marks = GpuBuffer(gl_, marks.data(), marks.bytes(), GpuBuffer::Use::Changing);
}

void SceneRenderer::upload_voxels(maps::ChunkId chunk, std::span<const session::VoxelFace> faces, double resolution) {
    if (faces.empty()) { chunks_.erase(chunk); return; }
    chunks_.insert_or_assign(chunk, Sides{GpuBuffer(gl_, faces.data(), faces.size_bytes()), faces.size(), resolution});
}

std::size_t SceneRenderer::sides() const {
    std::size_t total = 0;
    for (const auto& [_, held] : chunks_) total += held.count;
    return total;
}

void SceneRenderer::tables() {
    gl_.glActiveTexture(GL_TEXTURE0);
    gl_.glBindTexture(GL_TEXTURE_2D, class_colours_.id());
    gl_.glActiveTexture(GL_TEXTURE1);
    gl_.glBindTexture(GL_TEXTURE_2D, object_colours_.id());
}

std::size_t SceneRenderer::draw_voxels(const Eigen::Matrix4d& clip, const Eigen::Vector3d& eye, const Look& look) {
    if (chunks_.empty()) return 0;
    side_program_->bind();
    side_array_->bind();
    tables();
    side_program_->setUniformValue("class_colours", 0);
    side_program_->setUniformValue("by_class", look.colour == Colour::Class);
    side_program_->setUniformValue("range", static_cast<float>(look.height.first), static_cast<float>(look.height.second));
    gl_.glEnableVertexAttribArray(0);
    std::size_t drawn = 0;
    for (const auto& [id, held] : chunks_) {
        const auto corner = maps::chunk_corner(id);
        const double size = held.resolution;
        const Eigen::Vector3d from = Eigen::Vector3d(corner[0], corner[1], corner[2]) * size, centre = from + Eigen::Vector3d::Constant(maps::kChunk * size / 2);
        // a chunk is left out when its ball lies wholly beyond one side of the view
        const double radius = maps::kChunk * size * 0.8661;
        bool outside = false;
        for (int plane = 0; plane < 4 && !outside; ++plane) {
            const Eigen::RowVector4d row = clip.row(3) + (plane % 2 ? -1.0 : 1.0) * clip.row(plane / 2);
            outside = row.head<3>().dot(centre) + row[3] < -radius * row.head<3>().norm();
        }
        if (outside) continue;
        slots_.push_back(id);
        gl_.glUniform1ui(side_program_->uniformLocation("slot"), static_cast<GLuint>(slots_.size()));
        Eigen::Matrix4d place = Eigen::Matrix4d::Identity();
        place.block<3, 3>(0, 0) *= size, place.block<3, 1>(0, 3) = from;
        side_program_->setUniformValue("clip_from_cells", matrix(clip * place));
        const Eigen::Vector3d seen = (eye - from) / size;
        side_program_->setUniformValue("eye", static_cast<float>(seen[0]), static_cast<float>(seen[1]), static_cast<float>(seen[2]));
        side_program_->setUniformValue("heights", static_cast<float>(from[2]), static_cast<float>(size));
        gl_.glBindBuffer(GL_ARRAY_BUFFER, held.faces.id());
        gl_.glVertexAttribIPointer(0, 2, GL_UNSIGNED_INT, sizeof(session::VoxelFace), nullptr);
        gl_.glVertexAttribDivisor(0, 1);
        gl_.glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(held.count));
        drawn += held.count;
    }
    side_array_->release();
    return drawn;
}

void SceneRenderer::set_classes(const labels::ClassList& classes, const std::set<std::uint16_t>& hidden) {
    std::vector<std::uint8_t> rgba(kTable * kTable * 4, 255);
    for (long number = 0; number < kTable * kTable; ++number) {
        const auto rgb = classes.rgb(number);
        const std::size_t at = static_cast<std::size_t>(number) * 4;
        for (std::size_t a = 0; a < 3; ++a) rgba[at + a] = static_cast<std::uint8_t>(rgb[a]);
        rgba[at + 3] = hidden.count(static_cast<std::uint16_t>(number)) ? 0 : 255;
    }
    class_colours_ = colour_table(gl_, rgba);
}

void SceneRenderer::set_lines(const std::vector<Line>& lines) {
    line_count_ = lines.size();
    if (lines.empty()) { lines_ = {}; return; }
    line_origin_ = lines.front().from;
    std::vector<LineVertex> vertices;
    vertices.reserve(lines.size());
    for (const auto& line : lines) {
        LineVertex v{};
        for (int a = 0; a < 3; ++a) {
            v.from[a] = static_cast<float>(line.from[a] - line_origin_[a]), v.to[a] = static_cast<float>(line.to[a] - line_origin_[a]);
            v.rgb[a] = static_cast<float>(line.rgb[static_cast<std::size_t>(a)]) / 255.0f;
        }
        v.width = line.width;
        vertices.push_back(v);
    }
    lines_ = GpuBuffer(gl_, vertices.data(), vertices.size() * sizeof(LineVertex), GpuBuffer::Use::Changing);
}

std::size_t SceneRenderer::points() const {
    std::size_t total = 0;
    for (const auto& [_, held] : frames_) total += held.count;
    return total;
}

void SceneRenderer::resize(int width, int height) {
    if (layer_ && width == width_ && height == height_) return;
    width_ = width, height_ = height;
    colour_ = GpuTexture(gl_, GL_RGBA8, width, height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr, 4);
    which_ = GpuTexture(gl_, GL_RG32UI, width, height, GL_RG_INTEGER, GL_UNSIGNED_INT, nullptr, 8);
    depth_ = GpuTexture(gl_, GL_DEPTH_COMPONENT32F, width, height, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr, 4);
    if (!layer_) gl_.glGenFramebuffers(1, &layer_);
    gl_.glBindFramebuffer(GL_FRAMEBUFFER, layer_);
    gl_.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colour_.id(), 0);
    gl_.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, which_.id(), 0);
    gl_.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth_.id(), 0);
    const GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    gl_.glDrawBuffers(2, both);
    if (gl_.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) throw std::runtime_error("the graphics driver refuses the drawing layer");
}

std::size_t SceneRenderer::draw(const view::Camera& camera, const Look& look, const view::Bounds& bounds, GLuint target, int width, int height,
                                std::size_t step) {
    if (timing_) {  // the time of an earlier draw, once the card has it; never waited for
        GLint done = 0;
        gl_.glGetQueryObjectiv(timer_, GL_QUERY_RESULT_AVAILABLE, &done);
        if (done) {
            GLuint64 nanoseconds = 0;
            gl_.glGetQueryObjectui64v(timer_, GL_QUERY_RESULT, &nanoseconds);
            last_time_ = {static_cast<double>(nanoseconds) / 1e6, timed_points_}, timing_ = false;
        }
    }
    const bool time_this = !timing_;
    if (time_this) gl_.glBeginQuery(GL_TIME_ELAPSED, timer_);
    resize(width, height);
    const double aspect = static_cast<double>(width) / std::max(height, 1);
    const Eigen::Vector3d centre = bounds.empty() ? Eigen::Vector3d(camera.focus()) : bounds.centre();
    const double radius = std::max(bounds.radius(), 1.0);
    const Eigen::Matrix4d projection = camera.projection(aspect, centre, radius), clip = projection * camera.view();

    gl_.glBindFramebuffer(GL_FRAMEBUFFER, layer_);
    gl_.glViewport(0, 0, width, height);
    gl_.glDisable(GL_BLEND);
    gl_.glEnable(GL_DEPTH_TEST);
    gl_.glDepthMask(GL_TRUE);
    gl_.glDepthFunc(GL_LESS);
    const GLfloat ground[4] = {look.background[0], look.background[1], look.background[2], 1.0f}, far_away = 1.0f;
    const GLuint nothing[4] = {0, 0, 0, 0};
    gl_.glClearBufferfv(GL_COLOR, 0, ground);
    gl_.glClearBufferuiv(GL_COLOR, 1, nothing);
    gl_.glClearBufferfv(GL_DEPTH, 0, &far_away);
    gl_.glEnable(GL_PROGRAM_POINT_SIZE);
    point_program_->bind();
    point_array_->bind();
    const auto& range = look.colour == Colour::Intensity ? look.intensity : look.height;
    point_program_->setUniformValue("mode", static_cast<int>(look.colour));
    point_program_->setUniformValue("range", static_cast<float>(range.first), static_cast<float>(range.second));
    point_program_->setUniformValue("point_size", look.point_size);
    point_program_->setUniformValue("class_colours", 0);
    point_program_->setUniformValue("object_colours", 1);
    tables();
    point_program_->setUniformValue("step", static_cast<int>(step));
    point_program_->setUniformValue("brush_colour", static_cast<float>(look.brush_rgb[0]) / 255, static_cast<float>(look.brush_rgb[1]) / 255, static_cast<float>(look.brush_rgb[2]) / 255);
    std::vector<Eigen::Vector4d> cuts;  // of the world
    if (!look.clip.everything()) {
        for (int a = 0; a < 3; ++a) {
            Eigen::Vector4d plane = Eigen::Vector4d::Unit(a);
            plane[3] = -look.clip.low[a], cuts.push_back(plane);
            plane = -Eigen::Vector4d::Unit(a), plane[3] = look.clip.high[a], cuts.push_back(plane);
        }
        if (look.clip.sliced) {
            Eigen::Vector3d pivot = look.clip.centre;
            pivot[look.clip.axis] = look.clip.position;
            const Eigen::Vector3d normal = look.clip.normal() * (look.clip.below ? -1.0 : 1.0);
            cuts.push_back({normal[0], normal[1], normal[2], -normal.dot(pivot)});
        }
    }
    point_program_->setUniformValue("cuts", static_cast<int>(cuts.size()));
    slots_.clear();
    std::size_t drawn = 0;
    const auto stride = [&](std::size_t bytes) { return static_cast<GLsizei>(bytes * step); };
    for (const auto& [frame, held] : frames_) {
        if (!held.count) continue;
        slots_.push_back(frame);
        gl_.glUniform1ui(point_program_->uniformLocation("slot"), static_cast<GLuint>(slots_.size()));
        const Eigen::Vector3d brush = held.pose.block<3, 3>(0, 0).transpose() * (look.brush - held.pose.block<3, 1>(0, 3));
        point_program_->setUniformValue("brush", static_cast<float>(brush[0]), static_cast<float>(brush[1]), static_cast<float>(brush[2]),
                                        look.radius > 0 ? static_cast<float>(look.radius * look.radius) : -1.0f);
        point_program_->setUniformValue("clip_from_points", matrix(clip * held.pose));
        QVector4D cut[7];
        for (std::size_t k = 0; k < cuts.size(); ++k) {
            const Eigen::RowVector4d here = cuts[k].transpose() * held.pose;
            cut[k] = QVector4D(static_cast<float>(here[0]), static_cast<float>(here[1]), static_cast<float>(here[2]), static_cast<float>(here[3]));
        }
        if (!cuts.empty()) point_program_->setUniformValueArray("cut", cut, static_cast<int>(cuts.size()));
        const Eigen::RowVector4d row = held.pose.row(2);
        point_program_->setUniformValue("height_row", static_cast<float>(row[0]), static_cast<float>(row[1]), static_cast<float>(row[2]), static_cast<float>(row[3]));
        gl_.glBindBuffer(GL_ARRAY_BUFFER, held.points.id());
        gl_.glEnableVertexAttribArray(0);
        gl_.glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride(sizeof(io::KittiPoint)), nullptr);
        for (const auto& [place, buffer] : {std::pair<GLuint, const GpuBuffer*>{1, &held.labels}, {2, &held.rgb}}) {
            if (*buffer) {
                gl_.glBindBuffer(GL_ARRAY_BUFFER, buffer->id());
                gl_.glEnableVertexAttribArray(place);
                gl_.glVertexAttribIPointer(place, 1, GL_UNSIGNED_INT, stride(sizeof(std::uint32_t)), nullptr);
            } else {
                gl_.glDisableVertexAttribArray(place);
            }
            point_program_->setUniformValue(place == 1 ? "labeled" : "coloured", static_cast<bool>(*buffer));
        }
        if (held.marks) {
            gl_.glBindBuffer(GL_ARRAY_BUFFER, held.marks.id());
            gl_.glEnableVertexAttribArray(3);
            gl_.glVertexAttribIPointer(3, 1, GL_UNSIGNED_BYTE, stride(1), nullptr);
        } else {
            gl_.glDisableVertexAttribArray(3);
        }
        point_program_->setUniformValue("marked", static_cast<bool>(held.marks));
        const std::size_t count = (held.count + step - 1) / step;
        gl_.glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(count));
        drawn += count;
    }
    point_array_->release();
    drawn += draw_voxels(clip, camera.eye(), look);

    // shaded onto the target, with the depth, so that lines are hidden by points in front of them
    gl_.glBindFramebuffer(GL_FRAMEBUFFER, target);
    gl_.glViewport(0, 0, width, height);
    gl_.glDepthFunc(GL_ALWAYS);
    shade_program_->bind();
    shade_program_->setUniformValue("colours", 0);
    shade_program_->setUniformValue("depths", 1);
    const double near = projection(2, 3) / (projection(2, 2) - 1), far = projection(2, 3) / (projection(2, 2) + 1);
    shade_program_->setUniformValue("planes", static_cast<float>(near), static_cast<float>(far));
    shade_program_->setUniformValue("background", look.background[0], look.background[1], look.background[2]);
    shade_program_->setUniformValue("strength", look.shading ? 1.6f : 0.0f);
    shade_program_->setUniformValue("reach", std::max(1, static_cast<int>(look.point_size / 3.0f + 0.5f)));
    gl_.glActiveTexture(GL_TEXTURE0);
    gl_.glBindTexture(GL_TEXTURE_2D, colour_.id());
    gl_.glActiveTexture(GL_TEXTURE1);
    gl_.glBindTexture(GL_TEXTURE_2D, depth_.id());
    empty_array_->bind();
    gl_.glDrawArrays(GL_TRIANGLES, 0, 3);
    empty_array_->release();

    if (line_count_) {
        Eigen::Matrix4d place = Eigen::Matrix4d::Identity();
        place.block<3, 1>(0, 3) = line_origin_;
        line_program_->bind();
        line_program_->setUniformValue("clip_from_lines", matrix(clip * place));
        line_program_->setUniformValue("view", static_cast<float>(width), static_cast<float>(height));
        line_program_->setUniformValue("scale", 1.0f);
        line_array_->bind();
        gl_.glBindBuffer(GL_ARRAY_BUFFER, lines_.id());
        const std::size_t offsets[4] = {offsetof(LineVertex, from), offsetof(LineVertex, to), offsetof(LineVertex, rgb), offsetof(LineVertex, width)};
        for (GLuint a = 0; a < 4; ++a) {
            gl_.glEnableVertexAttribArray(a);
            gl_.glVertexAttribPointer(a, a == 3 ? 1 : 3, GL_FLOAT, GL_FALSE, sizeof(LineVertex), reinterpret_cast<const void*>(offsets[a]));
            gl_.glVertexAttribDivisor(a, 1);
        }
        gl_.glEnable(GL_BLEND);
        gl_.glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        gl_.glDepthMask(GL_FALSE);
        // faint where points are in front, full where the line itself is
        for (const auto& [test, strength] : {std::pair<GLenum, float>{GL_GREATER, 0.28f}, {GL_LEQUAL, 1.0f}}) {
            gl_.glDepthFunc(test);
            line_program_->setUniformValue("strength", strength);
            gl_.glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(line_count_));
        }
        gl_.glDepthMask(GL_TRUE);
        gl_.glDisable(GL_BLEND);
        line_array_->release();
        line_program_->release();
    }
    gl_.glActiveTexture(GL_TEXTURE0);
    gl_.glDepthFunc(GL_LESS);
    if (time_this) gl_.glEndQuery(GL_TIME_ELAPSED), timing_ = true, timed_points_ = drawn;
    return drawn;
}

std::optional<Picked> SceneRenderer::pick(int x, int y, int reach) {
    if (!layer_ || slots_.empty()) return std::nullopt;
    const int left = std::clamp(x - reach, 0, width_ - 1), right = std::clamp(x + reach, 0, width_ - 1);
    const int low = std::clamp(height_ - 1 - y - reach, 0, height_ - 1), high = std::clamp(height_ - 1 - y + reach, 0, height_ - 1);
    const int columns = right - left + 1, rows = high - low + 1;
    const auto cells = static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows);
    std::vector<std::uint32_t> which(2 * cells);
    std::vector<float> depth(cells);
    gl_.glBindFramebuffer(GL_READ_FRAMEBUFFER, layer_);
    gl_.glPixelStorei(GL_PACK_ALIGNMENT, 4);
    gl_.glReadBuffer(GL_COLOR_ATTACHMENT1);
    gl_.glReadPixels(left, low, columns, rows, GL_RG_INTEGER, GL_UNSIGNED_INT, which.data());
    gl_.glReadPixels(left, low, columns, rows, GL_DEPTH_COMPONENT, GL_FLOAT, depth.data());
    gl_.glReadBuffer(GL_COLOR_ATTACHMENT0);
    std::optional<Picked> out;
    float nearest = 1.0f;
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < columns; ++c) {
            const auto at = static_cast<std::size_t>(r * columns + c);
            const int dx = left + c - x, dy = low + r - (height_ - 1 - y);
            if (dx * dx + dy * dy > reach * reach || !which[2 * at] || which[2 * at] > slots_.size() || depth[at] >= nearest) continue;
            nearest = depth[at];
            out = Picked{slots_[which[2 * at] - 1], which[2 * at + 1]};
        }
    return out;
}

}  // namespace mapbarber::app
