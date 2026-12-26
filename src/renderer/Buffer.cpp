#include "Buffer.hpp"

using namespace geode::prelude;

// Nothing else in the game uses this binding point, so there is
// no need to restore what was bound to it before.
#define TRANSFER_TARGET GL_COPY_WRITE_BUFFER

// Some drivers don't like empty buffers being bound
#define MIN_BUFFER_SIZE 256

Buffer::~Buffer() {
    glDeleteBuffers(1, &id);
}

void Buffer::read(void* data, usize size, usize offset) {
    if (size == 0) return;

    bindAs(TRANSFER_TARGET);
    glGetBufferSubData(TRANSFER_TARGET, offset, size, data);
}

void Buffer::write(const void* data, usize size, usize offset) {
    if (size == 0) return;

    bindAs(TRANSFER_TARGET);
    glBufferSubData(TRANSFER_TARGET, offset, size, data);
}

void Buffer::replace(const void* data, usize size) {
    if (size == 0) return;

    if (size > this->size)
        this->size = std::max(size, this->size * 2);

    bindAs(TRANSFER_TARGET);
    glBufferData(TRANSFER_TARGET, this->size, nullptr, usage);
    glBufferSubData(TRANSFER_TARGET, 0, size, data);
}

UPtr<Buffer> Buffer::create(const char* name, usize size, GLenum usage, const void* data) {
    auto ret = std::make_unique<Buffer>();
    ret->size  = std::max<usize>(size, MIN_BUFFER_SIZE);
    ret->usage = usage;

    glGenBuffers(1, &ret->id);
    ret->bindAs(TRANSFER_TARGET);
    glBufferData(TRANSFER_TARGET, ret->size, nullptr, usage);

    if (data && size > 0)
        glBufferSubData(TRANSFER_TARGET, 0, size, data);

    glObjectLabel(GL_BUFFER, ret->id, strlen(name), name);
    return ret;
}
