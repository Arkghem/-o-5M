#ifndef O5M_GBUFFER_READ_GLSL
#define O5M_GBUFFER_READ_GLSL

// G-buffer decode + position reconstruction, shared by every deferred
// lighting pass (pbr_lighting.frag, pbr_point_lights.frag).
// Requires these to be included first: common/camera.glsl, common/math.glsl,
// pbr/pbr.glsl (for Surface).

// set 1, b0..b2: the same three attachments in both lighting passes.
layout(set = 1, binding = 0) uniform sampler2D uSceneColor;
layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uDepth;

// vUV has (0, 0) at the top-left, the same orientation as Vulkan NDC, so it
// maps to clip space directly and inverse() undoes the camera's Y flip.
vec3 viewRay(vec2 uv) {
    vec4 farPoint = inverse(camera.proj * camera.view) * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
    return normalize(farPoint.xyz / farPoint.w - camera.camPos.xyz);
}

// World-space position of the surface at `uv`. `depth` is the raw G-buffer
// value in [0, 1]. Only meaningful for depth < 1.0: the sky sits at the far
// plane, where no surface is.
vec3 reconstructWorldPos(vec2 uv, float depth) {
    // A view-space point on the ray through this pixel. Any point of that ray
    // works, the camera looks down -Z and the scale is fixed below.
    vec4 farView = inverse(camera.proj) * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
    vec3 rayView = farView.xyz / farView.w;

    // linearizeDepth() is the distance along the view axis, not along the
    // ray, so scale the ray by its Z rather than by its length.
    float zLinear = linearizeDepth(depth, camera.params.z, camera.params.w);
    vec3 viewPos  = rayView * (zLinear / -rayView.z);

    return (inverse(camera.view) * vec4(viewPos, 1.0)).xyz;
}

// normalBuffer is R8G8B8A8Unorm: normals are stored in [0, 1].
vec3 decodeNormal(vec2 uv) {
    return normalize(texture(uNormal, uv).xyz * 2.0 - 1.0);
}

// preset need to be modified as the surface state
// TODO(M1d): metallic / roughness / ao come from a material attachment.
// Returns (metallic, roughness, ao).
vec3 materialParams(vec2 uv) {
    return vec3(0.0, 0.5, 1.0);
}

// The Surface both lighting passes shade.
Surface loadSurface(vec2 uv, vec3 worldPos) {
    vec3 mra = materialParams(uv);

    Surface s;
    s.albedo    = texture(uSceneColor, uv).rgb;
    s.normal    = decodeNormal(uv);
    s.view      = normalize(camera.camPos.xyz - worldPos);
    s.metallic  = mra.x;
    s.roughness = mra.y;
    s.ao        = mra.z;
    return s;
}

#endif // !O5M_GBUFFER_READ_GLSL
