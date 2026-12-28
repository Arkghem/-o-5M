// o5m_showcase -- product-style rendering showcase built on the Phase 5
// application layer + Deferred / Forward+ renderers.
//
// Two large CC0 scenes (Poly Haven HDRIs, textures and models):
//   * courtyard : arcaded market plaza (1171 entities, 111 point lights,
//                 24 LTC area lights, sun shadow map, festoon string lights)
//   * gallery   : marble hall with colonnades, exhibits, chandeliers, fake
//                 daylight windows as rectangular area lights (30 point +
//                 18 area lights)
//
// Pipeline highlights (all in shaders/showcase/):
//   * G-buffer: normal mapping (derivative cotangent frame), AO, metallic /
//     roughness, emissive, alpha cut-out
//   * deferred: lighting-global (sun + shadow + split-sum IBL + sky) then
//     lighting-points (tile-culled point lights + LTC area lights)
//   * Forward+: depth prepass + tile culling + opaque shading (same lighting
//     functions, consumes the tile lists and LTC LUTs directly)
//   * post: HDRI-baked sky, bloom prefilter / separable blur / composite,
//     Khronos PBR Neutral tonemap (fullscreen/tonemap.frag)
//
// Examples:
//   ./build/o5m_showcase --list-shots
//   ./build/o5m_showcase --shot courtyard_golden --capture /tmp/a.ppm
//   ./build/o5m_showcase --shot courtyard_golden --renderer 2 --capture /tmp/f.ppm
//   ./build/o5m_showcase --shot gallery_hall --capture /tmp/b.ppm --debug tile-lights
//   ./build/o5m_showcase --shot courtyard_night          (interactive)
//   showcase/render.sh                                    (all final PNGs)

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "App/O5MApplication.h"
#include "Events/O5MKeyboardEvent.h"
#include "Renderer/O5MDeferredRenderer.h"
#include "Renderer/O5MForwardPlusRenderer.h"
#include "Renderer/O5MLightCulling.h"
#include "Renderer/O5MLightTypes.h"
#include "Renderer/O5MMeshVertexInput.h"
#include "Renderer/O5MDrawListRecorder.h"
#include "Renderer/O5MTargetReadback.h"
#include "Renderer/O5MTileLightCulling.h"
#include "Scene/O5MCameraComponent.h"
#include "ShowcaseAssets.h"
#include "ShowcaseScenes.h"

