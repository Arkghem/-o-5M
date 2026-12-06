#version 450

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

#include "common/camera.glsl"     // set 0 b0
#include "common/light.glsl"      // set 0 b1
#include "common/math.glsl"
#include "pbr/pbr.glsl"           // Surface, evaluateBRDF, accumulateDirect
#include "pbr/gbuffer_read.glsl"  // set 1 b0..b2: G-buffer decode + world position

layout(set = 0, binding = 3) uniform samplerCube uIrradianceCube;
layout(set = 0, binding = 4) uniform samplerCube uPrefilteredCube;
layout(set = 0, binding = 5) uniform sampler2D   uBrdfLUT;

layout(set = 1, binding = 3) uniform samplerCube uSkyCube;

const float kPrefilteredMipLevels = 5.0;

void main() {
    float depth = texture(uDepth, vUV).r;

    // Nothing was drawn here: show the sky along the view ray.
    if (depth >= 1.0) {
        vec3 dir = viewRay(vUV);
        outColor = vec4(texture(uSkyCube, dir).rgb, 1.0);
        return;
    }

    // The surface position needs the depth: the far-plane point alone is not
    // enough for anything that depends on a distance.
    vec3 worldPos = reconstructWorldPos(vUV, depth);

    // preset need to be modified as the surface state (materialParams in
    // pbr/gbuffer_read.glsl)
    Surface s = loadSurface(vUV, worldPos);

    vec3 Lo = vec3(0.0);

    // TODO(you): direct lighting. L = -lights.sun.direct (`direct` is the
    // direction the light travels), radiance = color_intensity.rgb * .a.

    // TODO(you): IBL diffuse. Sample the irradiance cube along N.

    // TODO(you): IBL specular. textureLod(uPrefilteredCube, R,
    //   roughness * (kPrefilteredMipLevels - 1.0)) times (F0 * scale + bias),
    //   with (scale, bias) from uBrdfLUT.

    outColor = vec4(Lo, 1.0);
}
