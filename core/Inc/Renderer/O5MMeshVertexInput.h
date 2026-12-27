#ifndef O5M_MESH_VERTEX_INPUT_H
#define O5M_MESH_VERTEX_INPUT_H

#include <cstddef>
#include <vector>

#include <vulkan/vulkan.hpp>

#include "RHI/O5MPipeline.h"
#include "Resources/O5MMeshResource.h"

// The engine's vertex contract, generated from O5MMeshResource::Vertex so the
// pipeline and the mesh can never disagree:
//   location 0  position  vec3 (read as R32G32B32A32, w is the colour's x)
//   location 1  normal    vec4
//   location 2  tangent   vec3 (read as R32G32B32A32)
//   location 3  uv        vec2
// One interleaved binding, stride sizeof(Vertex). Shaders declare
// aPos / aNormal / aTangent / aUV in this order (vec3 inputs on 4-component
// attributes are fine: the extra component is ignored).
struct O5MMeshVertexInput {
    vk::VertexInputBindingDescription binding;
    std::vector<vk::VertexInputAttributeDescription> attributes;

    O5MMeshVertexInput(void)
        : binding(0, sizeof(O5MMeshResource::Vertex), vk::VertexInputRate::eVertex),
          attributes({
              {0, 0, vk::Format::eR32G32B32A32Sfloat,
               static_cast<uint32_t>(offsetof(O5MMeshResource::Vertex, m_pos))},
              {1, 0, vk::Format::eR32G32B32A32Sfloat,
               static_cast<uint32_t>(offsetof(O5MMeshResource::Vertex, m_norm))},
              {2, 0, vk::Format::eR32G32B32A32Sfloat,
               static_cast<uint32_t>(offsetof(O5MMeshResource::Vertex, m_tangent))},
              {3, 0, vk::Format::eR32G32B32Sfloat,
               static_cast<uint32_t>(offsetof(O5MMeshResource::Vertex, m_texCoord))},
          }) {}

    // Fills a pipeline spec in place.
    void apply(O5MPipelineSpec& spec) const {
        spec.vertexBindings = {binding};
        spec.vertexAttributes = attributes;
    }
};

#endif // !O5M_MESH_VERTEX_INPUT_H
