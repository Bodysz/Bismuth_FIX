#define GLAD_API_CALL
#include "gl.hpp"

struct CastableFuncPtr {
    void* ptr;

    template <typename T>
    operator T() {
        return (T)ptr;
    }
};

static bool loaded = false;

inline void* glGetProcAddressRaw(const char* name) {
    return (void*)wglGetProcAddress(name);
}

inline CastableFuncPtr glGetProcAddress(const char* name) {
    return (CastableFuncPtr)glGetProcAddressRaw(name);
}

bool hasLoadedNewerOpenGLFunctions() {
    return loaded;
}

void loadNewerOpenGLFunctions() {
    glMultiDrawElementsIndirect = glGetProcAddress("glMultiDrawElementsIndirect");
    glMultiDrawArraysIndirect = glGetProcAddress("glMultiDrawArraysIndirect");
    glDispatchCompute = glGetProcAddress("glDispatchCompute");
    glDispatchComputeIndirect = glGetProcAddress("glDispatchComputeIndirect");
    glSpecializeShader = glGetProcAddress("glSpecializeShader");
    glGetProgramResourceIndex = glGetProcAddress("glGetProgramResourceIndex");
    glShaderStorageBlockBinding = glGetProcAddress("glShaderStorageBlockBinding");

    loaded = true;
}

bool hasOpenGLExtension(std::string_view name) {
    int count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);

    for (int i = 0; i < count; i++) {
        auto extension = (const char*)glGetStringi(GL_EXTENSIONS, i);
        if (extension && name == extension)
            return true;
    }

    return false;
}

bool enableBackgroundCompilation() {
    const char* name = nullptr;
    if (hasOpenGLExtension("GL_KHR_parallel_shader_compile"))
        name = "glMaxShaderCompilerThreadsKHR";
    else if (hasOpenGLExtension("GL_ARB_parallel_shader_compile"))
        name = "glMaxShaderCompilerThreadsARB";
    else
        return false;

    void (*setMaxThreads)(GLuint) = glGetProcAddress(name);
    if (!setMaxThreads)
        return false;

    // As many as it wants to use. NVIDIA drivers only use other threads after this has been called.
    setMaxThreads(0xFFFFFFFF);
    return true;
}

static int storedVAO;

void storeVAO() {
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &storedVAO);
}

void restoreVAO() {
    glBindVertexArray(storedVAO);
}