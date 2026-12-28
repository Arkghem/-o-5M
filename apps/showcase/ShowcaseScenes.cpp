#include "ShowcaseScenes.h"

#include <array>
#include <cmath>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

#include "ShowcaseAssets.h"

namespace showcase {

namespace {

using MeshHandle = O5MResourceHandle<O5MMeshResource>;
using MatHandle = O5MResourceHandle<O5MMaterialResource>;

glm::vec3 dirFromAzEl(const float azimuthDeg, const float elevationDeg) {
    const float az = glm::radians(azimuthDeg);
    const float el = glm::radians(elevationDeg);
    return glm::normalize(glm::vec3(std::cos(el) * std::sin(az), std::sin(el),
                                    -std::cos(el) * std::cos(az)));
}

// Boosts (or replaces) the emission of an imported model material whose name
// contains `needle` so lamps, lantern glass and candles actually glow.
void boostGlow(Builder& b, const O5MModel& model, const std::string& needle,
               const glm::vec3& color, const float strength, const bool zeroFirst = false) {
    if (zeroFirst) {
        for (const auto& material : model.asset->materials()) {
            if (!material)
                continue;
            if (material->getName().find(needle) == std::string::npos)
                b.setEmissive(material, glm::vec3(0.0f), 1.0f);
        }
    }
    for (const auto& material : model.asset->materials()) {
        if (!material)
            continue;
        if (material->getName().find(needle) != std::string::npos)
            b.setEmissive(material, color, strength);
    }
}

float randRange(std::mt19937& rng, const float lo, const float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(rng);
}

int randInt(std::mt19937& rng, const int lo, const int hi) {
    return std::uniform_int_distribution<int>(lo, hi)(rng);
}

struct WingSet {
    float len = 0.0f;
    MeshHandle floor;
    MeshHandle entablature;
    MeshHandle roof;
    MeshHandle backWall;
    MeshHandle ceiling;
    MeshHandle endWall;
    MeshHandle beam;
};

// ============================================================================
// Courtyard: arcaded market plaza
// ============================================================================

void buildCourtyard(Builder& b, const ShotConfig& shot, SceneStats& stats) {
    std::mt19937 rng(20261227);

    // --- materials -----------------------------------------------------------
    struct Mats {
        MatHandle paving;
        MatHandle pavingAccent;
        MatHandle plaster;
        MatHandle brick;
        MatHandle stone;
        MatHandle marble;
        MatHandle wood;
        MatHandle darkWood;
        MatHandle clothCream;
        MatHandle clothRed;
        MatHandle water;
        MatHandle glowWarm;
        MatHandle glowFlame;
    } m;
    m.paving = b.texturedMaterial("paving", "precast_stone_paving", "2k",
                                  shot.floorRoughnessScale, 1.0f, 1.0f,
                                  glm::vec4(0.78f, 0.74f, 0.68f, 1.0f));
    m.pavingAccent = b.texturedMaterial("pavingAccent", "patterned_paving", "2k",
                                        shot.floorRoughnessScale, 1.0f, 1.0f);
    m.plaster = b.texturedMaterial("plaster", "plastered_wall_02", "2k", 1.0f, 1.0f, 1.0f,
                                   glm::vec4(0.82f, 0.75f, 0.65f, 1.0f));
    m.brick = b.texturedMaterial("brick", "castle_brick_02_red", "2k", 1.0f, 1.0f, 1.0f,
                                 glm::vec4(0.90f, 0.86f, 0.82f, 1.0f));
    m.stone = b.texturedMaterial("stone", "stone_wall_04", "1k", 1.0f, 1.0f, 1.0f,
                                 glm::vec4(0.82f, 0.78f, 0.72f, 1.0f));
    m.marble = b.texturedMaterial("marble", "marble_01", "2k", 0.85f, 1.0f, 1.0f,
                                  glm::vec4(0.90f, 0.86f, 0.80f, 1.0f));
    m.wood = b.texturedMaterial("wood", "oak_wood_planks", "1k", 1.0f, 1.0f, 1.0f);
    m.darkWood = b.texturedMaterial("darkWood", "brown_planks_03", "1k", 1.0f, 1.0f, 1.0f);
    m.clothCream = b.flatMaterial("clothCream", {0.66f, 0.56f, 0.40f, 1.0f}, 0.0f, 0.88f);
    m.clothRed = b.flatMaterial("clothRed", {0.36f, 0.075f, 0.055f, 1.0f}, 0.0f, 0.85f);
    m.water = b.flatMaterial("water", {0.016f, 0.036f, 0.042f, 1.0f}, 0.0f, 0.30f);
    m.glowWarm = b.flatMaterial("glowWarm", {0.06f, 0.035f, 0.02f, 1.0f}, 0.0f, 0.5f,
                                {1.0f, 0.56f, 0.22f}, 16.0f);
    m.glowFlame = b.flatMaterial("glowFlame", {0.03f, 0.02f, 0.015f, 1.0f}, 0.0f, 0.5f,
                                 {1.0f, 0.66f, 0.32f}, 42.0f);

    // --- shared meshes ---------------------------------------------------------
    const MeshHandle farGround = b.makeBox("farGround", {520.0f, 0.2f, 520.0f}, 0.06f);
    const MeshHandle plazaFloor = b.makeBox("plazaFloor", {74.0f, 0.3f, 76.0f}, 0.22f);
    const MeshHandle archBay = b.makeArchWall("archBay", 5.0f, 8.4f, 5.3f, 1.9f, 0.65f, 0.38f);
    const MeshHandle column = b.makeColumn("column", 0.34f, 8.4f, 0.38f);
    const MeshHandle basinRing = b.makeRing("basinRing", 3.92f, 4.38f, 0.74f, 56, 0.35f);
    const MeshHandle waterDisk = b.makeCylinder("waterDisk", 3.95f, 3.95f, 0.04f, 56, 0.2f, true);
    const MeshHandle inlayRing = b.makeRing("inlayRing", 5.3f, 6.5f, 0.05f, 64, 0.35f);
    const MeshHandle pedBase = b.makeBox("pedestalBase", {0.66f, 1.15f, 0.66f}, 0.6f);
    const MeshHandle pedCap = b.makeBox("pedestalCap", {0.80f, 0.10f, 0.80f}, 0.6f);
    const MeshHandle stallPost = b.makeBox("stallPost", {0.09f, 2.50f, 0.09f}, 1.2f);
    const MeshHandle awningStripe = b.makeBox("awningStripe", {0.84f, 0.035f, 2.15f}, 1.0f);
    const MeshHandle awningValance = b.makeBox("awningValance", {2.55f, 0.26f, 0.03f}, 1.0f);

    const auto makeWingSet = [&](const float len) {
        WingSet w;
        w.len = len;
        w.floor = b.makeBox("wingFloor", {len, 0.08f, 4.2f}, 0.26f);
        w.entablature = b.makeBox("wingEntablature", {len + 0.4f, 0.95f, 2.6f}, 0.35f);
        w.roof = b.makeBox("wingRoof", {len + 0.6f, 0.4f, 5.8f}, 0.3f);
        w.backWall = b.makeBox("wingBackWall", {len, 8.4f, 0.35f}, 0.24f);
        w.ceiling = b.makeBox("wingCeiling", {len, 0.25f, 4.3f}, 0.3f);
        w.endWall = b.makeBox("wingEndWall", {0.35f, 8.4f, 4.3f}, 0.3f);
        w.beam = b.makeBox("wingBeam", {0.22f, 0.32f, 4.15f}, 0.45f);
        return w;
    };
    const WingSet wing55 = makeWingSet(55.0f);
    const WingSet wing35 = makeWingSet(35.0f);

    // --- models ----------------------------------------------------------------
    const O5MModel& crateA = b.loadModel("wooden_crate_01");
    const O5MModel& crateB = b.loadModel("wooden_crate_02");
    const O5MModel& barrel = b.loadModel("Barrel_01");
    const O5MModel& wineBarrel = b.loadModel("wine_barrel_01");
    const O5MModel& table = b.loadModel("WoodenTable_01");
    const O5MModel& smallTable = b.loadModel("WoodenTable_02");
    const O5MModel& bench = b.loadModel("painted_wooden_bench");
    const O5MModel& stool = b.loadModel("wooden_stool_01");
    const O5MModel& planterA = b.loadModel("planter_box_01");
    const O5MModel& planterB = b.loadModel("planter_box_02");
    const O5MModel& pottedPlant = b.loadModel("potted_plant_04");
    const O5MModel& basket = b.loadModel("wicker_basket_01");
    const O5MModel& ceramic1 = b.loadModel("ceramic_vase_01");
    const O5MModel& ceramic2 = b.loadModel("ceramic_vase_02");
    const O5MModel& ceramic3 = b.loadModel("ceramic_vase_03");
    const O5MModel& ceramic4 = b.loadModel("ceramic_vase_04");
    const O5MModel& antiqueVase = b.loadModel("antique_ceramic_vase_01");
    const O5MModel& brass2 = b.loadModel("brass_vase_02");
    const O5MModel& brass3 = b.loadModel("brass_vase_03");
    const O5MModel& brass4 = b.loadModel("brass_vase_04");
    const O5MModel& brassPot1 = b.loadModel("brass_pot_01");
    const O5MModel& brassPot2 = b.loadModel("brass_pot_02");
    const O5MModel& lantern = b.loadModel("lantern_chandelier_01");
    const O5MModel& tableLantern = b.loadModel("wooden_lantern_01");
    const O5MModel& streetLamp = b.loadModel("street_lamp_01");
    const O5MModel& statue = b.loadModel("gothic_statue");

    boostGlow(b, lantern, "lamp", {1.0f, 0.70f, 0.40f}, 14.0f);
    boostGlow(b, lantern, "glass", {1.0f, 0.64f, 0.30f}, 5.0f);
    boostGlow(b, tableLantern, "glass", {1.0f, 0.64f, 0.30f}, 8.0f);
    boostGlow(b, streetLamp, "glass", {1.0f, 0.68f, 0.34f}, 9.0f);
    boostGlow(b, streetLamp, "bulb", {1.0f, 0.72f, 0.38f}, 18.0f);

    const auto litPoint = [&](const glm::vec3& p, const glm::vec3& color, const float intensity,
                              const float range) {
        b.addPointLight(p, color, intensity * shot.pointLightScale, range);
    };
    const auto litArea = [&](const glm::vec3& center, const glm::vec3& axisX,
                             const glm::vec3& axisY, const float width, const float height,
                             const glm::vec3& color, const float intensity) {
        b.addAreaLight(center, axisX, axisY, width, height, color,
                       intensity * shot.areaLightScale);
    };

    // --- ground ----------------------------------------------------------------
    b.spawn(farGround, m.paving, {0.0f, -0.18f, 0.0f});
    b.spawn(plazaFloor, m.paving, {0.0f, -0.15f, 1.0f});

    // --- fountain -----------------------------------------------------------------
    b.spawn(basinRing, m.marble, {0.0f, 0.0f, 0.0f});
    b.spawn(waterDisk, m.water, {0.0f, 0.60f, 0.0f});
    b.spawn(inlayRing, m.marble, {0.0f, 0.0f, 0.0f});
    {
        const MeshHandle fBase = b.makeBox("fountainBase", {2.2f, 0.5f, 2.2f}, 0.5f);
        const MeshHandle fShaft = b.makeCylinder("fountainShaft", 0.78f, 0.62f, 1.35f, 28, 0.6f);
        const MeshHandle fBowl = b.makeCylinder("fountainBowl", 1.35f, 1.85f, 0.36f, 40, 0.6f);
        const MeshHandle fPlinth = b.makeBox("fountainPlinth", {1.55f, 0.24f, 1.55f}, 0.5f);
        b.spawn(fBase, m.marble, {0.0f, 0.25f, 0.0f});
        b.spawn(fShaft, m.marble, {0.0f, 0.50f, 0.0f});
        b.spawn(fBowl, m.marble, {0.0f, 1.85f, 0.0f});
        b.spawn(fPlinth, m.marble, {0.0f, 2.33f, 0.0f});
        b.spawnModel(statue, {0.0f, 2.45f, 0.0f}, -18.0f, 1.25f);
        // Soft warm accent on the fountain basin.
        litPoint({0.0f, 1.2f, 0.0f}, {1.0f, 0.62f, 0.32f}, 3.5f, 6.5f);
    }

    // --- arcade wings ---------------------------------------------------------------
    // Local frame: X along the wing, +Z towards the plaza, gallery behind (z < 0).
    const auto buildWing = [&](const glm::vec3& origin, const float yawDeg, const int bays,
                               const WingSet& w) {
        const glm::mat4 base = makeTransform(origin, yawDeg);
        const float len = w.len;
        const auto place = [&](const MeshHandle& mesh, const MatHandle& mat, const glm::vec3& p) {
            b.spawnMatrix(mesh, mat, base * makeTransform(p));
        };
        const auto worldOf = [&](const glm::vec3& p) {
            return glm::vec3(base * glm::vec4(p, 1.0f));
        };

        for (int i = 0; i < bays; ++i) {
            const float x = -len * 0.5f + 2.5f + static_cast<float>(i) * 5.0f;
            place(archBay, m.plaster, {x, 0.0f, -0.325f});
        }
        for (int i = 0; i <= bays; ++i) {
            const float x = -len * 0.5f + static_cast<float>(i) * 5.0f;
            place(column, m.marble, {x, 0.0f, 0.75f});
        }
        place(w.entablature, m.marble, {0.0f, 8.875f, -0.35f});
        place(w.roof, m.stone, {0.0f, 9.55f, -2.35f});
        place(w.floor, m.pavingAccent, {0.0f, 0.04f, -2.75f});
        place(w.backWall, m.brick, {0.0f, 4.2f, -5.0f});
        place(w.ceiling, m.darkWood, {0.0f, 8.525f, -2.75f});
        for (int side = -1; side <= 1; side += 2)
            place(w.endWall, m.plaster,
                  {static_cast<float>(side) * (len * 0.5f - 0.175f), 4.2f, -2.75f});
        for (int i = 1; i < bays; ++i) {
            const float x = -len * 0.5f + static_cast<float>(i) * 5.0f;
            place(w.beam, m.wood, {x, 8.24f, -2.75f});
        }

        for (int i = 0; i < bays; ++i) {
            const float x = -len * 0.5f + 2.5f + static_cast<float>(i) * 5.0f;

            // Hanging lantern in the gallery + point light.
            b.spawnModelMatrix(
                lantern, base * makeTransform({x, 8.38f, -2.55f}, 25.0f * i,
                                              glm::vec3(0.0f), glm::vec3(0.95f)));
            litPoint(worldOf({x, 7.82f, -2.55f}), {1.0f, 0.60f, 0.30f}, 10.5f, 8.5f);

            // Hanging lantern under the entablature, facing the plaza.
            b.spawnModelMatrix(
                lantern, base * makeTransform({x, 8.38f, 0.85f}, 40.0f + 30.0f * i,
                                              glm::vec3(0.0f), glm::vec3(0.86f)));
            litPoint(worldOf({x, 7.88f, 0.85f}), {1.0f, 0.62f, 0.32f}, 7.5f, 7.0f);

            // Soft ceiling cove area light inside the gallery (every other bay).
            if (i % 2 == 0) {
                const glm::mat3 rot(base);
                litArea(worldOf({x, 8.36f, -2.55f}), rot * glm::vec3(1.0f, 0.0f, 0.0f),
                        rot * glm::vec3(0.0f, 0.0f, 1.0f), 2.2f, 1.4f, {1.0f, 0.74f, 0.48f},
                        3.2f);
            }

            // Market goods stored against the gallery back wall.
            const glm::vec3 backCenter(x, 0.08f, -4.42f);
            switch (i % 4) {
                case 0: {
                    for (int layer = 0; layer < 3; ++layer) {
                        const bool longCrate = (layer % 2) == 1;
                        const O5MModel& model = longCrate ? crateB : crateA;
                        const float scale = longCrate ? 1.02f : 1.42f;
                        const float y = backCenter.y + static_cast<float>(layer) * 0.435f;
                        const float yaw = static_cast<float>(randInt(rng, -14, 14));
                        b.spawnModelMatrix(model,
                                           base * makeTransform(
                                               {x - 1.15f + static_cast<float>(layer) * 0.08f, y,
                                                -4.42f},
                                               yaw, glm::vec3(0.0f), glm::vec3(scale)));
                    }
                    b.spawnModelMatrix(ceramic2,
                                       base * makeTransform({x - 0.98f, 1.46f, -4.42f},
                                                            randInt(rng, 0, 360),
                                                            glm::vec3(0.0f), glm::vec3(1.25f)));
                    b.spawnModelMatrix(barrel,
                                       base * makeTransform({x + 0.9f, 0.08f, -4.45f},
                                                            randInt(rng, 0, 360),
                                                            glm::vec3(0.0f), glm::vec3(1.15f)));
                    break;
                }
                case 1: {
                    b.spawnModelMatrix(wineBarrel,
                                       base * makeTransform({x - 1.2f, 0.08f, -4.4f}, 20.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.12f)));
                    b.spawnModelMatrix(wineBarrel,
                                       base * makeTransform({x - 0.25f, 0.08f, -4.25f}, 130.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.05f)));
                    b.spawnModelMatrix(barrel,
                                       base * makeTransform({x + 0.95f, 0.08f, -4.35f}, 0.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.05f)));
                    b.spawnModelMatrix(brass2,
                                       base * makeTransform({x + 1.35f, 0.08f, -3.95f}, 40.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.5f)));
                    break;
                }
                case 2: {
                    b.spawnModelMatrix(crateB,
                                       base * makeTransform({x + 0.9f, 0.08f, -4.5f}, 88.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.05f)));
                    b.spawnModelMatrix(crateA,
                                       base * makeTransform({x + 0.92f, 0.52f, -4.48f}, -8.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.35f)));
                    b.spawnModelMatrix(basket,
                                       base * makeTransform({x - 0.4f, 0.08f, -4.3f}, 30.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.5f)));
                    b.spawnModelMatrix(ceramic1,
                                       base * makeTransform({x - 1.15f, 0.08f, -4.4f}, 0.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.5f)));
                    b.spawnModelMatrix(ceramic3,
                                       base * makeTransform({x - 0.75f, 0.08f, -4.1f}, 0.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.6f)));
                    break;
                }
                default: {
                    b.spawnModelMatrix(antiqueVase,
                                       base * makeTransform({x - 0.8f, 0.08f, -4.35f}, 0.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.4f)));
                    b.spawnModelMatrix(brassPot1,
                                       base * makeTransform({x + 0.05f, 0.08f, -4.25f}, 0.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.5f)));
                    b.spawnModelMatrix(brass3,
                                       base * makeTransform({x + 0.75f, 0.08f, -4.4f}, 0.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.8f)));
                    b.spawnModelMatrix(crateA,
                                       base * makeTransform({x + 0.15f, 0.08f, -4.62f}, 4.0f,
                                                            glm::vec3(0.0f), glm::vec3(1.3f)));
                    break;
                }
            }
        }
    };
    buildWing({0.0f, 0.0f, -18.0f}, 0.0f, 11, wing55);
    buildWing({-23.6f, 0.0f, -0.5f}, 90.0f, 7, wing35);
    buildWing({23.6f, 0.0f, -0.5f}, -90.0f, 7, wing35);

    // --- market stalls ------------------------------------------------------------
    const std::array<const O5MModel*, 10> goods = {
        &ceramic1, &ceramic2, &ceramic3, &ceramic4, &brass2,
        &brass3,   &brass4,   &brassPot1, &brassPot2, &basket,
    };
    const auto buildStall = [&](const glm::vec3& pos, const float yawDeg) {
        const glm::mat4 base = makeTransform(pos, yawDeg);
        const glm::mat3 rot(base);
        const auto worldOf = [&](const glm::vec3& p) {
            return glm::vec3(base * glm::vec4(p, 1.0f));
        };
        b.spawnModelMatrix(table, base * makeTransform({0, 0, 0.02f}, randRange(rng, -4, 4),
                                                       glm::vec3(0.0f), glm::vec3(1.2f)));
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int sz = -1; sz <= 1; sz += 2) {
                b.spawnMatrix(stallPost, m.wood,
                              base * makeTransform({sx * 1.22f, 1.25f, sz * 0.82f}));
            }
        }
        for (int i = -1; i <= 1; ++i) {
            b.spawnMatrix(awningStripe, (i % 2 == 0) ? m.clothRed : m.clothCream,
                          base * makeTransform({static_cast<float>(i) * 0.84f, 2.5f, 0.0f}));
        }
        b.spawnMatrix(awningValance, m.clothRed, base * makeTransform({0.0f, 2.36f, 1.08f}));
        // Hanging lantern and its warm light.
        b.spawnModelMatrix(lantern, base * makeTransform({0.0f, 2.44f, 0.45f},
                                                        randRange(rng, 0, 360),
                                                        glm::vec3(0.0f), glm::vec3(0.72f)));
        litPoint(worldOf({0.0f, 1.92f, 0.45f}), {1.0f, 0.62f, 0.32f}, 11.0f, 7.5f);
        // Area light under the awning.
        const glm::vec3 c = worldOf({0.0f, 2.40f, 0.0f});
        litArea(c, rot * glm::vec3(1.0f, 0.0f, 0.0f), rot * glm::vec3(0.0f, 0.0f, 1.0f), 2.2f,
                1.5f, {1.0f, 0.72f, 0.44f}, 3.4f);

        // Goods displayed on the table.
        const float tableTop = 0.66f;
        const float xs[3] = {-0.68f, 0.02f, 0.66f};
        for (int i = 0; i < 3; ++i) {
            const O5MModel& item = *goods[static_cast<size_t>(randInt(rng, 0, 9))];
            const float scale = randRange(rng, 1.15f, 1.6f);
            b.spawnModelMatrix(item,
                               base * makeTransform(
                                   {xs[i] + randRange(rng, -0.06f, 0.06f), tableTop,
                                    0.05f + randRange(rng, -0.08f, 0.10f)},
                                   randRange(rng, 0.0f, 360.0f), glm::vec3(0.0f),
                                   glm::vec3(scale)));
        }
        // Crates / barrels around the stall.
        for (int layer = 0; layer < 2; ++layer) {
            b.spawnModelMatrix(crateA,
                               base * makeTransform(
                                   {1.62f + randRange(rng, -0.05f, 0.05f),
                                    0.0f + static_cast<float>(layer) * 0.48f, 0.25f},
                                   randRange(rng, -20.0f, 20.0f) + static_cast<float>(layer) * 25.0f,
                                   glm::vec3(0.0f), glm::vec3(1.38f)));
        }
        b.spawnModelMatrix(crateB,
                           base * makeTransform({-1.55f, 0.0f, 0.1f},
                                                randRange(rng, -25.0f, 25.0f), glm::vec3(0.0f),
                                                glm::vec3(1.0f)));
        b.spawnModelMatrix(barrel,
                           base * makeTransform({-1.7f, 0.0f, -0.65f},
                                                randRange(rng, 0.0f, 360.0f), glm::vec3(0.0f),
                                                glm::vec3(1.08f)));
        if (randInt(rng, 0, 1) == 0) {
            b.spawnModelMatrix(stool,
                               base * makeTransform({randRange(rng, -0.6f, 0.6f), 0.0f, 1.45f},
                                                    randRange(rng, 0.0f, 360.0f),
                                                    glm::vec3(0.0f), glm::vec3(1.0f)));
        }
    };
    const float stallX = 13.6f;
    const float stallZ[4] = {-10.6f, -3.5f, 3.6f, 10.7f};
    for (int i = 0; i < 4; ++i) {
        buildStall({-stallX, 0.0f, stallZ[i]}, 90.0f + randRange(rng, -6.0f, 6.0f));
        buildStall({stallX, 0.0f, stallZ[i]}, -90.0f + randRange(rng, -6.0f, 6.0f));
    }
    // Two extra stalls at the front edge, flanking the aisle.
    buildStall({-9.6f, 0.0f, 18.2f}, 155.0f);
    buildStall({9.6f, 0.0f, 18.2f}, -155.0f);

    // --- street lamps ---------------------------------------------------------------
    const std::array<glm::vec3, 6> lampPositions = {
        glm::vec3(-8.6f, 0.0f, 14.2f),  glm::vec3(8.6f, 0.0f, 14.2f),
        glm::vec3(-17.2f, 0.0f, 1.6f),  glm::vec3(17.2f, 0.0f, 1.6f),
        glm::vec3(-17.2f, 0.0f, -10.4f), glm::vec3(17.2f, 0.0f, -10.4f),
    };
    for (size_t i = 0; i < lampPositions.size(); ++i) {
        const glm::vec3 p = lampPositions[i];
        b.spawnModel(streetLamp, p, 90.0f * static_cast<float>(i % 4), 1.0f);
        litPoint(p + glm::vec3(0.0f, 3.52f, 0.0f), {1.0f, 0.70f, 0.40f}, 30.0f, 14.0f);
    }

    // --- festoon string lights spanning the plaza -------------------------------------
    {
        const MeshHandle bulb = b.makeSphere("festoonBulb", 0.075f, 8, 12, 1.0f);
        const MeshHandle wire = b.makeBox("festoonWire", {1.0f, 0.022f, 0.022f}, 1.0f);
        const std::array<float, 3> strandZ = {8.6f, 1.6f, -5.4f};
        for (const float z : strandZ) {
            constexpr int kIntervals = 22;
            const float x0 = -22.7f;
            const float x1 = 22.7f;
            const float yEnds = 8.15f;
            const float sag = 1.35f;
            const auto pointAt = [&](const float t) {
                return glm::vec3(x0 + (x1 - x0) * t, yEnds - sag * 4.0f * t * (1.0f - t), z);
            };
            for (int i = 0; i < kIntervals; ++i) {
                const glm::vec3 p = pointAt(static_cast<float>(i) / kIntervals);
                const glm::vec3 q = pointAt(static_cast<float>(i + 1) / kIntervals);
                const glm::vec3 mid = (p + q) * 0.5f;
                const glm::vec3 delta = q - p;
                const float length = glm::length(delta);
                const float angle = glm::degrees(std::atan2(delta.y, delta.x));
                b.spawn(wire, m.darkWood, mid, 0.0f, glm::vec3(0.0f, 0.0f, angle),
                        glm::vec3(length, 1.0f, 1.0f));
            }
            for (int i = 1; i < kIntervals; ++i) {
                const glm::vec3 p = pointAt(static_cast<float>(i) / kIntervals);
                b.spawn(bulb, m.glowFlame, p + glm::vec3(0.0f, -0.09f, 0.0f));
                if (i % 2 == 1)
                    litPoint(p + glm::vec3(0.0f, -0.12f, 0.0f), {1.0f, 0.64f, 0.34f}, 9.0f,
                             8.5f);
            }
        }
    }

    // --- pedestals around the fountain ------------------------------------------------
    const std::array<const O5MModel*, 4> urnModels = {&brass2, &ceramic1, &brassPot1, &antiqueVase};
    const std::array<glm::vec3, 4> urnPositions = {
        glm::vec3(-7.4f, 0.0f, 7.4f), glm::vec3(7.4f, 0.0f, 7.4f),
        glm::vec3(-7.4f, 0.0f, -7.4f), glm::vec3(7.4f, 0.0f, -7.4f),
    };
    for (size_t i = 0; i < 4; ++i) {
        b.spawn(pedBase, m.marble, urnPositions[i] + glm::vec3(0.0f, 0.575f, 0.0f));
        b.spawn(pedCap, m.marble, urnPositions[i] + glm::vec3(0.0f, 1.20f, 0.0f));
        b.spawnModel(*urnModels[i], urnPositions[i] + glm::vec3(0.0f, 1.25f, 0.0f),
                     randRange(rng, 0.0f, 360.0f), randRange(rng, 1.55f, 1.85f));
    }

    // --- crate stacks / barrels / pottery along the plaza edges -------------------------
    const auto crateStack = [&](const glm::vec3& pos, const float yawDeg, const int layers) {
        const glm::mat4 base = makeTransform(pos, yawDeg);
        for (int layer = 0; layer < layers; ++layer) {
            const bool longCrate = (layer % 2) == 1;
            const O5MModel& model = longCrate ? crateB : crateA;
            const float scale = longCrate ? 1.0f : 1.4f;
            const float y = static_cast<float>(layer) * 0.43f;
            const glm::vec3 offset(layer == 0 ? randRange(rng, -0.05f, 0.05f)
                                              : randRange(rng, -0.12f, 0.12f),
                                   y, randRange(rng, -0.10f, 0.10f));
            b.spawnModelMatrix(model, base * makeTransform(offset, randRange(rng, -15.0f, 15.0f),
                                                           glm::vec3(0.0f), glm::vec3(scale)));
            if (layer == 0 && randInt(rng, 0, 1) == 0) {
                b.spawnModelMatrix(crateA,
                                   base * makeTransform({randRange(rng, 0.7f, 0.85f), 0.0f,
                                                         randRange(rng, -0.15f, 0.15f)},
                                                        randRange(rng, -25.0f, 25.0f),
                                                        glm::vec3(0.0f),
                                                        glm::vec3(randRange(rng, 1.2f, 1.55f))));
            }
        }
        if (randInt(rng, 0, 1) == 0) {
            const O5MModel& top = (randInt(rng, 0, 1) == 0) ? ceramic2 : brassPot1;
            b.spawnModelMatrix(top,
                               base * makeTransform({randRange(rng, -0.12f, 0.12f),
                                                     static_cast<float>(layers) * 0.43f,
                                                     randRange(rng, -0.1f, 0.1f)},
                                                    randRange(rng, 0.0f, 360.0f),
                                                    glm::vec3(0.0f), glm::vec3(1.3f)));
        }
    };
    const std::array<glm::vec3, 14> stackPositions = {
        glm::vec3(-19.6f, 0.0f, 15.5f), glm::vec3(-19.8f, 0.0f, 8.6f),
        glm::vec3(-19.4f, 0.0f, -4.5f), glm::vec3(-19.7f, 0.0f, -14.2f),
        glm::vec3(19.6f, 0.0f, 15.5f),  glm::vec3(19.8f, 0.0f, 8.6f),
        glm::vec3(19.4f, 0.0f, -4.5f),  glm::vec3(19.7f, 0.0f, -14.2f),
        glm::vec3(-11.2f, 0.0f, -15.9f), glm::vec3(-5.6f, 0.0f, -15.7f),
        glm::vec3(5.6f, 0.0f, -15.7f),  glm::vec3(11.2f, 0.0f, -15.9f),
        glm::vec3(-16.8f, 0.0f, 12.6f), glm::vec3(16.8f, 0.0f, 12.6f),
    };
    for (size_t i = 0; i < stackPositions.size(); ++i) {
        crateStack(stackPositions[i], 90.0f * static_cast<float>((i % 2) ? 1 : 0) +
                                           randRange(rng, -8.0f, 8.0f),
                   randInt(rng, 2, 3));
    }

    // Barrel clusters and pottery clusters scattered over the plaza.
    const std::array<glm::vec3, 10> barrelSpots = {
        glm::vec3(-21.0f, 0.0f, -9.0f), glm::vec3(21.2f, 0.0f, -12.5f),
        glm::vec3(-21.2f, 0.0f, 3.4f),  glm::vec3(21.0f, 0.0f, 5.6f),
        glm::vec3(-15.6f, 0.0f, -15.4f), glm::vec3(15.4f, 0.0f, -15.5f),
        glm::vec3(-15.8f, 0.0f, 17.2f), glm::vec3(15.9f, 0.0f, 17.0f),
        glm::vec3(-6.2f, 0.0f, -14.6f), glm::vec3(6.4f, 0.0f, -14.4f),
    };
    for (const glm::vec3& spot : barrelSpots) {
        const int count = randInt(rng, 2, 4);
        for (int k = 0; k < count; ++k) {
            const bool wine = randInt(rng, 0, 2) == 0;
            const glm::vec3 offset(static_cast<float>(k % 2) * 0.62f + randRange(rng, -0.1f, 0.1f),
                                   0.0f,
                                   static_cast<float>(k / 2) * 0.62f + randRange(rng, -0.1f, 0.1f));
            b.spawnModel(wine ? wineBarrel : barrel, spot + offset,
                         randRange(rng, 0.0f, 360.0f),
                         wine ? randRange(rng, 1.0f, 1.15f) : randRange(rng, 1.0f, 1.2f));
        }
    }
    const std::array<const O5MModel*, 8> pots = {&ceramic1, &ceramic2, &ceramic3, &ceramic4,
                                                 &antiqueVase, &brass2, &brassPot1, &brassPot2};
    for (int i = 0; i < 22; ++i) {
        const float x = randRange(rng, -21.0f, 21.0f);
        const float z = randRange(rng, -16.0f, 16.5f);
        if (std::abs(x) < 5.8f && std::abs(z) < 5.8f)
            continue;   // keep the fountain clear
        if (std::abs(std::abs(x) - stallX) < 2.4f && std::abs(z) < 14.0f)
            continue;   // keep the stalls clear
        const int count = randInt(rng, 1, 3);
        for (int k = 0; k < count; ++k) {
            const O5MModel& item = *pots[static_cast<size_t>(randInt(rng, 0, 7))];
            b.spawnModel(item,
                         {x + static_cast<float>(k) * 0.34f + randRange(rng, -0.08f, 0.08f), 0.0f,
                          z + randRange(rng, -0.25f, 0.25f)},
                         randRange(rng, 0.0f, 360.0f), randRange(rng, 1.2f, 1.9f));
        }
    }

    // --- benches, stools, small tables, planters, potted plants -------------------------
    const std::array<std::pair<glm::vec3, float>, 5> benchSpots = {{
        {{-8.6f, 0.0f, -4.2f}, 25.0f},
        {{8.8f, 0.0f, -2.2f}, -35.0f},
        {{-7.6f, 0.0f, 5.2f}, 110.0f},
        {{6.8f, 0.0f, 9.4f}, -65.0f},
        {{-11.4f, 0.0f, 12.4f}, 50.0f},
    }};
    for (const auto& [p, yaw] : benchSpots)
        b.spawnModel(bench, p, yaw, 1.15f);
    for (int i = 0; i < 9; ++i) {
        const glm::vec3 p(randRange(rng, -11.0f, 11.0f), 0.0f, randRange(rng, -14.0f, 15.5f));
        if (glm::length(glm::vec2(p.x, p.z)) < 8.0f || std::abs(std::abs(p.x) - stallX) < 2.8f)
            continue;
        b.spawnModel(stool, p, randRange(rng, 0.0f, 360.0f), randRange(rng, 1.0f, 1.3f));
    }
    const std::array<glm::vec3, 6> sideTableSpots = {
        glm::vec3(-15.6f, 0.0f, 2.0f), glm::vec3(15.4f, 0.0f, -1.6f),
        glm::vec3(-4.6f, 0.0f, 10.8f), glm::vec3(5.2f, 0.0f, 8.4f),
        glm::vec3(-10.4f, 0.0f, -12.2f), glm::vec3(11.4f, 0.0f, -12.0f),
    };
    for (size_t i = 0; i < sideTableSpots.size(); ++i) {
        const glm::vec3 p = sideTableSpots[i];
        b.spawnModel(smallTable, p, randRange(rng, 0.0f, 360.0f), 1.5f);
        if (i < 3) {
            b.spawnModel(tableLantern, p + glm::vec3(0.0f, 0.63f, 0.0f),
                         randRange(rng, 0.0f, 360.0f), 1.25f);
            litPoint(p + glm::vec3(0.0f, 0.98f, 0.0f), {1.0f, 0.64f, 0.32f}, 5.0f, 5.0f);
        } else {
            const O5MModel& item = *pots[(i * 3) % pots.size()];
            b.spawnModel(item, p + glm::vec3(0.0f, 0.63f, 0.0f), randRange(rng, 0.0f, 360.0f),
                         randRange(rng, 1.2f, 1.5f));
        }
    }
    const std::array<std::pair<glm::vec3, float>, 8> planterSpots = {{
        {{-17.8f, 0.0f, 6.4f}, 8.0f},
        {{17.8f, 0.0f, 6.4f}, -8.0f},
        {{-17.6f, 0.0f, -6.8f}, -5.0f},
        {{17.6f, 0.0f, -6.8f}, 5.0f},
        {{-6.4f, 0.0f, 15.4f}, 90.0f},
        {{6.4f, 0.0f, 15.4f}, -90.0f},
        {{-12.4f, 0.0f, 15.0f}, 0.0f},
        {{12.4f, 0.0f, 15.0f}, 180.0f},
    }};
    for (size_t i = 0; i < planterSpots.size(); ++i) {
        const auto& [p, yaw] = planterSpots[i];
        b.spawnModel((i % 2 == 0) ? planterB : planterA, p, yaw, 1.25f);
        for (int k = 0; k < 3; ++k) {
            b.spawnModel(pottedPlant,
                         p + glm::vec3(randRange(rng, -0.45f, 0.45f), 0.0f,
                                       randRange(rng, -0.45f, 0.45f) +
                                           ((i % 2 == 0) ? 0.0f : 0.0f)),
                         randRange(rng, 0.0f, 360.0f), randRange(rng, 2.2f, 3.0f));
        }
    }
    for (int i = 0; i < 10; ++i) {
        const glm::vec3 p(randRange(rng, -20.0f, 20.0f), 0.0f, randRange(rng, -15.0f, 16.0f));
        if (glm::length(glm::vec2(p.x, p.z)) < 7.5f)
            continue;
        b.spawnModel(pottedPlant, p, randRange(rng, 0.0f, 360.0f), randRange(rng, 2.4f, 3.1f));
    }

    // Foreground vignette: barrels, crates and urns framing the open aisle.
    {
        crateStack({-5.9f, 0.0f, 16.2f}, 25.0f, 2);
        b.spawnModel(wineBarrel, {-7.0f, 0.0f, 15.4f}, 20.0f, 1.15f);
        b.spawnModel(wineBarrel, {-6.3f, 0.0f, 16.9f}, 85.0f, 1.08f);
        crateStack({5.4f, 0.0f, 16.6f}, -20.0f, 3);
        b.spawnModel(antiqueVase, {6.5f, 0.0f, 16.0f}, 15.0f, 2.0f);
        b.spawnModel(brass2, {7.2f, 0.0f, 16.9f}, 70.0f, 1.8f);
        b.spawnModel(ceramic1, {4.4f, 0.0f, 15.5f}, 120.0f, 1.7f);
        b.spawnModel(bench, {8.6f, 0.0f, 12.6f}, -115.0f, 1.15f);
    }

    // --- invisible warm fill lights (no meshes): soft bounce inside the galleries --------
    for (int i = 0; i < 8; ++i) {
        const float x = -19.0f + static_cast<float>(i % 4) * 12.5f;
        const float z = (i < 4) ? -20.4f : -17.0f;
        litPoint({x, 1.6f, z}, {1.0f, 0.60f, 0.30f}, 4.0f, 6.0f);
    }

    stats = SceneStats{b.entityCount(), b.pointLightCount(), b.areaLightCount(),
                       b.app().materials().count()};
}

