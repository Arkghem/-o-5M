#ifndef O5M_MATERIAL_LIBRARY_H
#define O5M_MATERIAL_LIBRARY_H

#include <cstddef>
#include <string>

#include "Renderer/O5MMaterialTable.h"
#include "Resources/O5MMaterialResource.h"
#include "Resources/O5MResource.h"

// App-facing front of the material table (set 1 parameter UBO + set 2 per-
// material textures). Every material a draw can use must go through here:
// the collect stage resolves DrawItem::materialIndex through the table and
// throws on a material it has never seen.
class O5MMaterialLibrary {
public:
    explicit O5MMaterialLibrary(O5MMaterialTable& table);

    // Creates the resource (ResourceManager-owned), validates it and registers
    // it in the GPU table. Returns the handle to put on a MeshComponent.
    O5MResourceHandle<O5MMaterialResource> create(
        const std::string& name,
        const O5MMaterialResource::MaterialParamsGLSL& params,
        const O5MMaterialResource::TextureSlots& textures = {});

    // Registers an existing material (e.g. one a GLB import produced).
    // Idempotent; throws when the table is full.
    void add(const O5MResourceHandle<O5MMaterialResource>& material);

    [[nodiscard]] O5MMaterialTable& table(void) { return m_table; }
    [[nodiscard]] size_t count(void) const;

private:
    O5MMaterialTable& m_table;
};

#endif // !O5M_MATERIAL_LIBRARY_H
