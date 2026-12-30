#include "Shader.hpp"
#include "Geode/cocos/platform/win32/CCGL.h"
#include "common.hpp"

#include <Geode/Geode.hpp>
#include <memory>
#include <optional>
#include <sstream>

using namespace geode;

Shader::~Shader() {
    deleteStages();
    if (program)
        glDeleteProgram(program);
}

void printErrorLog(std::string str) {
    char* log = str.data();
    char* start = log;

    while (*log) {
        if (*log == '\n') {
            *log = 0;
            log::error("    {}", start);
            start = log + 1;
        }
        log++;
    }

    if (*start != 0)
        log::error("    {}", start);
}

/*
    Copies the shader together with all of the headers it includes, since
    drivers have no way to find them. They can do everything else that has
    to do with macros on their own.
*/
static bool addShaderFile(const asp::fs::Path& path, std::string& code) {
    auto source = readResourceFile(path);
    if (!source) {
        log::error("could not find shader file at: {}", path);
        return false;
    }

    // Error messages have the right file and line this way, other drivers only accept numbers
    auto addLineMarker = [&](u32 line) {
        if (isNVidiaGPU())
            code += fmt::format("#line {} \"{}\"\n", line, path.string());
    };

    addLineMarker(1);

    std::istringstream stream(source.value());
    std::string line;

    for (u32 number = 1; std::getline(stream, line); number++) {
        if (line.ends_with('\r'))
            line.pop_back();

        // This is only there for text editors
        if (line.starts_with("#extension GL_ARB_shading_language_include"))
            line.clear();

        if (!line.starts_with("#include")) {
            code += line + "\n";
            continue;
        }

        // The other ones are only for the C++ side of the headers
        auto start = line.find('"');
        auto end   = line.rfind('"');
        if (start == std::string::npos || start == end) {
            code += "\n";
            continue;
        }

        if (!addShaderFile(line.substr(start + 1, end - start - 1), code))
            return false;

        addLineMarker(number + 1);
    }

    return true;
}

static std::optional<std::string> readShaderFile(const asp::fs::Path& path, const std::string& preCode) {
    std::string code = "#version 430\n" + preCode;
    if (!addShaderFile(path, code))
        return std::nullopt;
    return code;
}

static bool isShaderSuccessOrPrintError(u32 shader, i32 type) {
    i32 success;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        char log[512];
        glGetShaderInfoLog(shader, 512, NULL, log);
        const char* shaderType;
        switch (type) {
        case GL_VERTEX_SHADER: shaderType = "vertex"; break;
        case GL_FRAGMENT_SHADER: shaderType = "fragment"; break;
        case GL_COMPUTE_SHADER: shaderType = "compute"; break;
        }
        geode::log::error("failed to compile {} shader:", shaderType);
        printErrorLog(log);
        return false;
    }
    return true;
}

static bool isProgramSuccessOrPrintError(u32 program) {
    i32 success;
    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        char log[512];
        glGetProgramInfoLog(program, 512, NULL, log);
        geode::log::error("Failed to link shader program:");
        printErrorLog(log);
        return false;
    }
    return true;
}

static inline std::string generatePreCode(std::map<std::string, std::string> macroVariables) {
    std::string preCode = "#define GLSL\n";
    for (auto [k, v] : macroVariables)
        preCode += "#define " + k + " " + v + "\n";
    return preCode;
}

static UPtr<Shader> waitFor(UPtr<Shader> shader) {
    return shader && shader->finish() ? std::move(shader) : nullptr;
}

UPtr<Shader> Shader::create(
    const asp::fs::Path& vertexPath,
    const asp::fs::Path& fragmentPath,
    std::map<std::string, std::string> macroVariables
) {
    return waitFor(start(vertexPath, fragmentPath, std::move(macroVariables)));
}

UPtr<Shader> Shader::createCompute(const asp::fs::Path& path, std::map<std::string, std::string> macroVariables) {
    return waitFor(startCompute(path, std::move(macroVariables)));
}

UPtr<Shader> Shader::start(
    const asp::fs::Path& vertexPath,
    const asp::fs::Path& fragmentPath,
    std::map<std::string, std::string> macroVariables
) {
    auto preCode = generatePreCode(macroVariables);

    auto vertexSource   = readShaderFile(vertexPath, preCode);
    auto fragmentSource = readShaderFile(fragmentPath, preCode);

    if (!vertexSource || !fragmentSource)
        return nullptr;

    auto ret = std::make_unique<Shader>();
    ret->addStage(GL_VERTEX_SHADER, vertexSource.value());
    ret->addStage(GL_FRAGMENT_SHADER, fragmentSource.value());
    ret->link(fragmentPath.string());
    return ret;
}

