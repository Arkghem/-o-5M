// o5m_playground -- the Phase 5 main program, built on the application layer.
//
// M5: two renderers (keys 1 / 2), a custom compute effect and a fullscreen
// effect registered from the app, and the debug views (Tab). The app sets up
// the scene, the lights and the IBL bake, registers effects and hands every
// frame to the active renderer; O5MPresentation runs effects -> tonemap /
// debug view -> backbuffer. The G-buffer / forward / sky / debug / effect
// shaders are placeholders in shaders/playground/; switch the paths to
// geometry/object.* and pbr/* once your shaders are ready.
//
//   ./build/o5m_playground                                 interactive
//   ./build/o5m_playground --frames 120                    unattended smoke run
//   ./build/o5m_playground --rebuild-every 30              force swapchain rebuilds
//   ./build/o5m_playground --renderer 2                    start on Forward+ (1 = deferred)
//   ./build/o5m_playground --frames 120 --alternate-renderers 30   switch every 30 frames
//   ./build/o5m_playground --debug albedo                  start on a debug view (Tab cycles)
//   ./build/o5m_playground --frames 120 --cycle-debug 20   cycle the debug views every 20 frames
//   ./build/o5m_playground --frames 40 --capture out.ppm   read a target back at frame 20
//          --capture-target gAlbedo                        renderer target (default hdrFinal),
//                                                        "screen" = what goes to the backbuffer,
//                                                        "fx:luma" / "fx:grade" = effect outputs
//          --capture-frame 100                             which frame (default 20)
//          --capture-from 2                                which renderer's targets (default: the start renderer)
//   ./build/o5m_playground --frames 2 --dump-graph         compiled graph of frame 0

#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "App/O5MApplication.h"
#include "Events/O5MKeyboardEvent.h"
#include "Renderer/O5MDeferredRenderer.h"
#include "Renderer/O5MForwardPlusRenderer.h"
#include "Renderer/O5MLightTypes.h"
#include "Renderer/O5MTargetReadback.h"
#include "Scene/O5MMeshComponent.h"
#include "Scene/O5MTransformComponent.h"
#include "Scene/O5MWorld.h"

