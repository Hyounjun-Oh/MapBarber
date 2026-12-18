// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "gpu.hpp"

#include <QOpenGLContext>
#include <algorithm>
#include <atomic>

namespace mapbarber::app {

namespace {
std::atomic<std::size_t> held{0};
}

std::size_t gpu_bytes() noexcept { return held.load(std::memory_order_relaxed); }
void book_gpu(std::ptrdiff_t change) noexcept { held.fetch_add(static_cast<std::size_t>(change), std::memory_order_relaxed); }

GpuBuffer::GpuBuffer(Gl& gl, const void* data, std::size_t bytes, Use use) : gl_(&gl), bytes_(bytes) {
    // glBufferStorage is OpenGL 4.4 or ARB_buffer_storage. NVIDIA's driver keeps a second copy of every ordinary
    // buffer in main memory (330 MB for 154 KITTI-sized frames); of an immutable one it does not.
    using BufferStorage = void(QOPENGLF_APIENTRYP)(GLenum, GLsizeiptr, const void*, GLbitfield);
    auto* context = QOpenGLContext::currentContext();
    const bool offered = context->format().version() >= std::pair(4, 4) || context->hasExtension("GL_ARB_buffer_storage");
    const auto storage = offered ? reinterpret_cast<BufferStorage>(context->getProcAddress("glBufferStorage")) : nullptr;
    gl.glGenBuffers(1, &id_);
    gl.glBindBuffer(GL_ARRAY_BUFFER, id_);
    if (use == Use::Fixed && storage && bytes) storage(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(bytes), data, 0);
    else gl.glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(bytes), data, use == Use::Fixed ? GL_STATIC_DRAW : GL_DYNAMIC_DRAW);
    book_gpu(static_cast<std::ptrdiff_t>(bytes_));
}

void GpuBuffer::write(const void* data, std::size_t bytes) {
    gl_->glBindBuffer(GL_ARRAY_BUFFER, id_);
    gl_->glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(std::min(bytes, bytes_)), data);
}

void GpuBuffer::release() noexcept {
    if (!id_) return;
    gl_->glDeleteBuffers(1, &id_);
    book_gpu(-static_cast<std::ptrdiff_t>(bytes_));
    id_ = 0, bytes_ = 0;
}

GpuTexture::GpuTexture(Gl& gl, GLint format, int width, int height, GLenum layout, GLenum type, const void* data, std::size_t pixel_bytes)
    : gl_(&gl), bytes_(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * pixel_bytes) {
    gl.glGenTextures(1, &id_);
    gl.glBindTexture(GL_TEXTURE_2D, id_);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, format, width, height, 0, layout, type, data);
    for (const GLenum wrap : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) gl.glTexParameteri(GL_TEXTURE_2D, wrap, GL_CLAMP_TO_EDGE);
    for (const GLenum filter : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) gl.glTexParameteri(GL_TEXTURE_2D, filter, GL_NEAREST);
    book_gpu(static_cast<std::ptrdiff_t>(bytes_));
}

void GpuTexture::release() noexcept {
    if (!id_) return;
    gl_->glDeleteTextures(1, &id_);
    book_gpu(-static_cast<std::ptrdiff_t>(bytes_));
    id_ = 0, bytes_ = 0;
}

}  // namespace mapbarber::app
