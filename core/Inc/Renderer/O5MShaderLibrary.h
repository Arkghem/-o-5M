#ifndef O5M_SHADER_LIBRARY_H
#define O5M_SHADER_LIBRARY_H

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

#include <vulkan/vulkan.hpp>

#include "RHI/O5MDevice.h"
#include "RHI/O5MPipeline.h"
#include "Resources/O5MShaderResource.h"

// Loads GLSL from the shader tree (include-expanded by O5MReadShaderSource,
// compiled at runtime by shaderc) and turns modules into pipelines. Modules
// stay alive for the whole process, which is also the hook point for the P6
// hot reload: a reloaded module only has to rebuild the pipelines naming it.
class O5MShaderLibrary {
public:
    O5MShaderLibrary(O5MDevice& device, std::string shaderRoot);

    // Paths are relative to shaderRoot with "/" separators and cached by path.
    // The stage comes from the extension (.vert / .frag / .comp). Throws with
    // the shaderc diagnostics on a compile error.
    O5MShaderResource& load(const std::string& relPath);
    // Same, for files whose extension does not name a stage (".glsl" compute).
    O5MShaderResource& loadAs(const std::string& relPath, vk::ShaderStageFlagBits stage);

    // Creates the pipeline once and returns the cached one on later calls.
    // Calling again with the same name but different shaders throws.
    O5MPipeline& graphics(const std::string& name, const std::string& vertPath,
                          const std::string& fragPath, O5MPipelineSpec spec);
    O5MPipeline& compute(const std::string& name, const std::string& compPath,
                         O5MPipelineSpec spec);

    // nullptr when no pipeline of that name exists.
    O5MPipeline* find(const std::string& name);

    [[nodiscard]] const std::string& shaderRoot(void) const { return m_shaderRoot; }
    [[nodiscard]] O5MDevice& device(void) const { return m_device; }

private:
    struct Entry {
        std::unique_ptr<O5MPipeline> pipeline;
        std::string shaderKey;   // "<vert>|<frag>" or "<comp>"
    };

    O5MShaderResource& getOrLoad(const std::string& relPath, vk::ShaderStageFlagBits stage);

    O5MDevice& m_device;
    std::string m_shaderRoot;
    std::unordered_map<std::string, std::unique_ptr<O5MShaderResource>> m_shaders;
    std::unordered_map<std::string, Entry> m_pipelines;
};

#endif // !O5M_SHADER_LIBRARY_H