UPtr<Shader> Shader::startCompute(const asp::fs::Path& path, std::map<std::string, std::string> macroVariables) {
    auto source = readShaderFile(path, generatePreCode(macroVariables));
    if (!source)
        return nullptr;

    auto ret = std::make_unique<Shader>();
    ret->addStage(GL_COMPUTE_SHADER, source.value());
    ret->link(path.string());
    return ret;
}

void Shader::addStage(i32 type, const std::string& code) {
    const char* source = code.c_str();

    u32 shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    stages.push_back({ type, shader });
}

void Shader::link(const std::string& name) {
    program = glCreateProgram();
    for (auto& stage : stages)
        glAttachShader(program, stage.shader);

    label = fmt::format("{}/{}", Mod::get()->getID(), name);
    glObjectLabel(GL_PROGRAM, program, label.size(), label.c_str());

    // Everything after this that has to do with the program makes the driver finish it first
    glLinkProgram(program);
}

bool Shader::isReady() const {
    i32 isDone = GL_TRUE;
    glGetProgramiv(program, GL_COMPLETION_STATUS, &isDone);
    return isDone;
}

bool Shader::finish() {
    bool isValid = true;
    for (auto& stage : stages)
        isValid = isShaderSuccessOrPrintError(stage.shader, stage.type) && isValid;

    if (isValid)
        isValid = isProgramSuccessOrPrintError(program);

    deleteStages();
    return isValid;
}

void Shader::deleteStages() {
    for (auto& stage : stages)
        glDeleteShader(stage.shader);
    stages.clear();
}

bool Shader::exists() const {
    return getObjectLabel(GL_PROGRAM, program) == label;
}

void Shader::abandon() {
    program = 0;
    stages.clear();
}

static void bindBufferToShader(u32 program, u32 index, u32 binding, bool ssbo) {
    if (ssbo)
        glShaderStorageBlockBinding(program, index, binding);
    else
        glUniformBlockBinding(program, index, binding);
}

u32 Shader::getBufferBinding(const char* name, bool ssbo) {
    auto it = bufferBindings.find(name);
    if (it != bufferBindings.end()) {
        bindBufferToShader(program, it->second.index, it->second.binding, ssbo);
        return it->second.binding;
    }

    u32 binding = bufferBindingCounter++;

    u32 index;
    if (ssbo)
        index = glGetProgramResourceIndex(program, GL_SHADER_STORAGE_BLOCK, name);
    else
        index = glGetUniformBlockIndex(program, name);

    bindBufferToShader(program, index, binding, ssbo);
    
    bufferBindings[name] = {binding, index};
    return binding;
}

void Shader::setMatrix4(u32 location, const float* data) {
    use();
    glUniformMatrix4fv(location, 1, GL_FALSE, data);
}

void Shader::setInt(u32 location, i32 value) {
    use();
    glUniform1i(location, value);
}

void Shader::setUInt(u32 location, u32 value) {
    use();
    glUniform1ui(location, value);
}

void Shader::setFloat(u32 location, float value) {
    use();
    glUniform1f(location, value);
}

void Shader::setVec2(u32 location, glm::vec2 value) {
    use();
    glUniform2f(location, value.x, value.y);
}

void Shader::setVec3(u32 location, glm::vec3 value) {
    use();
    glUniform3f(location, value.x, value.y, value.z);
}

void Shader::setVec4(u32 location, glm::vec4 value) {
    use();
    glUniform4f(location, value.x, value.y, value.z, value.w);
}

void Shader::setTexture(u32 location, i32 id, u32 texture) {
    use();
    glActiveTexture(GL_TEXTURE0 + id);
    glBindTexture(GL_TEXTURE_2D, texture);
    setInt(location, id);
}

void Shader::setTextureArray(u32 location, i32 count, u32* textures) {
    use();
    glUniform1iv(location, count, (i32*)textures);

    for (i32 i = 0; i < count; i++) {
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, textures[i]);
    }
}

void Shader::setTextureArray(u32 location, i32 count, cocos2d::CCTexture2D** textures) {
    use();
    std::vector<i32> integers;
    integers.resize(count);

    for (i32 i = 0; i < count; i++)
        integers[i] = i;

    glUniform1iv(location, count, integers.data());

    for (i32 i = 0; i < count; i++) {
        if (textures[i] == nullptr)
            continue;

        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, textures[i]->getName());
    }
}
