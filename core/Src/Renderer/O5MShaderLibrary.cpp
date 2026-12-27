#include "Renderer/O5MShaderLibrary.h"

#include <stdexcept>
#include <utility>

#include "Resources/O5MShaderSource.h"

namespace {

bool endsWith(const std::string& value, const char* suffix) {
    const size_t n = std::char_traits<char>::length(suffix);
    return value.size() >= n && value.compare(value.size() - n, n, suffix) == 0;
}

} // namespace

O5MShaderLibrary::O5MShaderLibrary(O5MDevice& device, std::string shaderRoot)
    : m_device(device), m_shaderRoot(std::move(shaderRoot)) {}

O5MShaderResource& O5MShaderLibrary::load(const std::string& relPath) {
    if (endsWith(relPath, ".vert"))
        return getOrLoad(relPath, vk::ShaderStageFlagBits::eVertex);
    if (endsWith(relPath, ".frag"))
        return getOrLoad(relPath, vk::ShaderStageFlagBits::eFragment);
    if (endsWith(relPath, ".comp"))
        return getOrLoad(relPath, vk::ShaderStageFlagBits::eCompute);
    throw std::invalid_argument("O5MShaderLibrary: cannot infer the shader stage of '" +
                                relPath + "'; use loadAs()");
}

O5MShaderResource& O5MShaderLibrary::loadAs(const std::string& relPath,
                                            vk::ShaderStageFlagBits stage) {
    return getOrLoad(relPath, stage);
}

O5MShaderResource& O5MShaderLibrary::getOrLoad(const std::string& relPath,
                                               vk::ShaderStageFlagBits stage) {
    const auto it = m_shaders.find(relPath);
    if (it != m_shaders.end()) {
        if (it->second->getStage() != stage)
            throw std::invalid_argument("O5MShaderLibrary: '" + relPath +
                                        "' is already loaded with a different stage");
        return *it->second;
    }

    auto shader = std::make_unique<O5MShaderResource>(relPath, stage, m_device);
    const std::string path = m_shaderRoot + "/" + relPath;
    // setData() takes a non-owning view, so `source` must outlive load().
    std::string source = O5MReadShaderSource(path, m_shaderRoot);   // throws when missing
    shader->setData(source.data(), source.size());
    shader->load();   // throws with the shaderc message on a compile error
    return *m_shaders.emplace(relPath, std::move(shader)).first->second;
}

O5MPipeline& O5MShaderLibrary::graphics(const std::string& name, const std::string& vertPath,
                                        const std::string& fragPath, O5MPipelineSpec spec) {
    const auto it = m_pipelines.find(name);
    if (it != m_pipelines.end()) {
        if (it->second.shaderKey != vertPath + "|" + fragPath)
            throw std::invalid_argument("O5MShaderLibrary: pipeline '" + name +
                                        "' already exists with different shaders");
        return *it->second.pipeline;
    }

    auto pipeline = std::make_unique<O5MPipeline>(m_device, std::move(spec));
    pipeline->createPipeline(load(vertPath).getShaderModule(),
                             load(fragPath).getShaderModule());
    return *m_pipelines
        .emplace(name, Entry{std::move(pipeline), vertPath + "|" + fragPath})
        .first->second.pipeline;
}

O5MPipeline& O5MShaderLibrary::compute(const std::string& name, const std::string& compPath,
                                       O5MPipelineSpec spec) {
    const auto it = m_pipelines.find(name);
    if (it != m_pipelines.end()) {
        if (it->second.shaderKey != compPath)
            throw std::invalid_argument("O5MShaderLibrary: pipeline '" + name +
                                        "' already exists with a different shader");
        return *it->second.pipeline;
    }

    auto pipeline = std::make_unique<O5MPipeline>(m_device, std::move(spec));
    pipeline->createComputePipeline(
        getOrLoad(compPath, vk::ShaderStageFlagBits::eCompute).getShaderModule());
    return *m_pipelines.emplace(name, Entry{std::move(pipeline), compPath})
        .first->second.pipeline;
}

O5MPipeline* O5MShaderLibrary::find(const std::string& name) {
    const auto it = m_pipelines.find(name);
    return it == m_pipelines.end() ? nullptr : it->second.pipeline.get();
}
