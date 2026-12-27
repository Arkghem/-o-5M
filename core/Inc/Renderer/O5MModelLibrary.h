#ifndef O5M_MODEL_LIBRARY_H
#define O5M_MODEL_LIBRARY_H

#include <cstdint>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

#include "Resources/O5MModelAsset.h"
#include "Resources/O5MResource.h"
#include "Scene/O5MEntityHandle.h"

class O5MDevice;
class O5MWorld;
class O5MMaterialLibrary;

// One imported model: its asset (meshes / materials / textures) and the
// entities that were spawned for it, one per part, in parts() order.
struct O5MModel {
    std::string name;                     // file name without directories
    std::vector<O5MEntityHandle> entities;
    const O5MModelAsset* asset = nullptr;

    [[nodiscard]] size_t partCount(void) const { return entities.size(); }
};

// Loads GLBs into the scene: import -> register materials in the table ->
// spawn entities. Owns the O5MModelAssets and releases them in reverse
// dependency order (meshes, materials, textures) on destruction.
class O5MModelLibrary {
public:
    O5MModelLibrary(O5MDevice& device, std::string assetRoot, O5MWorld& world,
                    O5MMaterialLibrary& materials);
    ~O5MModelLibrary(void);

    O5MModelLibrary(const O5MModelLibrary&) = delete;
    O5MModelLibrary& operator=(const O5MModelLibrary&) = delete;

    // `relPath` is relative to the asset root ("/" separators). Throws when
    // the file cannot be read, the GLB is invalid or has no drawable mesh.
    // Entities are named "<model>/part<i>", positioned by the part's node
    // transform (decomposed into TRS).
    const O5MModel& load(const std::string& relPath);

    [[nodiscard]] size_t count(void) const { return m_models.size(); }
    const O5MModel& at(size_t index) const { return *m_models.at(index); }

    // The "--dump-model" diagnostics: meshes, submeshes, materials, textures, parts.
    static void dump(const O5MModel& model, std::ostream& out);

private:
    O5MDevice& m_device;
    std::string m_assetRoot;
    O5MWorld& m_world;
    O5MMaterialLibrary& m_materials;
    std::vector<std::unique_ptr<O5MModelAsset>> m_assets;
    std::vector<std::unique_ptr<O5MModel>> m_models;
};

#endif // !O5M_MODEL_LIBRARY_H
