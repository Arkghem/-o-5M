#include "Renderer/O5MMaterialLibrary.h"

#include <stdexcept>

#include "Resources/O5MResourceManager.h"

O5MMaterialLibrary::O5MMaterialLibrary(O5MMaterialTable& table) : m_table(table) {}

O5MResourceHandle<O5MMaterialResource> O5MMaterialLibrary::create(
    const std::string& name, const O5MMaterialResource::MaterialParamsGLSL& params,
    const O5MMaterialResource::TextureSlots& textures) {
    O5MResourceHandle<O5MMaterialResource> material =
        O5MResourceManager::getInstance().create<O5MMaterialResource>(name, params, textures);
    if (!material->load())
        throw std::runtime_error("O5MMaterialLibrary: material '" + name + "' failed validation");
    add(material);
    return material;
}

void O5MMaterialLibrary::add(const O5MResourceHandle<O5MMaterialResource>& material) {
    O5MMaterialResource* resource = material.get();
    if (resource == nullptr)
        throw std::invalid_argument("O5MMaterialLibrary::add: empty material handle");
    if (!resource->isloaded() && !resource->load())
        throw std::runtime_error("O5MMaterialLibrary: material '" + resource->getName() +
                                 "' failed validation");
    if (!m_table.contains(resource))
        m_table.add(resource);
}

size_t O5MMaterialLibrary::count(void) const {
    return m_table.size();
}
