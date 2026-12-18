// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Graphics memory with owners: buffers, textures and the count of bytes they take. Graphics memory is not main
// memory, so it is counted here and not in the Ledger. Everything here needs the OpenGL context to be current.
#pragma once

#include <QOpenGLFunctions_3_3_Core>
#include <cstddef>
#include <utility>

namespace mapbarber::app {

using Gl = QOpenGLFunctions_3_3_Core;

std::size_t gpu_bytes() noexcept;  // held by all GpuBuffer and GpuTexture objects
void book_gpu(std::ptrdiff_t change) noexcept;

class GpuBuffer {
public:
    enum class Use { Fixed, Changing };  // Fixed: never written again, so the driver needs no copy in main memory
    GpuBuffer() = default;
    GpuBuffer(Gl& gl, const void* data, std::size_t bytes, Use use = Use::Fixed);
    ~GpuBuffer() { release(); }
    GpuBuffer(GpuBuffer&& other) noexcept { *this = std::move(other); }
    GpuBuffer& operator=(GpuBuffer&& other) noexcept {
        if (this != &other) {
            release();
            gl_ = std::exchange(other.gl_, nullptr), id_ = std::exchange(other.id_, 0), bytes_ = std::exchange(other.bytes_, 0);
        }
        return *this;
    }
    void write(const void* data, std::size_t bytes);  // of a Changing buffer, from its start
    GLuint id() const noexcept { return id_; }
    std::size_t bytes() const noexcept { return bytes_; }
    explicit operator bool() const noexcept { return id_ != 0; }

private:
    void release() noexcept;
    Gl* gl_ = nullptr;
    GLuint id_ = 0;
    std::size_t bytes_ = 0;
};

class GpuTexture {
public:
    GpuTexture() = default;
    // Nearest sampling, clamped edges; `data` may be null.
    GpuTexture(Gl& gl, GLint format, int width, int height, GLenum layout, GLenum type, const void* data, std::size_t pixel_bytes);
    ~GpuTexture() { release(); }
    GpuTexture(GpuTexture&& other) noexcept { *this = std::move(other); }
    GpuTexture& operator=(GpuTexture&& other) noexcept {
        if (this != &other) {
            release();
            gl_ = std::exchange(other.gl_, nullptr), id_ = std::exchange(other.id_, 0), bytes_ = std::exchange(other.bytes_, 0);
        }
        return *this;
    }
    GLuint id() const noexcept { return id_; }

private:
    void release() noexcept;
    Gl* gl_ = nullptr;
    GLuint id_ = 0;
    std::size_t bytes_ = 0;
};

}  // namespace mapbarber::app
