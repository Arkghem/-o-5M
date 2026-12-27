#include "Renderer/O5MModelLibrary.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <utility>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "RHI/O5MDevice.h"
#include "Renderer/O5MMaterialLibrary.h"
#include "Resources/O5MMaterialResource.h"
#include "Resources/O5MMeshResource.h"
#include "Resources/O5MTextureResource.h"
#include "Scene/O5MEntity.h"
#include "Scene/O5MMeshComponent.h"
#include "Scene/O5MTransformComponent.h"
#include "Scene/O5MWorld.h"

namespace {

namespace fs = std::filesystem;

std::vector<uint8_t> readBinaryFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in)
        throw std::runtime_error("cannot open " + path.string());
    const std::streamoff size = in.tellg();
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    in.seekg(0);
    if (size > 0)
        in.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!in)
        throw std::runtime_error("cannot read " + path.string());
    return bytes;
}

// Decomposes a TRS matrix -- exactly what a glTF node transform is -- into
// its parts. (glm::decompose lives in an experimental GTX extension.) A
// mirrored matrix would lose its handedness here; glTF nodes do not use one.
bool decomposeTRS(const glm::mat4& matrix, glm::vec3& position, glm::quat& rotation,
                  glm::vec3& scale) {
    const glm::vec3 xAxis = glm::vec3(matrix[0]);
    const glm::vec3 yAxis = glm::vec3(matrix[1]);
    const glm::vec3 zAxis = glm::vec3(matrix[2]);
    scale = glm::vec3(glm::length(xAxis), glm::length(yAxis), glm::length(zAxis));
    if (scale.x == 0.f || scale.y == 0.f || scale.z == 0.f)
        return false;
    position = glm::vec3(matrix[3]);
    rotation = glm::quat_cast(glm::mat3(xAxis / scale.x, yAxis / scale.y, zAxis / scale.z));
    return true;
}

} // namespace

O5MModelLibrary::O5MModelLibrary(O5MDevice& device, std::string assetRoot, O5MWorld& world,
                                 O5MMaterialLibrary& materials)
    : m_device(device), m_assetRoot(std::move(assetRoot)), m_world(world),
      m_materials(materials) {}

O5MModelLibrary::~O5MModelLibrary(void) {
    // O5MModelAsset::release() walks its owned ids backwards: meshes die
    // before the materials and textures they reference.
    for (auto it = m_assets.rbegin(); it != m_assets.rend(); ++it)
        (*it)->release();
}

const O5MModel& O5MModelLibrary::load(const std::string& relPath) {
    const fs::path path = fs::path(m_assetRoot) / fs::path(relPath);
    const std::string name = path.filename().string();
    const std::vector<uint8_t> bytes = readBinaryFile(path);

    auto asset = std::make_unique<O5MModelAsset>(
        O5MModelAsset::importGLB(m_device, name, bytes, path.parent_path().string()));
    if (!asset->isValid() || asset->meshes().empty())
        throw std::runtime_error("O5MModelLibrary: '" + relPath + "' produced no mesh");

    auto model = std::make_unique<O5MModel>();
    model->name = name;
    model->asset = asset.get();

    // Materials first: every part's material is resolved through the table
    // when the collector assigns DrawItem::materialIndex.
    for (const auto& material : asset->materials()) {
        if (material)
            m_materials.add(material);
    }
    if (asset->defaultMaterial())
        m_materials.add(asset->defaultMaterial());

    size_t index = 0;
    for (const O5MModelPart& part : asset->parts()) {
        if (!part.mesh)
            continue;
        const O5MEntityHandle handle = m_world.createEntity(name + "/part" + std::to_string(index));
        O5MEntity* entity = m_world.getEntity(handle);
        O5MTransformComponent* transform = entity->addComponent<O5MTransformComponent>();
        glm::vec3 position, scale;
        glm::quat rotation;
        if (decomposeTRS(part.worldTransform, position, rotation, scale)) {
            transform->setPosition(position);
            transform->setRotation(rotation);
            transform->setScale(scale);
        }
        // A mesh none of whose submeshes declares a material (a GLB without
        // materials) takes the asset's default material, so the collector can
        // always resolve a table index for it.
        bool needsDefaultMaterial = true;
        if (const O5MMeshResource* mesh = part.mesh.get()) {
            for (const O5MMeshResource::SubMesh& sub : mesh->getSubMeshes()) {
                if (sub.material) {
                    needsDefaultMaterial = false;
                    break;
                }
            }
        }
        entity->addComponent<O5MMeshComponent>(
            part.mesh, needsDefaultMaterial ? asset->defaultMaterial()
                                            : O5MResourceHandle<O5MMaterialResource>{});
        model->entities.push_back(handle);
        ++index;
    }

    std::cout << "[ok] imported " << name << ": " << asset->meshes().size() << " meshes, "
              << asset->materials().size() << " materials, " << asset->textures().size()
              << " textures, " << model->entities.size() << " entities\n";

    m_assets.push_back(std::move(asset));
    m_models.push_back(std::move(model));
    return *m_models.back();
}

