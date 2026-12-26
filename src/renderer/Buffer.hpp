#pragma once

#include <common.hpp>
#include <span>

class Buffer {
public:
    ~Buffer();

    inline usize getSize() const { return size; }
    inline u32 getId() const { return id; }

    void read(void* data, usize size, usize offset = 0);

    void write(const void* data, usize size, usize offset = 0);

    /*
        Replaces the whole content of the buffer. The buffer grows if
        it's too small. This doesn't have to wait for the GPU to be
        done with the previous content.
    */
    void replace(const void* data, usize size);

    template <typename T>
    void replace(const std::vector<T>& vector) {
        replace(vector.data(), vector.size() * sizeof(T));
    }

    inline void bindAs(GLenum binding) {
        glBindBuffer(binding, id);
    }

    inline void bindAsUniformBuffer(u32 binding) {
        glBindBufferBase(GL_UNIFORM_BUFFER, binding, id);
    }

    inline void bindAsStorageBuffer(u32 binding) {
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, id);
    }

public:
    static UPtr<Buffer> create(const char* name, usize size, GLenum usage, const void* data = nullptr);

    /*
        Buffer to be written to once by the CPU
        and used by the GPU
    */
    inline static UPtr<Buffer> createStaticDraw(const char* name, const void* data, usize size) {
        return create(name, size, GL_STATIC_DRAW, data);
    }

    template <typename T>
    inline static UPtr<Buffer> createStaticDraw(const char* name, const std::vector<T>& vector) {
        return createStaticDraw(name, vector.data(), vector.size() * sizeof(T));
    }

    /*
        Buffer to be written to many times repeatedly by the CPU
        and used by the GPU
    */
    inline static UPtr<Buffer> createDynamicDraw(const char* name, usize size) {
        return create(name, size, GL_DYNAMIC_DRAW);
    }

    /*
        Buffer to be written to and read from by the GPU exclusively
    */
    inline static UPtr<Buffer> createGPUExclusive(const char* name, usize size) {
        return create(name, size, GL_DYNAMIC_COPY);
    }

private:
    usize size = 0;
    u32 id = 0;
    GLenum usage = 0;
};