namespace {

// --capture-frame, the frame the target is copied back.
uint64_t captureFrame = 20;

// Sun and sky share one direction: it points from a surface towards the sun.
// The lights UBO stores the opposite (the direction the light travels).
const glm::vec3 kSunDirection = glm::normalize(glm::vec3(0.45f, 0.75f, -0.35f));
const glm::vec3 kSunColor(1.0f, 0.95f, 0.85f);
constexpr float kSunIntensity = 4.0f;

// The pbr_verify test set: a 4x4 grid of coloured point lights above the
// origin and three rectangular area lights.
std::vector<O5MPointLight> makeTestPointLights(void) {
    const glm::vec3 palette[4] = {
        glm::vec3(1.0f, 0.35f, 0.2f),
        glm::vec3(0.2f, 1.0f, 0.45f),
        glm::vec3(0.25f, 0.5f, 1.0f),
        glm::vec3(1.0f, 0.85f, 0.3f),
    };
    std::vector<O5MPointLight> lights;
    for (uint32_t z = 0; z < 4; ++z) {
        for (uint32_t x = 0; x < 4; ++x) {
            O5MPointLight light{};
            light.positionRadius = glm::vec4(float(x) * 3.0f - 4.5f, 1.5f, float(z) * 3.0f - 4.5f,
                                             0.0f);
            light.colorIntensity = glm::vec4(palette[(x + z) % 4], 12.0f);
            light.cullParams = glm::vec4(6.0f, 0.0f, 0.0f, 0.0f);   // influence range
            lights.push_back(light);
        }
    }
    return lights;
}

std::vector<O5MAreaLight> makeTestAreaLights(void) {
    return {
        // Ceiling panel: +X x +Z = -Y, so it emits downwards.
        makeRectAreaLight(glm::vec3(0.0f, 4.0f, -1.0f), glm::vec3(1.0f, 0.0f, 0.0f),
                          glm::vec3(0.0f, 0.0f, 1.0f), 3.0f, 2.0f,
                          glm::vec3(1.0f, 0.85f, 0.65f), 8.0f),
        // Left wall panel: +Y x +Z = +X, so it emits towards +X.
        makeRectAreaLight(glm::vec3(-4.5f, 2.0f, -2.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                          glm::vec3(0.0f, 0.0f, 1.0f), 2.0f, 3.0f,
                          glm::vec3(0.45f, 0.65f, 1.0f), 6.0f),
        // Right wall panel, double-sided.
        makeRectAreaLight(glm::vec3(5.0f, 2.0f, -2.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                          glm::vec3(0.0f, 0.0f, 1.0f), 2.0f, 3.0f,
                          glm::vec3(1.0f, 0.45f, 0.55f), 5.0f, /*twoSided=*/true),
    };
}

float halfToFloat(const uint16_t h) {
    const uint32_t sign = (h >> 15) & 0x1u;
    const uint32_t exponent = (h >> 10) & 0x1Fu;
    const uint32_t mantissa = h & 0x3FFu;
    if (exponent == 0) {
        const float subnormal = std::ldexp(static_cast<float>(mantissa), -24);
        return sign ? -subnormal : subnormal;
    }
    uint32_t bits;
    if (exponent == 31) {
        bits = (sign << 31) | 0x7F800000u | (mantissa << 13);
    } else {
        bits = (sign << 31) | ((exponent - 15 + 127) << 23) | (mantissa << 13);
    }
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

// Writes the read-back target as an 8-bit PPM. RGBA16F is linear HDR: it is
// clipped to [0, 1] and gamma-encoded. 4x8 targets (G-buffer normal /
// material channels, the sRGB "screen") are copied as stored, except that a
// B8G8R8A8 target (the swapchain format) has its R and B swapped back.
void writePpm(const std::string& path, const O5MTargetReadback& readback) {
    const vk::Extent2D extent = readback.extent();
    const std::vector<uint8_t> texels = readback.readTexels();
    const bool hdr = readback.format() == vk::Format::eR16G16B16A16Sfloat;
    const bool bgra = readback.format() == vk::Format::eB8G8R8A8Srgb ||
                      readback.format() == vk::Format::eB8G8R8A8Unorm;
    const size_t bytesPerPixel = hdr ? 8 : 4;
    std::vector<uint8_t> rgb(static_cast<size_t>(extent.width) * extent.height * 3);
    for (size_t pixel = 0; pixel < rgb.size() / 3; ++pixel) {
        for (uint32_t channel = 0; channel < 3; ++channel) {
            const uint8_t* texel = texels.data() + pixel * bytesPerPixel;
            if (!hdr) {
                rgb[pixel * 3 + channel] = texel[bgra ? 2 - channel : channel];
                continue;
            }
            uint16_t h;
            std::memcpy(&h, texel + channel * 2, sizeof(h));
            const float linear = std::clamp(halfToFloat(h), 0.f, 1.f);
            rgb[pixel * 3 + channel] =
                static_cast<uint8_t>(std::lround(255.f * std::pow(linear, 1.f / 2.2f)));
        }
    }
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << extent.width << " " << extent.height << "\n255\n";
    out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    if (!out)
        throw std::runtime_error("failed to write capture to " + path);
    std::cout << "[ok] captured " << extent.width << "x" << extent.height << " -> " << path
              << "\n";
}

} // namespace

int main(int argc, char** argv) {
    try {
        // Our own flags first; everything else goes to the common parser.
        std::string capturePath;
        std::string captureTarget = O5MDeferredRenderer::kHdrFinal;
        size_t startRenderer = 1;     // 1 = deferred (default), 2 = forward+
        size_t captureFrom = 0;       // 0 = whichever renderer starts
        uint32_t alternateEvery = 0;  // > 0: switch renderers every N frames (smoke runs
                                      // cannot press keys; same path as keys 1 / 2)
        std::vector<char*> kept{argv[0]};
        const auto oneBased = [](const char* text) {
            const size_t value = std::stoull(text);
            if (value < 1 || value > 2)
                throw std::runtime_error("renderer numbers are 1 (deferred) and 2 (forward+)");
            return value;
        };
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--capture" && i + 1 < argc) {
                capturePath = argv[++i];
            } else if (arg == "--capture-target" && i + 1 < argc) {
                captureTarget = argv[++i];
            } else if (arg == "--capture-frame" && i + 1 < argc) {
                captureFrame = std::stoull(argv[++i]);
            } else if (arg == "--renderer" && i + 1 < argc) {
                startRenderer = oneBased(argv[++i]);
            } else if (arg == "--capture-from" && i + 1 < argc) {
                captureFrom = oneBased(argv[++i]);
            } else if (arg == "--alternate-renderers" && i + 1 < argc) {
                alternateEvery = static_cast<uint32_t>(std::stoul(argv[++i]));
            } else {
                kept.push_back(argv[i]);
            }
        }
        if (captureFrom == 0)
            captureFrom = startRenderer;

        O5MAppConfig config;
        config.title = "o5m playground";
        config.logDrawStats = true;   // collectScene switches on with the renderer
        // The debug-view shader (default: fullscreen/pbr_debug.frag, yours).
        config.presentation.debugFrag = "playground/pbr_debug.frag";
        if (!O5MParseCommonArgs(static_cast<int>(kept.size()), kept.data(), config))
            return 1;
        O5MApplication app(config);
        // The camera turns on every mouse-move event over the window. A smoke
        // run must not depend on where the mouse happens to be: read-backs of
        // two runs have to be comparable.
        if (config.smokeFrames != 0)
            app.input().detachCamera();

        // --- camera: a 60 degree lens, pulled back to see the scene ------------
        // Placed in the first onUpdate: world.init() (inside run()) resets the
        // camera's position and orientation in onInitializing.
        O5MCameraComponent* camera = app.camera();
        camera->setPerspective(60.0f, 16.0f / 9.0f, 0.1f, 1000.0f);
        camera->setMoveSpeed(1.0f);

        // --- scene: imported models + runtime materials ------------------------
        // MetalRoughSpheresNoTextures.glb declares 98 materials, more than the
        // table's 64 slots (kMaterialTableCapacity), so the metallic/roughness
        // row is built here from cubes and runtime materials instead.
        const O5MModel& helmet = app.models().load("models/DamagedHelmet.glb");
        O5MModelLibrary::dump(helmet, std::cout);
        const O5MModel& cubes = app.models().load("models/cube.glb");
        if (helmet.entities.empty() || cubes.asset->meshes().empty() || cubes.entities.empty())
            throw std::runtime_error("playground: expected one helmet part and one cube mesh");
        app.world()
            .getEntity(helmet.entities[0])
            ->getComponent<O5MTransformComponent>()
            ->setPosition(glm::vec3(0.0f, 2.2f, 0.0f));
        // models().load() also spawns an entity for the cube model itself, at
        // the origin -- exactly where cube-3 of the row below goes -- carrying
        // cube.glb's glTF default material (albedo 1, metallic 1, roughness 1).
        // The row borrows only the mesh, so the model's own entity is hidden;
        // two coincident cubes resolve differently under a hardware depth test
        // (first draw wins) and under Forward+'s shader test (last draw wins).
        app.world()
            .getEntity(cubes.entities[0])
            ->getComponent<O5MMeshComponent>()
            ->setVisible(false);

        // The P4 acceptance row: metallic 0 -> 1 against roughness 0.1 -> 0.9.
        // One mesh (handle copy, no dereference), one entity and one material per cube.
        const O5MResourceHandle<O5MMeshResource> cubeMesh = cubes.asset->meshes()[0];
        std::vector<O5MEntityHandle> row;
        for (uint32_t i = 0; i < 7; ++i) {
            const float t = float(i) / 6.0f;
            O5MMaterialResource::MaterialParamsGLSL params{};
            params.albedoFactor = (i % 2 == 0) ? glm::vec4(0.90f, 0.20f, 0.15f, 1.0f)
                                               : glm::vec4(0.95f, 0.95f, 0.95f, 1.0f);
            params.mrFactor = glm::vec4(t, 0.1f + 0.8f * t, 0.0f, 0.0f);
            const O5MResourceHandle<O5MMaterialResource> material =
                app.materials().create("row-" + std::to_string(i), params);

            const O5MEntityHandle entity = app.world().createEntity("cube-" + std::to_string(i));
            O5MEntity* cube = app.world().getEntity(entity);
            cube->addComponent<O5MTransformComponent>()->setPosition(
                glm::vec3(float(i) * 1.5f - 4.5f, 0.0f, 0.0f));
            cube->addComponent<O5MMeshComponent>(cubeMesh, material);
            row.push_back(entity);
        }
        std::cout << "[ok] material table: " << app.materials().count() << " entries\n";

        // --- lights ------------------------------------------------------------
        app.lights().setSun(kSunDirection, kSunColor, kSunIntensity);
        app.lights().points = makeTestPointLights();
        app.lights().areas = makeTestAreaLights();

        // --- IBL bake (load time, blocks until the GPU is idle) ----------------
        O5MIBLBaker::Config iblConfig;
        iblConfig.sky.sunDirection = glm::vec4(app.lights().toSun(), 0.0f);
        iblConfig.sky.sunColorIntensity = glm::vec4(kSunColor, 0.0f);   // disk off: the sun light already accounts for it
        app.bakeIBL(iblConfig);

        // --- the deferred renderer ---------------------------------------------
        // G-buffer: the standard table (gAlbedo / gNormal / gMaterial / gEmissive
        // + depth). The shaders are the placeholders under shaders/playground/;
        // the defaults are geometry/object.vert|frag.
        O5MDeferredRendererDesc deferredDesc;
        deferredDesc.gbufferVert = "playground/gbuffer.vert";   // -> geometry/object.vert
        deferredDesc.gbufferFrag = "playground/gbuffer.frag";   // -> geometry/object.frag
        if (!capturePath.empty())
            deferredDesc.colorTargetExtraUsage = vk::ImageUsageFlagBits::eTransferSrc;
        O5MDeferredRenderer& deferred = app.addRenderer<O5MDeferredRenderer>(deferredDesc);

        // Forward+: depth prepass -> tile culling -> forward opaque (shader
        // reads depth + tile lists from set 3) -> sky -> tonemap. Placeholders
        // again: forward.frag writes albedo and leaves the lighting to you.
        O5MForwardPlusRendererDesc forwardDesc;
        forwardDesc.geometryVert = "playground/gbuffer.vert";   // -> geometry/object.vert
        forwardDesc.forwardFrag = "playground/forward.frag";    // -> pbr/pbr_forward.frag (yours)
        forwardDesc.skyFrag = "playground/sky.frag";            // -> pbr/sky.frag (yours)
        if (!capturePath.empty())
            forwardDesc.colorTargetExtraUsage = vk::ImageUsageFlagBits::eTransferSrc;
        O5MForwardPlusRenderer& forward = app.addRenderer<O5MForwardPlusRenderer>(forwardDesc);

        // Keys 1 / 2 switch the renderer, Tab cycles the debug views.
        app.input().bindKey(O5MKeyboardEvent::Key_1, [&app] { app.useRenderer(0); });
        app.input().bindKey(O5MKeyboardEvent::Key_2, [&app] { app.useRenderer(1); });
        app.input().bindKey(O5MKeyboardEvent::Key_Tab, [&app] { app.cycleDebugView(); });
        app.useRenderer(startRenderer - 1);

        // --- effects: one compute pass and one fullscreen pass from the app ----
        // One binding list per effect: the presentation derives the pass
        // declarations, the set layout and the descriptor writes from it.
        //   luma:  hdrFinal (sampled) -> "fx:luma" (storage image it allocates)
        //   grade: hdrFinal + "fx:luma" (sampled) -> "fx:grade"; the tonemap reads
        //          that. An effect output nobody binds is culled as a dead pass.
        auto& effects = app.effects();
        effects.addCompute("luma", "playground/luma.comp", {8, 8, 1},
                           {{"hdrFinal", 0, O5MEffectAccess::Sampled},
                            {"fx:luma", 1, O5MEffectAccess::StorageWrite}});
        effects.addFullscreen("grade", "playground/grade.frag",
                              {{"hdrFinal", 0}, {"fx:luma", 1}});
        if (!capturePath.empty())
            effects.setCaptureScreen(true);   // tonemap / debug -> "screen" -> backbuffer

        // --- read-back (development tool; needs no display) --------------------
        std::optional<O5MTargetReadback> readback;
        if (!capturePath.empty()) {
            const bool fromEffects =
                captureTarget == O5MPresentation::kScreen ||
                captureTarget.rfind(O5MPresentation::kEffectPrefix, 0) == 0;
            O5MPersistentTargets& owner =
                fromEffects ? effects.targets()
                            : (captureFrom == 2 ? forward.targets() : deferred.targets());
            readback.emplace(app.device(), owner, captureTarget);
        }

        // --- per-frame hooks ----------------------------------------------------
        uint64_t frameSerial = 0;
        bool capturePending = false;
        // Smoke runs cannot fly the camera, so the frustum stays put: move one
        // entity out of view and back instead, and the "[draw]" log must follow.
        O5MTransformComponent* cullProbe =
            row.size() > 3 ? app.world().getEntity(row[3])->getComponent<O5MTransformComponent>()
                           : nullptr;
        const glm::vec3 cullProbeHome = cullProbe ? cullProbe->getPosition() : glm::vec3(0.0f);
        app.onUpdate = [&](float) {
            if (frameSerial == 0)
                camera->move(O5MCameraComponent::BACKWARD, 7.0f);   // 7 units along +Z (front is -Z)
            if (alternateEvery != 0 && frameSerial != 0 && frameSerial % alternateEvery == 0) {
                app.useRenderer(app.activeRenderer() == &deferred ? 1 : 0);   // what keys 1 / 2 do
                std::cout << "[ok] frame " << frameSerial << ": renderer -> "
                          << app.activeRenderer()->name() << "\n";
            }
            if (capturePending) {
                app.frames().waitAllIdle();   // the frame after the copy: stall, then write
                writePpm(capturePath, *readback);
                capturePending = false;
            }
            if (cullProbe == nullptr)
                return;
            if (frameSerial == 150)
                cullProbe->setPosition(glm::vec3(0.0f, 5000.0f, 0.0f));   // far outside the frustum
            else if (frameSerial == 300)
                cullProbe->setPosition(cullProbeHome);
        };

        // --- stage 3: runs after the renderer declared its passes --------------
        app.onBuildGraph = [&](O5MRendergraph& graph, O5MRenderFrame&) {
            if (readback && frameSerial == captureFrame)
                readback->request();
            if (readback)
                capturePending = readback->addPass(graph) || capturePending;
            ++frameSerial;
        };

        return app.run();
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] " << e.what() << "\n";
        return 1;
    }
}