namespace {

using showcase::SceneStats;
using showcase::ShotConfig;

struct ShadowPush {
    glm::mat4 lightViewProj{1.0f};
    glm::mat4 model{1.0f};
};
static_assert(sizeof(ShadowPush) == 128, "mirrors shaders/showcase/shadow.vert");

// CPU mirror of showcaseLightViewProj() in shaders/showcase/shading_common.glsl.
glm::mat4 computeLightViewProj(const glm::vec3& toSun) {
    const glm::vec3 center(showcase::kShadowCenterX, showcase::kShadowCenterY,
                           showcase::kShadowCenterZ);
    const glm::vec3 travel = -glm::normalize(toSun);
    const glm::vec3 eye = center + glm::normalize(toSun) * showcase::kShadowDistance;
    const glm::vec3 up = std::abs(travel.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
    const glm::mat4 view = glm::lookAt(eye, center, up);
    const glm::mat4 proj =
        glm::ortho(-showcase::kShadowHalfExtent, showcase::kShadowHalfExtent,
                   -showcase::kShadowHalfExtent, showcase::kShadowHalfExtent,
                   showcase::kShadowNear, showcase::kShadowFar);
    return proj * view;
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

// Writes a read-back target as an 8-bit binary PPM. The sRGB screen target
// (B8G8R8A8Srgb) is written as stored except for swapping B and R; linear
// RGBA16F targets are clipped and gamma-encoded (debug only).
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
            uint16_t half = 0;
            std::memcpy(&half, texel + channel * 2, sizeof(half));
            const float linear = std::clamp(halfToFloat(half), 0.0f, 1.0f);
            rgb[pixel * 3 + channel] =
                static_cast<uint8_t>(std::lround(255.0f * std::pow(linear, 1.0f / 2.2f)));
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
        std::string shotName = "courtyard_golden";
        std::string capturePath;
        std::string captureTarget = O5MPresentation::kScreen;
        uint64_t captureFrame = 8;
        size_t startRenderer = 1;   // 1 = deferred, 2 = forward+
        uint32_t alternateEvery = 0; // > 0: switch renderers every N frames
        bool listShots = false;
        std::vector<char*> kept{argv[0]};

        for (int i = 1; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--shot" && i + 1 < argc) {
                shotName = argv[++i];
            } else if (arg == "--capture" && i + 1 < argc) {
                capturePath = argv[++i];
            } else if (arg == "--capture-target" && i + 1 < argc) {
                captureTarget = argv[++i];
            } else if (arg == "--capture-frame" && i + 1 < argc) {
                captureFrame = std::stoull(argv[++i]);
            } else if (arg == "--renderer" && i + 1 < argc) {
                const size_t value = std::stoull(argv[++i]);
                if (value < 1 || value > 2)
                    throw std::runtime_error("--renderer expects 1 (deferred) or 2 (forward+)");
                startRenderer = value;
            } else if (arg == "--alternate-renderers" && i + 1 < argc) {
                alternateEvery = static_cast<uint32_t>(std::stoul(argv[++i]));
            } else if (arg == "--list-shots") {
                listShots = true;
            } else {
                kept.push_back(argv[i]);
            }
        }

        const auto allShots = showcase::shotNames();
        if (listShots) {
            for (const std::string& name : allShots) {
                const ShotConfig& s = showcase::shotConfig(name);
                std::cout << name << " [" << s.scene << "] " << s.summary << "\n";
            }
            return 0;
        }
        if (std::find(allShots.begin(), allShots.end(), shotName) == allShots.end())
            throw std::runtime_error("unknown shot '" + shotName + "' (try --list-shots)");
        const ShotConfig& shot = showcase::shotConfig(shotName);

        O5MAppConfig config;
        config.title = "o5m showcase - " + shot.name;
        // Logical window 1280x720: on the Retina display the framebuffer is
        // 2560x1440, which is the capture resolution.
        config.width = 1280;
        config.height = 720;
        config.logDrawStats = true;
        config.logFps = true;
        config.presentation.debugFrag = "showcase/debug.frag";
        if (!O5MParseCommonArgs(static_cast<int>(kept.size()), kept.data(), config))
            return 1;
        if (!capturePath.empty() && config.smokeFrames == 0)
            config.smokeFrames = static_cast<uint32_t>(std::max<uint64_t>(captureFrame + 3, 12));
        if (!capturePath.empty() && captureFrame + 1 >= config.smokeFrames)
            throw std::runtime_error("--capture-frame must be smaller than --frames - 1");
        O5MApplication app(config);
        if (config.smokeFrames != 0)
            app.input().detachCamera();

        std::cout << "[showcase] shot '" << shot.name << "' (" << shot.scene << "): "
                  << shot.summary << "\n";

        // --- camera ---------------------------------------------------------
        O5MCameraComponent* camera = app.camera();
        camera->setPerspective(shot.fovDeg, 16.0f / 9.0f, shot.nearPlane, shot.farPlane);
        camera->setMoveSpeed(6.0f);

        // --- sun -------------------------------------------------------------
        app.lights().setSun(shot.sunToSun, shot.sunColor, shot.sunIntensity);

        // --- scene -----------------------------------------------------------
        showcase::Builder builder(app);
        struct ReleaseGuard {
            showcase::Builder* builder;
            ~ReleaseGuard() { builder->releaseResources(); }
        } releaseGuard{&builder};
        SceneStats stats;
        showcase::buildScene(builder, shot, stats);
        std::cout << "[showcase] scene built: " << stats.entities << " spawned entities, "
                  << stats.pointLights << " point lights, " << stats.areaLights
                  << " area lights, " << stats.materials << " materials\n";

        // --- shadow target (app-level persistent depth map) -------------------
        const vk::Format depthFormat =
            O5MPersistentTargets::pickDepthFormat(app.device().getPhysicalDevice());
        // The shadow map is sampled with a regular sampler; a pure float depth
        // format avoids any depth/stencil aspect quirks on MoltenVK.
        vk::Format shadowFormat = vk::Format::eUndefined;
        {
            const vk::FormatFeatureFlags required =
                vk::FormatFeatureFlagBits::eDepthStencilAttachment |
                vk::FormatFeatureFlagBits::eSampledImage;
            for (const vk::Format candidate :
                 {vk::Format::eD32Sfloat, vk::Format::eD32SfloatS8Uint,
                  vk::Format::eD24UnormS8Uint}) {
                if (app.device().getPhysicalDevice().getFormatProperties(candidate)
                        .optimalTilingFeatures &
                    required) {
                    shadowFormat = candidate;
                    break;
                }
            }
            if (shadowFormat == vk::Format::eUndefined)
                throw std::runtime_error("no shadow map depth format");
        }
        if (shot.useShadow) {
            O5MPersistentTargetDesc shadowDesc =
                O5MPersistentTargetDesc::depth("showcaseShadowMap", shadowFormat);
            shadowDesc.swapchainSized = false;
            shadowDesc.extent.width = showcase::kShadowMapSize;
            shadowDesc.extent.height = showcase::kShadowMapSize;
            app.targets().add(shadowDesc);
            app.globals().bindShadowMap(app.targets().at("showcaseShadowMap").sampleView());
        }

        // --- IBL bake from the shot's HDRI ------------------------------------
        O5MIBLBaker::Config ibl;
        ibl.equirectHdrPath = config.assetRoot + "/" + shot.hdriRel;
        ibl.equirectScale = shot.hdriScale;
        ibl.equirectMaxRadiance = shot.hdriMaxRadiance;
        ibl.skyYaw = glm::radians(shot.skyYawDeg);
        ibl.skyCubeExtent.width = shot.skyCubeSize;
        ibl.skyCubeExtent.height = shot.skyCubeSize;
        ibl.irradianceCubeExtent.width = 64;
        ibl.irradianceCubeExtent.height = 64;
        ibl.prefilteredCubeExtent.width = shot.prefilteredSize;
        ibl.prefilteredCubeExtent.height = shot.prefilteredSize;
        ibl.prefilteredMips = shot.prefilteredMips;
        ibl.prefilterSamples = shot.prefilterSamples;
        app.bakeIBL(ibl);

        // --- renderers ---------------------------------------------------------
        const auto makeCulling = [](const O5MLightCullingInit& initBase)
            -> std::unique_ptr<O5MLightCullingAlgorithm> {
            O5MLightCullingInit init = initBase;
            init.lightingFrag = "showcase/lighting_points.frag";
            return std::make_unique<O5MTileLightCulling>(init);
        };

        O5MGBufferLayout gbuffer = O5MGBufferLayout::standard();
        gbuffer.channels[1].format = vk::Format::eR16G16B16A16Sfloat;   // gNormal
        gbuffer.channels[2].format = vk::Format::eR16G16B16A16Sfloat;   // gMaterial

        O5MDeferredRendererDesc deferredDesc;
        deferredDesc.gbuffer = gbuffer;
        deferredDesc.gbufferVert = "showcase/geometry.vert";
        deferredDesc.gbufferFrag = "showcase/gbuffer.frag";
        deferredDesc.lightingFrag = "showcase/lighting_global.frag";
        deferredDesc.makeCulling = makeCulling;
        if (shot.useShadow)
            deferredDesc.shadowTarget = "showcaseShadowMap";
        if (!capturePath.empty())
            deferredDesc.colorTargetExtraUsage = vk::ImageUsageFlagBits::eTransferSrc;
        O5MDeferredRenderer& deferred = app.addRenderer<O5MDeferredRenderer>(deferredDesc);

        O5MForwardPlusRendererDesc forwardDesc;
        forwardDesc.geometryVert = "showcase/geometry.vert";
        forwardDesc.depthOnlyFrag = "geometry/depth_only.frag";
        forwardDesc.forwardFrag = "showcase/forward.frag";
        forwardDesc.skyFrag = "showcase/sky.frag";
        forwardDesc.makeCulling = makeCulling;
        if (shot.useShadow)
            forwardDesc.shadowTarget = "showcaseShadowMap";
        if (!capturePath.empty())
            forwardDesc.colorTargetExtraUsage = vk::ImageUsageFlagBits::eTransferSrc;
        O5MForwardPlusRenderer& forward = app.addRenderer<O5MForwardPlusRenderer>(forwardDesc);

        app.input().bindKey(O5MKeyboardEvent::Key_1, [&app] { app.useRenderer(0); });
        app.input().bindKey(O5MKeyboardEvent::Key_2, [&app] { app.useRenderer(1); });
        app.input().bindKey(O5MKeyboardEvent::Key_Tab, [&app] { app.cycleDebugView(); });
        app.useRenderer(startRenderer - 1);

        // --- post effects: bloom (3 compute passes) + composite ----------------
        auto& effects = app.effects();
        effects.addCompute("bloom-down", "showcase/bloom_prefilter.comp", {8, 8, 1},
                           {{"hdrFinal", 0, O5MEffectAccess::Sampled},
                            {"fx:bloomDown", 1, O5MEffectAccess::StorageWrite}});
        effects.addCompute("bloom-h", "showcase/bloom_blur_h.comp", {8, 8, 1},
                           {{"fx:bloomDown", 0, O5MEffectAccess::Sampled},
                            {"fx:bloomH", 1, O5MEffectAccess::StorageWrite}});
        effects.addCompute("bloom-v", "showcase/bloom_blur_v.comp", {8, 8, 1},
                           {{"fx:bloomH", 0, O5MEffectAccess::Sampled},
                            {"fx:bloomFinal", 1, O5MEffectAccess::StorageWrite}});
        effects.addFullscreen("post", "showcase/post.frag",
                              {{"hdrFinal", 0}, {"fx:bloomFinal", 1}});
        if (!capturePath.empty())
            effects.setCaptureScreen(true);

        // --- shadow pipeline (load time, queue idle) ---------------------------
        O5MPipeline* shadowPipeline = nullptr;
        if (shot.useShadow) {
            O5MPipelineSpec shadowSpec{};
            O5MMeshVertexInput().apply(shadowSpec);
            shadowSpec.depthStencilFormat = shadowFormat;
            shadowSpec.cullMode = vk::CullModeFlagBits::eBack;
            shadowSpec.frontFace = vk::FrontFace::eCounterClockwise;
            shadowSpec.depthTestEnable = true;
            shadowSpec.depthWriteEnable = true;
            shadowSpec.depthCompareOp = vk::CompareOp::eLess;
            shadowSpec.pushConstants = {
                {vk::ShaderStageFlagBits::eVertex, 0, static_cast<uint32_t>(sizeof(ShadowPush))},
            };
            shadowPipeline = &app.shaders().graphics("showcase-shadow", "showcase/shadow.vert",
                                                     "geometry/depth_only.frag", shadowSpec);
            std::cout << "[ok] shadow map " << showcase::kShadowMapSize << "x"
                      << showcase::kShadowMapSize << " (" << vk::to_string(shadowFormat)
                      << "), push constants " << sizeof(ShadowPush) << " bytes\n";
        }
        const glm::mat4 lightViewProj = computeLightViewProj(shot.sunToSun);

        // --- read-back ----------------------------------------------------------
        std::optional<O5MTargetReadback> readback;
        if (!capturePath.empty()) {
            const bool fromEffects =
                captureTarget == O5MPresentation::kScreen ||
                captureTarget.rfind(O5MPresentation::kEffectPrefix, 0) == 0;
            O5MPersistentTargets& owner =
                fromEffects ? effects.targets()
                            : (startRenderer == 2 ? forward.targets() : deferred.targets());
            readback.emplace(app.device(), owner, captureTarget);
        }

        // --- per-frame hooks ------------------------------------------------------
        uint64_t frameSerial = 0;
        bool capturePending = false;
        double perfSeconds = 0.0;
        uint64_t perfFrames = 0;
        app.onUpdate = [&](const float dt) {
            if (frameSerial == 0)
                camera->lookAt(shot.cameraEye, shot.cameraTarget);
            if (alternateEvery != 0 && frameSerial != 0 && frameSerial % alternateEvery == 0) {
                app.useRenderer(app.activeRenderer() == &deferred ? 1 : 0);
                std::cout << "[ok] frame " << frameSerial << ": renderer -> "
                          << app.activeRenderer()->name() << "\n";
            }
            if (capturePending) {
                app.frames().waitAllIdle();
                const O5MSceneCollector::Stats& drawStats = app.collector().stats();
                std::cout << "[showcase] final frame draws: visible=" << drawStats.visible
                          << " candidates=" << drawStats.candidates << " (frustum culled), set2 binds="
                          << drawStats.textureSetBinds << "\n";
                writePpm(capturePath, *readback);
                capturePending = false;
            }
            if (frameSerial >= 4) {
                perfSeconds += dt;
                ++perfFrames;
            }
            if (config.smokeFrames != 0 && frameSerial + 1 == config.smokeFrames &&
                perfFrames > 0) {
                const double avgMs = 1000.0 * perfSeconds / static_cast<double>(perfFrames);
                std::cout << "[perf] " << perfFrames << " frames, avg " << avgMs
                          << " ms/frame (" << (1000.0 / std::max(avgMs, 1e-3)) << " fps), renderer="
                          << app.activeRenderer()->name() << "\n";
            }
        };

        app.onBuildGraph = [&](O5MRendergraph& graph, O5MRenderFrame& frame) {
            if (shot.useShadow && frame.draws != nullptr) {
                ResourceInfo shadowInfo = app.targets().import(graph, "showcaseShadowMap");
                std::vector<ResourceInfo> vertexBuffers, indexBuffers;
                O5MImportMeshBuffers(graph, frame.meshBuffers, vertexBuffers, indexBuffers);
                graph.addGraphicPass(
                    "showcase-shadow",
                    [shadowInfo, vertexBuffers, indexBuffers](O5MPassBuilder& b) mutable {
                        b.write(shadowInfo, TexWrite::Depth);
                        for (ResourceInfo& buffer : vertexBuffers)
                            b.read(buffer, BufRead::VertexIndex);
                        for (ResourceInfo& buffer : indexBuffers)
                            b.read(buffer, BufRead::VertexIndex);
                    },
                    [shadowPipeline, &frame, shadowInfo, lightViewProj](
                        O5MRenderContext& context, vk::raii::CommandBuffer& cmd) {
                        O5MBeginInfo beginInfo{};
                        beginInfo.depthView = context.getImageView(shadowInfo.handle);
                        // The shadow map is its own fixed-size attachment: the
                        // viewport must cover the whole map, not the swapchain.
                        beginInfo.extent.width = showcase::kShadowMapSize;
                        beginInfo.extent.height = showcase::kShadowMapSize;
                        beginInfo.depthLoadOp = vk::AttachmentLoadOp::eClear;
                        beginInfo.depthStoreOp = vk::AttachmentStoreOp::eStore;
                        const vk::ClearDepthStencilValue clearDepth(1.0f, 0u);
                        beginInfo.depthClear = vk::ClearValue(clearDepth);
                        O5MPipeline::begin(cmd, beginInfo);
                        shadowPipeline->bindPipeline(cmd);
                        for (const O5MDrawItem& item : *frame.draws) {
                            ShadowPush push{lightViewProj, item.model};
                            shadowPipeline->pushConstant(cmd, vk::ShaderStageFlagBits::eVertex,
                                                         push);
                            cmd.bindVertexBuffers(0, {item.vertexBuffer}, {0});
                            cmd.bindIndexBuffer(item.indexBuffer, 0, vk::IndexType::eUint32);
                            cmd.drawIndexed(item.indexCount, 1, item.firstIndex, item.vertexOffset,
                                            0);
                        }
                        O5MPipeline::end(cmd);
                    });
            }
            if (readback && frameSerial == captureFrame)
                readback->request();
            if (readback && readback->addPass(graph))
                capturePending = true;
            ++frameSerial;
        };

        std::cout.flush();
        return app.run();
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] " << e.what() << "\n";
        return 1;
    }
}