// ============================================================================
// Gallery: long marble hall with exhibits and chandeliers
// ============================================================================

void buildGallery(Builder& b, const ShotConfig& shot, SceneStats& stats) {
    std::mt19937 rng(20261228);

    struct Mats {
        MatHandle floor;
        MatHandle plaster;
        MatHandle stone;
        MatHandle marble;
        MatHandle wood;
        MatHandle darkWood;
        MatHandle runner;
        MatHandle gold;
        MatHandle windowGlow;
    } m;
    m.floor = b.texturedMaterial("galleryFloor", "marble_01", "2k",
                                 shot.floorRoughnessScale * 0.18f, 1.0f, 1.0f,
                                 glm::vec4(0.88f, 1.10f, 1.55f, 1.0f));
    m.plaster = b.texturedMaterial("galleryPlaster", "plastered_wall", "2k", 1.0f, 1.0f, 1.0f,
                                   glm::vec4(1.04f, 1.07f, 1.15f, 1.0f));
    m.stone = b.texturedMaterial("galleryStone", "stone_wall_04", "1k", 1.0f, 1.0f, 1.0f,
                                 glm::vec4(1.05f, 1.12f, 1.25f, 1.0f));
    m.marble = b.texturedMaterial("galleryMarble", "marble_01", "2k", 0.65f, 1.0f, 1.0f,
                                  glm::vec4(0.88f, 1.10f, 1.55f, 1.0f));
    m.wood = b.texturedMaterial("galleryOak", "oak_wood_planks", "1k", 1.0f, 1.0f, 1.0f);
    m.darkWood = b.texturedMaterial("galleryDarkWood", "brown_planks_03", "1k", 1.0f, 1.0f, 1.0f);
    m.runner = b.flatMaterial("galleryRunner", {0.13f, 0.016f, 0.020f, 1.0f}, 0.0f, 0.90f);
    m.gold = b.flatMaterial("galleryGold", {0.80f, 0.58f, 0.22f, 1.0f}, 1.0f, 0.35f);
    m.windowGlow = b.flatMaterial("windowGlow", {0.04f, 0.045f, 0.05f, 1.0f}, 0.0f, 0.4f,
                                  {0.80f, 0.89f, 1.0f}, 4.8f);

    // --- architecture boxes -----------------------------------------------------
    const MeshHandle floorMesh = b.makeBox("galleryFloorMesh", {46.0f, 0.3f, 20.0f}, 0.20f);
    const MeshHandle ceilingMesh = b.makeBox("galleryCeilingMesh", {46.0f, 0.3f, 20.0f}, 0.25f);
    const MeshHandle longWall = b.makeBox("galleryLongWall", {46.0f, 11.1f, 0.5f}, 0.22f);
    const MeshHandle endWall = b.makeBox("galleryEndWall", {0.5f, 11.1f, 20.0f}, 0.22f);
    const MeshHandle longWainscot = b.makeBox("galleryLongWainscot", {45.6f, 1.25f, 0.10f}, 0.4f);
    const MeshHandle endWainscot = b.makeBox("galleryEndWainscot", {0.10f, 1.25f, 19.5f}, 0.4f);
    const MeshHandle pilaster = b.makeBox("galleryPilaster", {0.52f, 8.55f, 0.26f}, 0.45f);
    const MeshHandle pilasterCap = b.makeBox("galleryPilasterCap", {0.72f, 0.26f, 0.42f}, 0.45f);
    const MeshHandle column = b.makeColumn("galleryColumn", 0.40f, 8.4f, 0.22f);
    const MeshHandle entablature = b.makeBox("galleryEntablature", {44.6f, 0.75f, 0.78f}, 0.35f);
    const MeshHandle beam = b.makeBox("galleryBeam", {0.26f, 0.38f, 19.4f}, 0.45f);
    const MeshHandle arch = b.makeArchWall("galleryArch", 8.0f, 8.0f, 4.2f, 2.3f, 0.6f, 0.40f);
    const MeshHandle runnerMesh = b.makeBox("galleryRunnerMesh", {30.0f, 0.012f, 3.0f}, 1.0f);
    const MeshHandle runnerTrim = b.makeBox("galleryRunnerTrim", {30.0f, 0.014f, 0.07f}, 1.0f);
    const MeshHandle pedTall = b.makeBox("pedestalTall", {0.95f, 0.95f, 0.95f}, 0.35f);
    const MeshHandle pedTallCap = b.makeBox("pedestalTallCap", {0.85f, 0.08f, 0.85f}, 0.35f);
    const MeshHandle pedBust = b.makeBox("pedestalBust", {0.72f, 1.25f, 0.72f}, 0.35f);
    const MeshHandle pedBustCap = b.makeBox("pedestalBustCap", {0.66f, 0.07f, 0.66f}, 0.35f);
    const MeshHandle pedSmall = b.makeBox("pedestalSmall", {0.62f, 0.88f, 0.62f}, 0.35f);
    const MeshHandle pedSmallCap = b.makeBox("pedestalSmallCap", {0.56f, 0.07f, 0.56f}, 0.35f);
    const MeshHandle windowFrame = b.makeBox("windowFrame", {3.0f, 3.4f, 0.14f}, 0.5f);
    const MeshHandle windowGlow = b.makeBox("windowGlowMesh", {2.6f, 3.0f, 0.05f}, 0.5f);
    const MeshHandle mullionV = b.makeBox("mullionV", {0.07f, 3.0f, 0.07f}, 0.5f);
    const MeshHandle mullionH = b.makeBox("mullionH", {2.6f, 0.07f, 0.07f}, 0.5f);

    // --- shell -------------------------------------------------------------------
    b.spawn(floorMesh, m.floor, {0.0f, -0.15f, 0.0f});
    b.spawn(ceilingMesh, m.plaster, {0.0f, 10.95f, 0.0f});
    b.spawn(longWall, m.plaster, {0.0f, 5.55f, -9.75f});
    b.spawn(longWall, m.plaster, {0.0f, 5.55f, 9.75f});
    b.spawn(endWall, m.plaster, {-22.75f, 5.55f, 0.0f});
    b.spawn(endWall, m.plaster, {22.75f, 5.55f, 0.0f});
    b.spawn(longWainscot, m.stone, {0.0f, 0.625f, -9.45f});
    b.spawn(longWainscot, m.stone, {0.0f, 0.625f, 9.45f});
    b.spawn(endWainscot, m.stone, {-22.45f, 0.625f, 0.0f});
    b.spawn(endWainscot, m.stone, {22.45f, 0.625f, 0.0f});
    // Cornice line where walls meet the ceiling.
    {
        const MeshHandle longCornice = b.makeBox("galleryLongCornice", {46.0f, 0.35f, 0.34f}, 0.4f);
        const MeshHandle endCornice = b.makeBox("galleryEndCornice", {0.34f, 0.35f, 20.0f}, 0.4f);
        b.spawn(longCornice, m.marble, {0.0f, 10.55f, -9.42f});
        b.spawn(longCornice, m.marble, {0.0f, 10.55f, 9.42f});
        b.spawn(endCornice, m.marble, {-22.42f, 10.55f, 0.0f});
        b.spawn(endCornice, m.marble, {22.42f, 10.55f, 0.0f});
    }

    // --- columns, pilasters, entablature, ceiling beams --------------------------------
    const std::array<float, 7> columnX = {-18.0f, -12.0f, -6.0f, 0.0f, 6.0f, 12.0f, 18.0f};
    for (const float x : columnX) {
        b.spawn(column, m.marble, {x, 0.0f, -4.6f});
        b.spawn(column, m.marble, {x, 0.0f, 4.6f});
    }
    b.spawn(entablature, m.marble, {0.0f, 8.775f, -4.6f});
    b.spawn(entablature, m.marble, {0.0f, 8.775f, 4.6f});
    const std::array<float, 6> pilasterX = {-18.75f, -11.25f, -3.75f, 3.75f, 11.25f, 18.75f};
    for (const float x : pilasterX) {
        for (int side = -1; side <= 1; side += 2) {
            const float z = static_cast<float>(side) * 9.40f;
            b.spawn(pilaster, m.marble, {x, 5.52f, z});
            b.spawn(pilasterCap, m.marble, {x, 9.86f, z});
            b.spawn(pilasterCap, m.marble, {x, 1.38f, z});
        }
    }
    for (int i = 0; i <= 10; ++i) {
        const float x = -20.0f + static_cast<float>(i) * 4.0f;
        b.spawn(beam, m.darkWood, {x, 10.60f, 0.0f});
    }

    // --- warm/cool light helper -----------------------------------------------------
    const auto litPoint = [&](const glm::vec3& p, const glm::vec3& color, const float intensity,
                              const float range) {
        b.addPointLight(p, color, intensity * shot.pointLightScale, range);
    };
    const auto litArea = [&](const glm::vec3& center, const glm::vec3& axisX,
                             const glm::vec3& axisY, const float width, const float height,
                             const glm::vec3& color, const float intensity) {
        b.addAreaLight(center, axisX, axisY, width, height, color,
                       intensity * shot.areaLightScale);
    };

    // --- windows (emissive panes + area lights) on the long walls ----------------------
    const std::array<float, 5> windowX = {-15.0f, -7.5f, 0.0f, 7.5f, 15.0f};
    for (const float x : windowX) {
        for (int side = -1; side <= 1; side += 2) {
            const float s = static_cast<float>(side);
            b.spawn(windowFrame, m.darkWood, {x, 7.7f, s * 9.44f});
            b.spawn(windowGlow, m.windowGlow, {x, 7.7f, s * 9.35f});
            b.spawn(mullionV, m.darkWood, {x, 7.7f, s * 9.31f});
            b.spawn(mullionH, m.darkWood, {x, 7.7f, s * 9.31f});
            const glm::vec3 axisX = s < 0.0f ? glm::vec3(1, 0, 0) : glm::vec3(-1, 0, 0);
            litArea({x, 7.7f, s * 9.02f}, axisX, {0.0f, 1.0f, 0.0f}, 2.6f, 3.0f,
                    {0.74f, 0.86f, 1.0f}, 18.0f);
        }
    }

    // --- models ----------------------------------------------------------------------
    const O5MModel& bust = b.loadModel("marble_bust_01");
    const O5MModel& chandelier = b.loadModel("Chandelier_01");
    const O5MModel& chandelier2 = b.loadModel("Chandelier_02");
    const O5MModel& cabinet = b.loadModel("GothicCabinet_01");
    const O5MModel& armchair = b.loadModel("ArmChair_01");
    const O5MModel& woodTable = b.loadModel("WoodenTable_01");
    const O5MModel& frame = b.loadModel("fancy_picture_frame_01");
    const O5MModel& oilLamp = b.loadModel("vintage_oil_lamp");
    const O5MModel& industrialLamp = b.loadModel("hanging_industrial_lamp");
    const O5MModel& horse = b.loadModel("horse_statue_01");
    const O5MModel& brassVase1 = b.loadModel("brass_vase_01");
    const O5MModel& brassVase2 = b.loadModel("brass_vase_02");
    const O5MModel& brassVase3 = b.loadModel("brass_vase_03");
    const O5MModel& brassVase4 = b.loadModel("brass_vase_04");
    const O5MModel& brassPot1 = b.loadModel("brass_pot_01");
    const O5MModel& brassPot2 = b.loadModel("brass_pot_02");
    const O5MModel& ceramic1 = b.loadModel("ceramic_vase_01");
    const O5MModel& ceramic2 = b.loadModel("ceramic_vase_02");
    const O5MModel& ceramic3 = b.loadModel("ceramic_vase_03");
    const O5MModel& ceramic4 = b.loadModel("ceramic_vase_04");
    const O5MModel& antique = b.loadModel("antique_ceramic_vase_01");
    const O5MModel& pottedPlant = b.loadModel("potted_plant_04");
    const O5MModel& planterA = b.loadModel("planter_box_01");
    const O5MModel& planterB = b.loadModel("planter_box_02");
    const O5MModel& sideTable = b.loadModel("WoodenTable_02");
    const O5MModel& bench = b.loadModel("painted_wooden_bench");

    boostGlow(b, chandelier, "lamps", {1.0f, 0.72f, 0.40f}, 8.0f);
    boostGlow(b, chandelier2, "bulb", {1.0f, 0.74f, 0.44f}, 10.0f);
    boostGlow(b, industrialLamp, "glass", {1.0f, 0.72f, 0.42f}, 5.0f, /*zeroFirst=*/true);
    boostGlow(b, oilLamp, "flame", {1.0f, 0.62f, 0.28f}, 30.0f);
    boostGlow(b, oilLamp, "glass", {1.0f, 0.58f, 0.24f}, 4.0f);

    // --- niche on the -X end wall with the marble bust ---------------------------------
    b.spawnMatrix(arch, m.marble, makeTransform({-22.15f, 0.0f, 0.0f}, 90.0f));
    b.spawn(pedBust, m.marble, {-21.25f, 0.625f, 0.0f});
    b.spawn(pedBustCap, m.marble, {-21.25f, 1.285f, 0.0f});
    b.spawnModel(bust, {-21.25f, 1.32f, 0.0f}, 90.0f, 1.95f);
    litPoint({-20.6f, 3.3f, 0.0f}, {1.0f, 0.78f, 0.54f}, 4.0f, 6.0f);

    // --- wall paintings ------------------------------------------------------------------
    const auto hangFrame = [&](const glm::vec3& p, const float yaw, const float scale) {
        b.spawnModelMatrix(frame, makeTransform(p, yaw, glm::vec3(0.0f), glm::vec3(scale)),
                           O5MResourceHandle<O5MMaterialResource>{});
    };
    for (const float x : windowX) {
        hangFrame({x, 3.95f, -9.42f}, 0.0f, 1.8f);
        hangFrame({x, 3.95f, 9.42f}, 180.0f, 1.8f);
    }
    hangFrame({-22.42f, 4.4f, -6.6f}, 90.0f, 1.6f);
    hangFrame({-22.42f, 4.4f, 6.6f}, 90.0f, 1.6f);
    hangFrame({22.42f, 4.4f, -4.8f}, -90.0f, 1.8f);
    hangFrame({22.42f, 4.4f, 4.8f}, -90.0f, 1.8f);

    // Small warm accent lights grazing the paintings.
    for (const float x : {-15.0f, 0.0f, 15.0f}) {
        litPoint({x, 5.15f, -8.8f}, {1.0f, 0.80f, 0.58f}, 1.8f, 5.0f);
        litPoint({x, 5.15f, 8.8f}, {1.0f, 0.80f, 0.58f}, 1.8f, 5.0f);
    }

    // --- runner --------------------------------------------------------------------------
    b.spawn(runnerMesh, m.runner, {-2.0f, 0.010f, 0.0f});
    b.spawn(runnerTrim, m.gold, {-2.0f, 0.012f, -1.50f});
    b.spawn(runnerTrim, m.gold, {-2.0f, 0.012f, 1.50f});

    // --- exhibit pedestals in the nave --------------------------------------------------
    // Hero cluster for the close-up: A (brass vase), B (marble bust), C (ceramics).
    b.spawn(pedTall, m.marble, {4.4f, 0.475f, 0.3f});
    b.spawn(pedTallCap, m.marble, {4.4f, 0.99f, 0.3f});
    b.spawnModel(brassVase1, {4.4f, 1.03f, 0.3f}, 30.0f, 1.75f);
    b.spawnModel(brassVase3, {4.62f, 1.03f, 0.12f}, 0.0f, 1.7f);
    b.spawn(pedBust, m.marble, {2.0f, 0.625f, 0.6f});
    b.spawn(pedBustCap, m.marble, {2.0f, 1.285f, 0.6f});
    b.spawnModel(bust, {2.0f, 1.32f, 0.6f}, 115.0f, 1.9f);
    b.spawn(pedSmall, m.marble, {5.9f, 0.44f, -0.7f});
    b.spawn(pedSmallCap, m.marble, {5.9f, 0.915f, -0.7f});
    b.spawnModel(ceramic1, {5.86f, 0.95f, -0.7f}, 15.0f, 1.4f);
    b.spawnModel(ceramic2, {6.08f, 0.95f, -0.58f}, 80.0f, 1.25f);
    // Further nave pedestals.
    b.spawn(pedTall, m.marble, {-3.2f, 0.475f, 0.2f});
    b.spawn(pedTallCap, m.marble, {-3.2f, 0.99f, 0.2f});
    b.spawnModel(antique, {-3.2f, 1.03f, 0.2f}, 20.0f, 1.7f);
    b.spawn(pedTall, m.marble, {-9.6f, 0.475f, -0.1f});
    b.spawn(pedTallCap, m.marble, {-9.6f, 0.99f, -0.1f});
    b.spawnModel(horse, {-9.6f, 1.03f, -0.1f}, 200.0f, 2.7f);
    b.spawn(pedTall, m.marble, {-15.6f, 0.475f, 0.3f});
    b.spawn(pedTallCap, m.marble, {-15.6f, 0.99f, 0.3f});
    b.spawnModel(brassVase2, {-15.6f, 1.03f, 0.3f}, 150.0f, 1.75f);

    // --- side-aisle pedestals -------------------------------------------------------------
    const std::array<glm::vec3, 8> aislePedestals = {
        glm::vec3(-15.0f, 0.0f, -7.0f), glm::vec3(-15.0f, 0.0f, 7.0f),
        glm::vec3(-6.0f, 0.0f, -7.0f),  glm::vec3(-6.0f, 0.0f, 7.0f),
        glm::vec3(4.5f, 0.0f, -7.2f),   glm::vec3(4.5f, 0.0f, 7.2f),
        glm::vec3(13.5f, 0.0f, -7.0f),  glm::vec3(13.5f, 0.0f, 7.0f),
    };
    const std::array<const O5MModel*, 8> aisleItems = {&brassVase2, &ceramic1, &antique, &brassPot1,
                                                       &ceramic3,  &brassVase4, &pottedPlant,
                                                       &ceramic4};
    for (size_t i = 0; i < aislePedestals.size(); ++i) {
        const glm::vec3 p = aislePedestals[i];
        b.spawn(pedSmall, m.marble, p + glm::vec3(0.0f, 0.44f, 0.0f));
        b.spawn(pedSmallCap, m.marble, p + glm::vec3(0.0f, 0.915f, 0.0f));
        const float scale = (aisleItems[i] == &pottedPlant) ? 2.8f
                             : randRange(rng, 1.35f, 1.75f);
        b.spawnModel(*aisleItems[i], p + glm::vec3(0.0f, 0.95f, 0.0f),
                     randRange(rng, 0.0f, 360.0f), scale);
    }

    // --- furniture vignettes ---------------------------------------------------------------
    // Gothic cabinet against the -Z wall with two vases on top.
    b.spawnModel(cabinet, {-13.6f, 0.0f, -8.75f}, 0.0f, 1.0f);
    b.spawnModel(brassVase1, {-13.95f, 2.38f, -8.75f}, 40.0f, 1.25f);
    b.spawnModel(ceramic3, {-13.2f, 2.38f, -8.72f}, 0.0f, 1.3f);
    litPoint({-13.6f, 3.4f, -7.9f}, {1.0f, 0.76f, 0.50f}, 2.6f, 5.0f);
    // Coffee-table vignette with armchairs and an oil lamp.
    b.spawnModel(woodTable, {10.5f, 0.0f, -6.9f}, 0.0f, 1.15f);
    b.spawnModel(armchair, {10.2f, 0.0f, -7.9f}, 170.0f, 1.0f);
    b.spawnModel(armchair, {12.2f, 0.0f, -6.5f}, -70.0f, 1.0f);
    b.spawnModel(oilLamp, {10.3f, 0.63f, -6.85f}, 20.0f, 1.25f);
    b.spawnModel(brassPot2, {10.95f, 0.63f, -6.85f}, 0.0f, 1.3f);
    b.spawnModel(ceramic4, {10.72f, 0.63f, -6.62f}, 0.0f, 1.15f);
    litPoint({10.4f, 1.28f, -6.85f}, {1.0f, 0.66f, 0.34f}, 4.5f, 5.5f);
    // A second small seating group further down the -Z aisle.
    b.spawnModel(woodTable, {1.6f, 0.0f, -6.8f}, 180.0f, 1.15f);
    b.spawnModel(armchair, {1.3f, 0.0f, -7.9f}, 190.0f, 1.0f);
    b.spawnModel(oilLamp, {1.8f, 0.63f, -6.75f}, 190.0f, 1.2f);
    b.spawnModel(ceramic1, {1.25f, 0.63f, -6.65f}, 0.0f, 1.05f);
    litPoint({1.9f, 1.25f, -6.75f}, {1.0f, 0.66f, 0.34f}, 4.0f, 5.0f);
    // Side tables with small items along the walls.
    const std::array<std::pair<glm::vec3, float>, 4> tableSpots = {{
        {{-6.5f, 0.0f, -8.8f}, 0.0f},
        {{-1.0f, 0.0f, 8.75f}, 180.0f},
        {{17.5f, 0.0f, -8.6f}, 10.0f},
        {{18.0f, 0.0f, 8.7f}, 170.0f},
    }};
    for (size_t i = 0; i < tableSpots.size(); ++i) {
        const auto& [p, yaw] = tableSpots[i];
        b.spawnModel(sideTable, p, yaw, 1.7f);
        const O5MModel& item = (i % 2 == 0) ? brassVase4 : ceramic2;
        b.spawnModel(item, p + glm::vec3(0.0f, 0.71f, 0.0f), randRange(rng, 0.0f, 360.0f), 1.5f);
    }
    // Potted plants and planters at column bases / corners.
    const std::array<glm::vec3, 8> plantSpots = {
        glm::vec3(-19.4f, 0.0f, 3.8f),  glm::vec3(-19.4f, 0.0f, -3.8f),
        glm::vec3(19.2f, 0.0f, 3.8f),   glm::vec3(19.2f, 0.0f, -3.8f),
        glm::vec3(-9.0f, 0.0f, 4.9f),   glm::vec3(9.0f, 0.0f, -4.9f),
        glm::vec3(-2.0f, 0.0f, 8.9f),   glm::vec3(19.8f, 0.0f, 8.6f),
    };
    for (size_t i = 0; i < plantSpots.size(); ++i) {
        b.spawnModel((i % 2 == 0) ? planterB : planterA, plantSpots[i],
                     (i % 2 == 0) ? 0.0f : 180.0f, 1.2f);
        b.spawnModel(pottedPlant, plantSpots[i] + glm::vec3(0.35f, 0.0f, 0.25f), 30.0f * i,
                     randRange(rng, 2.6f, 3.3f));
    }
    b.spawnModel(bench, {-18.0f, 0.0f, 7.6f}, 90.0f, 1.1f);
    b.spawnModel(bench, {15.6f, 0.0f, -8.2f}, 0.0f, 1.1f);

    // --- chandeliers -------------------------------------------------------------------------
    const std::array<float, 3> chandelierX = {-10.0f, 0.0f, 10.0f};
    for (size_t i = 0; i < chandelierX.size(); ++i) {
        const float x = chandelierX[i];
        b.spawnModel(chandelier, {x, 9.45f, 0.0f}, 30.0f * static_cast<float>(i), 1.85f);
        litPoint({x, 8.10f, 0.0f}, {1.0f, 0.80f, 0.58f}, 16.0f, 12.0f);
        litPoint({x - 0.65f, 8.25f, 0.0f}, {1.0f, 0.80f, 0.58f}, 5.5f, 8.0f);
        litPoint({x + 0.65f, 8.25f, 0.0f}, {1.0f, 0.80f, 0.58f}, 5.5f, 8.0f);
    }

    // --- hanging industrial lamps over the aisles -----------------------------------------------
    const std::array<float, 4> lampX = {-16.0f, -5.5f, 5.5f, 16.0f};
    for (const float x : lampX) {
        for (int side = -1; side <= 1; side += 2) {
            const float z = static_cast<float>(side) * 6.9f;
            b.spawnModel(industrialLamp, {x, 8.2f, z}, 0.0f, 1.0f);
            litPoint({x, 6.72f, z}, {1.0f, 0.82f, 0.64f}, 6.5f, 8.5f);
        }
    }

    // A smaller second-style chandelier over the -Z seating group.
    b.spawnModel(chandelier2, {10.5f, 8.35f, -6.9f}, 20.0f, 1.35f);
    {
        const MeshHandle chain = b.makeBox("chandelierChain", {0.03f, 1.85f, 0.03f}, 1.0f);
        b.spawn(chain, m.darkWood, {10.5f, 9.85f, -6.9f});
    }

    // --- ceiling cove area lights (warm) ---------------------------------------------------------
    for (const float x : {-12.0f, -4.0f, 4.0f, 12.0f}) {
        litArea({x, 10.35f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 4.6f, 2.2f,
                {1.0f, 0.96f, 0.90f}, 4.2f);
    }
    for (const float x : {-12.0f, 12.0f}) {
        litArea({x, 10.35f, -6.8f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 3.4f, 1.5f,
                {1.0f, 0.95f, 0.88f}, 3.4f);
        litArea({x, 10.35f, 6.8f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 3.4f, 1.5f,
                {1.0f, 0.95f, 0.88f}, 3.4f);
    }

    // --- close-up spot accents on the hero pedestal cluster --------------------------------------
    litPoint({4.3f, 3.3f, 1.1f}, {1.0f, 0.82f, 0.60f}, 5.0f, 5.5f);
    litPoint({2.2f, 3.1f, 1.5f}, {1.0f, 0.82f, 0.60f}, 4.5f, 5.0f);
    litPoint({5.8f, 2.6f, 0.4f}, {1.0f, 0.80f, 0.58f}, 4.0f, 5.0f);

    stats = SceneStats{b.entityCount(), b.pointLightCount(), b.areaLightCount(),
                       b.app().materials().count()};
}

} // namespace

std::vector<std::string> shotNames() {
    return {"courtyard_golden", "courtyard_night", "gallery_hall", "gallery_closeup"};
}

const ShotConfig& shotConfig(const std::string& shotName) {
    static const std::map<std::string, ShotConfig> shots = [] {
        std::map<std::string, ShotConfig> map;

        ShotConfig golden;
        golden.name = "courtyard_golden";
        golden.scene = "courtyard";
        golden.summary = "Golden hour in the arcaded market plaza: 1171 entities, 111 point + 24 LTC area lights, 4K sunset HDRI, 4096 sun shadow map";
        golden.cameraEye = {0.9f, 2.2f, 23.4f};
        golden.cameraTarget = {0.0f, 4.0f, -8.0f};
        golden.fovDeg = 57.0f;
        golden.nearPlane = 0.1f;
        golden.farPlane = 600.0f;
        golden.hdriRel = "showcase/hdri/qwantani_sunset_puresky_4k.hdr";
        golden.hdriScale = 0.26f;
        golden.hdriMaxRadiance = 12.0f;
        golden.skyYawDeg = 18.0f;
        golden.skyCubeSize = 2048;
        golden.prefilteredSize = 256;
        golden.prefilteredMips = 6;
        golden.prefilterSamples = 512;
        golden.sunToSun = dirFromAzEl(18.0f, 24.0f);
        golden.sunColor = {1.0f, 0.74f, 0.45f};
        golden.sunIntensity = 12.0f;
        golden.useShadow = true;
        golden.pointLightScale = 0.65f;
        golden.areaLightScale = 0.45f;
        golden.floorRoughnessScale = 1.0f;
        map.emplace(golden.name, golden);

        ShotConfig night;
        night.name = "courtyard_night";
        night.scene = "courtyard";
        night.summary = "Starry night over the same plaza: 111 warm point lights (lanterns, festoon bulbs, lamps) + 24 area lights, polished paving";
        night.cameraEye = {0.9f, 2.2f, 23.4f};
        night.cameraTarget = {0.0f, 3.9f, -8.0f};
        night.fovDeg = 57.0f;
        night.nearPlane = 0.1f;
        night.farPlane = 600.0f;
        night.hdriRel = "showcase/hdri/qwantani_night_puresky_2k.hdr";
        night.hdriScale = 0.10f;
        night.hdriMaxRadiance = 24.0f;
        night.skyYawDeg = 0.0f;
        night.skyCubeSize = 1024;
        night.prefilteredSize = 256;
        night.prefilteredMips = 6;
        night.prefilterSamples = 512;
        night.sunToSun = dirFromAzEl(44.0f, 38.0f);
        night.sunColor = {0.55f, 0.68f, 0.95f};
        night.sunIntensity = 0.15f;
        night.useShadow = true;
        night.pointLightScale = 4.2f;
        night.areaLightScale = 2.4f;
        night.floorRoughnessScale = 0.45f;
        map.emplace(night.name, night);

        ShotConfig hall;
        hall.name = "gallery_hall";
        hall.scene = "gallery";
        hall.summary = "Marble gallery hall: 283 entities, 14 columns, chandeliers & exhibits, 30 point + 18 LTC area lights";
        hall.cameraEye = {18.4f, 2.35f, 2.4f};
        hall.cameraTarget = {-8.0f, 3.0f, -1.6f};
        hall.fovDeg = 52.0f;
        hall.nearPlane = 0.1f;
        hall.farPlane = 200.0f;
        hall.hdriRel = "showcase/hdri/brown_photostudio_02_2k.hdr";
        hall.hdriScale = 0.60f;
        hall.hdriMaxRadiance = 8.0f;
        hall.skyYawDeg = 0.0f;
        hall.skyCubeSize = 1024;
        hall.prefilteredSize = 256;
        hall.prefilteredMips = 6;
        hall.prefilterSamples = 512;
        hall.sunToSun = dirFromAzEl(30.0f, 55.0f);
        hall.sunColor = {1.0f, 0.9f, 0.8f};
        hall.sunIntensity = 0.0f;
        hall.useShadow = false;
        hall.pointLightScale = 1.0f;
        hall.areaLightScale = 1.0f;
        hall.floorRoughnessScale = 1.0f;
        map.emplace(hall.name, hall);

        ShotConfig closeup = hall;
        closeup.name = "gallery_closeup";
        closeup.summary = "Material close-up of the gallery: brass, marble bust, ceramics, oak, oil lamp";
        closeup.cameraEye = {7.4f, 1.55f, 2.9f};
        closeup.cameraTarget = {4.15f, 1.28f, -0.35f};
        closeup.fovDeg = 34.0f;
        closeup.nearPlane = 0.05f;
        closeup.farPlane = 120.0f;
        map.emplace(closeup.name, closeup);

        return map;
    }();
    const auto it = shots.find(shotName);
    if (it == shots.end())
        throw std::invalid_argument("unknown showcase shot '" + shotName + "'");
    return it->second;
}

void buildScene(Builder& builder, const ShotConfig& shot, SceneStats& stats) {
    if (shot.scene == "courtyard")
        buildCourtyard(builder, shot, stats);
    else if (shot.scene == "gallery")
        buildGallery(builder, shot, stats);
    else
        throw std::invalid_argument("unknown showcase scene '" + shot.scene + "'");
}

} // namespace showcase