void O5MModelLibrary::dump(const O5MModel& model, std::ostream& out) {
    const O5MModelAsset& asset = *model.asset;
    out << "[model] " << model.name << " meshes=" << asset.meshes().size()
        << " materials=" << asset.materials().size() << " textures=" << asset.textures().size()
        << " parts=" << asset.parts().size() << "\n";

    for (size_t i = 0; i < asset.meshes().size(); ++i) {
        const O5MMeshResource* mesh = asset.meshes()[i].get();
        if (!mesh) {
            out << "  mesh[" << i << "] <empty>\n";
            continue;
        }
        const glm::vec4 bounds = mesh->getBoundsSphere();
        out << "  mesh[" << i << "] v=" << mesh->getVertexCount() << " i=" << mesh->getIndexCount()
            << " submeshes=" << mesh->getSubMeshes().size() << " bounds=" << bounds.x << ","
            << bounds.y << "," << bounds.z << " r=" << bounds.w << "\n";
        for (size_t s = 0; s < mesh->getSubMeshes().size(); ++s) {
            const auto& sub = mesh->getSubMeshes()[s];
            out << "    sub[" << s << "] first=" << sub.firstIndex << " count=" << sub.indexCount
                << " material=" << (sub.material.get() ? "valid" : "null") << "\n";
        }
    }

    for (size_t i = 0; i < asset.materials().size(); ++i) {
        const O5MMaterialResource* material = asset.materials()[i].get();
        if (!material) {
            out << "  material[" << i << "] <empty>\n";
            continue;
        }
        const auto& params = material->getMaterialParams();
        const auto& slots = material->getTextures();
        out << "  material[" << i << "] " << material->getName() << " albedo=("
            << params.albedoFactor.r << "," << params.albedoFactor.g << ","
            << params.albedoFactor.b << "," << params.albedoFactor.w << ") mr=("
            << params.mrFactor.x << "," << params.mrFactor.y << ")\n";
        const auto logSlot = [&out](const char* slotName, const auto& handle) {
            const O5MTextureResource* texture = handle.get();
            if (!texture) {
                out << "    " << slotName << "=none\n";
                return;
            }
            out << "    " << slotName << "=" << texture->getWidth() << "x" << texture->getHeight()
                << " "
                << (texture->getColorSpace() == O5MTextureColorSpace::Srgb ? "sRGB" : "linear")
                << "\n";
        };
        logSlot("baseColor", slots.baseColor);
        logSlot("metallicRoughness", slots.metallicRoughness);
        logSlot("normal", slots.normal);
        logSlot("occlusion", slots.occlusion);
        logSlot("emissive", slots.emissive);
    }

    for (size_t i = 0; i < asset.parts().size(); ++i) {
        const glm::mat4& world = asset.parts()[i].worldTransform;
        const glm::vec4 translation = world[3];
        const glm::vec3 xAxis = glm::normalize(glm::vec3(world[0]));
        const glm::vec3 yAxis = glm::normalize(glm::vec3(world[1]));
        const glm::vec3 zAxis = glm::normalize(glm::vec3(world[2]));
        out << "  part[" << i << "] translation=(" << translation.x << "," << translation.y
            << "," << translation.z << ") x=(" << xAxis.x << "," << xAxis.y << "," << xAxis.z
            << ") y=(" << yAxis.x << "," << yAxis.y << "," << yAxis.z << ") z=(" << zAxis.x
            << "," << zAxis.y << "," << zAxis.z << ")\n";
    }
}
