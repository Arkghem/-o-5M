#version 450

// Sun shadow depth pass vertex shader: renders the scene's draw list from the
// light's point of view. Push constants: light view-projection (matches
// showcaseLightViewProj() in showcase/shading_common.glsl) + the per-object
// model matrix. Depth-only pipeline (no fragment output).

layout(location = 0) in vec3 aPos;

layout(push_constant) uniform ShadowPush {
    mat4 lightViewProj;
    mat4 model;
} pc;

void main() {
    gl_Position = pc.lightViewProj * pc.model * vec4(aPos, 1.0);
}
